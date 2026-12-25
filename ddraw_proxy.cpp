// TIE95 Route A Probe v2 — Dumps decrypted font engine code (0x004B0E00..0x004B2000)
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

static DWORD WINAPI ProbeThread(LPVOID) {
    Sleep(1500);
    FILE* f = NULL;
    fopen_s(&f, "tie95_font_engine.bin", "wb");
    if (f) {
        fwrite((const void*)0x004B0E00, 1, 0x1200, f);
        fclose(f);
        LogMsg("[OK] Dumped 0x004B0E00 (0x1200 bytes) -> tie95_font_engine.bin\n");
    }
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
        if (LoadOriginalDDraw()) {
            CreateThread(NULL, 0, ProbeThread, NULL, 0, NULL);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
