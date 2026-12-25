// TIE95 (1998 remastered) Route A v4 — External Dictionary (korean_dict.tsv) + Flight Font Probe
// 1) Hooks LFD DrawString (0x004B1CA0) -> crisp Malgun Gothic Korean TTF directly on 8-bit framebuffer.
// 2) Loads UTF-8 translations from "korean_dict.tsv" (format: EN<TAB>KO) so NO rebuild is ever needed
//    when adding/editing battle stories, briefings, or menus!
// 3) Logs live xrefs to TINY64.FNT (0x005918F8) & MICRO64.FNT (0x005A26AC) into tie95_korean_log.txt
//    so we can hook in-flight radio messages/commands next.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <string>
#include <unordered_map>
#include <intrin.h>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

static HMODULE g_ds = NULL;
static FILE* g_log = NULL;

static FARPROC g_fn_DirectSoundCreate          = NULL;
static FARPROC g_fn_DirectSoundEnumerateA      = NULL;
static FARPROC g_fn_DirectSoundEnumerateW      = NULL;
static FARPROC g_fn_DirectSoundCreate8         = NULL;
static FARPROC g_fn_DirectSoundCaptureCreate   = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumA    = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumW    = NULL;

#define ADDR_DRAW_STRING   0x004B1CA0u
#define ADDR_DRAW_FMT      0x004B1F00u
#define ADDR_TEXT_COLOR    0x00665B40u  // short
#define ADDR_CURSOR_X      0x00665B44u  // short
#define ADDR_CUR_FONT_PTR  0x00665B48u  // void*
#define ADDR_CURSOR_Y      0x00665B50u  // short
#define ADDR_SCREEN_PITCH  0x006B0DD2u  // short
#define ADDR_SCREEN_BUF    0x006B0DE0u  // uint8_t*

#define PTR_TINY_FNT       0x005918F8u
#define PTR_MICRO_FNT      0x005A26ACu

typedef void (__cdecl *DrawStringFn)(const char* s);
static DrawStringFn g_origDrawString = NULL;
static uint8_t g_trampoline[32];

static HDC g_memDC = NULL;
static HFONT g_fonts[40] = {0};
static std::unordered_map<std::string, std::wstring> g_dict;
static std::unordered_map<std::string, int> g_seenBriefing;

static void LogMsg(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}

static CRITICAL_SECTION g_dsCS;
static bool g_dsCSInit = false;

static bool LoadSystemDSound() {
    if (g_ds) return true;
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dsound.dll");
    g_ds = LoadLibraryA(path);
    if (!g_ds) return false;
    g_fn_DirectSoundCreate        = GetProcAddress(g_ds, "DirectSoundCreate");
    g_fn_DirectSoundEnumerateA    = GetProcAddress(g_ds, "DirectSoundEnumerateA");
    g_fn_DirectSoundEnumerateW    = GetProcAddress(g_ds, "DirectSoundEnumerateW");
    g_fn_DirectSoundCreate8       = GetProcAddress(g_ds, "DirectSoundCreate8");
    g_fn_DirectSoundCaptureCreate = GetProcAddress(g_ds, "DirectSoundCaptureCreate");
    g_fn_DirectSoundCaptureEnumA  = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateA");
    g_fn_DirectSoundCaptureEnumW  = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateW");
    return true;
}

static void EnsureDS() {
    if (g_ds) return;
    if (g_dsCSInit) EnterCriticalSection(&g_dsCS);
    if (!g_ds) LoadSystemDSound();
    if (g_dsCSInit) LeaveCriticalSection(&g_dsCS);
}

static std::string TrimCRLF(const std::string& s) {
    size_t b = 0, e = s.size();
    while (e > b && (s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

static std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), NULL, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &w[0], n);
    return w;
}

static void LoadDictionary() {
    FILE* f = NULL;
    fopen_s(&f, "korean_dict.tsv", "rb");
    if (!f) {
        LogMsg("[INFO] No korean_dict.tsv found (running without external dict)\n");
        return;
    }
    char line[2048];
    int count = 0;
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        if (first && s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
            s = s.substr(3); // Strip UTF-8 BOM
        }
        first = false;
        s = TrimCRLF(s);
        if (s.empty() || s[0] == '#') continue;
        size_t tab = s.find('\t');
        if (tab == std::string::npos) continue;
        std::string en = s.substr(0, tab);
        std::string ko = s.substr(tab + 1);
        if (!en.empty() && !ko.empty()) {
            g_dict[en] = Utf8ToWide(ko);
            ++count;
        }
    }
    fclose(f);
    LogMsg("[OK] Loaded %d entries from korean_dict.tsv\n", count);
}


static const std::wstring* LookupDict(const char* s) {
    auto it = g_dict.find(std::string(s));
    if (it != g_dict.end()) return &it->second;
    size_t n = strlen(s);
    for (size_t cut = 1; cut <= 3 && cut < n; ++cut) {
        std::string t(s, n - cut);
        auto jt = g_dict.find(t);
        if (jt != g_dict.end()) return &jt->second;
    }
    return NULL;
}

static FILE* g_unmatchedLog = NULL;
static std::unordered_map<std::string,int> g_seenUnmatched;

static void LogUnmatched(const char* s) {
    if (!g_unmatchedLog || g_seenUnmatched.size() >= 800) return;
    std::string k(s);
    if (k.size() < 2 || k.size() > 300) return;
    if (g_seenUnmatched.find(k) != g_seenUnmatched.end()) return;
    g_seenUnmatched[k] = 1;
    std::string out;
    for (size_t i = 0; i < k.size(); ++i) {
        unsigned char c = (unsigned char)k[i];
        if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
        else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
    }
    fprintf(g_unmatchedLog, "%s\n", out.c_str());
    fflush(g_unmatchedLog);
}

static HFONT GetKoreanFont(int pxHeight) {
    if (pxHeight < 8) pxHeight = 8;
    if (pxHeight > 36) pxHeight = 36;
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    if (!g_fonts[pxHeight]) {
        g_fonts[pxHeight] = CreateFontW(
            -pxHeight, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Malgun Gothic"
        );
    }
    return g_fonts[pxHeight];
}

static bool HasNonAscii(const char* s) {
    while (*s) {
        if ((unsigned char)*s >= 0x80) return true;
        ++s;
    }
    return false;
}

static void RenderWideToFramebuffer(const wchar_t* ws) {
    uint8_t* screen = *(uint8_t**)ADDR_SCREEN_BUF;
    short pitch     = *(short*)ADDR_SCREEN_PITCH;
    short curX      = *(short*)ADDR_CURSOR_X;
    short curY      = *(short*)ADDR_CURSOR_Y;
    uint8_t color   = (uint8_t)(*(short*)ADDR_TEXT_COLOR);
    uint8_t* font   = *(uint8_t**)ADDR_CUR_FONT_PTR;

    if (!screen || pitch <= 0 || pitch > 2048 || curY < -64 || curY >= 480 || !ws || !*ws) return;

    int rawH = 14;
    if (font) {
        int h = *(short*)(font + 0x0E);
        if (h > 0) rawH = h;
    }
    int fontH = rawH;
    if (fontH < 8) fontH = 8;
    if (fontH > 22) fontH = 22;   // LFD font heights are 6/8/12/19/20
    int drawPx = (int)(fontH * 0.82 + 0.5);
    if (drawPx < 7) drawPx = 7;
    static int g_sizeLogs = 0;
    if (g_sizeLogs < 24) {
        ++g_sizeLogs;
        LogMsg("[FONT] raw=%d clamped=%d draw=%d\n", rawH, fontH, drawPx);
    }

    HFONT hf = GetKoreanFont(drawPx);
    HGDIOBJ oldF = SelectObject(g_memDC, hf);

    SIZE sz = {0, 0};
    int wlen = (int)wcslen(ws);
    GetTextExtentPoint32W(g_memDC, ws, wlen, &sz);
    int bmpW = sz.cx + 4;
    int bmpH = sz.cy + 4;
    if (bmpW <= 4 || bmpH <= 4 || bmpW > 640 || bmpH > 80) {
        SelectObject(g_memDC, oldF);
        return;
    }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = bmpW;
    bmi.bmiHeader.biHeight      = -bmpH;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* pixels = NULL;
    HBITMAP hbm = CreateDIBSection(g_memDC, &bmi, DIB_RGB_COLORS, (void**)&pixels, NULL, 0);
    if (!hbm || !pixels) {
        SelectObject(g_memDC, oldF);
        return;
    }

    HGDIOBJ oldB = SelectObject(g_memDC, hbm);
    memset(pixels, 0, (size_t)bmpW * bmpH * 4);
    SetBkMode(g_memDC, TRANSPARENT);
    SetTextColor(g_memDC, RGB(255, 255, 255));
    TextOutW(g_memDC, 0, 0, ws, wlen);
    GdiFlush();

    for (int y = 0; y < bmpH; ++y) {
        int dy = curY + y;
        if (dy < 0 || dy >= 480) continue;
        uint8_t* dstRow = screen + dy * pitch;
        uint32_t* srcRow = pixels + y * bmpW;
        for (int x = 0; x < bmpW; ++x) {
            int dx = curX + x;
            if (dx < 0 || dx >= pitch) continue;
            if ((srcRow[x] & 0x00FFFFFFu) != 0) dstRow[dx] = color;
        }
    }

    *(short*)ADDR_CURSOR_X = (short)(curX + sz.cx);

    SelectObject(g_memDC, oldB);
    SelectObject(g_memDC, oldF);
    DeleteObject(hbm);
}

static void __cdecl Hooked_DrawString(const char* s) {
    if (!s || !*s) {
        g_origDrawString(s);
        return;
    }

    // 1) Look up in external korean_dict.tsv (exact, then ignoring 1-3 trailing control chars)
    const std::wstring* ko = LookupDict(s);
    if (ko) {
        RenderWideToFramebuffer(ko->c_str());
        return;
    }

    // 2) Direct UTF-8 Korean fallback
    if (HasNonAscii(s)) {
        std::wstring ws = Utf8ToWide(s);
        if (!ws.empty()) {
            RenderWideToFramebuffer(ws.c_str());
            return;
        }
    }

    // 3) Record unmatched strings for dictionary expansion, then original ASCII rendering
    // LogUnmatched disabled in v15 for zero disk I/O stutter
    g_origDrawString(s);
}

#define ADDR_FLIGHT_MEASURE 0x004894B0u
#define ADDR_FLIGHT_CENTER  0x0041D6D0u

typedef short (__cdecl *FlightMeasureFn)(const char* s);
static FlightMeasureFn g_origFlightMeasure = NULL;
static uint8_t g_trampMeasure[32];
static FILE* g_flightLog = NULL;
static std::unordered_map<std::string, int> g_seenFlight;

static short __cdecl Hooked_FlightMeasure(const char* s) {
    if (s && *s && g_flightLog && g_seenFlight.size() < 2000) {
        std::string key(s);
        if (key.size() >= 2 && key.size() <= 200 && g_seenFlight.find(key) == g_seenFlight.end()) {
            g_seenFlight[key] = 1;
            void* ra = _ReturnAddress();
            fprintf(g_flightLog, "[RA=0x%08X] %s\n", (unsigned int)(uintptr_t)ra, key.c_str());
            fflush(g_flightLog);
        }
    }
    return g_origFlightMeasure(s);
}

static void InstallFlightMeasureHook() {
    uint8_t* target = (uint8_t*)ADDR_FLIGHT_MEASURE;
    static const uint8_t kExp[9] = {0xA0, 0xA0, 0x26, 0x59, 0x00, 0x8B, 0x54, 0x24, 0x04};
    if (memcmp(target, kExp, 9) != 0) {
        LogMsg("[ERR] Unexpected prologue at FlightMeasureStr (0x%08X)\n", ADDR_FLIGHT_MEASURE);
        return;
    }
    fopen_s(&g_flightLog, "tie95_flight_strings.txt", "a");
    fopen_s(&g_unmatchedLog, "tie95_unmatched_drawstring.txt", "w");

    DWORD oldProt = 0;
    VirtualProtect(g_trampMeasure, sizeof(g_trampMeasure), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampMeasure, target, 9);
    g_trampMeasure[9] = 0xE9;
    int32_t backRel = (int32_t)((target + 9) - (g_trampMeasure + 14));
    memcpy(g_trampMeasure + 10, &backRel, 4);
    g_origFlightMeasure = (FlightMeasureFn)(void*)g_trampMeasure;

    VirtualProtect(target, 9, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_FlightMeasure - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (int i = 5; i < 9; ++i) target[i] = 0x90;
    VirtualProtect(target, 9, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 9);

    LogMsg("[OK] Installed live in-flight string capture on FlightMeasureStr (0x%08X)!\n", ADDR_FLIGHT_MEASURE);
}

static void ScanFlightFontXrefs() {
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    struct { const char* name; uint32_t va; } targets[] = {
        {"TINY_PTR",  PTR_TINY_FNT},
        {"MICRO_PTR", PTR_MICRO_FNT},
    };
    for (size_t t = 0; t < 2; ++t) {
        uint32_t needle = targets[t].va;
        int hits = 0;
        for (size_t i = 0; i + 4 <= textSize; ++i) {
            uint32_t val;
            memcpy(&val, textStart + i, 4);
            if (val == needle) {
                uint32_t va = (uint32_t)(uintptr_t)(textStart + i);
                LogMsg("[FNT_XREF] %-10s (0x%08X) at 0x%08X  bytes:", targets[t].name, needle, va);
                size_t a = (i >= 12) ? i - 12 : 0;
                size_t b = (i + 24 <= textSize) ? i + 24 : textSize;
                for (size_t k = a; k < b; ++k) LogMsg(" %02X", textStart[k]);
                LogMsg("\n");
                if (++hits >= 16) break;
            }
        }
    }
    LogMsg("[DONE] Flight font xref scan complete.\n");
}


// ---- Formatted (wrapped/colored) LFD text renderer, e.g. mission briefing paragraphs ----
// 0x004B1F00 takes 3 args on the stack (caller does add esp,0xC):
//   s = text, arg2 = char width table, arg3 = glyph bitmap data
// Passing only s made the original read garbage for arg2/arg3 -> garbled text.
typedef void (__cdecl *DrawFmtFn)(const char* s, void* a2, void* a3);
static DrawFmtFn g_origDrawFmt = NULL;
static uint8_t g_trampFmt[32];
static FILE* g_fmtLog = NULL;
static std::unordered_map<std::string,int> g_seenFmt;

static std::wstring StripBrackets(const std::wstring& w) {
    std::wstring out;
    out.reserve(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == L'[' || w[i] == L']') continue;
        out.push_back(w[i]);
    }
    return out;
}

// Game's highlight tags are control bytes: 0x02 opens a highlight, 0x01 closes it.
// Normalize them to [ ] so the same dictionary lines can be reused.
static std::string NormalizeFmtTags(const char* s) {
    std::string out(s);
    for (size_t i = 0; i < out.size(); ++i) {
        unsigned char c = (unsigned char)out[i];
        if (c == 0x02) out[i] = '[';
        else if (c == 0x01) out[i] = ']';
    }
    return out;
}

static void __cdecl Hooked_DrawFormatted(const char* s, void* a2, void* a3) {
    if (!s || !*s) { g_origDrawFmt(s, a2, a3); return; }

    if (false && g_fmtLog && g_seenFmt.size() < 500) {
        std::string k(s);
        if (g_seenFmt.find(k) == g_seenFmt.end()) {
            g_seenFmt[k] = 1;
            std::string out;
            for (size_t i = 0; i < k.size(); ++i) {
                unsigned char c = (unsigned char)k[i];
                if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
                else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
            }
            fprintf(g_fmtLog, "%s\n", out.c_str());
            fflush(g_fmtLog);
        }
    }

    std::string norm = NormalizeFmtTags(s);
    const std::wstring* ko = LookupDict(norm.c_str());
    if (ko) {
        std::wstring disp = StripBrackets(*ko);
        RenderWideToFramebuffer(disp.c_str());
        return;
    }
    if (HasNonAscii(s)) {
        std::wstring ws = Utf8ToWide(s);
        if (!ws.empty()) { std::wstring d = StripBrackets(ws); RenderWideToFramebuffer(d.c_str()); return; }
    }
    // LogUnmatched disabled in v15 for zero disk I/O stutter
    g_origDrawFmt(s, a2, a3);
}

static void InstallFmtHook() {
    uint8_t* target = (uint8_t*)ADDR_DRAW_FMT;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    if (memcmp(target, kExpected, 7) != 0) {
        LogMsg("[ERR] Unexpected prologue at DrawFormatted (0x%08X)\n", ADDR_DRAW_FMT);
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(g_trampFmt, sizeof(g_trampFmt), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampFmt, target, 7);
    g_trampFmt[7] = 0xE9;
    int32_t backRel = (int32_t)((target + 7) - (g_trampFmt + 12));
    memcpy(g_trampFmt + 8, &backRel, 4);
    g_origDrawFmt = (DrawFmtFn)(void*)g_trampFmt;

    VirtualProtect(target, 7, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_DrawFormatted - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    target[5] = 0x90;
    target[6] = 0x90;
    VirtualProtect(target, 7, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 7);

    fopen_s(&g_fmtLog, "tie95_fmt_strings.txt", "w");
    LogMsg("[OK] Installed formatted briefing text hook on 0x%08X!\n", ADDR_DRAW_FMT);
}

static void InstallHook() {
    uint8_t* target = (uint8_t*)ADDR_DRAW_STRING;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    if (memcmp(target, kExpected, 7) != 0) {
        LogMsg("[ERR] Unexpected prologue at 0x%08X\n", ADDR_DRAW_STRING);
        return;
    }

    DWORD oldProt = 0;
    VirtualProtect(g_trampoline, sizeof(g_trampoline), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampoline, target, 7);
    g_trampoline[7] = 0xE9;
    int32_t backRel = (int32_t)((target + 7) - (g_trampoline + 12));
    memcpy(g_trampoline + 8, &backRel, 4);
    g_origDrawString = (DrawStringFn)(void*)g_trampoline;

    VirtualProtect(target, 7, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_DrawString - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    target[5] = 0x90;
    target[6] = 0x90;
    VirtualProtect(target, 7, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 7);

    LogMsg("[OK] Installed Korean TTF hook on DrawString (0x%08X)!\n", ADDR_DRAW_STRING);
}


static void DumpFlightCallersAndDataPtrs() {
    // 1) Scan .data/.rdata/.bss (0x00580000..0x006C0000) for pointers to FlightDrawChar functions
    uint32_t targets[] = { 0x00479430u, 0x00479710u, 0x0047B240u };
    const char* names[] = { "FlightDrawChar16_A", "FlightDrawChar16_B", "FlightDrawChar8_A" };
    int hits = 0;
    uint8_t* p = (uint8_t*)0x00580000u;
    uint8_t* end = (uint8_t*)0x006C0000u;
    MEMORY_BASIC_INFORMATION mbi;
    while (p < end) {
        if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0) break;
        if (mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            uint8_t* s = (uint8_t*)mbi.BaseAddress;
            uint8_t* e = s + mbi.RegionSize;
            if (s < p) s = p;
            if (e > end) e = end;
            for (uint8_t* q = s; q + 4 <= e; q += 4) {
                uint32_t v;
                memcpy(&v, q, 4);
                for (int t = 0; t < 3; ++t) {
                    if (v == targets[t]) {
                        LogMsg("[DATA_PTR] %s (0x%08X) stored at 0x%08X\n", names[t], v, (unsigned int)(uintptr_t)q);
                        ++hits;
                    }
                }
            }
        }
        p = (uint8_t*)mbi.BaseAddress + mbi.RegionSize;
    }
    LogMsg("[DONE] data ptr scan: %d hit(s)\n", hits);

    // 2) One-shot code dump of FlightMeasureStr caller regions
    struct Range { uint32_t start; uint32_t len; };
    Range ranges[] = {
        { 0x0041D6C0u, 0x0160u },
        { 0x0042DD20u, 0x0100u },
        { 0x0042F300u, 0x0140u },
        { 0x00453480u, 0x0700u },
        { 0x00457400u, 0x0100u },
        { 0x00463D80u, 0x01C0u },
        { 0x00465540u, 0x00C0u },
    };
    FILE* bf = NULL;
    fopen_s(&bf, "tie95_flight_callers.bin", "wb");
    if (bf) {
        for (size_t i = 0; i < sizeof(ranges)/sizeof(ranges[0]); ++i) {
            fwrite(&ranges[i].start, 4, 1, bf);
            fwrite(&ranges[i].len, 4, 1, bf);
            fwrite((void*)ranges[i].start, 1, ranges[i].len, bf);
        }
        fclose(bf);
        LogMsg("[OK] Wrote tie95_flight_callers.bin (7 caller regions)\n");
    }
}

static DWORD WINAPI InitThread(LPVOID) {
    uint8_t* target = (uint8_t*)ADDR_DRAW_STRING;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    for (int i = 0; i < 100; ++i) {
        if (memcmp(target, kExpected, 7) == 0) {
            LoadDictionary();
            InstallHook();
            InstallFmtHook();
            DumpFlightCallersAndDataPtrs();
            // FlightMeasureStr hook stays disabled so xwa_ddraw_d3d11 stays 100% stable.
            return 0;
        }
        Sleep(100);
    }
    LogMsg("[ERR] Timeout waiting for SteamStub decrypt\n");
    return 0;
}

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
        fopen_s(&g_log, "tie95_korean_log.txt", "w");
        LogMsg("=== TIE95 Korean TTF Hook v15 (Clean: no FlightMeasureStr hook, no per-frame log spam) ===\n");
        InitializeCriticalSection(&g_dsCS);
        g_dsCSInit = true;
        LogMsg("=== TIE95 Korean TTF Hook v20 (dsound.dll proxy + one-shot flight data/caller dump) ===\n");
        CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_flightLog) { fclose(g_flightLog); g_flightLog = NULL; }
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
