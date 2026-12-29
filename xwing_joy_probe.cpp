// X-Wing (XWING95 / Collector's Series, 1998) joystick probe — dsound.dll proxy (x86)
// Purpose: find out why the SideWinder joystick is not detected in X-WING95.EXE and serve it
// through the same approach used for TIE95 (v47 filter + v61 DirectInput bridge).
//
// Works without any hard-coded game addresses:
//   * DINPUT.dll!DirectInputCreateA is found by scanning the main module for the pointer.
//   * MUSIC.dll!joyGetNumDevs / joyGetDevCapsA / joyGetPosEx are found the same way.
//   * Each scanned slot is re-checked for a few seconds so late copies (game .data slots)
//     are patched too.
//
// Log: xwing_joy_log.txt (next to the game exe, i.e. current directory)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <mmsystem.h>
#include <dinput.h>

static HMODULE g_ds = NULL;
static FILE* g_log = NULL;

static FARPROC g_fn_DirectSoundCreate = NULL;
static FARPROC g_fn_DirectSoundEnumerateA = NULL;
static FARPROC g_fn_DirectSoundEnumerateW = NULL;
static FARPROC g_fn_DirectSoundCreate8 = NULL;
static FARPROC g_fn_DirectSoundCaptureCreate = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumA = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumW = NULL;

static void LogMsg(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}

static void LoadSystemDSound() {
    if (g_ds) return;
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dsound.dll");
    g_ds = LoadLibraryA(path);
    if (!g_ds) { LogMsg("[DS] system dsound.dll load failed (%lu)\n", GetLastError()); return; }
    g_fn_DirectSoundCreate = GetProcAddress(g_ds, "DirectSoundCreate");
    g_fn_DirectSoundEnumerateA = GetProcAddress(g_ds, "DirectSoundEnumerateA");
    g_fn_DirectSoundEnumerateW = GetProcAddress(g_ds, "DirectSoundEnumerateW");
    g_fn_DirectSoundCreate8 = GetProcAddress(g_ds, "DirectSoundCreate8");
    g_fn_DirectSoundCaptureCreate = GetProcAddress(g_ds, "DirectSoundCaptureCreate");
    g_fn_DirectSoundCaptureEnumA = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateA");
    g_fn_DirectSoundCaptureEnumW = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateW");
}

static void EnsureDS() {
    if (!g_ds) LoadSystemDSound();
}

// ---------------------------------------------------------------------------
// generic: replace every dword equal to oldPtr inside a module image
// ---------------------------------------------------------------------------
static int PatchPointerInModule(HMODULE hMod, void* oldPtr, void* newPtr, const char* tag) {
    if (!hMod || !oldPtr) return -1;
    uint8_t* base = (uint8_t*)hMod;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return -1;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return -1;
    uint8_t* end = base + nt->OptionalHeader.SizeOfImage;
    int patched = 0;
    uint8_t* p = base;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(p, &mbi, sizeof(mbi))) break;
        uint8_t* regionEnd = (uint8_t*)mbi.BaseAddress + mbi.RegionSize;
        if (regionEnd > end) regionEnd = end;
        if (mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            for (uint8_t* q = p; q + 4 <= regionEnd; q += 4) {
                if (*(uint32_t*)q == (uint32_t)(uintptr_t)oldPtr) {
                    DWORD oldProt = 0;
                    if (VirtualProtect(q, 4, PAGE_READWRITE, &oldProt)) {
                        *(uint32_t*)q = (uint32_t)(uintptr_t)newPtr;
                        VirtualProtect(q, 4, oldProt, &oldProt);
                        ++patched;
                        LogMsg("[%s] patched slot 0x%08X (old=%p)\n", tag, (uint32_t)(uintptr_t)q, oldPtr);
                    }
                }
            }
        }
        p = regionEnd;
    }
    return patched;
}

// ---------------------------------------------------------------------------
// Razer / virtual pad filtering (same rules as TIE95 v47)
// ---------------------------------------------------------------------------
static bool StrHasWord(const char* s, const char* w) {
    if (!s || !w) return false;
    char low[256]; int k = 0;
    for (; s[k] && k < 255; ++k) {
        char c = s[k];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        low[k] = c;
    }
    low[k] = 0;
    return strstr(low, w) != NULL;
}

static bool IsRazerVirtualName(const char* a, const char* b) {
    if (StrHasWord(a, "sidewinder") || StrHasWord(b, "sidewinder")) return false;
    return StrHasWord(a, "razer") || StrHasWord(b, "razer") ||
           StrHasWord(a, "huntsman") || StrHasWord(b, "huntsman") ||
           StrHasWord(a, "xbox 360") || StrHasWord(b, "xbox 360");
}

// ---------------------------------------------------------------------------
// DirectInput
// ---------------------------------------------------------------------------
typedef HRESULT (WINAPI *DirectInputCreateAFn)(HINSTANCE, DWORD, void**, void*);
static DirectInputCreateAFn g_orig_DirectInputCreateA = NULL;
static void* g_diVtable[8] = {0};
static void* g_orig_DiEnum = NULL;
static void* g_orig_DiCreateDevice = NULL;
static bool g_diVtHookDone = false;

struct DiEnumCtx { void* cb; void* ref; };

// Only joystick/gamepad-type devices may be filtered. Keyboards and mice must never be skipped
// (v2 fix: the Razer Huntsman keyboard was being dropped by the name filter -> ESC dead).
static bool IsGameControllerType(DWORD t) {
    DWORD k = t & 0xFF;
    if (k >= 4 && k <= 7) return true;          // DirectInput 7: joystick, gamepad, driving, flight
    if (k >= 0x14 && k <= 0x19) return true;    // DirectInput 8: joystick .. flight
    return false;
}

static BOOL CALLBACK DiEnumFilterCb(LPCDIDEVICEINSTANCEA inst, LPVOID ref) {
    if (!inst) return DIENUM_CONTINUE;
    DiEnumCtx* ctx = (DiEnumCtx*)ref;
    bool skip = IsGameControllerType(inst->dwDevType) &&
                IsRazerVirtualName(inst->tszInstanceName, inst->tszProductName);
    LogMsg("[DI-ENUM] type=0x%08X name='%s' product='%s'%s\n",
           inst->dwDevType, inst->tszInstanceName, inst->tszProductName, skip ? "  -> SKIP" : "");
    if (skip) return DIENUM_CONTINUE;
    if (ctx && ctx->cb) return ((LPDIENUMDEVICESCALLBACKA)ctx->cb)(inst, ctx->ref);
    return DIENUM_CONTINUE;
}

static const GUID g_guidSysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static void HookKeyboardDevice(void* dev);

static HRESULT STDMETHODCALLTYPE Hooked_DiCreateDevice(void* self, const GUID* rguid, void** out, void* outer) {
    if (rguid) {
        LogMsg("[DI] CreateDevice guid={%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}\n",
               (unsigned)rguid->Data1, rguid->Data2, rguid->Data3,
               rguid->Data4[0], rguid->Data4[1], rguid->Data4[2], rguid->Data4[3],
               rguid->Data4[4], rguid->Data4[5], rguid->Data4[6], rguid->Data4[7]);
    } else {
        LogMsg("[DI] CreateDevice guid=NULL\n");
    }
    if (!g_orig_DiCreateDevice) return E_FAIL;
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, const GUID*, void**, void*))g_orig_DiCreateDevice)(self, rguid, out, outer);
    LogMsg("[DI] CreateDevice hr=0x%08X dev=%p\n", (unsigned)hr, out ? *out : NULL);
    if (SUCCEEDED(hr) && out && *out && rguid && memcmp(rguid, &g_guidSysKeyboard, sizeof(GUID)) == 0) {
        HookKeyboardDevice(*out);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hooked_DiEnumDevices(void* self, DWORD devType, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD flags) {
    DiEnumCtx ctx = { (void*)cb, ref };
    LogMsg("[DI] EnumDevices type=0x%08X flags=0x%08X\n", devType, flags);
    if (!g_orig_DiEnum) return E_FAIL;
    return ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPDIENUMDEVICESCALLBACKA, LPVOID, DWORD))g_orig_DiEnum)(self, devType, DiEnumFilterCb, &ctx, flags);
}

static void HookDirectInputObject(void* obj) {
    if (!obj || g_diVtHookDone) return;
    void** vt = *(void***)obj;
    if (!vt) return;
    memcpy(g_diVtable, vt, sizeof(g_diVtable));
    g_orig_DiEnum = g_diVtable[4];          // IDirectInput::EnumDevices
    g_orig_DiCreateDevice = g_diVtable[3];  // IDirectInput::CreateDevice
    g_diVtable[4] = (void*)Hooked_DiEnumDevices;
    g_diVtable[3] = (void*)Hooked_DiCreateDevice;
    DWORD oldProt = 0;
    if (VirtualProtect(obj, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        *(void***)obj = g_diVtable;
        VirtualProtect(obj, sizeof(void*), oldProt, &oldProt);
        g_diVtHookDone = true;
        LogMsg("[DI] IDirectInput vtable hooked (orig EnumDevices=%p)\n", g_orig_DiEnum);
    }
}

// ---- v3: log the keyboard device calls (the game creates GUID_SysKeyboard via CreateDevice) ----
static void* g_kbdVt[20] = {0};
static void* g_kbdOrig[20] = {0};
static bool g_kbdHookDone = false;
static int g_kbdStateCalls = 0;

static HRESULT STDMETHODCALLTYPE Hk_Acquire(void* self) {
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*))g_kbdOrig[7])(self);
    LogMsg("[KBD] Acquire hr=0x%08X\n", (unsigned)hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE Hk_Unacquire(void* self) {
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*))g_kbdOrig[8])(self);
    LogMsg("[KBD] Unacquire hr=0x%08X\n", (unsigned)hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE Hk_SetDataFormat(void* self, const void* df) {
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, const void*))g_kbdOrig[11])(self, df);
    LogMsg("[KBD] SetDataFormat hr=0x%08X\n", (unsigned)hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE Hk_SetCooperativeLevel(void* self, HWND hwnd, DWORD flags) {
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, HWND, DWORD))g_kbdOrig[13])(self, hwnd, flags);
    LogMsg("[KBD] SetCooperativeLevel hwnd=%p flags=0x%08X hr=0x%08X\n", hwnd, (unsigned)flags, (unsigned)hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE Hk_GetDeviceState(void* self, DWORD cb, LPVOID data) {
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPVOID))g_kbdOrig[9])(self, cb, data);
    ++g_kbdStateCalls;
    if (g_kbdStateCalls <= 5 || (g_kbdStateCalls % 2000) == 0) {
        unsigned char esc = (data && cb > 1) ? ((unsigned char*)data)[1] : 0;
        LogMsg("[KBD] GetDeviceState #%d hr=0x%08X escByte=0x%02X\n", g_kbdStateCalls, (unsigned)hr, esc);
    }
    return hr;
}

static void HookKeyboardDevice(void* dev) {
    if (!dev || g_kbdHookDone) return;
    void** vt = *(void***)dev;
    if (!vt) return;
    memcpy(g_kbdVt, vt, sizeof(g_kbdVt));
    memcpy(g_kbdOrig, vt, sizeof(g_kbdOrig));
    g_kbdVt[7] = (void*)Hk_Acquire;
    g_kbdVt[8] = (void*)Hk_Unacquire;
    g_kbdVt[9] = (void*)Hk_GetDeviceState;
    g_kbdVt[11] = (void*)Hk_SetDataFormat;
    g_kbdVt[13] = (void*)Hk_SetCooperativeLevel;
    DWORD oldProt = 0;
    if (VirtualProtect(dev, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        *(void***)dev = g_kbdVt;
        VirtualProtect(dev, sizeof(void*), oldProt, &oldProt);
        g_kbdHookDone = true;
        LogMsg("[KBD] keyboard device vtable hooked (dev=%p)\n", dev);
    }
}

static HRESULT WINAPI Hooked_DirectInputCreateA(HINSTANCE hinst, DWORD ver, void** ppDI, void* outer) {
    if (!g_orig_DirectInputCreateA) return E_FAIL;
    HRESULT hr = g_orig_DirectInputCreateA(hinst, ver, ppDI, outer);
    LogMsg("[DI] DirectInputCreateA ver=0x%08X hr=0x%08X ptr=%p\n", ver, (unsigned)hr, ppDI ? *ppDI : NULL);
    if (SUCCEEDED(hr) && ppDI && *ppDI) HookDirectInputObject(*ppDI);
    return hr;
}

static DWORD WINAPI DiHookThread(LPVOID) {
    for (int i = 0; i < 60000; ++i) {
        HMODULE h = GetModuleHandleA("dinput.dll");
        if (h) {
            void* fn = (void*)GetProcAddress(h, "DirectInputCreateA");
            if (fn) {
                int n = PatchPointerInModule(GetModuleHandleA(NULL), fn, (void*)Hooked_DirectInputCreateA, "DI-IAT");
                if (n > 0) {
                    g_orig_DirectInputCreateA = (DirectInputCreateAFn)fn;
                    LogMsg("[DI] IAT hook installed (%d slot)\n", n);
                    return 0;
                }
            }
        }
        Sleep(2);
    }
    LogMsg("[DI] timeout: DirectInputCreateA slot not found\n");
    return 0;
}

// ---------------------------------------------------------------------------
// WinMM joystick API (joyGetNumDevs / joyGetDevCapsA / joyGetPosEx)
// ---------------------------------------------------------------------------
typedef UINT (WINAPI *JoyNumDevsFn)(void);
typedef MMRESULT (WINAPI *JoyDevCapsAFn)(UINT, LPJOYCAPSA, UINT);
typedef MMRESULT (WINAPI *JoyPosExFn)(UINT, LPJOYINFOEX);
static JoyNumDevsFn g_orig_joyGetNumDevs = NULL;
static JoyDevCapsAFn g_orig_joyGetDevCapsA = NULL;
static JoyPosExFn g_orig_joyGetPosEx = NULL;
static UINT g_joyReal[16];
static int g_joyRealCount = 0;
static bool g_joyMapInit = false;

// ---- DirectInput bridge for the SideWinder ----
static void* g_swDev = NULL;
static int   g_swBridge = 0;   // 0 = untried, 1 = active, -1 = failed
static GUID  g_swGuid;
static bool  g_swGuidOk = false;
static DIDATAFORMAT g_swDf;
static DIOBJECTDATAFORMAT g_swObjs[44];

#ifndef DIDFT_OPTIONAL
#define DIDFT_OPTIONAL 0x80000000
#endif
static const GUID g_guidSwX      = { 0xA36D02E0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwY      = { 0xA36D02E1, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwZ      = { 0xA36D02E2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwRx     = { 0xA36D02F4, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwRy     = { 0xA36D02F5, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwRz     = { 0xA36D02E3, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwSlider = { 0xA36D02E4, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID g_guidSwPov    = { 0xA36D02F2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

static BOOL CALLBACK SwEnumCb(LPCDIDEVICEINSTANCEA inst, LPVOID) {
    if (!inst) return DIENUM_CONTINUE;
    LogMsg("[SWDI] enum '%s' / '%s' type=0x%08X\n", inst->tszInstanceName, inst->tszProductName, inst->dwDevType);
    if (StrHasWord(inst->tszInstanceName, "sidewinder") || StrHasWord(inst->tszProductName, "sidewinder")) {
        memcpy(&g_swGuid, &inst->guidInstance, sizeof(GUID));
        g_swGuidOk = true;
        return DIENUM_STOP;
    }
    return DIENUM_CONTINUE;
}

static void BuildSwDataFormat() {
    if (g_swDf.dwSize) return;
    int n = 0;
    DWORD ax = DIDFT_AXIS | DIDFT_OPTIONAL | DIDFT_ANYINSTANCE;
    g_swObjs[n].pguid = &g_guidSwX; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, lX); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwY; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, lY); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwZ; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, lZ); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwRx; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, lRx); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwRy; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, lRy); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwRz; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, lRz); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwSlider; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, rglSlider[0]); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    g_swObjs[n].pguid = &g_guidSwSlider; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, rglSlider[1]); g_swObjs[n].dwType = ax; g_swObjs[n].dwFlags = 0; ++n;
    for (int i = 0; i < 4; ++i) {
        g_swObjs[n].pguid = &g_guidSwPov; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, rgdwPOV[i]);
        g_swObjs[n].dwType = DIDFT_POV | DIDFT_OPTIONAL | DIDFT_ANYINSTANCE; g_swObjs[n].dwFlags = 0; ++n;
    }
    for (int i = 0; i < 32; ++i) {
        g_swObjs[n].pguid = NULL; g_swObjs[n].dwOfs = FIELD_OFFSET(DIJOYSTATE, rgbButtons[i]);
        g_swObjs[n].dwType = DIDFT_BUTTON | DIDFT_OPTIONAL | DIDFT_ANYINSTANCE; g_swObjs[n].dwFlags = 0; ++n;
    }
    g_swDf.dwSize = sizeof(DIDATAFORMAT);
    g_swDf.dwObjSize = sizeof(DIOBJECTDATAFORMAT);
    g_swDf.dwFlags = DIDF_ABSAXIS;
    g_swDf.dwDataSize = sizeof(DIJOYSTATE);
    g_swDf.dwNumObjs = n;
    g_swDf.rgodf = g_swObjs;
}

static bool InitSideWinderBridge() {
    if (g_swBridge) return g_swBridge == 1;
    g_swBridge = -1;
    if (!g_orig_DirectInputCreateA) { LogMsg("[SWDI] DirectInputCreateA not available yet\n"); return false; }
    BuildSwDataFormat();
    void* pdi = NULL;
    HRESULT hr = g_orig_DirectInputCreateA(GetModuleHandleA(NULL), 0x0700, &pdi, NULL);
    LogMsg("[SWDI] DirectInputCreate hr=0x%08X pdi=%p\n", (unsigned)hr, pdi);
    if (FAILED(hr) || !pdi) return false;
    void** vt = *(void***)pdi;
    HRESULT hr2 = ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPDIENUMDEVICESCALLBACKA, LPVOID, DWORD))vt[4])
        (pdi, 4 /* DI8DEVCLASS_GAMECTRL */, SwEnumCb, NULL, DIEDFL_ATTACHEDONLY);
    LogMsg("[SWDI] EnumDevices hr=0x%08X found=%d\n", (unsigned)hr2, (int)g_swGuidOk);
    if (!g_swGuidOk) return false;
    void* dev = NULL;
    hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, const GUID*, void**, void*))vt[3])(pdi, &g_swGuid, &dev, NULL);
    LogMsg("[SWDI] CreateDevice hr=0x%08X dev=%p\n", (unsigned)hr, dev);
    if (FAILED(hr) || !dev) return false;
    void** dvt = *(void***)dev;
    hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, const DIDATAFORMAT*))dvt[11])(dev, &g_swDf);
    LogMsg("[SWDI] SetDataFormat hr=0x%08X\n", (unsigned)hr);
    if (FAILED(hr)) return false;
    hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, HWND, DWORD))dvt[13])(dev, NULL, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
    LogMsg("[SWDI] SetCooperativeLevel hr=0x%08X\n", (unsigned)hr);
    hr = ((HRESULT (STDMETHODCALLTYPE*)(void*))dvt[7])(dev);
    LogMsg("[SWDI] Acquire hr=0x%08X\n", (unsigned)hr);
    g_swDev = dev;
    g_swBridge = 1;
    LogMsg("[SWDI] bridge ACTIVE dev=%p\n", dev);
    return true;
}

static void BuildJoyMap() {
    if (g_joyMapInit || !g_orig_joyGetDevCapsA) return;
    g_joyMapInit = true;
    static int tries = 0;
    bool logNow = (tries++ < 2);
    UINT total = g_orig_joyGetNumDevs ? g_orig_joyGetNumDevs() : 0;
    if (total > 16) total = 16;
    g_joyRealCount = 0;
    for (UINT i = 0; i < total; ++i) {
        JOYCAPSA caps; memset(&caps, 0, sizeof(caps));
        MMRESULT r = g_orig_joyGetDevCapsA(i, &caps, sizeof(caps));
        if (r == JOYERR_NOERROR) {
            bool skip = IsRazerVirtualName(caps.szPname, NULL) || (caps.wMid == 0x1532);
            if (logNow) LogMsg("[JOY] id=%u OK name='%s' mid=0x%04X pid=0x%04X%s\n", i, caps.szPname, (unsigned)caps.wMid, (unsigned)caps.wPid, skip ? "  -> SKIP" : "");
            if (!skip && g_joyRealCount < 16) g_joyReal[g_joyRealCount++] = i;
        } else if (logNow) {
            LogMsg("[JOY] id=%u caps err=%u\n", i, (unsigned)r);
        }
    }
}

static UINT WINAPI Hooked_JoyGetNumDevs(void) {
    if (!g_orig_joyGetNumDevs) return 0;
    UINT real = g_orig_joyGetNumDevs();
    BuildJoyMap();
    static int nlogs = 0;
    if (g_joyRealCount > 0) {
        if (nlogs++ < 8) LogMsg("[JOY] joyGetNumDevs real=%u filtered=%d\n", real, g_joyRealCount);
        return (UINT)g_joyRealCount;
    }
    if (g_orig_joyGetDevCapsA) {
        // diagnostic: list every slot the raw WinMM API reports (Razer pads included)
        static int listed = 0;
        if (listed < 2) {
            ++listed;
            UINT tot = real > 16 ? 16 : real;
            LogMsg("[JOY] raw list (%u):", real);
            for (UINT i = 0; i < tot; ++i) {
                JOYCAPSA c; memset(&c, 0, sizeof(c));
                if (g_orig_joyGetDevCapsA(i, &c, sizeof(c)) == JOYERR_NOERROR)
                    LogMsg(" [%u]='%s'(mid=0x%04X pid=0x%04X)", i, c.szPname, (unsigned)c.wMid, (unsigned)c.wPid);
                else LogMsg(" [%u]=err", i);
            }
            LogMsg("\n");
        }
    }
    if (InitSideWinderBridge()) {
        if (nlogs++ < 8) LogMsg("[JOY] joyGetNumDevs -> bridge device 0 (real=%u)\n", real);
        return 1;
    }
    if (nlogs++ < 8) LogMsg("[JOY] joyGetNumDevs real=%u filtered=0 (no bridge)\n", real);
    return real;
}

static MMRESULT WINAPI Hooked_JoyGetDevCapsA(UINT id, LPJOYCAPSA caps, UINT cb) {
    BuildJoyMap();
    if (g_joyRealCount == 0 && g_swBridge == 1) {
        if (id != 0) return JOYERR_UNPLUGGED;
        if (!caps || cb < sizeof(JOYCAPSA)) return JOYERR_PARMS;
        memset(caps, 0, cb);
        caps->wMid = 0x045E; caps->wPid = 0x001B;
        strcpy(caps->szPname, "SideWinder Force Feedback 2 Joystick");
        caps->wNumAxes = 4; caps->wNumButtons = 8;
        caps->wXmin = 0; caps->wXmax = 65535;
        caps->wYmin = 0; caps->wYmax = 65535;
        caps->wZmin = 0; caps->wZmax = 65535;
        caps->wRmin = 0; caps->wRmax = 65535;
        caps->wUmin = 0; caps->wUmax = 65535;
        caps->wVmin = 0; caps->wVmax = 65535;
        caps->wMaxAxes = 4; caps->wMaxButtons = 24;
        caps->wCaps = 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x40;
        caps->wPeriodMin = 10; caps->wPeriodMax = 1000;
        static int nlogc = 0;
        if (nlogc++ < 4) LogMsg("[SWDI] joyGetDevCapsA id=%u -> bridge caps\n", id);
        return JOYERR_NOERROR;
    }
    if (!g_orig_joyGetDevCapsA) return JOYERR_PARMS;
    UINT realId = id;
    if (g_joyRealCount > 0) realId = (id < (UINT)g_joyRealCount) ? g_joyReal[id] : 0xFFFF;
    if (realId == 0xFFFF) return JOYERR_PARMS;
    static int nlogs2 = 0;
    if (nlogs2++ < 8) LogMsg("[JOY] joyGetDevCapsA id=%u -> real=%u\n", id, realId);
    return g_orig_joyGetDevCapsA(realId, caps, cb);
}

static MMRESULT WINAPI Hooked_JoyGetPosEx(UINT id, LPJOYINFOEX info) {
    BuildJoyMap();
    if (g_joyRealCount == 0 && g_swBridge == 1) {
        if (id != 0 || !info) return JOYERR_PARMS;
        DIJOYSTATE js; memset(&js, 0, sizeof(js));
        void** dvt = *(void***)g_swDev;
        HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPVOID))dvt[9])(g_swDev, sizeof(js), &js);
        if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
            ((HRESULT (STDMETHODCALLTYPE*)(void*))dvt[7])(g_swDev);
            hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPVOID))dvt[9])(g_swDev, sizeof(js), &js);
        }
        static int nlogp = 0;
        static bool loggedFail = false;
        if (FAILED(hr)) {
            if (!loggedFail) { loggedFail = true; LogMsg("[SWDI] GetDeviceState failed hr=0x%08X\n", (unsigned)hr); }
            return JOYERR_UNPLUGGED;
        }
        if (nlogp < 4) {
            nlogp++;
            LogMsg("[SWDI] state x=%ld y=%ld z=%ld rx=%ld ry=%ld rz=%ld sl0=%ld sl1=%ld btn0=0x%02X pov0=%lu\n",
                   js.lX, js.lY, js.lZ, js.lRx, js.lRy, js.lRz, js.rglSlider[0], js.rglSlider[1], (unsigned)js.rgbButtons[0], (unsigned long)js.rgdwPOV[0]);
        }
        #define SW_SC(v) ((DWORD)(( (long)(v) < 0 ) ? ((long)(v) + 32768) : ( (long)(v) > 65535 ? 65535 : (long)(v) )))
        info->dwXpos = SW_SC(js.lX);
        info->dwYpos = SW_SC(js.lY);
        info->dwZpos = SW_SC(js.rglSlider[0]);
        info->dwRpos = SW_SC(js.lRz);
        info->dwUpos = SW_SC(js.lZ);
        info->dwVpos = SW_SC(js.rglSlider[1]);
        DWORD bm = 0;
        for (int i = 0; i < 32; ++i) if (js.rgbButtons[i] & 0x80) bm |= (1u << i);
        info->dwButtons = bm;
        info->dwButtonNumber = 0;
        DWORD pv = js.rgdwPOV[0];
        info->dwPOV = ((pv & 0xFFFF) == 0xFFFF) ? 0xFFFF : pv;
        return JOYERR_NOERROR;
    }
    if (!g_orig_joyGetPosEx) return JOYERR_PARMS;
    UINT realId = id;
    if (g_joyRealCount > 0) realId = (id < (UINT)g_joyRealCount) ? g_joyReal[id] : 0xFFFF;
    if (realId == 0xFFFF) return JOYERR_PARMS;
    return g_orig_joyGetPosEx(realId, info);
}

// Patch the pointer slots (IAT and late .data copies) for the three MUSIC.dll joystick exports.
static DWORD WINAPI JoyHookThread(LPVOID) {
    const char* names[3] = { "joyGetNumDevs", "joyGetDevCapsA", "joyGetPosEx" };
    void* hooked[3] = { (void*)Hooked_JoyGetNumDevs, (void*)Hooked_JoyGetDevCapsA, (void*)Hooked_JoyGetPosEx };
    void* orig[3] = { NULL, NULL, NULL };
    bool iatDone[3] = { false, false, false };

    for (int i = 0; i < 60000; ++i) {
        HMODULE h = GetModuleHandleA("music.dll");
        if (h) {
            for (int k = 0; k < 3; ++k) {
                if (iatDone[k]) continue;
                void* fn = (void*)GetProcAddress(h, names[k]);
                if (!fn) continue;
                int n = PatchPointerInModule(GetModuleHandleA(NULL), fn, hooked[k], "JOY-IAT");
                if (n > 0) {
                    orig[k] = fn;
                    iatDone[k] = true;
                    LogMsg("[JOY] hooked %s (%d slot) orig=%p\n", names[k], n, fn);
                }
            }
            if (iatDone[0] && iatDone[1] && iatDone[2]) break;
        }
        Sleep(5);
    }
    g_orig_joyGetNumDevs = (JoyNumDevsFn)orig[0];
    g_orig_joyGetDevCapsA = (JoyDevCapsAFn)orig[1];
    g_orig_joyGetPosEx = (JoyPosExFn)orig[2];
    if (!(iatDone[0] && iatDone[1] && iatDone[2])) {
        LogMsg("[JOY] hook incomplete: num=%d caps=%d pos=%d\n", (int)iatDone[0], (int)iatDone[1], (int)iatDone[2]);
        return 0;
    }
    return 0;
}

// MessageBoxA logging (e.g. "joystick required" type popups)
typedef int (WINAPI *MessageBoxAFn)(HWND, LPCSTR, LPCSTR, UINT);
static MessageBoxAFn g_origMessageBoxA = NULL;

static int WINAPI Hooked_MessageBoxA(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType) {
    LogMsg("[MSGBOX] cap='%s' text='%s'\n", lpCaption ? lpCaption : "", lpText ? lpText : "");
    if (!g_origMessageBoxA) return 0;
    return g_origMessageBoxA(hWnd, lpText, lpCaption, uType);
}

static DWORD WINAPI MsgBoxHookThread(LPVOID) {
    for (int i = 0; i < 6000; ++i) {
        HMODULE hUser = GetModuleHandleA("user32.dll");
        if (hUser) {
            void* fn = (void*)GetProcAddress(hUser, "MessageBoxA");
            if (fn) {
                int n = PatchPointerInModule(GetModuleHandleA(NULL), fn, (void*)Hooked_MessageBoxA, "MSGBOX-IAT");
                if (n > 0) {
                    g_origMessageBoxA = (MessageBoxAFn)fn;
                    LogMsg("[MSGBOX] MessageBoxA hooked (%d slot)\n", n);
                    return 0;
                }
            }
        }
        Sleep(5);
    }
    LogMsg("[MSGBOX] slot not found\n");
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
        fopen_s(&g_log, "xwing_joy_log.txt", "w");
        LogMsg("=== X-Wing joystick probe bridge v3 (keyboard device logging) ===\n");
        char exe[MAX_PATH] = {0};
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        LogMsg("[INFO] exe=%s\n", exe);
        LoadSystemDSound();
        CreateThread(NULL, 0, DiHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, JoyHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, MsgBoxHookThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
