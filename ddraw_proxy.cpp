// TIE95 Route A v17 — Pure Pass-Through Test (NO hooks, NO LoadLibraryA, exact 20 forwarders in ddraw.def)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        FILE* f = NULL;
        fopen_s(&f, "tie95_korean_log.txt", "w");
        if (f) {
            fprintf(f, "=== TIE95 v17 pure pass-through (exact 20 forwarders, NO hooks) ===\n");
            fclose(f);
        }
    }
    return TRUE;
}
