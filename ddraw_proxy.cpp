// X-Wing Alliance (XWINGALLIANCE.EXE, Steam v2.02) joystick diagnostic probe v3 - dsound.dll proxy (x86)
//
// Purpose:
//   * Pure dsound.dll proxy: forwards the DirectSound exports to the system dsound.dll
//     (same naked-jmp forwarding as v1/v2). Audio behaves exactly as before.
//   * DIAGNOSTIC ONLY - it does not change how the game reads the joystick. It answers:
//       - which WinMM joystick IDs exist on this PC (joyGetNumDevs / joyGetDevCapsA / joyGetPosEx
//         for ids 0..15, direct calls from this DLL), names, VID/PID, buttons, caps, axis ranges
//         and current axis/button/POV values,
//       - what DirectInput sees (DirectInput8 CreateDevice/EnumDevices + legacy DirectInputCreateA
//         enumeration through the game's own dinput.dll), device names / GUIDs / axes / buttons,
//       - what the GAME itself calls: IAT wrappers on
//           0x005A92B4 joyGetNumDevs
//           0x005A92A8 joyGetDevCapsA
//           0x005A92A4 joyGetPosEx
//           0x005A9020 DirectInputCreateA
//         log the first calls in full (id, flags, return value, values) and count all of them,
//       - one read-only inline hook on XWA's joystick enumeration function 0x00540D40
//         (prologue-verified before patching; logs entry/return and the game's joystick globals),
//       - a 3-second summary: call counts per id, return codes, the game's joystick globals
//         (connected flags, mapped device ids, main index) and a live position line per
//         responding device.
//
//   Static analysis of the decrypted dump (see XWA_HOOK_MAP.md):
//     XWA reads joysticks through WINMM only (joyGetNumDevs -> joyGetDevCapsA -> joyGetPosEx);
//     joyGetPos is NOT imported. DINPUT.dll DirectInputCreateA is only used for force feedback.
//     0x540D40  joystick enumeration: loops id = 0..joyGetNumDevs()-1, caps OK + joyGetPosEx
//               (dwSize 0x34, dwFlags 0x483) OK -> accepts up to 2 devices into slot 0/1
//               (ids at 0x9F688C / 0x9F6890, connected bytes 0x9F6896 / 0x9F6897,
//                hasPOV bytes 0x9F6898 / 0x9F68999, numButtons bytes 0x9F689A / 0x9F689B).
//               If [0x9F691E] (main controller index, 0 = first) is non-zero, only the Nth
//               caps-OK device is accepted; if that finds nothing, an unfiltered second pass runs.
//     0x541240  slot -> WinMM device id   (0x9F688C[slot])
//     0x541030  connected joystick count  (0x9F6896/0x9F6897)
//     0x50B7xx  controller init: joyGetDevCapsA(devId, ..., 0x194) of the mapped slot
//     0x50BAxx  controller poll: joyGetPosEx(devId, JOYINFOEX, dwSize 0x34, flags 0x4CF)
//     0x541050  calibration/axis read: joyGetPosEx(devId, dwSize 0x34, flags 0x4C3)
//
// Output (game folder = current directory): xwa_joy_log.txt  (refreshed every line, 3 s summary)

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

// ---- exe addresses (image base 0x00400000) --------------------------------
#define VA_IAT_DINPUT_CREATEA 0x005A9020u   // DINPUT.dll!DirectInputCreateA
#define VA_IAT_JOYGETPOSEX    0x005A92A4u   // WINMM.dll!joyGetPosEx
#define VA_IAT_JOYGETDEVCAPSA 0x005A92A8u   // WINMM.dll!joyGetDevCapsA
#define VA_IAT_JOYGETNUMDEVS  0x005A92B4u   // WINMM.dll!joyGetNumDevs

#define VA_XWA_JOY_ENUM       0x00540D40u   // joystick enumeration / init

// ---- XWA joystick globals (.data / .bss, not encrypted) --------------------
#define VA_JOY_DEV_IDS        0x009F688Cu   // DWORD[2]  slot -> winmm device id
#define VA_JOY_BYTE_94        0x009F6894u   // byte (set to 1 at enum start)
#define VA_JOY_BYTE_95        0x009F6895u   // byte (set to 1 at enum start)
#define VA_JOY_CONNECTED      0x009F6896u   // byte[2]   slot connected flag
#define VA_JOY_HASPOV         0x009F6898u   // byte[2]   slot has POV hat (caps bit 4)
#define VA_JOY_NUMBUTTONS     0x009F689Au   // byte[2]   slot number of buttons (caps low byte)
#define VA_JOY_MAIN_INDEX     0x009F691Eu   // byte      main controller index (0 = first)

#define DETAIL_LIMIT          48            // detailed [GAME] lines per API
#define LOG_VER               "v3"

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
static volatile LONG g_dsCalled = 0;
static char g_exePath[MAX_PATH] = {0};

static FARPROC g_fn_DirectSoundCreate = NULL;
static FARPROC g_fn_DirectSoundEnumerateA = NULL;
static FARPROC g_fn_DirectSoundEnumerateW = NULL;
static FARPROC g_fn_DirectSoundCreate8 = NULL;
static FARPROC g_fn_DirectSoundCaptureCreate = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumA = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumW = NULL;

// real (system) API pointers for our own diagnostics
static PFN_joyGetNumDevs    g_real_joyNumDevs = NULL;
static PFN_joyGetDevCapsA   g_real_joyCapsA = NULL;
static PFN_joyGetPosEx      g_real_joyPosEx = NULL;
static PFN_DirectInputCreateA g_real_DICreateA = NULL;

// IAT originals (saved just before patching)
static PFN_joyGetNumDevs    g_iatOrig_joyNumDevs = NULL;
static PFN_joyGetDevCapsA   g_iatOrig_joyCapsA = NULL;
static PFN_joyGetPosEx      g_iatOrig_joyPosEx = NULL;
static PFN_DirectInputCreateA g_iatOrig_DICreateA = NULL;

static bool g_iatHooked_numDevs = false, g_iatHooked_capsA = false, g_iatHooked_posEx = false, g_iatHooked_diCreate = false;
static volatile LONG g_inlineInstalled = 0;
static char g_hookReport[2048] = {0};

// game call counters
static volatile LONG g_cnt_numDevs = 0;
static volatile LONG g_cnt_caps = 0;
static volatile LONG g_cnt_posEx = 0;
static volatile LONG g_cnt_diCreate = 0;
static volatile LONG g_cnt_enum = 0;
static volatile UINT g_last_numDevs = 0;
static volatile LONG g_capsCalls[16];
static volatile LONG g_capsOk[16];
static volatile LONG g_posCalls[16];
static volatile LONG g_posOk[16];
static volatile LONG g_posLastRet[16];
static volatile LONG g_capsLastRet[16];
static volatile DWORD g_posLastFlags[16];
static volatile int g_lastEnumRet = -1;

// joystick enumeration inline hook
typedef int (__cdecl *JoyEnumFn)(void);
static JoyEnumFn g_origJoyEnum = NULL;
static uint8_t g_trampJoyEnum[48];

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

// readable byte/dword read guarded by IsBadReadPtr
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

// ---------------------------------------------------------------------------
// own device snapshot (direct WinMM calls, independent of the game)
// ---------------------------------------------------------------------------
static void PosLine(unsigned id, const JOYINFOEX& ji, const char* prefix, const char* extra) {
    char pov[48];
    Log("%s id=%2u %s X=%u Y=%u Z=%u R=%u U=%u V=%u buttons=0x%08X(%u) btnNo=%u pov=%s%s",
        prefix, id, extra,
        ji.dwXpos, ji.dwYpos, ji.dwZpos, ji.dwRpos, ji.dwUpos, ji.dwVpos,
        ji.dwButtons, PopCount(ji.dwButtons), ji.dwButtonNumber, PovStr(pov, sizeof(pov), ji.dwPOV),
        ji.dwReserved1 || ji.dwReserved2 ? "" : "");
}

static unsigned g_selfPosOkMask = 0;
static unsigned g_lastCapsMask = 0xFFFFFFFFu;

// returns mask of ids where joyGetDevCapsA succeeded
static unsigned SelfSnapshot(const char* why, bool logPositions, bool logFailIds) {
    if (!g_real_joyNumDevs || !g_real_joyCapsA || !g_real_joyPosEx) {
        Log("[SELF] winmm joystick functions not available - snapshot skipped");
        return 0;
    }
    UINT nd = g_real_joyNumDevs();
    Log("[SELF] ---- WinMM joystick enumeration (%s) t=%.1fs ----", why, Elapsed());
    Log("[SELF] joyGetNumDevs() = %u  (id range tested: 0..15)", nd);
    unsigned mask = 0;
    for (UINT id = 0; id < 16; ++id) {
        JOYCAPSA caps; ZeroMemory(&caps, sizeof(caps));
        MMRESULT rc = g_real_joyCapsA(id, &caps, sizeof(JOYCAPSA));
        if (rc != JOYERR_NOERROR) {
            if (logFailIds) Log("[SELF] id=%2u joyGetDevCapsA -> %s(%u)", id, ErrName(rc), (unsigned)rc);
            continue;
        }
        mask |= (1u << id);
        char fl[96], nm[64];
        CapsFlagStr(caps.wCaps, fl, sizeof(fl));
        CopyName(nm, sizeof(nm), caps.szPname, sizeof(caps.szPname));
        Log("[SELF] id=%2u caps OK(0) pname=\"%s\" wMid=0x%04X wPid=0x%04X wCaps=0x%04X[%s] wNumButtons=%u wMaxAxes=%u wMaxButtons=%u period=%u..%u",
            id, nm, caps.wMid, caps.wPid, caps.wCaps, fl, caps.wNumButtons, caps.wMaxAxes, caps.wMaxButtons,
            caps.wPeriodMin, caps.wPeriodMax);
        Log("[SELF] id=%2u   range X=%d..%d Y=%d..%d Z=%d..%d R=%d..%d U=%d..%d V=%d..%d",
            id, (int)caps.wXmin, (int)caps.wXmax, (int)caps.wYmin, (int)caps.wYmax, (int)caps.wZmin, (int)caps.wZmax,
            (int)caps.wRmin, (int)caps.wRmax, (int)caps.wUmin, (int)caps.wUmax, (int)caps.wVmin, (int)caps.wVmax);
        if (logPositions) {
            JOYINFOEX ji; ZeroMemory(&ji, sizeof(ji));
            ji.dwSize = sizeof(JOYINFOEX); ji.dwFlags = 0x4CF;   // XWA poll flags
            MMRESULT rp = g_real_joyPosEx(id, &ji);
            if (rp == JOYERR_NOERROR) {
                char pov[48];
                Log("[SELF] id=%2u joyGetPosEx(dwSize=%u,flags=0x4CF) OK(0): X=%u Y=%u Z=%u R=%u U=%u V=%u buttons=0x%08X(%u) pov=%s",
                    id, (unsigned)sizeof(JOYINFOEX), ji.dwXpos, ji.dwYpos, ji.dwZpos, ji.dwRpos, ji.dwUpos, ji.dwVpos,
                    ji.dwButtons, PopCount(ji.dwButtons), PovStr(pov, sizeof(pov), ji.dwPOV));
            } else {
                Log("[SELF] id=%2u joyGetPosEx(dwSize=%u,flags=0x4CF) -> %s(%u)", id, (unsigned)sizeof(JOYINFOEX), ErrName(rp), (unsigned)rp);
            }
        }
    }
    if (mask == 0) Log("[SELF] no WinMM joystick id reported caps OK (0..15)");
    else {
        char ml[96] = {0};
        for (int i = 0; i < 16; ++i) if (mask & (1u << i)) { char t[8]; sprintf_s(t, sizeof(t), "%s%d", ml[0] ? "," : "", i); strcat_s(ml, sizeof(ml), t); }
        Log("[SELF] caps-OK ids: %s (mask 0x%04X)", ml, mask);
    }
    g_lastCapsMask = mask;
    return mask;
}

// ---------------------------------------------------------------------------
// DirectInput enumeration (self diagnostic)
// ---------------------------------------------------------------------------
struct DevRec {
    GUID inst; GUID prod;
    char instanceName[260]; char productName[260];
    DWORD devType; DWORD size;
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
        CopyName(d.instanceName, sizeof(d.instanceName), inst->tszInstanceName, sizeof(inst->tszInstanceName));
        CopyName(d.productName, sizeof(d.productName), inst->tszProductName, sizeof(inst->tszProductName));
    } else {
        strcpy_s(d.instanceName, sizeof(d.instanceName), "(short DIDEVICEINSTANCE)");
    }
    ++g_devCount;
    return DIENUM_CONTINUE;
}

static int g_objLogged = 0;
static BOOL CALLBACK DiObjCb(LPCDIDEVICEOBJECTINSTANCEA oi, LPVOID) {
    if (!oi || oi->dwSize < 4) return DIENUM_CONTINUE;
    if (g_objLogged >= 80) return DIENUM_STOP;
    if (oi->dwSize >= 32) {
        char nm[64] = "";
        if (oi->dwSize >= 292) CopyName(nm, sizeof(nm), oi->tszName, sizeof(oi->tszName));
        Log("[SELF]     obj type=0x%08X ofs=0x%X flags=0x%X name=\"%s\"", oi->dwType, oi->dwOfs, oi->dwFlags, nm);
        ++g_objLogged;
    }
    return DIENUM_CONTINUE;
}

static void LogDevList(const char* src, int count) {
    for (int i = 0; i < count; ++i) {
        char gi[64], gp[64];
        GuidStr(g_devs[i].inst, gi, sizeof(gi));
        GuidStr(g_devs[i].prod, gp, sizeof(gp));
        Log("[SELF] %s device #%d: name=\"%s\" product=\"%s\" devType=0x%X instGUID={%s} prodGUID={%s} (dwSize=%u)",
            src, i, g_devs[i].instanceName, g_devs[i].productName, g_devs[i].devType, gi, gp, g_devs[i].size);
    }
    if (count == 0) Log("[SELF] %s: no devices enumerated", src);
}

static const GUID kIID_IDirectInput8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };

static void SelfDInput() {
    Log("[SELF] ---- DirectInput enumeration (self) t=%.1fs ----", Elapsed());
    HINSTANCE hInst = GetModuleHandleA(NULL);

    // --- DirectInput 8 (dinput8.dll) ---
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dinput8.dll");
    HMODULE h8 = LoadLibraryA(path);
    if (!h8) {
        Log("[SELF] DI8: LoadLibrary %s failed (%lu)", path, GetLastError());
    } else {
        PFN_DirectInput8Create pfn = (PFN_DirectInput8Create)(void*)GetProcAddress(h8, "DirectInput8Create");
        if (!pfn) {
            Log("[SELF] DI8: DirectInput8Create not found");
        } else {
            IDirectInput8A* pdi8 = NULL;
            HRESULT hr = pfn(hInst, 0x0800, kIID_IDirectInput8A, (LPVOID*)&pdi8, NULL);
            Log("[SELF] DI8: DirectInput8Create(0x0800) -> hr=0x%08X pdi8=%p", (unsigned)hr, (void*)pdi8);
            if (SUCCEEDED(hr) && pdi8) {
                g_devCount = 0;
                hr = pdi8->EnumDevices(DI8DEVCLASS_GAMECTRL, DiEnumCb, NULL, DIEDFL_ATTACHEDONLY);
                Log("[SELF] DI8: EnumDevices(DI8DEVCLASS_GAMECTRL=4, ATTACHEDONLY) -> hr=0x%08X count=%d", (unsigned)hr, g_devCount);
                LogDevList("DI8", g_devCount);
                for (int i = 0; i < g_devCount; ++i) {
                    IDirectInputDevice8A* pdev = NULL;
                    hr = pdi8->CreateDevice(g_devs[i].inst, &pdev, NULL);
                    if (SUCCEEDED(hr) && pdev) {
                        DIDEVCAPS dc; ZeroMemory(&dc, sizeof(dc)); dc.dwSize = sizeof(DIDEVCAPS);
                        HRESULT hc = pdev->GetCapabilities(&dc);
                        Log("[SELF] DI8   #%d caps: hr=0x%08X devType=0x%X axes=%u buttons=%u povs=%u flags=0x%X",
                            i, (unsigned)hc, dc.dwDevType, dc.dwAxes, dc.dwButtons, dc.dwPOVs, dc.dwFlags);
                        g_objLogged = 0;
                        HRESULT ho = pdev->EnumObjects(DiObjCb, NULL, DIDFT_ALL);
                        Log("[SELF] DI8   #%d EnumObjects: hr=0x%08X logged=%d", i, (unsigned)ho, g_objLogged);
                        pdev->Release();
                    } else {
                        Log("[SELF] DI8   #%d CreateDevice -> hr=0x%08X", i, (unsigned)hr);
                    }
                }
                pdi8->Release();
            }
        }
    }

    // --- legacy DirectInput (the game's own import: DINPUT.dll DirectInputCreateA, version 0x500) ---
    if (!g_real_DICreateA) {
        Log("[SELF] DI5: DirectInputCreateA (dinput.dll) not available");
    } else {
        IDirectInputA* pdi = NULL;
        HRESULT hr = g_real_DICreateA(hInst, 0x0500, (LPVOID*)&pdi, NULL);
        Log("[SELF] DI5: DirectInputCreateA(0x0500) -> hr=0x%08X pdi=%p", (unsigned)hr, (void*)pdi);
        if (SUCCEEDED(hr) && pdi) {
            g_devCount = 0;
            hr = pdi->EnumDevices(4 /* DIDEVTYPE_JOYSTICK (legacy DirectInput 5 value) */, DiEnumCb, NULL, DIEDFL_ATTACHEDONLY);
            Log("[SELF] DI5: EnumDevices(DIDEVTYPE_JOYSTICK=4, ATTACHEDONLY) -> hr=0x%08X count=%d", (unsigned)hr, g_devCount);
            LogDevList("DI5", g_devCount);
            pdi->Release();
        }
    }
}

// ---------------------------------------------------------------------------
// game API wrappers (installed into the exe IAT)
// ---------------------------------------------------------------------------
static UINT WINAPI Hook_joyGetNumDevs(void) {
    PFN_joyGetNumDevs orig = g_iatOrig_joyNumDevs ? g_iatOrig_joyNumDevs : g_real_joyNumDevs;
    UINT r = orig ? orig() : 0;
    LONG n = InterlockedIncrement(&g_cnt_numDevs);
    g_last_numDevs = r;
    if (n <= DETAIL_LIMIT) Log("[GAME] t=%.1fs joyGetNumDevs(#%ld) -> %u", Elapsed(), n, r);
    return r;
}

static MMRESULT WINAPI Hook_joyGetDevCapsA(UINT id, LPJOYCAPSA pjc, UINT cb) {
    PFN_joyGetDevCapsA orig = g_iatOrig_joyCapsA ? g_iatOrig_joyCapsA : g_real_joyCapsA;
    MMRESULT r = orig ? orig(id, pjc, cb) : MMSYSERR_NODRIVER;
    LONG n = InterlockedIncrement(&g_cnt_caps);
    if (id < 16) {
        InterlockedIncrement(&g_capsCalls[id]);
        g_capsLastRet[id] = r;
        if (r == JOYERR_NOERROR) InterlockedIncrement(&g_capsOk[id]);
    }
    if (n <= DETAIL_LIMIT) {
        if (r == JOYERR_NOERROR && pjc && !IsBadReadPtr(pjc, sizeof(JOYCAPSA)) && cb >= sizeof(JOYCAPSA)) {
            char fl[96], nm[64];
            CapsFlagStr(pjc->wCaps, fl, sizeof(fl));
            CopyName(nm, sizeof(nm), pjc->szPname, sizeof(pjc->szPname));
            Log("[GAME] t=%.1fs joyGetDevCapsA(#%ld) id=%u cb=%u -> %s(%u) pname=\"%s\" wMid=0x%04X wPid=0x%04X wCaps=0x%04X[%s] wNumButtons=%u wMaxAxes=%u wMaxButtons=%u",
                Elapsed(), n, id, cb, ErrName(r), (unsigned)r, nm, pjc->wMid, pjc->wPid, pjc->wCaps, fl,
                pjc->wNumButtons, pjc->wMaxAxes, pjc->wMaxButtons);
        } else {
            Log("[GAME] t=%.1fs joyGetDevCapsA(#%ld) id=%u cb=%u -> %s(%u)", Elapsed(), n, id, cb, ErrName(r), (unsigned)r);
        }
    }
    return r;
}

static MMRESULT WINAPI Hook_joyGetPosEx(UINT id, LPJOYINFOEX pji) {
    PFN_joyGetPosEx orig = g_iatOrig_joyPosEx ? g_iatOrig_joyPosEx : g_real_joyPosEx;
    DWORD flagsIn = 0, sizeIn = 0;
    if (pji && !IsBadReadPtr(pji, 8)) { sizeIn = pji->dwSize; flagsIn = pji->dwFlags; }
    MMRESULT r = orig ? orig(id, pji) : MMSYSERR_NODRIVER;
    LONG n = InterlockedIncrement(&g_cnt_posEx);
    if (id < 16) {
        InterlockedIncrement(&g_posCalls[id]);
        g_posLastRet[id] = r;
        g_posLastFlags[id] = flagsIn;
        if (r == JOYERR_NOERROR) InterlockedIncrement(&g_posOk[id]);
    }
    if (n <= DETAIL_LIMIT) {
        if (r == JOYERR_NOERROR && pji && !IsBadReadPtr(pji, sizeof(JOYINFOEX)) && sizeIn >= sizeof(JOYINFOEX)) {
            char pov[48];
            Log("[GAME] t=%.1fs joyGetPosEx(#%ld) id=%u dwSize=%u flags=0x%X -> %s(0) X=%u Y=%u Z=%u R=%u U=%u V=%u buttons=0x%08X(%u) btnNo=%u pov=%s raw=%u,%u",
                Elapsed(), n, id, sizeIn, flagsIn, ErrName(r),
                pji->dwXpos, pji->dwYpos, pji->dwZpos, pji->dwRpos, pji->dwUpos, pji->dwVpos,
                pji->dwButtons, PopCount(pji->dwButtons), pji->dwButtonNumber, PovStr(pov, sizeof(pov), pji->dwPOV),
                pji->dwReserved1, pji->dwReserved2);
        } else {
            Log("[GAME] t=%.1fs joyGetPosEx(#%ld) id=%u dwSize=%u flags=0x%X -> %s(%u)",
                Elapsed(), n, id, sizeIn, flagsIn, ErrName(r), (unsigned)r);
        }
    }
    return r;
}

static HRESULT WINAPI Hook_DirectInputCreateA(HINSTANCE hinst, DWORD ver, LPVOID* ppdi, LPUNKNOWN punk) {
    PFN_DirectInputCreateA orig = g_iatOrig_DICreateA ? g_iatOrig_DICreateA : g_real_DICreateA;
    HRESULT hr = orig ? orig(hinst, ver, ppdi, punk) : E_FAIL;
    LONG n = InterlockedIncrement(&g_cnt_diCreate);
    if (n <= DETAIL_LIMIT) {
        Log("[GAME] t=%.1fs DirectInputCreateA(#%ld) hinst=%p ver=0x%X ppDI=%p -> hr=0x%08X out_pdi=%p",
            Elapsed(), n, (void*)hinst, (unsigned)ver, (void*)ppdi, (unsigned)hr, ppdi ? *ppdi : NULL);
    }
    return hr;
}

// ---------------------------------------------------------------------------
// inline hook on XWA joystick enumeration 0x00540D40 (read-only logging)
// ---------------------------------------------------------------------------
static int __cdecl Hook_JoyEnum(void) {
    LONG n = InterlockedIncrement(&g_cnt_enum);
    Log("[ENUM] t=%.1fs enter (call #%ld)", Elapsed(), n);
    int ret = g_origJoyEnum ? g_origJoyEnum() : 0;
    g_lastEnumRet = ret;
    char gs[256];
    GlobalsStr(gs, sizeof(gs));
    Log("[ENUM] t=%.1fs exit ret=%d (call #%ld) | globals after: %s", Elapsed(), ret, n, gs);
    return ret;
}

static bool InstallInlineJoyEnumHook() {
    static const uint8_t kExp[13] = { 0x81, 0xEC, 0xDC, 0x01, 0x00, 0x00, 0x57, 0xFF, 0x15, 0xB4, 0x92, 0x5A, 0x00 };
    uint8_t* target = (uint8_t*)(uintptr_t)VA_XWA_JOY_ENUM;
    if (memcmp(target, kExp, sizeof(kExp)) != 0) {
        Log("[HOOK] inline 0x%08X SKIPPED - prologue mismatch", VA_XWA_JOY_ENUM);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(g_trampJoyEnum, sizeof(g_trampJoyEnum), PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("[HOOK] inline 0x%08X SKIPPED - VirtualProtect(tramp) failed (%lu)", VA_XWA_JOY_ENUM, GetLastError());
        return false;
    }
    memcpy(g_trampJoyEnum, target, sizeof(kExp));
    g_trampJoyEnum[sizeof(kExp)] = 0xE9;
    int32_t backRel = (int32_t)((target + sizeof(kExp)) - (g_trampJoyEnum + sizeof(kExp) + 5));
    memcpy(g_trampJoyEnum + sizeof(kExp) + 1, &backRel, 4);
    g_origJoyEnum = (JoyEnumFn)(void*)g_trampJoyEnum;

    if (!VirtualProtect(target, sizeof(kExp), PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("[HOOK] inline 0x%08X SKIPPED - VirtualProtect(target) failed (%lu)", VA_XWA_JOY_ENUM, GetLastError());
        return false;
    }
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)(void*)&Hook_JoyEnum - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (size_t i = 5; i < sizeof(kExp); ++i) target[i] = 0x90;
    VirtualProtect(target, sizeof(kExp), oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(kExp));
    g_inlineInstalled = 1;
    Log("[HOOK] inline 0x%08X (XWA joystick enumerate) INSTALLED (stole 13 bytes)", VA_XWA_JOY_ENUM);
    return true;
}

// ---------------------------------------------------------------------------
// IAT patching
// ---------------------------------------------------------------------------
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
    Log("---- IAT wrappers (logging the game's own joystick / DirectInput calls) ----");
    g_iatHooked_numDevs = PatchIatSlot("joyGetNumDevs", VA_IAT_JOYGETNUMDEVS, (void*)&Hook_joyGetNumDevs,
                                       (void**)&g_iatOrig_joyNumDevs, "winmm.dll");
    g_iatHooked_capsA = PatchIatSlot("joyGetDevCapsA", VA_IAT_JOYGETDEVCAPSA, (void*)&Hook_joyGetDevCapsA,
                                     (void**)&g_iatOrig_joyCapsA, "winmm.dll");
    g_iatHooked_posEx = PatchIatSlot("joyGetPosEx", VA_IAT_JOYGETPOSEX, (void*)&Hook_joyGetPosEx,
                                     (void**)&g_iatOrig_joyPosEx, "winmm.dll");
    g_iatHooked_diCreate = PatchIatSlot("DirectInputCreateA", VA_IAT_DINPUT_CREATEA, (void*)&Hook_DirectInputCreateA,
                                        (void**)&g_iatOrig_DICreateA, "dinput.dll");
    Log("[HOOK] note: xwingalliance.exe does NOT import joyGetPos (only joyGetPosEx) - nothing to wrap there");
}

// ---------------------------------------------------------------------------
// 3-second summary
// ---------------------------------------------------------------------------
static void SummaryTick(LONG cycle) {
    if (!g_real_joyNumDevs || !g_real_joyCapsA || !g_real_joyPosEx) return;
    // refresh caps mask; resnapshot if the device set changed
    UINT nd = g_real_joyNumDevs();
    unsigned mask = 0;
    for (UINT id = 0; id < 16; ++id) {
        JOYCAPSA caps; ZeroMemory(&caps, sizeof(caps));
        if (g_real_joyCapsA(id, &caps, sizeof(JOYCAPSA)) == JOYERR_NOERROR) mask |= (1u << id);
    }
    if (mask != g_lastCapsMask) SelfSnapshot("device set changed", true, false);

    char buf[1400];
    int o = 0;
    o += sprintf_s(buf + o, sizeof(buf) - o,
        "[SUM c=%ld t=%.1fs] joyGetNumDevs=%u | GAME calls: numDevs=%ld caps=%ld posEx=%ld diCreateA=%ld enumFn=%ld(lastRet=%d) | hooks: iat=%d%d%d%d inline=%ld",
        cycle, Elapsed(), nd, g_cnt_numDevs, g_cnt_caps, g_cnt_posEx, g_cnt_diCreate, g_cnt_enum, g_lastEnumRet,
        g_iatHooked_numDevs ? 1 : 0, g_iatHooked_capsA ? 1 : 0, g_iatHooked_posEx ? 1 : 0, g_iatHooked_diCreate ? 1 : 0,
        (long)g_inlineInstalled);

    // caps by id
    o += sprintf_s(buf + o, sizeof(buf) - o, " | caps[id:calls/ok]=[");
    bool first = true;
    for (int id = 0; id < 16; ++id) {
        if (g_capsCalls[id]) {
            o += sprintf_s(buf + o, sizeof(buf) - o, "%s%d:%ld/%ld", first ? "" : " ", id, g_capsCalls[id], g_capsOk[id]);
            first = false;
        }
    }
    // posEx by id
    o += sprintf_s(buf + o, sizeof(buf) - o, "] posEx[id:calls/ok:lastRet:flags]=[");
    first = true;
    for (int id = 0; id < 16; ++id) {
        if (g_posCalls[id]) {
            o += sprintf_s(buf + o, sizeof(buf) - o, "%s%d:%ld/%ld:%ld:0x%X", first ? "" : " ", id,
                g_posCalls[id], g_posOk[id], g_posLastRet[id], (unsigned)g_posLastFlags[id]);
            first = false;
        }
    }
    o += sprintf_s(buf + o, sizeof(buf) - o, "]");
    char gs[256];
    GlobalsStr(gs, sizeof(gs));
    o += sprintf_s(buf + o, sizeof(buf) - o, " | globals: %s", gs);
    Log("%s", buf);

    // live position lines (every cycle for the first 2 minutes, then every 10th)
    if (Elapsed() < 120.0 || (cycle % 10) == 0) {
        for (int id = 0; id < 16; ++id) {
            bool interesting = ((g_lastCapsMask & (1u << id)) != 0) || g_posOk[id] > 0;
            if (!interesting) continue;
            JOYINFOEX ji; ZeroMemory(&ji, sizeof(ji));
            ji.dwSize = sizeof(JOYINFOEX); ji.dwFlags = 0x4CF;
            MMRESULT rp = g_real_joyPosEx((UINT)id, &ji);
            if (rp == JOYERR_NOERROR) {
                char pov[48], head[48];
                sprintf_s(head, sizeof(head), "(probe t=%.1fs flags=0x4CF) ->", Elapsed());
                Log("[POS] id=%2u %s X=%u Y=%u Z=%u R=%u U=%u V=%u buttons=0x%08X(%u) pov=%s",
                    (unsigned)id, head, ji.dwXpos, ji.dwYpos, ji.dwZpos, ji.dwRpos, ji.dwUpos, ji.dwVpos,
                    ji.dwButtons, PopCount(ji.dwButtons), PovStr(pov, sizeof(pov), ji.dwPOV));
            }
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

// ---------------------------------------------------------------------------
// startup thread: self snapshots, then wait for SteamStub .text decryption and
// install the inline hook on the joystick enumeration function
// ---------------------------------------------------------------------------
static DWORD WINAPI StartupThread(LPVOID) {
    Sleep(300);
    Log("---- probe self test t=%.1fs ----", Elapsed());
    g_selfPosOkMask = SelfSnapshot("initial", true, true);
    SelfDInput();

    // wait for SteamStub to decrypt .text (prologue of 0x540D40 appears)
    static const uint8_t kExp[13] = { 0x81, 0xEC, 0xDC, 0x01, 0x00, 0x00, 0x57, 0xFF, 0x15, 0xB4, 0x92, 0x5A, 0x00 };
    bool ready = false;
    for (int i = 0; i < 900; ++i) {   // up to 90 s
        if (memcmp((const void*)(uintptr_t)VA_XWA_JOY_ENUM, kExp, sizeof(kExp)) == 0) { ready = true; break; }
        Sleep(100);
    }
    if (!ready) {
        Log("[HOOK] timeout waiting for decrypted .text - inline hook NOT installed (IAT wrappers still active)");
        return 0;
    }
    Log("[HOOK] decrypted .text detected at t=%.1fs", Elapsed());
    InstallInlineJoyEnumHook();

    char gs[256];
    GlobalsStr(gs, sizeof(gs));
    Log("[STATE] t=%.1fs after hook install: %s", Elapsed(), gs);
    return 0;
}

// ---------------------------------------------------------------------------
// DirectSound proxy exports (pure forwarding to the system dsound.dll)
// ---------------------------------------------------------------------------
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
    InterlockedExchange(&g_dsCalled, 1);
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

static void ResolveRealFunctions() {
    HMODULE hWinmm = GetModuleHandleA("winmm.dll");
    if (hWinmm) {
        g_real_joyNumDevs = (PFN_joyGetNumDevs)(void*)GetProcAddress(hWinmm, "joyGetNumDevs");
        g_real_joyCapsA = (PFN_joyGetDevCapsA)(void*)GetProcAddress(hWinmm, "joyGetDevCapsA");
        g_real_joyPosEx = (PFN_joyGetPosEx)(void*)GetProcAddress(hWinmm, "joyGetPosEx");
    }
    HMODULE hDinput = GetModuleHandleA("dinput.dll");
    if (hDinput) g_real_DICreateA = (PFN_DirectInputCreateA)(void*)GetProcAddress(hDinput, "DirectInputCreateA");
    Log("[INIT] real winmm: numDevs=%p capsA=%p posEx=%p | dinput!DirectInputCreateA=%p",
        (void*)g_real_joyNumDevs, (void*)g_real_joyCapsA, (void*)g_real_joyPosEx, (void*)g_real_DICreateA);
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        g_t0 = GetTickCount();
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
        fopen_s(&g_log, "xwa_joy_log.txt", "w");
        GetModuleFileNameA(NULL, g_exePath, MAX_PATH);

        SYSTEMTIME st; GetLocalTime(&st);
        Log("=== XWA joystick diagnostic probe %s (dsound.dll proxy, diagnostic only - input behaviour unchanged) ===", LOG_VER);
        Log("time: %04d-%02d-%02d %02d:%02d:%02d  exe: %s", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, g_exePath);
        Log("# XWA joystick path (static analysis of decrypted dump): WinMM joyGetNumDevs/joyGetDevCapsA/joyGetPosEx");
        Log("#   (0x540D40 enumerate -> up to 2 slots 0x9F688C/0x9F6890; 0x50BAxx poll joyGetPosEx flags 0x4CF)");
        Log("#   DirectInputCreateA is imported but only used for force feedback (not joystick input).");
        Log("#   joyGetPos is NOT imported by xwingalliance.exe (only joyGetPosEx).");
        Log("# [SELF] = probe's own direct API calls; [GAME] = the game's own calls through our IAT wrapper;");
        Log("# [ENUM] = XWA 0x540D40 enumeration function; [SUM]/[POS] = 3-second summary and live positions.");

        LoadSystemDSound();
        ResolveRealFunctions();
        InstallIatHooks();

        CreateThread(NULL, 0, StartupThread, NULL, 0, NULL);
        CreateThread(NULL, 0, SummaryThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) {
            Log("=== probe detaching (t=%.1fs) ===", Elapsed());
            if (g_csInit) EnterCriticalSection(&g_cs);
            fclose(g_log); g_log = NULL;
            if (g_csInit) LeaveCriticalSection(&g_cs);
        }
    }
    return TRUE;
}
