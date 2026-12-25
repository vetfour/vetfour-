// TIE95 (1998 remastered) Route A v3 — REAL Korean TTF Hook (Malgun Gothic / GDI)
// Hooks LFD DrawString (0x004B1CA0) after SteamStub decrypts .text.
// Renders UTF-8 Korean (and built-in menu test phrases) directly onto the 8-bit framebuffer.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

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

// Verified runtime addresses from tie95_korean_log.txt & tie95_font_engine.bin
#define ADDR_DRAW_STRING   0x004B1CA0u
#define ADDR_TEXT_COLOR    0x00665B40u  // short
#define ADDR_CURSOR_X      0x00665B44u  // short
#define ADDR_CUR_FONT_PTR  0x00665B48u  // void*
#define ADDR_CURSOR_Y      0x00665B50u  // short
#define ADDR_SCREEN_PITCH  0x006B0DD2u  // short
#define ADDR_SCREEN_BUF    0x006B0DE0u  // uint8_t*

typedef void (__cdecl *DrawStringFn)(const char* s);
static DrawStringFn g_origDrawString = NULL;
static uint8_t g_trampoline[32];

static HDC g_memDC = NULL;
static HFONT g_fonts[40] = {0};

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

static HFONT GetKoreanFont(int pxHeight) {
    if (pxHeight < 8) pxHeight = 8;
    if (pxHeight > 36) pxHeight = 36;
    if (!g_memDC) {
        g_memDC = CreateCompatibleDC(NULL);
    }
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

struct DemoMap {
    const char* en;
    const wchar_t* ko;
};

// Built-in instant visual verification on unmodified original TIETEXT0.LFD
static const DemoMap kDemoMenu[] = {
    {"New Battle",          L"새 전투 시작"},
    {"Continue Battle",     L"전투 이어하기"},
    {"Change Battles",      L"전투 변경"},
    {"Training Simulator",  L"훈련 시뮬레이터"},
    {"Combat Chamber",      L"전투 훈련실"},
    {"Tech Room",           L"기술실"},
    {"Film Room",           L"영상실"},
    {"Custom Mission",      L"사용자 미션"},
    {"Register",            L"파일럿 등록"},
    {"Quit to Windows",     L"윈도우로 종료"},
    {"Delete Pilot",        L"파일럿 삭제"},
    {"Modify Pilot",        L"파일럿 수정"},
    {"Next Page",           L"다음 페이지"},
    {"Cancel",              L"취소"},
    {"OK",                  L"확인"},
    {"Easy",                L"쉬움"},
    {"Medium",              L"보통"},
    {"Hard",                L"어려움"},
    {"AFTERMATH OF HOTH",   L"호스 전투의 여파"},
};

static void RenderWideToFramebuffer(const wchar_t* ws) {
    uint8_t* screen = *(uint8_t**)ADDR_SCREEN_BUF;
    short pitch     = *(short*)ADDR_SCREEN_PITCH;
    short curX      = *(short*)ADDR_CURSOR_X;
    short curY      = *(short*)ADDR_CURSOR_Y;
    uint8_t color   = (uint8_t)(*(short*)ADDR_TEXT_COLOR);
    uint8_t* font   = *(uint8_t**)ADDR_CUR_FONT_PTR;

    if (!screen || pitch <= 0) return;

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
    bmi.bmiHeader.biHeight      = -bmpH; // top-down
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
            if ((srcRow[x] & 0x00FFFFFFu) != 0) {
                dstRow[dx] = color;
            }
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

    // 1) Built-in demo map for instant Korean TTF verification
    for (size_t i = 0; i < sizeof(kDemoMenu) / sizeof(kDemoMenu[0]); ++i) {
        if (strcmp(s, kDemoMenu[i].en) == 0) {
            RenderWideToFramebuffer(kDemoMenu[i].ko);
            return;
        }
    }

    // 2) Any UTF-8 Korean string from patched LFD / STRINGS / TIE files
    if (HasNonAscii(s)) {
        wchar_t wbuf[512];
        int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, wbuf, 512);
        if (n > 1) {
            RenderWideToFramebuffer(wbuf);
            return;
        }
    }

    // 3) Original ASCII rendering untouched
    g_origDrawString(s);
}

static void InstallHook() {
    uint8_t* target = (uint8_t*)ADDR_DRAW_STRING;
    // Expected prologue: 83 EC 34 53 55 56 57 (7 bytes, exact, no relocations)
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    if (memcmp(target, kExpected, 7) != 0) {
        LogMsg("[ERR] Unexpected prologue at 0x%08X: %02X %02X %02X %02X %02X %02X %02X\n",
               ADDR_DRAW_STRING, target[0], target[1], target[2], target[3],
               target[4], target[5], target[6]);
        return;
    }

    // Prepare RWX trampoline: 7 original bytes + JMP (target+7)
    DWORD oldProt = 0;
    VirtualProtect(g_trampoline, sizeof(g_trampoline), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampoline, target, 7);
    g_trampoline[7] = 0xE9;
    int32_t backRel = (int32_t)((target + 7) - (g_trampoline + 12));
    memcpy(g_trampoline + 8, &backRel, 4);
    g_origDrawString = (DrawStringFn)(void*)g_trampoline;

    // Patch target: JMP Hooked_DrawString + 2 NOPs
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
               InstallHook();
               return 0;
           }
           Sleep(100);
       }
       InstallHook();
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
        LogMsg("=== TIE95 Korean TTF Hook v3 ===\n");
        if (LoadOriginalDDraw()) {
            CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
