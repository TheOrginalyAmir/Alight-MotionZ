/*
 *  Alight Motion Portable  —  Native Win32 Launcher  v0.3.4
 *  ------------------------------------------------------
 *  A dependency-free launcher for the bundled QEMU + Android runtime.
 *  No .NET, no frameworks, no administrator rights required.
 *
 *  Panel (this version, per user request):
 *      - Polished dark panel with a big START button, EXIT button and
 *        an OPTIONS section (RAM / CPU cores / Resolution / Acceleration).
 *      - Every option change is saved instantly to Config\settings.ini.
 *      - One-click flow:  Start -> QEMU boots Android (Bliss OS 14) ->
 *        adb waits for boot -> installs the bundled Alight Motion APK on
 *        first run -> opens the app automatically.
 *      - First run only: creates the virtual disk with the bundled
 *        qemu-img and boots the bundled Bliss ISO once so the user can
 *        complete the (one-time) Android installation.
 *      - Live CPU / RAM (process) + GPU / VRAM (PDH) readout.
 *      - Automatic WHPX -> TCG fallback when Windows Hypervisor Platform
 *        is missing or fails within the first 8 seconds.
 *
 *  Build (llvm-mingw / MinGW-w64):
 *      x86_64-w64-mingw32-gcc -O2 -municode -mwindows launcher.c \
 *          -o ../AlightMotionPortable.exe -lgdi32 -lshell32 -lpsapi -lpdh
 *
 *  Everything is resolved relative to the EXE folder -> fully portable.
 */

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <tlhelp32.h>

#ifndef BELOW_NORMAL_PRIORITY_CLASS
#define BELOW_NORMAL_PRIORITY_CLASS 0x00004000
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <wchar.h>

/* ------------------------------------------------------------------ */
/*  Constants                                                          */
/* ------------------------------------------------------------------ */
#define APP_TITLE      L"Alight Motion Portable"
#define APP_VERSION    L"v0.3.4"
#define WIN_W          500
#define WIN_H          724
#define TIMER_ID       1
#define TIMER_MS       1000
#define WM_APP_ADB     (WM_APP + 2)

#define IDB_CLOSE      1
#define IDB_START      2
#define IDB_EXIT       3
#define IDB_RAM_M      4
#define IDB_RAM_P      5
#define IDB_CPU_M      6
#define IDB_CPU_P      7
#define IDB_RES        8
#define IDB_ACCEL      9
#define IDB_DATA       10
#define IDB_LOGS       11
#define IDB_HELP       12
#define IDB_DEBUG      13

enum { K_CLOSE, K_PRIMARY, K_DANGER, K_STEPPER, K_CYCLE, K_PILL };

/* palette */
#define COL_BG        RGB(22, 24, 29)
#define COL_CARD      RGB(30, 33, 40)
#define COL_CARD_BRD  RGB(48, 52, 63)
#define COL_SEP       RGB(40, 44, 54)
#define COL_TXT       RGB(236, 238, 245)
#define COL_TXT_DIM   RGB(148, 155, 172)
#define COL_TXT_FAINT RGB(104, 110, 124)
#define COL_ACCENT    RGB(124, 92, 255)
#define COL_ACCENT_HV RGB(141, 112, 255)
#define COL_ACCENT_DN RGB(103, 75, 224)
#define COL_GREEN     RGB(72, 199, 142)
#define COL_AMBER     RGB(240, 165, 66)
#define COL_RED       RGB(235, 87, 87)
#define COL_STEPPER   RGB(44, 48, 58)

/* button geometry */
static const struct { int id, kind, x, y, w, h; } BTN_DEF[] = {
    { IDB_CLOSE,  K_CLOSE,   WIN_W - 52, 10, 42, 42 },
    { IDB_START,  K_PRIMARY, 20,        166, 310, 62 },
    { IDB_EXIT,   K_DANGER, 346,       166, 134, 62 },
    { IDB_RAM_M,  K_STEPPER,336,       296,  30, 30 },
    { IDB_RAM_P,  K_STEPPER,430,       296,  30, 30 },
    { IDB_CPU_M,  K_STEPPER,336,       360,  30, 30 },
    { IDB_CPU_P,  K_STEPPER,430,       360,  30, 30 },
    { IDB_RES,    K_CYCLE,  336,       424, 124, 34 },
    { IDB_ACCEL,  K_CYCLE,  336,       488, 124, 34 },
    { IDB_DATA,   K_PILL,    20,       536, 104, 40 },
    { IDB_LOGS,   K_PILL,   132,       536, 104, 40 },
    { IDB_HELP,   K_PILL,   244,       536, 104, 40 },
    { IDB_DEBUG,  K_PILL,   356,       536, 124, 40 },
};
#define BTN_COUNT (int)(sizeof(BTN_DEF) / sizeof(BTN_DEF[0]))

typedef struct {
    int  kind;
    int  x, y, w, h;
    BOOL hover, down;
} Btn;
static Btn g_btns[BTN_COUNT];

typedef struct {
    int      ramMB;
    int      cores;
    int      diskGB;
    int      adbPort;
    wchar_t  accel[16];        /* auto | whpx | tcg */
    wchar_t  resolution[32];   /* 1280x720 */
    wchar_t  machine[32];      /* q35 */
    wchar_t  extraArgs[512];
    wchar_t  isoFile[160];     /* file name inside Runtime\Android */
    wchar_t  apkFile[160];     /* relative to base dir */
    wchar_t  kernelFile[96];   /* file name inside Runtime\Android */
    wchar_t  initrdFile[96];   /* file name inside Runtime\Android */
    int      debugMode;        /* 0 | 1  serial + verbose logging */
} Config;

/* ------------------------------------------------------------------ */
/*  Globals                                                            */
/* ------------------------------------------------------------------ */
static HINSTANCE g_hInst;
static HWND      g_hWnd;
static HFONT     g_fTitle, g_fSub, g_fBig, g_fBtn, g_fLbl, g_fHint, g_fSmall, g_fVal;

static wchar_t g_baseDir[MAX_PATH];
static wchar_t g_iniPath[MAX_PATH];
static wchar_t g_logDir[MAX_PATH];
static wchar_t g_dataDir[MAX_PATH];
static wchar_t g_qemuExe[MAX_PATH];
static wchar_t g_qemuImg[MAX_PATH];
static wchar_t g_adbExe[MAX_PATH];
static wchar_t g_diskPath[MAX_PATH];
static wchar_t g_isoPath[MAX_PATH];
static wchar_t g_kernelPath[MAX_PATH];
static wchar_t g_initrdPath[MAX_PATH];
static wchar_t g_apkPath[MAX_PATH];
static wchar_t g_readmePath[MAX_PATH];

static Config g_cfg;
static int    g_hostCores = 2;
static BOOL   g_whpxProbe = FALSE;   /* set once when WHPX known-working */

static HANDLE       g_hProc   = NULL;
static DWORD        g_pid     = 0;
static ULONGLONG    g_startTick = 0;
static BOOL         g_autoFallback = FALSE;
static BOOL         g_installMode  = FALSE;
static wchar_t      g_actualAccel[8] = L"-";
static wchar_t      g_bootPath[16]   = L"boot:?";   /* v0.3.3 */
static wchar_t      g_lastExit[32]   = L"";

/* adb worker */
static volatile LONG g_adbPhase = 0;  /* 1 conn 2 boot 3 check 4 install 5 launch 6 done 99 fail */
static HANDLE        g_adbThread = NULL;

/* metrics */
static ULONGLONG g_lastK = 0, g_lastU = 0, g_lastTick = 0;
static double    g_cpuPct = 0.0;
static SIZE_T    g_ramBytes = 0, g_ramPeak = 0;
static double    g_gpuPct = -1.0;
static double    g_vramMB = -1.0;

static PDH_HQUERY   g_pdh   = NULL;
static PDH_HCOUNTER g_cGpu  = NULL;
static PDH_HCOUNTER g_cVram = NULL;
static BOOL         g_pdhOk = FALSE;
static wchar_t      g_pidPrefix[32] = L"";

/* status text (Persian, drawn RTL) */
static wchar_t g_tStatus[240] = L"متوقف — برای شروع، Start را بزنید";
static wchar_t g_tInfo[160]   = L"";

/* ------------------------------------------------------------------ */
/*  Helpers                                                            */
/* ------------------------------------------------------------------ */
static void wfmt(wchar_t *buf, size_t n, const wchar_t *fmt, ...)
{
    va_list ap;
    if (!buf || n == 0) return;
    va_start(ap, fmt);
    _vsnwprintf(buf, n - 1, fmt, ap);
    va_end(ap);
    buf[n - 1] = 0;
}

static BOOL FileExistsW_(LPCWSTR path)
{
    DWORD a = GetFileAttributesW(path);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static BOOL DirExistsW_(LPCWSTR path)
{
    DWORD a = GetFileAttributesW(path);
    return (a != INVALID_FILE_ATTRIBUTES) && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void EnsureDir(LPCWSTR path)
{
    if (!DirExistsW_(path)) CreateDirectoryW(path, NULL);
}

static void OpenFolder(LPCWSTR path)
{
    EnsureDir(path);
    ShellExecuteW(g_hWnd, L"open", path, NULL, NULL, SW_SHOWNORMAL);
}

/* On-disk (allocated) size of a sparse qcow2 in MB.
 * A freshly created empty qcow2 takes ~0.2 MB, an installed Android
 * system over 1.5 GB - this is how the launcher detects whether the
 * one-time installation has already been completed.              */
static ULONGLONG DiskAllocatedMB(LPCWSTR path)
{
    DWORD hi = 0;
    DWORD lo = GetCompressedFileSizeW(path, &hi);
    if (lo == INVALID_FILE_SIZE && GetLastError() != NO_ERROR) return 0;
    return ((ULONGLONG)hi << 32 | lo) / (1024 * 1024);
}

static void ShellOpenFile(LPCWSTR path)
{
    ShellExecuteW(g_hWnd, L"open", path, NULL, NULL, SW_SHOWNORMAL);
}

static void LogW_(LPCWSTR line)
{
    wchar_t path[MAX_PATH];
    SYSTEMTIME st;
    FILE *f;
    GetLocalTime(&st);
    wfmt(path, MAX_PATH, L"%ls\\launcher.log", g_logDir);
    f = _wfopen(path, L"a+, ccs=UTF-8");
    if (!f) return;
    fwprintf(f, L"[%02d:%02d:%02d] %ls\n", st.wHour, st.wMinute, st.wSecond, line);
    fclose(f);
}

static void SetStatus(const wchar_t *fmt, ...)
{
    va_list ap;
    wchar_t buf[240];
    va_start(ap, fmt);
    _vsnwprintf(buf, 239, fmt, ap);
    va_end(ap);
    buf[239] = 0;
    wcsncpy(g_tStatus, buf, 239);
    g_tStatus[239] = 0;
    if (g_hWnd) InvalidateRect(g_hWnd, NULL, FALSE);
}

static void SetInfo(const wchar_t *fmt, ...)
{
    va_list ap;
    wchar_t buf[160];
    va_start(ap, fmt);
    _vsnwprintf(buf, 159, fmt, ap);
    va_end(ap);
    buf[159] = 0;
    wcsncpy(g_tInfo, buf, 159);
    g_tInfo[159] = 0;
    if (g_hWnd) InvalidateRect(g_hWnd, NULL, FALSE);
}

/* Run a console tool hidden, capture combined stdout+stderr (ANSI).
 * Returns TRUE when the process ran; exitCode receives the code.    */
static BOOL RunCaptureTimeout(LPCWSTR exe, LPCWSTR args,
                              char *out, DWORD outCap,
                              DWORD timeoutMs, DWORD *exitCode)
{
    SECURITY_ATTRIBUTES sa;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL;
    wchar_t cmd[2048];
    DWORD tick0, elapsed = 0;
    BOOL ok = FALSE;

    if (out && outCap) out[0] = 0;
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = NULL; sa.bInheritHandle = TRUE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return FALSE;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    wfmt(cmd, 2048, L"\"%ls\" %ls", exe, args ? args : L"");
    ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = NULL;

    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, g_baseDir, &si, &pi)) {
        CloseHandle(rd); CloseHandle(wr);
        return FALSE;
    }
    CloseHandle(pi.hThread);
    CloseHandle(wr);   /* let the child see EOF when it exits */

    tick0 = GetTickCount();
    if (out) {
        DWORD got = 0, total = 0;
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL)) break;
            if (avail > 0) {
                DWORD n = avail;
                if (n > outCap - 1 - total) n = outCap - 1 - total;
                if (n > 0 && ReadFile(rd, out + total, n, &got, NULL) && got) {
                    total += got; out[total] = 0;
                } else break;
            } else {
                if (WaitForSingleObject(pi.hProcess, 60) == WAIT_OBJECT_0) {
                    /* drain remaining */
                    for (;;) {
                        if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
                        DWORD n = avail;
                        if (n > outCap - 1 - total) n = outCap - 1 - total;
                        if (n == 0) break;
                        if (!ReadFile(rd, out + total, n, &got, NULL) || !got) break;
                        total += got; out[total] = 0;
                    }
                    break;
                }
                elapsed = GetTickCount() - tick0;
                if (elapsed > timeoutMs) {
                    TerminateProcess(pi.hProcess, 2);
                    WaitForSingleObject(pi.hProcess, 2000);
                    break;
                }
            }
            if (total >= outCap - 1) break;
        }
    } else {
        while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) {
            elapsed = GetTickCount() - tick0;
            if (elapsed > timeoutMs) { TerminateProcess(pi.hProcess, 2); break; }
        }
    }

    if (exitCode) {
        DWORD c = 0;
        GetExitCodeProcess(pi.hProcess, &c);
        *exitCode = c;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    ok = TRUE;
    return ok;
}

/* ------------------------------------------------------------------ */
/*  Config                                                             */
/* ------------------------------------------------------------------ */
static void ReadConfig(void)
{
    wchar_t buf[600];
    GetPrivateProfileStringW(L"runtime", L"Accel", L"auto", buf, 15, g_iniPath);
    wcsncpy(g_cfg.accel, buf, 15); g_cfg.accel[15] = 0;
    GetPrivateProfileStringW(L"runtime", L"Resolution", L"1280x720", buf, 31, g_iniPath);
    wcsncpy(g_cfg.resolution, buf, 31); g_cfg.resolution[31] = 0;
    GetPrivateProfileStringW(L"runtime", L"Machine", L"pc", buf, 31, g_iniPath);
    wcsncpy(g_cfg.machine, buf, 31); g_cfg.machine[31] = 0;
    /* v0.3.4: pc (i440FX) is the machine type verified with the bundled
     * android-x86 runtime - always use it regardless of the ini value. */
    wcsncpy(g_cfg.machine, L"pc", 31); g_cfg.machine[31] = 0;
    GetPrivateProfileStringW(L"runtime", L"ExtraQemuArgs", L"", buf, 511, g_iniPath);
    wcsncpy(g_cfg.extraArgs, buf, 511); g_cfg.extraArgs[511] = 0;
    GetPrivateProfileStringW(L"android", L"IsoFile", L"", buf, 159, g_iniPath);
    wcsncpy(g_cfg.isoFile, buf, 159); g_cfg.isoFile[159] = 0;
    GetPrivateProfileStringW(L"android", L"ApkFile", L"Data\\APK\\alight-motion.apk", buf, 159, g_iniPath);
    wcsncpy(g_cfg.apkFile, buf, 159); g_cfg.apkFile[159] = 0;
    GetPrivateProfileStringW(L"android", L"KernelFile", L"kernel", buf, 95, g_iniPath);
    wcsncpy(g_cfg.kernelFile, buf, 95); g_cfg.kernelFile[95] = 0;
    GetPrivateProfileStringW(L"android", L"InitrdFile", L"initrd.img", buf, 95, g_iniPath);
    wcsncpy(g_cfg.initrdFile, buf, 95); g_cfg.initrdFile[95] = 0;
    g_cfg.debugMode = (int)GetPrivateProfileIntW(L"runtime", L"DebugMode", 0, g_iniPath);

    g_cfg.ramMB   = (int)GetPrivateProfileIntW(L"runtime", L"RamMB", 2560, g_iniPath);
    g_cfg.cores   = (int)GetPrivateProfileIntW(L"runtime", L"CPUCores", 2, g_iniPath);
    g_cfg.diskGB  = (int)GetPrivateProfileIntW(L"android", L"DiskSizeGB", 32, g_iniPath);
    g_cfg.adbPort = (int)GetPrivateProfileIntW(L"android", L"AdbPort", 5555, g_iniPath);

    if (g_cfg.ramMB < 1024)  g_cfg.ramMB = 1024;
    if (g_cfg.ramMB > 4096)  g_cfg.ramMB = 4096;
    if (g_cfg.cores < 1)     g_cfg.cores = 1;
    if (g_cfg.cores > 2)     g_cfg.cores = 2;
    if (g_cfg.adbPort < 1 || g_cfg.adbPort > 65535) g_cfg.adbPort = 5555;

    wfmt(g_qemuExe,  MAX_PATH, L"%ls\\Runtime\\QEMU\\qemu-system-x86_64.exe", g_baseDir);
    wfmt(g_qemuImg,  MAX_PATH, L"%ls\\Runtime\\QEMU\\qemu-img.exe", g_baseDir);
    wfmt(g_adbExe,   MAX_PATH, L"%ls\\Tools\\adb.exe", g_baseDir);
    wfmt(g_diskPath, MAX_PATH, L"%ls\\Data\\Android\\system.qcow2", g_baseDir);
    if (g_cfg.isoFile[0])
        wfmt(g_isoPath, MAX_PATH, L"%ls\\Runtime\\Android\\%ls", g_baseDir, g_cfg.isoFile);
    else
        g_isoPath[0] = 0;
    wfmt(g_apkPath,     MAX_PATH, L"%ls\\%ls", g_baseDir, g_cfg.apkFile);
    wfmt(g_readmePath,  MAX_PATH, L"%ls\\README.md", g_baseDir);
    wfmt(g_kernelPath,  MAX_PATH, L"%ls\\Runtime\\Android\\%ls", g_baseDir,
         g_cfg.kernelFile[0] ? g_cfg.kernelFile : L"kernel");
    wfmt(g_initrdPath,  MAX_PATH, L"%ls\\Runtime\\Android\\%ls", g_baseDir,
         g_cfg.initrdFile[0] ? g_cfg.initrdFile : L"initrd.img");
}

static void SaveOptions(void)
{
    wchar_t v[32];
    wfmt(v, 31, L"%d", g_cfg.ramMB);
    WritePrivateProfileStringW(L"runtime", L"RamMB", v, g_iniPath);
    wfmt(v, 31, L"%d", g_cfg.cores);
    WritePrivateProfileStringW(L"runtime", L"CPUCores", v, g_iniPath);
    WritePrivateProfileStringW(L"runtime", L"Resolution", g_cfg.resolution, g_iniPath);
    WritePrivateProfileStringW(L"runtime", L"Accel", g_cfg.accel, g_iniPath);
    WritePrivateProfileStringW(L"runtime", L"DebugMode", g_cfg.debugMode ? L"1" : L"0", g_iniPath);
}

/* ------------------------------------------------------------------ */
/*  Runtime boot                                                       */
/* ------------------------------------------------------------------ */
DWORD WINAPI AdbWorker(LPVOID param);

/* v0.3.3: kill leftover QEMU processes from a previous crashed/stuck
 * session BEFORE starting a new one.  A leftover QEMU keeps the write lock
 * on the qcow2 data disk, which makes every new QEMU die instantly with no
 * visible error ("Start pressed -> nothing happens"). */
static void KillStaleQemu(void)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe;
    BOOL more;

    if (snap == INVALID_HANDLE_VALUE) return;
    pe.dwSize = sizeof(pe);
    more = Process32FirstW(snap, &pe);
    while (more) {
        if (lstrcmpiW(pe.szExeFile, L"qemu-system-x86_64.exe") == 0) {
            HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE,
                                   pe.th32ProcessID);
            if (p) {
                TerminateProcess(p, 1);
                WaitForSingleObject(p, 3000);
                CloseHandle(p);
                LogW_(L"Stale QEMU killed");
            }
        }
        more = Process32NextW(snap, &pe);
    }
    CloseHandle(snap);
}

/* v0.3.3: show the tail of Logs\qemu-console.log in a dialog so a dead
 * QEMU never fails silently.  A missing or empty log is handled safely. */
static void ShowQemuErrorTail(DWORD exitCode)
{
    wchar_t path[MAX_PATH];
    wchar_t wbuf[1301];
    wchar_t msg[1900];
    char buf[1201];
    size_t n = 0;
    long sz;
    FILE *f;

    wbuf[0] = 0;
    wfmt(path, MAX_PATH, L"%ls\\qemu-console.log", g_logDir);
    f = _wfopen(path, L"rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        sz = ftell(f);
        if (sz > 1100) fseek(f, -1100, SEEK_END);
        else           fseek(f, 0, SEEK_SET);
        n = fread(buf, 1, 1200, f);
        fclose(f);
    }
    if (n > 0) {
        int wn;
        buf[n] = 0;
        wbuf[0] = 0;
        wn = MultiByteToWideChar(CP_UTF8, 0, buf, -1, wbuf, 1300);
        if (wn <= 0) wbuf[0] = 0;   /* conversion failed -> fallback text */
        else         wbuf[1300] = 0;
    }
    if (!wbuf[0])
        wfmt(msg, 1899,
             L"QEMU با کد خروج %lu متوقف شد و لاگ کنسول خالی ماند.\n"
             L"اگر تکرار شد: در Options شتاب‌دهی را روی tcg بگذارید و "
             L"Logs\\launcher.log را بفرستید.",
             (unsigned long)exitCode);
    else
        wfmt(msg, 1899,
             L"QEMU با کد خروج %lu متوقف شد. آخرین خطوط کنسول:\n\n%ls",
             (unsigned long)exitCode, wbuf);
    MessageBoxW(g_hWnd, msg, L"خطای Runtime", MB_ICONERROR | MB_OK);
}

static void ParseResolution(int *x, int *y)
{
    wchar_t *p = wcschr(g_cfg.resolution, L'x');
    *x = 1280; *y = 720;
    if (!p) p = wcschr(g_cfg.resolution, L'X');
    if (p) {
        *p = 0;
        *x = _wtoi(g_cfg.resolution);
        *y = _wtoi(p + 1);
        *p = L'x';
    }
    if (*x < 640 || *x > 4096) *x = 1280;
    if (*y < 480 || *y > 2160) *y = 720;
}

/* v0.3.4: the command line is assembled piece by piece with a bounded
 * append helper.  The v0.3.3 crash ("panel closes the moment START is
 * pressed") was exactly this kind of bug: a giant varargs format whose
 * specifier count no longer matched its argument list, so an int (the
 * adb port) was dereferenced as a string pointer.  AppendCmd cannot
 * overflow and every piece is added separately - misalignment of this
 * kind is structurally impossible now. */
static void AppendCmd(wchar_t *cmd, size_t cap, const wchar_t *part)
{
    size_t len  = wcslen(cmd);
    size_t plen = wcslen(part);
    size_t room;

    if (len + plen <= cap - 1) { wcscat(cmd, part); return; }
    room = (cap > len + 1) ? cap - 1 - len : 0;
    if (room) wcsncat(cmd, part, room);
    cmd[cap - 1] = 0;
}

static void BuildCommand(BOOL install, BOOL forceTcg, wchar_t *cmd, size_t cmdLen)
{
    wchar_t piece[1100];
    wchar_t vga[80];
    wchar_t append[512];
    int xres, yres;

    (void)install;

    cmd[0] = 0;

    if (forceTcg || lstrcmpiW(g_cfg.accel, L"tcg") == 0)
        wcsncpy(g_actualAccel, L"tcg", 7);
    else
        wcsncpy(g_actualAccel, L"whpx", 7);
    g_actualAccel[7] = 0;

    /* QEMU exe + window title + proven display backend.  gl=off keeps
     * SDL on the GDI path: GT 610 has no usable OpenGL for QEMU, and the
     * guest renders with SwiftShader anyway (HWACCEL=0 below). */
    wfmt(piece, 1099,
         L"\"%ls\" -name \"Alight Motion Portable - Android\" -display sdl,gl=off ",
         g_qemuExe);
    AppendCmd(cmd, cmdLen, piece);

    /* v0.3.2: machine pc (i440FX) is the verified type for this runtime */
    wfmt(piece, 1099,
         L"-machine pc -m %d -smp %d,sockets=1 -accel %ls%s ",
         g_cfg.ramMB, g_cfg.cores,
         g_actualAccel[0] == L't' ? L"tcg,thread=multi" : L"whpx",
         g_actualAccel[0] == L't' ? L" -cpu max " : L"");
    AppendCmd(cmd, cmdLen, piece);

    /* requested guest resolution via EDID preferred mode */
    ParseResolution(&xres, &yres);
    if (g_cfg.resolution[0] == 0 || lstrcmpiW(g_cfg.resolution, L"auto") == 0)
        wcsncpy(vga, L"-vga std ", 79);
    else
        wfmt(vga, 79, L"-device VGA,edid=on,xres=%d,yres=%d ", xres, yres);
    AppendCmd(cmd, cmdLen, vga);

    /* Boot path - direct kernel boot is the fast proven path; plain
     * ISO/GRUB stays as fallback (also used when kernel/initrd.img are
     * missing on disk, e.g. update files not copied to Runtime\Android). */
    if (FileExistsW_(g_kernelPath) && FileExistsW_(g_initrdPath) && g_isoPath[0]) {
        wcsncpy(g_bootPath, L"boot:direct", 15); g_bootPath[15] = 0;
        wfmt(append, 511,
             L"root=/dev/ram0 quiet SRC= DATA=/dev/block/vda "
             L"androidboot.selinux=permissive HWACCEL=0%s",
             g_cfg.debugMode ? L" console=ttyS0,115200" : L"");
        wfmt(piece, 1099,
             L"-kernel \"%ls\" -initrd \"%ls\" -append \"%ls\" "
             L"-drive file=\"%ls\",format=raw,if=virtio,media=disk,readonly=on ",
             g_kernelPath, g_initrdPath, append, g_isoPath);
        AppendCmd(cmd, cmdLen, piece);
    } else {
        wcsncpy(g_bootPath, L"boot:iso-grub", 15); g_bootPath[15] = 0;
        wfmt(piece, 1099, L"-cdrom \"%ls\" -boot d ", g_isoPath);
        AppendCmd(cmd, cmdLen, piece);
    }

    /* fixed device set (proven live-boot configuration) */
    AppendCmd(cmd, cmdLen,
              L"-device qemu-xhci -device usb-tablet "
              L"-device intel-hda -device hda-duplex ");
    wfmt(piece, 1099,
         L"-netdev user,id=net0,hostfwd=tcp:127.0.0.1:%d-:5555 "
         L"-device virtio-net-pci,netdev=net0 ", g_cfg.adbPort);
    AppendCmd(cmd, cmdLen, piece);

    /* data disk = first virtio drive -> guest DATA=/dev/block/vda */
    wfmt(piece, 1099,
         L"-drive file=\"%ls\",if=virtio,format=qcow2,discard=unmap ",
         g_diskPath);
    AppendCmd(cmd, cmdLen, piece);

    if (g_cfg.debugMode) {
        wfmt(piece, 1099, L"-serial file:\"%ls\\Guest-Serial.log\" ", g_logDir);
        AppendCmd(cmd, cmdLen, piece);
    }

    AppendCmd(cmd, cmdLen, L"-rtc base=localtime");

    if (g_cfg.extraArgs[0]) {
        AppendCmd(cmd, cmdLen, L" ");
        AppendCmd(cmd, cmdLen, g_cfg.extraArgs);
    }
}

static BOOL StartRuntime(BOOL install, BOOL forceTcg)
{
    wchar_t cmd[3072];
    wchar_t logPath[MAX_PATH];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa;
    HANDLE hOut, hIn;

    if (!FileExistsW_(g_qemuExe)) {
        MessageBoxW(g_hWnd,
            L"فایل Runtime\\QEMU\\qemu-system-x86_64.exe پیدا نشد.\n\n"
            L"بسته کامل (ZIP) را بدون حذف فایل‌ها باز کنید.",
            L"Runtime موجود نیست", MB_ICONWARNING | MB_OK);
        return FALSE;
    }
    if (install && (!g_isoPath[0] || !FileExistsW_(g_isoPath))) {
        MessageBoxW(g_hWnd,
            L"فایل ISO اندروید در Runtime\\Android پیدا نشد.",
            L"ISO موجود نیست", MB_ICONWARNING | MB_OK);
        return FALSE;
    }
    if (g_hProc) {
        MessageBoxW(g_hWnd, L"Runtime هم‌اکنون در حال اجراست.", L"توجه", MB_OK | MB_ICONINFORMATION);
        return FALSE;
    }

    KillStaleQemu();   /* v0.3.3: clear leftovers that hold the disk lock */

    EnsureDir(g_logDir);
    BuildCommand(install, forceTcg, cmd, 3071);
    {
        wchar_t dbgLine[64];
        wfmt(dbgLine, 63, L"DebugMode=%d", g_cfg.debugMode);
        LogW_(dbgLine);
    }

    ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));
    wfmt(logPath, MAX_PATH, L"%ls\\qemu-console.log", g_logDir);
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = NULL; sa.bInheritHandle = TRUE;
    hOut = CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    hIn  = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    if (hOut != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = hOut; si.hStdError = hOut;
        si.hStdInput = (hIn != INVALID_HANDLE_VALUE) ? hIn : NULL;
    }

    SetStatus(L"در حال اجرای QEMU ...");
    if (!CreateProcessW(g_qemuExe, cmd, NULL, NULL, TRUE, 0, NULL, g_baseDir, &si, &pi)) {
        wchar_t msg[600];
        wfmt(msg, 600, L"اجرای QEMU ناموفق بود.\nکد خطا: %lu", GetLastError());
        MessageBoxW(g_hWnd, msg, L"خطا", MB_ICONERROR | MB_OK);
        LogW_(msg);
        if (hOut != INVALID_HANDLE_VALUE) CloseHandle(hOut);
        if (hIn  != INVALID_HANDLE_VALUE) CloseHandle(hIn);
        return FALSE;
    }
    if (hOut != INVALID_HANDLE_VALUE) CloseHandle(hOut);
    if (hIn  != INVALID_HANDLE_VALUE) CloseHandle(hIn);
    CloseHandle(pi.hThread);

    /* v0.3.3 THE FREEZE FIX: TCG with 2 vCPU threads at normal priority
     * saturates both logical cores of a 2C/2T CPU.  Windows then stops
     * scheduling the panel and the QEMU/SDL main threads, they cannot pump
     * messages, and both windows show "(Not Responding)".  Below-normal
     * priority keeps every UI thread responsive while TCG still consumes
     * all idle CPU cycles - the boot itself is not slower in practice. */
    SetPriorityClass(pi.hProcess, BELOW_NORMAL_PRIORITY_CLASS);

    g_hProc       = pi.hProcess;
    g_pid         = pi.dwProcessId;
    g_startTick   = GetTickCount64();
    g_lastK = g_lastU = g_lastTick = 0;
    g_cpuPct = 0; g_ramBytes = g_ramPeak = 0; g_gpuPct = -1; g_vramMB = -1;
    g_autoFallback = (lstrcmpiW(g_cfg.accel, L"auto") == 0) && !forceTcg;
    g_installMode  = install;
    wfmt(g_pidPrefix, 31, L"pid_%lu_", (unsigned long)g_pid);

    if (install) {
        SetStatus(L"نصب خودکار اندروید شروع شد — ۱۵ تا ۴۰ دقیقه؛ در پایان Enter بزنید (README بخش ۳)");
        SetInfo(L"install mode · %ls", g_actualAccel);
        LogW_(L"Install-mode start");
    } else {
        SetStatus(L"Android در حال بوت است — چند دقیقه صبر کنید ...");
        SetInfo(L"%ls · %ls · PID %lu", g_actualAccel, g_bootPath, (unsigned long)g_pid);
        LogW_(L"Start");
    }
    if (g_adbThread) { CloseHandle(g_adbThread); g_adbThread = NULL; }
    InterlockedExchange(&g_adbPhase, 1);
    g_adbThread = CreateThread(NULL, 0, AdbWorker, NULL, 0, NULL);
    LogW_(cmd);
    return TRUE;
}

static BOOL CALLBACK CloseEnumProc(HWND hwnd, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == (DWORD)lp && IsWindowVisible(hwnd)) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return FALSE;
    }
    return TRUE;
}

static void StopRuntime(void)
{
    char out[512];
    if (!g_hProc) return;

    InterlockedExchange(&g_adbPhase, 0);
    EnumWindows(CloseEnumProc, (LPARAM)g_pid);
    if (WaitForSingleObject(g_hProc, 8000) != WAIT_OBJECT_0) {
        TerminateProcess(g_hProc, 1);
        WaitForSingleObject(g_hProc, 3000);
        LogW_(L"Forced termination");
    }
    CloseHandle(g_hProc);
    g_hProc = NULL; g_pid = 0;
    g_cpuPct = 0; g_ramBytes = 0; g_gpuPct = -1; g_vramMB = -1;

    if (g_adbThread) {
        WaitForSingleObject(g_adbThread, 1500);
        CloseHandle(g_adbThread);
        g_adbThread = NULL;
    }
    if (FileExistsW_(g_adbExe)) {
        RunCaptureTimeout(g_adbExe, L"kill-server", out, sizeof(out), 5000, NULL);
    }
    LogW_(L"Stop");
    SetStatus(L"متوقف — برای شروع، Start را بزنید");
    SetInfo(L"");
}

/* ------------------------------------------------------------------ */
/*  adb worker: wait for boot -> install APK once -> launch app        */
/* ------------------------------------------------------------------ */
static const wchar_t *AdbPhaseText(LONG ph)
{
    switch (ph) {
    case 1:  return L"در حال اتصال به Android (adb) ...";
    case 2:  return L"در انتظار بوت کامل Android ...";
    case 3:  return L"بررسی نصب Alight Motion ...";
    case 4:  return L"در حال نصب Alight Motion — این مرحله چند دقیقه طول می‌کشد ...";
    case 5:  return L"در حال باز کردن Alight Motion ...";
    case 6:  return L"Alight Motion اجرا شد — موفق باشی!";
    case 99: return L"اتصال adb ناموفق بود — Runtime هنوز بوت نشده؟ (Start را دوباره امتحان کن)";
    }
    return L"";
}

static void AdbPost(LONG ph) { PostMessageW(g_hWnd, WM_APP_ADB, (WPARAM)ph, 0); }

static BOOL AdbShellOk(const wchar_t *shellCmd, char *out, DWORD cap, DWORD timeoutMs)
{
    wchar_t args[512];
    DWORD code = 0;
    wfmt(args, 511, L"-s 127.0.0.1:%d shell %ls", g_cfg.adbPort, shellCmd);
    if (!RunCaptureTimeout(g_adbExe, args, out, cap, timeoutMs, &code)) return FALSE;
    return code == 0;
}

DWORD WINAPI AdbWorker(LPVOID param)
{
    char out[1024];
    wchar_t args[512];
    int tries;
    DWORD code;

    (void)param;

    /* adb connect loop — be patient on slow first boots (TCG / dexopt) */
    {
        int maxTries = 300;
        for (tries = 0; tries < maxTries; tries++) {
            if (!g_hProc || InterlockedCompareExchange(&g_adbPhase, 0, 0) == 0) return 0;
            wfmt(args, 511, L"connect 127.0.0.1:%d", g_cfg.adbPort);
            RunCaptureTimeout(g_adbExe, args, out, sizeof(out), 8000, NULL);
            if (strstr(out, "connected") || strstr(out, "already")) break;
            Sleep(3000);
        }
        if (tries >= maxTries) { AdbPost(99); return 0; }
    }

    /* wait for boot completion (up to ~12 min — TCG boots slowly) */
    AdbPost(2);
    for (tries = 0; tries < 240; tries++) {
        if (!g_hProc || InterlockedCompareExchange(&g_adbPhase, 0, 0) == 0) return 0;
        out[0] = 0;
        AdbShellOk(L"getprop sys.boot_completed", out, sizeof(out), 10000);
        if (strncmp(out, "1", 1) == 0) break;
        Sleep(3000);
    }
    if (tries >= 240) { AdbPost(99); return 0; }

    /* is Alight Motion already installed? */
    AdbPost(3);
    out[0] = 0;
    if (!AdbShellOk(L"pm path com.alightcreative.motion", out, sizeof(out), 20000)) {
        /* non-zero is fine here; empty output = not installed */
    }
    if (strstr(out, "package:") == NULL && FileExistsW_(g_apkPath)) {
        AdbPost(4);
        wfmt(args, 511, L"-s 127.0.0.1:%d install -r \"%ls\"", g_cfg.adbPort, g_apkPath);
        if (!RunCaptureTimeout(g_adbExe, args, out, sizeof(out), 1800000, &code) || code != 0) {
            AdbPost(99);
            return 0;
        }
    }

    /* launch the app */
    AdbPost(5);
    wfmt(args, 511, L"-s 127.0.0.1:%d shell monkey -p com.alightcreative.motion -c android.intent.category.LAUNCHER 1",
         g_cfg.adbPort);
    RunCaptureTimeout(g_adbExe, args, out, sizeof(out), 60000, &code);
    if (g_hProc) AdbPost(6);
    return 0;
}

/* ------------------------------------------------------------------ */
/*  One-time disk creation with bundled qemu-img                       */
/* ------------------------------------------------------------------ */
static BOOL CreateAndroidDisk(void)
{
    wchar_t args[512];
    wchar_t dir[MAX_PATH];
    DWORD code = 0;

    if (FileExistsW_(g_diskPath)) return TRUE;
    wfmt(dir, MAX_PATH, L"%ls\\Data\\Android", g_baseDir);
    EnsureDir(dir);
    if (!FileExistsW_(g_qemuImg)) {
        MessageBoxW(g_hWnd, L"qemu-img.exe پیدا نشد — بسته ناقص است.",
                    L"خطا", MB_ICONERROR | MB_OK);
        return FALSE;
    }
    SetStatus(L"در حال ساخت دیسک مجازی (%d GB) ...", g_cfg.diskGB);
    UpdateWindow(g_hWnd);
    wfmt(args, 511, L"create -f qcow2 \"%ls\" %dG", g_diskPath, g_cfg.diskGB);
    if (!RunCaptureTimeout(g_qemuImg, args, NULL, 0, 120000, &code) ||
        !FileExistsW_(g_diskPath)) {
        MessageBoxW(g_hWnd, L"ساخت دیسک مجازی ناموفق بود — Logs\\launcher.log را ببینید.",
                    L"خطا", MB_ICONERROR | MB_OK);
        return FALSE;
    }
    LogW_(L"Virtual disk created");
    return TRUE;
}

/* ------------------------------------------------------------------ */
/*  PDH GPU counters                                                   */
/* ------------------------------------------------------------------ */
static void PdhInit(void)
{
    if (PdhOpenQueryW(NULL, 0, &g_pdh) != ERROR_SUCCESS) { g_pdh = NULL; return; }
    if (PdhAddEnglishCounterW(g_pdh, L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_cGpu) != ERROR_SUCCESS) {
        PdhCloseQuery(g_pdh); g_pdh = NULL; return;
    }
    if (PdhAddEnglishCounterW(g_pdh, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &g_cVram) != ERROR_SUCCESS) {
        PdhCloseQuery(g_pdh); g_pdh = NULL; g_cGpu = NULL; g_cVram = NULL; return;
    }
    PdhCollectQueryData(g_pdh);
    g_pdhOk = TRUE;
}

static double PdhSampleGpu(void)
{
    DWORD cb = 0, n = 0;
    PDH_STATUS st;
    PPDH_FMT_COUNTERVALUE_ITEM_W items;
    double best = -1.0;
    BYTE *buf;

    if (!g_pdhOk || !g_cGpu) return -1.0;
    st = PdhGetFormattedCounterArrayW(g_cGpu, PDH_FMT_DOUBLE, &cb, &n, NULL);
    if (st != PDH_MORE_DATA && st != (PDH_STATUS)ERROR_SUCCESS) return -1.0;
    if (cb == 0) return -1.0;
    buf = (BYTE *)malloc(cb);
    if (!buf) return -1.0;
    items = (PPDH_FMT_COUNTERVALUE_ITEM_W)buf;
    st = PdhGetFormattedCounterArrayW(g_cGpu, PDH_FMT_DOUBLE, &cb, &n, items);
    if (st == ERROR_SUCCESS) {
        DWORD i;
        for (i = 0; i < n; i++) {
            if (wcsstr(items[i].szName, g_pidPrefix)) {
                double v = items[i].FmtValue.doubleValue;
                if (v > best) best = v;
            }
        }
    }
    free(buf);
    return best;
}

static double PdhSampleVram(void)
{
    DWORD cb = 0, n = 0;
    PDH_STATUS st;
    PPDH_FMT_COUNTERVALUE_ITEM_W items;
    double sum = 0.0;
    BYTE *buf;

    if (!g_pdhOk || !g_cVram) return -1.0;
    st = PdhGetFormattedCounterArrayW(g_cVram, PDH_FMT_DOUBLE, &cb, &n, NULL);
    if (st != PDH_MORE_DATA && st != (PDH_STATUS)ERROR_SUCCESS) return -1.0;
    if (cb == 0) return -1.0;
    buf = (BYTE *)malloc(cb);
    if (!buf) return -1.0;
    items = (PPDH_FMT_COUNTERVALUE_ITEM_W)buf;
    st = PdhGetFormattedCounterArrayW(g_cVram, PDH_FMT_DOUBLE, &cb, &n, items);
    if (st == ERROR_SUCCESS) {
        DWORD i;
        for (i = 0; i < n; i++) sum += items[i].FmtValue.doubleValue;
    }
    free(buf);
    return sum / (1024.0 * 1024.0);
}

/* ------------------------------------------------------------------ */
/*  Sampling                                                           */
/* ------------------------------------------------------------------ */
static void SampleRuntime(void)
{
    FILETIME fc, fe, fk, fu;
    ULARGE_INTEGER k, u;
    ULONGLONG now, dt;
    PROCESS_MEMORY_COUNTERS pmc;
    ULONGLONG up;

    if (!g_hProc) return;

    if (!GetProcessTimes(g_hProc, &fc, &fe, &fk, &fu)) return;
    k.LowPart = fk.dwLowDateTime;  k.HighPart = fk.dwHighDateTime;
    u.LowPart = fu.dwLowDateTime;  u.HighPart = fu.dwHighDateTime;
    now = GetTickCount64();

    if (g_lastTick) {
        dt = now - g_lastTick;
        if (dt > 200) {
            ULONGLONG used = (k.QuadPart - g_lastK) + (u.QuadPart - g_lastU);
            g_cpuPct = 100.0 * (double)used / ((double)dt * 10000.0) / (double)g_hostCores;
            if (g_cpuPct < 0) g_cpuPct = 0;
            if (g_cpuPct > 100) g_cpuPct = 100;
        }
    }
    g_lastK = k.QuadPart; g_lastU = u.QuadPart; g_lastTick = now;

    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(g_hProc, &pmc, sizeof(pmc))) {
        g_ramBytes = pmc.WorkingSetSize;
        if (pmc.PeakWorkingSetSize > g_ramPeak) g_ramPeak = pmc.PeakWorkingSetSize;
    }

    if (g_pdhOk) PdhCollectQueryData(g_pdh);
    g_gpuPct  = PdhSampleGpu();
    g_vramMB  = PdhSampleVram();

    up = (GetTickCount64() - g_startTick) / 1000;
    if (g_adbPhase >= 3 && g_adbPhase < 90)
        SetStatus(L"%ls", AdbPhaseText(g_adbPhase));
    else if (g_installMode)
        SetStatus(L"نصب خودکار اندروید در جریان است — تا پایان صبر کنید و در دیالوگ پایانی Enter را بزنید");
    else if (g_adbPhase > 0)
        SetStatus(L"%ls", AdbPhaseText(g_adbPhase));
    else
        SetStatus(L"Android در حال اجراست — پنجره QEMU باز است");

    if (g_gpuPct >= 0)
        SetInfo(L"%ls · %ls · %ls · CPU %.0f%% · RAM %lu MB · GPU %.0f%% · VRAM %.0f MB · %02d:%02d",
                g_actualAccel, g_bootPath, g_cfg.resolution,
                g_cpuPct, (unsigned long)(g_ramBytes / 1048576),
                g_gpuPct, g_vramMB >= 0 ? g_vramMB : 0.0,
                (int)((up / 60) % 100), (int)(up % 60));
    else
        SetInfo(L"%ls · %ls · %ls · CPU %.0f%% · RAM %lu MB · uptime %02d:%02d",
                g_actualAccel, g_bootPath, g_cfg.resolution,
                g_cpuPct, (unsigned long)(g_ramBytes / 1048576),
                (int)((up / 60) % 100), (int)(up % 60));
}

/* ------------------------------------------------------------------ */
/*  Painting helpers                                                   */
/* ------------------------------------------------------------------ */
static void FillRRect(HDC dc, int x, int y, int w, int h, int r,
                      COLORREF fill, COLORREF border)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH ob; HPEN op;
    ob = (HBRUSH)SelectObject(dc, br);
    op = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, x, y, x + w, y + h, r * 2, r * 2);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void DrawDot(HDC dc, int cx, int cy, int d, COLORREF c)
{
    HBRUSH br = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    HBRUSH ob; HPEN op;
    ob = (HBRUSH)SelectObject(dc, br);
    op = (HPEN)SelectObject(dc, pen);
    Ellipse(dc, cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}

static void ResDisplay(wchar_t *buf, size_t n)
{
    wchar_t tmp[32];
    wchar_t *p;
    wcsncpy(tmp, g_cfg.resolution, 31); tmp[31] = 0;
    p = wcschr(tmp, L'x');
    if (p) *p = 0xD7;   /* × */
    wfmt(buf, n, L"%ls", tmp);
}

static void AccelDisplay(wchar_t *buf, size_t n)
{
    if (lstrcmpiW(g_cfg.accel, L"whpx") == 0) wfmt(buf, n, L"WHPX");
    else if (lstrcmpiW(g_cfg.accel, L"tcg") == 0) wfmt(buf, n, L"TCG");
    else wfmt(buf, n, L"Auto");
}

static const wchar_t *StartLabel(void) { return g_hProc ? L"STOP" : L"START"; }

static void DrawBtn(HDC dc, int i)
{
    Btn *b = &g_btns[i];
    COLORREF fill = COL_CARD, border = COL_CARD_BRD, txt = COL_TXT;
    wchar_t vbuf[64];

    switch (b->kind) {
    case K_CLOSE:
        if (b->hover) { fill = RGB(58, 32, 32); border = fill; }
        else          { fill = COL_BG;          border = fill; }
        FillRRect(dc, b->x, b->y, b->w, b->h, 8, fill, border);
        { HPEN pen = CreatePen(PS_SOLID, 2, b->hover ? RGB(255, 190, 190) : COL_TXT_DIM);
          HPEN op = (HPEN)SelectObject(dc, pen);
          int cx = b->x + b->w / 2, cy = b->y + b->h / 2;
          MoveToEx(dc, cx - 7, cy - 7, NULL); LineTo(dc, cx + 7, cy + 7);
          MoveToEx(dc, cx + 7, cy - 7, NULL); LineTo(dc, cx - 7, cy + 7);
          SelectObject(dc, op); DeleteObject(pen); }
        return;

    case K_PRIMARY:
        if (g_hProc) {
            fill = b->down ? RGB(178, 55, 55) : b->hover ? RGB(220, 84, 84) : RGB(205, 68, 68);
            border = fill;
        } else {
            fill = b->down ? COL_ACCENT_DN : b->hover ? COL_ACCENT_HV : COL_ACCENT;
            border = fill;
        }
        txt = RGB(255, 255, 255);
        break;

    case K_DANGER:
        fill = b->hover ? RGB(46, 50, 60) : RGB(35, 38, 46);
        border = b->hover ? RGB(120, 62, 62) : COL_CARD_BRD;
        txt = b->hover ? RGB(255, 130, 130) : RGB(255, 107, 107);
        break;

    case K_STEPPER:
        fill = b->down ? RGB(58, 63, 76) : b->hover ? RGB(52, 57, 68) : COL_STEPPER;
        border = fill;
        FillRRect(dc, b->x, b->y, b->w, b->h, 8, fill, border);
        SelectObject(dc, g_fVal);
        SetTextColor(dc, COL_TXT);
        { RECT tr = { b->x, b->y, b->x + b->w, b->y + b->h };
          LPCWSTR glyph = (BTN_DEF[i].id == IDB_RAM_M || BTN_DEF[i].id == IDB_CPU_M)
                          ? L"\x2212" : L"+";
          DrawTextW(dc, glyph, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
        return;

    case K_CYCLE:
        fill = b->down ? RGB(58, 63, 76) : b->hover ? RGB(52, 57, 68) : COL_STEPPER;
        border = fill;
        break;

    case K_PILL:
        fill = b->hover ? RGB(40, 44, 53) : COL_CARD;
        border = b->hover ? RGB(64, 70, 84) : COL_CARD_BRD;
        txt = b->hover ? COL_TXT : COL_TXT_DIM;
        break;
    }

    FillRRect(dc, b->x, b->y, b->w, b->h, b->kind == K_PRIMARY ? 14 : (b->kind == K_CYCLE ? 8 : 10),
              fill, border);

    if (b->kind == K_PRIMARY) {
        RECT tr = { b->x, b->y, b->x + b->w, b->y + b->h };
        SelectObject(dc, g_fBig);
        SetTextColor(dc, txt);
        DrawTextW(dc, StartLabel(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (b->kind == K_DANGER) {
        RECT tr = { b->x, b->y, b->x + b->w, b->y + b->h };
        SelectObject(dc, g_fBtn);
        SetTextColor(dc, txt);
        DrawTextW(dc, L"Exit", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (b->kind == K_CYCLE) {
        RECT tr = { b->x, b->y, b->x + b->w, b->y + b->h };
        SelectObject(dc, g_fBtn);
        SetTextColor(dc, COL_TXT);
        if (BTN_DEF[i].id == IDB_RES) { ResDisplay(vbuf, 63); }
        else                          { AccelDisplay(vbuf, 63); }
        DrawTextW(dc, vbuf, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (b->kind == K_PILL) {
        RECT tr = { b->x, b->y, b->x + b->w, b->y + b->h };
        LPCWSTR label = (BTN_DEF[i].id == IDB_DATA) ? L"پوشه Data"
                      : (BTN_DEF[i].id == IDB_LOGS) ? L"لاگ‌ها"
                      : (BTN_DEF[i].id == IDB_DEBUG)
                              ? (g_cfg.debugMode ? L"دیباگ: روشن" : L"دیباگ: خاموش")
                                                     : L"راهنما";
        SelectObject(dc, g_fBtn);
        SetTextColor(dc, txt);
        DrawTextW(dc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_RTLREADING);
    }
}

static void DrawOptionRow(HDC dc, int rowY, LPCWSTR main, LPCWSTR hint)
{
    RECT r1 = { 40, rowY, 320, rowY + 22 };
    RECT r2 = { 40, rowY + 22, 320, rowY + 44 };
    SelectObject(dc, g_fLbl);
    SetTextColor(dc, COL_TXT);
    DrawTextW(dc, main, -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_RTLREADING);
    SelectObject(dc, g_fHint);
    SetTextColor(dc, COL_TXT_FAINT);
    DrawTextW(dc, hint, -1, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_RTLREADING);
}

static void DrawComponent(HDC dc, int x, int y, LPCWSTR label, BOOL ok)
{
    RECT r = { x + 16, y - 2, x + 210, y + 20 };
    DrawDot(dc, x + 5, y + 8, 9, ok ? COL_GREEN : RGB(110, 116, 130));
    SelectObject(dc, g_fHint);
    SetTextColor(dc, ok ? COL_TXT_DIM : RGB(150, 120, 120));
    DrawTextW(dc, label, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_RTLREADING);
}

static void OnPaint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc, tr;
    int i;
    int y;
    wchar_t vbuf[64];
    HDC mem;
    HBITMAP bmp, obmp;
    BOOL running = (g_hProc != NULL);

    GetClientRect(hwnd, &rc);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    obmp = (HBITMAP)SelectObject(mem, bmp);

    SetBkMode(mem, TRANSPARENT);
    { HBRUSH bgb = CreateSolidBrush(COL_BG);
      FillRect(mem, &rc, bgb);
      DeleteObject(bgb); }

    /* header accent + title */
    FillRRect(mem, 20, 18, 6, 30, 3, COL_ACCENT, COL_ACCENT);
    tr.left = 36; tr.top = 12; tr.right = 360; tr.bottom = 42;
    SelectObject(mem, g_fTitle);
    SetTextColor(mem, COL_TXT);
    DrawTextW(mem, APP_TITLE, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    tr.top = 42; tr.bottom = 62;
    SelectObject(mem, g_fHint);
    SetTextColor(mem, COL_TXT_DIM);
    DrawTextW(mem, L"اجرای واقعی Android روی ویندوز — بدون نصب، کاملاً پرتابل",
              -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_RTLREADING);

    /* status card */
    FillRRect(mem, 20, 72, 460, 78, 12, COL_CARD, COL_CARD_BRD);
    DrawDot(mem, 38, 92, 11,
            running ? COL_GREEN : (g_adbPhase == 99 ? COL_AMBER : RGB(92, 98, 112)));
    tr.left = 52; tr.top = 76; tr.right = 456; tr.bottom = 104;
    SelectObject(mem, g_fLbl);
    SetTextColor(mem, running ? COL_TXT : COL_TXT_DIM);
    DrawTextW(mem, g_tStatus, -1, &tr, DT_RIGHT | DT_RTLREADING | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    tr.left = 36; tr.top = 106; tr.right = 456; tr.bottom = 128;
    SelectObject(mem, g_fHint);
    SetTextColor(mem, COL_TXT_FAINT);
    DrawTextW(mem, g_tInfo[0] ? g_tInfo : L"Bliss OS 14 · Android 11 · QEMU runtime",
              -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    /* options header */
    tr.left = 24; tr.top = 244; tr.right = 200; tr.bottom = 264;
    SelectObject(mem, g_fHint);
    SetTextColor(mem, COL_TXT_FAINT);
    DrawTextW(mem, L"O P T I O N S", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    /* options card */
    FillRRect(mem, 20, 272, 460, 256, 12, COL_CARD, COL_CARD_BRD);
    DrawOptionRow(mem, 290, L"حافظه RAM",        L"رم اختصاصی به سیستم اندروید");
    DrawOptionRow(mem, 354, L"هسته CPU",         L"تعداد هسته‌های مجازی");
    DrawOptionRow(mem, 418, L"رزولوشن نمایش",    L"کمتر = پیش‌نمایش روان‌تر");
    DrawOptionRow(mem, 482, L"شتاب‌دهی",         L"WHPX سریع — در نبودش TCG (کند)");

    /* separators */
    for (y = 346; y <= 474; y += 64) {
        HPEN pen = CreatePen(PS_SOLID, 1, COL_SEP);
        HPEN op = (HPEN)SelectObject(mem, pen);
        MoveToEx(mem, 40, y, NULL); LineTo(mem, 460, y);
        SelectObject(mem, op); DeleteObject(pen);
    }

    /* value texts between steppers */
    SelectObject(mem, g_fVal);
    SetTextColor(mem, COL_TXT);
    wfmt(vbuf, 63, L"%d MB", g_cfg.ramMB);
    tr.left = 366; tr.top = 296; tr.right = 430; tr.bottom = 326;
    DrawTextW(mem, vbuf, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    wfmt(vbuf, 63, L"%d", g_cfg.cores);
    tr.top = 360; tr.bottom = 390;
    DrawTextW(mem, vbuf, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* buttons */
    for (i = 0; i < BTN_COUNT; i++) DrawBtn(mem, i);

    /* components card */
    FillRRect(mem, 20, 592, 460, 84, 12, COL_CARD, COL_CARD_BRD);
    DrawComponent(mem, 40, 614, L"QEMU Runtime",        FileExistsW_(g_qemuExe));
    DrawComponent(mem, 250, 614, L"Android (ISO)",      FileExistsW_(g_isoPath));
    DrawComponent(mem, 40, 650, L"دیسک اندروید",        FileExistsW_(g_diskPath));
    DrawComponent(mem, 250, 650, L"Alight Motion (APK)", FileExistsW_(g_apkPath));

    /* footer */
    tr.left = 20; tr.top = WIN_H - 34; tr.right = 240; tr.bottom = WIN_H - 14;
    SelectObject(mem, g_fHint);
    SetTextColor(mem, COL_TXT_FAINT);
    DrawTextW(mem, L"Alight Motion Portable · v0.3.4 · bundled runtime · debug mode built-in",
              -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    tr.left = 240; tr.right = 480;
    DrawTextW(mem, L"رندر گرافیکی روی CPU انجام می‌شود (GT 610)",
              -1, &tr, DT_RIGHT | DT_RTLREADING | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    DeleteObject((HBRUSH)SelectObject(mem, (HBRUSH)GetStockObject(NULL_BRUSH)));
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, obmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

/* ------------------------------------------------------------------ */
/*  Actions                                                            */
/* ------------------------------------------------------------------ */
static void OnStartClicked(void)
{
    if (g_hProc) { StopRuntime(); return; }

    /* Live runtime: every start boots the ISO with the same proven
     * configuration.  The data disk (qcow2) is created on first run and
     * auto-formatted by the patched initrd — no interactive installer. */
    if (!FileExistsW_(g_diskPath)) {
        int r = MessageBoxW(g_hWnd,
            L"اولین اجرا:\n"
            L"· دیسک داده اندروید ساخته می‌شود (چند ثانیه)\n"
            L"· اولین بوت با TCG حدود ۵ تا ۲۰ دقیقه طول می‌کشد\n"
            L"  (با Windows Hypervisor Platform چند برابر سریع‌تر)\n"
            L"· در این مدت پنل پاسخ‌گو می‌ماند — فریز یعنی مشکل، صبر یعنی پیشرفت\n"
            L"· پس از بوت، Alight Motion خودکار نصب و اجرا می‌شود\n\n"
            L"ادامه می‌دهید؟",
            L"اولین اجرا", MB_YESNO | MB_ICONINFORMATION);
        if (r != IDYES) return;
        if (!FileExistsW_(g_isoPath)) {
            MessageBoxW(g_hWnd, L"فایل ISO در Runtime\\Android پیدا نشد.",
                        L"ISO موجود نیست", MB_ICONWARNING | MB_OK);
            return;
        }
        if (!CreateAndroidDisk()) return;
    }

    StartRuntime(FALSE, FALSE);
}

static void OnBtn(int id)
{
    switch (id) {
    case IDB_START: OnStartClicked(); break;
    case IDB_EXIT:  SendMessageW(g_hWnd, WM_CLOSE, 0, 0); break;
    case IDB_RAM_M: g_cfg.ramMB -= 256; if (g_cfg.ramMB < 1024) g_cfg.ramMB = 1024; SaveOptions(); break;
    case IDB_RAM_P: g_cfg.ramMB += 256; if (g_cfg.ramMB > 4096) g_cfg.ramMB = 4096; SaveOptions(); break;
    case IDB_CPU_M: g_cfg.cores = 1; SaveOptions(); break;
    case IDB_CPU_P: g_cfg.cores = 2; SaveOptions(); break;
    case IDB_RES: {
        static const wchar_t *list[] = { L"1280x720", L"1024x576", L"960x540", L"800x450" };
        int n = 4, cur = 0, k;
        for (k = 0; k < n; k++) if (lstrcmpiW(g_cfg.resolution, list[k]) == 0) { cur = k; break; }
        wcsncpy(g_cfg.resolution, list[(cur + 1) % n], 31);
        g_cfg.resolution[31] = 0;
        SaveOptions();
        break;
    }
    case IDB_ACCEL: {
        static const wchar_t *list[] = { L"auto", L"whpx", L"tcg" };
        int n = 3, cur = 0, k;
        for (k = 0; k < n; k++) if (lstrcmpiW(g_cfg.accel, list[k]) == 0) { cur = k; break; }
        wcsncpy(g_cfg.accel, list[(cur + 1) % n], 15);
        g_cfg.accel[15] = 0;
        SaveOptions();
        break;
    }
    case IDB_DATA: {
        wchar_t p[MAX_PATH];
        wfmt(p, MAX_PATH, L"%ls\\Data", g_baseDir);
        OpenFolder(p);
        break;
    }
    case IDB_LOGS: OpenFolder(g_logDir); break;
    case IDB_HELP: ShellOpenFile(g_readmePath); break;
    case IDB_DEBUG:
        g_cfg.debugMode = g_cfg.debugMode ? 0 : 1;
        SaveOptions();
        LogW_(g_cfg.debugMode ? L"DebugMode -> 1 (serial console on)" : L"DebugMode -> 0");
        break;
    }
    InvalidateRect(g_hWnd, NULL, FALSE);
}

static int HitButton(POINT pt)
{
    int i;
    for (i = 0; i < BTN_COUNT; i++) {
        RECT br = { g_btns[i].x, g_btns[i].y, g_btns[i].x + g_btns[i].w, g_btns[i].y + g_btns[i].h };
        if (PtInRect(&br, pt)) return i;
    }
    return -1;
}

static void UpdateHover(POINT pt)
{
    int i, hit = HitButton(pt);
    for (i = 0; i < BTN_COUNT; i++) {
        BOOL inside = (i == hit);
        if (g_btns[i].hover != inside) {
            g_btns[i].hover = inside;
            InvalidateRect(g_hWnd, NULL, FALSE);
        }
    }
}

/* ------------------------------------------------------------------ */
/*  WndProc                                                            */
/* ------------------------------------------------------------------ */
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT cr;
        ScreenToClient(hwnd, &pt);
        GetClientRect(hwnd, &cr);
        if (PtInRect(&cr, pt) && pt.y < 66) {
            RECT cb = { g_btns[0].x, g_btns[0].y,
                        g_btns[0].x + g_btns[0].w, g_btns[0].y + g_btns[0].h };
            if (!PtInRect(&cb, pt)) return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        TRACKMOUSEEVENT tme;
        UpdateHover(pt);
        tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd; tme.dwHoverTime = 0;
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: {
        int i;
        for (i = 0; i < BTN_COUNT; i++)
            if (g_btns[i].hover) { g_btns[i].hover = FALSE; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit = HitButton(pt);
        if (hit >= 0) { g_btns[hit].down = TRUE; SetCapture(hwnd); InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit = HitButton(pt);
        int i;
        ReleaseCapture();
        for (i = 0; i < BTN_COUNT; i++) g_btns[i].down = FALSE;
        if (hit >= 0) OnBtn(BTN_DEF[hit].id);
        else InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_TIMER: {
        wchar_t line[160];
        if (g_hProc) {
            DWORD code = 0;
            if (GetExitCodeProcess(g_hProc, &code) && code != STILL_ACTIVE) {
                ULONGLONG life = GetTickCount64() - g_startTick;
                BOOL wasInstall = g_installMode;
                CloseHandle(g_hProc);
                g_hProc = NULL; g_pid = 0;
                wfmt(g_lastExit, 31, L"%lu", (unsigned long)code);
                wfmt(line, 159, L"QEMU exited, code=%lu, lifetime=%llu ms",
                     (unsigned long)code, (unsigned long long)life);
                LogW_(line);
                if (g_adbThread) {
                    WaitForSingleObject(g_adbThread, 1500);
                    CloseHandle(g_adbThread); g_adbThread = NULL;
                }
                InterlockedExchange(&g_adbPhase, 0);
                if (wasInstall && !g_autoFallback) {
                    g_installMode = FALSE;
                    LogW_(L"Install session ended");
                    SetStatus(L"پایان نصب — دوباره Start بزنید تا اندروید اجرا شود");
                    SetInfo(L"");
                } else if (g_autoFallback && life < 8000 && code != 0) {
                    g_autoFallback = FALSE;
                    LogW_(L"WHPX failed quickly -> retrying with TCG");
                    if (StartRuntime(wasInstall, TRUE))
                        SetStatus(L"WHPX در دسترس نبود — اجرا با TCG (کند). بخش عیب‌یابی README را ببینید.");
                } else {
                    if (code != 0) ShowQemuErrorTail(code);
                    SetStatus(L"متوقف (کد خروج %ls) — برای اجرای دوباره Start بزنید", g_lastExit);
                    SetInfo(L"");
                }
            } else {
                SampleRuntime();
            }
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_APP_ADB:
        InterlockedExchange(&g_adbPhase, (LONG)wp);
        SetStatus(L"%ls", AdbPhaseText((LONG)wp));
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        OnPaint(hwnd);
        return 0;
    case WM_CLOSE:
        if (g_hProc) {
            if (MessageBoxW(hwnd,
                    L"Android در حال اجراست. متوقف و پنل بسته شود؟",
                    L"تأیید خروج", MB_YESNO | MB_ICONQUESTION) == IDNO)
                return 0;
            StopRuntime();
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_hProc) StopRuntime();
        KillTimer(hwnd, TIMER_ID);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------ */
/*  Entry                                                              */
/* ------------------------------------------------------------------ */
static void MakeFonts(void)
{
    g_fTitle = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fSub   = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fBig   = CreateFontW(-17, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fBtn   = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fLbl   = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fHint  = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fSmall = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fVal   = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

/* v0.3.4: last-resort crash guard.  If anything inside the panel ever
 * raises an unhandled exception, write Logs\crash.log AND show a visible
 * error window.  The panel must never vanish silently again. */
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep)
{
    wchar_t path[MAX_PATH];
    wchar_t msg[700];
    FILE *f;

    if (ep && ep->ExceptionRecord) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        wfmt(path, MAX_PATH, L"%ls\\crash.log", g_logDir);
        f = _wfopen(path, L"a, ccs=UTF-8");
        if (f) {
            fwprintf(f, L"[%02d:%02d:%02d] exception code=0x%08X addr=%p\n",
                     st.wHour, st.wMinute, st.wSecond,
                     (unsigned)ep->ExceptionRecord->ExceptionCode,
                     ep->ExceptionRecord->ExceptionAddress);
            fclose(f);
        }
        wfmt(msg, 699,
             L"خطای داخلی در پنل (کد 0x%08X).\n\n"
             L"برنامه بسته می‌شود، اما این بار نه بی‌صدا و نه بدون اثر:\n"
             L"فایل Logs\\crash.log نوشته شد — آن را همراه گزارش بفرست "
             L"تا دقیق تعمیر شود.",
             (unsigned)ep->ExceptionRecord->ExceptionCode);
        MessageBoxW(NULL, msg, L"خطای بحرانی", MB_ICONERROR | MB_OK | MB_TOPMOST);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int show)
{
    WNDCLASSEXW wc;
    MSG msg;
    wchar_t exePath[MAX_PATH];
    wchar_t *slash;
    int cx, cy;
    HANDLE mutex;
    HMODULE dwm;
    static const int DWMWA_WINDOW_CORNER_PREFERENCE_ = 33;
    int pref = 2; /* DWMWCP_ROUND */

    (void)hPrev; (void)cmdLine; (void)show;

    mutex = CreateMutexW(NULL, TRUE, L"AlightMotionPortable_v2_Instance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND prev = FindWindowW(L"AlightMotionPortableWnd2", NULL);
        if (prev) {
            if (IsIconic(prev)) ShowWindow(prev, SW_RESTORE);
            SetForegroundWindow(prev);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    g_hInst = hInst;
    SetProcessDPIAware();

    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    slash = wcsrchr(exePath, L'\\');
    if (slash) *slash = 0;
    wcsncpy(g_baseDir, exePath, MAX_PATH - 1); g_baseDir[MAX_PATH - 1] = 0;

    wfmt(g_logDir, MAX_PATH, L"%ls\\Logs", g_baseDir);
    wfmt(g_dataDir, MAX_PATH, L"%ls\\Data", g_baseDir);
    wfmt(g_iniPath, MAX_PATH, L"%ls\\Config\\settings.ini", g_baseDir);
    EnsureDir(g_logDir);
    EnsureDir(g_dataDir);

    SetUnhandledExceptionFilter(CrashFilter);

    ReadConfig();

    { SYSTEM_INFO si; GetSystemInfo(&si); g_hostCores = (int)si.dwNumberOfProcessors; if (g_hostCores < 1) g_hostCores = 1; }

    PdhInit();
    MakeFonts();

    { int i;
      for (i = 0; i < BTN_COUNT; i++) {
          g_btns[i].kind = BTN_DEF[i].kind;
          g_btns[i].x = BTN_DEF[i].x; g_btns[i].y = BTN_DEF[i].y;
          g_btns[i].w = BTN_DEF[i].w; g_btns[i].h = BTN_DEF[i].h;
          g_btns[i].hover = FALSE; g_btns[i].down = FALSE;
      } }

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"AlightMotionPortableWnd2";
    if (!RegisterClassExW(&wc)) return 1;

    cx = (GetSystemMetrics(SM_CXSCREEN) - WIN_W) / 2;
    cy = (GetSystemMetrics(SM_CYSCREEN) - WIN_H) / 2;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;

    g_hWnd = CreateWindowExW(WS_EX_APPWINDOW, L"AlightMotionPortableWnd2", APP_TITLE,
                             WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                             cx, cy, WIN_W, WIN_H,
                             NULL, NULL, hInst, NULL);
    if (!g_hWnd) return 2;

    /* rounded corners on Win11; harmless no-op on Win10 */
    dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm) {
        typedef HRESULT (WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);
        DwmSetAttrFn fn = (DwmSetAttrFn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        if (fn) fn(g_hWnd, (DWORD)DWMWA_WINDOW_CORNER_PREFERENCE_, (LPCVOID)&pref, sizeof(pref));
    }

    SetTimer(g_hWnd, TIMER_ID, TIMER_MS, NULL);
    SetInfo(L"Android-x86 9 · Houdini ARM bridge · accel: %ls", g_cfg.accel);
    ShowWindow(g_hWnd, SW_SHOW);
    UpdateWindow(g_hWnd);

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (mutex) ReleaseMutex(mutex);
    return (int)msg.wParam;
}
