// TIE95 (1998 remastered) Route A Proxy DLL — Stage 2C Runtime Probe & Passthrough
// 1) Forwards all 8 exports to ddraw_orig.dll (the renamed GOG wrapper).
// 2) After SteamStub decrypts .text in memory, scans .text for xrefs to
//    MICRO64.FNT, TINY64.FNT, MICRO.FNT, TINY.FNT, font6, font8, font12, font18
//    and writes exact runtime VAs to tie95_korean_log.txt.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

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
    if (!g_orig) {
        LogMsg("[ERR] Failed to load ddraw_orig.dll (err=%lu)\n", GetLastError());
        return false;
    }
    g_fn_DirectDrawCreate       = GetProcAddress(g_orig, "DirectDrawCreate");
    g_fn_DirectDrawCreateEx     = GetProcAddress(g_orig, "DirectDrawCreateEx");
    g_fn_DirectDrawEnumerateA   = GetProcAddress(g_orig, "DirectDrawEnumerateA");
    g_fn_AcquireDDThreadLock    = GetProcAddress(g_orig, "AcquireDDThreadLock");
    g_fn_D3DParseUnknownCommand = GetProcAddress(g_orig, "D3DParseUnknownCommand");
    g_fn_DDInternalLock         = GetProcAddress(g_orig, "DDInternalLock");
    g_fn_DDInternalUnlock       = GetProcAddress(g_orig, "DDInternalUnlock");
    g_fn_ReleaseDDThreadLock    = GetProcAddress(g_orig, "ReleaseDDThreadLock");
    LogMsg("[OK] Loaded ddraw_orig.dll at %p\n", g_orig);
    return true;
}

struct TargetRef {
    const char* name;
    uint32_t va;
};

static const TargetRef kTargets[] = {
    {"MICRO64.FNT", 0x004E01F0},
    {"TINY64.FNT",  0x004E01FC},
    {"MICRO.FNT",   0x004E0208},
    {"TINY.FNT",    0x004E0214},
    {"STRINGS.DAT", 0x004E0228},
    {"font12",      0x004EB938},
    {"font18",      0x004EB940},
    {"font6",       0x004EB948},
    {"font8",       0x004EB950},
};

static DWORD WINAPI ProbeThread(LPVOID) {
    // Wait briefly so SteamStub finishes decrypting .text in memory
    Sleep(1500);

    uint8_t* base = (uint8_t*)GetModuleHandleA(NULL);
    uint8_t* textStart = base + 0x1000;   // .text VA = 0x00401000
    size_t   textSize  = 0x000DA860;      // .text vsize

    LogMsg("[INFO] Module base = %p\n", base);
    LogMsg("[INFO] .text first 16 bytes: ");
    for (int i = 0; i < 16; ++i) LogMsg("%02X ", textStart[i]);
    LogMsg("\n");

    // Verify if SteamStub decrypted .text (expected 55 8B EC prologues > 0)
    int prologues = 0;
    for (size_t i = 0; i + 3 < textSize; ++i) {
        if (textStart[i] == 0x55 && textStart[i+1] == 0x8B && textStart[i+2] == 0xEC)
            ++prologues;
    }
    LogMsg("[INFO] Decrypted function prologues (55 8B EC) count = %d\n", prologues);

    for (size_t t = 0; t < sizeof(kTargets) / sizeof(kTargets[0]); ++t) {
        uint32_t needle = kTargets[t].va;
        int hits = 0;
        for (size_t i = 0; i + 4 <= textSize; ++i) {
            uint32_t val;
            memcpy(&val, textStart + i, 4);
            if (val == needle) {
                uint32_t xrefVA = (uint32_t)(uintptr_t)(textStart + i);
                LogMsg("[XREF] %-12s (0x%08X) referenced at 0x%08X  bytes:",
                       kTargets[t].name, needle, xrefVA);
                size_t dumpStart = (i >= 16) ? i - 16 : 0;
                size_t dumpEnd = (i + 32 <= textSize) ? i + 32 : textSize;
                for (size_t k = dumpStart; k < dumpEnd; ++k) LogMsg(" %02X", textStart[k]);
                LogMsg("\n");
                if (++hits >= 8) break;
            }
        }
        if (hits == 0) LogMsg("[XREF] %-12s (0x%08X) no direct imm32 xref\n", kTargets[t].name, needle);
    }
    LogMsg("[DONE] Runtime probe complete.\n");
    return 0;
}

// Forwarders (MSVC x86 naked jmp — zero stack overhead, preserves all calling conventions)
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
        LogMsg("=== TIE95 Route A Proxy Probe Started ===\n");
        if (LoadOriginalDDraw()) {
            CreateThread(NULL, 0, ProbeThread, NULL, 0, NULL);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
