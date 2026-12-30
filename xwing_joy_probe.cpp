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

static volatile LONG g_dsCalled = 0;   // v7: set on first proxied DirectSound call (signals the game code is running)

static void EnsureDS() {
    if (!g_ds) LoadSystemDSound();
    InterlockedExchange(&g_dsCalled, 1);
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
// DirectInput (v4: never touch the game's DirectInput object — load our own)
// ---------------------------------------------------------------------------
typedef HRESULT (WINAPI *DirectInputCreateAFn)(HINSTANCE, DWORD, void**, void*);
static DirectInputCreateAFn g_orig_DirectInputCreateA = NULL;

static bool EnsureDInput() {
    if (g_orig_DirectInputCreateA) return true;
    HMODULE h = GetModuleHandleA("dinput.dll");
    if (!h) h = LoadLibraryA("dinput.dll");
    if (!h) return false;
    void* fn = (void*)GetProcAddress(h, "DirectInputCreateA");
    if (!fn) return false;
    g_orig_DirectInputCreateA = (DirectInputCreateAFn)fn;
    LogMsg("[DI] own DirectInputCreateA loaded from dinput.dll (%p)\n", fn);
    return true;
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
    if (!EnsureDInput() || !g_orig_DirectInputCreateA) { LogMsg("[SWDI] DirectInputCreateA not available yet\n"); return false; }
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
    static unsigned long nPosCalls = 0;
    if ((++nPosCalls % 5000) == 0) LogMsg("[JOY] joyGetPosEx calls=%lu\n", nPosCalls);
    BuildJoyMap();
    if (g_joyRealCount == 0 && g_swBridge == 1) {
        if (id != 0 || !info) return JOYERR_PARMS;
        static DIJOYSTATE g_cachedJs;
        static DWORD g_lastPoll = 0;
        static bool g_hasCache = false;
        DIJOYSTATE js;
        static int nlogp = 0;
        static bool loggedFail = false;
        DWORD now = GetTickCount();
        if (g_hasCache && (now - g_lastPoll) < 8) {
            js = g_cachedJs;   // v6: reuse last state for 8 ms (one device poll per frame at most)
        } else {
            memset(&js, 0, sizeof(js));
            void** dvt = *(void***)g_swDev;
            HRESULT hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPVOID))dvt[9])(g_swDev, sizeof(js), &js);
            if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                ((HRESULT (STDMETHODCALLTYPE*)(void*))dvt[7])(g_swDev);
                hr = ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPVOID))dvt[9])(g_swDev, sizeof(js), &js);
            }
            if (FAILED(hr)) {
                if (!loggedFail) { loggedFail = true; LogMsg("[SWDI] GetDeviceState failed hr=0x%08X\n", (unsigned)hr); }
                return JOYERR_UNPLUGGED;
            }
            g_cachedJs = js;
            g_lastPoll = now;
            g_hasCache = true;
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

// ---------------------------------------------------------------------------
// v7: memory dump of the SteamStub-decrypted image (.text / .rdata / .data)
//     One dump per process, once the game's window is visible (or DirectSound
//     was proxied). Writes next to the game exe (current directory):
//       xwing95_dump_text.bin / xwing95_dump_rdata.bin / xwing95_dump_data.bin
//       xwing95_memdump.bin      (full SizeOfImage, file offset = RVA)
//       xwing95_dump_info.txt    (base / RVA / sizes / first 16 bytes / diff vs disk)
// ---------------------------------------------------------------------------
static volatile LONG g_dumpDone = 0;
static uint8_t* g_diskPe = NULL;

// user32 is resolved dynamically (the project links kernel32 only)
typedef BOOL (WINAPI *EnumWindowsFn)(WNDENUMPROC, LPARAM);
typedef DWORD (WINAPI *GetWindowThreadProcessIdFn)(HWND, LPDWORD);
typedef BOOL (WINAPI *IsWindowVisibleFn)(HWND);
typedef BOOL (WINAPI *GetWindowRectFn)(HWND, LPRECT);
typedef int (WINAPI *GetClassNameAFn)(HWND, LPSTR, int);
typedef int (WINAPI *GetWindowTextAFn)(HWND, LPSTR, int);
static EnumWindowsFn g_pEnumWindows = NULL;
static GetWindowThreadProcessIdFn g_pGetWindowThreadProcessId = NULL;
static IsWindowVisibleFn g_pIsWindowVisible = NULL;
static GetWindowRectFn g_pGetWindowRect = NULL;
static GetClassNameAFn g_pGetClassNameA = NULL;
static GetWindowTextAFn g_pGetWindowTextA = NULL;

static bool EnsureUser32Fns() {
    if (g_pEnumWindows) return true;
    HMODULE h = GetModuleHandleA("user32.dll");
    if (!h) h = LoadLibraryA("user32.dll");
    if (!h) return false;
    g_pEnumWindows = (EnumWindowsFn)GetProcAddress(h, "EnumWindows");
    g_pGetWindowThreadProcessId = (GetWindowThreadProcessIdFn)GetProcAddress(h, "GetWindowThreadProcessId");
    g_pIsWindowVisible = (IsWindowVisibleFn)GetProcAddress(h, "IsWindowVisible");
    g_pGetWindowRect = (GetWindowRectFn)GetProcAddress(h, "GetWindowRect");
    g_pGetClassNameA = (GetClassNameAFn)GetProcAddress(h, "GetClassNameA");
    g_pGetWindowTextA = (GetWindowTextAFn)GetProcAddress(h, "GetWindowTextA");
    return g_pEnumWindows && g_pGetWindowThreadProcessId && g_pIsWindowVisible && g_pGetWindowRect;
}

static BOOL CALLBACK DumpFindWndProc(HWND hwnd, LPARAM lp) {
    DWORD pid = 0;
    if (!g_pGetWindowThreadProcessId || !g_pIsWindowVisible || !g_pGetWindowRect) return TRUE;
    g_pGetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    if (!g_pIsWindowVisible(hwnd)) return TRUE;
    RECT r; memset(&r, 0, sizeof(r));
    if (!g_pGetWindowRect(hwnd, &r)) return TRUE;
    if ((r.right - r.left) < 64 || (r.bottom - r.top) < 64) return TRUE;
    *(HWND*)lp = hwnd;
    return FALSE;
}

static void DumpHex16(const uint8_t* p, char* out /* needs 33 bytes */) {
    static const char* hx = "0123456789abcdef";
    for (int i = 0; i < 16; ++i) {
        out[i * 2] = hx[(p[i] >> 4) & 0xF];
        out[i * 2 + 1] = hx[p[i] & 0xF];
    }
    out[32] = 0;
}

static void DumpSectionName(const IMAGE_SECTION_HEADER* s, char* out /* needs 9 bytes */) {
    memcpy(out, s->Name, 8);
    out[8] = 0;
    for (int i = 7; i >= 0 && out[i] == ' '; --i) out[i] = 0;
}

static uint8_t* LoadDiskPe(const char* path) {
    if (g_diskPe) return g_diskPe;
    FILE* f = NULL;
    if (fopen_s(&f, path, "rb") != 0 || !f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x100) { fclose(f); return NULL; }
    uint8_t* buf = (uint8_t*)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        if (buf) free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    if (((IMAGE_DOS_HEADER*)buf)->e_magic != IMAGE_DOS_SIGNATURE ||
        ((IMAGE_NT_HEADERS*)(buf + ((IMAGE_DOS_HEADER*)buf)->e_lfanew))->Signature != IMAGE_NT_SIGNATURE) {
        free(buf);
        return NULL;
    }
    g_diskPe = buf;
    return g_diskPe;
}

// count bytes in memory that differ from the same RVA in the on-disk exe file
static DWORD DumpDiffFromDisk(const uint8_t* mem, const char* exePath, DWORD rawPtr, DWORD rawSize, DWORD vsize, DWORD* outCompared) {
    *outCompared = 0;
    FILE* f = NULL;
    if (fopen_s(&f, exePath, "rb") != 0 || !f) return 0;
    DWORD n = rawSize < vsize ? rawSize : vsize;
    uint8_t* buf = (uint8_t*)malloc(n ? n : 1);
    DWORD diff = 0;
    if (buf && n && fseek(f, (long)rawPtr, SEEK_SET) == 0 && fread(buf, 1, n, f) == n) {
        *outCompared = n;
        for (DWORD i = 0; i < n; ++i) if (buf[i] != mem[i]) ++diff;
    }
    if (buf) free(buf);
    fclose(f);
    return diff;
}

static void DumpNow(const char* reason) {
    if (InterlockedExchange(&g_dumpDone, 1) != 0) {
        LogMsg("[DUMP] already dumped, skip (%s)\n", reason);
        return;
    }
    char exePath[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    HMODULE hMod = GetModuleHandleA(NULL);
    uint8_t* base = (uint8_t*)hMod;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS* nt = NULL;
    if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 && dos->e_lfanew < 0x2000) {
        IMAGE_NT_HEADERS* cand = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
        if (cand->Signature == IMAGE_NT_SIGNATURE) nt = cand;
    }
    const char* hdrSrc = "memory";
    if (!nt) {
        uint8_t* disk = LoadDiskPe(exePath);
        if (disk) { nt = (IMAGE_NT_HEADERS*)(disk + ((IMAGE_DOS_HEADER*)disk)->e_lfanew); hdrSrc = "disk"; }
    }
    if (!nt) { LogMsg("[DUMP] FAILED: no PE header (memory or disk)\n"); return; }

    DWORD imgSize = nt->OptionalHeader.SizeOfImage;
    DWORD imgBase = nt->OptionalHeader.ImageBase;
    DWORD entry = nt->OptionalHeader.AddressOfEntryPoint;
    int nsec = nt->FileHeader.NumberOfSections;
    LogMsg("[DUMP] start: reason=%s hdr=%s base=%p imagebase=0x%08X sizeofimage=0x%X entryRVA=0x%X sections=%d\n",
           reason, hdrSrc, base, imgBase, imgSize, entry, nsec);

    FILE* info = NULL;
    fopen_s(&info, "xwing95_dump_info.txt", "w");
    SYSTEMTIME st; GetLocalTime(&st);
    if (info) {
        fprintf(info, "XWING95 memory dump info\r\n");
        fprintf(info, "time: %04d-%02d-%02d %02d:%02d:%02d\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        fprintf(info, "reason: %s\r\n", reason);
        fprintf(info, "header source: %s\r\n", hdrSrc);
        fprintf(info, "exe: %s\r\n", exePath);
        fprintf(info, "module base: 0x%08X\r\n", (unsigned)(uintptr_t)base);
        fprintf(info, "image base: 0x%08X\r\n", imgBase);
        fprintf(info, "size of image: 0x%X (%u)\r\n", imgSize, imgSize);
        fprintf(info, "entry point RVA: 0x%X\r\n", entry);
        fprintf(info, "full image: xwing95_memdump.bin (file offset = RVA)\r\n\r\n");
        fprintf(info, "sections:\r\n");
    }

    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nsec; ++i) {
        char nm[9]; DumpSectionName(&sec[i], nm);
        DWORD rva = sec[i].VirtualAddress;
        DWORD vsize = sec[i].Misc.VirtualSize;
        DWORD va = (DWORD)(uintptr_t)(base + rva);
        const uint8_t* sp = base + rva;
        DWORD oldProt = 0;
        bool protChanged = false;
        if (vsize && VirtualProtect((LPVOID)(uintptr_t)sp, vsize, PAGE_EXECUTE_READWRITE, &oldProt)) protChanged = true;
        char hex[33] = {0};
        if (vsize >= 16) DumpHex16(sp, hex);
        else {
            uint8_t tmp[16]; memset(tmp, 0, sizeof(tmp));
            if (vsize) memcpy(tmp, sp, vsize);
            DumpHex16(tmp, hex);
        }
        DWORD compared = 0, diff = 0;
        bool wanted = (_stricmp(nm, ".text") == 0 || _stricmp(nm, ".rdata") == 0 || _stricmp(nm, ".data") == 0);
        if (wanted) diff = DumpDiffFromDisk(sp, exePath, sec[i].PointerToRawData, sec[i].SizeOfRawData, vsize, &compared);
        LogMsg("[DUMP] section %s RVA=0x%X VA=0x%08X vsize=0x%X rawsize=0x%X ch=0x%08X first16=%s%s%lu/%lu\n",
               nm, rva, va, vsize, sec[i].SizeOfRawData, sec[i].Characteristics, hex,
               wanted ? " differsFromDisk=" : "", diff, compared);
        if (info) {
            fprintf(info, "  %-8s VA=0x%08X RVA=0x%X VirtualSize=0x%X RawPtr=0x%X RawSize=0x%X Characteristics=0x%08X first16=%s",
                    nm, va, rva, vsize, sec[i].PointerToRawData, sec[i].SizeOfRawData, sec[i].Characteristics, hex);
            if (wanted) fprintf(info, " differsFromDisk=%lu/%lu", diff, compared);
            fprintf(info, "\r\n");
        }
        if (wanted) {
            char fname[64];
            sprintf_s(fname, "xwing95_dump_%s.bin", nm + 1);
            FILE* f = NULL;
            fopen_s(&f, fname, "wb");
            DWORD wrote = 0;
            if (f) { wrote = (DWORD)fwrite(sp, 1, vsize, f); fclose(f); }
            LogMsg("[DUMP] wrote %s: %lu bytes (asked %lu)\n", fname, wrote, vsize);
            if (info) fprintf(info, "           file: %s (%lu bytes)\r\n", fname, wrote);
        }
        if (protChanged) VirtualProtect((LPVOID)(uintptr_t)sp, vsize, oldProt, &oldProt);
    }

    FILE* fi = NULL;
    fopen_s(&fi, "xwing95_memdump.bin", "wb");
    DWORD totalWritten = 0;
    if (fi) {
        DWORD pos = 0;
        static uint8_t zeros[4096];
        while (pos < imgSize) {
            uint8_t* p = base + pos;
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery(p, &mbi, sizeof(mbi))) break;
            DWORD chunk = (DWORD)(((uint8_t*)mbi.BaseAddress + mbi.RegionSize) - p);
            if (chunk == 0) break;
            if (chunk > imgSize - pos) chunk = imgSize - pos;
            if (mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
                totalWritten += (DWORD)fwrite(p, 1, chunk, fi);
            } else {
                DWORD left = chunk;
                while (left > 0) {
                    DWORD z = left > (DWORD)sizeof(zeros) ? (DWORD)sizeof(zeros) : left;
                    fwrite(zeros, 1, z, fi);
                    totalWritten += z;
                    left -= z;
                }
            }
            pos += chunk;
        }
        fclose(fi);
    }
    LogMsg("[DUMP] wrote xwing95_memdump.bin: %lu bytes (image size %lu)\n", totalWritten, imgSize);
    if (info) { fprintf(info, "full image written: %lu bytes\r\n", totalWritten); fclose(info); }
    LogMsg("[DUMP] DONE\n");
}

static DWORD WINAPI MemDumpThread(LPVOID) {
    bool u32 = EnsureUser32Fns();
    if (!u32) LogMsg("[DUMP] user32 functions not available; window detection disabled\n");
    DWORD t0 = GetTickCount();
    for (int i = 0; i < 1200; ++i) {
        HWND wnd = NULL;
        if (u32) g_pEnumWindows(DumpFindWndProc, (LPARAM)&wnd);
        DWORD el = GetTickCount() - t0;
        if (wnd && el >= 4000) {
            char cls[128] = {0}, ttl[256] = {0};
            if (g_pGetClassNameA) g_pGetClassNameA(wnd, cls, sizeof(cls));
            if (g_pGetWindowTextA) g_pGetWindowTextA(wnd, ttl, sizeof(ttl));
            LogMsg("[DUMP] game window found at %lu ms: hwnd=%p class='%s' title='%s'\n", (unsigned long)el, wnd, cls, ttl);
            Sleep(2000);
            char reason[256];
            sprintf_s(reason, "game window visible (class='%s' title='%s') + 2s", cls, ttl);
            DumpNow(reason);
            return 0;
        }
        if (g_dsCalled && el >= 8000) {
            DumpNow("DirectSoundCreate proxied + 8s");
            return 0;
        }
        Sleep(100);
    }
    LogMsg("[DUMP] no window / DirectSoundCreate within 120s, dumping anyway\n");
    DumpNow("timeout 120s");
    return 0;
}


// ================= v8: text output logging hooks (logging-only) =================
// Addresses come from the v7 SteamStub-decrypted dump (see XWING95_HOOK_MAP.md).
//   0x0040BB90 DrawColoredString(const char* s)  - twin of TIE95 0x0041D680 flight DrawText
//               prologue: 56 8B 74 24 08 8A 06 (7 bytes)
//   0x00423960 MeasureColoredString(const char* s) -> short - twin of TIE95 0x004894B0
//               prologue: A0 E0 BA 62 00 8B 54 24 04 (9 bytes)
//   0x004770A0 glyph blitter (7 cdecl args) - 83 EC 30 0F BF 4C 24 40 (8 bytes)
// Every hook is installed only when the prologue bytes match the dump exactly and always
// calls the original function, so rendering is unchanged. Log: xwing_text_log.txt
#define XW_ADDR_DRAW_COLORED_STRING 0x0040BB90u
#define XW_ADDR_MEASURE_COLORED     0x00423960u
#define XW_ADDR_GLYPH_BLIT          0x004770A0u

#define XW_ADDR_CURSOR_X      0x00637354u  // short
#define XW_ADDR_CURSOR_Y      0x0063734Eu  // short
#define XW_ADDR_TEXT_COLOR    0x0062B4F4u  // byte
#define XW_ADDR_SHADOW_COLOR  0x0063734Cu  // byte
#define XW_ADDR_FONT_DATA     0x0062BA94u  // dword*
#define XW_ADDR_FONT_STRIDE   0x0062BB12u  // word
#define XW_ADDR_LINE_HEIGHT   0x0062AFF3u  // byte
#define XW_ADDR_BOUND_LEFT    0x0062AFF6u  // word
#define XW_ADDR_BOUND_RIGHT   0x0062BB10u  // word
#define XW_ADDR_BOUND_TOP     0x0063736Au  // word
#define XW_ADDR_BOUND_BOTTOM  0x00637348u  // word
#define XW_ADDR_FRAMEBUF      0x004C9BFCu  // dword (active framebuffer pointer)
#define XW_ADDR_MODE          0x004CF0B8u  // dword (mode code; 0x13 = 8-bit VGA path)

typedef void  (__cdecl *DrawColoredStringFn)(const char* s);
typedef short (__cdecl *MeasureColoredStringFn)(const char* s);
typedef void  (__cdecl *GlyphBlitFn)(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7);

static DrawColoredStringFn g_origDrawColoredString = NULL;
static MeasureColoredStringFn g_origMeasureColored = NULL;
static GlyphBlitFn g_origGlyphBlit = NULL;
static uint8_t g_trampDrawColored[32];
static uint8_t g_trampMeasureColored[32];
static uint8_t g_trampGlyphBlit[32];

static FILE* g_textLog = NULL;
static int g_textLineCount = 0;
static uint32_t g_seenHash[16384];
static int g_seenUsed = 0;

static uint32_t Fnv1a(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h ? h : 1u;
}
// returns true if the hash was already present
static bool SeenBefore(uint32_t h) {
    if (g_seenUsed == 0) { memset(g_seenHash, 0, sizeof(g_seenHash)); }
    if (g_seenUsed >= 16000) return true;
    uint32_t idx = h & 16383u;
    for (int k = 0; k < 64; ++k) {
        uint32_t cur = g_seenHash[(idx + k) & 16383u];
        if (cur == 0) { g_seenHash[(idx + k) & 16383u] = h; ++g_seenUsed; return false; }
        if (cur == h) return true;
    }
    return true;
}
static void EscapeStr(const char* s, char* out, size_t outSz) {
    size_t o = 0;
    if (!s) { if (outSz) out[0] = 0; return; }
    for (size_t i = 0; s[i] && o + 5 < outSz; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x20 && c < 0x7F) { out[o++] = (char)c; }
        else { char b[8]; sprintf_s(b, "\\x%02X", c); for (int k = 0; b[k] && o + 2 < outSz; ++k) out[o++] = b[k]; }
    }
    out[o] = 0;
}
static bool TryStr(uint32_t p, char* out, size_t outSz) {
    out[0] = 0;
    if (p < 0x10000u) return false;
    if (IsBadStringPtrA((LPCSTR)(uintptr_t)p, 512)) return false;
    EscapeStr((const char*)(uintptr_t)p, out, outSz);
    return out[0] != 0;
}

static void __cdecl Hooked_DrawColoredString(const char* s) {
    if (g_textLog && g_textLineCount < 6000 && s && !IsBadStringPtrA(s, 512)) {
        char esc[600]; EscapeStr(s, esc, sizeof(esc));
        char key[700]; sprintf_s(key, sizeof(key), "D|%s|%d|%d", esc, (int)*(short*)(uintptr_t)XW_ADDR_CURSOR_X, (int)*(short*)(uintptr_t)XW_ADDR_CURSOR_Y);
        if (!SeenBefore(Fnv1a(key))) {
            ++g_textLineCount;
            fprintf(g_textLog, "[DRAW] x=%d y=%d col=%u shd=%u font=%08X stride=%u lh=%u bnd=%d,%d,%d,%d mode=%08X fb=%08X s=\"%s\"\n",
                (int)*(short*)(uintptr_t)XW_ADDR_CURSOR_X, (int)*(short*)(uintptr_t)XW_ADDR_CURSOR_Y,
                (unsigned)*(uint8_t*)(uintptr_t)XW_ADDR_TEXT_COLOR, (unsigned)*(uint8_t*)(uintptr_t)XW_ADDR_SHADOW_COLOR,
                (unsigned)*(uint32_t*)(uintptr_t)XW_ADDR_FONT_DATA, (unsigned)*(uint16_t*)(uintptr_t)XW_ADDR_FONT_STRIDE,
                (unsigned)*(uint8_t*)(uintptr_t)XW_ADDR_LINE_HEIGHT,
                (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_LEFT, (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_RIGHT,
                (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_TOP, (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_BOTTOM,
                (unsigned)*(uint32_t*)(uintptr_t)XW_ADDR_MODE, (unsigned)*(uint32_t*)(uintptr_t)XW_ADDR_FRAMEBUF, esc);
            fflush(g_textLog);
        }
    }
    g_origDrawColoredString(s);
}

static short __cdecl Hooked_MeasureColoredString(const char* s) {
    short w = g_origMeasureColoredString(s);
    if (g_textLog && g_textLineCount < 12000 && s && !IsBadStringPtrA(s, 512)) {
        char esc[600]; EscapeStr(s, esc, sizeof(esc));
        char key[640]; sprintf_s(key, sizeof(key), "M|%s", esc);
        if (!SeenBefore(Fnv1a(key))) {
            ++g_textLineCount;
            fprintf(g_textLog, "[MEAS] w=%d font=%08X stride=%u s=\"%s\"\n",
                (int)w, (unsigned)*(uint32_t*)(uintptr_t)XW_ADDR_FONT_DATA, (unsigned)*(uint16_t*)(uintptr_t)XW_ADDR_FONT_STRIDE, esc);
            fflush(g_textLog);
        }
    }
    return w;
}

static void __cdecl Hooked_GlyphBlit(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
    if (g_textLog && g_textLineCount < 20000) {
        char c1[220], c2[220], c3[220], c4[220], c5[220], c6[220], c7[220];
        TryStr(a1, c1, sizeof(c1)); TryStr(a2, c2, sizeof(c2)); TryStr(a3, c3, sizeof(c3));
        TryStr(a4, c4, sizeof(c4)); TryStr(a5, c5, sizeof(c5)); TryStr(a6, c6, sizeof(c6)); TryStr(a7, c7, sizeof(c7));
        char key[1400];
        sprintf_s(key, sizeof(key), "B|%08X|%08X|%08X|%08X|%08X|%s|%s|%s|%s|%s|%s|%s",
            a1, a2, a3, a4, a5, c1, c2, c3, c4, c5, c6, c7);
        if (!SeenBefore(Fnv1a(key))) {
            ++g_textLineCount;
            fprintf(g_textLog, "[BLIT] a1=%08X a2=%08X a3=%08X a4=%08X a5=%08X a6=%08X a7=%08X | str1=\"%s\" str2=\"%s\" str3=\"%s\" str4=\"%s\" str5=\"%s\" str6=\"%s\" str7=\"%s\"\n",
                a1, a2, a3, a4, a5, a6, a7, c1, c2, c3, c4, c5, c6, c7);
            fflush(g_textLog);
        }
    }
    g_origGlyphBlit(a1, a2, a3, a4, a5, a6, a7);
}

static bool InstallJmpHook(uint32_t va, const uint8_t* expect, int expectLen, void* hookFn, uint8_t* tramp, void** origOut, const char* tag) {
    uint8_t* target = (uint8_t*)(uintptr_t)va;
    if (memcmp(target, expect, (size_t)expectLen) != 0) {
        LogMsg("[TX] [ERR] prologue mismatch at 0x%08X (%s) - skipped\n", va, tag);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(tramp, 32, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[TX] [ERR] VirtualProtect tramp failed (%s)\n", tag);
        return false;
    }
    memcpy(tramp, target, (size_t)expectLen);
    tramp[expectLen] = 0xE9;
    int32_t backRel = (int32_t)((target + expectLen) - (tramp + expectLen + 5));
    memcpy(tramp + expectLen + 1, &backRel, 4);
    *origOut = (void*)tramp;

    if (!VirtualProtect(target, (SIZE_T)expectLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[TX] [ERR] VirtualProtect target failed (%s)\n", tag);
        return false;
    }
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)hookFn - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (int i = 5; i < expectLen; ++i) target[i] = 0x90;
    VirtualProtect(target, (SIZE_T)expectLen, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, (SIZE_T)expectLen);
    LogMsg("[TX] installed %s hook at 0x%08X (stole %d bytes)\n", tag, va, expectLen);
    return true;
}

static DWORD WINAPI TextHookThread(LPVOID) {
    static const uint8_t kDrawExp[7] = { 0x56, 0x8B, 0x74, 0x24, 0x08, 0x8A, 0x06 };
    static const uint8_t kMeasExp[9] = { 0xA0, 0xE0, 0xBA, 0x62, 0x00, 0x8B, 0x54, 0x24, 0x04 };
    static const uint8_t kBlitExp[8] = { 0x83, 0xEC, 0x30, 0x0F, 0xBF, 0x4C, 0x24, 0x40 };
    bool ready = false;
    for (int i = 0; i < 1200 && !ready; ++i) {
        if (memcmp((void*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING, kDrawExp, 7) == 0 &&
            memcmp((void*)(uintptr_t)XW_ADDR_MEASURE_COLORED, kMeasExp, 9) == 0 &&
            memcmp((void*)(uintptr_t)XW_ADDR_GLYPH_BLIT, kBlitExp, 8) == 0) {
            ready = true;
            break;
        }
        Sleep(50);
    }
    if (!ready) {
        LogMsg("[TX] timeout waiting for decrypted code - text hooks NOT installed\n");
        return 0;
    }
    fopen_s(&g_textLog, "xwing_text_log.txt", "w");
    LogMsg("[TX] decrypted code detected; installing text logging hooks\n");
    LogMsg("[TX] bytes: DrawColored=%02X %02X %02X %02X %02X %02X %02X  Measure=%02X %02X %02X %02X %02X %02X %02X %02X %02X  Blit=%02X %02X %02X %02X %02X %02X %02X %02X\n",
        ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[0], ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[1],
        ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[2], ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[3],
        ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[4], ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[5],
        ((uint8_t*)(uintptr_t)XW_ADDR_DRAW_COLORED_STRING)[6],
        ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[0], ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[1],
        ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[2], ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[3],
        ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[4], ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[5],
        ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[6], ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[7],
        ((uint8_t*)(uintptr_t)XW_ADDR_MEASURE_COLORED)[8],
        ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[0], ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[1],
        ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[2], ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[3],
        ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[4], ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[5],
        ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[6], ((uint8_t*)(uintptr_t)XW_ADDR_GLYPH_BLIT)[7]);
    InstallJmpHook(XW_ADDR_DRAW_COLORED_STRING, kDrawExp, 7, (void*)Hooked_DrawColoredString, g_trampDrawColored, (void**)&g_origDrawColoredString, "DrawColoredString");
    InstallJmpHook(XW_ADDR_MEASURE_COLORED, kMeasExp, 9, (void*)Hooked_MeasureColoredString, g_trampMeasureColored, (void**)&g_origMeasureColored, "MeasureColoredString");
    InstallJmpHook(XW_ADDR_GLYPH_BLIT, kBlitExp, 8, (void*)Hooked_GlyphBlit, g_trampGlyphBlit, (void**)&g_origGlyphBlit, "GlyphBlit");
    LogMsg("[TX] text hook install finished\n");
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
        LogMsg("=== X-Wing joystick probe bridge v8 (v6 joy bridge + v7 dump + text logging hooks) ===\n");
        char exe[MAX_PATH] = {0};
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        LogMsg("[INFO] exe=%s\n", exe);
        LoadSystemDSound();
        CreateThread(NULL, 0, JoyHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, MsgBoxHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, MemDumpThread, NULL, 0, NULL);
        CreateThread(NULL, 0, TextHookThread, NULL, 0, NULL);
        LogMsg("[DUMP] memory dump thread started (waits for game window)\n");
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
