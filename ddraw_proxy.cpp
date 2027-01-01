// ============================================================================
// X-Wing Alliance (XWINGALLIANCE.EXE, Steam v2.02) - JOYSTICK BRIDGE v4
// dsound.dll proxy (x86)
//
// Why: XWA reads joysticks through WinMM only (joyGetNumDevs / joyGetDevCapsA /
// joyGetPosEx) and scans ids 0..15. On this PC the WinMM list holds only Razer
// keyboard/keypad virtual controllers (0x1532) and the real
// "SideWinder Force Feedback 2 Joystick" (045E:001B) is NOT in the WinMM list
// at all - it is only reachable through DirectInput8. (v3 probe log, 2027-01-01)
//
// What this DLL does:
//   * It is a dsound.dll proxy (same 7 DirectSound exports forwarded to the
//     system dsound.dll as v1..v3). Audio path is untouched.
//   * It replaces the game's IAT slots for
//         joyGetNumDevs  (0x005A92B4)
//         joyGetDevCapsA (0x005A92A8)
//         joyGetPosEx    (0x005A92A4)
//     with a virtual WinMM joystick device on id 0 ("SideWinder FF2 (Bridge)",
//     wMid=0x045E wPid=0x001B, 4 axes, 8 buttons, POV hat). All other ids
//     (the Razer virtual pads) are hidden: caps -> JOYERR_PARMS,
//     posEx -> JOYERR_UNPLUGGED.
//   * The virtual device's data is read from the real stick through
//     DirectInput8: DirectInput8Create -> EnumDevices(DI8DEVCLASS_GAMECTRL,
//     DIEDFL_ATTACHEDONLY) -> Razer (vendor 0x1532) skipped, prefer
//     vendor 0x045E / product 0x001B or a name containing "SideWinder"
//     (else the first non-Razer game controller) -> CreateDevice ->
//     SetCooperativeLevel(DISCL_NONEXCLUSIVE | DISCL_BACKGROUND) ->
//     SetDataFormat(DIJOYSTATE2-equivalent, 272 bytes) ->
//     axis range 0..65535 (deadzone 0, saturation 10000) -> Acquire ->
//     Poll + GetDeviceState (DIERR_INPUTLOST / DIERR_NOTACQUIRED -> Acquire).
//     Because the level is NONEXCLUSIVE | BACKGROUND the reader never takes the
//     device away from XWA's own DirectInput force-feedback device.
//   * DirectInputCreateA (0x005A9020, DINPUT.dll) is NOT blocked: the game's
//     call goes straight through to the original (only a call log is kept),
//     so XWA's own DirectInput force feedback init works as before.
//
// WinMM JOYINFOEX <- DIJOYSTATE2 mapping (virtual id 0):
//     dwXpos = lX            (stick X)
//     dwYpos = lY            (stick Y)
//     dwZpos = rglSlider[0]  (throttle lever)
//     dwRpos = lRz           (Z rotation / twist = rudder)
//     dwUpos = lZ, dwVpos = lRx  (not claimed in caps, unused by XWA)
//     dwButtons = rgbButtons[0..7] -> bits 0..7
//     dwButtonNumber = number of pressed buttons
//     dwPOV = rgdwPOV[0] centi-degrees, 0xFFFF when centered
//
// Output (game folder = current directory): xwa_joy_log.txt  (refreshed every
// line, [SUM]/[POS] every 3 s).
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <mmsystem.h>
#include <dinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

// MSVC's dinput.h hides DIDFT_OPTIONAL (it is used by the official c_dfDIJoystick2 data format)
#ifndef DIDFT_OPTIONAL
#define DIDFT_OPTIONAL 0x80000000
#endif
#ifndef DIDOI_ASPECTPOSITION
#define DIDOI_ASPECTPOSITION 0x00000100
#endif

// ---- exe addresses (image base 0x00400000) --------------------------------
#define VA_IAT_DINPUT_CREATEA 0x005A9020u   // DINPUT.dll!DirectInputCreateA (FF only, passed through)
#define VA_IAT_JOYGETPOSEX    0x005A92A4u   // WINMM.dll!joyGetPosEx
#define VA_IAT_JOYGETDEVCAPSA 0x005A92A8u   // WINMM.dll!joyGetDevCapsA
#define VA_IAT_JOYGETNUMDEVS  0x005A92B4u   // WINMM.dll!joyGetNumDevs

// ---- XWA joystick globals (.data/.bss, not encrypted; read-only for logging)
#define VA_JOY_DEV_IDS        0x009F688Cu   // DWORD[2]  slot -> winmm device id
#define VA_JOY_BYTE_94        0x009F6894u
#define VA_JOY_BYTE_95        0x009F6895u
#define VA_JOY_CONNECTED      0x009F6896u   // byte[2]   slot connected flag
#define VA_JOY_HASPOV         0x009F6898u   // byte[2]   slot has POV hat
#define VA_JOY_NUMBUTTONS     0x009F689Au   // byte[2]   slot number of buttons
#define VA_JOY_MAIN_INDEX     0x009F691Eu   // byte      main controller index

#define LOG_VER               "v4"
#define DETAIL_LIMIT          48            // detailed [GAME] lines per API

// ---- virtual joystick identity (id 0) -------------------------------------
#define VJOY_MID              0x045Eu
#define VJOY_PID              0x001Bu
#define VJOY_NAME             "SideWinder FF2 (Bridge)"
#define VJOY_NUMBUTTONS       8u
#define VJOY_NUMAXES          4u
#define VJOY_MAXAXES          6u
#define VJOY_MAXBUTTONS       32u

// ---- types ----------------------------------------------------------------
typedef UINT     (WINAPI *PFN_joyGetNumDevs)(void);
typedef MMRESULT (WINAPI *PFN_joyGetDevCapsA)(UINT, LPJOYCAPSA, UINT);
typedef MMRESULT (WINAPI *PFN_joyGetPosEx)(UINT, LPJOYINFOEX);
typedef HRESULT  (WINAPI *PFN_DirectInputCreateA)(HINSTANCE, DWORD, LPVOID*, LPUNKNOWN);
typedef HRESULT  (WINAPI *PFN_DirectInput8Create)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);

// ---- state ----------------------------------------------------------------
static HMODULE g_ds = NULL;
static FILE* g_log = NULL;
static CRITICAL_SECTION g_cs;
static bool g_csInit = false;
static DWORD g_t0 = 0;
static char g_exePath[MAX_PATH] = {0};

static FARPROC g_fn_DirectSoundCreate = NULL;
static FARPROC g_fn_DirectSoundEnumerateA = NULL;
static FARPROC g_fn_DirectSoundEnumerateW = NULL;
static FARPROC g_fn_DirectSoundCreate8 = NULL;
static FARPROC g_fn_DirectSoundCaptureCreate = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumA = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumW = NULL;

// IAT originals (saved just before patching)
static PFN_DirectInputCreateA g_iatOrig_DICreateA = NULL;
static bool g_iatHooked_numDevs = false, g_iatHooked_capsA = false, g_iatHooked_posEx = false, g_iatHooked_diCreate = false;

// game call counters
static volatile LONG g_cnt_numDevs = 0;
static volatile LONG g_cnt_caps = 0;
static volatile LONG g_cnt_posEx = 0;
static volatile LONG g_cnt_diCreate = 0;
static volatile LONG g_capsCalls[16];
static volatile LONG g_capsOk[16];
static volatile LONG g_capsLastRet[16];
static volatile LONG g_posCalls[16];
static volatile LONG g_posOk[16];
static volatile LONG g_posLastRet[16];
static volatile DWORD g_posLastFlags[16];
static volatile LONG g_posOtherIds = 0;
static volatile LONG g_deniedNotReady = 0;
static volatile LONG g_neutralServed = 0;

// ---- selection / DirectInput8 state ---------------------------------------
#define SEL_PENDING   0
#define SEL_FOUND     1
#define SEL_NOTFOUND  2

static volatile LONG g_phase = SEL_PENDING;
static HANDLE g_hSelDone = NULL;            // manual-reset: first selection attempt finished
static CRITICAL_SECTION g_openCs;           // serialises open attempts (reader thread + hook retry)
static volatile DWORD g_lastOpenTryTick = 0;
static IDirectInput8A* g_di8 = NULL;
static IDirectInputDevice8A* g_dev = NULL;
static HWND g_hwnd = NULL;                  // hidden window (only used if coop level needs one)
static char g_devName[260] = {0};
static char g_devInst[64] = {0};
static char g_devProd[64] = {0};
static int  g_devSelIdx = -1;
static int  g_axisSeen = 0, g_axisRangeOk = 0, g_axisRangeFail = 0;

// reader loop counters
static volatile LONG g_samples = 0;
static volatile LONG g_readErrs = 0;
static volatile LONG g_acquireTry = 0;
static volatile LONG g_acquireOk = 0;
static volatile LONG g_acquireFails = 0;
static volatile LONG g_lastHr = 0;
static volatile LONG g_reopenCount = 0;

// snapshot of the last DI8 state (guarded by g_cs)
struct Snap {
    bool  valid;
    DWORD tick;
    DWORD x, y, z, r, u, v;             // virtual WinMM values 0..65535
    DWORD buttons;                      // 8 bits
    DWORD btnCount;
    DWORD pov;                          // centi-degrees, 0xFFFF = centered
    LONG  rawLX, rawLY, rawLZ, rawLRx, rawLRy, rawLRz, rawSl0, rawSl1;
    DWORD rawPov;
};
static Snap g_snap;

// seen min/max over the run (to prove the axes move even between [POS] samples)
static volatile LONG g_seenMin[4] = { 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF };
static volatile LONG g_seenMax[4] = { -1, -1, -1, -1 };
static volatile LONG g_btnSeen = 0;

// ---- GUID constants (own copies; no dxguid.lib dependency) -----------------
static const GUID kIID_IDirectInput8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
static const GUID kGuidAxisX  = { 0xA36D02E0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidAxisY  = { 0xA36D02E1, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidAxisZ  = { 0xA36D02E2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidAxisRz = { 0xA36D02E3, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidSlider = { 0xA36D02E4, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidAxisRx = { 0xA36D02F4, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidAxisRy = { 0xA36D02F5, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidPov    = { 0xA36D02F2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

// our own c_dfDIJoystick2-equivalent data format (DIJOYSTATE2 layout, 272 B)
#define DF_OBJ_MAX 144
static DIOBJECTDATAFORMAT g_dfObjs[DF_OBJ_MAX];
static DIDATAFORMAT g_df;

// ---- small helpers ---------------------------------------------------------
static double Elapsed() { return (double)(GetTickCount() - g_t0) / 1000.0; }

static void Log(const char* fmt, ...) {
    if (!g_log) return;
    if (g_csInit) EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    if (g_csInit) LeaveCriticalSection(&g_cs);
}

static const char* ErrName(MMRESULT r) {
    switch (r) {
    case 0:   return "JOYERR_NOERROR";
    case 2:   return "MMSYSERR_BADDEVICEID";
    case 3:   return "MMSYSERR_NOTENABLED";
    case 4:   return "MMSYSERR_ALLOCATED";
    case 5:   return "MMSYSERR_INVALHANDLE";
    case 6:   return "MMSYSERR_NODRIVER";
    case 7:   return "MMSYSERR_NOMEM";
    case 8:   return "MMSYSERR_NOTSUPPORTED";
    case 10:  return "MMSYSERR_INVALFLAG";
    case 11:  return "MMSYSERR_INVALPARAM";
    case 165: return "JOYERR_PARMS";
    case 166: return "JOYERR_NOCANDO";
    case 167: return "JOYERR_UNPLUGGED";
    default:  return "ERR";
    }
}

static const char* HrName(HRESULT hr) {
    switch (hr) {
    case S_OK:                          return "S_OK";
    case DI_NOEFFECT:                   return "DI_NOEFFECT";
    case DIERR_INPUTLOST:               return "DIERR_INPUTLOST";
    case DIERR_NOTACQUIRED:             return "DIERR_NOTACQUIRED";
    case DIERR_UNPLUGGED:               return "DIERR_UNPLUGGED";
    case DIERR_OTHERAPPHASPRIO:         return "DIERR_OTHERAPPHASPRIO";
    case DIERR_INVALIDPARAM:            return "DIERR_INVALIDPARAM";
    case DIERR_NOTINITIALIZED:          return "DIERR_NOTINITIALIZED";
    default:                            return "HR";
    }
}

static int PopCount(DWORD v) {
    int c = 0; while (v) { c += (int)(v & 1); v >>= 1; } return c;
}

static const char* PovStr(char* b, size_t n, DWORD pov) {
    if ((pov & 0xFFFFu) == 0xFFFFu) sprintf_s(b, n, "centered(0xFFFF)");
    else sprintf_s(b, n, "%u.%02u deg (raw 0x%X)", pov / 100u, pov % 100u, pov);
    return b;
}

static void CapsFlagStr(UINT c, char* out, size_t n) {
    size_t o = 0; out[0] = 0;
    static const struct { UINT bit; const char* nm; } t[] = {
        { JOYCAPS_HASZ, "HASZ" }, { JOYCAPS_HASR, "HASR" }, { JOYCAPS_HASU, "HASU" },
        { JOYCAPS_HASV, "HASV" }, { JOYCAPS_HASPOV, "HASPOV" }, { JOYCAPS_POV4DIR, "POV4DIR" },
        { JOYCAPS_POVCTS, "POVCTS" } };
    for (int i = 0; i < (int)(sizeof(t) / sizeof(t[0])); ++i) {
        if (c & t[i].bit) {
            if (o && o + 1 < n) out[o++] = ',';
            size_t l = strlen(t[i].nm);
            if (o + l + 1 < n) { memcpy(out + o, t[i].nm, l); o += l; }
        }
    }
    out[o] = 0;
    if (!out[0] && n > 2) strcpy_s(out, n, "none");
}

static void CopyName(char* dst, size_t dstSz, const char* src, size_t maxLen) {
    if (!dstSz) return;
    size_t i = 0;
    if (src) { for (; i < maxLen && i + 1 < dstSz && src[i]; ++i) dst[i] = src[i]; }
    dst[i] = 0;
}

static void GuidStr(const GUID& g, char* out, size_t n) {
    sprintf_s(out, n, "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
              (unsigned long)g.Data1, g.Data2, g.Data3,
              g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

// guarded memory reads (XWA globals; only used for read-only logging)
static bool ReadByte(uint32_t va, unsigned char* out) {
    const void* p = (const void*)(uintptr_t)va;
    if (IsBadReadPtr(p, 1)) return false;
    *out = *(const unsigned char*)p; return true;
}
static bool ReadDword(uint32_t va, uint32_t* out) {
    const void* p = (const void*)(uintptr_t)va;
    if (IsBadReadPtr(p, 4)) return false;
    *out = *(const uint32_t*)p; return true;
}

static void GlobalsStr(char* out, size_t n) {
    unsigned char c0 = 0, c1 = 0, p0 = 0, p1 = 0, b0 = 0, b1 = 0, b94 = 0, b95 = 0, mi = 0;
    uint32_t id0 = 0, id1 = 0;
    bool ok = true;
    ok &= ReadByte(VA_JOY_CONNECTED + 0, &c0);
    ok &= ReadByte(VA_JOY_CONNECTED + 1, &c1);
    ok &= ReadByte(VA_JOY_HASPOV + 0, &p0);
    ok &= ReadByte(VA_JOY_HASPOV + 1, &p1);
    ok &= ReadByte(VA_JOY_NUMBUTTONS + 0, &b0);
    ok &= ReadByte(VA_JOY_NUMBUTTONS + 1, &b1);
    ok &= ReadByte(VA_JOY_BYTE_94, &b94);
    ok &= ReadByte(VA_JOY_BYTE_95, &b95);
    ok &= ReadByte(VA_JOY_MAIN_INDEX, &mi);
    ok &= ReadDword(VA_JOY_DEV_IDS + 0, &id0);
    ok &= ReadDword(VA_JOY_DEV_IDS + 4, &id1);
    if (!ok) { sprintf_s(out, n, "(globals unreadable)"); return; }
    sprintf_s(out, n,
        "conn=[%u,%u] hasPOV=[%u,%u] numButtons=[%u,%u] ids=[%u,%u] mainIdx=%u b94=%u b95=%u",
        c0, c1, p0, p1, b0, b1, id0, id1, mi, b94, b95);
}

// ===========================================================================
// DirectInput8 side: our own hidden window (fallback only)
// ===========================================================================
static bool EnsureHiddenWindow() {
    if (g_hwnd) return true;
    // user32.dll is resolved at runtime (the build links no user32.lib)
    typedef ATOM (WINAPI *PFN_RegisterClassExA)(const WNDCLASSEXA*);
    typedef HWND (WINAPI *PFN_CreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
    typedef LRESULT (WINAPI *PFN_DefWindowProcA)(HWND, UINT, WPARAM, LPARAM);
    HMODULE hu = GetModuleHandleA("user32.dll");
    if (!hu) hu = LoadLibraryA("user32.dll");
    if (!hu) { Log("[DI8] user32.dll not available - hidden window not created"); return false; }
    PFN_RegisterClassExA pReg = (PFN_RegisterClassExA)(void*)GetProcAddress(hu, "RegisterClassExA");
    PFN_CreateWindowExA pCrt = (PFN_CreateWindowExA)(void*)GetProcAddress(hu, "CreateWindowExA");
    PFN_DefWindowProcA pDef = (PFN_DefWindowProcA)(void*)GetProcAddress(hu, "DefWindowProcA");
    if (!pReg || !pCrt || !pDef) { Log("[DI8] user32 window functions not found"); return false; }
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSEXA wc; ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = (WNDPROC)pDef;
    wc.hInstance = hi;
    wc.lpszClassName = "XWAJoyBridgeWnd";
    ATOM a = pReg(&wc);
    DWORD e = GetLastError();
    if (!a && e != ERROR_CLASS_ALREADY_EXISTS) { Log("[DI8] RegisterClassExA failed err=%lu", e); return false; }
    g_hwnd = pCrt(0, "XWAJoyBridgeWnd", "xwa_joybridge", WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    if (!g_hwnd) { Log("[DI8] CreateWindowExA(hidden) failed err=%lu", GetLastError()); return false; }
    Log("[DI8] hidden window created hwnd=%p class=XWAJoyBridgeWnd", (void*)g_hwnd);
    return true;
}

// ===========================================================================
// data format: same layout as c_dfDIJoystick2 (DIJOYSTATE2, 272 B)
// ===========================================================================
static void BuildDataFormat() {
    if (g_df.dwSize) return;
    int n = 0;
    const DWORD ax = DIDFT_OPTIONAL | DIDFT_AXIS | DIDFT_ANYINSTANCE;
    const DWORD pov = DIDFT_OPTIONAL | DIDFT_POV | DIDFT_ANYINSTANCE;
    const DWORD btn = DIDFT_OPTIONAL | DIDFT_BUTTON | DIDFT_ANYINSTANCE;
    ZeroMemory(g_dfObjs, sizeof(g_dfObjs));

    #define DF_ADD_AXIS(g, field) do { \
        g_dfObjs[n].pguid = &(g); \
        g_dfObjs[n].dwOfs = (DWORD)FIELD_OFFSET(DIJOYSTATE2, field); \
        g_dfObjs[n].dwType = ax; \
        g_dfObjs[n].dwFlags = DIDOI_ASPECTPOSITION; ++n; } while (0)

    DF_ADD_AXIS(kGuidAxisX,  lX);
    DF_ADD_AXIS(kGuidAxisY,  lY);
    DF_ADD_AXIS(kGuidAxisZ,  lZ);
    DF_ADD_AXIS(kGuidAxisRx, lRx);
    DF_ADD_AXIS(kGuidAxisRy, lRy);
    DF_ADD_AXIS(kGuidAxisRz, lRz);
    g_dfObjs[n].pguid = &kGuidSlider; g_dfObjs[n].dwOfs = (DWORD)FIELD_OFFSET(DIJOYSTATE2, rglSlider[0]); g_dfObjs[n].dwType = ax; g_dfObjs[n].dwFlags = DIDOI_ASPECTPOSITION; ++n;
    g_dfObjs[n].pguid = &kGuidSlider; g_dfObjs[n].dwOfs = (DWORD)FIELD_OFFSET(DIJOYSTATE2, rglSlider[1]); g_dfObjs[n].dwType = ax; g_dfObjs[n].dwFlags = DIDOI_ASPECTPOSITION; ++n;
    for (int i = 0; i < 4; ++i) {
        g_dfObjs[n].pguid = &kGuidPov;
        g_dfObjs[n].dwOfs = (DWORD)(FIELD_OFFSET(DIJOYSTATE2, rgdwPOV) + i * sizeof(DWORD));
        g_dfObjs[n].dwType = pov; g_dfObjs[n].dwFlags = 0; ++n;
    }
    for (int i = 0; i < 128; ++i) {
        g_dfObjs[n].pguid = NULL;   // same as c_dfDIJoystick2: buttons are matched by type/instance, in order
        g_dfObjs[n].dwOfs = (DWORD)(FIELD_OFFSET(DIJOYSTATE2, rgbButtons) + i);
        g_dfObjs[n].dwType = btn; g_dfObjs[n].dwFlags = 0; ++n;
    }
    #undef DF_ADD_AXIS

    g_df.dwSize = sizeof(DIDATAFORMAT);
    g_df.dwObjSize = sizeof(DIOBJECTDATAFORMAT);
    g_df.dwFlags = DIDF_ABSAXIS;
    g_df.dwDataSize = sizeof(DIJOYSTATE2);
    g_df.dwNumObjs = (DWORD)n;
    g_df.rgodf = g_dfObjs;
}

// enumerate axes: set range 0..65535, deadzone 0, saturation 10000
static BOOL CALLBACK EnumAxesCb(LPCDIDEVICEOBJECTINSTANCEA oi, LPVOID pContext) {
    if (!oi || oi->dwSize < 4) return DIENUM_CONTINUE;
    IDirectInputDevice8A* dev = (IDirectInputDevice8A*)pContext;
    if (!dev) return DIENUM_CONTINUE;
    ++g_axisSeen;
    char nm[64] = "";
    if (oi->dwSize >= 292) CopyName(nm, sizeof(nm), oi->tszName, sizeof(oi->tszName));

    DIPROPRANGE pr; ZeroMemory(&pr, sizeof(pr));
    pr.diph.dwSize = sizeof(DIPROPRANGE);
    pr.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    pr.diph.dwObj = oi->dwType;
    pr.diph.dwHow = DIPH_BYID;
    pr.lMin = 0; pr.lMax = 65535;
    HRESULT hrRange = dev->SetProperty(DIPROP_RANGE, &pr.diph);

    DIPROPDWORD pd; ZeroMemory(&pd, sizeof(pd));
    pd.diph.dwSize = sizeof(DIPROPDWORD);
    pd.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    pd.diph.dwObj = oi->dwType;
    pd.diph.dwHow = DIPH_BYID;
    pd.dwData = 0;
    HRESULT hrDz = dev->SetProperty(DIPROP_DEADZONE, &pd.diph);
    pd.dwData = 10000;
    HRESULT hrSat = dev->SetProperty(DIPROP_SATURATION, &pd.diph);

    DIPROPRANGE gr; ZeroMemory(&gr, sizeof(gr));
    gr.diph.dwSize = sizeof(DIPROPRANGE);
    gr.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    gr.diph.dwObj = oi->dwType;
    gr.diph.dwHow = DIPH_BYID;
    gr.lMin = -1; gr.lMax = -1;
    HRESULT hrGet = dev->GetProperty(DIPROP_RANGE, &gr.diph);

    if (SUCCEEDED(hrRange)) ++g_axisRangeOk; else ++g_axisRangeFail;

    Log("[DI8]   axis type=0x%08X ofs=0x%X name=\"%s\" | SetProperty RANGE 0..65535 -> hr=0x%08X | DEADZONE 0 -> 0x%08X | SATURATION 10000 -> 0x%08X | now range=%ld..%ld (hr=0x%08X)",
        oi->dwType, oi->dwOfs, nm, (unsigned)hrRange, (unsigned)hrDz, (unsigned)hrSat,
        gr.lMin, gr.lMax, (unsigned)hrGet);
    return DIENUM_CONTINUE;
}

// ===========================================================================
// DirectInput8 device enumeration / selection
// ===========================================================================
struct DevRec {
    GUID inst; GUID prod;
    DWORD devType; DWORD size;
    char name[260]; char prodName[260];
};
static DevRec g_devs[32];
static int g_devCount = 0;

static BOOL CALLBACK DiEnumCb(LPCDIDEVICEINSTANCEA inst, LPVOID) {
    if (!inst) return DIENUM_CONTINUE;
    if (g_devCount >= 32) return DIENUM_STOP;
    if (inst->dwSize < 4) return DIENUM_CONTINUE;
    DevRec& d = g_devs[g_devCount];
    ZeroMemory(&d, sizeof(d));
    d.size = inst->dwSize;
    if (inst->dwSize >= 40) { d.inst = inst->guidInstance; d.prod = inst->guidProduct; d.devType = inst->dwDevType; }
    if (inst->dwSize >= 560) {
        CopyName(d.name, sizeof(d.name), inst->tszInstanceName, sizeof(inst->tszInstanceName));
        CopyName(d.prodName, sizeof(d.prodName), inst->tszProductName, sizeof(inst->tszProductName));
    } else {
        strcpy_s(d.name, sizeof(d.name), "(short DIDEVICEINSTANCE)");
    }
    ++g_devCount;
    return DIENUM_CONTINUE;
}

static bool StrContainsNoCase(const char* hay, const char* needle) {
    if (!hay || !needle) return false;
    size_t nl = strlen(needle);
    if (!nl) return true;
    for (const char* p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nl && p[i]) {
            char a = p[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            ++i;
        }
        if (i == nl) return true;
    }
    return false;
}

static unsigned DevVendor(const DevRec& d) { return (unsigned)(d.prod.Data1 & 0xFFFF); }
static unsigned DevProduct(const DevRec& d) { return (unsigned)((d.prod.Data1 >> 16) & 0xFFFF); }
static bool IsRazerDev(const DevRec& d) { return DevVendor(d) == 0x1532u; }

static bool IsTargetFF2(const DevRec& d) {
    if (IsRazerDev(d)) return false;
    if (DevVendor(d) == VJOY_MID && DevProduct(d) == VJOY_PID) return true;   // 045E:001B
    if (StrContainsNoCase(d.name, "SideWinder") || StrContainsNoCase(d.prodName, "SideWinder")) return true;
    return false;
}

static int PickDevice() {
    for (int i = 0; i < g_devCount; ++i) if (IsTargetFF2(g_devs[i])) return i;
    for (int i = 0; i < g_devCount; ++i) if (!IsRazerDev(g_devs[i])) return i;
    return -1;
}

static bool EnsureDi8() {
    if (g_di8) return true;
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dinput8.dll");
    HMODULE h8 = LoadLibraryA(path);
    if (!h8) { Log("[DI8] LoadLibrary(%s) failed err=%lu", path, GetLastError()); return false; }
    PFN_DirectInput8Create pfn = (PFN_DirectInput8Create)(void*)GetProcAddress(h8, "DirectInput8Create");
    if (!pfn) { Log("[DI8] DirectInput8Create not found in %s", path); return false; }
    IDirectInput8A* pdi8 = NULL;
    HRESULT hr = pfn(GetModuleHandleA(NULL), 0x0800, kIID_IDirectInput8A, (LPVOID*)&pdi8, NULL);
    Log("[DI8] dinput8 loaded: %s | DirectInput8Create(0x0800, IID_IDirectInput8A) -> hr=0x%08X pdi8=%p", path, (unsigned)hr, (void*)pdi8);
    if (FAILED(hr) || !pdi8) return false;
    g_di8 = pdi8;
    return true;
}

// open the stick (runs under g_openCs; also called from hooks as a throttled retry)
static bool TryOpenDevice() {
    EnterCriticalSection(&g_openCs);
    g_lastOpenTryTick = GetTickCount();
    if (g_dev) { LeaveCriticalSection(&g_openCs); return true; }
    if (!EnsureDi8()) { LeaveCriticalSection(&g_openCs); return false; }

    g_devCount = 0;
    HRESULT hr = g_di8->EnumDevices(DI8DEVCLASS_GAMECTRL, DiEnumCb, NULL, DIEDFL_ATTACHEDONLY);
    Log("[DI8] EnumDevices(DI8DEVCLASS_GAMECTRL=4, DIEDFL_ATTACHEDONLY) -> hr=0x%08X count=%d (t=%.1fs)", (unsigned)hr, g_devCount, Elapsed());
    for (int i = 0; i < g_devCount; ++i) {
        char gi[64], gp[64];
        GuidStr(g_devs[i].inst, gi, sizeof(gi));
        GuidStr(g_devs[i].prod, gp, sizeof(gp));
        const char* verdict;
        if (IsRazerDev(g_devs[i])) verdict = "-> SKIP (Razer vendor 0x1532)";
        else if (IsTargetFF2(g_devs[i])) verdict = "-> PREFERRED (SideWinder FF2 045E:001B / name SideWinder)";
        else verdict = "-> fallback candidate (non-Razer)";
        Log("[DI8]   #%d \"%s\" devType=0x%X instGUID={%s} prodGUID={%s} vendor=0x%04X product=0x%04X %s",
            i, g_devs[i].name, g_devs[i].devType, gi, gp, DevVendor(g_devs[i]), DevProduct(g_devs[i]), verdict);
    }

    int sel = PickDevice();
    if (sel < 0) {
        Log("[DI8] no usable joystick (list empty or only Razer 0x1532 devices) -> virtual id 0 is NOT advertised (joyGetDevCapsA(id0) returns JOYERR_PARMS)");
        LeaveCriticalSection(&g_openCs);
        return false;
    }

    IDirectInputDevice8A* dev = NULL;
    hr = g_di8->CreateDevice(g_devs[sel].inst, &dev, NULL);
    Log("[DI8] SELECTED #%d \"%s\" -> CreateDevice -> hr=0x%08X dev=%p", sel, g_devs[sel].name, (unsigned)hr, (void*)dev);
    if (FAILED(hr) || !dev) { LeaveCriticalSection(&g_openCs); return false; }

    // cooperative level: NONEXCLUSIVE | BACKGROUND (never exclusive -> XWA's own FF device is untouched)
    hr = dev->SetCooperativeLevel(NULL, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    Log("[DI8] SetCooperativeLevel(NULL, DISCL_NONEXCLUSIVE|DISCL_BACKGROUND = 0x%08X) -> hr=0x%08X %s",
        (unsigned)(DISCL_NONEXCLUSIVE | DISCL_BACKGROUND), (unsigned)hr, SUCCEEDED(hr) ? "OK" : "FAILED");
    if (FAILED(hr)) {
        if (EnsureHiddenWindow()) {
            hr = dev->SetCooperativeLevel(g_hwnd, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
            Log("[DI8] SetCooperativeLevel(hidden hwnd=%p, DISCL_NONEXCLUSIVE|DISCL_BACKGROUND) -> hr=0x%08X %s",
                (void*)g_hwnd, (unsigned)hr, SUCCEEDED(hr) ? "OK" : "FAILED");
        }
    }
    if (FAILED(hr)) {
        Log("[DI8] cooperative level could not be set - device released (t=%.1fs)", Elapsed());
        dev->Release();
        LeaveCriticalSection(&g_openCs);
        return false;
    }

    BuildDataFormat();
    hr = dev->SetDataFormat(&g_df);
    Log("[DI8] SetDataFormat(DIJOYSTATE2 layout, dwDataSize=%u, dwNumObjs=%u, DIDF_ABSAXIS) -> hr=0x%08X %s",
        (unsigned)g_df.dwDataSize, (unsigned)g_df.dwNumObjs, (unsigned)hr, SUCCEEDED(hr) ? "OK" : "FAILED");
    if (FAILED(hr)) { dev->Release(); LeaveCriticalSection(&g_openCs); return false; }

    g_axisSeen = 0; g_axisRangeOk = 0; g_axisRangeFail = 0;
    hr = dev->EnumObjects(EnumAxesCb, (LPVOID)dev, DIDFT_AXIS);
    Log("[DI8] EnumObjects(DIDFT_AXIS) -> hr=0x%08X axes=%d rangeOK=%d rangeFail=%d", (unsigned)hr, g_axisSeen, g_axisRangeOk, g_axisRangeFail);
    if (g_axisSeen == 0) {
        Log("[DI8] WARNING: device reports no axis objects - device released");
        dev->Release();
        LeaveCriticalSection(&g_openCs);
        return false;
    }

    hr = dev->Acquire();
    InterlockedExchange(&g_lastHr, (LONG)hr);
    Log("[DI8] Acquire() -> hr=0x%08X (%s) %s", (unsigned)hr, HrName(hr),
        SUCCEEDED(hr) ? "acquired" : "NOT acquired yet - the reader loop retries Acquire");
    Log("[DI8] mapping: dwXpos=lX(A1) dwYpos=lY(A2) dwZpos=rglSlider[0](A3 throttle) dwRpos=lRz(A4 twist/rudder) dwUpos=lZ dwVpos=lRx | dwButtons=rgbButtons[0..7] | dwPOV=rgdwPOV[0] (0xFFFF centered)");

    CopyName(g_devName, sizeof(g_devName), g_devs[sel].name, sizeof(g_devs[sel].name));
    GuidStr(g_devs[sel].inst, g_devInst, sizeof(g_devInst));
    GuidStr(g_devs[sel].prod, g_devProd, sizeof(g_devProd));
    g_devSelIdx = sel;
    g_dev = dev;
    LeaveCriticalSection(&g_openCs);
    return true;
}

// ===========================================================================
// reading the stick
// ===========================================================================
static DWORD ScaleTo16(LONG v) {
    if (v < 0) {
        if (v >= -32768) return (DWORD)(v + 32768);      // signed 16-bit full range
        return 0;
    }
    if (v > 65535) {
        if (v <= 655350) return (DWORD)((long long)v * 65535LL / 655350LL);
        return 65535;
    }
    return (DWORD)v;
}

static void StoreSnapshot(const DIJOYSTATE2& js) {
    Snap s; ZeroMemory(&s, sizeof(s));
    s.valid = true;
    s.tick = GetTickCount();
    s.rawLX = js.lX; s.rawLY = js.lY; s.rawLZ = js.lZ;
    s.rawLRx = js.lRx; s.rawLRy = js.lRy; s.rawLRz = js.lRz;
    s.rawSl0 = js.rglSlider[0]; s.rawSl1 = js.rglSlider[1];
    s.rawPov = js.rgdwPOV[0];

    DWORD b = 0;
    for (int i = 0; i < 8; ++i) if (js.rgbButtons[i] & 0x80) b |= (1u << i);
    s.buttons = b;
    s.btnCount = (DWORD)PopCount(b);

    s.x = ScaleTo16(js.lX);              // dwXpos
    s.y = ScaleTo16(js.lY);              // dwYpos
    s.z = ScaleTo16(js.rglSlider[0]);    // dwZpos  (throttle lever)
    s.r = ScaleTo16(js.lRz);             // dwRpos  (twist = rudder)
    s.u = ScaleTo16(js.lZ);              // dwUpos  (absent on FF2 -> 0)
    s.v = ScaleTo16(js.lRx);             // dwVpos  (absent on FF2 -> 0)

    DWORD pv = js.rgdwPOV[0];
    s.pov = (pv == 0xFFFFFFFFu || pv > 35999u) ? 0xFFFFu : pv;   // JOY_POVCENTERED when centered

    EnterCriticalSection(&g_cs);
    g_snap = s;
    LeaveCriticalSection(&g_cs);
    InterlockedIncrement(&g_samples);

    LONG v4[4]; v4[0] = (LONG)s.x; v4[1] = (LONG)s.y; v4[2] = (LONG)s.z; v4[3] = (LONG)s.r;
    for (int i = 0; i < 4; ++i) {
        if (v4[i] < g_seenMin[i]) g_seenMin[i] = v4[i];
        if (v4[i] > g_seenMax[i]) g_seenMax[i] = v4[i];
    }
    g_btnSeen |= (LONG)s.buttons;
}

// one-time listing of the REAL Windows WinMM joystick list (what XWA saw before the bridge)
static void LogRealWinmm() {
    HMODULE h = GetModuleHandleA("winmm.dll");
    if (!h) return;
    PFN_joyGetNumDevs nd = (PFN_joyGetNumDevs)(void*)GetProcAddress(h, "joyGetNumDevs");
    PFN_joyGetDevCapsA ca = (PFN_joyGetDevCapsA)(void*)GetProcAddress(h, "joyGetDevCapsA");
    UINT n = nd ? nd() : 0;
    Log("[REAL] Windows WinMM list (real, not bridged): joyGetNumDevs()=%u", n);
    for (UINT i = 0; i < 16; ++i) {
        JOYCAPSA c; ZeroMemory(&c, sizeof(c));
        MMRESULT r = ca ? ca(i, &c, sizeof(c)) : MMSYSERR_NODRIVER;
        if (r == JOYERR_NOERROR) {
            Log("[REAL]   id=%2u caps OK pname=\"%s\" wMid=0x%04X wPid=0x%04X wCaps=0x%04X wNumButtons=%u (hidden by the bridge)", i, c.szPname, c.wMid, c.wPid, c.wCaps, c.wNumButtons);
        }
    }
    Log("[REAL] (end of real WinMM list)");
}

static DWORD WINAPI BridgeThread(LPVOID) {
    Log("[BRIDGE] reader thread started (t=%.1fs)", Elapsed());
    LogRealWinmm();

    bool firstAttemptDone = false;
    DWORD lastAcqLog = 0, lastErrLog = 0;
    for (;;) {
        if (!g_dev) {
            bool ok = TryOpenDevice();
            if (ok) {
                g_phase = SEL_FOUND;
                if (!firstAttemptDone) { firstAttemptDone = true; if (g_hSelDone) SetEvent(g_hSelDone); }
                Log("[BRIDGE] t=%.1fs OPEN -> virtual WinMM joystick id 0 is ON: \"%s\" (instGUID={%s} prodGUID={%s})", Elapsed(), g_devName, g_devInst, g_devProd);
            } else {
                if (!firstAttemptDone) { firstAttemptDone = true; g_phase = SEL_NOTFOUND; if (g_hSelDone) SetEvent(g_hSelDone); }
                Sleep(1500);
                continue;
            }
        }

        HRESULT hr = g_dev->Poll();
        bool got = false;
        if (SUCCEEDED(hr)) {
            DIJOYSTATE2 js; ZeroMemory(&js, sizeof(js));
            hr = g_dev->GetDeviceState(sizeof(js), &js);
            if (SUCCEEDED(hr)) { StoreSnapshot(js); got = true; }
        }

        if (!got) {
            if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                InterlockedIncrement(&g_acquireTry);
                HRESULT ha = g_dev->Acquire();
                InterlockedExchange(&g_lastHr, (LONG)ha);
                if (SUCCEEDED(ha)) {
                    InterlockedIncrement(&g_acquireOk);
                    DWORD now = GetTickCount();
                    if ((DWORD)(now - lastAcqLog) > 3000) {
                        lastAcqLog = now;
                        Log("[BRIDGE] t=%.1fs re-Acquire after 0x%08X (%s) -> OK", Elapsed(), (unsigned)hr, HrName(hr));
                    }
                } else {
                    InterlockedIncrement(&g_acquireFails);
                    DWORD now = GetTickCount();
                    if ((DWORD)(now - lastAcqLog) > 3000) {
                        lastAcqLog = now;
                        Log("[BRIDGE] t=%.1fs Acquire() FAILED hr=0x%08X (%s) tries=%ld fails=%ld - retrying (level is NONEXCLUSIVE|BACKGROUND; XWA FF device may hold the stick meanwhile)",
                            Elapsed(), (unsigned)ha, HrName(ha), g_acquireTry, g_acquireFails);
                    }
                    Sleep(150);
                }
            } else {
                InterlockedIncrement(&g_readErrs);
                InterlockedExchange(&g_lastHr, (LONG)hr);
                DWORD now = GetTickCount();
                if ((DWORD)(now - lastErrLog) > 3000) {
                    lastErrLog = now;
                    Log("[BRIDGE] t=%.1fs read error hr=0x%08X (%s) totalErrs=%ld", Elapsed(), (unsigned)hr, HrName(hr), g_readErrs);
                }
                if (hr == DIERR_UNPLUGGED) {
                    EnterCriticalSection(&g_openCs);
                    if (g_dev) { g_dev->Unacquire(); g_dev->Release(); g_dev = NULL; }
                    LeaveCriticalSection(&g_openCs);
                    g_phase = SEL_NOTFOUND;
                    InterlockedIncrement(&g_reopenCount);
                    Log("[BRIDGE] t=%.1fs device UNPLUGGED/lost (hr=0x%08X) - released, will re-enumerate every 1.5s", Elapsed(), (unsigned)hr);
                    Sleep(1000);
                    continue;
                }
                Sleep(100);
                continue;
            }
        }
        Sleep(8);
    }
    return 0;
}

// ===========================================================================
// WinMM virtual device: hook helpers
// ===========================================================================
static void WaitForSelection(DWORD ms) {
    if (g_phase == SEL_PENDING && g_hSelDone) WaitForSingleObject(g_hSelDone, ms);
}

static void EnsureSelectionForHook() {
    WaitForSelection(2500);
    if (g_phase == SEL_FOUND) return;
    DWORD now = GetTickCount();
    if ((DWORD)(now - g_lastOpenTryTick) >= 1000) {
        if (TryOpenDevice()) {
            g_phase = SEL_FOUND;
            Log("[BRIDGE] t=%.1fs hook-side retry: device opened -> virtual id 0 is ON", Elapsed());
        }
    }
}

static UINT WINAPI Hook_joyGetNumDevs(void) {
    LONG n = InterlockedIncrement(&g_cnt_numDevs);
    const UINT V = 16;
    if (n <= DETAIL_LIMIT) Log("[GAME] t=%.1fs joyGetNumDevs(#%ld) -> %u [virtual: 16 ids, only id 0 answers]", Elapsed(), n, V);
    return V;
}

static MMRESULT WINAPI Hook_joyGetDevCapsA(UINT id, LPJOYCAPSA pjc, UINT cb) {
    LONG n = InterlockedIncrement(&g_cnt_caps);
    MMRESULT r;

    if (id == 0) {
        EnsureSelectionForHook();
        if (g_phase == SEL_FOUND && pjc && cb >= sizeof(JOYCAPSA) && !IsBadWritePtr(pjc, sizeof(JOYCAPSA))) {
            ZeroMemory(pjc, sizeof(JOYCAPSA));
            pjc->wMid = VJOY_MID;
            pjc->wPid = VJOY_PID;
            strcpy_s(pjc->szPname, sizeof(pjc->szPname), VJOY_NAME);
            pjc->wXmin = 0; pjc->wXmax = 65535;
            pjc->wYmin = 0; pjc->wYmax = 65535;
            pjc->wZmin = 0; pjc->wZmax = 65535;
            pjc->wRmin = 0; pjc->wRmax = 65535;
            pjc->wUmin = 0; pjc->wUmax = 65535;
            pjc->wVmin = 0; pjc->wVmax = 65535;
            pjc->wNumButtons = VJOY_NUMBUTTONS;
            pjc->wPeriodMin = 10; pjc->wPeriodMax = 1000;
            pjc->wCaps = JOYCAPS_HASZ | JOYCAPS_HASR | JOYCAPS_HASPOV | JOYCAPS_POV4DIR;
            pjc->wMaxAxes = VJOY_MAXAXES;
            pjc->wNumAxes = VJOY_NUMAXES;
            pjc->wMaxButtons = VJOY_MAXBUTTONS;
            r = JOYERR_NOERROR;
        } else {
            if (g_phase != SEL_FOUND) InterlockedIncrement(&g_deniedNotReady);
            r = JOYERR_PARMS;
        }
    } else {
        r = JOYERR_PARMS;
    }

    if (id < 16) {
        InterlockedIncrement(&g_capsCalls[id]);
        g_capsLastRet[id] = r;
        if (r == JOYERR_NOERROR) InterlockedIncrement(&g_capsOk[id]);
    }

    if (n <= DETAIL_LIMIT) {
        if (r == JOYERR_NOERROR) {
            char fl[96]; CapsFlagStr(pjc->wCaps, fl, sizeof(fl));
            Log("[GAME] t=%.1fs joyGetDevCapsA(#%ld) id=%u cb=%u -> JOYERR_NOERROR(0) [virtual] pname=\"%s\" wMid=0x%04X wPid=0x%04X wCaps=0x%04X[%s] wNumButtons=%u wMaxAxes=%u wNumAxes=%u wMaxButtons=%u range 0..65535",
                Elapsed(), n, id, cb, pjc->szPname, pjc->wMid, pjc->wPid, pjc->wCaps, fl, pjc->wNumButtons, pjc->wMaxAxes, pjc->wNumAxes, pjc->wMaxButtons);
        } else {
            Log("[GAME] t=%.1fs joyGetDevCapsA(#%ld) id=%u cb=%u -> %s(%u) [virtual: only id 0 exists; phase=%ld]",
                Elapsed(), n, id, cb, ErrName(r), (unsigned)r, g_phase);
        }
    }
    return r;
}

static MMRESULT WINAPI Hook_joyGetPosEx(UINT id, LPJOYINFOEX pji) {
    LONG n = InterlockedIncrement(&g_cnt_posEx);

    if (id != 0) {
        InterlockedIncrement(&g_posOtherIds);
        if (id < 16) { InterlockedIncrement(&g_posCalls[id]); g_posLastRet[id] = JOYERR_UNPLUGGED; g_posLastFlags[id] = 0; }
        if (n <= DETAIL_LIMIT) Log("[GAME] t=%.1fs joyGetPosEx(#%ld) id=%u -> JOYERR_UNPLUGGED(167) [virtual: only id 0 exists]", Elapsed(), n, id);
        return JOYERR_UNPLUGGED;
    }

    EnsureSelectionForHook();
    DWORD sizeIn = 0, flagsIn = 0;
    MMRESULT r = JOYERR_NOERROR;

    if (pji && !IsBadWritePtr(pji, 8)) { sizeIn = pji->dwSize; flagsIn = pji->dwFlags; }

    if (!pji || IsBadReadPtr(pji, 8)) {
        r = JOYERR_PARMS;
    } else if (sizeIn != sizeof(JOYINFOEX)) {
        r = JOYERR_PARMS;
    } else if (IsBadWritePtr(pji, sizeof(JOYINFOEX))) {
        r = JOYERR_PARMS;
    } else if (g_phase != SEL_FOUND) {
        InterlockedIncrement(&g_deniedNotReady);
        r = JOYERR_UNPLUGGED;
    } else {
        Snap s; ZeroMemory(&s, sizeof(s));
        EnterCriticalSection(&g_cs);
        s = g_snap;
        LeaveCriticalSection(&g_cs);

        if (s.valid) {
            pji->dwXpos = s.x;
            pji->dwYpos = s.y;
            pji->dwZpos = s.z;
            pji->dwRpos = s.r;
            pji->dwUpos = s.u;
            pji->dwVpos = s.v;
            pji->dwButtons = s.buttons;
            pji->dwButtonNumber = s.btnCount;
            pji->dwPOV = s.pov;
        } else {
            // device is open but no sample yet: neutral, centered
            pji->dwXpos = 32768; pji->dwYpos = 32768; pji->dwZpos = 32768; pji->dwRpos = 32768;
            pji->dwUpos = 32768; pji->dwVpos = 32768;
            pji->dwButtons = 0;
            pji->dwButtonNumber = 0;
            pji->dwPOV = 0xFFFF;
            InterlockedIncrement(&g_neutralServed);
        }
        pji->dwReserved1 = 0;
        pji->dwReserved2 = 0;
        r = JOYERR_NOERROR;
    }

    if (id < 16) {
        InterlockedIncrement(&g_posCalls[id]);
        g_posLastRet[id] = r;
        g_posLastFlags[id] = flagsIn;
        if (r == JOYERR_NOERROR) InterlockedIncrement(&g_posOk[id]);
    }

    if (n <= DETAIL_LIMIT) {
        if (r == JOYERR_NOERROR) {
            char pov[48];
            Log("[GAME] t=%.1fs joyGetPosEx(#%ld) id=0 dwSize=%u flags=0x%X -> JOYERR_NOERROR(0) [virtual] X=%u Y=%u Z=%u R=%u U=%u V=%u buttons=0x%02X(%u) btnNo=%u pov=%s valid=%d",
                Elapsed(), n, sizeIn, flagsIn, pji->dwXpos, pji->dwYpos, pji->dwZpos, pji->dwRpos, pji->dwUpos, pji->dwVpos,
                pji->dwButtons, PopCount(pji->dwButtons), pji->dwButtonNumber, PovStr(pov, sizeof(pov), pji->dwPOV),
                (g_phase == SEL_FOUND) ? 1 : 0);
        } else {
            Log("[GAME] t=%.1fs joyGetPosEx(#%ld) id=0 dwSize=%u flags=0x%X -> %s(%u) [phase=%ld]",
                Elapsed(), n, sizeIn, flagsIn, ErrName(r), (unsigned)r, g_phase);
        }
    }
    return r;
}

static HRESULT WINAPI Hook_DirectInputCreateA(HINSTANCE hinst, DWORD ver, LPVOID* ppdi, LPUNKNOWN punk) {
    PFN_DirectInputCreateA orig = g_iatOrig_DICreateA;
    HRESULT hr = orig ? orig(hinst, ver, ppdi, punk) : E_FAIL;
    LONG n = InterlockedIncrement(&g_cnt_diCreate);
    if (n <= DETAIL_LIMIT) {
        Log("[GAME] t=%.1fs DirectInputCreateA(#%ld) hinst=%p ver=0x%X ppDI=%p -> hr=0x%08X out_pdi=%p [passthrough - XWA force feedback untouched]",
            Elapsed(), n, (void*)hinst, (unsigned)ver, (void*)ppdi, (unsigned)hr, ppdi ? *ppdi : NULL);
    }
    return hr;
}

// ===========================================================================
// IAT patching
// ===========================================================================
static bool PatchIatSlot(const char* name, uint32_t va, void* wrapper, void** origOut, const char* modName) {
    uint32_t* slot = (uint32_t*)(uintptr_t)va;
    HMODULE hmod = GetModuleHandleA(modName);
    if (!hmod) {
        Log("[HOOK] IAT %s @0x%08X SKIPPED - module %s not loaded", name, va, modName);
        return false;
    }
    uint32_t cur = *slot;
    uint32_t base = (uint32_t)(uintptr_t)hmod;
    if (cur < base || cur > base + 0x800000u) {
        Log("[HOOK] IAT %s @0x%08X SKIPPED - slot value 0x%08X outside %s (base 0x%08X)", name, va, cur, modName, base);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("[HOOK] IAT %s @0x%08X SKIPPED - VirtualProtect failed (%lu)", name, va, GetLastError());
        return false;
    }
    *origOut = (void*)(uintptr_t)cur;
    *slot = (uint32_t)(uintptr_t)wrapper;
    VirtualProtect(slot, 4, oldProt, &oldProt);
    Log("[HOOK] IAT %s @0x%08X INSTALLED (was 0x%08X in %s) -> wrapper 0x%08X",
        name, va, cur, modName, (uint32_t)(uintptr_t)wrapper);
    return true;
}

static void InstallIatHooks() {
    Log("---- IAT wrappers (the game's WinMM joystick calls are now answered by the bridge) ----");
    void* dummy = NULL;
    g_iatHooked_numDevs = PatchIatSlot("joyGetNumDevs", VA_IAT_JOYGETNUMDEVS, (void*)&Hook_joyGetNumDevs, &dummy, "winmm.dll");
    g_iatHooked_capsA = PatchIatSlot("joyGetDevCapsA", VA_IAT_JOYGETDEVCAPSA, (void*)&Hook_joyGetDevCapsA, &dummy, "winmm.dll");
    g_iatHooked_posEx = PatchIatSlot("joyGetPosEx", VA_IAT_JOYGETPOSEX, (void*)&Hook_joyGetPosEx, &dummy, "winmm.dll");
    g_iatHooked_diCreate = PatchIatSlot("DirectInputCreateA", VA_IAT_DINPUT_CREATEA, (void*)&Hook_DirectInputCreateA,
                                        (void**)&g_iatOrig_DICreateA, "dinput.dll");
    Log("[HOOK] note: xwingalliance.exe does NOT import joyGetPos (only joyGetPosEx) - nothing to wrap there");
}

// ===========================================================================
// 3-second summary
// ===========================================================================
static void SummaryTick(LONG cycle) {
    static const char* kPhase[3] = { "PENDING", "FOUND", "NOTFOUND" };
    LONG ph = g_phase;
    const char* ps = (ph >= 0 && ph <= 2) ? kPhase[ph] : "?";

    char buf[1800];
    int o = 0;
    o += sprintf_s(buf + o, sizeof(buf) - o,
        "[SUM c=%ld t=%.1fs] phase=%s | GAME calls: numDevs=%ld caps=%ld(id0 ok=%ld) posEx=%ld(id0 ok=%ld, otherIds=%ld) diCreateA=%ld | reader: samples=%ld readErrs=%ld acquireTry=%ld ok=%ld fail=%ld lastHr=0x%08X reopen=%ld | device=\"%s\" instGUID={%s}",
        cycle, Elapsed(), ps, g_cnt_numDevs, g_cnt_caps, g_capsOk[0], g_cnt_posEx, g_posOk[0], g_posOtherIds, g_cnt_diCreate,
        g_samples, g_readErrs, g_acquireTry, g_acquireOk, g_acquireFails, (unsigned)g_lastHr, g_reopenCount, g_devName, g_devInst);

    char gs[256]; GlobalsStr(gs, sizeof(gs));
    o += sprintf_s(buf + o, sizeof(buf) - o, " | XWA globals: %s", gs);
    o += sprintf_s(buf + o, sizeof(buf) - o,
        " | DI8 seen min..max: X=%ld..%ld Y=%ld..%ld Zthr=%ld..%ld Rrud=%ld..%ld btnSeen=0x%02lX neutral=%ld",
        g_seenMin[0], g_seenMax[0], g_seenMin[1], g_seenMax[1], g_seenMin[2], g_seenMax[2], g_seenMin[3], g_seenMax[3], (unsigned long)g_btnSeen, g_neutralServed);
    Log("%s", buf);

    if (Elapsed() < 120.0 || (cycle % 10) == 0) {
        Snap s; ZeroMemory(&s, sizeof(s));
        EnterCriticalSection(&g_cs);
        s = g_snap;
        LeaveCriticalSection(&g_cs);
        if (!s.valid) {
            Log("[POS t=%.1fs] no DI8 sample yet (valid=0) - virtual id 0 would answer neutral 32768", Elapsed());
        } else {
            DWORD age = GetTickCount() - s.tick;
            char pov[48];
            Log("[POS t=%.1fs] virtual id0 -> X=%u Y=%u Z(throttle=slider0)=%u R(rudder=lRz)=%u U=%u V=%u buttons=0x%02X(%u) pov=%s | DI8 raw lX=%ld lY=%ld lRz=%ld slider0=%ld [lZ=%ld lRx=%ld slider1=%ld] rawPOV=0x%lX age=%lums",
                Elapsed(), s.x, s.y, s.z, s.r, s.u, s.v, s.buttons, s.btnCount, PovStr(pov, sizeof(pov), s.pov),
                s.rawLX, s.rawLY, s.rawLRz, s.rawSl0, s.rawLZ, s.rawLRx, s.rawSl1, (unsigned long)s.rawPov, (unsigned long)age);
        }
    }
}

static DWORD WINAPI SummaryThread(LPVOID) {
    LONG cycle = 0;
    for (;;) {
        Sleep(3000);
        ++cycle;
        SummaryTick(cycle);
    }
    return 0;
}

// ===========================================================================
// DirectSound proxy exports (pure forwarding to the system dsound.dll)
// ===========================================================================
static void LoadSystemDSound() {
    if (g_ds) return;
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dsound.dll");
    g_ds = LoadLibraryA(path);
    if (!g_ds) { Log("[DS] system dsound.dll load failed (%lu)", GetLastError()); return; }
    g_fn_DirectSoundCreate = GetProcAddress(g_ds, "DirectSoundCreate");
    g_fn_DirectSoundEnumerateA = GetProcAddress(g_ds, "DirectSoundEnumerateA");
    g_fn_DirectSoundEnumerateW = GetProcAddress(g_ds, "DirectSoundEnumerateW");
    g_fn_DirectSoundCreate8 = GetProcAddress(g_ds, "DirectSoundCreate8");
    g_fn_DirectSoundCaptureCreate = GetProcAddress(g_ds, "DirectSoundCaptureCreate");
    g_fn_DirectSoundCaptureEnumA = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateA");
    g_fn_DirectSoundCaptureEnumW = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateW");
    Log("[DS] system dsound loaded: %s", path);
}

static void EnsureDS() {
    if (!g_ds) LoadSystemDSound();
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
        g_t0 = GetTickCount();
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
        InitializeCriticalSection(&g_openCs);
        g_hSelDone = CreateEventA(NULL, TRUE, FALSE, NULL);
        fopen_s(&g_log, "xwa_joy_log.txt", "w");
        GetModuleFileNameA(NULL, g_exePath, MAX_PATH);

        SYSTEMTIME st; GetLocalTime(&st);
        Log("=== XWA joystick BRIDGE %s (dsound.dll proxy): DirectInput8 SideWinder -> virtual WinMM joystick id 0 ===", LOG_VER);
        Log("time: %04d-%02d-%02d %02d:%02d:%02d  exe: %s", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, g_exePath);
        Log("# The game's WinMM joystick calls are ANSWERED BY THIS BRIDGE (v3 was diagnostic only):");
        Log("#   joyGetNumDevs()      -> 16        (only id 0 succeeds, so XWA accepts just the virtual stick)");
        Log("#   joyGetDevCapsA(id=0) -> virtual \"%s\" wMid=0x%04X wPid=0x%04X, 4 axes 0..65535, 8 buttons, POV (HASZ|HASR|HASPOV|POV4DIR)", VJOY_NAME, VJOY_MID, VJOY_PID);
        Log("#   joyGetDevCapsA(id>0) -> JOYERR_PARMS      (Razer Huntsman/Tartarus virtual pads are hidden)");
        Log("#   joyGetPosEx(id=0)    -> live values read from the real stick through DirectInput8 (NONEXCLUSIVE|BACKGROUND)");
        Log("#   joyGetPosEx(id>0)    -> JOYERR_UNPLUGGED");
        Log("#   DirectInputCreateA   -> passed straight through to dinput.dll (XWA force feedback untouched)");
        Log("# mapping WinMM JOYINFOEX <- DIJOYSTATE2: dwXpos=lX | dwYpos=lY | dwZpos=rglSlider[0](throttle) | dwRpos=lRz(twist=rudder)");
        Log("#   dwUpos=lZ, dwVpos=lRx (unused) | dwButtons=rgbButtons[0..7] bits0..7 | dwPOV=rgdwPOV[0] (0xFFFF centered)");
        Log("# [DI8]=bridge's DirectInput8 device  [GAME]=the game's calls as answered  [REAL]=real WinMM list  [SUM]/[POS]=3-second summary / live values");

        LoadSystemDSound();
        InstallIatHooks();

        CreateThread(NULL, 0, BridgeThread, NULL, 0, NULL);
        CreateThread(NULL, 0, SummaryThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) {
            Log("=== bridge detaching (t=%.1fs) ===", Elapsed());
            if (g_csInit) EnterCriticalSection(&g_cs);
            fclose(g_log); g_log = NULL;
            if (g_csInit) LeaveCriticalSection(&g_cs);
        }
    }
    return TRUE;
}
