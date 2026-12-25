// TIE95 Route A v17 — Pure Pass-Through (20 exact native MSVC export forwarders, ZERO hooks)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

#pragma comment(linker, "/export:AcquireDDThreadLock=ddraw_orig.AcquireDDThreadLock,@1")
#pragma comment(linker, "/export:CompleteCreateSysmemSurface=ddraw_orig.CompleteCreateSysmemSurface,@2")
#pragma comment(linker, "/export:D3DParseUnknownCommand=ddraw_orig.D3DParseUnknownCommand,@3")
#pragma comment(linker, "/export:DDGetAttachedSurfaceLcl=ddraw_orig.DDGetAttachedSurfaceLcl,@4")
#pragma comment(linker, "/export:DDInternalLock=ddraw_orig.DDInternalLock,@5")
#pragma comment(linker, "/export:DDInternalUnlock=ddraw_orig.DDInternalUnlock,@6")
#pragma comment(linker, "/export:DSoundHelp=ddraw_orig.DSoundHelp,@7")
#pragma comment(linker, "/export:DirectDrawCreate=ddraw_orig.DirectDrawCreate,@8")
#pragma comment(linker, "/export:DirectDrawCreateClipper=ddraw_orig.DirectDrawCreateClipper,@9")
#pragma comment(linker, "/export:DirectDrawCreateEx=ddraw_orig.DirectDrawCreateEx,@10")
#pragma comment(linker, "/export:DirectDrawEnumerateA=ddraw_orig.DirectDrawEnumerateA,@11")
#pragma comment(linker, "/export:DirectDrawEnumerateExA=ddraw_orig.DirectDrawEnumerateExA,@12")
#pragma comment(linker, "/export:DirectDrawEnumerateExW=ddraw_orig.DirectDrawEnumerateExW,@13")
#pragma comment(linker, "/export:DirectDrawEnumerateW=ddraw_orig.DirectDrawEnumerateW,@14")
#pragma comment(linker, "/export:GetDDSurfaceLocal=ddraw_orig.GetDDSurfaceLocal,@17")
#pragma comment(linker, "/export:GetOLEThunkData=ddraw_orig.GetOLEThunkData,@18")
#pragma comment(linker, "/export:GetSurfaceFromDC=ddraw_orig.GetSurfaceFromDC,@19")
#pragma comment(linker, "/export:RegisterSpecialCase=ddraw_orig.RegisterSpecialCase,@20")
#pragma comment(linker, "/export:ReleaseDDThreadLock=ddraw_orig.ReleaseDDThreadLock,@21")
#pragma comment(linker, "/export:SetAppCompatData=ddraw_orig.SetAppCompatData,@22")

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        FILE* f = NULL;
        fopen_s(&f, "tie95_korean_log.txt", "w");
        if (f) {
            fprintf(f, "=== TIE95 v17 pure pass-through (20 exact native forwarders, ZERO hooks) ===\n");
            fclose(f);
        }
    }
    return TRUE;
}
