// X-Wing Alliance (XWINGALLIANCE.EXE, Steam v2.02) text log probe v2 - dsound.dll proxy (x86)
//
// Purpose:
//   * Pure dsound.dll proxy: forwards the DirectSound exports to the system
//     dsound.dll (same naked-jmp forwarding as the XWA dump probe v1).
//     NO DirectInput / WinMM / joystick hooks. The game must run exactly as before.
//   * After SteamStub has decrypted .text in memory, installs READ-ONLY logging
//     inline hooks (original behaviour 100% preserved; every hook calls the
//     trampoline = original stolen bytes + jmp back) on the core text drawing
//     functions found by static analysis of the decrypted dump:
//
//       VA 0x00434FB0  DrawFlightString(const char*)            [FLT]  in-flight HUD / messages
//       VA 0x00557310  DrawText(font, s, x, y, color)           [FE]   front-end general text
//       VA 0x005575A0  UILabel(font, s, RECT*, color)           [FEL]  front-end centered label
//       VA 0x00557910  Label6(font, s, RECT*, a4, a5, color)    [FEL6] front-end label / briefing list
//       VA 0x00557B10  DrawParagraph(font, s, RECT*, color, ...) [FEP] front-end wrapped paragraph (briefing)
//
//   * Writes (in the current directory = game folder):
//       xwa_text_log.txt     text log, one line per unique string:
//                            [TAG] x=.. y=.. col=.. h=.. ... "string"
//       xwa_textlog_info.txt probe status: which hooks were installed / skipped
//                            (prologue bytes compared before patching), call and
//                            log counters.
//
// Safety:
//   * Each hook is only installed when the bytes at the VA match the expected
//     prologue from the decrypted dump (otherwise skipped and reported).
//   * Stolen bytes always end on an instruction boundary and the trampoline
//     executes them before jumping back to VA+stolenLen.
//   * Hook functions forward the original call (and the return value for the
//     front-end functions, whose callers use eax).
//   * Dedupe by (tag + string): each unique string is logged once (first x/y/col).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

// ---- hook target VAs (decrypted .text, image base 0x00400000) -------------
#define VA_FLT_STRING    0x00434FB0u
#define VA_FE_DRAWTEXT   0x00557310u
#define VA_FE_UILABEL    0x005575A0u
#define VA_FE_LABEL6     0x00557910u
#define VA_FE_PARAGRAPH  0x00557B10u

// ---- in-flight text globals ----------------------------------------------
#define VA_FLT_X         0x00910E00u   // word cursor X
#define VA_FLT_Y         0x00910DFAu   // word cursor Y
#define VA_FLT_COLOR     0x007CAB5Au   // byte palette index
#define VA_FLT_LHEIGHT   0x007B7002u   // byte line height (16/12/10)
#define VA_FLT_FONTMODE  0x0080B614u   // byte font mode 0=16px 1=12px 2=10px
#define VA_FLT_BND_L     0x007C9DA0u   // word left
#define VA_FLT_BND_R     0x0080DC50u   // word right
#define VA_FLT_BND_T     0x00917E54u   // word top
#define VA_FLT_BND_B     0x009109C4u   // word bottom

// ---- front-end font table ------------------------------------------------
#define VA_FE_FONTTABLE  0x009FBC69u   // dword[256] -> font struct (0x60B bytes)

#define LOG_LIMIT_FLT    6000
#define LOG_LIMIT_FE     3000
#define LOG_LIMIT_FEL    1500
#define LOG_LIMIT_FEL6   1500
#define LOG_LIMIT_FEP    3000
#define HASH_SIZE        32768u

static HMODULE g_ds = NULL;
static HMODULE g_selfMod = NULL;
static FILE* g_info = NULL;
static FILE* g_text = NULL;
static CRITICAL_SECTION g_cs;
static bool g_csInit = false;
static volatile LONG g_dsCalled = 0;
static volatile LONG g_ready = 0;          // hooks installed (or attempted)
static char g_hookReport[3072] = {0};
static char g_exePath[MAX_PATH] = {0};

static FARPROC g_fn_DirectSoundCreate = NULL;
static FARPROC g_fn_DirectSoundEnumerateA = NULL;
static FARPROC g_fn_DirectSoundEnumerateW = NULL;
static FARPROC g_fn_DirectSoundCreate8 = NULL;
static FARPROC g_fn_DirectSoundCaptureCreate = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumA = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumW = NULL;

// counters
static volatile LONG g_calls[5] = {0,0,0,0,0};
static volatile LONG g_logged[5] = {0,0,0,0,0};
static volatile LONG g_totalLines = 0;

static void InfoLog(const char* fmt, ...) {
    if (!g_info) return;
    va_list ap; va_start(ap, fmt);
    vfprintf(g_info, fmt, ap);
    va_end(ap);
    fflush(g_info);
}

static void LoadSystemDSound() {
    if (g_ds) return;
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dsound.dll");
    g_ds = LoadLibraryA(path);
    if (!g_ds) { InfoLog("[DS] system dsound.dll load failed (%lu)\n", GetLastError()); return; }
    g_fn_DirectSoundCreate = GetProcAddress(g_ds, "DirectSoundCreate");
    g_fn_DirectSoundEnumerateA = GetProcAddress(g_ds, "DirectSoundEnumerateA");
    g_fn_DirectSoundEnumerateW = GetProcAddress(g_ds, "DirectSoundEnumerateW");
    g_fn_DirectSoundCreate8 = GetProcAddress(g_ds, "DirectSoundCreate8");
    g_fn_DirectSoundCaptureCreate = GetProcAddress(g_ds, "DirectSoundCaptureCreate");
    g_fn_DirectSoundCaptureEnumA = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateA");
    g_fn_DirectSoundCaptureEnumW = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateW");
    InfoLog("[DS] system dsound loaded: %s DirectSoundCreate=%p\n", path, (void*)g_fn_DirectSoundCreate);
}

static void EnsureDS() {
    if (!g_ds) LoadSystemDSound();
    InterlockedExchange(&g_dsCalled, 1);
}

// ---------------------------------------------------------------------------
// string escaping / dedupe
// ---------------------------------------------------------------------------
static uint32_t Fnv1aInit() { return 2166136261u; }
static uint32_t Fnv1aCont(uint32_t h, const char* s) {
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

static uint32_t g_seen[HASH_SIZE];
static int g_seenUsed = 0;

// returns true if already present (or table is too full)
static bool SeenBefore(uint32_t h) {
    if (h == 0) h = 1;
    uint32_t idx = h & (HASH_SIZE - 1);
    for (int k = 0; k < 96; ++k) {
        uint32_t slot = (idx + (uint32_t)k) & (HASH_SIZE - 1);
        uint32_t cur = g_seen[slot];
        if (cur == 0) {
            if (g_seenUsed >= (int)HASH_SIZE - 64) return true;
            g_seen[slot] = h;
            ++g_seenUsed;
            return false;
        }
        if (cur == h) return true;
    }
    return true;
}

static void EscapeStr(const char* s, char* out, size_t outSz) {
    size_t o = 0;
    if (!outSz) return;
    if (!s) { out[0] = 0; return; }
    for (size_t i = 0; s[i] && o + 6 < outSz; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c >= 0x20 && c < 0x7F) { out[o++] = (char)c; }
        else {
            static const char* hx = "0123456789ABCDEF";
            out[o++] = '\\'; out[o++] = 'x';
            out[o++] = hx[(c >> 4) & 0xF]; out[o++] = hx[c & 0xF];
        }
    }
    out[o] = 0;
}

static bool SafeStrPtr(const char* s) {
    if (!s) return false;
    if ((uintptr_t)s < 0x10000u) return false;
    if (IsBadStringPtrA((LPCSTR)s, 512)) return false;
    return true;
}

static void MaybeWrite(int tagIdx, const char* tag, const char* s, const char* head) {
    if (!g_text || !s) return;
    if (!SafeStrPtr(s)) return;
    char esc[1400];
    EscapeStr(s, esc, sizeof(esc));
    if (!esc[0]) return;
    uint32_t h = Fnv1aCont(Fnv1aInit(), tag);
    h = Fnv1aCont(h, esc);
    if (g_csInit) EnterCriticalSection(&g_cs);
    if (!SeenBefore(h)) {
        ++g_logged[tagIdx];
        ++g_totalLines;
        fprintf(g_text, "[%s] %s \"%s\"\n", tag, head, esc);
        fflush(g_text);
    }
    if (g_csInit) LeaveCriticalSection(&g_cs);
}

// ---------------------------------------------------------------------------
// hook functions (called instead of the game function; forward to trampoline)
// ---------------------------------------------------------------------------
typedef void (__cdecl *FlightStringFn)(const char*);
typedef int  (__cdecl *FeDrawTextFn)(int font, const char* s, int x, int y, unsigned int color);
typedef int  (__cdecl *FeUiLabelFn)(int font, const char* s, const RECT* rc, unsigned int color);
typedef int  (__cdecl *FeLabel6Fn)(int font, const char* s, const RECT* rc, int a4, int a5, unsigned int color);
typedef int  (__cdecl *FeParagraphFn)(int font, const char* s, const RECT* rc, unsigned int color, int a5, int a6, int start, int end);

static FlightStringFn g_origFlightString = NULL;
static FeDrawTextFn   g_origFeDrawText = NULL;
static FeUiLabelFn    g_origFeUiLabel = NULL;
static FeLabel6Fn     g_origFeLabel6 = NULL;
static FeParagraphFn  g_origFeParagraph = NULL;

static uint8_t g_trampFlightString[32];
static uint8_t g_trampFeDrawText[32];
static uint8_t g_trampFeUiLabel[32];
static uint8_t g_trampFeLabel6[32];
static uint8_t g_trampFeParagraph[32];

static int FeGlyphHeight(int font, const char* s) {
    if (!s || font < 0 || font > 255) return 0;
    uint32_t fs = *(const uint32_t*)(uintptr_t)(VA_FE_FONTTABLE + (uint32_t)font * 4u);
    if (fs < 0x10000u) return 0;
    if (IsBadReadPtr((const void*)(uintptr_t)fs, 0x60B)) return 0;
    const char* p = s;
    while (*p && (unsigned char)*p <= 0x07) ++p;   // skip color control tags
    unsigned char c = (unsigned char)*p;
    if (!c) return 0;
    return (int)*(const unsigned char*)(uintptr_t)(fs + 0x404u + c);
}

static void __cdecl Hook_FlightString(const char* s) {
    InterlockedIncrement(&g_calls[0]);
    if (g_logged[0] < LOG_LIMIT_FLT && SafeStrPtr(s)) {
        int x = (int)*(const int16_t*)(uintptr_t)VA_FLT_X;
        int y = (int)*(const int16_t*)(uintptr_t)VA_FLT_Y;
        unsigned col = (unsigned)*(const uint8_t*)(uintptr_t)VA_FLT_COLOR;
        unsigned h = (unsigned)*(const uint8_t*)(uintptr_t)VA_FLT_LHEIGHT;
        unsigned m = (unsigned)*(const uint8_t*)(uintptr_t)VA_FLT_FONTMODE;
        int bl = (int)*(const uint16_t*)(uintptr_t)VA_FLT_BND_L;
        int br = (int)*(const uint16_t*)(uintptr_t)VA_FLT_BND_R;
        int bt = (int)*(const uint16_t*)(uintptr_t)VA_FLT_BND_T;
        int bb = (int)*(const uint16_t*)(uintptr_t)VA_FLT_BND_B;
        char head[200];
        sprintf_s(head, sizeof(head), "x=%d y=%d col=%u h=%u m=%u bnd=%d,%d,%d,%d", x, y, col, h, m, bl, br, bt, bb);
        MaybeWrite(0, "FLT", s, head);
    }
    g_origFlightString(s);
}

static int __cdecl Hook_FeDrawText(int font, const char* s, int x, int y, unsigned int color) {
    InterlockedIncrement(&g_calls[1]);
    if (g_logged[1] < LOG_LIMIT_FE && SafeStrPtr(s)) {
        int h = FeGlyphHeight(font, s);
        char head[200];
        sprintf_s(head, sizeof(head), "f=%d x=%d y=%d col=%u h=%d", font, x, y, color, h);
        MaybeWrite(1, "FE", s, head);
    }
    return g_origFeDrawText(font, s, x, y, color);
}

static int __cdecl Hook_FeUiLabel(int font, const char* s, const RECT* rc, unsigned int color) {
    InterlockedIncrement(&g_calls[2]);
    if (g_logged[2] < LOG_LIMIT_FEL && SafeStrPtr(s)) {
        int h = FeGlyphHeight(font, s);
        int l = 0, t = 0, r = 0, b = 0;
        if (rc && !IsBadReadPtr(rc, sizeof(RECT))) { l = rc->left; t = rc->top; r = rc->right; b = rc->bottom; }
        char head[220];
        sprintf_s(head, sizeof(head), "f=%d x=%d y=%d col=%u h=%d rect=%d,%d,%d,%d", font, l, t, color, h, l, t, r, b);
        MaybeWrite(2, "FEL", s, head);
    }
    return g_origFeUiLabel(font, s, rc, color);
}

static int __cdecl Hook_FeLabel6(int font, const char* s, const RECT* rc, int a4, int a5, unsigned int color) {
    InterlockedIncrement(&g_calls[3]);
    if (g_logged[3] < LOG_LIMIT_FEL6 && SafeStrPtr(s)) {
        int h = FeGlyphHeight(font, s);
        int l = 0, t = 0, r = 0, b = 0;
        if (rc && !IsBadReadPtr(rc, sizeof(RECT))) { l = rc->left; t = rc->top; r = rc->right; b = rc->bottom; }
        char head[240];
        sprintf_s(head, sizeof(head), "f=%d x=%d y=%d col=%u h=%d a4=%d a5=%d rect=%d,%d,%d,%d", font, l, t, color, h, a4, a5, l, t, r, b);
        MaybeWrite(3, "FEL6", s, head);
    }
    return g_origFeLabel6(font, s, rc, a4, a5, color);
}

static int __cdecl Hook_FeParagraph(int font, const char* s, const RECT* rc, unsigned int color, int a5, int a6, int start, int end) {
    InterlockedIncrement(&g_calls[4]);
    if (g_logged[4] < LOG_LIMIT_FEP && SafeStrPtr(s)) {
        int h = FeGlyphHeight(font, s);
        int l = 0, t = 0, r = 0, b = 0;
        if (rc && !IsBadReadPtr(rc, sizeof(RECT))) { l = rc->left; t = rc->top; r = rc->right; b = rc->bottom; }
        char head[260];
        sprintf_s(head, sizeof(head), "f=%d x=%d y=%d col=%u h=%d a5=%d a6=%d start=%d end=%d rect=%d,%d,%d,%d",
                  font, l, t, color, h, a5, a6, start, end, l, t, r, b);
        MaybeWrite(4, "FEP", s, head);
    }
    return g_origFeParagraph(font, s, rc, color, a5, a6, start, end);
}

// ---------------------------------------------------------------------------
// inline jmp hook installer
// ---------------------------------------------------------------------------
static const char* HexBytes(const uint8_t* p, int n, char* out /* needs n*3+1 */) {
    static const char* hx = "0123456789ABCDEF";
    int o = 0;
    for (int i = 0; i < n; ++i) {
        out[o++] = hx[(p[i] >> 4) & 0xF];
        out[o++] = hx[p[i] & 0xF];
        out[o++] = ' ';
    }
    out[o] = 0;
    return out;
}

static bool InstallJmpHook(uint32_t va, const uint8_t* expect, int expectLen, void* hookFn,
                           uint8_t* tramp, void** origOut, const char* tag, int idx, size_t repOff) {
    uint8_t* target = (uint8_t*)(uintptr_t)va;
    char obs[64], exp[64];
    HexBytes(target, expectLen, obs);
    HexBytes(expect, expectLen, exp);
    if (memcmp(target, expect, (size_t)expectLen) != 0) {
        char line[256];
        sprintf_s(line, sizeof(line), "[HOOK] %s 0x%08X SKIPPED - prologue mismatch\n           found: %s\n           expect: %s\n", tag, va, obs, exp);
        strcat_s(g_hookReport, sizeof(g_hookReport), line);
        InfoLog("%s", line);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(tramp, 32, PAGE_EXECUTE_READWRITE, &oldProt)) {
        char line[160];
        sprintf_s(line, sizeof(line), "[HOOK] %s 0x%08X SKIPPED - VirtualProtect(tramp) failed (%lu)\n", tag, va, GetLastError());
        strcat_s(g_hookReport, sizeof(g_hookReport), line);
        InfoLog("%s", line);
        return false;
    }
    memcpy(tramp, target, (size_t)expectLen);
    tramp[expectLen] = 0xE9;
    int32_t backRel = (int32_t)((target + expectLen) - (tramp + expectLen + 5));
    memcpy(tramp + expectLen + 1, &backRel, 4);
    *origOut = (void*)tramp;

    if (!VirtualProtect(target, (SIZE_T)expectLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        char line[160];
        sprintf_s(line, sizeof(line), "[HOOK] %s 0x%08X SKIPPED - VirtualProtect(target) failed (%lu)\n", tag, va, GetLastError());
        strcat_s(g_hookReport, sizeof(g_hookReport), line);
        InfoLog("%s", line);
        return false;
    }
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)hookFn - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (int i = 5; i < expectLen; ++i) target[i] = 0x90;
    VirtualProtect(target, (SIZE_T)expectLen, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, (SIZE_T)expectLen);

    char line[256];
    sprintf_s(line, sizeof(line), "[HOOK] %s 0x%08X INSTALLED (stole %d bytes: %s)\n", tag, va, expectLen, exp);
    strcat_s(g_hookReport, sizeof(g_hookReport), line);
    InfoLog("%s", line);
    (void)idx; (void)repOff;
    return true;
}

static void WriteInfoSummary() {
    if (!g_info) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fseek(g_info, 0, SEEK_SET);
    InfoLog("XWA text log probe v2 (dsound.dll) - info\n");
    InfoLog("time: %04d-%02d-%02d %02d:%02d:%02d\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    InfoLog("exe: %s\n", g_exePath);
    InfoLog("hooks ready: %s\n", g_ready ? "YES" : "NO");
    InfoLog("calls: FLT=%ld FE=%ld FEL=%ld FEL6=%ld FEP=%ld\n",
            g_calls[0], g_calls[1], g_calls[2], g_calls[3], g_calls[4]);
    InfoLog("logged: FLT=%ld FE=%ld FEL=%ld FEL6=%ld FEP=%ld total=%ld\n",
            g_logged[0], g_logged[1], g_logged[2], g_logged[3], g_logged[4], g_totalLines);
    InfoLog("directsound export called: %s\n", g_dsCalled ? "YES" : "NO");
    InfoLog("text log: xwa_text_log.txt\n");
    InfoLog("---- hook report ----\n%s", g_hookReport);
    // pad to remove stale trailing text from an earlier longer write
    for (int i = 0; i < 120; ++i) InfoLog("\n");
    fflush(g_info);
}

// ---------------------------------------------------------------------------
// hook install thread: wait for SteamStub .text decryption, then patch
// ---------------------------------------------------------------------------
static DWORD WINAPI TextHookThread(LPVOID) {
    static const uint8_t kFltExp[9]  = { 0x83, 0xEC, 0x50, 0x53, 0x57, 0x8B, 0x7C, 0x24, 0x5C };
    static const uint8_t kFeExp[15]  = { 0x81, 0xEC, 0x2C, 0x08, 0x00, 0x00, 0x53, 0x55, 0x8B, 0xAC, 0x24, 0x3C, 0x08, 0x00, 0x00 };
    static const uint8_t kFelExp[10] = { 0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0x30, 0x08, 0x00, 0x00 };
    static const uint8_t kFel6Exp[10]= { 0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0x30, 0x08, 0x00, 0x00 };
    static const uint8_t kFepExp[10] = { 0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0x6C, 0x09, 0x00, 0x00 };

    bool ready = false;
    for (int i = 0; i < 900; ++i) {   // up to 90 s
        if (memcmp((const void*)(uintptr_t)VA_FLT_STRING, kFltExp, 9) == 0 &&
            memcmp((const void*)(uintptr_t)VA_FE_DRAWTEXT, kFeExp, 15) == 0) {
            ready = true;
            break;
        }
        Sleep(100);
    }
    if (!ready) {
        InfoLog("[HOOK] timeout waiting for decrypted .text - hooks NOT installed\n");
        g_ready = 1;
        return 0;
    }

    fopen_s(&g_text, "xwa_text_log.txt", "w");
    if (g_text) {
        fprintf(g_text, "=== XWA text log probe v2 ===\n");
        fprintf(g_text, "# tags: FLT=DrawFlightString(0x434FB0) FE=DrawText(0x557310) FEL=UILabel(0x5575A0) FEL6=Label6(0x557910) FEP=DrawParagraph(0x557B10)\n");
        fprintf(g_text, "# x/y = text origin (pixels, 640x480 UI space); col = color (FLT: palette index, FE*: 0xAARRGGBB-ish value); h = line/glyph height; f = front-end font index; rect = clipping rect\n");
        fprintf(g_text, "# one line per unique string (dedupe tag+string); first-seen position\n");
        fflush(g_text);
    }
    InfoLog("[HOOK] decrypted .text detected; installing text logging hooks\n");

    if (g_csInit) EnterCriticalSection(&g_cs);
    InstallJmpHook(VA_FLT_STRING, kFltExp, 9, (void*)Hook_FlightString, g_trampFlightString, (void**)&g_origFlightString, "FLT", 0, 0);
    InstallJmpHook(VA_FE_DRAWTEXT, kFeExp, 15, (void*)Hook_FeDrawText, g_trampFeDrawText, (void**)&g_origFeDrawText, "FE", 1, 0);
    InstallJmpHook(VA_FE_UILABEL, kFelExp, 10, (void*)Hook_FeUiLabel, g_trampFeUiLabel, (void**)&g_origFeUiLabel, "FEL", 2, 0);
    InstallJmpHook(VA_FE_LABEL6, kFel6Exp, 10, (void*)Hook_FeLabel6, g_trampFeLabel6, (void**)&g_origFeLabel6, "FEL6", 3, 0);
    InstallJmpHook(VA_FE_PARAGRAPH, kFepExp, 10, (void*)Hook_FeParagraph, g_trampFeParagraph, (void**)&g_origFeParagraph, "FEP", 4, 0);
    if (g_csInit) LeaveCriticalSection(&g_cs);

    g_ready = 1;
    InfoLog("[HOOK] text hook install finished\n");
    WriteInfoSummary();
    return 0;
}

// background: refresh info summary every 3 s (counters) and flush text log
static DWORD WINAPI InfoThread(LPVOID) {
    while (true) {
        Sleep(3000);
        if (!g_ready) continue;
        if (g_csInit) EnterCriticalSection(&g_cs);
        if (g_text) fflush(g_text);
        WriteInfoSummary();
        if (g_csInit) LeaveCriticalSection(&g_cs);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// DirectSound proxy exports (pure forwarding to the system dsound.dll)
// ---------------------------------------------------------------------------
extern "C" {
    __declspec(naked) void __stdcall Proxy_DirectSoundCreate() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundCreate } }
    __declspec(naked) void __stdcall Proxy_DirectSoundEnumerateA() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundEnumerateA } }
    __declspec(naked) void __stdcall Proxy_DirectSoundEnumerateW() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundEnumerateW } }
    __declspec(naked) void __stdcall Proxy_DirectSoundCreate8() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundCreate8 } }
    __declspec(naked) void __stdcall Proxy_DirectSoundCaptureCreate() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundCaptureCreate } }
    __declspec(naked) void __stdcall Proxy_DirectSoundCaptureEnumA() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundCaptureEnumA } }
    __declspec(naked) void __stdcall Proxy_DirectSoundCaptureEnumW() { __asm { pushfd } __asm { pushad } __asm { call EnsureDS } __asm { popad } __asm { popfd } __asm { jmp g_fn_DirectSoundCaptureEnumW } }
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        g_selfMod = hMod;
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
        fopen_s(&g_info, "xwa_textlog_info.txt", "w");
        GetModuleFileNameA(NULL, g_exePath, MAX_PATH);
        InfoLog("=== XWA text log probe v2 (dsound.dll proxy: pure forwarding + read-only text logging hooks) ===\n");
        InfoLog("[INFO] exe=%s\n", g_exePath);
        LoadSystemDSound();
        CreateThread(NULL, 0, TextHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, InfoThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_csInit) EnterCriticalSection(&g_cs);
        if (g_ready) WriteInfoSummary();
        if (g_text) { fflush(g_text); fclose(g_text); g_text = NULL; }
        if (g_info) { fclose(g_info); g_info = NULL; }
        if (g_csInit) LeaveCriticalSection(&g_cs);
    }
    return TRUE;
}
