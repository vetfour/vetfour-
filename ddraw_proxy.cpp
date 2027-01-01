// X-Wing Alliance (XWINGALLIANCE.EXE) memory dump probe v1 - dsound.dll proxy (x86)
//
// Purpose:
//   * Pure dsound.dll proxy: forwards the DirectSound exports to the system
//     dsound.dll (same naked-jmp forwarding as the X-Wing 95 probe7).
//     NO DirectInput / WinMM / joystick / game-code hooks at all - the game
//     must be able to run exactly as before.
//   * A background thread waits until SteamStub (.bind) has decrypted the
//     .text section in memory, then writes (in the current directory = game folder):
//       xwa_dump_text.bin   (.text  VA 0x00401000, size 0x001A7B20 = 1,735,456)
//       xwa_dump_rdata.bin  (.rdata VA 0x005A9000, size 0x00004A24 = 18,980)
//       xwa_dump_info.txt   (module base, decryption check bytes, dump time, status,
//                            ddraw.dll loaded, ...)
//       xwa_dump_log.txt    (progress log)
//
// How decryption is confirmed:
//   On disk the .text section is fully encrypted by SteamStub (entropy ~8.0).
//   The probe keeps the on-disk exe image in memory and, every 100 ms, compares
//   the in-memory .text bytes against the on-disk bytes at the same RVA.
//   Once SteamStub has unpacked the section, almost every byte differs.
//   Two consecutive polls must both show >= 90% differing bytes before the dump
//   is taken. If decryption is not confirmed within 180 s, the probe writes a
//   FAILED xwa_dump_info.txt (with the last check values) and gives up.
//
// Expected PE info of xwingalliance.exe (for reference, values are read from
// the PE header at runtime, not hard-coded):
//   ImageBase 0x00400000, x86, SizeOfImage 0x774000, EP RVA 0x7112F0
//   .text  VA 0x00001000 VS 0x001A7B20 RAW 0x00000400 RS 0x001A7C00
//   .rdata VA 0x001A9000 VS 0x00004A24 RAW 0x0001A8000 RS 0x00004C00
//   .data  VA 0x001AE000 VS 0x00561974 RAW 0x0001ACC00 RS 0x00060600
//   .rsrc  VA 0x00710000 VS 0x00000338 RAW 0x0020D200 RS 0x00000400
//   .bind  VA 0x00711000 VS 0x00062610 RAW 0x0020D600 RS 0x00062610

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

#define XWA_WAIT_TIMEOUT_MS   180000u
#define XWA_POLL_MS           100u
#define XWA_DECRYPT_DIFF_PCT  90u
#define XWA_MIN_COMPARE_BYTES 4096u

static HMODULE g_ds = NULL;
static HMODULE g_selfMod = NULL;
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
    LogMsg("[DS] system dsound loaded: %s DirectSoundCreate=%p\n", path, (void*)g_fn_DirectSoundCreate);
}

static volatile LONG g_dsCalled = 0;   // set on the first proxied DirectSound call

static void EnsureDS() {
    if (!g_ds) LoadSystemDSound();
    InterlockedExchange(&g_dsCalled, 1);
}

// ---------------------------------------------------------------------------
// SteamStub memory dump (.text / .rdata)
// ---------------------------------------------------------------------------
static volatile LONG g_dumpDone = 0;
static uint8_t* g_diskPe = NULL;
static size_t g_diskPeSize = 0;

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

// PE header at a mapped image address (memory) - no exception handling: PE
// headers of a loaded module are always committed and readable.
static IMAGE_NT_HEADERS* PeHeaderAt(uint8_t* base) {
    if (!base) return NULL;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x2000) return NULL;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    return nt;
}

// Load the on-disk exe (full file) once; the encrypted .text bytes come from here.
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
    if (!PeHeaderAt(buf)) {
        free(buf);
        return NULL;
    }
    g_diskPe = buf;
    g_diskPeSize = (size_t)sz;
    return g_diskPe;
}

static bool IsRangeReadable(const void* addr, SIZE_T size) {
    if (!addr || size == 0) return false;
    const uint8_t* p = (const uint8_t*)addr;
    const uint8_t* end = p + size;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(p, &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
                         prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) return false;
        const uint8_t* regionEnd = (const uint8_t*)mbi.BaseAddress + mbi.RegionSize;
        if (regionEnd <= p) return false;
        p = regionEnd;
    }
    return true;
}

// Count how many bytes of the in-memory section differ from the same RVA in
// the on-disk exe file. Returns false when the memory range is not readable.
static bool CompareWithDisk(const uint8_t* mem, DWORD vsize,
                            const uint8_t* disk, size_t diskSize, DWORD rawPtr, DWORD rawSize,
                            DWORD* outDiff, DWORD* outCompared) {
    *outDiff = 0;
    *outCompared = 0;
    if (!mem || !disk || rawPtr >= diskSize) return false;
    DWORD n = vsize;
    if (n > rawSize) n = rawSize;
    if ((size_t)rawPtr + n > diskSize) n = (DWORD)(diskSize - rawPtr);
    if (n == 0) return false;
    if (!IsRangeReadable(mem, n)) return false;
    const uint8_t* dsk = disk + rawPtr;
    DWORD diff = 0;
    for (DWORD i = 0; i < n; ++i) diff += (mem[i] != dsk[i]) ? 1u : 0u;
    *outDiff = diff;
    *outCompared = n;
    return true;
}

typedef struct {
    char name[9];
    DWORD va;
    DWORD rva;
    DWORD vsize;
    DWORD rawPtr;
    DWORD rawSize;
    DWORD chars;
} XwaSection;

static int CollectSections(IMAGE_NT_HEADERS* nt, uint8_t* base, XwaSection* out, int maxOut) {
    int n = (int)nt->FileHeader.NumberOfSections;
    if (n > maxOut) n = maxOut;
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < n; ++i) {
        DumpSectionName(&sec[i], out[i].name);
        out[i].rva = sec[i].VirtualAddress;
        out[i].vsize = sec[i].Misc.VirtualSize;
        out[i].va = (DWORD)(uintptr_t)(base + sec[i].VirtualAddress);
        out[i].rawPtr = sec[i].PointerToRawData;
        out[i].rawSize = sec[i].SizeOfRawData;
        out[i].chars = sec[i].Characteristics;
    }
    return n;
}

static const XwaSection* FindSection(const XwaSection* secs, int n, const char* name) {
    for (int i = 0; i < n; ++i) {
        if (_stricmp(secs[i].name, name) == 0) return &secs[i];
    }
    return NULL;
}

// Writes xwa_dump_info.txt. On success wroteText/wroteRdata carry the file sizes.
static void WriteInfoFile(bool success, const char* reason, const char* hdrSrc,
                          DWORD elapsedMs, DWORD pollIndex, DWORD checkDiff, DWORD checkCompared,
                          bool haveCheck, DWORD wroteText, DWORD wroteRdata) {
    char exePath[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    HMODULE hMod = GetModuleHandleA(NULL);
    uint8_t* base = (uint8_t*)hMod;
    IMAGE_NT_HEADERS* nt = PeHeaderAt(base);
    if (!nt && g_diskPe) nt = PeHeaderAt(g_diskPe);

    FILE* info = NULL;
    fopen_s(&info, "xwa_dump_info.txt", "w");
    if (!info) { LogMsg("[DUMP] cannot write xwa_dump_info.txt\n"); return; }

    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(info, "XWA (X-Wing Alliance) memory dump info - probe v1\r\n");
    fprintf(info, "dump time: %04d-%02d-%02d %02d:%02d:%02d (local)\r\n",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    fprintf(info, "status: %s\r\n", success ? "SUCCESS - .text decryption confirmed, dump written" : "FAILED - .text decryption not confirmed");
    fprintf(info, "reason: %s\r\n", reason ? reason : "");
    fprintf(info, "exe: %s\r\n", exePath);
    fprintf(info, "module base: 0x%08X\r\n", (unsigned)(uintptr_t)base);
    fprintf(info, "header source: %s\r\n", hdrSrc ? hdrSrc : "?");

    if (nt) {
        fprintf(info, "image base: 0x%08X\r\n", nt->OptionalHeader.ImageBase);
        fprintf(info, "size of image: 0x%X (%lu)\r\n", nt->OptionalHeader.SizeOfImage, (unsigned long)nt->OptionalHeader.SizeOfImage);
        fprintf(info, "entry point RVA: 0x%X\r\n", nt->OptionalHeader.AddressOfEntryPoint);
    }
    fprintf(info, "wait: poll #%lu, elapsed %lu ms (timeout %lu ms, poll interval %lu ms, threshold %lu%% differing bytes)\r\n",
            (unsigned long)pollIndex, (unsigned long)elapsedMs, (unsigned long)XWA_WAIT_TIMEOUT_MS,
            (unsigned long)XWA_POLL_MS, (unsigned long)XWA_DECRYPT_DIFF_PCT);
    if (haveCheck && checkCompared > 0) {
        unsigned long pct10 = (unsigned long)(((unsigned long long)checkDiff * 1000ull) / checkCompared);
        fprintf(info, "decryption check: in-memory .text vs on-disk .text (same RVA) compared=%lu diff=%lu (%lu.%lu%%)\r\n",
                (unsigned long)checkCompared, (unsigned long)checkDiff, pct10 / 10, pct10 % 10);
    } else {
        fprintf(info, "decryption check: (not available)\r\n");
    }

    if (nt) {
        XwaSection secs[16];
        int nsec = CollectSections(nt, base, secs, 16);
        const XwaSection* sText = FindSection(secs, nsec, ".text");
        const XwaSection* sRdata = FindSection(secs, nsec, ".rdata");

        // first 16 bytes of .text: memory vs disk (the decryption confirmation bytes)
        if (sText) {
            uint8_t m16[16] = {0};
            char memHex[33] = {0}, diskHex[33] = {0};
            if (IsRangeReadable(base + sText->rva, 16)) memcpy(m16, base + sText->rva, 16);
            DumpHex16(m16, memHex);
            if (g_diskPe && (size_t)sText->rawPtr + 16 <= g_diskPeSize) DumpHex16(g_diskPe + sText->rawPtr, diskHex);
            fprintf(info, ".text  first16 memory: %s\r\n", memHex);
            fprintf(info, ".text  first16 disk:   %s\r\n", diskHex);
        }

        fprintf(info, "\r\nsections:\r\n");
        for (int i = 0; i < nsec; ++i) {
            char hex[33] = {0};
            if (IsRangeReadable(base + secs[i].rva, 16)) {
                DumpHex16(base + secs[i].rva, hex);
            } else {
                memset(hex, '0', 32);
            }
            fprintf(info, "  %-8s VA=0x%08X RVA=0x%X VirtualSize=0x%X RawPtr=0x%X RawSize=0x%X Characteristics=0x%08X first16=%s",
                    secs[i].name, secs[i].va, secs[i].rva, secs[i].vsize, secs[i].rawPtr, secs[i].rawSize, secs[i].chars, hex);
            DWORD d = 0, c = 0;
            if (g_diskPe && CompareWithDisk(base + secs[i].rva, secs[i].vsize, g_diskPe, g_diskPeSize, secs[i].rawPtr, secs[i].rawSize, &d, &c)) {
                fprintf(info, " differsFromDisk=%lu/%lu", (unsigned long)d, (unsigned long)c);
            }
            if (_stricmp(secs[i].name, ".text") == 0) {
                fprintf(info, " file: xwa_dump_text.bin (%lu bytes)%s", (unsigned long)wroteText,
                        (success && wroteText == secs[i].vsize) ? "" : "  [NOT WRITTEN / size mismatch]");
            } else if (_stricmp(secs[i].name, ".rdata") == 0) {
                fprintf(info, " file: xwa_dump_rdata.bin (%lu bytes)%s", (unsigned long)wroteRdata,
                        (success && wroteRdata == secs[i].vsize) ? "" : "  [NOT WRITTEN / size mismatch]");
            } else {
                fprintf(info, " (not dumped)");
            }
            fprintf(info, "\r\n");
        }
    }

    // environment at dump time
    HMODULE hDdraw = GetModuleHandleA("ddraw.dll");
    char ddrawPath[MAX_PATH] = {0};
    if (hDdraw) GetModuleFileNameA(hDdraw, ddrawPath, MAX_PATH);
    char selfPath[MAX_PATH] = {0};
    if (g_selfMod) GetModuleFileNameA(g_selfMod, selfPath, MAX_PATH);
    fprintf(info, "\r\nddraw.dll loaded: %s", hDdraw ? "YES" : "NO");
    if (hDdraw) fprintf(info, " (base=0x%08X, path=%s)", (unsigned)(uintptr_t)hDdraw, ddrawPath);
    fprintf(info, "\r\n");
    fprintf(info, "probe dsound.dll: base=0x%08X path=%s\r\n", (unsigned)(uintptr_t)g_selfMod, selfPath);
    fprintf(info, "system dsound.dll loaded: %s\r\n", g_ds ? "YES" : "NO");
    fprintf(info, "DirectSound export called (proxied): %s\r\n", g_dsCalled ? "YES" : "NO (not yet at dump time)");
    fprintf(info, "log: xwa_dump_log.txt\r\n");
    fclose(info);
}

static void DumpNow(const char* reason, const char* hdrSrc, DWORD elapsedMs, DWORD pollIndex, DWORD checkDiff, DWORD checkCompared) {
    if (InterlockedExchange(&g_dumpDone, 1) != 0) {
        LogMsg("[DUMP] already dumped, skip (%s)\n", reason);
        return;
    }
    char exePath[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    HMODULE hMod = GetModuleHandleA(NULL);
    uint8_t* base = (uint8_t*)hMod;
    if (!g_diskPe) LoadDiskPe(exePath);

    IMAGE_NT_HEADERS* nt = PeHeaderAt(base);
    if (!nt && g_diskPe) nt = PeHeaderAt(g_diskPe);
    if (!nt) {
        LogMsg("[DUMP] FAILED: no PE header (memory or disk)\n");
        WriteInfoFile(false, "no PE header", hdrSrc, elapsedMs, pollIndex, checkDiff, checkCompared, false, 0, 0);
        return;
    }

    XwaSection secs[16];
    int nsec = CollectSections(nt, base, secs, 16);
    const XwaSection* sText = FindSection(secs, nsec, ".text");
    const XwaSection* sRdata = FindSection(secs, nsec, ".rdata");
    LogMsg("[DUMP] start: reason=%s base=%p imagebase=0x%08X sizeofimage=0x%X entryRVA=0x%X sections=%d\n",
           reason, base, nt->OptionalHeader.ImageBase, nt->OptionalHeader.SizeOfImage,
           nt->OptionalHeader.AddressOfEntryPoint, nsec);

    DWORD wroteText = 0, wroteRdata = 0;
    bool okText = false, okRdata = false;

    if (sText) {
        DWORD size = sText->vsize;
        if (IsRangeReadable(base + sText->rva, size)) {
            FILE* f = NULL;
            fopen_s(&f, "xwa_dump_text.bin", "wb");
            if (f) { wroteText = (DWORD)fwrite(base + sText->rva, 1, size, f); fclose(f); }
            okText = (wroteText == size);
        } else {
            LogMsg("[DUMP] .text range NOT readable (VA=0x%08X size=0x%X)\n", sText->va, size);
        }
        LogMsg("[DUMP] wrote xwa_dump_text.bin: %lu bytes (asked %lu) -> %s\n",
               (unsigned long)wroteText, (unsigned long)size, okText ? "OK" : "FAILED");
    } else {
        LogMsg("[DUMP] .text section not found\n");
    }

    if (sRdata) {
        DWORD size = sRdata->vsize;
        if (IsRangeReadable(base + sRdata->rva, size)) {
            FILE* f = NULL;
            fopen_s(&f, "xwa_dump_rdata.bin", "wb");
            if (f) { wroteRdata = (DWORD)fwrite(base + sRdata->rva, 1, size, f); fclose(f); }
            okRdata = (wroteRdata == size);
        } else {
            LogMsg("[DUMP] .rdata range NOT readable (VA=0x%08X size=0x%X)\n", sRdata->va, size);
        }
        LogMsg("[DUMP] wrote xwa_dump_rdata.bin: %lu bytes (asked %lu) -> %s\n",
               (unsigned long)wroteRdata, (unsigned long)size, okRdata ? "OK" : "FAILED");
    } else {
        LogMsg("[DUMP] .rdata section not found\n");
    }

    bool success = okText && okRdata;
    WriteInfoFile(success, reason, hdrSrc, elapsedMs, pollIndex, checkDiff, checkCompared, checkCompared > 0, wroteText, wroteRdata);
    LogMsg("[DUMP] xwa_dump_info.txt written: %s\n", success ? "SUCCESS" : "FAILED");
    LogMsg("[DUMP] DONE\n");
}

static DWORD WINAPI MemDumpThread(LPVOID) {
    DWORD t0 = GetTickCount();
    char exePath[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    HMODULE hMod = GetModuleHandleA(NULL);
    uint8_t* base = (uint8_t*)hMod;
    uint8_t* disk = LoadDiskPe(exePath);
    IMAGE_NT_HEADERS* memNt = PeHeaderAt(base);
    IMAGE_NT_HEADERS* hdrNt = memNt;
    const char* hdrSrc = "memory";
    if (!hdrNt && disk) { hdrNt = PeHeaderAt(disk); hdrSrc = "disk"; }
    LogMsg("[DUMP] thread start: base=%p diskPe=%s header=%s t=%lu ms\n",
           base, disk ? "ok" : "missing", hdrSrc, (unsigned long)(GetTickCount() - t0));
    if (!hdrNt) {
        LogMsg("[DUMP] FAILED: no PE header (memory or disk)\n");
        WriteInfoFile(false, "no PE header", hdrSrc, 0, 0, 0, 0, false, 0, 0);
        return 0;
    }

    XwaSection secs[16];
    int nsec = CollectSections(hdrNt, base, secs, 16);
    const XwaSection* sText = FindSection(secs, nsec, ".text");
    const XwaSection* sRdata = FindSection(secs, nsec, ".rdata");
    if (!sText) {
        LogMsg("[DUMP] FAILED: .text section not found in PE header\n");
        WriteInfoFile(false, ".text section not found", hdrSrc, 0, 0, 0, 0, false, 0, 0);
        return 0;
    }
    LogMsg("[DUMP] .text  VA=0x%08X RVA=0x%X VS=0x%X RAW=0x%X RS=0x%X\n",
           sText->va, sText->rva, sText->vsize, sText->rawPtr, sText->rawSize);
    if (sRdata) {
        LogMsg("[DUMP] .rdata VA=0x%08X RVA=0x%X VS=0x%X RAW=0x%X RS=0x%X\n",
               sRdata->va, sRdata->rva, sRdata->vsize, sRdata->rawPtr, sRdata->rawSize);
    } else {
        LogMsg("[DUMP] WARNING: .rdata section not found\n");
    }

    bool canCompare = (disk != NULL);
    if (!canCompare) {
        LogMsg("[DUMP] on-disk exe not readable - falling back to DirectSoundCreate + 8s trigger\n");
        for (DWORD el = 0; el < XWA_WAIT_TIMEOUT_MS; el = GetTickCount() - t0) {
            if (g_dsCalled && el >= 8000) {
                DumpNow("fallback: DirectSoundCreate proxied + 8s (no disk comparison)", hdrSrc, el, 0, 0, 0);
                return 0;
            }
            Sleep(XWA_POLL_MS);
        }
        LogMsg("[DUMP] timeout %lu ms (fallback trigger not reached)\n", (unsigned long)XWA_WAIT_TIMEOUT_MS);
        WriteInfoFile(false, "timeout: fallback trigger not reached", hdrSrc, XWA_WAIT_TIMEOUT_MS, 0, 0, 0, false, 0, 0);
        return 0;
    }

    DWORD pollIndex = 0;
    DWORD lastLogMs = 0;
    DWORD lastDiff = 0, lastCompared = 0;
    bool prevConfirmed = false;
    DWORD firstConfirmPoll = 0, firstConfirmMs = 0;
    DWORD firstConfirmDiff = 0, firstConfirmCompared = 0;

    while (true) {
        DWORD elapsed = GetTickCount() - t0;
        if (elapsed >= XWA_WAIT_TIMEOUT_MS) break;

        DWORD diff = 0, compared = 0;
        bool readable = CompareWithDisk(base + sText->rva, sText->vsize, disk, g_diskPeSize,
                                        sText->rawPtr, sText->rawSize, &diff, &compared);
        DWORD pct = 0;
        if (readable && compared > 0) {
            pct = (DWORD)(((unsigned long long)diff * 100ull) / compared);
            lastDiff = diff;
            lastCompared = compared;
        }
        bool confirmed = readable && compared >= XWA_MIN_COMPARE_BYTES && pct >= XWA_DECRYPT_DIFF_PCT;

        if (confirmed && prevConfirmed) {
            LogMsg("[DUMP] decryption CONFIRMED: poll #%lu elapsed=%lu ms diff=%lu/%lu (%lu%%) [first seen poll #%lu at %lu ms: %lu/%lu]\n",
                   (unsigned long)pollIndex, (unsigned long)elapsed, (unsigned long)diff, (unsigned long)compared, (unsigned long)pct,
                   (unsigned long)firstConfirmPoll, (unsigned long)firstConfirmMs,
                   (unsigned long)firstConfirmDiff, (unsigned long)firstConfirmCompared);
            char reason[256];
            sprintf_s(reason, ".text decryption confirmed vs on-disk bytes: diff %lu/%lu (%lu%%) at poll #%lu, %lu ms",
                      (unsigned long)diff, (unsigned long)compared, (unsigned long)pct,
                      (unsigned long)pollIndex, (unsigned long)elapsed);
            DumpNow(reason, hdrSrc, elapsed, pollIndex, diff, compared);
            return 0;
        }
        if (confirmed && !prevConfirmed) {
            firstConfirmPoll = pollIndex;
            firstConfirmMs = elapsed;
            firstConfirmDiff = diff;
            firstConfirmCompared = compared;
            LogMsg("[DUMP] decryption candidate: poll #%lu elapsed=%lu ms diff=%lu/%lu (%lu%%) - waiting for next poll to re-confirm\n",
                   (unsigned long)pollIndex, (unsigned long)elapsed, (unsigned long)diff, (unsigned long)compared, (unsigned long)pct);
        }
        prevConfirmed = confirmed;

        if (pollIndex == 0 || (elapsed - lastLogMs) >= 5000) {
            LogMsg("[DUMP] waiting for decryption... poll #%lu elapsed=%lu ms readable=%d compared=%lu diff=%lu (%lu%%)\n",
                   (unsigned long)pollIndex, (unsigned long)elapsed, (int)readable,
                   (unsigned long)compared, (unsigned long)diff, (unsigned long)pct);
            lastLogMs = elapsed;
        }
        Sleep(XWA_POLL_MS);
        ++pollIndex;
    }

    DWORD finalDiff = 0, finalCompared = 0;
    bool readable = CompareWithDisk(base + sText->rva, sText->vsize, disk, g_diskPeSize,
                                    sText->rawPtr, sText->rawSize, &finalDiff, &finalCompared);
    if (readable) { lastDiff = finalDiff; lastCompared = finalCompared; }
    LogMsg("[DUMP] TIMEOUT after %lu ms (%lu polls): .text decryption NOT confirmed (readable=%d diff=%lu/%lu)\n",
           (unsigned long)(GetTickCount() - t0), (unsigned long)pollIndex, (int)readable,
           (unsigned long)lastDiff, (unsigned long)lastCompared);
    char reason[256];
    sprintf_s(reason, "timeout: .text decryption not confirmed within %lu ms (last diff %lu/%lu)",
              (unsigned long)XWA_WAIT_TIMEOUT_MS, (unsigned long)lastDiff, (unsigned long)lastCompared);
    WriteInfoFile(false, reason, hdrSrc, GetTickCount() - t0, pollIndex, lastDiff, lastCompared, lastCompared > 0, 0, 0);
    LogMsg("[DUMP] FAILED (xwa_dump_info.txt written)\n");
    return 0;
}

// ---------------------------------------------------------------------------
// DirectSound proxy exports (pure forwarding to the system dsound.dll)
// ---------------------------------------------------------------------------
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
        g_selfMod = hMod;
        fopen_s(&g_log, "xwa_dump_log.txt", "w");
        LogMsg("=== XWA memory dump probe v1 (dsound.dll proxy: pure forwarding + SteamStub memory dump) ===\n");
        char exe[MAX_PATH] = {0};
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        LogMsg("[INFO] exe=%s\n", exe);
        LoadSystemDSound();
        CreateThread(NULL, 0, MemDumpThread, NULL, 0, NULL);
        LogMsg("[DUMP] memory dump thread started (waits for .text decryption)\n");
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_log) { fclose(g_log); g_log = NULL; }
    }
    return TRUE;
}
