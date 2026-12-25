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

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

static HMODULE g_orig = NULL;
static FILE* g_log = NULL;

static FARPROC g_fn_DirectDrawCreate       = NULL;
static FARPROC g_fn_DirectDrawCreateEx     = NULL;
static FARPROC g_fn_DirectDrawEnumerateA   = NULL;
static FARPROC g_fn_AcquireDDThreadLock    = NULL;
static FARPROC g_fn_D3DParseUnknownCommand = NULL;
static FARPROC g_fn_DDInternalLock         = NULL;
static FARPROC g_fn_DDInternalUnlock       = NULL;
static FARPROC g_fn_ReleaseDDThreadLock    = NULL;

#define ADDR_DRAW_STRING   0x004B1CA0u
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

static bool LoadOriginalDDraw() {
    if (g_orig) return true;
    char path[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (slash) *(slash + 1) = '\0';
    strcat_s(path, "ddraw_orig.dll");
    g_orig = LoadLibraryA(path);
    if (!g_orig) return false;
    g_fn_DirectDrawCreate       = GetProcAddress(g_orig, "DirectDrawCreate");
    g_fn_DirectDrawCreateEx     = GetProcAddress(g_orig, "DirectDrawCreateEx");
    g_fn_DirectDrawEnumerateA   = GetProcAddress(g_orig, "DirectDrawEnumerateA");
    g_fn_AcquireDDThreadLock    = GetProcAddress(g_orig, "AcquireDDThreadLock");
    g_fn_D3DParseUnknownCommand = GetProcAddress(g_orig, "D3DParseUnknownCommand");
    g_fn_DDInternalLock         = GetProcAddress(g_orig, "DDInternalLock");
    g_fn_DDInternalUnlock       = GetProcAddress(g_orig, "DDInternalUnlock");
    g_fn_ReleaseDDThreadLock    = GetProcAddress(g_orig, "ReleaseDDThreadLock");
    return true;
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

    if (!screen || pitch <= 0 || !ws || !*ws) return;

    int fontH = 14;
    if (font) {
        int h = *(short*)(font + 0x0E);
        if (h >= 8 && h <= 36) fontH = h;
    }

    HFONT hf = GetKoreanFont(fontH);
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

    // 1) Look up exact line in external korean_dict.tsv
    auto it = g_dict.find(s);
    if (it != g_dict.end()) {
        RenderWideToFramebuffer(it->second.c_str());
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

    // 3) Original ASCII rendering
    g_origDrawString(s);
}

static void FindFlightPointers() {
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    struct { const char* name; uint32_t va; } funcs[] = {
        {"FlightDrawChar16_A", 0x00479430u},
        {"FlightDrawChar16_B", 0x00479710u},
        {"FlightDrawChar8_A",  0x0047B240u},
        {"FlightDrawChar8_B",  0x0047B6F0u},
    };
    for (int f = 0; f < 4; ++f) {
        uint32_t needle = funcs[f].va;
        int hits = 0;
        for (size_t i = 0; i + 4 <= textSize; ++i) {
            uint32_t val;
            memcpy(&val, textStart + i, 4);
            if (val == needle) {
                uint32_t va = (uint32_t)(0x00401000u + i);
                LogMsg("[PTR_REF] %-18s (0x%08X) at 0x%08X  bytes:", funcs[f].name, needle, va);
                size_t a = (i >= 8) ? i - 8 : 0;
                size_t b = (i + 16 <= textSize) ? i + 16 : textSize;
                for (size_t k = a; k < b; ++k) LogMsg(" %02X", textStart[k]);
                LogMsg("\n");
                if (++hits >= 12) break;
            }
        }
    }
    // Also dump 64 bytes around the first 2 callers of FlightMeasureStr (0x0041D6D8, 0x0042DD48)
    uint32_t callers[] = {0x0041D6D8u, 0x0042DD48u};
    for (int c = 0; c < 2; ++c) {
        LogMsg("[AROUND_MEASURE] 0x%08X:", callers[c]);
        uint8_t* p = (uint8_t*)(callers[c] - 16);
        for (int k = 0; k < 48; ++k) LogMsg(" %02X", p[k]);
        LogMsg("\n");
    }
    LogMsg("[DONE] Flight pointer scan complete.\n");
}

static void FindFlightStringCallers() {
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    struct { const char* name; uint32_t target; } funcs[] = {
        {"FlightDrawChar16_A", 0x00479430u},
        {"FlightDrawChar16_B", 0x00479710u},
        {"FlightDrawChar8_A",  0x0047B240u},
        {"FlightMeasureStr",   0x004894B0u},
    };
    for (int f = 0; f < 4; ++f) {
        int hits = 0;
        for (size_t i = 0; i + 5 <= textSize; ++i) {
            if (textStart[i] == 0xE8) {
                int32_t rel;
                memcpy(&rel, textStart + i + 1, 4);
                uint32_t caller = (uint32_t)(0x00401000u + i);
                uint32_t dst = caller + 5 + (uint32_t)rel;
                if (dst == funcs[f].target) {
                    LogMsg("[CALL] %-18s called from 0x%08X\n", funcs[f].name, caller);
                    if (++hits >= 16) break;
                }
            }
        }
    }
    LogMsg("[DONE] Caller scan complete.\n");
}

static void DumpFlightEngine() {
    // Dump 0x00479400..0x00479900 (2 sites), 0x0047B200..0x0047B850 (2 sites), 0x00489480..0x00489580 (measure)
    struct { const char* file; uint32_t va; size_t sz; } dumps[] = {
        {"tie95_flight_a.bin", 0x00479400u, 0x0500u},
        {"tie95_flight_b.bin", 0x0047B200u, 0x0650u},
        {"tie95_flight_c.bin", 0x00489480u, 0x0100u},
    };
    for (int i = 0; i < 3; ++i) {
        FILE* f = NULL;
        fopen_s(&f, dumps[i].file, "wb");
        if (f) {
            fwrite((const void*)dumps[i].va, 1, dumps[i].sz, f);
            fclose(f);
            LogMsg("[OK] Dumped %s (0x%08X, %u bytes)\n", dumps[i].file, dumps[i].va, (unsigned)dumps[i].sz);
        }
    }
}

static void ScanFlightFontXrefs() {
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    struct { const char* name; uint32_t va; } targets[] = {
        {"ACTIVE_FNT", 0x00592648u},
    };
    for (size_t t = 0; t < 1; ++t) {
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
                if (++hits >= 40) break;
            }
        }
    }
    LogMsg("[DONE] Flight font xref scan complete.\n");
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

static DWORD WINAPI InitThread(LPVOID) {
    uint8_t* target = (uint8_t*)ADDR_DRAW_STRING;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    for (int i = 0; i < 100; ++i) {
        if (memcmp(target, kExpected, 7) == 0) {
            LoadDictionary();
            InstallHook();
            FindFlightPointers();
            return 0;
        }
        Sleep(100);
    }
    LogMsg("[ERR] Timeout waiting for SteamStub decrypt\n");
    return 0;
}

extern "C" {
    __declspec(naked) void __stdcall Proxy_DirectDrawCreate()       { __asm { jmp g_fn_DirectDrawCreate } }
    __declspec(naked) void __stdcall Proxy_DirectDrawCreateEx()     { __asm { jmp g_fn_DirectDrawCreateEx } }
    __declspec(naked) void __stdcall Proxy_DirectDrawEnumerateA()   { __asm { jmp g_fn_DirectDrawEnumerateA } }
    __declspec(naked) void __stdcall Proxy_AcquireDDThreadLock()    { __asm { jmp g_fn_AcquireDDThreadLock } }
    __declspec(naked) void __stdcall Proxy_D3DParseUnknownCommand() { __asm { jmp g_fn_D3DParseUnknownCommand } }
    __declspec(naked) void __stdcall Proxy_DDInternalLock()         { __asm { jmp g_fn_DDInternalLock } }
    __declspec(naked) void __stdcall Proxy_DDInternalUnlock()       { __asm { jmp g_fn_DDInternalUnlock } }
    __declspec(naked) void __stdcall Proxy_ReleaseDDThreadLock()    { __asm { jmp g_fn_ReleaseDDThreadLock } }
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        fopen_s(&g_log, "tie95_korean_log.txt", "w");
        LogMsg("=== TIE95 Korean TTF Hook v8 (Find FlightDrawChar Function Pointers & FlightDrawString) ===\n");
        if (LoadOriginalDDraw()) {
            CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
