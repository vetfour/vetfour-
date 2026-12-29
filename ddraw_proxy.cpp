// TIE95 (1998 remastered) Route A v4 — External Dictionary (korean_dict.tsv) + Flight Font Probe
// 1) Hooks LFD DrawString (0x004B1CA0) -> crisp Malgun Gothic Korean TTF directly on 8-bit framebuffer.
// 2) Loads UTF-8 translations from "korean_dict.tsv" (format: EN<TAB>KO) so NO rebuild is ever needed
//    when adding/editing battle stories, briefings, or menus!
// 3) Logs live xrefs to TINY64.FNT (0x005918F8) & MICRO64.FNT (0x005A26AC) into tie95_korean_log.txt
//    so we can hook in-flight radio messages/commands next.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <intrin.h>
#include <mmsystem.h>
#include <dinput.h>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

static HMODULE g_ds = NULL;
static FILE* g_log = NULL;

static FARPROC g_fn_DirectSoundCreate          = NULL;
static FARPROC g_fn_DirectSoundEnumerateA      = NULL;
static FARPROC g_fn_DirectSoundEnumerateW      = NULL;
static FARPROC g_fn_DirectSoundCreate8         = NULL;
static FARPROC g_fn_DirectSoundCaptureCreate   = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumA    = NULL;
static FARPROC g_fn_DirectSoundCaptureEnumW    = NULL;

#define ADDR_DRAW_STRING   0x004B1CA0u
#define ADDR_DRAW_FMT      0x004B1F00u
#define ADDR_TEXT_COLOR    0x00665B40u  // short
#define ADDR_CURSOR_X      0x00665B44u  // short
#define ADDR_CUR_FONT_PTR  0x00665B48u  // void*
#define ADDR_CURSOR_Y      0x00665B50u  // short
#define ADDR_SCREEN_PITCH  0x006B0DD2u  // short
#define ADDR_SCREEN_BUF    0x006B0DE0u  // uint8_t*

#define PTR_TINY_FNT       0x005918F8u
#define PTR_MICRO_FNT      0x005A26ACu

typedef void (__cdecl *DrawStringFn)(const char* s);
static DrawStringFn g_origDrawString = NULL;
static uint8_t g_trampoline[32];

static HDC g_memDC = NULL;
static HFONT g_fonts[40] = {0};
static std::unordered_map<std::string, std::wstring> g_dict;
static std::unordered_map<std::string, int> g_seenBriefing;

static void LogMsg(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}

static CRITICAL_SECTION g_dsCS;
static bool g_dsCSInit = false;

static bool LoadSystemDSound() {
    if (g_ds) return true;
    char path[MAX_PATH] = {0};
    GetSystemDirectoryA(path, MAX_PATH);
    strcat_s(path, "\\dsound.dll");
    g_ds = LoadLibraryA(path);
    if (!g_ds) return false;
    g_fn_DirectSoundCreate        = GetProcAddress(g_ds, "DirectSoundCreate");
    g_fn_DirectSoundEnumerateA    = GetProcAddress(g_ds, "DirectSoundEnumerateA");
    g_fn_DirectSoundEnumerateW    = GetProcAddress(g_ds, "DirectSoundEnumerateW");
    g_fn_DirectSoundCreate8       = GetProcAddress(g_ds, "DirectSoundCreate8");
    g_fn_DirectSoundCaptureCreate = GetProcAddress(g_ds, "DirectSoundCaptureCreate");
    g_fn_DirectSoundCaptureEnumA  = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateA");
    g_fn_DirectSoundCaptureEnumW  = GetProcAddress(g_ds, "DirectSoundCaptureEnumerateW");
    return true;
}

static void EnsureDS() {
    if (g_ds) return;
    if (g_dsCSInit) EnterCriticalSection(&g_dsCS);
    if (!g_ds) LoadSystemDSound();
    if (g_dsCSInit) LeaveCriticalSection(&g_dsCS);
}

static std::string TrimCRLF(const std::string& s) {
    size_t b = 0, e = s.size();
    while (e > b && (s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

static std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), NULL, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &w[0], n);
    return w;
}

static void LoadDictionary() {
    FILE* f = NULL;
    fopen_s(&f, "korean_dict.tsv", "rb");
    if (!f) {
        LogMsg("[INFO] No korean_dict.tsv found (running without external dict)\n");
        return;
    }
    char line[2048];
    int count = 0;
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        if (first && s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
            s = s.substr(3); // Strip UTF-8 BOM
        }
        first = false;
        s = TrimCRLF(s);
        if (s.empty() || s[0] == '#') continue;
        size_t tab = s.find('\t');
        if (tab == std::string::npos) continue;
        std::string en = s.substr(0, tab);
        std::string ko = s.substr(tab + 1);
        if (!en.empty() && !ko.empty()) {
            g_dict[en] = Utf8ToWide(ko);
            ++count;
        }
    }
    fclose(f);
    LogMsg("[OK] Loaded %d entries from korean_dict.tsv\n", count);
}


// v92: dictionary keys may use '#' for a number ("Laser hits: # of # (#%)").
// The drawn line's digit runs are put back into the Korean line in order.
static std::wstring g_numTplOut;
static const std::wstring* LookupNumberTemplate(const std::string& k) {
    if (k.empty()) return NULL;
    std::string mask;
    std::vector<std::string> nums;
    for (size_t i = 0; i < k.size();) {
        unsigned char c = (unsigned char)k[i];
        if (c >= '0' && c <= '9') {
            size_t j = i;
            while (j < k.size() && k[j] >= '0' && k[j] <= '9') ++j;
            nums.push_back(k.substr(i, j - i));
            mask.push_back('#');
            i = j;
        } else { mask.push_back(k[i]); ++i; }
    }
    if (nums.empty()) return NULL;
    auto it = g_dict.find(mask);
    if (it == g_dict.end()) return NULL;
    g_numTplOut.clear();
    size_t n = 0;
    for (size_t i = 0; i < it->second.size(); ++i) {
        wchar_t ch = it->second[i];
        if (ch == L'#') {
            if (n < nums.size()) { g_numTplOut += Utf8ToWide(nums[n]); ++n; }
            else g_numTplOut.push_back(L'#');
        } else g_numTplOut.push_back(ch);
    }
    return &g_numTplOut;
}

static const std::wstring* LookupDict(const char* s) {
    auto it = g_dict.find(std::string(s));
    if (it != g_dict.end()) return &it->second;

    // normalized variants: highlight tags 0x02/0x01 -> [ ], control bytes dropped, trailing spaces trimmed
    for (int mode = 0; mode < 2; ++mode) {
        std::string k;
        k.reserve(64);
        for (const char* p = s; *p; ++p) {
            unsigned char c = (unsigned char)*p;
            if (mode == 0) { if (c == 0x02) k.push_back('['); else if (c == 0x01) k.push_back(']'); else if (c >= 0x20) k.push_back((char)c); }
            else { if (c >= 0x20) k.push_back((char)c); }
        }
        while (!k.empty() && (k.back() == ' ' || k.back() == '\r' || k.back() == '\n')) k.pop_back();
        { size_t lead = 0; while (lead < k.size() && k[lead] == ' ') ++lead; if (lead) k.erase(0, lead); }
        if (!k.empty()) {
            auto jt = g_dict.find(k);
            if (jt != g_dict.end()) return &jt->second;
            const std::wstring* nt = LookupNumberTemplate(k);
            if (nt) return nt;
        }
    }

    size_t n = strlen(s);
    for (size_t cut = 1; cut <= 3 && cut < n; ++cut) {
        std::string t(s, n - cut);
        auto jt = g_dict.find(t);
        if (jt != g_dict.end()) return &jt->second;
    }
    return NULL;
}

static FILE* g_unmatchedLog = NULL;
static std::unordered_map<std::string,int> g_seenUnmatched;

static void LogUnmatched(const char* s) {
    if (!g_unmatchedLog || g_seenUnmatched.size() >= 800) return;
    std::string k(s);
    if (k.size() < 2 || k.size() > 300) return;
    if (g_seenUnmatched.find(k) != g_seenUnmatched.end()) return;
    g_seenUnmatched[k] = 1;
    std::string out;
    for (size_t i = 0; i < k.size(); ++i) {
        unsigned char c = (unsigned char)k[i];
        if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
        else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
    }
    fprintf(g_unmatchedLog, "%s\n", out.c_str());
    fflush(g_unmatchedLog);
}

static HFONT GetKoreanFont(int pxHeight) {
    if (pxHeight < 8) pxHeight = 8;
    if (pxHeight > 36) pxHeight = 36;
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    if (!g_fonts[pxHeight]) {
        g_fonts[pxHeight] = CreateFontW(
            -pxHeight, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Malgun Gothic"
        );
    }
    return g_fonts[pxHeight];
}

// v91: selectable 8-bit briefing font (20 presets), chosen with tie95_font.txt next to the game exe.
// v93: presets 21..25 add thinner faces at 11px.
// v94: presets 26..30 add 10px candidates.
// First line of tie95_font.txt is a number 1..30 (anything after line 1 is ignored as comments).
struct BriefPreset {
    const wchar_t* face;
    int px;
    int weight;
    const char* label;
};
static const BriefPreset kBriefPresets[30] = {
    { L"Dotum",         11, FW_NORMAL, "Dotum Normal 11px" },
    { L"Dotum",         12, FW_NORMAL, "Dotum Normal 12px" },
    { L"Dotum",         11, FW_BOLD,   "Dotum Bold 11px (v90)" },
    { L"Dotum",         12, FW_BOLD,   "Dotum Bold 12px" },
    { L"DotumChe",      11, FW_NORMAL, "DotumChe Normal 11px" },
    { L"DotumChe",      12, FW_NORMAL, "DotumChe Normal 12px" },
    { L"DotumChe",      12, FW_BOLD,   "DotumChe Bold 12px" },
    { L"Gulim",         11, FW_NORMAL, "Gulim Normal 11px" },
    { L"Gulim",         12, FW_NORMAL, "Gulim Normal 12px" },
    { L"Gulim",         12, FW_BOLD,   "Gulim Bold 12px" },
    { L"GulimChe",      11, FW_NORMAL, "GulimChe Normal 11px" },
    { L"GulimChe",      12, FW_NORMAL, "GulimChe Normal 12px" },
    { L"Malgun Gothic", 11, FW_NORMAL, "Malgun Gothic Normal 11px" },
    { L"Malgun Gothic", 12, FW_NORMAL, "Malgun Gothic Normal 12px" },
    { L"Malgun Gothic", 12, FW_BOLD,   "Malgun Gothic Bold 12px" },
    { L"Malgun Gothic", 13, FW_BOLD,   "Malgun Gothic Bold 13px" },
    { L"Batang",        12, FW_NORMAL, "Batang Normal 12px" },
    { L"BatangChe",     12, FW_NORMAL, "BatangChe Normal 12px" },
    { L"Gungsuh",       12, FW_NORMAL, "Gungsuh Normal 12px" },
    { L"Malgun Gothic", 13, FW_NORMAL, "Malgun Gothic Normal 13px" },
    // v93: thinner faces, all fixed at 11px (size matches preset 1)
    { L"Malgun Gothic Semilight", 11, FW_NORMAL, "Malgun Gothic Semilight 11px" },
    { L"Malgun Gothic", 11, FW_LIGHT, "Malgun Gothic Light(300) 11px" },
    { L"Batang", 11, FW_NORMAL, "Batang Normal 11px" },
    { L"Gungsuh", 11, FW_NORMAL, "Gungsuh Normal 11px" },
    { L"BatangChe", 11, FW_NORMAL, "BatangChe Normal 11px" },
    // v94: 10px candidates
    { L"Malgun Gothic Semilight", 10, FW_NORMAL, "Malgun Gothic Semilight 10px" },
    { L"Malgun Gothic", 10, FW_NORMAL, "Malgun Gothic Normal 10px" },
    { L"Dotum", 10, FW_NORMAL, "Dotum Normal 10px" },
    { L"Gulim", 10, FW_NORMAL, "Gulim Normal 10px" },
    { L"Malgun Gothic", 10, FW_LIGHT, "Malgun Gothic Light(300) 10px" },
};
static const int kBriefPresetCount = 30;
static int g_briefMode = 1;
static void LoadBriefFontMode() {
    char buf[128] = {0};
    FILE* f = NULL;
    fopen_s(&f, "tie95_font.txt", "r");
    if (f) {
        if (fgets(buf, sizeof(buf), f)) {
            int m = atoi(buf);
            if (m >= 1 && m <= kBriefPresetCount) g_briefMode = m;
        }
        fclose(f);
    }
    LogMsg("[FONTMODE] mode=%d (%s)\n", g_briefMode, kBriefPresets[g_briefMode - 1].label);
}
static int BriefingPx(int basePx) {
    if (basePx <= 12) return kBriefPresets[g_briefMode - 1].px;
    int px = basePx;
    if (px < 10) px = 10;
    if (px > 36) px = 36;
    return px;
}
static HFONT g_briefFonts[32][40];
static HFONT MakeBriefFont(int mode, int px) {
    if (mode < 1 || mode > kBriefPresetCount) mode = 1;
    if (px < 9) px = 9;
    if (px > 36) px = 36;
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    if (!g_briefFonts[mode][px]) {
        const BriefPreset& p = kBriefPresets[mode - 1];
        g_briefFonts[mode][px] = CreateFontW(
            -px, 0, 0, 0, p.weight, FALSE, FALSE, FALSE,
            HANGUL_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, p.face
        );
        LogMsg("[BRIEFFONT] mode=%d px=%d face=%ls weight=%d\n", mode, px, p.face, p.weight);
    }
    return g_briefFonts[mode][px];
}
// v91: small 8-bit briefing text (base <= 12px) uses the tie95_font.txt preset (1..20).
// Larger LFD text (> 12px) keeps Dotum Normal at its original size.
static void BriefFontChoice(int basePx, int* outMode, int* outPx) {
    if (basePx > 12) {
        *outMode = 1;
        *outPx = basePx < 9 ? 9 : (basePx > 36 ? 36 : basePx);
        return;
    }
    *outMode = g_briefMode;
    *outPx = kBriefPresets[g_briefMode - 1].px;
}
static HFONT GetBriefingFont(int pxHeight) {
    int mode, px;
    BriefFontChoice(pxHeight, &mode, &px);
    return MakeBriefFont(mode, px);
}
static HFONT GetBriefingFontPx(int basePx, int px) {
    int mode, unused;
    BriefFontChoice(basePx, &mode, &unused);
    return MakeBriefFont(mode, px);
}
// v81: when RenderWrappedKo has already chosen a size for its wrapped lines, draw them
// at exactly that px instead of re-deciding (and re-fitting) per line.
static int g_forceBriefPx = 0;

static bool HasNonAscii(const char* s) {
    while (*s) {
        if ((unsigned char)*s >= 0x80) return true;
        ++s;
    }
    return false;
}

static void RenderWideToFramebuffer(const wchar_t* ws) {
    uint8_t* screen = *(uint8_t**)ADDR_SCREEN_BUF;
    short pitch     = *(short*)ADDR_SCREEN_PITCH;
    short curX      = *(short*)ADDR_CURSOR_X;
    short curY      = *(short*)ADDR_CURSOR_Y;
    uint8_t color   = (uint8_t)(*(short*)ADDR_TEXT_COLOR);
    uint8_t* font   = *(uint8_t**)ADDR_CUR_FONT_PTR;

    if (!screen || pitch <= 0 || pitch > 2048 || curY < -64 || curY >= 480 || !ws || !*ws) return;  // v84: height bound restored

    int rawH = 14;
    if (font) {
        int h = *(short*)(font + 0x0E);
        if (h > 0) rawH = h;
    }
    int fontH = rawH;
    if (fontH < 8) fontH = 8;
    if (fontH > 22) fontH = 22;   // LFD font heights are 6/8/12/19/20
    int drawPx = (int)(fontH * 0.92 + 0.5);   // v79: 11px Dotum Normal for crisp 8-bit briefing
    if (drawPx < 10) drawPx = 10;
    static int g_sizeLogs = 0;
    if (g_sizeLogs < 24) {
        ++g_sizeLogs;
        LogMsg("[FONT] raw=%d clamped=%d draw=%d\n", rawH, fontH, drawPx);
    }

    bool forced = (g_forceBriefPx > 0 && drawPx <= 12);
    HFONT hf = forced ? GetBriefingFontPx(drawPx, g_forceBriefPx) : GetBriefingFont(drawPx);
    HGDIOBJ oldF = SelectObject(g_memDC, hf);

    SIZE sz = {0, 0};
    int wlen = (int)wcslen(ws);
    GetTextExtentPoint32W(g_memDC, ws, wlen, &sz);
    int bmpW = sz.cx + 4;
    int bmpH = sz.cy + 4;
    if (bmpW <= 4 || bmpH <= 4 || bmpW > 640 || bmpH > 80) {
        SelectObject(g_memDC, oldF);
        return;
    }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = bmpW;
    bmi.bmiHeader.biHeight      = -bmpH;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* pixels = NULL;
    HBITMAP hbm = CreateDIBSection(g_memDC, &bmi, DIB_RGB_COLORS, (void**)&pixels, NULL, 0);
    if (!hbm || !pixels) {
        SelectObject(g_memDC, oldF);
        return;
    }

    HGDIOBJ oldB = SelectObject(g_memDC, hbm);
    memset(pixels, 0, (size_t)bmpW * bmpH * 4);
    SetBkMode(g_memDC, TRANSPARENT);
    SetTextColor(g_memDC, RGB(255, 255, 255));
    TextOutW(g_memDC, 0, 0, ws, wlen);
    GdiFlush();

    for (int y = 0; y < bmpH; ++y) {
        int dy = curY + y;
        if (dy < 0 || dy >= 480) continue;
        uint8_t* dstRow = screen + dy * pitch;
        uint32_t* srcRow = pixels + y * bmpW;
        for (int x = 0; x < bmpW; ++x) {
            int dx = curX + x;
            if (dx < 0 || dx >= pitch) continue;
            if ((srcRow[x] & 0xFF) >= 0x66) dstRow[dx] = color;
        }
    }

    *(short*)ADDR_CURSOR_X = (short)(curX + sz.cx);

    SelectObject(g_memDC, oldB);
    SelectObject(g_memDC, oldF);
    DeleteObject(hbm);
}


// ---------------- v49: briefing line-fragment matching ----------------
// The game word-wraps long .TIE briefing sentences and passes each screen line
// separately to DrawFmt (e.g. "Our first step ... is " / "to load ... assembly.").
// The dictionary holds whole sentences (sometimes with a junk prefix/suffix from
// extraction), so we match a fragment as the prefix of a known sentence, draw the
// whole Korean sentence wrapped ourselves, and swallow the remaining fragments.

static std::string TrimBothStr(const std::string& in) {
    size_t a = 0, b = in.size();
    while (a < b && (unsigned char)in[a] <= ' ') ++a;
    while (b > a && (unsigned char)in[b - 1] <= ' ') --b;
    return in.substr(a, b - a);
}
static std::string NoBrkStr(const std::string& in) {
    std::string o; o.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '[' || c == ']' || (unsigned char)c == 0x02 || (unsigned char)c == 0x01) continue;
        o.push_back(c);
    }
    return o;
}
static std::string WToUtf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return "";
    std::string o((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &o[0], n, NULL, NULL);
    return o;
}

static std::wstring g_prefKo;
static std::string g_pendRemain;
static bool g_pendActive = false;

static const std::wstring* PrefixKoLookup(const char* s, std::string& restOut) {
    std::string f = NoBrkStr(TrimBothStr(std::string(s ? s : "")));
    if (f.size() < 18) return NULL;
    int spCount = 0; for (char c : f) if (c == ' ') ++spCount;
    if (spCount < 2) return NULL;
    const std::wstring* best = NULL; size_t bestLen = (size_t)-1; std::string bestRest;
    for (auto& kv : g_dict) {
        const std::string& k = kv.first;
        size_t st = 0;
        while (st < k.size() && (k[st] == ' ' || k[st] == '>' || k[st] == '\'' || k[st] == '"')) ++st;
        std::string kn = NoBrkStr(k.substr(st));
        if (kn.size() <= f.size()) continue;
        if (kn.compare(0, f.size(), f) != 0) continue;
        char nx = kn[f.size()];
        if ((nx >= 'a' && nx <= 'z') || (nx >= 'A' && nx <= 'Z') || (nx >= '0' && nx <= '9')) continue;
        if (kn.size() < bestLen) { bestLen = kn.size(); best = &kv.second; bestRest = TrimBothStr(kn.substr(f.size())); }
    }
    if (!best) return NULL;
    g_prefKo = *best;
    while (!g_prefKo.empty()) {
        wchar_t c = g_prefKo.back();
        if (c == L'`' || c == L'>') { g_prefKo.pop_back(); continue; }
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) { g_prefKo.pop_back(); continue; }
        break;
    }
    restOut = bestRest;
    return &g_prefKo;
}

static bool TrySwallowFragment(const std::string& norm) {
    if (!g_pendActive) return false;
    std::string g = TrimBothStr(NoBrkStr(norm));
    if (!g.empty() && g_pendRemain.compare(0, g.size(), g) == 0) {
        g_pendRemain = TrimBothStr(g_pendRemain.substr(g.size()));
        if (g_pendRemain.empty()) g_pendActive = false;
        static int sl = 0;
        if (sl++ < 40) LogMsg("[FRAG] swallow '%s' (remain=%d)\n", g.c_str(), (int)g_pendRemain.size());
        return true;
    }
    g_pendActive = false;
    return false;
}

static void RenderWrappedKo(const std::wstring& ws, const char* tag) {
    short startX = *(short*)ADDR_CURSOR_X;
    short startY = *(short*)ADDR_CURSOR_Y;
    uint8_t* font = *(uint8_t**)ADDR_CUR_FONT_PTR;
    int rawH = 14;
    if (font) { int h = *(short*)(font + 0x0E); if (h > 0) rawH = h; }
    int fontH = rawH; if (fontH < 8) fontH = 8; if (fontH > 22) fontH = 22;
    int drawPx = (int)(fontH * 0.92 + 0.5); if (drawPx < 10) drawPx = 10;
    // v83: the 8-bit briefing screen is 320x200, not 640 wide. Wrap to the real screen edge.
    short pitch = *(short*)ADDR_SCREEN_PITCH;
    if (pitch <= 0 || pitch > 640) pitch = 320;
    int rightEdge = (pitch <= 320 && startY >= 140) ? (int)pitch - 40 : (int)pitch - 2;   // v89: only the bottom bar has the 280 edge
    int maxW = rightEdge - startX;
    if (maxW < 80) maxW = 80;
    static bool g_geomLogged = false;
    if (!g_geomLogged) { g_geomLogged = true; LogMsg("[GEOM] pitch=%d maxW=%d startX=%d\n", (int)pitch, maxW, (int)startX); }

    // v81: wrap at the selected size, but never take more lines than the v79 size did.
    // If the bigger text needs an extra line, fall back to the v79 size for this sentence
    // so it cannot push down onto the text below.
    auto wrapWith = [&](HFONT useHf, std::vector<std::wstring>& out) {
        SelectObject(g_memDC, useHf);
        out.clear();
        std::wstring cur;
        size_t i = 0, n = ws.size();
        while (i < n) {
            size_t j = ws.find(L' ', i);
            if (j == std::wstring::npos) j = n;
            std::wstring word = ws.substr(i, j - i);
            std::wstring cand = cur.empty() ? word : cur + L" " + word;
            SIZE sz = {0, 0};
            GetTextExtentPoint32W(g_memDC, cand.c_str(), (int)cand.size(), &sz);
            if (sz.cx > maxW && !cur.empty()) { out.push_back(cur); cur = word; }
            else cur = cand;
            i = j + 1;
        }
        if (!cur.empty()) out.push_back(cur);
    };
    std::vector<std::wstring> lines;
    HFONT hf = GetBriefingFont(drawPx);
    HGDIOBJ oldF = SelectObject(g_memDC, hf);
    wrapWith(hf, lines);
    int effPx = 0; { int m, p; BriefFontChoice(drawPx, &m, &p); effPx = p; }
    if (effPx != drawPx) {
        std::vector<std::wstring> baseLines;
        wrapWith(GetBriefingFontPx(drawPx, drawPx), baseLines);
        if (lines.size() > baseLines.size()) {
            HFONT bhf = GetBriefingFontPx(drawPx, drawPx);
            SelectObject(g_memDC, bhf);
            lines = baseLines;
            effPx = drawPx;
            static int g_fallbackLogs = 0;
            if (g_fallbackLogs++ < 20) LogMsg("[FITWRAP] back to base px=%d lines=%d\n", drawPx, (int)lines.size());
        }
    }
    SelectObject(g_memDC, oldF);
    int step = drawPx + 1;   // v83: match the original 8-bit line pitch (~12px) so extra wrapped lines stay inside the paragraph
    for (size_t li = 0; li < lines.size(); ++li) {
        *(short*)ADDR_CURSOR_X = startX;
        *(short*)ADDR_CURSOR_Y = (short)(startY + (int)li * step);
        g_forceBriefPx = effPx;
        RenderWideToFramebuffer(lines[li].c_str());
        g_forceBriefPx = 0;
    }
    *(short*)ADDR_CURSOR_X = startX;
    *(short*)ADDR_CURSOR_Y = startY;
    static int nlogs = 0;
    if (nlogs++ < 25) {
        std::string u = WToUtf8(ws);
        LogMsg("[FRAGKO-%s] lines=%d x=%d y=%d '%s'\n", tag, (int)lines.size(), (int)startX, (int)startY, u.c_str());
    }
}

static FILE* g_dsLog = NULL;
static std::unordered_map<std::string,int> g_seenDs;

static void __cdecl Hooked_DrawString(const char* s) {
    if (!s || !*s) {
        g_origDrawString(s);
        return;
    }

    if (g_dsLog && g_seenDs.size() < 600) {
        std::string k(s);
        if (k.size() >= 2 && k.size() <= 200 && g_seenDs.find(k) == g_seenDs.end()) {
            g_seenDs[k] = 1;
            std::string out;
            for (size_t i = 0; i < k.size(); ++i) {
                unsigned char c = (unsigned char)k[i];
                if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
                else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
            }
            fprintf(g_dsLog, "%s\n", out.c_str());
            fflush(g_dsLog);
        }
    }

    // v50: swallow continuation fragments of a sentence already drawn
    if (TrySwallowFragment(std::string(s))) return;

    // 1) Look up in external korean_dict.tsv (exact, then ignoring 1-3 trailing control chars)
    const std::wstring* ko = LookupDict(s);
    if (ko) {
        RenderWideToFramebuffer(ko->c_str());
        return;
    }

    // 1b) v49: fragment/title that is the prefix of a known sentence
    {
        std::string rest;
        const std::wstring* pko = PrefixKoLookup(s, rest);
        if (pko) {
            RenderWrappedKo(*pko, "DS");
            if (!rest.empty()) { g_pendRemain = rest; g_pendActive = true; }
            return;
        }
    }

    // 2) Direct UTF-8 Korean fallback
    if (HasNonAscii(s)) {
        std::wstring ws = Utf8ToWide(s);
        if (!ws.empty()) {
            RenderWideToFramebuffer(ws.c_str());
            return;
        }
    }

    // 3) Record unmatched strings for dictionary expansion, then original ASCII rendering
    LogUnmatched(s);   // v88: record untranslated 8-bit briefing strings so the dictionary can be completed
    g_origDrawString(s);
}

#define ADDR_FLIGHT_MEASURE 0x004894B0u
#define ADDR_FLIGHT_CENTER  0x0041D6D0u

typedef short (__cdecl *FlightMeasureFn)(const char* s);
static FlightMeasureFn g_origFlightMeasure = NULL;
static uint8_t g_trampMeasure[32];
static FILE* g_flightLog = NULL;
static std::unordered_map<std::string, int> g_seenFlight;

static const std::wstring* LookupFlightDict(const char* s);
static const std::wstring* LookupGoalPattern(const char* s);
static std::unordered_map<std::string, short> g_koMeasureCache;

static int FlightDrawPx(int rawH) {
    // Malgun Gothic renders ~1.4x taller in cell height (sz.cy=30 when drawPx=21).
    // Scale rawH >= 16 down so Korean glyphs fit the 21px line with no bottom clipping.
    int drawPx = (rawH >= 16) ? (rawH * 72 / 100) : rawH;
    if (drawPx < 9) drawPx = 9;
    if (drawPx > 22) drawPx = 22;
    return drawPx;
}

static short MeasureKoreanWidth(const std::wstring& ws, int rawH) {
    int drawPx = FlightDrawPx(rawH);
    if (!g_memDC) g_memDC = CreateCompatibleDC(NULL);
    HFONT hf = GetKoreanFont(drawPx);
    HGDIOBJ oldF = SelectObject(g_memDC, hf);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(g_memDC, ws.c_str(), (int)ws.size(), &sz);
    SelectObject(g_memDC, oldF);
    return (short)sz.cx;
}

static short __cdecl Hooked_FlightMeasure(const char* s) {
    if (s && *s && g_origFlightMeasure) {
        if (g_flightLog && g_seenFlight.size() < 4000) {
            std::string key(s);
            if (key.size() >= 2 && key.size() <= 200 && g_seenFlight.find(key) == g_seenFlight.end()) {
                g_seenFlight[key] = 1;
                void* ra = _ReturnAddress();
                std::string out;
                for (size_t i = 0; i < key.size(); ++i) {
                    unsigned char c = (unsigned char)key[i];
                    if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
                    else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
                }
                fprintf(g_flightLog, "[RA=0x%08X] %s\n", (unsigned int)(uintptr_t)ra, out.c_str());
                fflush(g_flightLog);
            }
        }
        const std::wstring* ko = LookupFlightDict(s);
        if (!ko) ko = LookupGoalPattern(s);
        if (ko) {
            int rawH = 10;
            uint8_t* font = *(uint8_t**)0x00592648u;
            uint16_t stride = *(uint16_t*)0x005926D2u;
            if (font && stride > 0 && stride < 256) rawH = font[stride + 1];
            if (rawH < 6 || rawH > 24) rawH = 10;
            std::string ck = std::to_string(rawH) + "|" + std::string(s);
            auto it = g_koMeasureCache.find(ck);
            if (it != g_koMeasureCache.end()) return it->second;
            short w = MeasureKoreanWidth(*ko, rawH);
            g_koMeasureCache[ck] = w;
            static int g_measLogs = 0;
            if (g_measLogs < 40) { ++g_measLogs; short enW = g_origFlightMeasure(s); LogMsg("[MEASURE] rawH=%d ko=%d en=%d '%s'\n", rawH, (int)w, (int)enW, s); }
            return w;
        }
    }
    return g_origFlightMeasure(s);
}

static void InstallFlightMeasureHook() {
    uint8_t* target = (uint8_t*)ADDR_FLIGHT_MEASURE;
    static const uint8_t kExp[9] = {0xA0, 0xA0, 0x26, 0x59, 0x00, 0x8B, 0x54, 0x24, 0x04};
    if (memcmp(target, kExp, 9) != 0) {
        LogMsg("[ERR] Unexpected prologue at FlightMeasureStr (0x%08X)\n", ADDR_FLIGHT_MEASURE);
        return;
    }
    fopen_s(&g_flightLog, "tie95_flight_strings.txt", "a");
    fopen_s(&g_unmatchedLog, "tie95_unmatched_drawstring.txt", "w");

    DWORD oldProt = 0;
    VirtualProtect(g_trampMeasure, sizeof(g_trampMeasure), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampMeasure, target, 9);
    g_trampMeasure[9] = 0xE9;
    int32_t backRel = (int32_t)((target + 9) - (g_trampMeasure + 14));
    memcpy(g_trampMeasure + 10, &backRel, 4);
    g_origFlightMeasure = (FlightMeasureFn)(void*)g_trampMeasure;

    VirtualProtect(target, 9, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_FlightMeasure - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    for (int i = 5; i < 9; ++i) target[i] = 0x90;
    VirtualProtect(target, 9, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 9);

    LogMsg("[OK] Installed flight measure hook (Korean width) on 0x%08X!\n", ADDR_FLIGHT_MEASURE);
}

static void ScanFlightFontXrefs() {
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    struct { const char* name; uint32_t va; } targets[] = {
        {"TINY_PTR",  PTR_TINY_FNT},
        {"MICRO_PTR", PTR_MICRO_FNT},
    };
    for (size_t t = 0; t < 2; ++t) {
        uint32_t needle = targets[t].va;
        int hits = 0;
        for (size_t i = 0; i + 4 <= textSize; ++i) {
            uint32_t val;
            memcpy(&val, textStart + i, 4);
            if (val == needle) {
                uint32_t va = (uint32_t)(uintptr_t)(textStart + i);
                LogMsg("[FNT_XREF] %-10s (0x%08X) at 0x%08X  bytes:", targets[t].name, needle, va);
                size_t a = (i >= 12) ? i - 12 : 0;
                size_t b = (i + 24 <= textSize) ? i + 24 : textSize;
                for (size_t k = a; k < b; ++k) LogMsg(" %02X", textStart[k]);
                LogMsg("\n");
                if (++hits >= 16) break;
            }
        }
    }
    LogMsg("[DONE] Flight font xref scan complete.\n");
}


// ---- Formatted (wrapped/colored) LFD text renderer, e.g. mission briefing paragraphs ----
// 0x004B1F00 takes 3 args on the stack (caller does add esp,0xC):
//   s = text, arg2 = char width table, arg3 = glyph bitmap data
// Passing only s made the original read garbage for arg2/arg3 -> garbled text.
typedef void (__cdecl *DrawFmtFn)(const char* s, void* a2, void* a3);
static DrawFmtFn g_origDrawFmt = NULL;
static uint8_t g_trampFmt[32];
static FILE* g_fmtLog = NULL;
static std::unordered_map<std::string,int> g_seenFmt;

static std::wstring StripBrackets(const std::wstring& w) {
    std::wstring out;
    out.reserve(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == L'[' || w[i] == L']') continue;
        out.push_back(w[i]);
    }
    return out;
}

// Game's highlight tags are control bytes: 0x02 opens a highlight, 0x01 closes it.
// Normalize them to [ ] so the same dictionary lines can be reused.
static std::string NormalizeFmtTags(const char* s) {
    std::string out(s);
    for (size_t i = 0; i < out.size(); ++i) {
        unsigned char c = (unsigned char)out[i];
        if (c == 0x02) out[i] = '[';
        else if (c == 0x01) out[i] = ']';
    }
    return out;
}

static void __cdecl Hooked_DrawFormatted(const char* s, void* a2, void* a3) {
    if (!s || !*s) { g_origDrawFmt(s, a2, a3); return; }

    if (g_fmtLog && g_seenFmt.size() < 2000) {
        std::string k(s);
        if (g_seenFmt.find(k) == g_seenFmt.end()) {
            g_seenFmt[k] = 1;
            std::string out;
            for (size_t i = 0; i < k.size(); ++i) {
                unsigned char c = (unsigned char)k[i];
                if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
                else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
            }
            fprintf(g_fmtLog, "%s\n", out.c_str());
            fflush(g_fmtLog);
        }
    }

    std::string norm = NormalizeFmtTags(s);

    // v50: if we already drew the whole sentence for a previous fragment, swallow the rest
    if (TrySwallowFragment(norm)) return;

    const std::wstring* ko = LookupDict(norm.c_str());
    if (ko) {
        std::wstring disp = StripBrackets(*ko);
        RenderWideToFramebuffer(disp.c_str());
        return;
    }
    // v49: fragment is the prefix of a known whole sentence -> draw full Korean, wrap, swallow rest
    {
        std::string rest;
        const std::wstring* pko = PrefixKoLookup(norm.c_str(), rest);
        if (pko) {
            RenderWrappedKo(*pko, "FMT");
            if (!rest.empty()) { g_pendRemain = rest; g_pendActive = true; }
            return;
        }
    }
    if (HasNonAscii(s)) {
        std::wstring ws = Utf8ToWide(s);
        if (!ws.empty()) { std::wstring d = StripBrackets(ws); RenderWideToFramebuffer(d.c_str()); return; }
    }
    LogUnmatched(s);   // v88: record untranslated 8-bit briefing strings so the dictionary can be completed
    g_origDrawFmt(s, a2, a3);
}

static void InstallFmtHook() {
    uint8_t* target = (uint8_t*)ADDR_DRAW_FMT;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    if (memcmp(target, kExpected, 7) != 0) {
        LogMsg("[ERR] Unexpected prologue at DrawFormatted (0x%08X)\n", ADDR_DRAW_FMT);
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(g_trampFmt, sizeof(g_trampFmt), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampFmt, target, 7);
    g_trampFmt[7] = 0xE9;
    int32_t backRel = (int32_t)((target + 7) - (g_trampFmt + 12));
    memcpy(g_trampFmt + 8, &backRel, 4);
    g_origDrawFmt = (DrawFmtFn)(void*)g_trampFmt;

    VirtualProtect(target, 7, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_DrawFormatted - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    target[5] = 0x90;
    target[6] = 0x90;
    VirtualProtect(target, 7, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 7);

    fopen_s(&g_fmtLog, "tie95_fmt_strings.txt", "w");
    LogMsg("[OK] Installed formatted briefing text hook on 0x%08X!\n", ADDR_DRAW_FMT);
}

static void InstallHook() {
    uint8_t* target = (uint8_t*)ADDR_DRAW_STRING;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    if (memcmp(target, kExpected, 7) != 0) {
        LogMsg("[ERR] Unexpected prologue at 0x%08X\n", ADDR_DRAW_STRING);
        return;
    }

    DWORD oldProt = 0;
    VirtualProtect(g_trampoline, sizeof(g_trampoline), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampoline, target, 7);
    g_trampoline[7] = 0xE9;
    int32_t backRel = (int32_t)((target + 7) - (g_trampoline + 12));
    memcpy(g_trampoline + 8, &backRel, 4);
    g_origDrawString = (DrawStringFn)(void*)g_trampoline;

    VirtualProtect(target, 7, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_DrawString - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    target[5] = 0x90;
    target[6] = 0x90;
    VirtualProtect(target, 7, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 7);

    LogMsg("[OK] Installed Korean TTF hook on DrawString (0x%08X)!\n", ADDR_DRAW_STRING);
}


// ---------------- v22: Flight HUD text hook (0x0041D680 DrawText) ----------------
// 0x0041D680 loops over a string: control bytes <0x10 set text colour via 0x41D4B0,
// 0xFE xx sets colour, everything else is drawn by call dword ptr [0x5918E4] (DrawChar).
// Prologue is exactly 5 bytes: 56 8B 74 24 08  (push esi ; mov esi,[esp+8])
#define ADDR_FLIGHT_DRAWTEXT   0x0041D680u
#define ADDR_F_HUD_CURSOR_X    0x005A26D8u
#define ADDR_F_HUD_CURSOR_Y    0x005A26D0u
#define ADDR_F_HUD_COLOR       0x00591D8Au
#define ADDR_F_HUD_PALETTE16   0x005971A0u
#define ADDR_F_HUD_LINES16     0x005F3BE0u
#define ADDR_F_HUD_FONT        0x00592648u
#define ADDR_F_HUD_STRIDE      0x005926D2u
#define ADDR_F_HUD_DRAWCHAR    0x005918E4u
#define ADDR_F_LINESTEP        0x00590E6Du
#define ADDR_F_LEFT            0x005918E0u
#define ADDR_F_TOP             0x005A26EAu
#define ADDR_F_RIGHT           0x005926D0u
#define ADDR_F_BOTTOM          0x005A26CCu
#define ADDR_F_SCREENW         0x004EB744u
#define ADDR_F_HUD_FB          0x004EB744u   // 16-bit flight framebuffer base pointer

typedef void (__cdecl *FlightDrawTextFn)(const char* s);
static FlightDrawTextFn g_origFlightDrawText = NULL;
static uint8_t g_trampFlightDraw[32];
static FILE* g_hudLog = NULL;
static std::unordered_map<std::string, int> g_seenHud;
static bool g_flightInfoLogged = false;

static std::string EscapeForLog(const std::string& k) {
    std::string out;
    for (size_t i = 0; i < k.size(); ++i) {
        unsigned char c = (unsigned char)k[i];
        if (c >= 0x20 && c < 0x7F) out.push_back((char)c);
        else { char buf[8]; sprintf_s(buf, "\\x%02X", c); out += buf; }
    }
    return out;
}

// Look up the flight HUD string in the external dictionary.
// Handles the game's highlight tags (0x02 = open, 0x01 = close) -> [ ].
static std::wstring g_goalPatOut;
static const std::wstring* LookupGoalPattern(const char* s) {
    if (!s || !*s) return NULL;
    std::string st(s);
    // Trim trailing spaces for matching while remembering whether trailing space existed
    bool trailSp = (!st.empty() && st.back() == ' ');
    bool leadSp = (!st.empty() && st.front() == ' ');
    std::string t = st;
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t.empty()) return NULL;

    // "<N>% of" -> "<N>%"
    if (t.size() >= 5 && t.size() <= 10 && t.compare(t.size() - 4, 4, "% of") == 0) {
        bool digits = true;
        for (size_t i = 0; i < t.size() - 4; ++i) if (t[i] < '0' || t[i] > '9') { digits = false; break; }
        if (digits) {
            g_goalPatOut = Utf8ToWide(t.substr(0, t.size() - 3));
            if (trailSp) g_goalPatOut += L' ';
            return &g_goalPatOut;
        }
    }

    // Full dynamic suffixes in Mission Goals: "<Name> has arrived.", "<Name> was destroyed." etc.
    static const struct { const char* eng; const wchar_t* ko; } kGoalExact[] = {
        { "has arrived.",    L"도착했다." },
        { "has arrived",     L"도착했다" },
        { "was destroyed.",  L"파괴되었다." },
        { "was destroyed",   L"파괴되었다" },
        { "was captured.",   L"나포되었다." },
        { "was captured",    L"나포되었다" },
        { "was inspected.",  L"검문되었다." },
        { "was inspected",   L"검문되었다" },
        { "was disabled.",   L"무력화되었다." },
        { "was disabled",    L"무력화되었다" },
        { "was boarded.",    L"승선되었다." },
        { "was boarded",     L"승선되었다" },
        { "has survived.",   L"생존했다." },
        { "destroyed.",      L"파괴되었다." },
        { "captured.",       L"나포되었다." },
        { "inspected.",      L"검문되었다." },
        { "disabled.",       L"무력화되었다." },
        { "boarded.",        L"승선되었다." },
        { "survived.",       L"생존했다." },
        { "arrived.",        L"도착했다." },
    };
    for (size_t i = 0; i < sizeof(kGoalExact) / sizeof(kGoalExact[0]); ++i) {
        if (t == kGoalExact[i].eng) {
            g_goalPatOut = (leadSp ? L" " : L"") + std::wstring(kGoalExact[i].ko) + (trailSp ? L" " : L"");
            return &g_goalPatOut;
        }
    }

    static const struct { const char* eng; const wchar_t* ko; } kGoalSuf[] = {
        { " has arrived.", L" 도착했다." },
        { " has arrived",  L" 도착했다" },
        { " was destroyed.", L" 파괴되었다." },
        { " was destroyed",  L" 파괴되었다" },
        { " was captured.",  L" 나포되었다." },
        { " was captured",   L" 나포되었다" },
        { " was inspected.", L" 검문되었다." },
        { " was inspected",  L" 검문되었다" },
        { " was disabled.",  L" 무력화되었다." },
        { " was disabled",   L" 무력화되었다" },
        { " was boarded.",   L" 승선되었다." },
        { " was boarded",    L" 승선되었다" },
        { " has survived.",  L" 생존했다." },
        { " has",            L" " },
        { " was",            L" " },
    };
    for (size_t i = 0; i < sizeof(kGoalSuf) / sizeof(kGoalSuf[0]); ++i) {
        size_t elen = strlen(kGoalSuf[i].eng);
        if (t.size() > elen && t.compare(t.size() - elen, elen, kGoalSuf[i].eng) == 0) {
            std::string name = t.substr(0, t.size() - elen);
            // Only apply " has" / " was" to short single-word/hyphen ship names (e.g. "D-34", "Scutz")
            if (strcmp(kGoalSuf[i].eng, " has") == 0 || strcmp(kGoalSuf[i].eng, " was") == 0) {
                if (name.size() > 24 || name.find(' ') != std::string::npos) continue;
            }
            g_goalPatOut = (leadSp ? L" " : L"") + Utf8ToWide(name) + kGoalSuf[i].ko + (trailSp ? L" " : L"");
            return &g_goalPatOut;
        }
    }
    return NULL;
}

static const std::wstring* LookupFlightDict(const char* s) {
    if (!s || !*s) return NULL;
    std::string raw(s);
    auto it = g_dict.find(raw);
    if (it != g_dict.end()) return &it->second;
    {
        size_t n = raw.size();
        while (n > 1 && (raw[n-1] == '.' || raw[n-1] == '!' || raw[n-1] == '?')) --n;
        if (n != raw.size()) {
            std::string t(raw.data(), n);
            auto jt = g_dict.find(t);
            if (jt != g_dict.end()) return &jt->second;
        }
    }

    // variants: trailing spaces trimmed, tags normalised to [ ], tags stripped
    for (int mode = 0; mode < 4; ++mode) {
        std::string k;
        k.reserve(raw.size());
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
        if (jt != g_dict.end()) return &jt->second;
    }
    return NULL;
}

static bool RenderWideToFlight(const wchar_t* ws) {
    if (!ws || !*ws) return false;
    uint8_t* fbBase = *(uint8_t**)ADDR_F_HUD_FB;
    if (!fbBase || (uintptr_t)fbBase < 0x10000) return false;
    uint32_t* lines = (uint32_t*)ADDR_F_HUD_LINES16;   // array of per-scanline BYTE OFFSETS from fbBase (480 entries)
    short curX = *(short*)ADDR_F_HUD_CURSOR_X;
    short curY = *(short*)ADDR_F_HUD_CURSOR_Y;
    uint8_t colorIdx = *(uint8_t*)ADDR_F_HUD_COLOR;
    uint16_t* palette = (uint16_t*)ADDR_F_HUD_PALETTE16;
    uint16_t px = palette[colorIdx];
    short left = *(short*)ADDR_F_LEFT, right = *(short*)ADDR_F_RIGHT;
    short top = *(short*)ADDR_F_TOP, bottom = *(short*)ADDR_F_BOTTOM;

    int rawH = 10;
    uint8_t* font = *(uint8_t**)ADDR_F_HUD_FONT;
    uint16_t stride = *(uint16_t*)ADDR_F_HUD_STRIDE;
    if (font && stride > 0 && stride < 256) rawH = font[stride + 1];
    if (rawH < 6 || rawH > 24) rawH = 10;
    int drawPx = FlightDrawPx(rawH);

    HFONT hf = GetKoreanFont(drawPx);
    HGDIOBJ oldF = SelectObject(g_memDC, hf);
    SIZE sz = {0, 0};
    int wlen = (int)wcslen(ws);
    GetTextExtentPoint32W(g_memDC, ws, wlen, &sz);
    int bmpW = sz.cx + 4, bmpH = sz.cy + 4;
    static int g_rendLogs = 0;
    if (g_rendLogs < 40) { ++g_rendLogs; LogMsg("[RENDER] x=%d y=%d rawH=%d drawPx=%d w=%d h=%d\n", (int)curX, (int)curY, rawH, drawPx, (int)sz.cx, (int)sz.cy); }
    if (bmpW <= 4 || bmpH <= 4 || bmpW > 640 || bmpH > 80) { SelectObject(g_memDC, oldF); return false; }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = bmpW;
    bmi.bmiHeader.biHeight = -bmpH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    uint32_t* pixels = NULL;
    HBITMAP hbm = CreateDIBSection(g_memDC, &bmi, DIB_RGB_COLORS, (void**)&pixels, NULL, 0);
    if (!hbm || !pixels) { SelectObject(g_memDC, oldF); return false; }
    HGDIOBJ oldB = SelectObject(g_memDC, hbm);
    memset(pixels, 0, (size_t)bmpW * bmpH * 4);
    SetBkMode(g_memDC, TRANSPARENT);
    SetTextColor(g_memDC, RGB(255, 255, 255));
    TextOutW(g_memDC, 0, 0, ws, wlen);
    GdiFlush();

    for (int y = 0; y < bmpH; ++y) {
        int dy = curY + y;
        if (dy < top || dy > bottom || dy < 0 || dy >= 480) continue;
        uint16_t* row = (uint16_t*)(fbBase + lines[dy]);
        uint32_t* srcRow = pixels + y * bmpW;
        for (int x = 0; x < bmpW; ++x) {
            int dx = curX + x;
            if (dx < left || dx > right || dx < 0 || dx >= 640) continue;
            if ((srcRow[x] & 0xFF) >= 0x66) row[dx] = px;
        }
    }
    *(short*)ADDR_F_HUD_CURSOR_X = (short)(curX + sz.cx);
    SelectObject(g_memDC, oldB);
    SelectObject(g_memDC, oldF);
    DeleteObject(hbm);
    return true;
}

static void DumpFlightCodeV24();
static void __cdecl Hooked_FlightDrawText(const char* s) {
    if (!g_origFlightDrawText) return;
    if (!s || !*s) { g_origFlightDrawText(s); return; }

    if (!g_flightInfoLogged) {
        g_flightInfoLogged = true;
        uint32_t dc = *(uint32_t*)ADDR_F_HUD_DRAWCHAR;
        uint16_t stride = *(uint16_t*)ADDR_F_HUD_STRIDE;
        uint8_t* font = *(uint8_t**)ADDR_F_HUD_FONT;
        uint32_t* lines = (uint32_t*)ADDR_F_HUD_LINES16;
        LogMsg("[FLIGHT] DrawCharFn=0x%08X stride=%u fontH=%u line0=0x%08X line1=0x%08X line100=0x%08X line240=0x%08X line479=0x%08X\n",
               dc, stride, (font && stride < 256) ? font[stride + 1] : 0,
               lines[0], lines[1], lines[100], lines[240], lines[479]);
        LogMsg("[FLIGHT2] 4eb744=0x%08X 4f2ac4=0x%08X 4f2ad0=0x%08X 58a280=0x%08X 6b0de0=0x%08X 6b0dd2=0x%04X 4eb740=0x%08X\n",
               *(uint32_t*)0x004EB744u, *(uint32_t*)0x004F2AC4u, *(uint32_t*)0x004F2AD0u,
               *(uint32_t*)0x0058A280u, *(uint32_t*)0x006B0DE0u, *(uint16_t*)0x006B0DD2u, *(uint32_t*)0x004EB740u);
        DumpFlightCodeV24();
    }

    if (g_hudLog && g_seenHud.size() < 2000) {
        std::string k(s);
        if (k.size() >= 2 && k.size() <= 300 && g_seenHud.find(k) == g_seenHud.end()) {
            g_seenHud[k] = 1;
            fprintf(g_hudLog, "%s\n", EscapeForLog(k).c_str());
            fflush(g_hudLog);
        }
    }

    // Only render when the active flight renderer is the 16-bit one (0x479430) and its
    // scanline table is live. Anything else falls straight through to the original code.
    uint32_t dcFn = *(uint32_t*)ADDR_F_HUD_DRAWCHAR;
    if (dcFn == 0x00479430u || dcFn == 0x00479710u) {
        const std::wstring* ko = LookupFlightDict(s);
        if (!ko) ko = LookupGoalPattern(s);
        if (ko) {
            static int g_hudKoLogs = 0;
            short bx = *(short*)ADDR_F_HUD_CURSOR_X, by = *(short*)ADDR_F_HUD_CURSOR_Y;
            bool ok = RenderWideToFlight(ko->c_str());
            if (g_hudKoLogs < 60) { ++g_hudKoLogs; LogMsg("[HUDKO] ok=%d x=%d y=%d col=%u '%s'\n", (int)ok, bx, by, *(uint8_t*)ADDR_F_HUD_COLOR, s); }
            if (ok) return;
        }
    }
    g_origFlightDrawText(s);
}

static void InstallFlightDrawTextHook() {
    uint8_t* target = (uint8_t*)ADDR_FLIGHT_DRAWTEXT;
    static const uint8_t kExp[5] = {0x56, 0x8B, 0x74, 0x24, 0x08};
    if (memcmp(target, kExp, 5) != 0) {
        LogMsg("[ERR] Unexpected prologue at FlightDrawText (0x%08X): %02X %02X %02X %02X %02X\n",
               ADDR_FLIGHT_DRAWTEXT, target[0], target[1], target[2], target[3], target[4]);
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(g_trampFlightDraw, sizeof(g_trampFlightDraw), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampFlightDraw, target, 5);
    g_trampFlightDraw[5] = 0xE9;
    int32_t backRel = (int32_t)((target + 5) - (g_trampFlightDraw + 10));
    memcpy(g_trampFlightDraw + 6, &backRel, 4);
    g_origFlightDrawText = (FlightDrawTextFn)(void*)g_trampFlightDraw;

    VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_FlightDrawText - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    VirtualProtect(target, 5, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 5);

    fopen_s(&g_hudLog, "tie95_hud_strings.txt", "w");
    LogMsg("[OK] Installed flight HUD Hooked_FlightDrawText on 0x%08X!\n", ADDR_FLIGHT_DRAWTEXT);
}


static void DumpFlightCodeV24() {
    struct Range { uint32_t start; uint32_t len; };
    Range ranges[] = {
        { 0x00479900u, 0x0400u },   // rest of 0x479710 (pixel write loop) + 0x4799xx
        { 0x00479A80u, 0x0300u },   // tail of 0x479710 / neighbour fn
        { 0x00479C00u, 0x0100u },   // helpers called by drawchar
    };
    FILE* bf = NULL;
    fopen_s(&bf, "tie95_flight_code2.bin", "wb");
    if (bf) {
        for (size_t i = 0; i < sizeof(ranges)/sizeof(ranges[0]); ++i) {
            fwrite(&ranges[i].start, 4, 1, bf);
            fwrite(&ranges[i].len, 4, 1, bf);
            fwrite((void*)ranges[i].start, 1, ranges[i].len, bf);
        }
        fclose(bf);
        LogMsg("[OK] Wrote tie95_flight_code2.bin\n");
    }
}


// ---- v28: direct FlightDrawChar (0x00479710) hook to find the message-line drawing path ----
#define ADDR_FLIGHT_DRAWCHAR 0x00479710u
typedef void (__cdecl *FlightDrawCharFn)(char c);
static FlightDrawCharFn g_origFlightDrawChar = NULL;
static uint8_t g_trampFlightDrawChar[32];
static FILE* g_drawCharLog = NULL;
static std::unordered_map<uint32_t, int> g_seenDrawCharRA;

static void __cdecl Hooked_FlightDrawChar(char c) {
    if (g_drawCharLog && g_seenDrawCharRA.size() < 500) {
        uint32_t ra = (uint32_t)(uintptr_t)_ReturnAddress();
        if (g_seenDrawCharRA.find(ra) == g_seenDrawCharRA.end()) {
            g_seenDrawCharRA[ra] = 1;
            fprintf(g_drawCharLog, "[DC RA=0x%08X] '%c' 0x%02X\n", ra, (c >= 32 && c < 127) ? c : '.', (unsigned char)c);
            fflush(g_drawCharLog);
        }
    }
    g_origFlightDrawChar(c);
}

static uint8_t g_trampFlightDrawChar2[32];
static FlightDrawCharFn g_origFlightDrawChar2 = NULL;

static void __cdecl Hooked_FlightDrawChar2(char c) {
    if (g_drawCharLog && g_seenDrawCharRA.size() < 800) {
        uint32_t ra = (uint32_t)(uintptr_t)_ReturnAddress();
        if (g_seenDrawCharRA.find(ra) == g_seenDrawCharRA.end()) {
            g_seenDrawCharRA[ra] = 1;
            fprintf(g_drawCharLog, "[DC2 RA=0x%08X] '%c' 0x%02X\n", ra, (c >= 32 && c < 127) ? c : '.', (unsigned char)c);
            fflush(g_drawCharLog);
        }
    }
    g_origFlightDrawChar2(c);
}

static void InstallOneDrawCharHook(uint32_t addr, uint8_t* tramp, FlightDrawCharFn* orig, void* handler) {
    uint8_t* target = (uint8_t*)addr;
    static const uint8_t kExp[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x2C};
    if (memcmp(target, kExp, 6) != 0) {
        LogMsg("[ERR] Unexpected prologue at DrawChar 0x%08X\n", addr);
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(tramp, 32, PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(tramp, target, 6);
    tramp[6] = 0xE9;
    int32_t backRel = (int32_t)((target + 6) - (tramp + 11));
    memcpy(tramp + 7, &backRel, 4);
    *orig = (FlightDrawCharFn)(void*)tramp;

    VirtualProtect(target, 6, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)handler - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    target[5] = 0x90;
    VirtualProtect(target, 6, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 6);
    LogMsg("[OK] Hooked DrawChar 0x%08X\n", addr);
}

static void InstallFlightDrawCharHook() {
    InstallOneDrawCharHook(ADDR_FLIGHT_DRAWCHAR, g_trampFlightDrawChar, &g_origFlightDrawChar, (void*)Hooked_FlightDrawChar);
    InstallOneDrawCharHook(0x00479430u, g_trampFlightDrawChar2, &g_origFlightDrawChar2, (void*)Hooked_FlightDrawChar2);
    fopen_s(&g_drawCharLog, "tie95_drawchar_ra.txt", "w");
}


static void ScanTextRefsV31() {
    uint8_t* text = (uint8_t*)0x00401000u;
    size_t sz = 0x000DA860u;
    uint32_t needles[2] = { 0x005F3BE0u, 0x005971A0u };
    const char* names[2] = { "LINES_5F3BE0", "PAL_5971A0" };
    FILE* bf = NULL;
    fopen_s(&bf, "tie95_text_refs.bin", "wb");
    int total = 0;
    for (int t = 0; t < 2; ++t) {
        int hits = 0;
        for (size_t i = 0; i + 4 <= sz; ++i) {
            uint32_t v;
            memcpy(&v, text + i, 4);
            if (v == needles[t]) {
                uint32_t at = (uint32_t)(uintptr_t)(text + i);
                if (hits < 40) LogMsg("[REF] %s at 0x%08X\n", names[t], at);
                ++hits;
                if (bf) {
                    uint32_t start = at - 0x40, len = 0x80;
                    fwrite(&start, 4, 1, bf);
                    fwrite(&len, 4, 1, bf);
                    fwrite((void*)(uintptr_t)start, 1, len, bf);
                }
                ++total;
            }
        }
        LogMsg("[REF] %s total=%d\n", names[t], hits);
    }
    if (bf) fclose(bf);
    LogMsg("[OK] Wrote tie95_text_refs.bin (%d regions)\n", total);
}


// ---- v32: watchdog that records switches of the "current DrawChar" pointer [0x5918E4] ----
static DWORD WINAPI DrawCharWatchThread(LPVOID) {
    uint32_t last = 0xFFFFFFFFu;
    uint32_t lastFont = 0xFFFFFFFFu;
    for (int i = 0; i < 3600 * 10; ++i) {   // ~30 min at 500ms
        uint32_t cur = *(uint32_t*)0x005918E4u;
        uint32_t fnt = *(uint32_t*)0x00592648u;
        if (cur != last || fnt != lastFont) {
            last = cur; lastFont = fnt;
            LogMsg("[PTR] 5918E4=0x%08X 592648=0x%08X\n", cur, fnt);
        }
        Sleep(300);
    }
    return 0;
}


// ---- v34: hook SetCursorXY (0x41D460) to log caller RA + coordinates ----
#define ADDR_SETCURSOR 0x0041D460u
typedef void (__cdecl *SetCursorFn)(short x, short y);
static SetCursorFn g_origSetCursor = NULL;
static uint8_t g_trampSetCursor[16];
static std::unordered_map<uint32_t,int> g_seenSetCur;

static void __cdecl Hooked_SetCursor(short x, short y) {
    if (g_seenSetCur.size() < 120) {
        uint32_t ra = (uint32_t)(uintptr_t)_ReturnAddress();
        if (ra != 0x00456643u && g_seenSetCur.find(ra) == g_seenSetCur.end()) {
            g_seenSetCur[ra] = 1;
            LogMsg("[CUR RA=0x%08X] x=%d y=%d\n", ra, (int)x, (int)y);
        }
    }
    g_origSetCursor(x, y);
}

static void InstallSetCursorHook() {
    uint8_t* target = (uint8_t*)ADDR_SETCURSOR;
    static const uint8_t kExp[5] = {0x66, 0x8B, 0x44, 0x24, 0x08};
    if (memcmp(target, kExp, 5) != 0) {
        LogMsg("[ERR] Unexpected prologue at SetCursorXY (0x%08X)\n", ADDR_SETCURSOR);
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(g_trampSetCursor, sizeof(g_trampSetCursor), PAGE_EXECUTE_READWRITE, &oldProt);
    memcpy(g_trampSetCursor, target, 5);
    g_trampSetCursor[5] = 0xE9;
    int32_t backRel = (int32_t)((target + 5) - (g_trampSetCursor + 10));
    memcpy(g_trampSetCursor + 6, &backRel, 4);
    g_origSetCursor = (SetCursorFn)(void*)g_trampSetCursor;

    VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t hookRel = (int32_t)((uint8_t*)Hooked_SetCursor - (target + 5));
    memcpy(target + 1, &hookRel, 4);
    VirtualProtect(target, 5, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    LogMsg("[OK] Hooked SetCursorXY 0x%08X\n", ADDR_SETCURSOR);
}


static void DumpMsgRendererV35() {
    struct Range { uint32_t start; uint32_t len; };
    Range ranges[] = {
        { 0x00456380u, 0x01C0u },   // start of the message-line renderer (before 0x456540)
        { 0x004568C0u, 0x0160u },   // neighbour (0x45695E etc.)
    };
    FILE* bf = NULL;
    fopen_s(&bf, "tie95_msg_code2.bin", "wb");
    if (bf) {
        for (size_t i = 0; i < sizeof(ranges)/sizeof(ranges[0]); ++i) {
            fwrite(&ranges[i].start, 4, 1, bf);
            fwrite(&ranges[i].len, 4, 1, bf);
            fwrite((void*)ranges[i].start, 1, ranges[i].len, bf);
        }
        fclose(bf);
        LogMsg("[OK] Wrote tie95_msg_code2.bin\n");
    }
}


// ---- v37: hook the message-line char loop at 0x4565a1 (push eax; call [0x5918e4]) ----
extern "C" { char* g_msgSkipPtr = NULL; }


static std::wstring g_patOut;

static std::string TrimSpaces(std::string x) {
    while (!x.empty() && (x.front() == ' ' || x.front() == '\t')) x.erase(x.begin());
    while (!x.empty() && (x.back() == ' ' || x.back() == '\t')) x.pop_back();
    return x;
}

static std::string StripPunctEnd(std::string x) {
    x = TrimSpaces(x);
    while (!x.empty() && (x.back() == '.' || x.back() == '!' || x.back() == '?')) x.pop_back();
    return TrimSpaces(x);
}

static std::string StripBrackets(std::string x) {
    std::string out;
    out.reserve(x.size());
    for (char ch : x) if (ch != '[' && ch != ']') out.push_back(ch);
    return out;
}

static const wchar_t* CraftNameKo(const std::string& n) {
    if (n == "Y-wing" || n == "Y-wings") return L"Y-윙";
    if (n == "X-wing" || n == "X-wings") return L"X-윙";
    if (n == "A-wing" || n == "A-wings") return L"A-윙";
    if (n == "B-wing" || n == "B-wings") return L"B-윙";
    if (n == "Z-95 Headhunter" || n == "Z-95 Headhunters" || n == "Z-95") return L"Z-95 헤드헌터";
    if (n == "Freighter" || n == "Freighters") return L"화물선";
    if (n == "Transport" || n == "Transports") return L"수송선";
    if (n == "Assault Transport" || n == "Assault Transports") return L"돌격 수송선";
    if (n == "Shuttle" || n == "Shuttles") return L"셔틀";
    if (n == "Container" || n == "Containers") return L"컨테이너";
    if (n == "TIE Fighter" || n == "TIE Fighters") return L"타이 파이터";
    if (n == "TIE Bomber" || n == "TIE Bombers") return L"타이 봄버";
    if (n == "TIE Interceptor" || n == "TIE Interceptors") return L"타이 인터셉터";
    if (n == "TIE Advanced" || n == "TIE Advanceds") return L"타이 어드밴스드";
    if (n == "TIE Defender" || n == "TIE Defenders") return L"타이 디펜더";
    if (n == "Corvette" || n == "Corvettes" || n == "Corellian Corvette") return L"코르벳";
    if (n == "Frigate" || n == "Frigates" || n == "Nebulon-B Frigate") return L"프리깃";
    if (n == "Star Destroyer" || n == "Star Destroyers") return L"스타 디스트로이어";
    if (n == "Cruiser" || n == "Cruisers" || n == "Calamari Cruiser") return L"순양함";
    if (n == "Interdictor" || n == "Interdictor Cruiser") return L"인터딕터";
    if (n == "Gunboat" || n == "Gunboats" || n == "Assault Gunboat") return L"어설트 건보트";
    if (n == "Missile Boat" || n == "Missile Boats") return L"미사일 보트";
    if (n == "Platform" || n == "Platforms") return L"플랫폼";
    if (n == "Buoy" || n == "Buoys") return L"부표";
    if (n == "Tug" || n == "Tugs") return L"예인선";
    if (n == "Heavy Lifter") return L"중량 수송기";
    if (n == "Probe" || n == "Probes") return L"정찰기";
    if (n == "Mine" || n == "Mines") return L"기뢰";
    if (n == "Satellite" || n == "Satellites") return L"위성";
    return NULL;
}

static std::wstring ReplaceShipPrefixKo(const std::string& raw) {
    static const struct { const char* en; const wchar_t* ko; } kPref[] = {
        { "Corellian Corvette ", L"코렐리안 코르벳 " },
        { "Corellian Transport ", L"코렐리안 수송선 " },
        { "Nebulon-B Frigate ", L"네불론-B 프리깃 " },
        { "Assault Transport ", L"돌격 수송선 " },
        { "Assault Gunboat ", L"어설트 건보트 " },
        { "Missile Boat ", L"미사일 보트 " },
        { "Star Destroyer ", L"스타 디스트로이어 " },
        { "TIE Interceptor ", L"타이 인터셉터 " },
        { "TIE Advanced ", L"타이 어드밴스드 " },
        { "TIE Defender ", L"타이 디펜더 " },
        { "TIE Fighter ", L"타이 파이터 " },
        { "TIE Bomber ", L"타이 봄버 " },
        { "Freighter ", L"화물선 " },
        { "Transport ", L"수송선 " },
        { "Shuttle ", L"셔틀 " },
        { "Container ", L"컨테이너 " },
        { "Corvette ", L"코르벳 " },
        { "Frigate ", L"프리깃 " },
        { "Gunboat ", L"어설트 건보트 " },
        { "Platform ", L"플랫폼 " },
        { "Y-wing ", L"Y-윙 " },
        { "X-wing ", L"X-윙 " },
        { "A-wing ", L"A-윙 " },
        { "B-wing ", L"B-윙 " },
        { "Z-95 ", L"Z-95 " },
        { "Buoy ", L"부표 " },
    };
    std::string x = TrimSpaces(StripBrackets(raw));
    for (size_t i = 0; i < sizeof(kPref)/sizeof(kPref[0]); ++i) {
        size_t plen = strlen(kPref[i].en);
        if (strncmp(x.c_str(), kPref[i].en, plen) == 0) {
            return std::wstring(kPref[i].ko) + Utf8ToWide(x.substr(plen));
        }
    }
    return Utf8ToWide(x);
}

static std::wstring ReplaceCallsignSuffixKo(const std::string& raw) {
    static const struct { const char* en; const wchar_t* ko; } kTail[] = {
        { "attacking target", L"표적 공격 중" },
        { "patrolling for craft to attack", L"적 기체 탐색·순찰 중" },
        { "setting up for attack run", L"공격 접근 준비 중" },
        { "returning to base", L"기지 귀환 중" },
        { "returning to mothership", L"모함 귀환 중" },
        { "entering hyperspace", L"하이퍼스페이스 진입 중" },
        { "departing", L"이탈 중" },
        { "standing by", L"대기 중" },
        { "inspecting", L"검문 중" },
        { "boarding", L"승선 중" },
        { "capturing", L"나포 중" },
        { "escorting", L"호위 중" },
        { "disabling", L"무력화 중" },
        { "destroying", L"파괴 중" },
        { "awaiting orders", L"명령 대기 중" },
        { "on patrol", L"순찰 중" },
        { "under attack", L"공격받는 중" },
        { "disabled", L"무력화됨" },
        { "destroyed", L"파괴됨" },
        { "captured", L"나포됨" },
        { "inspected", L"검문 완료" },
        { "boarded", L"승선 완료" },
        { "arrived", L"도착" },
    };
    std::string x = StripPunctEnd(raw);
    for (size_t i = 0; i < sizeof(kTail)/sizeof(kTail[0]); ++i) {
        if (_stricmp(x.c_str(), kTail[i].en) == 0) return kTail[i].ko;
    }
    return Utf8ToWide(x);
}

static const wchar_t* TranslateMessagePattern(const char* s) {
    if (!s || !*s) return NULL;
    std::string src(s);
    std::string clean = StripPunctEnd(src);

    // 1. "New craft alert, [<num> <craft>] at [<dist>] km"
    if (strncmp(s, "New craft alert, [", 18) == 0) {
        const char* a = s + 18;
        const char* bend = strchr(a, ']');
        if (!bend) return NULL;
        std::string mid(a, bend - a);
        const char* at = strstr(bend, " at [");
        if (!at) return NULL;
        const char* d = at + 5;
        const char* dend = strchr(d, ']');
        if (!dend) return NULL;
        std::string dist = TrimSpaces(std::string(d, dend - d));
        size_t sp = mid.find(' ');
        std::string num = (sp == std::string::npos) ? mid : mid.substr(0, sp);
        std::string name = (sp == std::string::npos) ? "" : TrimSpaces(mid.substr(sp + 1));
        const wchar_t* nameKo = CraftNameKo(name);
        g_patOut = L"신규 함선 경보: [";
        g_patOut += Utf8ToWide(num);
        g_patOut += L" ";
        g_patOut += nameKo ? nameKo : Utf8ToWide(name);
        g_patOut += L"] ";
        g_patOut += Utf8ToWide(dist);
        g_patOut += L" km";
        return g_patOut.c_str();
    }

    // 2. "<X> has been <state>" (inspected / destroyed / disabled / captured / boarded)
    static const struct { const char* eng; const wchar_t* ko; } kBeen[] = {
        { " has been inspected", L" 검문 완료" },
        { " has been [inspected", L" [검문 완료]" },
        { " has been destroyed", L" 파괴됨" },
        { " has been [destroyed", L" [파괴됨]" },
        { " has been disabled", L" 무력화됨" },
        { " has been [disabled", L" [무력화됨]" },
        { " has been captured", L" 나포됨" },
        { " has been [captured", L" [나포됨]" },
        { " has been boarded", L" 승선 완료" },
        { " has been [boarded", L" [승선 완료]" },
        { " has arrived", L" 도착" },
        { " has entered hyperspace", L" 하이퍼스페이스 진입" },
        { " has left the area", L" 구역 이탈" },
        { " has escaped", L" 탈출" },
        { " is under attack", L" 공격받는 중" },
        { " is being boarded", L" 승선 진행 중" },
    };
    for (size_t i = 0; i < sizeof(kBeen)/sizeof(kBeen[0]); ++i) {
        size_t pos = clean.find(kBeen[i].eng);
        if (pos != std::string::npos && pos > 0) {
            std::string subj = clean.substr(0, pos);
            g_patOut = ReplaceShipPrefixKo(subj) + kBeen[i].ko;
            return g_patOut.c_str();
        }
    }

    // 2b. "<X> has docked with [<Y>]" (or without brackets)
    {
        size_t dp = clean.find(" has docked with ");
        if (dp != std::string::npos && dp > 0) {
            std::string subj = clean.substr(0, dp);
            std::string target = TrimSpaces(clean.substr(dp + 17));
            if (!target.empty() && target.front() == '[') target.erase(target.begin());
            if (!target.empty() && target.back() == ']') target.pop_back();
            g_patOut = ReplaceShipPrefixKo(subj) + L" 도킹 완료: " + ReplaceShipPrefixKo(target);
            return g_patOut.c_str();
        }
    }

    // 3. "[<num> <craft>] from FG [<fg>] entering area at [<dist>] km"
    //    or "<X> entering area at <dist> km"
    {
        size_t ea = clean.find(" entering area at ");
        if (ea != std::string::npos && ea > 0) {
            std::string subj = TrimSpaces(StripBrackets(clean.substr(0, ea)));
            std::string rest = TrimSpaces(StripBrackets(clean.substr(ea + 18)));
            size_t kmPos = rest.find(" km");
            std::string dist = (kmPos != std::string::npos) ? TrimSpaces(rest.substr(0, kmPos)) : rest;
            size_t fgPos = subj.find(" from FG ");
            if (fgPos != std::string::npos) {
                std::string left = TrimSpaces(subj.substr(0, fgPos));
                std::string fg = TrimSpaces(subj.substr(fgPos + 9));
                size_t sp = left.find(' ');
                std::string num = (sp == std::string::npos) ? "" : left.substr(0, sp);
                std::string name = (sp == std::string::npos) ? left : TrimSpaces(left.substr(sp + 1));
                const wchar_t* nameKo = CraftNameKo(name);
                g_patOut = Utf8ToWide(fg) + L" 편대 " + (nameKo ? std::wstring(nameKo) : Utf8ToWide(name));
                if (!num.empty()) g_patOut += L" " + Utf8ToWide(num) + L"기";
                g_patOut += L" 구역 진입 (" + Utf8ToWide(dist) + L" km)";
                return g_patOut.c_str();
            }
            g_patOut = ReplaceShipPrefixKo(subj) + L" 구역 진입 (" + Utf8ToWide(dist) + L" km)";
            return g_patOut.c_str();
        }
    }

    // 4. "Bonus points awarded: <n>"
    if (strncmp(clean.c_str(), "Bonus points awarded: ", 22) == 0) {
        g_patOut = L"보너스 점수 획득: " + Utf8ToWide(clean.substr(22));
        return g_patOut.c_str();
    }

    // 5. "Time accelerated to [<n>]X normal time"
    if (strncmp(clean.c_str(), "Time accelerated to ", 20) == 0) {
        std::string rest = StripBrackets(clean.substr(20));
        size_t xp = rest.find('X');
        std::string mult = (xp != std::string::npos) ? TrimSpaces(rest.substr(0, xp)) : rest;
        g_patOut = L"시간 가속: " + Utf8ToWide(mult) + L"배";
        return g_patOut.c_str();
    }

    // 6. "Brightness set to level [<n>]"
    if (strncmp(clean.c_str(), "Brightness set to level ", 24) == 0) {
        g_patOut = L"밝기 단계: " + Utf8ToWide(StripBrackets(clean.substr(24)));
        return g_patOut.c_str();
    }

    // 7. "Message acknowledged: [<unit>] <status>"
    if (strncmp(clean.c_str(), "Message acknowledged: ", 22) == 0) {
        std::string rest = TrimSpaces(clean.substr(22));
        size_t rb = rest.find(']');
        if (rb != std::string::npos) {
            std::string unit = rest.substr(0, rb + 1);
            std::string status = TrimSpaces(rest.substr(rb + 1));
            g_patOut = L"명령 수신: " + ReplaceShipPrefixKo(unit);
            if (!status.empty()) g_patOut += L" " + ReplaceCallsignSuffixKo(status);
            return g_patOut.c_str();
        }
        g_patOut = L"명령 수신: " + ReplaceShipPrefixKo(rest);
        return g_patOut.c_str();
    }

    // 8. "[<unit>] reporting in: <status>"
    {
        size_t rp = clean.find(" reporting in: ");
        if (rp != std::string::npos && rp > 0) {
            std::string unit = clean.substr(0, rp);
            std::string status = clean.substr(rp + 15);
            g_patOut = ReplaceShipPrefixKo(unit) + L" 보고: " + ReplaceCallsignSuffixKo(status);
            return g_patOut.c_str();
        }
    }

    return NULL;
}

static int g_lastMsgX = 0, g_lastMsgY = 0, g_lastMsgW = 0, g_lastMsgH = 0;

static void EraseLastKoreanMessage() {
    if (g_lastMsgW <= 0 || g_lastMsgH <= 0) return;
    uint8_t* fbBase = *(uint8_t**)ADDR_F_HUD_FB;
    uint32_t* lines = (uint32_t*)ADDR_F_HUD_LINES16;
    if (!fbBase || (uintptr_t)fbBase < 0x10000) return;
    int x0 = g_lastMsgX, x1 = g_lastMsgX + g_lastMsgW;
    if (x0 < 0) x0 = 0;
    if (x1 > 640) x1 = 640;
    if (x1 <= x0) return;
    int midY = g_lastMsgY + g_lastMsgH / 2;
    if (midY < 0 || midY >= 480) return;
    uint16_t* row = (uint16_t*)(fbBase + lines[midY]);
    std::unordered_map<uint16_t,int> freq;
    for (int x = x0; x < x1; ++x) freq[row[x]]++;
    uint16_t bg = row[x0]; int best = -1;
    for (auto& kv : freq) if (kv.second > best) { best = kv.second; bg = kv.first; }
    for (int y = g_lastMsgY; y < g_lastMsgY + g_lastMsgH && y < 480; ++y) {
        if (y < 0) continue;
        uint16_t* r = (uint16_t*)(fbBase + lines[y]);
        for (int x = x0; x < x1; ++x) r[x] = bg;
    }
    static int g_eraseLogs = 0;
    if (g_eraseLogs < 20) { ++g_eraseLogs; LogMsg("[MSGERASE] rect x=%d y=%d w=%d h=%d bg=0x%04X\n", g_lastMsgX, g_lastMsgY, g_lastMsgW, g_lastMsgH, bg); }
}

extern "C" int __cdecl MsgCharHook(int c, const char* curPtr, int count) {
    static int g_msgCalls = 0;
    if (g_msgCalls < 40) { ++g_msgCalls; LogMsg("[MSGCALL] c=%d(0x%02X) count=%d s='%s'\n", c, (unsigned char)c, count, curPtr ? curPtr : "(null)"); }
    if (count != 0 || !curPtr) return 0;
    const char* s = curPtr;
    if ((uintptr_t)s < 0x00400000u || (uintptr_t)s > 0x7FFFFFFFu) return 0;
    {
        static int g_bgLogs = 0;
        if (g_bgLogs < 80) {
            ++g_bgLogs;
            LogMsg("[MSGBG] flag=0x%02X curCol=%u fda=%u fc=%u f210=%u f200=%u f230=%u s='%.40s'\n",
                   (unsigned)*(uint8_t*)0x00584d10u,
                   (unsigned)*(uint8_t*)0x00591d8au,
                   (unsigned)*(uint16_t*)0x00595fdau,
                   (unsigned)*(uint16_t*)0x005fd1fcu,
                   (unsigned)*(uint16_t*)0x005fd210u,
                   (unsigned)*(uint32_t*)0x005fd200u,
                   (unsigned)*(uint32_t*)0x005fd230u,
                   s);
        }
    }
    const std::wstring* ko = LookupFlightDict(s);
    if (!ko) {
        size_t n = strlen(s);
        if (n > 1 && (s[n-1] == '.' || s[n-1] == '!' || s[n-1] == '?')) {
            std::string tmp(s, n - 1);
            ko = LookupFlightDict(tmp.c_str());
        }
    }
    const wchar_t* pat = NULL;
    if (!ko) {
        pat = TranslateMessagePattern(s);
        if (!pat) return 0;
    }
    const wchar_t* text = ko ? ko->c_str() : pat;
    EraseLastKoreanMessage();
    short xBefore = *(short*)ADDR_F_HUD_CURSOR_X;
    short yBefore = *(short*)ADDR_F_HUD_CURSOR_Y;

    int rawH2 = 10;
    {
        uint8_t* font2 = *(uint8_t**)ADDR_F_HUD_FONT;
        uint16_t stride2 = *(uint16_t*)ADDR_F_HUD_STRIDE;
        if (font2 && stride2 > 0 && stride2 < 256) rawH2 = font2[stride2 + 1];
        if (rawH2 < 6 || rawH2 > 24) rawH2 = 10;
    }
    int totalW = MeasureKoreanWidth(text, rawH2);
    if (totalW > 600) {
        // split into two lines at the space nearest the middle
        int len = (int)wcslen(text);
        int mid = len / 2, k = -1;
        for (int d = 0; d < len; ++d) {
            if (mid - d > 0 && text[mid - d] == L' ') { k = mid - d; break; }
            if (mid + d < len && text[mid + d] == L' ') { k = mid + d; break; }
        }
        if (k > 0) {
            std::wstring l1(text, k), l2(text + k + 1);
            short y1 = (short)(yBefore - 22);
            *(short*)ADDR_F_HUD_CURSOR_Y = y1;
            RenderWideToFlight(l1.c_str());
            short w1 = *(short*)ADDR_F_HUD_CURSOR_X;
            *(short*)ADDR_F_HUD_CURSOR_Y = yBefore;
            *(short*)ADDR_F_HUD_CURSOR_X = xBefore;
            RenderWideToFlight(l2.c_str());
            short w2 = *(short*)ADDR_F_HUD_CURSOR_X;
            g_lastMsgX = xBefore; g_lastMsgY = y1;
            g_lastMsgW = (int)(w1 - xBefore) > (int)(w2 - xBefore) ? (int)(w1 - xBefore) : (int)(w2 - xBefore);
            g_lastMsgH = (int)(yBefore - y1) + 30;
            g_msgSkipPtr = (char*)(s + strlen(s) - 1);
            static int g_2lineLogs = 0;
            if (g_2lineLogs < 20) { ++g_2lineLogs; LogMsg("[MSG2LINE] w=%d '%s'\n", totalW, s); }
            return 1;
        }
    }

    if (!RenderWideToFlight(text)) return 0;
    short xAfter = *(short*)ADDR_F_HUD_CURSOR_X;
    g_lastMsgX = xBefore; g_lastMsgY = yBefore; g_lastMsgW = (int)(xAfter - xBefore); g_lastMsgH = 30;
    size_t len = strlen(s);
    if (len == 0) return 0;
    g_msgSkipPtr = (char*)(s + len - 1);   // loop does inc esi after this, so land on the NUL
    static int g_msgHookLogs = 0;
    if (g_msgHookLogs < 30) { ++g_msgHookLogs; LogMsg("[MSGKO] '%s' -> ok\n", s); }
    return 1;
}

__declspec(naked) void MsgCharStub() {
    __asm {
        pushfd
        pushad
        mov eax, dword ptr [esp+28]
        mov ecx, dword ptr [esp+4]
        mov edx, dword ptr [esp]
        push edx
        push ecx
        push eax
        call MsgCharHook
        add esp, 12
        test eax, eax
        je  nothandled
        mov ecx, dword ptr [g_msgSkipPtr]
        mov dword ptr [esp+4], ecx
        popad
        popfd
        push eax
        mov eax, 0x004565A8
        jmp eax
nothandled:
        popad
        popfd
        push eax
        mov edx, 0x005918E4
        mov eax, dword ptr [edx]
        call eax
        mov eax, 0x004565A8
        jmp eax
    }
}


// ---- v71: one-time runtime scan to locate the Message Log (L key) drawing routine ----

// ---- v72: dump Message Log renderer code bytes (0x004568C0..0x00456A20) into log ----
static void DumpMsgLogCode() {
    uint8_t* p = (uint8_t*)0x004568C0u;
    size_t n = 0x160;
    LogMsg("[MLOG-HEX] 0x004568C0 len=0x%X\n", (unsigned)n);
    for (size_t i = 0; i < n; i += 16) {
        char buf[128];
        int k = sprintf_s(buf, "%08X: ", (unsigned)(0x004568C0u + i));
        for (size_t j = 0; j < 16 && i + j < n; ++j)
            k += sprintf_s(buf + k, sizeof(buf) - k, "%02X ", p[i + j]);
        LogMsg("[MLOG-HEX] %s\n", buf);
    }
    // Also dump bytes around 0x0045672D (possible second queue reader)
    uint8_t* q = (uint8_t*)0x00456710u;
    size_t qn = 0xA0;
    LogMsg("[MLOG-HEX] 0x00456710 len=0x%X\n", (unsigned)qn);
    for (size_t i = 0; i < qn; i += 16) {
        char buf[128];
        int k = sprintf_s(buf, "%08X: ", (unsigned)(0x00456710u + i));
        for (size_t j = 0; j < 16 && i + j < qn; ++j)
            k += sprintf_s(buf + k, sizeof(buf) - k, "%02X ", q[i + j]);
        LogMsg("[MLOG-HEX] %s\n", buf);
    }
}


// ---- v74: dump Message Log renderer (0x0042E6C0..0x0042E8C0) hex bytes into log ----

// ---- v75: dump 0x0041D6D0 (40B) + 0x0042EC90..0x0042EE20 (Message Log row drawer) ----

// ---- v76: dump 0x00457280..0x00457520 (Message Log left msg x=1 + right timestamp x=593) ----

// ---- v77: Message Log (L key) Korean hook at 0x00457393 (push eax; call [0x5918E4]) ----
extern "C" { char* g_mlogSkipPtr = NULL; }
extern "C" int __cdecl MsgLogCharHook(int c, const char* curPtr) {
    (void)c;
    if (!curPtr) return 0;
    if ((uintptr_t)curPtr < 0x00400000u || (uintptr_t)curPtr > 0x7FFFFFFFu) return 0;
    short xBefore = *(short*)ADDR_F_HUD_CURSOR_X;
    if (xBefore > 16) return 0;   // only trigger at the start of a Message Log line (x=1)
    const char* s = curPtr;
    size_t len = strlen(s);
    if (len < 2 || len > 240) return 0;

    const std::wstring* ko = LookupFlightDict(s);
    if (!ko && (s[len - 1] == '.' || s[len - 1] == '!' || s[len - 1] == '?')) {
        std::string tmp(s, len - 1);
        ko = LookupFlightDict(tmp.c_str());
    }
    const wchar_t* pat = NULL;
    if (!ko) {
        pat = TranslateMessagePattern(s);
        if (!pat) return 0;
    }
    const wchar_t* text = ko ? ko->c_str() : pat;
    if (!RenderWideToFlight(text)) return 0;
    g_mlogSkipPtr = (char*)(s + len - 1);
    static int g_mlogOkLogs = 0;
    if (g_mlogOkLogs < 30) { ++g_mlogOkLogs; LogMsg("[MLOGKO] x=%d y=%d '%s' -> ok\n", (int)xBefore, (int)*(short*)ADDR_F_HUD_CURSOR_Y, s); }
    return 1;
}

static void __declspec(naked) MsgLogCharStub() {
    __asm {
        pushfd
        pushad
        push esi
        push eax
        call MsgLogCharHook
        add esp, 8
        test eax, eax
        jz mlog_orig
        popad
        mov esi, dword ptr [g_mlogSkipPtr]
        popfd
        push eax
        mov eax, 0x0045739A
        jmp eax
    mlog_orig:
        popad
        popfd
        push eax
        mov edx, 0x005918E4
        mov eax, dword ptr [edx]
        call eax
        mov eax, 0x0045739A
        jmp eax
    }
}

static void InstallMsgLogHook() {
    uint8_t* target = (uint8_t*)0x00457393u;
    static const uint8_t kExp[7] = {0x50, 0xFF, 0x15, 0xE4, 0x18, 0x59, 0x00};
    if (memcmp(target, kExp, 7) != 0) {
        LogMsg("[ERR] Unexpected bytes at Message Log char call 0x457393: %02X %02X %02X %02X %02X %02X %02X\n",
               target[0], target[1], target[2], target[3], target[4], target[5], target[6]);
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(target, 7, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t rel = (int32_t)((uint8_t*)MsgLogCharStub - (target + 5));
    memcpy(target + 1, &rel, 4);
    target[5] = 0x90;
    target[6] = 0x90;
    VirtualProtect(target, 7, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 7);
    LogMsg("[OK] Installed Message Log Korean hook at 0x00457393!\n");
}

static void DumpMsgLogExact() {
    uint8_t* p = (uint8_t*)0x00457280u;
    size_t n = 0x2A0;
    LogMsg("[MLOG-EX] 0x00457280 len=0x%X\n", (unsigned)n);
    for (size_t i = 0; i < n; i += 16) {
        char buf[128];
        int k = sprintf_s(buf, "%08X: ", (unsigned)(0x00457280u + i));
        for (size_t j = 0; j < 16 && i + j < n; ++j)
            k += sprintf_s(buf + k, sizeof(buf) - k, "%02X ", p[i + j]);
        LogMsg("[MLOG-EX] %s\n", buf);
    }
}

static void DumpMsgLogRowFn() {
    struct R { uint32_t addr; size_t len; const char* tag; };
    R rs[] = {
        { 0x0041D6D0u, 0x40,  "MLOG-6D0" },
        { 0x0042EC90u, 0x180, "MLOG-EC90" },
    };
    for (int r = 0; r < 2; ++r) {
        uint8_t* p = (uint8_t*)rs[r].addr;
        LogMsg("[%s] 0x%08X len=0x%X\n", rs[r].tag, (unsigned)rs[r].addr, (unsigned)rs[r].len);
        for (size_t i = 0; i < rs[r].len; i += 16) {
            char buf[128];
            int k = sprintf_s(buf, "%08X: ", (unsigned)(rs[r].addr + i));
            for (size_t j = 0; j < 16 && i + j < rs[r].len; ++j)
                k += sprintf_s(buf + k, sizeof(buf) - k, "%02X ", p[i + j]);
            LogMsg("[%s] %s\n", rs[r].tag, buf);
        }
    }
}

static void DumpMsgLogBody() {
    uint8_t* p = (uint8_t*)0x0042E6C0u;
    size_t n = 0x200;
    LogMsg("[MLOGBODY] 0x0042E6C0 len=0x%X\n", (unsigned)n);
    for (size_t i = 0; i < n; i += 16) {
        char buf[128];
        int k = sprintf_s(buf, "%08X: ", (unsigned)(0x0042E6C0u + i));
        for (size_t j = 0; j < 16 && i + j < n; ++j)
            k += sprintf_s(buf + k, sizeof(buf) - k, "%02X ", p[i + j]);
        LogMsg("[MLOGBODY] %s\n", buf);
    }
}

static void ScanMsgLogSites() {
    uint8_t* start = (uint8_t*)0x00401000u;
    size_t len = 0x004DB860u - 0x00401000u;

    // 1. All call dword ptr [0x005918E4] (FF 15 E4 18 59 00)
    int nDc = 0;
    for (size_t i = 0; i + 6 <= len; ++i) {
        if (start[i] == 0xFF && start[i+1] == 0x15 &&
            start[i+2] == 0xE4 && start[i+3] == 0x18 &&
            start[i+4] == 0x59 && start[i+5] == 0x00) {
            if (nDc < 40) LogMsg("[MLOG-DC] call [5918E4] at 0x%08X\n", (unsigned)(0x00401000u + i));
            ++nDc;
        }
    }
    LogMsg("[MLOG-DC] total=%d\n", nDc);

    // 2. References to message queue base 0x005FCE60 (60 CE 5F 00)
    int nQ = 0;
    for (size_t i = 0; i + 4 <= len; ++i) {
        if (start[i] == 0x60 && start[i+1] == 0xCE &&
            start[i+2] == 0x5F && start[i+3] == 0x00) {
            if (nQ < 40) LogMsg("[MLOG-Q] ref 5FCE60 at 0x%08X\n", (unsigned)(0x00401000u + i));
            ++nQ;
        }
    }
    LogMsg("[MLOG-Q] total=%d\n", nQ);

    // 3. Find "Message Log" string in .data (0x004DF000..0x00540000) and scan code refs
    uint8_t* dStart = (uint8_t*)0x004DF000u;
    size_t dLen = 0x00540000u - 0x004DF000u;
    const char* needle = "Message Log";
    size_t nlen = 11;
    for (size_t i = 0; i + nlen <= dLen; ++i) {
        if (memcmp(dStart + i, needle, nlen) == 0) {
            uint32_t va = 0x004DF000u + (uint32_t)i;
            LogMsg("[MLOG-STR] 'Message Log' at 0x%08X\n", va);
            uint8_t b0 = (uint8_t)(va & 0xFF), b1 = (uint8_t)((va >> 8) & 0xFF),
                    b2 = (uint8_t)((va >> 16) & 0xFF), b3 = (uint8_t)((va >> 24) & 0xFF);
            for (size_t j = 0; j + 4 <= len; ++j) {
                if (start[j] == b0 && start[j+1] == b1 && start[j+2] == b2 && start[j+3] == b3) {
                    LogMsg("[MLOG-REF] ref 0x%08X at 0x%08X\n", va, (unsigned)(0x00401000u + j));
                }
            }
        }
    }
}

static void InstallMsgCharHook() {
    uint8_t* target = (uint8_t*)0x004565A1u;
    static const uint8_t kExp[7] = {0x50, 0xFF, 0x15, 0xE4, 0x18, 0x59, 0x00};
    if (memcmp(target, kExp, 7) != 0) {
        LogMsg("[ERR] Unexpected bytes at message char call 0x4565A1\n");
        return;
    }
    DWORD oldProt = 0;
    VirtualProtect(target, 7, PAGE_EXECUTE_READWRITE, &oldProt);
    target[0] = 0xE9;
    int32_t rel = (int32_t)((uint8_t*)MsgCharStub - (target + 5));
    memcpy(target + 1, &rel, 4);
    target[5] = 0x90; target[6] = 0x90;
    VirtualProtect(target, 7, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 7);
    LogMsg("[OK] Installed message-line Korean hook at 0x4565A1\n");
}


// ================= v47: hide Razer/Huntsman devices from the game's joystick list =================
// The Huntsman keyboard exposes a HID game controller / virtual Xbox 360 pad. TIE95 grabs the
// first joystick it finds and then ignores the real SideWinder. We filter those names out of
// (1) DirectInput EnumDevices, and (2) the legacy WinMM joyGet* API used by MUSIC.dll.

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

// ---- DirectInput (TIE95.EXE imports DirectInputCreateA from DINPUT.dll) ----
typedef HRESULT (WINAPI *DirectInputCreateAFn)(HINSTANCE, DWORD, void**, void*);
static DirectInputCreateAFn g_orig_DirectInputCreateA = NULL;
static void* g_diVtable[8] = {0};
static void* g_orig_DiEnum = NULL;
static void* g_orig_DiCreateDevice = NULL;
static bool g_diVtHookDone = false;

struct DiEnumCtx { void* cb; void* ref; };

static BOOL CALLBACK DiEnumFilterCb(LPCDIDEVICEINSTANCEA inst, LPVOID ref) {
    if (!inst) return DIENUM_CONTINUE;
    DiEnumCtx* ctx = (DiEnumCtx*)ref;
    bool skip = IsRazerVirtualName(inst->tszInstanceName, inst->tszProductName);
    LogMsg("[DI-ENUM] type=0x%08X name='%s' product='%s'%s\n",
           inst->dwDevType, inst->tszInstanceName, inst->tszProductName, skip ? "  -> SKIP" : "");
    if (skip) return DIENUM_CONTINUE;
    if (ctx && ctx->cb) return ((LPDIENUMDEVICESCALLBACKA)ctx->cb)(inst, ctx->ref);
    return DIENUM_CONTINUE;
}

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
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hooked_DiEnumDevices(void* self, DWORD devType, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD flags) {
    DiEnumCtx ctx = { (void*)cb, ref };
    LogMsg("[DI] EnumDevices type=0x%08X flags=0x%08X\n", devType, flags);
    if (!g_orig_DiEnum) return E_FAIL;
    return ((HRESULT (STDMETHODCALLTYPE*)(void*, DWORD, LPDIENUMDEVICESCALLBACKA, LPVOID, DWORD))g_orig_DiEnum)(self, devType, DiEnumFilterCb, &ctx, flags);
}

static HRESULT STDMETHODCALLTYPE Hooked_DiCreateDevice(void* self, const GUID* rguid, void** out, void* outer);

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

static HRESULT WINAPI Hooked_DirectInputCreateA(HINSTANCE hinst, DWORD ver, void** ppDI, void* outer) {
    if (!g_orig_DirectInputCreateA) return E_FAIL;
    HRESULT hr = g_orig_DirectInputCreateA(hinst, ver, ppDI, outer);
    LogMsg("[DI] DirectInputCreateA ver=0x%08X hr=0x%08X ptr=%p\n", ver, (unsigned)hr, ppDI ? *ppDI : NULL);
    if (SUCCEEDED(hr) && ppDI && *ppDI) HookDirectInputObject(*ppDI);
    return hr;
}

// Scan a loaded module's committed readable pages for a dword equal to oldPtr and replace it.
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
                        LogMsg("[%s] patched slot 0x%08X\n", tag, (uint32_t)(uintptr_t)q);
                    }
                }
            }
        }
        p = regionEnd;
    }
    return patched;
}

static DWORD WINAPI DiHookThread(LPVOID) {
    for (int i = 0; i < 30000; ++i) {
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
    LogMsg("[DI] timeout: DirectInputCreateA IAT slot not found\n");
    return 0;
}

// ---- WinMM joystick API (MUSIC.dll imports joyGetNumDevs / joyGetDevCapsA / joyGetPosEx) ----
typedef UINT (WINAPI *JoyNumDevsFn)(void);
typedef MMRESULT (WINAPI *JoyDevCapsAFn)(UINT, LPJOYCAPSA, UINT);
typedef MMRESULT (WINAPI *JoyPosExFn)(UINT, LPJOYINFOEX);
static JoyNumDevsFn g_orig_joyGetNumDevs = NULL;
static JoyDevCapsAFn g_orig_joyGetDevCapsA = NULL;
static JoyPosExFn g_orig_joyGetPosEx = NULL;
static UINT g_joyReal[16];
static int g_joyRealCount = 0;
static bool g_joyMapInit = false;

// ================= v61: DirectInput bridge for the SideWinder =================
// When the Razer virtual pads take the WinMM joystick slots, the SideWinder is not in the
// WinMM list at all (id 2..15 = JOYERR_UNPLUGGED). In that case open the SideWinder through
// DirectInput ourselves and serve its state through the joyGet* hooks as device 0.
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
    if (g_joyRealCount == 0) g_joyMapInit = false;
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
        caps->wMaxAxes = 4; caps->wMaxButtons = 24;   // v65: game reads (wMaxButtons>>4)&1 as its "has POV" flag
        caps->wCaps = 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x40;  // HASZ|HASR|HASU|HASV|HASPOV|POVCENTERED (8-dir hat: no POV4DIR)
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
        {
            static LONG pv[12] = { -999999 };
            static int chgLogs = 0;
            LONG cur[12] = { js.lX, js.lY, js.lZ, js.lRx, js.lRy, js.lRz, js.rglSlider[0], js.rglSlider[1],
                             (LONG)js.rgdwPOV[0], (LONG)js.rgbButtons[0], (LONG)js.rgbButtons[1], (LONG)js.rgbButtons[2] };
            bool changed = false;
            for (int i = 0; i < 12; ++i) if (cur[i] != pv[i]) changed = true;
            if (changed) {
                memcpy(pv, cur, sizeof(cur));
                if (chgLogs++ < 200) {
                    LogMsg("[SWDI] chg x=%ld y=%ld z=%ld rx=%ld ry=%ld rz=%ld sl0=%ld sl1=%ld pov0=%lu btn=0x%02X%02X%02X\n",
                           js.lX, js.lY, js.lZ, js.lRx, js.lRy, js.lRz, js.rglSlider[0], js.rglSlider[1],
                           (unsigned long)js.rgdwPOV[0], (unsigned)js.rgbButtons[2], (unsigned)js.rgbButtons[1], (unsigned)js.rgbButtons[0]);
                }
            }
        }
        #define SW_SC(v) ((DWORD)(( (long)(v) < 0 ) ? ((long)(v) + 32768) : ( (long)(v) > 65535 ? 65535 : (long)(v) )))
        info->dwXpos = SW_SC(js.lX);
        info->dwYpos = SW_SC(js.lY);
        info->dwZpos = SW_SC(js.rglSlider[0]);   // v64: SideWinder throttle is the slider; the game reads dwZpos
        info->dwRpos = SW_SC(js.lRz);            // twist (rudder)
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

// v58: the joystick check (0x49A650) calls through these three .data slots:
//   0x4DC258 = joyGetNumDevs, 0x4DC25C = joyGetDevCapsA, 0x4DC260 = joyGetPosEx
// They did not point at MUSIC.dll's exports, so replace the slots themselves.
static DWORD WINAPI WinmmHookThread(LPVOID) {
    for (int i = 0; i < 60000; ++i) {
        uint32_t* pNum  = (uint32_t*)0x004DC258u;
        uint32_t* pCaps = (uint32_t*)0x004DC25Cu;
        uint32_t* pPos  = (uint32_t*)0x004DC260u;
        if (*pNum && *pCaps && *pPos) {
            LogMsg("[JOY] slots before: num=%08X caps=%08X pos=%08X\n", *pNum, *pCaps, *pPos);
            g_orig_joyGetNumDevs = (JoyNumDevsFn)(uintptr_t)*pNum;
            g_orig_joyGetDevCapsA = (JoyDevCapsAFn)(uintptr_t)*pCaps;
            g_orig_joyGetPosEx = (JoyPosExFn)(uintptr_t)*pPos;
            DWORD oldProt = 0;
            if (VirtualProtect(pNum, 12, PAGE_READWRITE, &oldProt)) {
                *pNum  = (uint32_t)(uintptr_t)Hooked_JoyGetNumDevs;
                *pCaps = (uint32_t)(uintptr_t)Hooked_JoyGetDevCapsA;
                *pPos  = (uint32_t)(uintptr_t)Hooked_JoyGetPosEx;
                VirtualProtect(pNum, 12, oldProt, &oldProt);
                LogMsg("[JOY] IAT slots 0x4DC258/5C/60 hooked -> %p/%p/%p\n",
                       (void*)Hooked_JoyGetNumDevs, (void*)Hooked_JoyGetDevCapsA, (void*)Hooked_JoyGetPosEx);
                return 0;
            }
        }
        Sleep(5);
    }
    LogMsg("[JOY] timeout: slots 0x4DC258/5C/60 not filled\n");
    return 0;
}

// ---- v53: log any MessageBoxA text the game shows (to capture the mysterious first-run popup) ----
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
    LogMsg("[MSGBOX] MessageBoxA slot not found\n");
    return 0;
}

// ---- v54: find code that references the "You need a joystick" strings ----
static void ScanJoystickMsgRefs() {
    uint32_t needles[2] = { 0x004F4088u, 0x004F40B4u };   // "You need a joystick...", "Please check your joystick..."
    const char* names[2] = { "NEEDJOY", "CHECKJOY" };
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    for (int t = 0; t < 2; ++t) {
        int hits = 0;
        for (size_t i = 0; i + 4 <= textSize; ++i) {
            uint32_t v; memcpy(&v, textStart + i, 4);
            if (v == needles[t]) {
                uint32_t va = (uint32_t)(uintptr_t)(textStart + i);
                LogMsg("[JOYREF] %-8s at 0x%08X bytes:", names[t], va);
                size_t a = (i >= 24) ? i - 24 : 0;
                size_t b = (i + 40 <= textSize) ? i + 40 : textSize;
                for (size_t k = a; k < b; ++k) LogMsg(" %02X", textStart[k]);
                LogMsg("\n");
                if (++hits >= 6) break;
            }
        }
        LogMsg("[JOYREF] %s hits=%d\n", names[t], hits);
    }
}

// ---- v55: dump the joystick-required message routine and find its callers ----
static void DumpJoyCodeV55() {
    uint8_t* start = (uint8_t*)0x0049CC00u;
    size_t len = 0x800;
    FILE* f = NULL;
    fopen_s(&f, "tie95_joycode.bin", "wb");
    if (f) {
        fwrite(start, 1, len, f);
        fclose(f);
        LogMsg("[JOYDUMP] wrote tie95_joycode.bin 0x%X bytes from 0x%08X\n", (unsigned)len, (uint32_t)(uintptr_t)start);
    }
    uint8_t* textStart = (uint8_t*)0x00401000u;
    size_t textSize = 0x000DA860u;
    int hits = 0;
    for (size_t i = 0; i + 5 <= textSize; ++i) {
        if (textStart[i] != 0xE8) continue;
        int32_t rel; memcpy(&rel, textStart + i + 1, 4);
        uint32_t tgt = (uint32_t)(uintptr_t)(textStart + i + 5) + (uint32_t)rel;
        if (tgt >= 0x0049CC00u && tgt < 0x0049D400u) {
            LogMsg("[JOYCALL] call at 0x%08X -> 0x%08X ; bytes:", (uint32_t)(uintptr_t)(textStart + i), tgt);
            size_t a = (i >= 16) ? i - 16 : 0;
            size_t b = (i + 28 <= textSize) ? i + 28 : textSize;
            for (size_t k = a; k < b; ++k) LogMsg(" %02X", textStart[k]);
            LogMsg("\n");
            if (++hits >= 24) break;
        }
    }
    LogMsg("[JOYCALL] hits=%d\n", hits);
}

// ---- v56: dump the code around the callers (0x499800) and helper functions (0x49C800) ----
static void DumpJoyCallersV56() {
    struct { uint32_t va; size_t len; const char* name; } dumps[] = {
        { 0x0049A000u, 0xA00u, "tie95_joycheck.bin" },
        { 0x0048C400u, 0x300u, "tie95_joycd.bin" },
        { 0x0049AA00u, 0x600u, "tie95_joypov.bin" },
    };
    for (int i = 0; i < 3; ++i) {
        FILE* f = NULL;
        fopen_s(&f, dumps[i].name, "wb");
        if (f) {
            fwrite((void*)(uintptr_t)dumps[i].va, 1, dumps[i].len, f);
            fclose(f);
            LogMsg("[JOYDUMP2] wrote %s 0x%X bytes from 0x%08X\n", dumps[i].name, (unsigned)dumps[i].len, dumps[i].va);
        }
    }
}

static DWORD WINAPI InitThread(LPVOID) {
    uint8_t* target = (uint8_t*)ADDR_DRAW_STRING;
    static const uint8_t kExpected[7] = {0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x57};
    for (int i = 0; i < 100; ++i) {
        if (memcmp(target, kExpected, 7) == 0) {
            LoadDictionary();
            fopen_s(&g_dsLog, "tie95_drawstring_log.txt", "w");
            InstallHook();
            InstallFmtHook();
            InstallFlightDrawTextHook();
            InstallFlightMeasureHook();
            InstallFlightDrawCharHook();
            ScanTextRefsV31();
            CreateThread(NULL, 0, DrawCharWatchThread, NULL, 0, NULL);
            InstallMsgLogHook();
            DumpMsgRendererV35();
            InstallMsgCharHook();
            InstallSetCursorHook();
            ScanJoystickMsgRefs();
            DumpJoyCodeV55();
            DumpJoyCallersV56();
                        // FlightMeasureStr hook stays disabled so xwa_ddraw_d3d11 stays 100% stable.
            return 0;
        }
        Sleep(100);
    }
    LogMsg("[ERR] Timeout waiting for SteamStub decrypt\n");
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
        fopen_s(&g_log, "tie95_korean_log.txt", "w");
        LogMsg("=== TIE95 Korean TTF Hook v91 (selectable 8-bit briefing font 1..20 via tie95_font.txt) ===\n");
        LoadBriefFontMode();
        InitializeCriticalSection(&g_dsCS);
        g_dsCSInit = true;
        LogMsg("=== TIE95 Korean TTF Hook v68 (dsound.dll proxy + log message background flag/colors for diagnostics) ===\n");
        CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
        CreateThread(NULL, 0, DiHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, WinmmHookThread, NULL, 0, NULL);
        CreateThread(NULL, 0, MsgBoxHookThread, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_flightLog) { fclose(g_flightLog); g_flightLog = NULL; }
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
