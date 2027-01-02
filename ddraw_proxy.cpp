// ============================================================================
// X-Wing Alliance (XWINGALLIANCE.EXE, Steam v2.02) - KOREAN PATCH v10
// dsound.dll proxy (x86)
//
// v10 = v9 (everything below preserved) + HW-3D Korean glyph GEOMETRY FIX (v9 on-screen
//        result: Hangul torn diagonally, twice too big, overlapping lines):
//        the game's own 10-px flight font draws EVERY glyph as ONE 20x20 triangle from
//        0x452440; the 10x10 character cell is one corner quadrant of that triangle:
//          class 1 -> triangle (X-10,Y)(X+10,Y)(X+10,Y+20), cell [X,X+10]x[Y,Y+10],
//                     texels [x-10,x+10]x[y,y+20], cell texels [x,x+10]x[y,y+10]
//          class 2 -> triangle (X,Y-10)(X,Y+10)(X+20,Y+10), same cell/texel rule
//        v9 used class 0 (never used by the game) and baked 20x20 art, so only the
//        upper-left half of a double-size block was drawn.  v10 bakes each syllable as a
//        crisp 10x10 glyph (same cell as the game's own font) into page 1 on a 20-texel
//        grid and gives every code a class-1 map entry, so the game draws it 1:1 inside
//        the normal 10x10 character cell; advance = 10 px (KR_ADVANCE).
//
// v9 = v8 (everything below preserved) + HW-3D (hw3d=1) IN-GAME KOREAN TEXT OUTPUT:
//        the v8 [FLT3D] log showed the original game glyph-quad routine 0x00452440 is
//        live (0x450A47 patched=0) and that glyph page 1 (256x256, RGBA4444) is still
//        isCached=0, so v9 bakes its own Hangul atlas into page 1 and draws through
//        0x452440 directly from the flush hook 0x450940 (see the v9 block below
//        "v9: HW-3D in-game Korean").  enable_flt=0 still returns 100% English within 1 s.
//
// v8 = v7 (everything below preserved) + 1. dictionaries (data only):
//        FE xwa_korean_dict.tsv 4,047 -> 4,055 entries ("Result: Failed mission." +
//        "Emon's Lesson: Weapons" title, 7 briefing lines, debriefing paragraph),
//        FLT xwa_korean_flt_dict.tsv 34 -> 38 entries (Return Home Safely, No Cargo,
//        Hull, Unknown).
//      2. HW-3D DIAGNOSTICS ONLY - no new drawing, no behaviour change:
//        xwa_ddraw_d3d11 (the game folder's ddraw.dll) patches the game's per-glyph 3D
//        text call at 0x00450A47 (call 0x452440) to its own Direct2D RenderCharHook and
//        the glyph width builder 0x00451740 to DirectWrite (0x00510385), so the game's
//        3D glyph-quad renderer may never run on this PC.  v8 records the facts needed
//        for a real HW-3D Korean renderer in one-shot [FLT3D] log lines (read-only):
//        the call site target / owner module, the 10-px glyph map page layout, the
//        8 XwaSpeciesTMInfo glyph-page descriptors at [0x5FD97C] (pData ->
//        XwaTextureSurface, +0x84 handle, +0x88 IsCached, DDSURFACEDESC, surface vtable
//        module), and a flush counter hook on 0x00450940 (steals 5 bytes, calls nothing,
//        adds "flushes=" to [TSUM]).  HW-3D flight text still passes through in English.
//
// v7 = v6 (everything below preserved) + two additions:
//      1. xwa_korean_dict.tsv v7 (data only, loader unchanged): the two overlaps seen
//         on the Video Options photo are fixed ("Video Display Driver" -> "비디오 드라이버",
//         "Dim" -> "어둠") and 27 safe fixed MISS_FE strings from the 2027-01-02 logs are
//         appended (Remap Joystick Buttons screen, option values Zero/One/Two) -> 4,047 entries.
//      2. IN-FLIGHT (FLT) KOREAN TEXT: inline hook on 0x00434FB0 DrawFlightString plus
//         its own dictionary xwa_korean_flt_dict.tsv and the xwa_kr.ini switch
//         ([xwa_kr] enable_flt=1|0, log_flt=1|0; missing file = 1/1; the ini mtime is
//         re-checked every second so editing it rolls the flight text back to English
//         within ~1 s, without restarting and without touching the front-end Korean).
//         - software flight path ([0x77330C]==0): Korean block blitted into the 16-bpp
//           flight framebuffer (base [0x6002BC], pitch [0x80DC58]) with the game's
//           palette colour and text clip rect, cursor advanced;
//         - 3D hardware text queue path ([0x77330C]!=0, the normal XWA "3D Hardware = Yes"
//           setup): the game draws its own 8-px glyph atlas through D3D quads, so the hook
//           is DIAGNOSTIC ONLY there ([FLT_PATH] + [FLT_HIT] mode=HW-DIAG(not drawn)) and
//           the original English string passes through untouched.
//
// v6 = v5 (v4 FF2 joystick bridge 100% unchanged + FRONT-END KOREAN TEXT OUTPUT:
//      FE 0x557310, FEL 0x5575A0, FEL6 0x557910, FEP 0x557B10 hooks; dictionary
//      xwa_korean_dict.tsv; GDI 1-bit Korean glyph mask -> 16-bpp RGB565 surface
//      [0x9F60D4]; log xwa_text_log.txt) + three v6 fixes:
//      1. Vertical fit for the big Malgun Gothic path (px>16, f=20 h=24): the
//         TIMESnn.ABP cell is h rows with its baseline at 0.75*h (underline at
//         row 21 of 24).  v5 drew GDI text at the cell top and copied only h
//         rows, which cut the final consonants (bottom strokes) and let the
//         menu-title underline cross the glyphs.  v6 measures the real ink rows
//         in a padded scratch DIB and places the lowest ink row at linePitch-4
//         (row 20 for h=24, above the underline), shrinking px if still too tall.
//         px<=16 (Gulim: f=10/f=12/f=15) keeps the v5 layout unless clipped.
//      2. Centre correction for FE calls whose caller centred by the ENGLISH
//         width: x == [0xB0C784] - (FontGetStringWidth(s,font) >> 1) -> the
//         Korean block is centred again by its own pixel width.  Column/table
//         text (From/Subject, value columns) never matches and is untouched.
//      3. Dictionary loader: a line starting with '#' is a comment only when it
//         has no TAB, so real entries like "# of Teams:\t..." load (# keys
//         4 added: 4016 -> 4020 entries).
//      Any miss / abnormal surface still falls through to the original English.
// ============================================================================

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
#include <string>
#include <vector>
#include <unordered_map>
#include <utility>

#pragma comment(lib, "gdi32.lib")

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

#define LOG_VER               "v10"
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
// v5: FRONT-END KOREAN TEXT OUTPUT (FE / FEL / FEL6 / FEP)
//
// Hook targets (decrypted .text, image base 0x00400000 - verified in v2):
//   FE   0x00557310  DrawText(font, s, x, y, color)                       303 callers
//   FEL  0x005575A0  UILabel(font, s, const RECT*, color)                 173 callers
//   FEL6 0x00557910  Label6(font, s, const RECT*, centerH, centerV, color) 24 callers
//   FEP  0x00557B10  DrawParagraph(font, s, const RECT*, color, a5, a6, start, end)
//
// What the disassembly of those functions and the glyph blitter 0x00535F60
// established (see XWA_HOOK_MAP.md):
//   * font struct = dword[0x009FBC69 + font*4] (0x60B-byte TIMESnn.ABP image)
//       +0x404 byte[256] glyph height (f10=14, f12=16, f15=18, f20=24)
//       +0x504 byte[256] advance width
//   * the front-end surface written by the blitter:
//       base  = *(DWORD*)0x009F60D4  (locked surface pixels)
//       pitch = *(DWORD*)0x009F6FFA  (bytes per scanline, set in 0x53EF80)
//       bpp   = *(DWORD*)0x009F700A  (8 / 16 / 32 -> 16 is the RGB565 path)
//     The 16-bpp path stores the low WORD of the color argument per pixel:
//     65535=0xFFFF white, 65504=0xFFE0 yellow, 25631=0x641F sky, 2016=0x07E0 green,
//     40479=0x9E1F gold  -> 16-bit RGB565 exactly as seen in the v2 log.
//   * before the blit the four functions do:
//       if (color != 0 && *(DWORD*)0x009FC069 != 0) color = 0x55D3B0(color);
//     (0x55D3B0 = brightness/fade scaler with its own u16 cache at 0x9FC071)
//   * control bytes: 0x01 = argument color, 0x02..0x07 = color table 0x9F7EF3,
//     0x0A / '$' = line break (FEP wraps words inside its RECT)
//
// v6 behaviour (added to v5):
//   * vertical fit measured from the rendered ink for px>16 (Malgun): the lowest
//     ink row sits at linePitch-4 so final consonants are not clipped and the FEL
//     underline stays below the text; px<=16 keeps the v5 layout unless clipped.
//   * FE calls centred by the English width (x == [0xB0C784] - (wEn>>1)) are
//     re-centred by the Korean pixel width; tables/value columns are untouched.
//   * dictionary lines starting with '#' load when they contain a TAB.
//
// v5 behaviour:
//   * dictionary xwa_korean_dict.tsv (UTF-8, EN<TAB>KO) loaded from the game
//     folder; the string is looked up raw first, then on a clean key (control
//     bytes dropped, runs of spaces collapsed, ends trimmed).
//   * a hit is rendered with GDI (CreateFontW/TextOutW, 1-bit NONANTIALIASED
//     Gulim for px<=16, Malgun Gothic bold above) into an 8-bit mask and blitted
//     straight into the 16-bpp RGB565 surface with the original color, the same
//     fade conversion and screen/RECT clipping.
//   * '$' is a line break for all four; FEP word-wraps inside its RECT.
//   * any miss, non-16bpp surface, bad pointer or out-of-range geometry falls
//     straight through to the original function (English output stays intact).
//   * log xwa_text_log.txt: [DICT], [SURF], [HOOK], [HIT_FE/FEL/FEL6/FEP],
//     [MISS_...] (capped) and a [TSUM] summary every 5 s.
// ===========================================================================
#define VA_FE_DRAWTEXT   0x00557310u
#define VA_FE_UILABEL    0x005575A0u
#define VA_FE_LABEL6     0x00557910u
#define VA_FE_PARAGRAPH  0x00557B10u
#define VA_FE_FONTTABLE  0x009FBC69u
#define VA_FE_SURFACE    0x009F60D4u
#define VA_FE_PITCH      0x009F6FFAu
#define VA_FE_BPP        0x009F700Au
#define VA_FE_FADE_NOW   0x009FC069u
#define VA_FE_FADE_MAX   0x009FC06Du
#define VA_COLOR_CONVERT 0x0055D3B0u

#define TSCR_W           640
#define TSCR_H           480
#define TEXTLOG_FN       "xwa_text_log.txt"
#define KODICT_FN        "xwa_korean_dict.tsv"

typedef int (__cdecl *FeDrawTextFn)(int font, const char* s, int x, int y, unsigned int color);
typedef int (__cdecl *FeUiLabelFn)(int font, const char* s, const RECT* rc, unsigned int color);
typedef int (__cdecl *FeLabel6Fn)(int font, const char* s, const RECT* rc, int a4, int a5, unsigned int color);
typedef int (__cdecl *FeParagraphFn)(int font, const char* s, const RECT* rc, unsigned int color, int a5, int a6, int start, int end);
typedef uint32_t (__cdecl *ColorConvertFn)(uint32_t color);

static FILE* g_tlog = NULL;
static CRITICAL_SECTION g_tcs;
static bool g_tcsInit = false;
static volatile LONG g_textReady = 0;
static volatile LONG g_flushCalls = 0;   // v8: text queue flush (0x450940) call counter (used by TextSummary and FlushTick)
// v9 HW-3D Korean glyph atlas globals (declared here so TextSummary can log them)
static uint8_t  g_krMap[256 * 6];
static std::vector<wchar_t> g_krSylList;
static std::unordered_map<wchar_t, int> g_krSylIdx;
static volatile LONG g_krState = 0;
static volatile LONG g_krDrawn = 0;
static volatile LONG g_krMarks = 0;
static volatile LONG g_krBusy = 0;
static int g_krAdvance = 10;
static bool g_krFirstDrawLogged = false;

static FeDrawTextFn   g_origFeDrawText = NULL;
static FeUiLabelFn    g_origFeUiLabel = NULL;
static FeLabel6Fn     g_origFeLabel6 = NULL;
static FeParagraphFn  g_origFeParagraph = NULL;
static uint8_t g_trampFeDrawText[32];
static uint8_t g_trampFeUiLabel[32];
static uint8_t g_trampFeLabel6[32];
static uint8_t g_trampFeParagraph[32];

static const char* kTag[4] = { "FE", "FEL", "FEL6", "FEP" };
static volatile LONG g_tcalls[4] = { 0, 0, 0, 0 };
static volatile LONG g_thits[4] = { 0, 0, 0, 0 };
static volatile LONG g_tmisses[4] = { 0, 0, 0, 0 };

static void TLog(const char* fmt, ...) {
    if (!g_tlog) return;
    if (g_tcsInit) EnterCriticalSection(&g_tcs);
    va_list ap; va_start(ap, fmt);
    vfprintf(g_tlog, fmt, ap);
    va_end(ap);
    fputc('\n', g_tlog);
    fflush(g_tlog);
    if (g_tcsInit) LeaveCriticalSection(&g_tcs);
}

// ---------------------------------------------------------------- small helpers
static bool SafeStr(const char* s) {
    if (!s || (uintptr_t)s < 0x10000u) return false;
    if (IsBadStringPtrA(s, 2048)) return false;
    return *s != 0;
}

static bool SafeRect(const RECT* rc, bool needArea) {
    if (!rc || IsBadReadPtr(rc, sizeof(RECT))) return false;
    if (rc->right < rc->left || rc->bottom < rc->top) return false;
    if (needArea && (rc->right <= rc->left || rc->bottom <= rc->top)) return false;
    if (rc->left < -64 || rc->top < -64 || rc->right > 1024 || rc->bottom > 1024) return false;
    return true;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return "";
    std::string o((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &o[0], n, NULL, NULL);
    return o;
}

static std::wstring Utf8ToWide(const std::string& u) {
    if (u.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), NULL, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &w[0], n);
    return w;
}

static bool HasHangulW(const std::wstring& w) {
    for (size_t i = 0; i < w.size(); ++i) {
        wchar_t c = w[i];
        if ((c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x3131 && c <= 0x318E)) return true;
    }
    return false;
}

static void EscapeForLog(const char* s, char* out, size_t outSz) {
    size_t o = 0;
    if (!outSz) return;
    if (!s) { out[0] = 0; return; }
    static const char* hx = "0123456789ABCDEF";
    for (size_t i = 0; s[i] && o + 5 < outSz; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c >= 0x20 && c < 0x7F) out[o++] = (char)c;
        else { out[o++] = '\\'; out[o++] = 'x'; out[o++] = hx[(c >> 4) & 15]; out[o++] = hx[c & 15]; }
    }
    out[o] = 0;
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

// ---------------------------------------------------------------- dictionary
static std::unordered_map<std::string, std::wstring> g_dict;
static int g_dictCount = 0;
static bool g_dictLoaded = false;
static std::unordered_map<std::string, int> g_hitSeen;
static std::unordered_map<std::string, int> g_missSeen;
static int g_missLogged[4] = { 0, 0, 0, 0 };

static void LoadDictionary() {
    g_dict.clear();
    g_dictCount = 0;
    g_dictLoaded = false;
    FILE* f = NULL;
    fopen_s(&f, KODICT_FN, "rb");
    if (!f) {
        TLog("[DICT] %s not found - Korean text disabled (all text stays English)", KODICT_FN);
        return;
    }
    char line[4096];
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        if (first && s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
            s = s.substr(3);
        first = false;
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.empty()) continue;
        size_t tab = s.find('\t');
        // v6: '#' starts a comment only when the line carries no TAB, so real
        // dictionary entries whose English key begins with '#' ("# of Teams:",
        // "# Times Flown", ...) are loaded instead of being skipped.
        if (s[0] == '#' && tab == std::string::npos) continue;
        if (tab == std::string::npos) continue;
        std::string en = s.substr(0, tab);
        std::string ko = s.substr(tab + 1);
        if (en.empty() || ko.empty()) continue;
        std::wstring w = Utf8ToWide(ko);
        if (w.empty()) continue;
        g_dict[en] = w;
        ++g_dictCount;
    }
    fclose(f);
    g_dictLoaded = g_dictCount > 0;
    TLog("[DICT] loaded %d entries from %s", g_dictCount, KODICT_FN);
}

// clean lookup key: drop 0xFE xx pairs and control bytes (colour tags 0x01..0x07),
// collapse space runs, trim both ends. '$' and printable ASCII stay.
static void CleanKey(const char* s, std::string* out) {
    out->clear();
    if (!s) return;
    bool lastSpace = true;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xFE) { if (s[i + 1]) ++i; continue; }
        if (c < 0x20 || c == 0x7F) continue;
        if (c == ' ') {
            if (!lastSpace) { out->push_back(' '); lastSpace = true; }
            continue;
        }
        out->push_back((char)c);
        lastSpace = false;
    }
    while (!out->empty() && out->back() == ' ') out->pop_back();
}

static const std::wstring* LookupKo(const char* s, std::string* keyOut) {
    if (!s || !*s || g_dict.empty()) return NULL;
    std::string raw(s);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\r' || raw.back() == '\n')) raw.pop_back();
    if (!raw.empty()) {
        std::unordered_map<std::string, std::wstring>::iterator it = g_dict.find(raw);
        if (it != g_dict.end() && HasHangulW(it->second)) { if (keyOut) *keyOut = raw; return &it->second; }
    }
    std::string k;
    CleanKey(s, &k);
    if (!k.empty()) {
        std::unordered_map<std::string, std::wstring>::iterator jt = g_dict.find(k);
        if (jt != g_dict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = k; return &jt->second; }
    }
    return NULL;
}

// ===========================================================================
// v7: xwa_kr.ini SETTINGS + SEPARATE FLIGHT (FLT) DICTIONARY
//
//   xwa_kr.ini   [xwa_kr]  enable_flt=1|0   log_flt=1|0
//       * missing file -> enable_flt=1, log_flt=1
//       * the file's last-write time is checked every second: saving the ini while the
//         game runs takes effect in ~1 s.  enable_flt=0 makes the FLT hook forward
//         100% to the original function (in-flight text back to English; the front-end
//         FE/FEL/FEL6/FEP Korean stays as it is).
//   xwa_korean_flt_dict.tsv   UTF-8 EN<TAB>KO, same comment rule as the FE dictionary
//       (a '#' line is a comment only when it has no TAB).
// ===========================================================================
#define KRINI_FN    "xwa_kr.ini"
#define FLTDICT_FN  "xwa_korean_flt_dict.tsv"

static volatile LONG g_enableFlt = 1;
static volatile LONG g_logFlt = 1;
static volatile LONG g_fltCalls = 0;
static volatile LONG g_fltHits = 0;
static volatile LONG g_fltDrawn = 0;
static volatile LONG g_fltDiag = 0;
static volatile LONG g_fltMisses = 0;
static bool g_iniHaveStamp = false;
static FILETIME g_iniStamp = { 0, 0 };

static bool KrIniStamp(FILETIME* ft) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(KRINI_FN, GetFileExInfoStandard, &fad)) return false;
    *ft = fad.ftLastWriteTime;
    return true;
}

static void LoadKrIni(bool initial) {
    if (KrIniStamp(&g_iniStamp)) g_iniHaveStamp = true; else g_iniHaveStamp = false;
    FILE* f = NULL;
    fopen_s(&f, KRINI_FN, "rb");
    if (!f) {
        g_enableFlt = 1;
        g_logFlt = 1;
        TLog("[INI] %s %s - using defaults: enable_flt=1 log_flt=1", KRINI_FN, initial ? "not found" : "removed");
        return;
    }
    LONG enable = 1, logf = 1;
    char line[1024];
    bool first = true, inSection = true;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        if (first) {
            first = false;
            if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
        }
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '[') { inSection = (strstr(p, "xwa_kr") != NULL); continue; }
        if (!inSection) continue;
        if (*p == ';' || *p == '#' || *p == '\r' || *p == '\n' || *p == 0) continue;
        char* eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char* kend = eq;
        while (kend > p && (kend[-1] == ' ' || kend[-1] == '\t')) --kend;
        *kend = 0;
        char* v = eq + 1;
        while (*v == ' ' || *v == '\t') ++v;
        int iv = atoi(v);
        if (_stricmp(p, "enable_flt") == 0) enable = (iv != 0) ? 1 : 0;
        else if (_stricmp(p, "log_flt") == 0) logf = (iv != 0) ? 1 : 0;
    }
    fclose(f);
    g_enableFlt = enable;
    g_logFlt = logf;
    TLog("[INI] %s %s: enable_flt=%ld log_flt=%ld", KRINI_FN, initial ? "loaded" : "changed on disk -> reloaded", enable, logf);
}

static void CheckKrIniReload() {
    FILETIME ft;
    bool have = KrIniStamp(&ft);
    if (!have) {
        if (g_iniHaveStamp) { g_iniHaveStamp = false; LoadKrIni(false); }
        return;
    }
    if (!g_iniHaveStamp) { g_iniHaveStamp = true; g_iniStamp = ft; LoadKrIni(false); return; }
    if (CompareFileTime(&ft, &g_iniStamp) != 0) { g_iniStamp = ft; LoadKrIni(false); }
}

static std::unordered_map<std::string, std::wstring> g_fltDict;
static int g_fltDictCount = 0;
static bool g_fltDictLoaded = false;

static void BuildKrSyllables();   // v9 (defined in the HW-3D Korean block below)

static void LoadFltDictionary() {
    g_fltDict.clear();
    g_fltDictCount = 0;
    g_fltDictLoaded = false;
    FILE* f = NULL;
    fopen_s(&f, FLTDICT_FN, "rb");
    if (!f) {
        TLog("[FLTDICT] %s not found - in-flight (FLT) text stays English", FLTDICT_FN);
        return;
    }
    char line[4096];
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        if (first && s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
            s = s.substr(3);
        first = false;
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.empty()) continue;
        size_t tab = s.find('\t');
        if (s[0] == '#' && tab == std::string::npos) continue;
        if (tab == std::string::npos) continue;
        std::string en = s.substr(0, tab);
        std::string ko = s.substr(tab + 1);
        if (en.empty() || ko.empty()) continue;
        std::wstring w = Utf8ToWide(ko);
        if (w.empty()) continue;
        g_fltDict[en] = w;
        ++g_fltDictCount;
    }
    fclose(f);
    g_fltDictLoaded = g_fltDictCount > 0;
    TLog("[FLTDICT] loaded %d entries from %s", g_fltDictCount, FLTDICT_FN);
    BuildKrSyllables();   // v9: collect the distinct Hangul syllables for the glyph atlas
}

static const std::wstring* LookupFltKo(const char* s, std::string* keyOut) {
    if (!s || !*s || g_fltDict.empty()) return NULL;
    std::string raw(s);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\r' || raw.back() == '\n')) raw.pop_back();
    if (!raw.empty()) {
        std::unordered_map<std::string, std::wstring>::iterator it = g_fltDict.find(raw);
        if (it != g_fltDict.end() && HasHangulW(it->second)) { if (keyOut) *keyOut = raw; return &it->second; }
    }
    std::string k;
    CleanKey(s, &k);
    if (!k.empty()) {
        std::unordered_map<std::string, std::wstring>::iterator jt = g_fltDict.find(k);
        if (jt != g_fltDict.end() && HasHangulW(jt->second)) { if (keyOut) *keyOut = k; return &jt->second; }
    }
    return NULL;
}

// ---------------------------------------------------------------- GDI text block cache
struct KoBlock {
    int w;          // bitmap width  (textW + 2)
    int h;          // bitmap height (lines * linePitch)
    int textW;      // widest line in pixels
    int px;
    int bold;
    std::vector<uint8_t> mask;   // 0 or 255 per pixel
};

static HDC g_kodc = NULL;
static HFONT g_kofont[40][2];
static bool g_kofontInit = false;
static std::unordered_map<std::wstring, KoBlock> g_blocks;
static bool g_surfLogged = false;

static HFONT GetKoFont(int px, int bold) {
    if (px < 8) px = 8;
    if (px > 36) px = 36;
    if (!g_kodc) g_kodc = CreateCompatibleDC(NULL);
    if (!g_kodc) return NULL;
    if (!g_kofontInit) { ZeroMemory(g_kofont, sizeof(g_kofont)); g_kofontInit = true; }
    if (!g_kofont[px][bold]) {
        int weight = bold ? FW_BOLD : FW_NORMAL;
        const wchar_t* face = (px > 16) ? L"Malgun Gothic" : L"Gulim";
        g_kofont[px][bold] = CreateFontW(
            -px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
            HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    }
    return g_kofont[px][bold];
}

static int MeasureStr(HDC dc, const std::wstring& w) {
    if (w.empty()) return 0;
    SIZE sz; sz.cx = 0; sz.cy = 0;
    if (!GetTextExtentPoint32W(dc, w.c_str(), (int)w.size(), &sz)) return 0;
    return sz.cx;
}

static void WrapPara(HDC dc, const std::wstring& para, int wrapW, std::vector<std::wstring>* lines) {
    // split on spaces, greedy fill
    if (para.empty()) { lines->push_back(L""); return; }
    std::wstring cur;
    size_t i = 0;
    bool any = false;
    while (i < para.size()) {
        size_t j = i;
        while (j < para.size() && para[j] != L' ') ++j;
        std::wstring word = para.substr(i, j - i);
        if (!word.empty()) {
            any = true;
            std::wstring cand = cur.empty() ? word : (cur + L" " + word);
            if (MeasureStr(dc, cand) <= wrapW || cur.empty()) cur = cand;
            else { lines->push_back(cur); cur = word; }
        }
        i = j;
        while (i < para.size() && para[i] == L' ') ++i;
    }
    if (!cur.empty()) lines->push_back(cur);
    else if (!any) lines->push_back(L"");
}

static const KoBlock* GetBlock(const std::wstring& ko, int px, int bold, int wrapW, bool centerLines, int linePitch) {
    if (ko.empty() || px < 8 || px > 36) return NULL;
    if (linePitch < 8 || linePitch > 48) linePitch = px;
    wchar_t pre[64];
    swprintf_s(pre, 64, L"%d,%d,%d,%d,%d,", px, bold, wrapW, centerLines ? 1 : 0, linePitch);
    std::wstring key(pre);
    key += ko;
    std::unordered_map<std::wstring, KoBlock>::iterator it = g_blocks.find(key);
    if (it != g_blocks.end()) return &it->second;
    if (g_blocks.size() > 600) g_blocks.clear();

    if (!g_kodc) g_kodc = CreateCompatibleDC(NULL);
    if (!g_kodc) return NULL;
    HFONT hf = GetKoFont(px, bold);
    if (!hf) return NULL;
    HGDIOBJ oldF = SelectObject(g_kodc, hf);

    // split into paragraphs on '$' and '\n'
    std::vector<std::wstring> paras;
    {
        std::wstring cur;
        for (size_t i = 0; i < ko.size(); ++i) {
            wchar_t c = ko[i];
            if (c == L'$' || c == L'\n') { paras.push_back(cur); cur.clear(); }
            else if (c != L'\r') cur.push_back(c);
        }
        paras.push_back(cur);
    }

    std::vector<std::wstring> lines;
    for (size_t p = 0; p < paras.size(); ++p) {
        if (wrapW > 0) WrapPara(g_kodc, paras[p], wrapW, &lines);
        else lines.push_back(paras[p]);
    }
    if (lines.empty()) { SelectObject(g_kodc, oldF); return NULL; }

    // trim spaces per line and measure
    int maxW = 0;
    for (size_t l = 0; l < lines.size(); ++l) {
        std::wstring& s = lines[l];
        while (!s.empty() && s.back() == L' ') s.pop_back();
        size_t lead = 0; while (lead < s.size() && s[lead] == L' ') ++lead;
        if (lead) s.erase(0, lead);
        int ww = MeasureStr(g_kodc, s);
        if (ww > maxW) maxW = ww;
    }

    int blockW = maxW + 2;
    int blockH = (int)lines.size() * linePitch;
    if (blockW < 4) blockW = 4;
    if (blockW > 2048 || blockH > 1200) { SelectObject(g_kodc, oldF); return NULL; }

    // ---- v6: padded scratch render + measured vertical fit ------------------
    // px > 16 (Malgun Gothic, f=20 h=24) is always fitted: the lowest ink row is
    // placed at 'targetBot' = linePitch - 4 (h=24 -> row 20, above the row-21
    // FEL underline) so nothing is cut at the block bottom.  px <= 16 (Gulim)
    // keeps the exact v5 top-aligned layout unless its ink is actually clipped.
    const int pad = 16;
    const int scratchH = blockH + pad * 2;
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = blockW;
    bmi.bmiHeader.biHeight = -scratchH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    uint32_t* pixels = NULL;
    HBITMAP hbm = CreateDIBSection(g_kodc, &bmi, DIB_RGB_COLORS, (void**)&pixels, NULL, 0);
    if (!hbm || !pixels) {
        SelectObject(g_kodc, oldF);
        if (hbm) DeleteObject(hbm);
        return NULL;
    }
    HGDIOBJ oldB = SelectObject(g_kodc, hbm);
    SetBkMode(g_kodc, TRANSPARENT);
    SetTextColor(g_kodc, RGB(255, 255, 255));

    // lowest ink row of the LAST line goes to blockH-4 (single line h=24 -> row 20,
    // above the FEL underline at row 21; multi-line keeps the same offset per line)
    int targetBot = blockH - 4;
    if (targetBot < 1) targetBot = 1;
    if (targetBot > blockH - 1) targetBot = blockH - 1;
    const bool bigFont = (px > 16);
    int usedPx = px;
    int usedMaxW = maxW;
    int adj = 0;
    int inkTopB = 0, inkBotB = 0, inkH = 0;
    for (;;) {
        HFONT hf2 = GetKoFont(usedPx, (usedPx > 16) ? 1 : 0);
        if (!hf2) break;
        SelectObject(g_kodc, hf2);
        memset(pixels, 0, (size_t)blockW * (size_t)scratchH * 4);
        usedMaxW = 0;
        for (size_t l = 0; l < lines.size(); ++l) {
            if (lines[l].empty()) continue;
            int lw = MeasureStr(g_kodc, lines[l]);
            if (lw > usedMaxW) usedMaxW = lw;
            int xoff = centerLines ? ((blockW - lw) / 2) : 0;
            if (xoff < 0) xoff = 0;
            TextOutW(g_kodc, xoff, pad + (int)l * linePitch, lines[l].c_str(), (int)lines[l].size());
        }
        GdiFlush();
        int inkMin = -1, inkMax = -1;
        for (int y = 0; y < scratchH; ++y) {
            const uint32_t* row = pixels + (size_t)y * blockW;
            bool any = false;
            for (int x = 0; x < blockW; ++x) {
                if ((uint8_t)(row[x] & 0xFF) >= 0x66) { any = true; break; }
            }
            if (any) { if (inkMin < 0) inkMin = y; inkMax = y; }
        }
        if (inkMin < 0) { adj = 0; inkTopB = inkBotB = inkH = 0; break; }
        inkTopB = inkMin - pad;
        inkBotB = inkMax - pad;
        inkH = inkBotB - inkTopB + 1;
        if (bigFont) {
            // place the lowest ink row at targetBot; shrink px if the glyph would
            // still be cut at the top of the cell
            adj = targetBot - inkBotB;
            if (inkTopB + adj < 0) {
                if (usedPx > 8) { --usedPx; continue; }
                adj = -inkTopB;
            }
            break;
        }
        // px <= 16: v5 layout unless the natural ink is cut at the block bottom
        if (inkTopB >= 0 && inkBotB <= blockH - 1) { adj = 0; break; }
        adj = (blockH - 1) - inkBotB;
        if (inkTopB + adj < 0) adj = -inkTopB;
        break;
    }
    if (bigFont || usedPx != px) {
        TLog("[VMET] f_px=%d used_px=%d bold=%d pitch=%d lines=%d inkRows=%d..%d h=%d adj=%d targetBot=%d blockH=%d",
             px, usedPx, (usedPx > 16) ? 1 : 0, linePitch, (int)lines.size(), inkTopB, inkBotB, inkH, adj, targetBot, blockH);
    }

    KoBlock b;
    b.w = blockW; b.h = blockH; b.textW = usedMaxW; b.px = usedPx; b.bold = (usedPx > 16) ? 1 : 0;
    b.mask.resize((size_t)blockW * (size_t)blockH);
    for (int y = 0; y < blockH; ++y) {
        int sy = y + pad - adj;
        if (sy < 0 || sy >= scratchH) {
            memset(&b.mask[(size_t)y * blockW], 0, (size_t)blockW);
            continue;
        }
        const uint32_t* row = pixels + (size_t)sy * blockW;
        for (int x = 0; x < blockW; ++x) {
            uint8_t v = (uint8_t)(row[x] & 0xFF);
            b.mask[(size_t)y * blockW + x] = (v >= 0x66) ? 255 : 0;
        }
    }
    SelectObject(g_kodc, oldB);
    SelectObject(g_kodc, oldF);
    DeleteObject(hbm);

    std::pair<std::unordered_map<std::wstring, KoBlock>::iterator, bool> ins = g_blocks.emplace(key, std::move(b));
    return &ins.first->second;
}

// shrink the pixel size until the widest line fits maxW (min 8 px)
static const KoBlock* GetBlockFit(const std::wstring& ko, int px0, int maxW, bool centerLines, int linePitch, int* pxOut) {
    int px = px0;
    if (px < 8) px = 8;
    for (;;) {
        int bold = (px > 16) ? 1 : 0;
        const KoBlock* b = GetBlock(ko, px, bold, 0, centerLines, linePitch);
        if (!b) return NULL;
        if (maxW <= 0 || b->textW <= maxW || px <= 8) {
            if (pxOut) *pxOut = b->px;
            return b;
        }
        --px;
    }
}

// English pixel width of a raw game string, exactly like FontGetStringWidth
// (0x557F10): per byte > 6 add advance(+0x504) + spacing(+0x609), then subtract
// one spacing.  Used to recognise FE calls that the caller centred on screen
// (x == [0xB0C784] - (width >> 1)).
static int FeFontWidth(int font, const char* s) {
    if (!s || font < 0 || font > 255) return 0;
    uint32_t fs = *(const uint32_t*)(uintptr_t)(VA_FE_FONTTABLE + (uint32_t)font * 4u);
    if (fs < 0x10000u) return 0;
    if (IsBadReadPtr((const void*)(uintptr_t)fs, 0x60C)) return 0;
    const uint8_t* adv = (const uint8_t*)(uintptr_t)(fs + 0x504u);
    int sp = (int)*(const uint8_t*)(uintptr_t)(fs + 0x609u);
    int total = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
        if (*p <= 6) continue;
        total += (int)adv[*p] + sp;
    }
    total -= sp;
    if (total < 0) total = 0;
    return total;
}

static int FeFontHeight(int font) {
    if (font < 0 || font > 255) return 16;
    uint32_t fs = *(const uint32_t*)(uintptr_t)(VA_FE_FONTTABLE + (uint32_t)font * 4u);
    if (fs < 0x10000u) return 16;
    if (IsBadReadPtr((const void*)(uintptr_t)fs, 0x60C)) return 16;
    int h = (int)*(const uint8_t*)(uintptr_t)(fs + 0x404u);
    if (h < 8 || h > 32) return 16;
    return h;
}

static int PxFromH(int h) {
    int px = (h * 88 + 50) / 100;
    if (px < 9) px = 9;
    if (px > 32) px = 32;
    return px;
}

static inline uint16_t Blend565(uint16_t d, uint16_t s, uint32_t a) {
    if (a >= 240) return s;
    if (a <= 12) return d;
    uint32_t dr = (d >> 11) & 31, dg = (d >> 5) & 63, db = d & 31;
    uint32_t sr = (s >> 11) & 31, sg = (s >> 5) & 63, sb = s & 31;
    uint32_t r = (dr * (255 - a) + sr * a + 127) / 255;
    uint32_t g = (dg * (255 - a) + sg * a + 127) / 255;
    uint32_t b = (db * (255 - a) + sb * a + 127) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

// blit an 8-bit mask into the 16-bpp RGB565 front-end surface
static bool DrawBlockAt(const KoBlock* b, int x, int y, unsigned int colorArg, int clipL, int clipT, int clipR, int clipB) {
    if (!b) return false;
    uint32_t bpp = *(const uint32_t*)(uintptr_t)VA_FE_BPP;
    if (bpp != 16) {
        static bool onceBpp = false;
        if (!onceBpp) { onceBpp = true; TLog("[SURF] bpp=%u not 16 - Korean blit skipped (fallback to English)", bpp); }
        return false;
    }
    uint32_t pitch = *(const uint32_t*)(uintptr_t)VA_FE_PITCH;
    uint8_t* surface = *(uint8_t**)(uintptr_t)VA_FE_SURFACE;
    if (!surface || (uintptr_t)surface < 0x10000u) return false;
    if (pitch < TSCR_W * 2 || pitch > 4096) return false;
    if (!IsRangeWritable(surface, (size_t)pitch * TSCR_H)) return false;

    uint32_t color = colorArg & 0xFFFFu;
    if (color == 0) return false;
    uint32_t fadeNow = *(const uint32_t*)(uintptr_t)VA_FE_FADE_NOW;
    uint32_t fadeMax = *(const uint32_t*)(uintptr_t)VA_FE_FADE_MAX;
    if (fadeNow != 0 && fadeMax != 0) {
        ColorConvertFn conv = (ColorConvertFn)(uintptr_t)VA_COLOR_CONVERT;
        uint32_t c2 = conv(color);
        if (c2) color = c2 & 0xFFFFu;
    }
    if (!g_surfLogged) {
        g_surfLogged = true;
        TLog("[SURF] surface=%p pitch=%u bpp=%u fadeNow=%u fadeMax=%u (16bpp RGB565)", (void*)surface, pitch, bpp, fadeNow, fadeMax);
    }

    if (clipL < 0) clipL = 0;
    if (clipT < 0) clipT = 0;
    if (clipR > TSCR_W) clipR = TSCR_W;
    if (clipB > TSCR_H) clipB = TSCR_H;
    if (clipR <= clipL || clipB <= clipT) return false;

    for (int by = 0; by < b->h; ++by) {
        int dy = y + by;
        if (dy < clipT || dy >= clipB) continue;
        uint16_t* row = (uint16_t*)(surface + (size_t)dy * pitch);
        const uint8_t* mr = &b->mask[(size_t)by * b->w];
        for (int bx = 0; bx < b->w; ++bx) {
            uint8_t a = mr[bx];
            if (!a) continue;
            int dx = x + bx;
            if (dx < clipL || dx >= clipR) continue;
            if (a >= 240) row[dx] = (uint16_t)color;
            else row[dx] = Blend565(row[dx], (uint16_t)color, a);
        }
    }
    return true;
}

static void LogHitOnce(int tag, const std::string& key, const std::wstring& ko, int x, int y, int font, unsigned int color, int h, int px) {
    if (g_hitSeen.size() > 800) return;
    std::string id = std::string(kTag[tag]) + "|" + key;
    if (g_hitSeen.find(id) != g_hitSeen.end()) return;
    g_hitSeen[id] = 1;
    char esc[1400];
    EscapeForLog(key.c_str(), esc, sizeof(esc));
    std::string kou8 = WideToUtf8(ko);
    TLog("[HIT_%s] f=%d x=%d y=%d col=%u h=%d px=%d \"%s\" -> \"%s\"",
         kTag[tag], font, x, y, color & 0xFFFFu, h, px, esc, kou8.c_str());
}

static void LogMissOnce(int tag, const char* s) {
    if (g_missLogged[tag] >= 200) return;
    std::string ck;
    CleanKey(s, &ck);
    if (ck.size() < 2 || ck.size() > 600) return;
    if (g_missSeen.size() > 1200) return;
    std::string id = std::string(kTag[tag]) + "|" + ck;
    if (g_missSeen.find(id) != g_missSeen.end()) return;
    g_missSeen[id] = 1;
    ++g_missLogged[tag];
    char esc[1400];
    EscapeForLog(ck.c_str(), esc, sizeof(esc));
    TLog("[MISS_%s] \"%s\"", kTag[tag], esc);
}

static void TextSummary() {
    TLog("[TSUM] ready=%d dict=%d blocks=%d | calls FE=%ld FEL=%ld FEL6=%ld FEP=%ld | hits FE=%ld FEL=%ld FEL6=%ld FEP=%ld | misses FE=%ld FEL=%ld FEL6=%ld FEP=%ld | FLT fltdict=%d enable_flt=%ld log_flt=%ld calls=%ld hits=%ld drawn=%ld diag=%ld misses=%ld | flushes=%ld",
         (int)g_textReady, g_dictCount, (int)g_blocks.size(),
         g_tcalls[0], g_tcalls[1], g_tcalls[2], g_tcalls[3],
         g_thits[0], g_thits[1], g_thits[2], g_thits[3],
         g_tmisses[0], g_tmisses[1], g_tmisses[2], g_tmisses[3],
         g_fltDictCount, g_enableFlt, g_logFlt, g_fltCalls, g_fltHits, g_fltDrawn, g_fltDiag, g_fltMisses, g_flushCalls);
    if (g_krState == 1) {
        TLog("[FLT3D_KR] sum kr_state=%ld syllables=%d marks=%ld quads=%ld advance=%d", g_krState, (int)g_krSylList.size(), g_krMarks, g_krDrawn, g_krAdvance);
    }
}

// ---------------------------------------------------------------- hooks (FE/FEL/FEL6/FEP)
static int __cdecl Hook_FeDrawText(int font, const char* s, int x, int y, unsigned int color) {
    InterlockedIncrement(&g_tcalls[0]);
    if (g_textReady && g_dictLoaded && SafeStr(s)) {
        std::string key;
        const std::wstring* ko = LookupKo(s, &key);
        if (ko) {
            int h = FeFontHeight(font);
            int px = PxFromH(h);
            int bold = (px > 16) ? 1 : 0;
            const KoBlock* b = GetBlock(*ko, px, bold, 0, false, h);
            if (b) {
                // v6: FE callers that centred the ENGLISH string on screen
                // (x == centre - (FontGetStringWidth >> 1), e.g. the main menu
                // items) get the Korean block centred by its own pixel width.
                int dx = x;
                int wEn = FeFontWidth(font, s);
                if (wEn > 0 && b->textW > 0) {
                    int cw = *(const int*)(uintptr_t)0x00B0C784u;   // screen half width (320)
                    if (cw < 160 || cw > 480) cw = 320;
                    int cx = cw - (wEn >> 1);
                    int diff = dx - cx;
                    if (diff >= -1 && diff <= 1) {
                        dx = cw - (b->textW >> 1);
                        if (dx < 0) dx = 0;
                    }
                }
                if (DrawBlockAt(b, dx, y, color, 0, 0, TSCR_W, TSCR_H)) {
                    InterlockedIncrement(&g_thits[0]);
                    LogHitOnce(0, key, *ko, dx, y, font, color, h, b->px);
                    return 0;
                }
            }
        } else {
            InterlockedIncrement(&g_tmisses[0]);
            LogMissOnce(0, s);
        }
    }
    return g_origFeDrawText ? g_origFeDrawText(font, s, x, y, color) : 0;
}

static int __cdecl Hook_FeUiLabel(int font, const char* s, const RECT* rc, unsigned int color) {
    InterlockedIncrement(&g_tcalls[1]);
    if (g_textReady && g_dictLoaded && SafeStr(s) && SafeRect(rc, false)) {
        std::string key;
        const std::wstring* ko = LookupKo(s, &key);
        if (ko) {
            int h = FeFontHeight(font);
            int px = PxFromH(h);
            int rw = rc->right - rc->left;
            int rh = rc->bottom - rc->top;
            int usedPx = px;
            const KoBlock* b = GetBlockFit(*ko, px, rw > 0 ? rw : 0, true, h, &usedPx);
            if (b) {
                int x, y;
                if (usedPx > 16) {
                    // same integer arithmetic as the original FEL: left + (rw>>1) - (w>>1),
                    // top + ((rh - charH) >> 1) (arithmetic shift = floor, like its `sar`)
                    x = rc->left + (rw >> 1) - (b->textW >> 1);
                    y = rc->top + ((rh - b->h) >> 1);
                } else {
                    x = rc->left + ((rw - b->textW) / 2);
                    y = rc->top + ((rh - b->h) / 2);
                }
                if (DrawBlockAt(b, x, y, color, 0, 0, TSCR_W, TSCR_H)) {
                    InterlockedIncrement(&g_thits[1]);
                    LogHitOnce(1, key, *ko, x, y, font, color, h, usedPx);
                    return 0;
                }
            }
        } else {
            InterlockedIncrement(&g_tmisses[1]);
            LogMissOnce(1, s);
        }
    }
    return g_origFeUiLabel ? g_origFeUiLabel(font, s, rc, color) : 0;
}

static int __cdecl Hook_FeLabel6(int font, const char* s, const RECT* rc, int a4, int a5, unsigned int color) {
    InterlockedIncrement(&g_tcalls[2]);
    if (g_textReady && g_dictLoaded && SafeStr(s) && SafeRect(rc, false)) {
        std::string key;
        const std::wstring* ko = LookupKo(s, &key);
        if (ko) {
            int h = FeFontHeight(font);
            int px = PxFromH(h);
            int rw = rc->right - rc->left;
            int rh = rc->bottom - rc->top;
            int usedPx = px;
            const KoBlock* b = GetBlockFit(*ko, px, (rw > 0) ? rw : 0, a4 ? true : false, h, &usedPx);
            if (b) {
                int x = rc->left;
                if (usedPx > 16) {
                    if (a4 && rw > 0) x = rc->left + (rw >> 1) - (b->textW >> 1);
                } else if (a4 && rw > 0) x = rc->left + ((rw - b->textW) / 2);
                int y = rc->top;
                if (usedPx > 16) {
                    if (a5) y = rc->top + (rh >> 1) - (b->h >> 1);
                } else if (a5 && rh > 0) y = rc->top + ((rh - b->h) / 2);
                if (DrawBlockAt(b, x, y, color, 0, 0, TSCR_W, TSCR_H)) {
                    InterlockedIncrement(&g_thits[2]);
                    LogHitOnce(2, key, *ko, x, y, font, color, h, usedPx);
                    return 0;
                }
            }
        } else {
            InterlockedIncrement(&g_tmisses[2]);
            LogMissOnce(2, s);
        }
    }
    return g_origFeLabel6 ? g_origFeLabel6(font, s, rc, a4, a5, color) : 0;
}

static int __cdecl Hook_FeParagraph(int font, const char* s, const RECT* rc, unsigned int color, int a5, int a6, int start, int end) {
    InterlockedIncrement(&g_tcalls[3]);
    if (g_textReady && g_dictLoaded && SafeStr(s) && SafeRect(rc, true)) {
        std::string key;
        const std::wstring* ko = LookupKo(s, &key);
        if (ko) {
            int h = FeFontHeight(font);
            int px = PxFromH(h);
            int bold = (px > 16) ? 1 : 0;
            int maxW = (rc->right - rc->left) - h;
            if (maxW < 64) maxW = rc->right - rc->left;
            const KoBlock* b = GetBlock(*ko, px, bold, maxW, false, h);
            if (b && DrawBlockAt(b, rc->left, rc->top, color, rc->left, rc->top, rc->right, rc->bottom)) {
                InterlockedIncrement(&g_thits[3]);
                LogHitOnce(3, key, *ko, rc->left, rc->top, font, color, h, px);
                // 0x557B10 returns its line-break counter [esp+0x10] (0 for one line,
                // N-1 for N lines). Callers use it for pagination: e.g. 0x56AF5A does
                // `inc eax; cmp eax,0x11` and 0x577021 divides it by 10 for pages.
                int lines = (h > 0) ? (b->h / h) : 1;
                if (lines < 1) lines = 1;
                return lines - 1;
            }
        } else {
            InterlockedIncrement(&g_tmisses[3]);
            LogMissOnce(3, s);
        }
    }
    return g_origFeParagraph ? g_origFeParagraph(font, s, rc, color, a5, a6, start, end) : 0;
}

// ===========================================================================
// v7: IN-FLIGHT (FLT) KOREAN TEXT — inline hook on 0x00434FB0 DrawFlightString
//
// 0x00434FB0 (__cdecl, 1 arg: const char* s, 136 callers) walks the string, turns the
// colour codes (0xFE xx / bytes < 0x10) into the palette index [0x7CAB5A], does space
// word-wrap against the right bound [0x80DC50] and calls the char routine through
// [0x7C9DB0].  That pointer is chosen once in 0x4348C0 from the 3D hardware flag
// [0x77330C]:
//   [0x77330C] == 0 -> 0x4D2A40 (software 2D): writes 16-bpp RGB565 pixels directly
//                     into the flight framebuffer: base [0x6002BC] + y*pitch [0x80DC58]
//                     + x*2, rows [0x7D4B6C]; colour = palette table 0x8D9420[idx*2];
//                     cursor [0x910E00]/[0x910DFA]; clip rect [0x7C9DA0]..[0x80DC50],
//                     [0x917E54]..[0x9109C4].
//   [0x77330C] != 0 -> 0x4D2F10 (3D hardware): queues {color, x, y, width, char} into
//                     the 3D text queue 0x7CAB60 (flushed by 0x450960 -> 0x452440 D3D
//                     glyph quads); x/y = [0x8052B4]/[0x8052B6] offset + cursor; the
//                     glyphs come from the game's own 8-px bitmap font atlas.
// XWA's Video Options in this setup has "3D Hardware = Yes", so in flight the game takes
// the 3D queue path.  Korean glyphs cannot be made there safely, so v7 is diagnostic
// only on that path and the original English passes through.  On the software path the
// Korean block is blitted into the framebuffer exactly like the FE renderer does.
// ===========================================================================
#define VA_FLT_DRAWSTRING  0x00434FB0u
#define VA_FLT_CURSORX     0x00910E00u   // short: cursor X (word)
#define VA_FLT_CURSORY     0x00910DFAu   // short: cursor Y (word)
#define VA_FLT_COLIDX      0x007CAB5Au   // byte: palette index of the current text colour
#define VA_FLT_COLOR32     0x0091AB68u   // dword: same colour packed for the 3D queue
#define VA_FLT_LINEH       0x007B7002u   // byte: line height (8 in flight)
#define VA_FLT_FONTMODE    0x0080B614u   // byte: 0=16px 1=12px 2=10px
#define VA_FLT_GLYPHH      0x008052A8u   // word: glyph cell height
#define VA_FLT_HWFLAG      0x0077330Cu   // dword: 1 = 3D hardware queue path, 0 = software 2D path
#define VA_FLT_SWDRAWCHAR  0x007C9DB0u   // dword: current char routine pointer
#define VA_FLT_OFFX        0x008052B4u   // word: 3D text offset X (0x4349F0)
#define VA_FLT_OFFY        0x008052B6u   // word: 3D text offset Y
#define VA_FLT_BND_L       0x007C9DA0u   // word: text clip left
#define VA_FLT_BND_R       0x0080DC50u   // word: text clip right
#define VA_FLT_BND_T       0x00917E54u   // word: text clip top
#define VA_FLT_BND_B       0x009109C4u   // word: text clip bottom
#define VA_FLT_PAL565      0x008D9420u   // WORD[256] palette index -> RGB565
#define VA_FLT_PAL_ALT     0x006002A4u   // byte (compared against palette values >= 0x40)
#define VA_FLT_PAL_MAP     0x005B6800u   // byte[256] remap table for palette values >= 0x40
#define VA_FLT_SW_BASE     0x006002BCu   // dword: software flight framebuffer base (16 bpp)
#define VA_FLT_SW_PITCH    0x0080DC58u   // dword: bytes per row of that framebuffer
#define VA_FLT_SW_HEIGHT   0x007D4B6Cu   // dword: rows of that framebuffer
// v8: diagnostic-only addresses for the 3D hardware text path (read-only)
#define VA_FLT_FLUSHFN     0x00450940u   // text queue flush function (called from 6 render sites)
#define VA_FLT_CALLSITE    0x00450A47u   // call 0x452440 inside the flush (ddraw may patch it)
#define VA_FLT_GLYPHQUAD   0x00452440u   // game 3D glyph quad routine (x,y,fw,fh,char,color)
#define VA_FLT_CURMAP      0x007B4BF0u   // dword: current glyph map pointer
#define VA_FLT_MAP_MODE2   0x008D5960u   // 10-px glyph map (256 x 6 bytes: page, x, y, class)
#define VA_FLT_WMAX        0x007B33D0u   // byte: max char width, copied into every queue entry
#define VA_FLT_WIDTHTBL    0x00782814u   // dword: current per-char width table pointer
#define VA_FLT_DESCTABLE   0x005FD97Cu   // dword: XwaSpeciesTMInfo* [8] glyph page descriptors (13 B each)
#define VA_FLT_QWRITE      0x00782818u   // dword: text queue write index (0x1000 entries of 10 B)
#define VA_FLT_QREAD       0x0078281Cu   // dword: text queue read index

typedef void (__cdecl *FltDrawStringFn)(const char* s);
static FltDrawStringFn g_origFltDrawString = NULL;
static uint8_t g_trampFltDrawString[32];

static std::unordered_map<std::string, int> g_fltHitSeen;
static std::unordered_map<std::string, int> g_fltMissSeen;
static int g_fltMissLogged = 0;
static bool g_fltPathLogged = false;

static bool FltReadU8(uint32_t va, uint32_t* out) {
    const void* p = (const void*)(uintptr_t)va;
    if (IsBadReadPtr(p, 1)) return false;
    *out = (uint32_t)*(const uint8_t*)p;
    return true;
}
static bool FltReadU16(uint32_t va, uint32_t* out) {
    const void* p = (const void*)(uintptr_t)va;
    if (IsBadReadPtr(p, 2)) return false;
    *out = (uint32_t)*(const uint16_t*)p;
    return true;
}
static bool FltReadS16(uint32_t va, int* out) {
    const void* p = (const void*)(uintptr_t)va;
    if (IsBadReadPtr(p, 2)) return false;
    *out = (int)*(const int16_t*)p;
    return true;
}

// ===========================================================================
// v8: [FLT3D] one-shot diagnostics for the 3D hardware flight text path.
// Everything here only READS game/wrapper memory, with range checks, and logs
// one-shot [FLT3D] lines.  Nothing is drawn, no game function is called.
// ===========================================================================

// ============================================================================
// v9/v10: HW-3D (hw3d=1) in-game Korean - own glyph atlas on glyph page 1 + flush pre-pass
// ============================================================================
// Facts (v8 [FLT3D] log + emulation of the game's own 0x452440 with the decrypted .text):
//  * flush 0x450940 walks the text queue [0x78281C]..[0x782818] (10-byte entries:
//    dword color32, word x, word y, byte width, byte char) and calls
//    0x452440(x, y, lineH, lineH, char, color) for every entry.  width < 12 -> mode 2:
//    lineH = glyphH = 10, glyph map [0x7B4BF0] = 0x8D5960, width table 0x7D4E80.
//  * 0x452440 looks up map[char & 0xFF] = {byte page, word x, word y, byte class},
//    takes page descriptor [0x5FD97C] + page*13 (pData -> XwaTextureSurface, IsCached
//    at +0x88) and emits ONE textured TRIANGLE (emulator: 3 vertices, 1 D3D triangle;
//    nverts is 3, only the screen-clipped path uses 4).  With fw = fh = glyphH = 10:
//      class 1: (X-10,Y)(X+10,Y)(X+10,Y+20)  texels [x-10,x+10] x [y,y+20]
//      class 2: (X,Y-10)(X,Y+10)(X+20,Y+10)  texels [x,x+20] x [y-10,y+10]
//      class 0: (X,Y)(X+20,Y)(X,Y+20)        texels [x,x+20] x [y,y+20]   (game never
//               puts class 0 into its own map - only control chars 0..31 are 0)
//    In every case the 10x10 CHARACTER CELL [X,X+10] x [Y,Y+10] is one corner quadrant,
//    and it maps 1:1 onto the 10x10 texel cell [x,x+10] x [y,y+10] at the map entry's
//    (x, y): the game's own 10-px font keeps its glyph art in that cell and leaves the
//    rest of the triangle transparent (the 3-periodic class grid in the map is the
//    packing rule that keeps those empty triangle wings from hitting other glyphs).
//  * v9 used class 0 with 20x20 art (block [x,x+20] x [y,y+20] drawn at [X,X+20]x[Y,Y+20]):
//    only the upper-left triangle of a double-size block reached the screen -> Hangul was
//    torn along the TL-TR-BL diagonal (the diagonal edge visible on the screenshot),
//    twice as tall as a line (20 px vs lineH 10) and overlapped the text around it.
//  * v10 fix: 10x10 crisp 1-bit glyph art per syllable (Malgun Gothic -10 px, AA measured,
//    ink centred, threshold KR_INK_THR=80) written into the 10x10 cell [x,x+10]x[y,y+10]
//    and map entries with class 1: the game draws the triangle (X-10,Y)(X+10,Y)(X+10,Y+20)
//    whose visible 10x10 cell [X,X+10]x[Y,Y+10] is the glyph 1:1 - the exact same cell the
//    game's own English 10-px flight font uses (no size change, no clipping, no overlap).
//  * IsCached == 0 means the ddraw wrapper has not turned that page into a D3D11
//    texture yet: the first 0x452440 call for the page caches it from the surface
//    pixels, so what we bake into the surface before that call shows up on screen.
//
// v9/v10 therefore:
//  1. bakes every distinct Hangul syllable of xwa_korean_flt_dict.tsv (<= 128) as 10x10
//     RGBA4444 art (white RGB 0x0FFF, alpha 0x F) into page 1 (256x256, isCached==0, the
//     10-px font mode uses pages 5..7 so page 1 is free) with Lock(vtbl+0x64)/Unlock
//     (vtbl+0x80), the same calls the game's own glyph page builder 0x451740 uses.  The
//     whole page is zeroed first so the class-1 triangles' empty wings stay transparent.
//     Cells sit on a 20-texel grid: x = 10 + col*20 (10..230), y = row*20 (0..220) ->
//     every class-1 block [x-10,x+10] x [y,y+20] is inside 0..240 and never touches the
//     neighbouring cell (12 x 12 = 144 cells >= 81 syllables).
//  2. builds our own 256-entry glyph map: map[0x80+i] = {page 1, x, y, class 1} and
//     writes the advance of those codes into the mode-2 width table 0x7D4E80 (= 10 px,
//     KR_ADVANCE - the game's cursor advance is (widthTbl*entryWidth + glyphH/2)/glyphH
//     and 0x4E6F20 word width uses the same formula);
//  3. Hook_FltDrawString: on a FLT dictionary hit in the HW-3D path, the game's own
//     0x434FB0 is called with a byte string where each Hangul syllable is replaced by
//     its atlas code 0x80+i (colour handling / word wrap stay the game's own), and the
//     queue entries that call produced are marked with width byte 0xFF;
//  4. FlushKrPrepass (called from the 0x450940 flush hook before the original flush):
//     for every marker it sets mode-2 state, swaps [0x7B4BF0] to our map and calls
//     0x452440(x, y, 10, 10, code, color) directly; the marker then becomes a blank
//     space entry so the original flush draws nothing at that cell.  ASCII entries
//     (spaces, punctuation) simply lose the marker and are drawn normally.
//  5. anything unexpected (page already cached, Lock fails, no descriptor, enable_flt=0,
//     page cached before bake...) -> log [FLT3D_KR] ... and keep 100% English output.
#define VA_FLT_GLYPHQUAD_FN   0x00452440u   // void __cdecl (int x, int y, int fw, int fh, int ch, uint32_t color)
#define VA_FLT_QUEUE_BASE     0x007CAB60u   // 0x1001 x 10-byte entries
#define VA_FLT_WTBL_MODE2     0x007D4E80u   // 256-byte advance table of the 10-px font mode
#define KR_ATLAS_PAGE         1
#define KR_BLOCK              10            // glyph cell 10x10 px == the game's own 10-px flight font cell
#define KR_PITCH_X            20            // class-1 block is 20 texels wide: [x-10,x+10]
#define KR_PITCH_Y            20            // class-1 block is 20 texels tall: [y,y+20]
#define KR_X0                 10            // first cell x so the block starts at x-10 = 0
#define KR_COLS               12            // x = 10 + col*20 -> 10..230 (block ends 240 <= 256)
#define KR_ROWS               12            // y = row*20 -> 0..220 (block ends 240 <= 256)
#define KR_ADVANCE            10            // mode-2 width table value for our codes (= px per syllable)
#define KR_INK_THR            80            // GDI gray >= this -> ink (1-bit glyph, like the game font)
#define KR_MAX_SYL            128           // byte codes 0x80..0xFF
#define KR_CODE_BASE          0x80

// (globals g_krMap / g_krSylList / g_krSylIdx / g_krState / g_krDrawn / g_krMarks / g_krBusy / g_krAdvance / g_krFirstDrawLogged are declared near g_flushCalls above)

typedef void (__cdecl *GlyphQuadFn)(int x, int y, int fw, int fh, int ch, uint32_t color);
typedef HRESULT (__stdcall *DdsLockFn)(void* self, void* pRect, void* pDesc, DWORD flags, void* hEvent);
typedef HRESULT (__stdcall *DdsUnlockFn)(void* self, void* pRect);

static void BuildKrSyllables() {
    g_krSylList.clear();
    g_krSylIdx.clear();
    for (std::unordered_map<std::string, std::wstring>::iterator it = g_fltDict.begin(); it != g_fltDict.end(); ++it) {
        const std::wstring& w = it->second;
        for (size_t i = 0; i < w.size(); ++i) {
            wchar_t c = w[i];
            if (c >= 0xAC00 && c <= 0xD7A3 && g_krSylIdx.find(c) == g_krSylIdx.end()) {
                if ((int)g_krSylList.size() >= KR_MAX_SYL) continue;
                g_krSylIdx[c] = (int)g_krSylList.size();
                g_krSylList.push_back(c);
            }
        }
    }
    g_krState = 0;
    g_krFirstDrawLogged = false;
    int n = (int)g_krSylList.size();
    if (n > 0) TLog("[FLT3D_KR] FLT syllables=%d (atlas codes 0x%02X..0x%02X)", n, KR_CODE_BASE, KR_CODE_BASE + n - 1);
    else TLog("[FLT3D_KR] FLT syllables=0");
}

static uint32_t KrQNext(uint32_t i) { ++i; if (i > 0x1000u) i = 0; return i; }

static int KrPageCached() {
    uint32_t table = 0;
    if (!ReadDword(VA_FLT_DESCTABLE, &table) || table < 0x10000u) return -1;
    if (IsBadReadPtr((const void*)(uintptr_t)table, 8 * 13)) return -1;
    const uint8_t* info = (const uint8_t*)(uintptr_t)(table + KR_ATLAS_PAGE * 13);
    uint32_t pData = *(const uint32_t*)info;
    if (pData < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)pData, 0x90)) return -1;
    return (int)*(const uint8_t*)((const uint8_t*)(uintptr_t)pData + 0x88);
}

// 10x10 alpha art for one syllable (GDI, white on black, grayscale AA then threshold).
// The glyph is drawn into a 32x32 scratch DIB at the cell's em size (Malgun Gothic
// -KR_BLOCK, FW_NORMAL), the real ink box is measured, centred in the 10x10 cell and
// thresholded to a crisp 1-bit mask (KR_INK_THR) - the same kind of pixel letter as the
// game's own 10-px flight font.  If the ink is wider/taller than the cell it is box-
// sampled down into the cell instead of being clipped.
#define KR_SCRATCH   32
static bool KrRenderGlyph(wchar_t ch, uint8_t* alpha) {
    ZeroMemory(alpha, KR_BLOCK * KR_BLOCK);
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return false;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = KR_SCRATCH;
    bi.bmiHeader.biHeight = -KR_SCRATCH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP hb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!hb || !bits) { DeleteDC(dc); return false; }
    HGDIOBJ oldB = SelectObject(dc, hb);
    HFONT hf = CreateFontW(-KR_BLOCK, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Malgun Gothic");
    HGDIOBJ oldF = SelectObject(dc, hf);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    ZeroMemory(bits, KR_SCRATCH * KR_SCRATCH * 4);
    TextOutW(dc, 8, 8, &ch, 1);
    GdiFlush();
    const uint8_t* px = (const uint8_t*)bits;
    uint8_t gray[KR_SCRATCH * KR_SCRATCH];
    int minx = KR_SCRATCH, maxx = -1, miny = KR_SCRATCH, maxy = -1;
    for (int y = 0; y < KR_SCRATCH; ++y) {
        for (int x = 0; x < KR_SCRATCH; ++x) {
            const uint8_t* p = px + (y * KR_SCRATCH + x) * 4;
            unsigned b = p[0], g = p[1], r = p[2];
            unsigned v = r > g ? r : g; if (b > v) v = b;
            gray[y * KR_SCRATCH + x] = (uint8_t)v;
            if (v >= 24) {
                if (x < minx) minx = x; if (x > maxx) maxx = x;
                if (y < miny) miny = y; if (y > maxy) maxy = y;
            }
        }
    }
    SelectObject(dc, oldF);
    SelectObject(dc, oldB);
    DeleteObject(hf);
    DeleteObject(hb);
    DeleteDC(dc);
    if (maxx < minx || maxy < miny) return false;
    int iw = maxx - minx + 1, ih = maxy - miny + 1;
    if (iw > KR_BLOCK || ih > KR_BLOCK) {
        // ink larger than the cell: box-sample the ink box into the 10x10 cell
        for (int y = 0; y < KR_BLOCK; ++y) {
            int sy = miny + ((y * 2 + 1) * ih) / (KR_BLOCK * 2);
            if (sy > maxy) sy = maxy;
            for (int x = 0; x < KR_BLOCK; ++x) {
                int sx = minx + ((x * 2 + 1) * iw) / (KR_BLOCK * 2);
                if (sx > maxx) sx = maxx;
                alpha[y * KR_BLOCK + x] = gray[sy * KR_SCRATCH + sx] >= KR_INK_THR ? 255 : 0;
            }
        }
        return true;
    }
    int dx = (KR_BLOCK - iw) / 2 - minx;   // scratch x + dx -> cell x
    int dy = (KR_BLOCK - ih) / 2 - miny;   // scratch y + dy -> cell y
    for (int y = 0; y < ih; ++y) {
        for (int x = 0; x < iw; ++x) {
            int cx = minx + x + dx, cy = miny + y + dy;
            if (cx < 0 || cx >= KR_BLOCK || cy < 0 || cy >= KR_BLOCK) continue;
            if (gray[(miny + y) * KR_SCRATCH + (minx + x)] >= KR_INK_THR) alpha[cy * KR_BLOCK + cx] = 255;
        }
    }
    return true;
}

// Our codes advance by exactly one 10-px cell (KR_ADVANCE).  The game's cursor advance is
// (widthTbl[char]*[0x7B33D0] + glyphH/2)/glyphH and entryWidth [0x7B33D0] = glyphH = 10
// in font mode 2, so widthTbl = 10 gives a 10 px step; 0x4E6F20 (word width / wrap) uses
// the same formula, so wrapping and centring stay consistent.
static void KrApplyWidths() {
    int n = (int)g_krSylList.size();
    if (n > KR_MAX_SYL) n = KR_MAX_SYL;
    int adv = KR_ADVANCE;
    g_krAdvance = adv;
    if (n > 0 && !IsBadReadPtr((const void*)(uintptr_t)VA_FLT_WTBL_MODE2, 256)) {
        uint8_t* wt = (uint8_t*)(uintptr_t)VA_FLT_WTBL_MODE2;
        for (int i = 0; i < n; ++i) wt[KR_CODE_BASE + i] = (uint8_t)adv;
    }
}

static void EnsureKrBaked() {
    if (g_krState != 0) return;
    if (InterlockedCompareExchange(&g_krBusy, 1, 0) != 0) return;
    g_krState = 2;   // pessimistic until the bake completes
    int n = (int)g_krSylList.size();
    if (n <= 0 || n > KR_MAX_SYL) {
        TLog("[FLT3D_KR] no atlas syllables (%d) -> English passthrough", n);
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    uint32_t table = 0;
    if (!ReadDword(VA_FLT_DESCTABLE, &table) || table < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)table, 8 * 13)) {
        TLog("[FLT3D_KR] descriptor table [0x5FD97C] unreadable -> English passthrough");
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    const uint8_t* info = (const uint8_t*)(uintptr_t)(table + KR_ATLAS_PAGE * 13);
    uint32_t pData = *(const uint32_t*)info;
    uint32_t w = *(const uint16_t*)(info + 4), h = *(const uint16_t*)(info + 6);
    if (pData < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)pData, 0xA0)) {
        TLog("[FLT3D_KR] page%d pData unreadable -> English passthrough", KR_ATLAS_PAGE);
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    const uint8_t* p = (const uint8_t*)(uintptr_t)pData;
    uint32_t surf = *(const uint32_t*)(p + 0x04);
    uint32_t isc  = *(const uint8_t*)(p + 0x88);
    TLog("[FLT3D_KR] target page%d w=%u h=%u surf=0x%08X isCached=%u", KR_ATLAS_PAGE, w, h, surf, isc);
    if (isc != 0) {
        TLog("[FLT3D_KR] page%d already cached by ddraw -> cannot inject (English passthrough)", KR_ATLAS_PAGE);
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    if (w != 256 || h != 256 || surf < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)surf, 0x40)) {
        TLog("[FLT3D_KR] page%d unexpected size/surface -> English passthrough", KR_ATLAS_PAGE);
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    uint32_t vtbl = *(const uint32_t*)(uintptr_t)surf;
    if (vtbl < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)vtbl, 0x90)) {
        TLog("[FLT3D_KR] surface vtable unreadable -> English passthrough");
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    DdsLockFn pLock = *(DdsLockFn*)(uintptr_t)(vtbl + 0x64);
    DdsUnlockFn pUnlock = *(DdsUnlockFn*)(uintptr_t)(vtbl + 0x80);
    if (!pLock || !pUnlock) {
        TLog("[FLT3D_KR] no Lock/Unlock in surface vtable -> English passthrough");
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    uint8_t dds[108];
    ZeroMemory(dds, sizeof(dds));
    *(uint32_t*)(dds + 0) = 108;
    HRESULT hr = pLock((void*)(uintptr_t)surf, NULL, dds, 0x801, NULL);
    if (hr != 0) {
        TLog("[FLT3D_KR] Lock(page%d) failed hr=0x%08lX -> English passthrough", KR_ATLAS_PAGE, (unsigned long)hr);
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    uint32_t lp = *(const uint32_t*)(dds + 0x24);
    int32_t pitch = *(const int32_t*)(dds + 0x10);
    uint32_t dw = *(const uint32_t*)(dds + 0x0C), dh = *(const uint32_t*)(dds + 0x08);
    TLog("[FLT3D_KR] Lock ok lpSurface=0x%08X pitch=%d w=%u h=%u", lp, pitch, dw, dh);
    if (lp < 0x10000u || pitch < 512 || pitch > 4096 || !IsRangeWritable((const void*)(uintptr_t)lp, (size_t)pitch * 256)) {
        pUnlock((void*)(uintptr_t)surf, NULL);
        TLog("[FLT3D_KR] locked surface not writable -> English passthrough");
        InterlockedExchange(&g_krBusy, 0);
        return;
    }
    uint8_t alpha[KR_BLOCK * KR_BLOCK];
    int ok = 0;
    ZeroMemory(g_krMap, sizeof(g_krMap));
    // Page 1 is not used by the 10-px font mode (its map uses pages 5..7), so wipe the whole
    // page first: the class-1 quad block [x-10,x+10] x [y,y+20] around each 10x10 cell is
    // drawn too and must be transparent outside the glyph cell.
    memset((void*)(uintptr_t)lp, 0, (size_t)pitch * 256u);
    for (int i = 0; i < n; ++i) {
        int col = i % KR_COLS, row = i / KR_COLS;
        if (row >= KR_ROWS) break;
        int bx = KR_X0 + col * KR_PITCH_X, by = row * KR_PITCH_Y;
        if (!KrRenderGlyph(g_krSylList[i], alpha)) continue;
        for (int ry = 0; ry < KR_BLOCK; ++ry) {
            uint16_t* rowp = (uint16_t*)(uintptr_t)(lp + (uint32_t)(by + ry) * (uint32_t)pitch + (uint32_t)bx * 2u);
            const uint8_t* ar = alpha + ry * KR_BLOCK;
            for (int rx = 0; rx < KR_BLOCK; ++rx) {
                // RGBA4444: white RGB (0x0FFF) + alpha 0xF for ink, 0x0000 for empty
                rowp[rx] = (ar[rx] >= 128) ? (uint16_t)0xF0FFu : (uint16_t)0x0000u;
            }
        }
        uint8_t* e = &g_krMap[(KR_CODE_BASE + i) * 6];
        e[0] = (uint8_t)KR_ATLAS_PAGE;
        *(uint16_t*)(e + 1) = (uint16_t)bx;
        *(uint16_t*)(e + 3) = (uint16_t)by;
        e[5] = 1;   // class 1: 0x452440 draws triangle (X-10,Y)(X+10,Y)(X+10,Y+20) sampling
                    // texels [x-10,x+10] x [y,y+20]; the 10x10 cell [X,X+10]x[Y,Y+10] maps
                    // 1:1 onto our glyph texels [x,x+10] x [y,y+10] (same cell as the game's
                    // own 10-px font; class 0 was v9's diagonal-tear bug)
        ++ok;
    }
    hr = pUnlock((void*)(uintptr_t)surf, NULL);
    TLog("[FLT3D_KR] baked %d/%d glyphs on page%d (%dx%d cells, %d cols, 20-texel grid, class1, advance=%d) Unlock hr=0x%08lX isCached=%u",
         ok, n, KR_ATLAS_PAGE, KR_BLOCK, KR_BLOCK, KR_COLS, KR_ADVANCE, (unsigned long)hr, *(const uint8_t*)(p + 0x88));
    uint32_t wSP = 0, wA = 0, wM = 0, wW = 0, wI = 0, w0 = 0;
    FltReadU8(VA_FLT_WTBL_MODE2 + (uint32_t)' ', &wSP);
    FltReadU8(VA_FLT_WTBL_MODE2 + (uint32_t)'A', &wA);
    FltReadU8(VA_FLT_WTBL_MODE2 + (uint32_t)'M', &wM);
    FltReadU8(VA_FLT_WTBL_MODE2 + (uint32_t)'W', &wW);
    FltReadU8(VA_FLT_WTBL_MODE2 + (uint32_t)'I', &wI);
    FltReadU8(VA_FLT_WTBL_MODE2 + (uint32_t)'0', &w0);
    KrApplyWidths();
    TLog("[FLT3D_KR] mode2 widthTbl: ' '=%u A=%u M=%u W=%u I=%u 0=%u -> korean advance=%d (fixed KR_ADVANCE)", wSP, wA, wM, wW, wI, w0, g_krAdvance);
    if (ok > 0) g_krState = 1;
    InterlockedExchange(&g_krBusy, 0);
}

// Hangul syllable -> atlas code 0x80+i; plain ASCII stays; anything else fails the line.
static bool KrMakeByteString(const std::wstring& ko, std::string* out) {
    out->clear();
    if (ko.empty() || ko.size() > 400) return false;
    for (size_t i = 0; i < ko.size(); ++i) {
        wchar_t c = ko[i];
        if (c >= 0xAC00 && c <= 0xD7A3) {
            std::unordered_map<wchar_t, int>::iterator it = g_krSylIdx.find(c);
            if (it == g_krSylIdx.end()) return false;
            int code = KR_CODE_BASE + it->second;
            if (code > 0xFF) return false;
            out->push_back((char)code);
        } else if (c == L'\n' || c == L'$') {
            out->push_back('\n');
        } else if (c > 0 && c < 0x80) {
            out->push_back((char)c);
        } else {
            return false;
        }
    }
    return !out->empty();
}

// Called from the 0x450940 flush hook (Hook_Flush) right before the original flush:
// draws every marked Hangul queue entry through the game's own 0x452440 with our map.
static void __cdecl FlushKrPrepass(void) {
    if (g_enableFlt == 0 || !g_fltDictLoaded) return;
    uint32_t hw = 1;
    if (!ReadDword(VA_FLT_HWFLAG, &hw) || hw == 0) return;
    if (g_krState == 0) EnsureKrBaked();
    if (g_krState != 1) return;
    uint32_t qW = 0, qR = 0;
    if (!ReadDword(VA_FLT_QWRITE, &qW) || !ReadDword(VA_FLT_QREAD, &qR)) return;
    if (qW > 0x1000u || qR > 0x1000u || qW == qR) return;
    const uint8_t* qb = (const uint8_t*)(uintptr_t)VA_FLT_QUEUE_BASE;
    if (IsBadReadPtr(qb, 0x1001 * 10)) return;
    bool any = false;
    for (uint32_t i = qR; i != qW; ) {
        if (qb[i * 10 + 8] == 0xFF) { any = true; break; }
        i = KrQNext(i);
    }
    if (!any) return;
    if (InterlockedCompareExchange(&g_krBusy, 1, 0) != 0) return;

    // mode 2 state exactly as the original flush sets it for an entry with width < 12
    *(uint8_t*)(uintptr_t)VA_FLT_FONTMODE = 2;
    *(uint8_t*)(uintptr_t)VA_FLT_LINEH = 10;
    *(uint16_t*)(uintptr_t)VA_FLT_GLYPHH = 10;
    *(uint32_t*)(uintptr_t)VA_FLT_WIDTHTBL = VA_FLT_WTBL_MODE2;
    KrApplyWidths();

    uint32_t savedMap = *(const uint32_t*)(uintptr_t)VA_FLT_CURMAP;
    *(uint32_t*)(uintptr_t)VA_FLT_CURMAP = (uint32_t)(uintptr_t)g_krMap;
    GlyphQuadFn gq = (GlyphQuadFn)(uintptr_t)VA_FLT_GLYPHQUAD_FN;
    int n = (int)g_krSylList.size();
    int localDrawn = 0;
    for (uint32_t i = qR; i != qW; ) {
        uint8_t* e = (uint8_t*)(uintptr_t)(VA_FLT_QUEUE_BASE + (uintptr_t)i * 10u);
        if (e[8] == 0xFF) {
            unsigned ch = e[9];
            if ((int)ch >= KR_CODE_BASE && (int)ch < KR_CODE_BASE + n) {
                int x = *(uint16_t*)(e + 4), y = *(uint16_t*)(e + 6);
                uint32_t color = *(uint32_t*)e;
                gq(x, y, 10, 10, (int)ch, color);
                ++localDrawn;
                e[9] = 0x20;   // the original flush then draws a blank space instead of the ASCII glyph
            }
            e[8] = 10;         // back to the normal mode-2 width byte
        }
        i = KrQNext(i);
    }
    *(uint32_t*)(uintptr_t)VA_FLT_CURMAP = savedMap;
    if (localDrawn > 0) {
        InterlockedExchangeAdd(&g_krDrawn, (LONG)localDrawn);
        InterlockedExchangeAdd(&g_krMarks, (LONG)localDrawn);
        if (!g_krFirstDrawLogged) {
            g_krFirstDrawLogged = true;
            TLog("[FLT3D_KR] first 0x452440 Korean draw: glyphs=%d (page%d isCached now=%d)", localDrawn, KR_ATLAS_PAGE, KrPageCached());
        }
    }
    InterlockedExchange(&g_krBusy, 0);
}

static bool g_flt3dDiagDone = false;
typedef void (__cdecl *FlushTrampFn)(void);
static FlushTrampFn g_origFlush = NULL;
static uint8_t g_trampFlush[32];

static void AprModRange(const char* modName, uint32_t* lo, uint32_t* hi) {
    *lo = 0; *hi = 0;
    HMODULE h = GetModuleHandleA(modName);
    if (!h) return;
    const uint8_t* b = (const uint8_t*)h;
    if (IsBadReadPtr(b, 0x40)) return;
    uint32_t lfanew = *(const uint32_t*)(b + 0x3C);
    if (lfanew < 0x40 || lfanew > 0x1000) return;
    if (IsBadReadPtr(b + lfanew, 0x60)) return;
    uint32_t size = *(const uint32_t*)(b + lfanew + 0x50);
    if (size < 0x1000 || size > 0x2000000u) return;
    *lo = (uint32_t)(uintptr_t)b;
    *hi = *lo + size;
}

static void HexBytes(const uint8_t* p, int n, char* out) {
    static const char* hx = "0123456789ABCDEF";
    for (int i = 0; i < n; ++i) {
        out[i * 2] = hx[(p[i] >> 4) & 0xF];
        out[i * 2 + 1] = hx[p[i] & 0xF];
    }
    out[n * 2] = 0;
}

static void Flt3dDiagnoseOnce() {
    if (g_flt3dDiagDone) return;
    g_flt3dDiagDone = true;

    uint32_t ddLo = 0, ddHi = 0;
    AprModRange("ddraw.dll", &ddLo, &ddHi);
    TLog("[FLT3D] ddraw.dll module=0x%08X..0x%08X size=0x%X", ddLo, ddHi, ddHi - ddLo);

    // 1) the per-glyph call inside the queue flush (0x450A47): original call 0x452440,
    //    or the xwa_ddraw_d3d11 RenderCharHook patch.
    const uint8_t* site = (const uint8_t*)(uintptr_t)VA_FLT_CALLSITE;
    if (IsBadReadPtr(site, 16)) {
        TLog("[FLT3D] site 0x00450A47 unreadable");
    } else {
        char hx[40];
        HexBytes(site, 16, hx);
        uint8_t op = site[0];
        if (op == 0xE8 || op == 0xE9) {
            int32_t rel = *(const int32_t*)(site + 1);
            uint32_t tgt = (uint32_t)(uintptr_t)(site + 5) + (uint32_t)rel;
            int inDd = (ddLo != 0 && tgt >= ddLo && tgt < ddHi) ? 1 : 0;
            TLog("[FLT3D] site 0x00450A47: %s -> 0x%08X (orig glyph quad 0x%08X patched=%d in_ddraw=%d ddraw_off=0x%X) bytes=%s",
                 op == 0xE8 ? "call" : "jmp", tgt, VA_FLT_GLYPHQUAD, (tgt != VA_FLT_GLYPHQUAD) ? 1 : 0,
                 inDd, inDd ? (tgt - ddLo) : 0u, hx);
        } else {
            TLog("[FLT3D] site 0x00450A47: opcode 0x%02X (not a call/jmp) bytes=%s", (unsigned)op, hx);
        }
    }

    // 2) flight text globals as they are on the first FLT call
    uint32_t wmax = 0, curmap = 0, wtbl = 0, qw = 0, qr = 0, gh = 0, lh = 0, fm = 0;
    FltReadU8(VA_FLT_WMAX, &wmax);
    FltReadU8(VA_FLT_LINEH, &lh);
    FltReadU8(VA_FLT_FONTMODE, &fm);
    FltReadU16(VA_FLT_GLYPHH, &gh);
    ReadDword(VA_FLT_CURMAP, &curmap);
    ReadDword(VA_FLT_WIDTHTBL, &wtbl);
    ReadDword(VA_FLT_QWRITE, &qw);
    ReadDword(VA_FLT_QREAD, &qr);
    TLog("[FLT3D] globals: entryWidth[0x7B33D0]=%u curMap[0x7B4BF0]=0x%08X widthTbl[0x782814]=0x%08X glyphH=%u lineH=%u fontMode=%u qWrite=%u qRead=%u",
         wmax, curmap, wtbl, gh, lh, fm, qw, qr);

    // 3) the 10-px glyph map 0x8D5960 layout: pages used, x/y extents, class histogram
    {
        int pc[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        int cc[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        int minX = 9999, maxX = -1, minY = 9999, maxY = -1, empty = 0;
        const uint8_t* m = (const uint8_t*)(uintptr_t)VA_FLT_MAP_MODE2;
        if (IsBadReadPtr(m, 256 * 6)) {
            TLog("[FLT3D] map 0x8D5960 unreadable");
        } else {
            for (int c = 0; c < 256; ++c) {
                const uint8_t* e = m + c * 6;
                uint16_t x = *(const uint16_t*)(e + 1), y = *(const uint16_t*)(e + 3);
                pc[e[0] & 7]++;
                cc[e[5] & 7]++;
                if (e[0] == 0 && x == 0 && y == 0) { ++empty; continue; }
                if ((int)x < minX) minX = x;
                if ((int)x > maxX) maxX = x;
                if ((int)y < minY) minY = y;
                if ((int)y > maxY) maxY = y;
            }
            TLog("[FLT3D] map 0x8D5960: pages p0=%d p1=%d p2=%d p3=%d p4=%d p5=%d p6=%d p7=%d | class c0=%d c1=%d c2=%d c3=%d | x=%d..%d y=%d..%d | blank=%d",
                 pc[0], pc[1], pc[2], pc[3], pc[4], pc[5], pc[6], pc[7],
                 cc[0], cc[1], cc[2], cc[3], minX, maxX, minY, maxY, empty);
        }
    }

    // 4) the 8 glyph page descriptors (XwaSpeciesTMInfo, 13 bytes: pData,w,h,color,mip)
    uint32_t tbl = 0;
    if (!ReadDword(VA_FLT_DESCTABLE, &tbl) || tbl < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)tbl, 8 * 13)) {
        TLog("[FLT3D] descriptor table [0x5FD97C]=0x%08X unreadable", tbl);
        return;
    }
    TLog("[FLT3D] descriptor table [0x5FD97C]=0x%08X (8 x 13 bytes)", tbl);
    for (int i = 0; i < 8; ++i) {
        const uint8_t* info = (const uint8_t*)(uintptr_t)tbl + i * 13;
        uint32_t pData = *(const uint32_t*)info;
        uint32_t w = *(const uint16_t*)(info + 4), h = *(const uint16_t*)(info + 6);
        if (pData < 0x10000u || IsBadReadPtr((const void*)(uintptr_t)pData, 0xB0)) {
            TLog("[FLT3D] page%d info=0x%08X w=%u h=%u pData=0x%08X unreadable", i, (uint32_t)(uintptr_t)info, w, h, pData);
            continue;
        }
        const uint8_t* p = (const uint8_t*)(uintptr_t)pData;
        uint32_t surf    = *(const uint32_t*)(p + 0x04);   // lpDDSurface (source)
        uint32_t srcD3D  = *(const uint32_t*)(p + 0x08);   // lpD3DTexture (source)
        uint32_t d3d     = *(const uint32_t*)(p + 0x10);   // D3dTexture.lpD3DTexture (cached copy)
        uint32_t dsurf   = *(const uint32_t*)(p + 0x14);   // D3dTexture.lpDDSurface
        uint32_t handle  = *(const uint32_t*)(p + 0x84);   // D3dTexture.D3DTextureHandle
        uint32_t isc     = *(const uint8_t*)(p + 0x88);    // D3dTexture.IsCached
        uint32_t dsize   = *(const uint32_t*)(p + 0x94);   // D3dTexture.DataSize
        uint32_t stamp   = *(const uint32_t*)(p + 0x98);   // D3dTexture cache stamp
        uint32_t mA4     = *(const uint8_t*)(p + 0xA4);
        uint32_t mipLvl  = *(const uint32_t*)(p + 0xA8);
        uint32_t vt = 0; int vtInDd = -1;
        if (surf >= 0x10000u && !IsBadReadPtr((const void*)(uintptr_t)surf, 4)) {
            vt = *(const uint32_t*)(uintptr_t)surf;
            vtInDd = (ddLo != 0 && vt >= ddLo && vt < ddHi) ? 1 : 0;
        }
        TLog("[FLT3D] page%d info=0x%08X w=%u h=%u pData=0x%08X surf=0x%08X vtbl=0x%08X(in_ddraw=%d) srcD3D=0x%08X d3d=0x%08X dsurf=0x%08X handle=0x%08X isCached=%u size=0x%X stamp=%u mA4=%u mip=%u",
             i, (uint32_t)(uintptr_t)info, w, h, pData, surf, vt, vtInDd, srcD3D, d3d, dsurf, handle, isc, dsize, stamp, mA4, mipLvl);
        const uint8_t* dd = p + 0x18;   // DDSURFACEDESC (108 bytes)
        uint32_t ddsSize  = *(const uint32_t*)(dd + 0x00);
        uint32_t ddsFlags = *(const uint32_t*)(dd + 0x04);
        uint32_t ddsH     = *(const uint32_t*)(dd + 0x08);
        uint32_t ddsW     = *(const uint32_t*)(dd + 0x0C);
        uint32_t ddsPitch = *(const uint32_t*)(dd + 0x10);
        uint32_t bpp      = *(const uint32_t*)(dd + 0x54);
        uint32_t mR       = *(const uint32_t*)(dd + 0x58);
        uint32_t mG       = *(const uint32_t*)(dd + 0x5C);
        uint32_t mB       = *(const uint32_t*)(dd + 0x60);
        uint32_t mA       = *(const uint32_t*)(dd + 0x64);
        TLog("[FLT3D] page%d desc: dwSize=%u flags=0x%X %ux%u pitch=%u bpp=%u masks R=%08X G=%08X B=%08X A=%08X",
             i, ddsSize, ddsFlags, ddsW, ddsH, ddsPitch, bpp, mR, mG, mB, mA);
    }
}

// v8: counter-only hook on the text queue flush 0x00450940 (steals 5 bytes: mov eax,[0x77330c]).
// The naked hook saves all registers, calls a plain cdecl helper, restores and jumps into the
// trampoline (stolen instruction + jmp 0x00450945).  The flush itself is unchanged.
static void __cdecl FlushTick(void) {
    FlushKrPrepass();   // v9: draw marked Hangul queue entries through 0x452440 (own map)
    LONG n = InterlockedIncrement(&g_flushCalls);
    if (n == 1) {
        uint32_t qw = 0, qr = 0, lh = 0, md = 0;
        ReadDword(VA_FLT_QWRITE, &qw);
        ReadDword(VA_FLT_QREAD, &qr);
        FltReadU8(VA_FLT_LINEH, &lh);
        FltReadU8(VA_FLT_FONTMODE, &md);
        TLog("[FLT3D] queue flush 0x00450940 first call: qWrite=%u qRead=%u lineH=%u fontMode=%u", qw, qr, lh, md);
    }
}

__declspec(naked) void Hook_Flush() {
    __asm pushad
    __asm call FlushTick
    __asm popad
    __asm jmp g_origFlush
}

// one line: the real surface / format / coordinates the game uses for flight text
static void FltLogPathOnce() {
    if (g_fltPathLogged) return;
    g_fltPathLogged = true;
    uint32_t hw = 0xFFFFFFFFu, drawchar = 0, base = 0, pitch = 0, height = 0;
    ReadDword(VA_FLT_HWFLAG, &hw);
    ReadDword(VA_FLT_SWDRAWCHAR, &drawchar);
    ReadDword(VA_FLT_SW_BASE, &base);
    ReadDword(VA_FLT_SW_PITCH, &pitch);
    ReadDword(VA_FLT_SW_HEIGHT, &height);
    uint32_t lineH = 0, mode = 0, gh = 0, offx = 0, offy = 0, pal = 0;
    FltReadU8(VA_FLT_LINEH, &lineH);
    FltReadU8(VA_FLT_FONTMODE, &mode);
    FltReadU16(VA_FLT_GLYPHH, &gh);
    FltReadU16(VA_FLT_OFFX, &offx);
    FltReadU16(VA_FLT_OFFY, &offy);
    FltReadU8(VA_FLT_COLIDX, &pal);
    int cx = 0, cy = 0, bl = 0, br = 0, bt = 0, bb = 0;
    FltReadS16(VA_FLT_CURSORX, &cx);
    FltReadS16(VA_FLT_CURSORY, &cy);
    FltReadS16(VA_FLT_BND_L, &bl);
    FltReadS16(VA_FLT_BND_R, &br);
    FltReadS16(VA_FLT_BND_T, &bt);
    FltReadS16(VA_FLT_BND_B, &bb);
    TLog("[FLT_PATH] hw3d=%u ([0x0077330C]) drawchar=[0x007C9DB0]=0x%08X lineH=%u fontMode=%u glyphH=%u offX=%u offY=%u pal=%u | sw-fb base=0x%08X pitch=%u height=%u | cursor=%d,%d bnd=%d,%d,%d,%d | path=%s",
         hw, drawchar, lineH, mode, gh, offx, offy, pal, base, pitch, height, cx, cy, bl, br, bt, bb,
         (hw == 0) ? "SW-16bpp-framebuffer (Korean blit)" : "HW-3D-text-queue (diagnostic only, English passthrough)");
    Flt3dDiagnoseOnce();   // v8: one-shot [FLT3D] facts (read-only)
}

static int FltPxFromLineH(int lineH) {
    int px = lineH;
    if (px < 8) px = 8;
    if (px > 16) px = 16;
    return px;
}

// Software 2D flight text path ([0x77330C]==0): 0x4D2A40 writes 16-bpp RGB565 pixels
// straight into the flight framebuffer (base [0x6002BC] + y*pitch [0x80DC58] + x*2,
// height [0x7D4B6C]) using palette table 0x8D9420[idx*2] and the text clip rect.
// We do exactly the same with the GDI 1-bit Korean mask.  Returns true when the Korean
// block was drawn (the caller then skips the original English string).
static bool FltDrawSw(const std::wstring& ko, const char* s, int* pxOut, int* xOut, int* yOut) {
    uint32_t hw = 1;
    if (!ReadDword(VA_FLT_HWFLAG, &hw) || hw != 0) return false;

    int cx = 0, cy = 0;
    if (!FltReadS16(VA_FLT_CURSORX, &cx) || !FltReadS16(VA_FLT_CURSORY, &cy)) return false;
    uint32_t lineH = 8, glyphH = 8;
    FltReadU8(VA_FLT_LINEH, &lineH);
    if (!FltReadU16(VA_FLT_GLYPHH, &glyphH)) glyphH = lineH;

    // colour: emulate 0x434FB0's colour-code scan (0xFE xx, bytes < 0x10)
    uint32_t pal = 47;
    FltReadU8(VA_FLT_COLIDX, &pal);
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xFE) { if (s[i + 1]) { ++i; pal = (unsigned char)s[i]; } continue; }
        if (c < 0x10) { pal = c; continue; }
    }
    if (pal >= 0x40) {
        uint32_t alt = 0;
        if (FltReadU8(VA_FLT_PAL_ALT, &alt) && pal != alt) {
            uint32_t mapped = 0;
            if (FltReadU8(VA_FLT_PAL_MAP + pal, &mapped)) pal = mapped;
        }
    }
    uint32_t color = 0;
    if (!FltReadU16(VA_FLT_PAL565 + pal * 2, &color) || color == 0) return false;

    uint32_t base = 0, pitch = 0, height = 0;
    if (!ReadDword(VA_FLT_SW_BASE, &base) || !ReadDword(VA_FLT_SW_PITCH, &pitch) || !ReadDword(VA_FLT_SW_HEIGHT, &height)) return false;
    if (base < 0x10000u || pitch < 640 || pitch > 8192 || height < 200 || height > 2048) return false;
    if (!IsRangeWritable((const void*)(uintptr_t)base, (size_t)pitch * (size_t)height)) return false;

    int bndL = 0, bndR = (int)(pitch / 2), bndT = 0, bndB = (int)height;
    FltReadS16(VA_FLT_BND_L, &bndL);
    FltReadS16(VA_FLT_BND_R, &bndR);
    FltReadS16(VA_FLT_BND_T, &bndT);
    FltReadS16(VA_FLT_BND_B, &bndB);
    int clipL = bndL < 0 ? 0 : bndL;
    int clipT = bndT < 0 ? 0 : bndT;
    int clipR = bndR > (int)(pitch / 2) ? (int)(pitch / 2) : bndR;
    int clipB = bndB > (int)height ? (int)height : bndB;
    if (clipR <= clipL || clipB <= clipT) return false;
    if (cx < clipL || cx >= clipR || cy < clipT || cy >= clipB) return false;

    int px = FltPxFromLineH((int)glyphH);
    int linePitch = (int)lineH;
    if (linePitch < 8) linePitch = 8;
    if (linePitch > 16) linePitch = 16;
    int availW = clipR - cx - 2;
    if (availW < 16) return false;
    int usedPx = px;
    const KoBlock* b = GetBlockFit(ko, px, availW, false, linePitch, &usedPx);
    if (!b) return false;
    if (cy + b->h > clipB) return false;   // would be cut by the text clip: keep English

    for (int by = 0; by < b->h; ++by) {
        int dy = cy + by;
        if (dy < clipT || dy >= clipB) continue;
        uint16_t* row = (uint16_t*)(uintptr_t)(base + (uint32_t)dy * pitch);
        const uint8_t* mr = &b->mask[(size_t)by * b->w];
        for (int bx = 0; bx < b->w; ++bx) {
            if (!mr[bx]) continue;
            int dx = cx + bx;
            if (dx < clipL || dx >= clipR) continue;
            row[dx] = (uint16_t)color;
        }
    }
    // advance the game cursor like the original char routine (only inside the right bound)
    if (cx + b->textW < bndR) {
        int16_t nx = (int16_t)(cx + b->textW);
        *(int16_t*)(uintptr_t)VA_FLT_CURSORX = nx;
    }
    *(uint8_t*)(uintptr_t)VA_FLT_COLIDX = (uint8_t)pal;
    if (pxOut) *pxOut = b->px;
    if (xOut) *xOut = cx;
    if (yOut) *yOut = cy;
    return true;
}

static void FltLogHitOnce(int mode, const std::string& key, const std::wstring& ko,
                          int curX, int curY, uint32_t pal, int usedPx) {
    if (g_fltHitSeen.size() > 800) return;
    std::string id = std::string(1, (char)('0' + (mode < 0 ? 0 : (mode > 2 ? 2 : mode)))) + "|" + key;
    if (g_fltHitSeen.find(id) != g_fltHitSeen.end()) return;
    g_fltHitSeen[id] = 1;
    uint32_t hw = 1, lineH = 0, modeF = 0, offx = 0, offy = 0;
    ReadDword(VA_FLT_HWFLAG, &hw);
    FltReadU8(VA_FLT_LINEH, &lineH);
    FltReadU8(VA_FLT_FONTMODE, &modeF);
    FltReadU16(VA_FLT_OFFX, &offx);
    FltReadU16(VA_FLT_OFFY, &offy);
    int bl = 0, br = 0, bt = 0, bb = 0;
    FltReadS16(VA_FLT_BND_L, &bl);
    FltReadS16(VA_FLT_BND_R, &br);
    FltReadS16(VA_FLT_BND_T, &bt);
    FltReadS16(VA_FLT_BND_B, &bb);
    char esc[1400];
    EscapeForLog(key.c_str(), esc, sizeof(esc));
    std::string kou8 = WideToUtf8(ko);
    const char* modeStr = (mode == 0) ? "SW(drawn)" : ((mode == 1) ? "HW-KR(drawn)" : "HW-DIAG(not drawn)");
    TLog("[FLT_HIT] mode=%s hw3d=%u x=%d y=%d off=%u,%u col=%u h=%u m=%u px=%d bnd=%d,%d,%d,%d \"%s\" -> \"%s\"",
         modeStr, hw, curX, curY, offx, offy, pal, lineH, modeF, usedPx, bl, br, bt, bb, esc, kou8.c_str());
}

static void FltLogMissOnce(const char* s) {
    if (g_fltMissLogged >= 300) return;
    std::string ck;
    CleanKey(s, &ck);
    if (ck.size() < 2 || ck.size() > 200) return;
    // skip runtime values: pure numbers / percentages / separators (e.g. "197%", "--------")
    bool hasAlpha = false, hasDigit = false;
    for (size_t i = 0; i < ck.size(); ++i) {
        unsigned char c = (unsigned char)ck[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) hasAlpha = true;
        if (c >= '0' && c <= '9') hasDigit = true;
    }
    if (!hasAlpha || hasDigit) return;
    if (g_fltMissSeen.size() > 1500) return;
    if (g_fltMissSeen.find(ck) != g_fltMissSeen.end()) return;
    g_fltMissSeen[ck] = 1;
    ++g_fltMissLogged;
    char esc[512];
    EscapeForLog(ck.c_str(), esc, sizeof(esc));
    TLog("[FLT_MISS] \"%s\"", esc);
}

static void __cdecl Hook_FltDrawString(const char* s) {
    InterlockedIncrement(&g_fltCalls);
    if (g_enableFlt != 0 && g_fltDictLoaded && SafeStr(s)) {
        if (g_logFlt != 0) FltLogPathOnce();
        std::string key;
        const std::wstring* ko = LookupFltKo(s, &key);
        if (ko) {
            InterlockedIncrement(&g_fltHits);
            int curX = 0, curY = 0;
            FltReadS16(VA_FLT_CURSORX, &curX);
            FltReadS16(VA_FLT_CURSORY, &curY);
            uint32_t pal = 47;
            FltReadU8(VA_FLT_COLIDX, &pal);
            uint32_t hw = 1;
            if (!ReadDword(VA_FLT_HWFLAG, &hw)) hw = 1;
            uint32_t lineH = 8;
            FltReadU8(VA_FLT_LINEH, &lineH);
            int drawn = 0, usedPx = 0, dx = 0, dy = 0;
            int mode = 2;   // 0 = SW blit, 1 = HW-3D Korean (own atlas through 0x452440), 2 = diagnostic only
            if (hw == 0) {
                mode = 0;
                if (FltDrawSw(*ko, s, &usedPx, &dx, &dy)) {
                    drawn = 1;
                    curX = dx; curY = dy;
                    InterlockedIncrement(&g_fltDrawn);
                }
            } else {
                // v9: HW-3D text queue path.  Feed the game's own 0x434FB0 a byte string in
                // which every Hangul syllable is our atlas code 0x80+i, then mark the queue
                // entries that call enqueued (width byte 0xFF); FlushKrPrepass draws them
                // with 0x452440 + our glyph map before the original flush runs.
                if (g_krState == 0) EnsureKrBaked();
                std::string bytes;
                if (g_krState == 1 && g_origFltDrawString && KrMakeByteString(*ko, &bytes)) {
                    uint32_t q0 = 0, q1 = 0;
                    bool qok0 = ReadDword(VA_FLT_QWRITE, &q0) && q0 <= 0x1000u;
                    KrApplyWidths();   // advance widths must be in place before the game queues
                    g_origFltDrawString(bytes.c_str());
                    if (qok0 && ReadDword(VA_FLT_QWRITE, &q1) && q1 <= 0x1000u && q1 != q0) {
                        for (uint32_t i = q0; i != q1; i = KrQNext(i)) {
                            uint8_t* e = (uint8_t*)(uintptr_t)(VA_FLT_QUEUE_BASE + (uintptr_t)i * 10u);
                            if (e[8] != 0xFF) e[8] = 0xFF;
                        }
                    }
                    drawn = 1;
                    mode = 1;
                    usedPx = (int)lineH;
                    InterlockedIncrement(&g_fltDrawn);
                } else {
                    InterlockedIncrement(&g_fltDiag);
                    usedPx = FltPxFromLineH((int)lineH);
                }
            }
            if (g_logFlt != 0) FltLogHitOnce(drawn ? mode : 2, key, *ko, curX, curY, pal, usedPx);
            if (drawn) return;   // Korean was written; the English string is not drawn
        } else {
            InterlockedIncrement(&g_fltMisses);
            if (g_logFlt != 0) FltLogMissOnce(s);
        }
    }
    if (g_origFltDrawString) g_origFltDrawString(s);
}

// ---------------------------------------------------------------- hook installer
static bool InstallTextHook(uint32_t va, const uint8_t* expect, int expectLen, void* hookFn,
                            uint8_t* tramp, void** origOut, const char* tag) {
    uint8_t* target = (uint8_t*)(uintptr_t)va;
    char obs[64], exp[64];
    static const char* hx = "0123456789ABCDEF";
    for (int i = 0; i < expectLen && i < 16; ++i) {
        obs[i * 3] = hx[(target[i] >> 4) & 0xF]; obs[i * 3 + 1] = hx[target[i] & 0xF]; obs[i * 3 + 2] = ' ';
        exp[i * 3] = hx[(expect[i] >> 4) & 0xF]; exp[i * 3 + 1] = hx[expect[i] & 0xF]; exp[i * 3 + 2] = ' ';
    }
    obs[expectLen * 3] = 0; exp[expectLen * 3] = 0;
    if (memcmp(target, expect, (size_t)expectLen) != 0) {
        TLog("[HOOK] %s 0x%08X SKIPPED - prologue mismatch | found: %s | expect: %s", tag, va, obs, exp);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(tramp, 32, PAGE_EXECUTE_READWRITE, &oldProt)) {
        TLog("[HOOK] %s 0x%08X SKIPPED - VirtualProtect(tramp) failed (%lu)", tag, va, GetLastError());
        return false;
    }
    memcpy(tramp, target, (size_t)expectLen);
    tramp[expectLen] = 0xE9;
    int32_t backRel = (int32_t)((target + expectLen) - (tramp + expectLen + 5));
    memcpy(tramp + expectLen + 1, &backRel, 4);
    *origOut = (void*)tramp;

    if (!VirtualProtect(target, (SIZE_T)expectLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        TLog("[HOOK] %s 0x%08X SKIPPED - VirtualProtect(target) failed (%lu)", tag, va, GetLastError());
        return false;
    }
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)hookFn - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (int i = 5; i < expectLen; ++i) target[i] = 0x90;
    VirtualProtect(target, (SIZE_T)expectLen, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, (SIZE_T)expectLen);
    TLog("[HOOK] %s 0x%08X INSTALLED (stole %d bytes: %s)", tag, va, expectLen, exp);
    return true;
}

static DWORD WINAPI TextHookThread(LPVOID) {
    static const uint8_t kFeExp[15]   = { 0x81, 0xEC, 0x2C, 0x08, 0x00, 0x00, 0x53, 0x55, 0x8B, 0xAC, 0x24, 0x3C, 0x08, 0x00, 0x00 };
    static const uint8_t kFelExp[10]  = { 0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0x30, 0x08, 0x00, 0x00 };
    static const uint8_t kFel6Exp[10] = { 0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0x30, 0x08, 0x00, 0x00 };
    static const uint8_t kFepExp[10]  = { 0x8B, 0x44, 0x24, 0x08, 0x81, 0xEC, 0x6C, 0x09, 0x00, 0x00 };
    static const uint8_t kFltExp[9]   = { 0x83, 0xEC, 0x50, 0x53, 0x57, 0x8B, 0x7C, 0x24, 0x5C };
    static const uint8_t kFlushExp[5] = { 0xA1, 0x0C, 0x33, 0x77, 0x00 };   // mov eax,[0x77330c]

    bool ready = false;
    for (int i = 0; i < 900; ++i) {   // up to 90 s for SteamStub .text decryption
        if (memcmp((const void*)(uintptr_t)VA_FE_DRAWTEXT, kFeExp, 15) == 0 &&
            memcmp((const void*)(uintptr_t)VA_FLT_DRAWSTRING, kFltExp, 9) == 0) { ready = true; break; }
        Sleep(100);
    }
    if (!ready) {
        TLog("[HOOK] timeout waiting for decrypted .text - text hooks NOT installed");
        return 0;
    }
    TLog("[HOOK] decrypted .text detected; installing FE/FEL/FEL6/FEP Korean hooks + FLT flight hook");
    InstallTextHook(VA_FE_DRAWTEXT, kFeExp, 15, (void*)Hook_FeDrawText, g_trampFeDrawText, (void**)&g_origFeDrawText, "FE");
    InstallTextHook(VA_FE_UILABEL, kFelExp, 10, (void*)Hook_FeUiLabel, g_trampFeUiLabel, (void**)&g_origFeUiLabel, "FEL");
    InstallTextHook(VA_FE_LABEL6, kFel6Exp, 10, (void*)Hook_FeLabel6, g_trampFeLabel6, (void**)&g_origFeLabel6, "FEL6");
    InstallTextHook(VA_FE_PARAGRAPH, kFepExp, 10, (void*)Hook_FeParagraph, g_trampFeParagraph, (void**)&g_origFeParagraph, "FEP");
    InstallTextHook(VA_FLT_DRAWSTRING, kFltExp, 9, (void*)Hook_FltDrawString, g_trampFltDrawString, (void**)&g_origFltDrawString, "FLT");
    InstallTextHook(VA_FLT_FLUSHFN, kFlushExp, 5, (void*)Hook_Flush, g_trampFlush, (void**)&g_origFlush, "FLUSH");
    g_textReady = 1;
    TLog("[HOOK] text hook install finished (dict=%d fltdict=%d)", g_dictCount, g_fltDictCount);
    return 0;
}

static DWORD WINAPI TextSummaryThread(LPVOID) {
    int tick = 0;
    for (;;) {
        Sleep(1000);
        CheckKrIniReload();          // v7: xwa_kr.ini is re-checked every second -> ~1 s rollback
        if (++tick >= 5) {
            tick = 0;
            TextSummary();
        }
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
        Log("=== XWA joystick BRIDGE %s (dsound.dll proxy): v4 FF2 bridge unchanged + v10 front-end Korean + HW-3D (hw3d=1) FLT flight Korean 10x10 class-1 glyph atlas ===", LOG_VER);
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

        // ---- v7: front-end + flight Korean text (separate log xwa_text_log.txt) ----
        InitializeCriticalSection(&g_tcs);
        g_tcsInit = true;
        fopen_s(&g_tlog, TEXTLOG_FN, "w");
        TLog("=== XWA Korean patch v10 text log (dsound.dll: joystick bridge v4 unchanged + FE/FEL/FEL6/FEP front-end + FLT flight Korean + [FLT3D] diagnostics + HW-3D [FLT3D_KR] Korean glyph atlas 10x10 class1) ===");
        TLog("time: %04d-%02d-%02d %02d:%02d:%02d  exe: %s", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, g_exePath);
        LoadDictionary();
        LoadFltDictionary();
        LoadKrIni(true);
        CreateThread(NULL, 0, TextHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, TextSummaryThread, NULL, 0, NULL);

        CreateThread(NULL, 0, BridgeThread, NULL, 0, NULL);
        CreateThread(NULL, 0, SummaryThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) {
            Log("=== bridge detaching (t=%.1fs) ===", Elapsed());
            if (g_csInit) EnterCriticalSection(&g_cs);
            fclose(g_log); g_log = NULL;
            if (g_csInit) LeaveCriticalSection(&g_cs);
        }
        if (g_tlog) {
            TLog("=== text log detaching (t=%.1fs) ===", Elapsed());
            if (g_tcsInit) EnterCriticalSection(&g_tcs);
            fclose(g_tlog); g_tlog = NULL;
            if (g_tcsInit) LeaveCriticalSection(&g_tcs);
        }
    }
    return TRUE;
}
