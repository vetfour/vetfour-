// X-Wing (XWING95 / Collector's Series, 1998) Korean patch v17 — dsound.dll proxy (x86)
// v17 = v16 + real cause of the (0,0) overlap fixed: 0x46EA10's clipped-text path draws
//       into a 640x44 scratch strip at (0,0) and then copies it to the real screen spot
//       (0x46DDB0 -> 0x477260). When the current 8-bit surface is that scratch strip,
//       the Korean bitmap is now drawn at strip (0,0) un-clipped (the game's copy places
//       it and clips it); the old HIT8FIX guessed screen coordinate was drawn on the
//       strip at row 72 -> out of the strip and the original English was still copied.
// v16 = v15 + 4 number templates (Space Objects Destroyed: #, Proving Ground Run (Level #),
//       Transport Group * was not Destroyed., * was not Destroyed.) + dict 3699 -> 3765 lines
//       (Satellites briefing/inflight wrap lines, debrief failure lines, training level lines,
//        OP 3 evacuation lines, 3 v14-log wrapped lines; HIT8FIX unchanged).
// v13 = v12 + 17 more number templates (Maze score lines, Speed/Shields, Joystick Button/POV
//       labels, Delete Pilot *?, Proving Ground Run (Levels # to #)) + dict 3602 lines.
// v12 = v11 + number template Bonus Mission # + dict 3476 lines (v12 additions: Enter Maze,
//       Proving Ground Maze HUD labels LEVEL:/REMAINING:/MISSED:/PASSED:/TARGETS:/SCORE:,
//       clean-key entry for the Maze briefing timer line).
// v11 = v10 + extra number templates (Level #/#, Mission # with # Points, Continue Tour *,
//       Spacecraft # of #, DIS:#.#) + dict 3468 lines (v11 additions + briefing line-alignment fixes).
// v10 = v9 + fixes for the three miss causes seen in the v9 log:
//   * inline colour tags 0x01/0x02: clean lookup key (tags stripped, spaces collapsed) and
//     Korean values are sanitised so no control byte ever reaches GDI TextOutW
//   * LookupNumberTemplate: Page #/#, Page # of #, Mission #/#, X-Wing Mission #,
//     Alive with # Tour of Duty points, ... has a best score of #, Flight Cadet *
//   * dictionary grown from 3,280 to 3,360 lines (menu, pilot log, Dev's Sidestep pages 1-4)
// v9 = v6 joystick bridge (unchanged) + Korean TTF rendering:
//   * 16-bit HUD/status strings via DrawColoredString 0x40BB90 / MeasureColoredString 0x423960
//   * 8-bit menu/briefing/options via glyph blitter 0x4770A0
//   * dictionary: xwing_korean_dict.tsv (UTF-8, EN<TAB>KO)
// Old probe notes (v1): the SideWinder joystick is bridged through TIE95's approach
// (v47 filter + v61 DirectInput bridge).
//
// Works without any hard-coded game addresses:
//   * DINPUT.dll!DirectInputCreateA is found by scanning the main module for the pointer.
//   * MUSIC.dll!joyGetNumDevs / joyGetDevCapsA / joyGetPosEx are found the same way.
//   * Each scanned slot is re-checked for a few seconds so late copies (game .data slots)
//     are patched too.
//
// Log: xwing_joy_log.txt (next to the game exe, i.e. current directory)
//
// v17 general build (compile with /DXW_GENERAL_BUILD) — for everyone else:
//   Korean text hooks only (16b HUD + 8b menu/briefing + HIT8STRIP + v17 dict).
//   No joystick IAT hooks, no Razer (0x1532) filtering / SideWinder DirectInput bridge,
//   no memory dump. The game's own joystick handling (Windows default) is left untouched.
//   Log: xwing_korean_log.txt (banner / dict / hooks only; no text or unmatched logs).

// xwing-general branch = general distribution build (for everyone): this one line turns on
// the Korean-text-only variant (no joystick IAT hooks, no Razer filter / SideWinder bridge).
#define XW_GENERAL_BUILD 1

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#ifndef XW_GENERAL_BUILD
#include <mmsystem.h>
#include <dinput.h>
#endif
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>

#pragma comment(lib, "gdi32.lib")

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

#ifndef XW_GENERAL_BUILD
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
#endif // !XW_GENERAL_BUILD (joystick IAT hooks / Razer filter / SideWinder bridge)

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

#ifndef XW_GENERAL_BUILD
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
#endif // !XW_GENERAL_BUILD (v7 memory dump)


// ================= v9: Korean TTF rendering hooks (16b HUD + 8b menu/briefing) =================
// Addresses come from the v7 SteamStub-decrypted dump (see XWING95_HOOK_MAP.md) and were
// confirmed in the v8 text logs:
//   0x0040BB90 DrawColoredString(const char* s)     prologue: 56 8B 74 24 08 8A 06 (7 bytes)
//               -> deals with <0x10 / 0xFE xx colour codes and calls DrawChar via [0x62AFF8]
//   0x00423960 MeasureColoredString(const char* s)  prologue: A0 E0 BA 62 00 8B 54 24 04 (9 bytes)
//   0x004770A0 glyph blitter (7 cdecl args)         prologue: 83 EC 30 0F BF 4C 24 40 (8 bytes)
//
// 0x004770A0 verified by disassembling the decrypted code (caller 0x473430):
//   a1 = font struct ptr   (height at +0x0E, byte +0x14, shadow colour byte +0x16, shadow flag +0x18)
//   a2 = const char* string (loop reads chars until 0; 1/2 = colour tag, 0x0A newline)
//   a3 = x (low 16 bits used: movsx cx, word [esp+...])
//   a4 = y (low 16 bits used)
//   a5 = colour byte (low 8 bits used: mov bl, byte [esp+...])
//   a6 = glyph width table  (= a1 + 0x20 in every v8 log line)
//   a7 = glyph bitmap data
//   cdecl (ends with: add esp,0x30 ; ret)
//
// 8-bit surface: *(uint8_t**)0x5BECB8  (0x49E010 allocates 0x4B000 = 640x480 bytes and sets
//               pitch [0x5BECCC] = 0x280 = 640)
// 8-bit text clip rect (set by 0x46D690: arg1->left, arg2->top, arg3->width, arg4->height):
//   left [0x4FC4E8], top [0x4FC4EC], width [0x4FC4F0], height [0x4FC4E4]  (default 0,0,640,480)
//
// v10 additions (still inside this same section):
//   * NormalizeKey + LookupNumberTemplate are tried after the v9 exact/mode lookups, in both
//     LookupFlightDict (16-bit) and LookupDict8 (8-bit).
//   * GetTextBitmap runs SanitizeKo() on every Korean string before TextOutW, dropping any
//     control character (0x01/0x02 colour tags etc.).
//
// 16-bit HUD surface: framebuffer [0x4C9BFC], per-scanline byte offsets u32[480] at 0x6380C0,
//   16-bit palette u16[256] at 0x62D160. Only rendered when mode ([0x4CF0B8]) is 0x111 / 0x1FF
//   and the DrawChar slot [0x62AFF8] is the 16-bit implementation 0x00420450.
//
// Safety: only dictionary hits whose value contains Hangul are drawn; every other string, abnormal
// surface/coordinate/bounds, or failure to draw falls straight through to the original function.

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
#define XW_ADDR_FRAMEBUF      0x004C9BFCu  // dword (active 16-bit framebuffer pointer)
#define XW_ADDR_MODE          0x004CF0B8u  // dword (mode code; 0x111 = 16-bit)

#define XW_ADDR_PALETTE16     0x0062D160u
#define XW_ADDR_LINES16       0x006380C0u
#define XW_ADDR_8B_SURFACE    0x005BECB8u
#define XW_ADDR_8B_PITCH      0x005BECCCu
#define XW_ADDR_CLIP_LEFT     0x004FC4E8u
#define XW_ADDR_CLIP_TOP      0x004FC4ECu
#define XW_ADDR_CLIP_WIDTH    0x004FC4F0u
#define XW_ADDR_CLIP_HEIGHT   0x004FC4E4u
// v17: 0x46EA10 clipped-text scratch strip (created at 0x46D630 via 0x477CB0(0x6E00,0x1000))
#define XW_ADDR_SCRATCH_HANDLE 0x004FC4F4u
#define XW_ADDR_RES_PTR_TABLE  0x00607540u
#define XW_SCRATCH_BYTES       0x6E00u
#define XW_ADDR_DRAWCHAR_SLOT 0x0062AFF8u

typedef void  (__cdecl *DrawColoredStringFn)(const char* s);
typedef short (__cdecl *MeasureColoredStringFn)(const char* s);
typedef void  (__cdecl *GlyphBlitFn)(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7);

static DrawColoredStringFn g_origDrawColoredString = NULL;
static MeasureColoredStringFn g_origMeasureColored = NULL;
static GlyphBlitFn g_origGlyphBlit = NULL;
static uint8_t g_trampDrawColored[32];
static uint8_t g_trampMeasureColored[32];
static uint8_t g_trampGlyphBlit[32];

// ---------------------------------------------------------------- dictionary (UTF-8 EN<TAB>KO)
static std::unordered_map<std::string, std::wstring> g_dict;
static int g_dictCount = 0;
#ifndef XW_GENERAL_BUILD
static FILE* g_textLog = NULL;
static FILE* g_unmatchedLog = NULL;
static int g_textLogLines = 0;
static std::unordered_map<std::string, int> g_seenText;
static std::unordered_map<std::string, int> g_seenUnmatched;
#endif

static std::string WideToUtf8Str(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return "";
    std::string o((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &o[0], n, NULL, NULL);
    return o;
}

static std::wstring Utf8ToWideStr(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), NULL, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &w[0], n);
    return w;
}

static bool HasHangulW(const std::wstring& w) {
    for (size_t i = 0; i < w.size(); ++i) {
        wchar_t c = w[i];
        if ((c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x3131 && c <= 0x318E)) return true;
    }
    return false;
}

static void LoadDictionary() {
    FILE* f = NULL;
    fopen_s(&f, "xwing_korean_dict.tsv", "rb");
    if (!f) {
        LogMsg("[KO] [ERR] xwing_korean_dict.tsv not found - running without dictionary\n");
        return;
    }
    char line[4096];
    int count = 0;
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        if (first && s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
            s = s.substr(3);
        first = false;
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.empty() || s[0] == '#') continue;
        size_t tab = s.find('\t');
        if (tab == std::string::npos) continue;
        std::string en = s.substr(0, tab);
        std::string ko = s.substr(tab + 1);
        if (!en.empty() && !ko.empty()) {
            g_dict[en] = Utf8ToWideStr(ko);
            ++count;
        }
    }
    fclose(f);
    g_dictCount = count;
    LogMsg("[KO] Loaded %d entries from xwing_korean_dict.tsv\n", count);
}

// ---------------------------------------------------------------- v10: clean key + number templates
// Wrapped 8-bit briefing lines carry inline colour tags (0x02 ... 0x01) and sometimes double
// spaces.  NormalizeKey builds the clean lookup key: 0xFE xx pairs and every control byte
// (0x01/0x02 colour tags included) are dropped, runs of spaces collapse to one, ends trimmed.
static bool NormalizeKey(const char* s, std::string* out) {
    if (!s) return false;
    std::string k; k.reserve(strlen(s));
    bool lastSpace = true;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xFE) { if (s[i + 1]) ++i; continue; }
        if (c < 0x20 || c == 0x7F) continue;
        if (c == ' ') { if (!lastSpace) { k.push_back(' '); lastSpace = true; } continue; }
        k.push_back((char)c); lastSpace = false;
    }
    while (!k.empty() && k.back() == ' ') k.pop_back();
    if (k.empty()) return false;
    *out = k;
    return true;
}

// Number templates (port of TIE95 v92 LookupNumberTemplate):
//   '#' matches a non-empty run of digits (inserted in order into the Korean pattern),
//   '*' matches any remaining text (used for the pilot rank line "Flight Cadet <name>").
struct XWNumTemplate { const char* pat; const wchar_t* ko; };
static const XWNumTemplate kNumTemplates[] = {
    { "Page #/#",                         L"\uD398\uC774\uC9C0 #/#" },
    { "Page # of #",                      L"# / # \uD398\uC774\uC9C0" },
    { "Mission #/#",                      L"\uC784\uBB34 #/#" },
    { "X-Wing Mission #",                 L"X-\uC719 \uBBF8\uC158 #" },
    { "Y-Wing Mission #",                 L"Y-\uC719 \uBBF8\uC158 #" },
    { "A-Wing Mission #",                 L"A-\uC719 \uBBF8\uC158 #" },
    { "B-Wing Mission #",                 L"B-\uC719 \uBBF8\uC158 #" },
    { "Alive with # Tour of Duty points", L"\uC0DD\uC874 \u00B7 \uBCF5\uBB34 \uC810\uC218 #\uC810" },
    { "X-Wing has a best score of #",     L"X-\uC719 \uCD5C\uACE0 \uC810\uC218 #\uC810" },
    { "Y-Wing has a best score of #",     L"Y-\uC719 \uCD5C\uACE0 \uC810\uC218 #\uC810" },
    { "A-Wing has a best score of #",     L"A-\uC719 \uCD5C\uACE0 \uC810\uC218 #\uC810" },
    { "B-Wing has a best score of #",     L"B-\uC719 \uCD5C\uACE0 \uC810\uC218 #\uC810" },
    { "Flight Cadet *",                   L"\uBE44\uD589 \uC0DD\uB3C4 *" },
    { "Level #/#",                        L"\uB808\uBCA8 #/#" },
    { "Mission # with # Points",          L"\uC784\uBB34 # \u00B7 #\uC810" },
    { "Continue Tour *",                  L"\uD22C\uC5B4 * \uACC4\uC18D\uD558\uAE30" },
    { "Spacecraft # of #",                L"\uC6B0\uC8FC\uC120 # / #" },
    { "DIS:#.#",                          L"\uAC70\uB9AC: #.#" },
    { "Bonus Mission #",                   L"\uBCF4\uB108\uC2A4 \uC784\uBB34 #" },
    { "Gates Passed: #",                  L"\uD1B5\uACFC\uD55C \uAC8C\uC774\uD2B8: #" },
    { "Gates Missed: #",                  L"\uB193\uCE5C \uAC8C\uC774\uD2B8: #" },
    { "Gates Remaining: #",               L"\uB0A8\uC740 \uAC8C\uC774\uD2B8: #" },
    { "Rounds Fired: #",                  L"\uBC1C\uC0AC \uD69F\uC218: #" },
    { "Target Hits: # (#%)",              L"\uBA85\uC911: # (#%)" },
    { "Score # Level #",                  L"\uC810\uC218 # \u00B7 \uB808\uBCA8 #" },
    { "Score: #",                         L"\uC810\uC218: #" },
    { "Speed: # MGLT",                    L"\uC18D\uB3C4: # MGLT" },
    { "Shields/Hull: # SBD/# RU",         L"\uC2E4\uB4DC/\uC120\uCCB4: # SBD/# RU" },
    { "# RU Hull",                        L"# RU \uC120\uCCB4" },
    { "Delete Pilot *?",                  L"\uD30C\uC77C\uB7FF * \uC0AD\uC81C\uD560\uAE4C\uC694?" },
    { "Proving Ground Run (Levels # to #)", L"\uC2DC\uD5D8\uC7A5 \uC8FC\uD589 (\uB808\uBCA8 #~#)" },
    { "Proving Ground Run (Level #)",      L"\uC2DC\uD5D8\uC7A5 \uC8FC\uD589 (\uB808\uBCA8 #)" },
    { "Joystick Button #: *",             L"\uC870\uC774\uC2A4\uD2F1 \uBC84\uD2BC #: *" },
    { "Joystick POV Up: *",               L"\uC870\uC774\uC2A4\uD2F1 POV \uC704: *" },
    { "Joystick POV Down: *",             L"\uC870\uC774\uC2A4\uD2F1 POV \uC544\uB798: *" },
    { "Joystick POV Left: *",             L"\uC870\uC774\uC2A4\uD2F1 POV \uC67C\uCABD: *" },
    { "Joystick POV Right: *",            L"\uC870\uC774\uC2A4\uD2F1 POV \uC624\uB978\uCABD: *" },
    { "Historic Mission # Score #", L"\uC5ED\uC0AC \uC784\uBB34 # \u00B7 \uC810\uC218 #" },
    { "TOD # Mission # Score #", L"\uD22C\uC5B4 # \uC784\uBB34 # \u00B7 \uC810\uC218 #" },
    { "Operation # with # Points", L"\uC791\uC804 # \u00B7 #\uC810" },
    { "Mission #", L"\uC784\uBB34 #" },
    { "Score #", L"\uC810\uC218 #" },
    { "Spacecraft Kills (Yours): #(#)", L"\uACA9\uCD94 \uC218 (\uBCF8\uC778): #(#)" },
    { "Spacecraft Losses: #", L"\uC190\uC2E4 \uAE30\uCCB4: #" },
    { "Lasers Fired: #", L"\uB808\uC774\uC800 \uBC1C\uC0AC: #" },
    { "Space Objects Destroyed: #", L"\uC6B0\uC8FC \uBB3C\uCCB4 \uD30C\uAD34: #" },
    { "Homing Projectiles Fired: #", L"\uC720\uB3C4 \uBBF8\uC0AC\uC77C \uBC1C\uC0AC: #" },
    { "Spacecraft Hits: # (#%)", L"\uC6B0\uC8FC\uC120 \uBA85\uC911: # (#%)" },
    { "Craft Hits: # (#%)", L"\uAE30\uCCB4 \uBA85\uC911: # (#%)" },
    { "Ground Hits: # (#%)", L"\uC9C0\uC0C1 \uBA85\uC911: # (#%)" },
    { "TOD Space Victories (Captured): # (#)", L"\uD22C\uC5B4 \uC6B0\uC8FC \uACA9\uCD94 (\uB098\uD3EC): # (#)" },
    { "TOD Surface Victories: #", L"\uD22C\uC5B4 \uC9C0\uC0C1 \uACA9\uD30C: #" },
    { "TOD Lasers Fired: #", L"\uD22C\uC5B4 \uB808\uC774\uC800 \uBC1C\uC0AC: #" },
    { "TOD Homing Projectiles Fired: #", L"\uD22C\uC5B4 \uC720\uB3C4 \uBBF8\uC0AC\uC77C \uBC1C\uC0AC: #" },
    { "TOD Craft Lost: #", L"\uD22C\uC5B4 \uC190\uC2E4 \uAE30\uCCB4: #" },
    { "X-Wing has completed level #", L"X-\uC719 \uB808\uBCA8 # \uC644\uB8CC" },
    { "Y-Wing has completed level #", L"Y-\uC719 \uB808\uBCA8 # \uC644\uB8CC" },
    { "A-Wing has completed level #", L"A-\uC719 \uB808\uBCA8 # \uC644\uB8CC" },
    { "B-Wing has completed level #", L"B-\uC719 \uB808\uBCA8 # \uC644\uB8CC" },
    { "X-Wing Historic Combat Missions (Completed #)", L"X-\uC719 \uC5ED\uC0AC \uC804\uD22C \uC784\uBB34 (\uC644\uB8CC #)" },
    { "X-Wing Historic Combat Missions (Completed #-#)", L"X-\uC719 \uC5ED\uC0AC \uC804\uD22C \uC784\uBB34 (\uC644\uB8CC #-#)" },
    { "Tour # is Active", L"\uD22C\uC5B4 # \uC9C4\uD589 \uC911" },
    { "Tour I Operation #", L"\uD22C\uC5B4 I \uC791\uC804 #" },
    { "Tour II Operation #", L"\uD22C\uC5B4 II \uC791\uC804 #" },
    { "Tour III Operation #", L"\uD22C\uC5B4 III \uC791\uC804 #" },
    { "Tour IV Operation #", L"\uD22C\uC5B4 IV \uC791\uC804 #" },
    { "Tour V Operation #", L"\uD22C\uC5B4 V \uC791\uC804 #" },
    { "# Tour One Ribbon(s)", L"\uD22C\uC5B4 1 \uB9AC\uBCF8 #\uAC1C" },
    { "# Tour Two Ribbon(s)", L"\uD22C\uC5B4 2 \uB9AC\uBCF8 #\uAC1C" },
    { "# Tour Three Ribbon(s)", L"\uD22C\uC5B4 3 \uB9AC\uBCF8 #\uAC1C" },
    { "# Tour Four Ribbon(s)", L"\uD22C\uC5B4 4 \uB9AC\uBCF8 #\uAC1C" },
    { "# Tour Five Ribbon(s)", L"\uD22C\uC5B4 5 \uB9AC\uBCF8 #\uAC1C" },
    { "* was Destroyed.", L"* \uACA9\uD30C\uB428." },
    { "* was Recovered.", L"* \uD68C\uC218\uB428." },
    { "* was Identified.", L"* \uC2DD\uBCC4\uB428." },
    { "* was Captured.", L"* \uB098\uD3EC\uB428." },
    { "* was Disabled.", L"* \uBB34\uB825\uD654\uB428." },
    { "Transport Group * was not Destroyed.", L"\uC218\uC1A1\uC120 \uADF8\uB8F9 * \uBBF8\uD30C\uAD34." },
    { "* was not Destroyed.", L"* \uBBF8\uD30C\uAD34." },
    { "FRT: *", L"\uD654\uBB3C\uC120: *" },
    { "CRV: *", L"\uCF54\uB974\uBCB3: *" },
    { "FRG: *", L"\uD504\uB9AC\uAE43: *" },
    { "STD: *", L"\uC2A4\uD0C0\uB514\uC2A4\uD2B8\uB85C\uC774\uC5B4: *" },
    { "TRN: *", L"\uC218\uC1A1\uC120: *" },
};
static std::wstring g_numTplKo;

static bool MatchNumTemplate(const char* pat, const std::string& s, std::vector<std::string>* caps) {
    caps->clear();
    size_t i = 0, j = 0, n = strlen(pat);
    while (i < n) {
        char p = pat[i];
        if (p == '#') {
            size_t st = j;
            while (j < s.size() && s[j] >= '0' && s[j] <= '9') ++j;
            if (j == st) return false;
            caps->push_back(s.substr(st, j - st));
            ++i;
        } else if (p == '*') {
            if (i + 1 < n) {
                // v14: '*' before a literal suffix (e.g. "* was Destroyed.", "Delete Pilot *?")
                size_t sufLen = n - (i + 1);
                if (s.size() < j + sufLen) return false;
                if (s.compare(s.size() - sufLen, sufLen, pat + i + 1, sufLen) != 0) return false;
                caps->push_back(s.substr(j, s.size() - sufLen - j));
                j = s.size();
                i = n;
            } else {
                caps->push_back(s.substr(j));
                j = s.size();
                ++i;
            }
        } else {
            if (j >= s.size() || s[j] != p) return false;
            ++j; ++i;
        }
    }
    return j == s.size();
}

static const std::wstring* LookupNumberTemplate(const char* s, std::string* keyOut) {
    if (!s || !*s) return NULL;
    std::string t(s);
    while (!t.empty() && (unsigned char)t.back() <= ' ') t.pop_back();
    size_t lead = 0; while (lead < t.size() && (unsigned char)t[lead] <= ' ') ++lead;
    if (lead) t.erase(0, lead);
    if (t.empty() || t.size() > 120) return NULL;
    for (size_t ti = 0; ti < sizeof(kNumTemplates) / sizeof(kNumTemplates[0]); ++ti) {
        std::vector<std::string> caps;
        if (!MatchNumTemplate(kNumTemplates[ti].pat, t, &caps)) continue;
        std::wstring out;
        size_t ci = 0;
        for (const wchar_t* p = kNumTemplates[ti].ko; *p; ++p) {
            if (*p == L'#' || *p == L'*') {
                if (ci < caps.size()) out += Utf8ToWideStr(caps[ci++]);
            } else {
                out.push_back(*p);
            }
        }
        if (out.empty() || !HasHangulW(out)) continue;
        g_numTplKo = out;
        if (keyOut) *keyOut = t;
        return &g_numTplKo;
    }
    return NULL;
}

// 16-bit HUD lookup (port of TIE95 LookupFlightDict): exact, trailing punctuation,
// then variants that drop 0xFE xx colour codes / normalise 0x01/0x02 tags to [ ] (v10: + clean key + number templates).
static const std::wstring* LookupFlightDict(const char* s, std::string* keyOut) {
    if (!s || !*s || g_dict.empty()) return NULL;
    std::string raw(s);
    auto it = g_dict.find(raw);
    if (it != g_dict.end() && HasHangulW(it->second)) { if (keyOut) *keyOut = raw; return &it->second; }
    {
        size_t n = raw.size();
        while (n > 1 && (raw[n - 1] == '.' || raw[n - 1] == '!' || raw[n - 1] == '?')) --n;
        if (n != raw.size()) {
            std::string t(raw.data(), n);
            auto jt = g_dict.find(t);
            if (jt != g_dict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = t; return &jt->second; }
        }
    }
    for (int mode = 0; mode < 4; ++mode) {
        std::string k; k.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            unsigned char c = (unsigned char)raw[i];
            if (c == 0xFE) { ++i; continue; }
            if (mode == 0) { k.push_back((char)c); }
            else if (mode == 1) { if (c == 0x02) k.push_back('['); else if (c == 0x01) k.push_back(']'); else if (c >= 0x20) k.push_back((char)c); }
            else if (mode == 2) { if (c >= 0x20) k.push_back((char)c); }
            else { if (c == 0x02) k.push_back('['); else if (c == 0x01) k.push_back(']'); else k.push_back((char)c); }
        }
        while (!k.empty() && (k.back() == ' ' || k.back() == '\r' || k.back() == '\n')) k.pop_back();
        if (k.empty()) continue;
        auto jt = g_dict.find(k);
        if (jt != g_dict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = k; return &jt->second; }
    }
    // v10: clean key (colour tags 0x01/0x02 dropped, spaces collapsed) + number templates
    {
        std::string nk;
        if (NormalizeKey(s, &nk)) {
            auto jt = g_dict.find(nk);
            if (jt != g_dict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = nk; return &jt->second; }
            if (const std::wstring* ko = LookupNumberTemplate(nk.c_str(), keyOut)) return ko;
        }
    }
    return NULL;
}

// 8-bit menu/briefing lookup: exact, then trimmed variants with 0x01/0x02 tags -> [ ] and stripped,
// then the clean key (tags dropped, spaces collapsed) and number templates (v10).
static const std::wstring* LookupDict8(const char* s, std::string* keyOut) {
    if (!s || !*s || g_dict.empty()) return NULL;
    std::string raw(s);
    auto it = g_dict.find(raw);
    if (it != g_dict.end() && HasHangulW(it->second)) { if (keyOut) *keyOut = raw; return &it->second; }
    for (int mode = 0; mode < 2; ++mode) {
        std::string k; k.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            unsigned char c = (unsigned char)raw[i];
            if (mode == 0) { if (c == 0x02) k.push_back('['); else if (c == 0x01) k.push_back(']'); else if (c >= 0x20) k.push_back((char)c); }
            else { if (c >= 0x20) k.push_back((char)c); }
        }
        while (!k.empty() && (unsigned char)k.back() <= ' ') k.pop_back();
        size_t lead = 0; while (lead < k.size() && (unsigned char)k[lead] <= ' ') ++lead;
        if (lead) k.erase(0, lead);
        if (k.empty()) continue;
        auto jt = g_dict.find(k);
        if (jt != g_dict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = k; return &jt->second; }
    }
    // v10: clean key (colour tags 0x01/0x02 dropped, spaces collapsed) + number templates
    {
        std::string nk;
        if (NormalizeKey(s, &nk)) {
            auto jt = g_dict.find(nk);
            if (jt != g_dict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = nk; return &jt->second; }
            if (const std::wstring* ko = LookupNumberTemplate(nk.c_str(), keyOut)) return ko;
        }
    }
    return NULL;
}

#ifndef XW_GENERAL_BUILD
// ---------------------------------------------------------------- logging (concise, capped)
static void EscapeForLogStr(const char* s, std::string* out) {
    out->clear();
    if (!s) return;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x20 && c < 0x7F) out->push_back((char)c);
        else { char b[8]; sprintf_s(b, "\\x%02X", c); *out += b; }
    }
}

static void LogTextOnce(const std::string& line) {
    if (!g_textLog) return;
    if (g_textLogLines >= 1000) return;
    if (g_seenText.find(line) != g_seenText.end()) return;
    g_seenText[line] = 1;
    ++g_textLogLines;
    fprintf(g_textLog, "%s\n", line.c_str());
    fflush(g_textLog);
}

static void LogUnmatchedStr(const char* s) {
    if (!s) return;
    std::string t(s);
    while (!t.empty() && (unsigned char)t.front() <= ' ') t.erase(t.begin());
    while (!t.empty() && (unsigned char)t.back() <= ' ') t.pop_back();
    if (t.size() < 2 || t.size() > 300) return;
    bool anyPrint = false;
    for (size_t i = 0; i < t.size(); ++i) if ((unsigned char)t[i] >= 0x20) { anyPrint = true; break; }
    if (!anyPrint) return;
    std::string esc; EscapeForLogStr(t.c_str(), &esc);
    if (g_unmatchedLog && g_seenUnmatched.size() < 800 && g_seenUnmatched.find(esc) == g_seenUnmatched.end()) {
        g_seenUnmatched[esc] = 1;
        fprintf(g_unmatchedLog, "%s\n", esc.c_str());
        fflush(g_unmatchedLog);
    }
    LogTextOnce("[MISS] \"" + esc + "\"");
}
#endif // !XW_GENERAL_BUILD (dev text log / unmatched log)

// ---------------------------------------------------------------- GDI text bitmap cache
static HDC g_memDC = NULL;
static HFONT g_hudFonts[40] = {0};      // Malgun Gothic Bold (16-bit HUD)
static HFONT g_briefFonts[3][40] = {{0}}; // [1]=Dotum normal, [2]=Dotum bold (8-bit briefing)

static HFONT GetHudFont(int px) {
    if (px < 8) px = 8;
    if (px > 36) px = 36;
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    if (!g_memDC) return NULL;
    if (!g_hudFonts[px]) {
        g_hudFonts[px] = CreateFontW(
            -px, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Malgun Gothic");
    }
    return g_hudFonts[px];
}

static HFONT GetBriefFont(int mode, int px) {
    if (mode != 1 && mode != 2) mode = 2;
    if (px < 9) px = 9;
    if (px > 36) px = 36;
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    if (!g_memDC) return NULL;
    if (!g_briefFonts[mode][px]) {
        int weight = (mode == 2) ? FW_BOLD : FW_NORMAL;
        g_briefFonts[mode][px] = CreateFontW(
            -px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
            HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Dotum");
    }
    return g_briefFonts[mode][px];
}

struct TextBitmap { int w; int h; int textW; std::vector<uint8_t> mask; };
static std::unordered_map<std::string, TextBitmap> g_bmpCache;

// v10: never hand colour tags / control bytes (0x01, 0x02, 0xFE ...) to GDI TextOutW.
static std::wstring SanitizeKo(const std::wstring& in) {
    std::wstring o; o.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        wchar_t c = in[i];
        if (c < 0x20 || c == 0x7F || c == 0xFEFF) continue;
        o.push_back(c);
    }
    return o;
}

// fontKind: 0 = Malgun Gothic (HUD), 1 = Dotum normal, 2 = Dotum bold (briefing)
static const TextBitmap* GetTextBitmap(const std::wstring& wsIn, int px, int fontKind) {
    std::wstring ws = SanitizeKo(wsIn);
    if (ws.empty() || px < 8 || px > 36) return NULL;
    char pre[32];
    sprintf_s(pre, sizeof(pre), "%d:%d|", fontKind, px);
    std::string key(pre);
    key += WideToUtf8Str(ws);
    auto it = g_bmpCache.find(key);
    if (it != g_bmpCache.end()) return &it->second;
    if (g_bmpCache.size() > 1500) g_bmpCache.clear();
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    if (!g_memDC) return NULL;
    HFONT hf = (fontKind == 0) ? GetHudFont(px) : GetBriefFont(fontKind, px);
    if (!hf) return NULL;
    HGDIOBJ oldF = SelectObject(g_memDC, hf);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(g_memDC, ws.c_str(), (int)ws.size(), &sz);
    int bmpW = sz.cx + 4, bmpH = sz.cy + 4;
    if (sz.cx <= 0 || bmpW <= 4 || bmpH <= 4 || bmpW > 800 || bmpH > 96) {
        SelectObject(g_memDC, oldF);
        return NULL;
    }
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = bmpW;
    bmi.bmiHeader.biHeight = -bmpH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    uint32_t* pixels = NULL;
    HBITMAP hbm = CreateDIBSection(g_memDC, &bmi, DIB_RGB_COLORS, (void**)&pixels, NULL, 0);
    if (!hbm || !pixels) {
        SelectObject(g_memDC, oldF);
        if (hbm) DeleteObject(hbm);
        return NULL;
    }
    HGDIOBJ oldB = SelectObject(g_memDC, hbm);
    memset(pixels, 0, (size_t)bmpW * (size_t)bmpH * 4);
    SetBkMode(g_memDC, TRANSPARENT);
    SetTextColor(g_memDC, RGB(255, 255, 255));
    TextOutW(g_memDC, 0, 0, ws.c_str(), (int)ws.size());
    GdiFlush();
    TextBitmap tb;
    tb.w = bmpW; tb.h = bmpH; tb.textW = sz.cx;
    tb.mask.resize((size_t)bmpW * (size_t)bmpH);
    for (int y = 0; y < bmpH; ++y) {
        uint32_t* row = pixels + (size_t)y * bmpW;
        for (int x = 0; x < bmpW; ++x)
            tb.mask[(size_t)y * bmpW + x] = ((row[x] & 0xFF) >= 0x66) ? 1 : 0;
    }
    SelectObject(g_memDC, oldB);
    SelectObject(g_memDC, oldF);
    DeleteObject(hbm);
    auto ins = g_bmpCache.emplace(key, std::move(tb));
    return &ins.first->second;
}

static bool IsRangeWritable(const void* p, size_t len) {
    const uint8_t* cur = (const uint8_t*)p;
    const uint8_t* end = cur + len;
    if (!cur || len == 0) return false;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(cur, &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
        DWORD prot = mbi.Protect & 0xFF;
        if (!(prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
              prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY)) return false;
        const uint8_t* next = (const uint8_t*)mbi.BaseAddress + mbi.RegionSize;
        if (next <= cur) return false;
        cur = next;
    }
    return true;
}

// ---------------------------------------------------------------- 8-bit menu / briefing renderer
static int g_last8Width = 0;

static bool Draw8bitKorean(const std::wstring& ko, int x, int y, uint8_t color, int bmode, int bpx) {
    g_last8Width = 0;
    const TextBitmap* bmp = GetTextBitmap(ko, bpx, bmode);
    if (!bmp) return false;
    uint8_t* surface = *(uint8_t**)(uintptr_t)XW_ADDR_8B_SURFACE;
    uint32_t pitch = *(uint32_t*)(uintptr_t)XW_ADDR_8B_PITCH;
    if (!surface || (uintptr_t)surface < 0x10000u) return false;
    if (pitch < 320 || pitch > 1024) return false;
    const int SCR_H = 480;
    if (!IsRangeWritable(surface, (size_t)pitch * SCR_H)) return false;

    int clipL = 0, clipT = 0, clipR = (int)pitch, clipB = SCR_H;
    int cl = (int)*(uint16_t*)(uintptr_t)XW_ADDR_CLIP_LEFT;
    int ct = (int)*(uint16_t*)(uintptr_t)XW_ADDR_CLIP_TOP;
    int cw = (int)*(uint16_t*)(uintptr_t)XW_ADDR_CLIP_WIDTH;
    int ch = (int)*(uint16_t*)(uintptr_t)XW_ADDR_CLIP_HEIGHT;
    if (cw > 0 && ch > 0 && cl >= 0 && ct >= 0 && cl + cw <= (int)pitch && ct + ch <= SCR_H) {
        clipL = cl; clipT = ct; clipR = cl + cw; clipB = ct + ch;
    }

    for (int by = 0; by < bmp->h; ++by) {
        int dy = y + by;
        if (dy < clipT || dy >= clipB) continue;
        uint8_t* dstRow = surface + (size_t)dy * pitch;
        const uint8_t* mrow = &bmp->mask[(size_t)by * bmp->w];
        for (int bx = 0; bx < bmp->w; ++bx) {
            if (!mrow[bx]) continue;
            int dx = x + bx;
            if (dx < clipL || dx >= clipR) continue;
            dstRow[dx] = color;
        }
    }
    g_last8Width = bmp->textW;
    return true;
}

// v17: the 0x46EA10 clipped-text path swaps [0x5BECB8] for this scratch strip (handle
// 0x4FC4F4, 0x6E00 = 28,160 bytes = 640 x 44 rows) while it draws the string at (0,0),
// then restores the screen and copies strip (0,0,w,h) to the real (x,y) (0x46DDB0).
static uint8_t* GetScratchSurfacePtr() {
    uint16_t h = *(uint16_t*)(uintptr_t)XW_ADDR_SCRATCH_HANDLE;
    if (h == 0) return NULL;
    uint8_t* p = *(uint8_t**)(uintptr_t)(XW_ADDR_RES_PTR_TABLE + (uint32_t)h * 4u);
    if ((uintptr_t)p < 0x10000u) return NULL;
    return p;
}

// Draw the Korean bitmap into the scratch strip at (0,0), ignoring the screen clip
// rectangle (the game's own strip copy clips to the real position). The strip is only
// 44 rows tall and the wrapper copies just the text height (rawH) from row 0, so centre
// the ink rows inside [0, rawH).
static bool Draw8bitKoreanStrip(const std::wstring& ko, uint8_t color, int bmode, int bpx, int textH) {
    g_last8Width = 0;
    const TextBitmap* bmp = GetTextBitmap(ko, bpx, bmode);
    if (!bmp) return false;
    uint8_t* surface = *(uint8_t**)(uintptr_t)XW_ADDR_8B_SURFACE;
    uint32_t pitch = *(uint32_t*)(uintptr_t)XW_ADDR_8B_PITCH;
    if (!surface || (uintptr_t)surface < 0x10000u) return false;
    if (pitch < 320 || pitch > 1024) return false;
    int rows = (int)(XW_SCRATCH_BYTES / pitch);
    if (rows < 24) return false;
    if (!IsRangeWritable(surface, (size_t)pitch * (size_t)rows)) return false;
    int first = -1, last = -1;
    for (int by = 0; by < bmp->h; ++by) {
        const uint8_t* mrow = &bmp->mask[(size_t)by * bmp->w];
        for (int bx = 0; bx < bmp->w; ++bx) if (mrow[bx]) { if (first < 0) first = by; last = by; }
    }
    if (first < 0) return false;
    int inkH = last - first + 1;
    int fitH = textH; if (fitH < 8) fitH = 8; if (fitH > rows) fitH = rows;
    int yoff = (fitH - inkH) / 2 - first;
    if (inkH > fitH) yoff = -first;
    for (int by = 0; by < bmp->h; ++by) {
        int dy = by + yoff;
        if (dy < 0 || dy >= fitH) continue;
        uint8_t* dstRow = surface + (size_t)dy * pitch;
        const uint8_t* mrow = &bmp->mask[(size_t)by * bmp->w];
        for (int bx = 0; bx < bmp->w && bx < (int)pitch; ++bx) {
            if (!mrow[bx]) continue;
            dstRow[bx] = color;
        }
    }
    g_last8Width = bmp->textW;
    return true;
}

static bool StartsWithKey(const char* s, const std::string& key) {
    if (!s || key.empty()) return false;
    while (*s && (unsigned char)*s <= ' ') ++s;
    size_t n = strlen(s);
    if (n < key.size()) return false;
    return memcmp(s, key.c_str(), key.size()) == 0;
}

// Remembers the last 8-bit Korean replacement so typewriter continuations
// ("X-W Red 1 (Y" after "X-W Red 1") become Korean prefix + English remainder.
struct Active8State { bool active; std::string enKey; std::wstring ko; int x; int y; int w; };
static Active8State g_active8 = { false, "", L"", 0, 0, 0 };
// v15: remember the last 8-bit line drawn so a briefing line that the game calls
// with x=0,y=0 (it never draws it at its real spot) can be placed under its predecessor.
static int g_last8x = 0, g_last8y = 0, g_last8h = 0;

static void __cdecl Hooked_GlyphBlit(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
    if (!g_origGlyphBlit) return;
    const char* s = (const char*)(uintptr_t)a2;
    if (!g_dict.empty() && s && (uintptr_t)s >= 0x10000u && !IsBadStringPtrA(s, 1) && *s) {
        int x = (int)(int16_t)(a3 & 0xFFFFu);
        int y = (int)(int16_t)(a4 & 0xFFFFu);
        uint8_t col = (uint8_t)(a5 & 0xFFu);
        int rawH = 12;
        if ((uintptr_t)a1 >= 0x10000u && !IsBadReadPtr((const void*)(uintptr_t)a1, 0x1Au)) {
            int16_t h = *(int16_t*)(uintptr_t)(a1 + 0x0Eu);
            if (h >= 6 && h <= 40) rawH = (int)h;
        }
        int fontH = rawH;
        if (fontH < 8) fontH = 8;
        if (fontH > 22) fontH = 22;
        int basePx = (int)(fontH * 0.92 + 0.5);
        if (basePx < 10) basePx = 10;
        int bmode, bpx;
        if (basePx > 12) { bmode = 1; bpx = basePx; if (bpx > 36) bpx = 36; }
        else { bmode = 2; bpx = basePx; if (bpx < 10) bpx = 10; if (bpx > 12) bpx = 12; }

        std::string key;
        const std::wstring* ko = LookupDict8(s, &key);
        if (ko) {
            // v17: clipped-text strip path of 0x46EA10. The game calls the blitter at
            // (0,0) while [0x5BECB8] is the 640x44 scratch strip, then copies the strip
            // to the real screen spot (0x46DDB0). Draw Korean at strip (0,0) so the
            // game's copy places it — and skip the original English.
            uint8_t* scr = GetScratchSurfacePtr();
            uint8_t* cur = *(uint8_t**)(uintptr_t)XW_ADDR_8B_SURFACE;
            bool inStrip = (scr && cur == scr && x == 0 && y == 0);
            if (inStrip) {
                if (Draw8bitKoreanStrip(*ko, col, bmode, bpx, rawH)) {
                    g_active8.active = false;
#ifndef XW_GENERAL_BUILD
                    std::string esc; EscapeForLogStr(s, &esc);
                    char pre[160];
                    sprintf_s(pre, sizeof(pre), "[HIT8STRIP] (raw 0,0) col=%u h=%d px=%d \"", (unsigned)col, rawH, bpx);
                    LogTextOnce(std::string(pre) + esc + "\" -> \"" + WideToUtf8Str(*ko) + "\"");
#endif
                    return;
                }
            }
            // v15 fallback: a wrapped briefing line occasionally arrives at x=0,y=0 on the
            // screen surface and is never drawn at its real position. Put it one line under
            // the last line drawn in the same font size. (Never on the scratch strip: that
            // surface is only 44 rows tall, so a screen y would write past it.)
            bool fix00 = false;
            if (!inStrip && x == 0 && y == 0 && rawH >= 17 && rawH <= 19 && g_last8h == rawH &&
                g_last8x >= 16 && g_last8y >= 16 && g_last8y < 300) {
                x = g_last8x; y = g_last8y + rawH + 1; fix00 = true;
            }
            if (Draw8bitKorean(*ko, x, y, col, bmode, bpx)) {
                g_active8.active = true;
                g_active8.enKey = key;
                g_active8.ko = *ko;
                g_active8.x = x;
                g_active8.y = y;
                g_active8.w = g_last8Width;
                g_last8x = x; g_last8y = y; g_last8h = rawH;
#ifndef XW_GENERAL_BUILD
                std::string esc; EscapeForLogStr(s, &esc);
                char pre[160];
                if (fix00) sprintf_s(pre, sizeof(pre), "[HIT8FIX] x=%d y=%d (raw 0,0) col=%u h=%d px=%d \"", x, y, (unsigned)col, rawH, bpx);
                else sprintf_s(pre, sizeof(pre), "[HIT8] x=%d y=%d col=%u h=%d px=%d \"", x, y, (unsigned)col, rawH, bpx);
                LogTextOnce(std::string(pre) + esc + "\" -> \"" + WideToUtf8Str(*ko) + "\"");
#endif
                return;
            }
        } else {
            if (g_active8.active && g_active8.x == x && g_active8.y == y && StartsWithKey(s, g_active8.enKey)) {
                const char* p = s;
                while (*p && (unsigned char)*p <= ' ') ++p;
                const char* rem = p + g_active8.enKey.size();
                if (*rem && Draw8bitKorean(g_active8.ko, x, y, col, bmode, bpx)) {
                    g_last8x = x; g_last8y = y; g_last8h = rawH;
                    uint32_t newA3 = (a3 & 0xFFFF0000u) | ((uint32_t)((x + g_last8Width) & 0xFFFF));
                    g_origGlyphBlit(a1, (uint32_t)(uintptr_t)rem, newA3, a4, a5, a6, a7);
                    return;
                }
            }
            if (g_active8.active && (g_active8.x != x || g_active8.y != y || !StartsWithKey(s, g_active8.enKey)))
                g_active8.active = false;
#ifndef XW_GENERAL_BUILD
            LogUnmatchedStr(s);
#endif
        }
    }
    g_origGlyphBlit(a1, a2, a3, a4, a5, a6, a7);
}

// ---------------------------------------------------------------- 16-bit HUD renderer (0x40BB90)
static int FlightDrawPx(int rawH) {
    int drawPx = (rawH >= 16) ? (rawH * 72 / 100) : rawH;
    if (drawPx < 9) drawPx = 9;
    if (drawPx > 22) drawPx = 22;
    return drawPx;
}

static bool g_hudGeomLogged = false;

static bool Draw16bitKorean(const std::wstring& ko) {
    uint8_t* fbBase = *(uint8_t**)(uintptr_t)XW_ADDR_FRAMEBUF;
    if (!fbBase || (uintptr_t)fbBase < 0x10000u) return false;
    int16_t curX = *(int16_t*)(uintptr_t)XW_ADDR_CURSOR_X;
    int16_t curY = *(int16_t*)(uintptr_t)XW_ADDR_CURSOR_Y;
    uint8_t colorIdx = *(uint8_t*)(uintptr_t)XW_ADDR_TEXT_COLOR;
    uint16_t px = ((uint16_t*)(uintptr_t)XW_ADDR_PALETTE16)[colorIdx];
    int left   = (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_LEFT;
    int right  = (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_RIGHT;
    int top    = (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_TOP;
    int bottom = (int)*(uint16_t*)(uintptr_t)XW_ADDR_BOUND_BOTTOM;
    if (right <= left || bottom <= top || right > 640 || bottom > 480) return false;
    if (curX < -320 || curX > 700 || curY < -64 || curY > 520) return false;
    int rawH = *(uint8_t*)(uintptr_t)XW_ADDR_LINE_HEIGHT;
    if (rawH < 6 || rawH > 24) rawH = 9;
    int drawPx = FlightDrawPx(rawH);
    const TextBitmap* bmp = GetTextBitmap(ko, drawPx, 0);
    if (!bmp) return false;
    if (!IsRangeWritable(fbBase, (size_t)640 * 480 * 2)) return false;
    uint32_t* lines = (uint32_t*)(uintptr_t)XW_ADDR_LINES16;
    const uint32_t maxOff = 640u * 480u * 2u - 640u * 2u;
    if (!g_hudGeomLogged) {
        g_hudGeomLogged = true;
        LogMsg("[HUDGEOM] fb=%p line0=%u line1=%u line100=%u line479=%u\n",
               fbBase, lines[0], lines[1], lines[100], lines[479]);
    }
    for (int by = 0; by < bmp->h; ++by) {
        int dy = (int)curY + by;
        if (dy < top || dy >= bottom || dy < 0 || dy >= 480) continue;
        uint32_t off = lines[dy];
        if (off > maxOff) continue;
        uint16_t* row = (uint16_t*)(fbBase + off);
        const uint8_t* mrow = &bmp->mask[(size_t)by * bmp->w];
        for (int bx = 0; bx < bmp->w; ++bx) {
            if (!mrow[bx]) continue;
            int dx = (int)curX + bx;
            if (dx < left || dx >= right || dx < 0 || dx >= 640) continue;
            row[dx] = px;
        }
    }
    *(int16_t*)(uintptr_t)XW_ADDR_CURSOR_X = (int16_t)(curX + bmp->textW);
#ifndef XW_GENERAL_BUILD
    static int g_rlogs = 0;
    if (g_rlogs < 20) {
        ++g_rlogs;
        LogMsg("[HUDKO] x=%d y=%d rawH=%d px=%d w=%d col=%u bnd=%d,%d,%d,%d\n",
               (int)curX, (int)curY, rawH, drawPx, bmp->textW, (unsigned)colorIdx, left, right, top, bottom);
    }
#endif
    return true;
}

static void __cdecl Hooked_DrawColoredString(const char* s) {
    if (!g_origDrawColoredString) return;
    if (s && *s && !g_dict.empty() && !IsBadStringPtrA(s, 1)) {
        uint32_t mode = *(uint32_t*)(uintptr_t)XW_ADDR_MODE;
        uint32_t dcfn = *(uint32_t*)(uintptr_t)XW_ADDR_DRAWCHAR_SLOT;
        if ((mode == 0x111u || mode == 0x1FFu) && dcfn == 0x00420450u) {
            std::string key;
            const std::wstring* ko = LookupFlightDict(s, &key);
            if (ko) {
                if (Draw16bitKorean(*ko)) {
#ifndef XW_GENERAL_BUILD
                    std::string esc; EscapeForLogStr(s, &esc);
                    LogTextOnce("[HIT16] \"" + esc + "\" -> \"" + WideToUtf8Str(*ko) + "\"");
#endif
                    return;
                }
            } else {
#ifndef XW_GENERAL_BUILD
                LogUnmatchedStr(s);
#endif
            }
        }
    }
    g_origDrawColoredString(s);
}

static short __cdecl Hooked_MeasureColoredString(const char* s) {
    if (s && *s && !g_dict.empty() && !IsBadStringPtrA(s, 1)) {
        uint32_t mode = *(uint32_t*)(uintptr_t)XW_ADDR_MODE;
        uint32_t dcfn = *(uint32_t*)(uintptr_t)XW_ADDR_DRAWCHAR_SLOT;
        if ((mode == 0x111u || mode == 0x1FFu) && dcfn == 0x00420450u) {
            const std::wstring* ko = LookupFlightDict(s, NULL);
            if (ko) {
                int rawH = *(uint8_t*)(uintptr_t)XW_ADDR_LINE_HEIGHT;
                if (rawH < 6 || rawH > 24) rawH = 9;
                int drawPx = FlightDrawPx(rawH);
                const TextBitmap* bmp = GetTextBitmap(*ko, drawPx, 0);
                if (bmp) return (short)bmp->textW;
            }
        }
    }
    return g_origMeasureColored(s);
}

// ---------------------------------------------------------------- hook installation
static bool InstallJmpHook(uint32_t va, const uint8_t* expect, int expectLen, void* hookFn, uint8_t* tramp, void** origOut, const char* tag) {
    uint8_t* target = (uint8_t*)(uintptr_t)va;
    if (memcmp(target, expect, (size_t)expectLen) != 0) {
        LogMsg("[KO] [ERR] prologue mismatch at 0x%08X (%s) - skipped\n", va, tag);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(tramp, 32, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[KO] [ERR] VirtualProtect tramp failed (%s)\n", tag);
        return false;
    }
    memcpy(tramp, target, (size_t)expectLen);
    tramp[expectLen] = 0xE9;
    int32_t backRel = (int32_t)((target + expectLen) - (tramp + expectLen + 5));
    memcpy(tramp + expectLen + 1, &backRel, 4);
    *origOut = (void*)tramp;

    if (!VirtualProtect(target, (SIZE_T)expectLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[KO] [ERR] VirtualProtect target failed (%s)\n", tag);
        return false;
    }
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)hookFn - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (int i = 5; i < expectLen; ++i) target[i] = 0x90;
    VirtualProtect(target, (SIZE_T)expectLen, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, (SIZE_T)expectLen);
    LogMsg("[KO] installed %s hook at 0x%08X (stole %d bytes)\n", tag, va, expectLen);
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
        LogMsg("[KO] timeout waiting for decrypted code - Korean hooks NOT installed\n");
        return 0;
    }
#ifndef XW_GENERAL_BUILD
    fopen_s(&g_textLog, "xwing_text_log.txt", "w");
    fopen_s(&g_unmatchedLog, "xwing_unmatched_drawstring.txt", "w");
#endif
    LoadDictionary();
    LogMsg("[KO] decrypted code detected; installing Korean hooks (dict=%d)\n", g_dictCount);
    InstallJmpHook(XW_ADDR_DRAW_COLORED_STRING, kDrawExp, 7, (void*)Hooked_DrawColoredString, g_trampDrawColored, (void**)&g_origDrawColoredString, "DrawColoredString");
    InstallJmpHook(XW_ADDR_MEASURE_COLORED, kMeasExp, 9, (void*)Hooked_MeasureColoredString, g_trampMeasureColored, (void**)&g_origMeasureColored, "MeasureColoredString");
    InstallJmpHook(XW_ADDR_GLYPH_BLIT, kBlitExp, 8, (void*)Hooked_GlyphBlit, g_trampGlyphBlit, (void**)&g_origGlyphBlit, "GlyphBlit");
    LogMsg("[KO] Korean hook install finished\n");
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
#ifdef XW_GENERAL_BUILD
        fopen_s(&g_log, "xwing_korean_log.txt", "w");
        LogMsg("=== X-Wing Korean patch v17 general (16b HUD + 8b menu/briefing + v17 dict; no joystick hooks) ===\n");
#else
        fopen_s(&g_log, "xwing_joy_log.txt", "w");
        LogMsg("=== X-Wing Korean patch v17 (joy bridge v6 + 16b HUD + 8b menu/briefing + v17 dict) ===\n");
#endif
        char exe[MAX_PATH] = {0};
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        LogMsg("[INFO] exe=%s\n", exe);
        LoadSystemDSound();
#ifndef XW_GENERAL_BUILD
        CreateThread(NULL, 0, JoyHookThread, NULL, 0, NULL);
#endif
        CreateThread(NULL, 0, MsgBoxHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, TextHookThread, NULL, 0, NULL);
        LogMsg("[KO] Korean text hook thread started\n");
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
