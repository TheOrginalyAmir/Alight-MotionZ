/*
 *  Alight Motion Portable  —  Native Win32 Launcher  v0.6.1
 *  --------------------------------------------------------
 *  Dependency-free launcher for the bundled QEMU + Android runtime.
 *  No .NET, no frameworks, no admin rights required.
 *
 *  v0.6.1 (hotfix):
 *      - FIXED: splash crash 0xC0000005 (checkpoint=splash).
 *        ExtCreatePen(PS_GEOMETRIC...) was called with a NULL LOGBRUSH;
 *        geometric pens require a valid LOGBRUSH and gdi32 dereferences
 *        it -> access violation the moment the swirl animation started.
 *        Same code path ran on the Launch button spinner, so the old
 *        "click Launch -> app closes" crash is fixed as well.
 *      - Crash log now resolves the faulting module + offset
 *        (e.g. gdi32.dll+0x4352) for one-line remote diagnosis.
 *
 *  v0.6.0 (full rebuild on the proven v0.4.x runtime layer):
 *      - WHPX ONLY. There is no TCG path anywhere; if WHPX is not
 *        available the user gets a clear Persian guide, no silent
 *        slow fallback.
 *      - Anti-freeze boot flags for the WHPX silent-hang bug
 *        (periodic LAPIC timer, no deep C-states), serial log always
 *        captured to Logs\Guest-Serial.log, max guest verbosity.
 *      - Animated splash: the brand swirl draws itself, then the
 *        launcher fades in. 16 ms timer only while the splash lives.
 *      - Animated main UI with dirty-rect invalidation only:
 *        pulsing launch button, start spinner, page transitions,
 *        pulsing status dot. The animation timer stops itself when
 *        nothing is animating -> zero idle CPU cost.
 *      - Modular resources: background from Assets\, Persian font
 *        (Vazirmatn) from App\fonts\, guide from Help.html.
 *      - Real application icon embedded as a Win32 resource.
 *      - Crash guard: any unhandled exception is appended to
 *        Logs\crash.log together with the last checkpoint.
 *
 *  Build (llvm-mingw / MinGW-w64):
 *      x86_64-w64-mingw32-windres icon.rc -O coff -o icon.o
 *      x86_64-w64-mingw32-clang -std=gnu11 -O2 -municode -mwindows -static \
 *          launcher.c icon.o -o AlightMotionPortable.exe \
 *          -lgdi32 -lmsimg32 -luser32 -lshell32 -lpsapi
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <wchar.h>
#include <math.h>

/* ------------------------------------------------------------------ */
/*  Constants                                                          */
/* ------------------------------------------------------------------ */
#define APP_TITLE      L"Alight Motion Portable"
#define APP_VERSION    L"v0.6.1"
#define WIN_W          1600
#define WIN_H          900

#define TIMER_ID         1        /* 1 s status / exit watcher            */
#define TIMER_MS         1000
#define ANIM_TIMER_ID    2        /* 30 ms animation driver               */
#define ANIM_TIMER_MS    30
#define SPLASH_TIMER_ID  100      /* 16 ms splash driver (own window)     */
#define SPLASH_TIMER_MS  16

#define PAGE_ANIM_MS     220      /* page transition duration             */

#define WM_APP_ADB       (WM_APP + 2)

#define IDB_CLOSE      1
#define IDB_START      2
#define IDB_MINIMIZE   3
#define IDB_MAXIMIZE   4
#define IDB_RAM_M      5
#define IDB_RAM_P      6
#define IDB_CPU_M      7
#define IDB_CPU_P      8
#define IDB_RES        9
#define IDB_DATA       10
#define IDB_LOGS       11
#define IDB_HELP       12
#define IDB_DEBUG      13
#define IDB_REFRESH    14
#define IDB_RESTART    15

enum { K_CLOSE, K_PRIMARY, K_STEPPER, K_CYCLE, K_PILL };
enum { PAGE_HOME, PAGE_CONSOLE, PAGE_SETTINGS, PAGE_ABOUT };

/* Deep navy + cyan / violet palette (matches the approved artwork) */
#define COL_BG        RGB(5, 9, 24)
#define COL_SURFACE   RGB(8, 15, 34)
#define COL_SIDEBAR   RGB(7, 13, 30)
#define COL_CARD      RGB(11, 20, 42)
#define COL_CARD2     RGB(13, 24, 49)
#define COL_CARD_BRD  RGB(31, 57, 91)
#define COL_SEP       RGB(24, 43, 69)
#define COL_TXT       RGB(239, 244, 255)
#define COL_TXT_DIM   RGB(164, 180, 211)
#define COL_TXT_FAINT RGB(108, 128, 164)
#define COL_ACCENT    RGB(0, 224, 208)
#define COL_ACCENT_HV RGB(68, 245, 227)
#define COL_ACCENT_DN RGB(0, 176, 171)
#define COL_PURPLE    RGB(145, 62, 255)
#define COL_GREEN     RGB(31, 226, 151)
#define COL_AMBER     RGB(246, 184, 76)
#define COL_RED       RGB(255, 91, 112)
#define COL_STEPPER   RGB(17, 31, 56)

/* Virtual 1600x900 layout (the approved reference design). */
static const struct { int id, kind, x, y, w, h; } BTN_DEF[] = {
    { IDB_CLOSE,    K_CLOSE,   1546,  14,  38, 38 },
    { IDB_MAXIMIZE, K_CLOSE,   1498,  14,  38, 38 },
    { IDB_MINIMIZE, K_CLOSE,   1450,  14,  38, 38 },
    { IDB_START,    K_PRIMARY,  590, 426, 420, 66 },
    { IDB_RAM_M,    K_STEPPER,  622, 280,  38, 38 },
    { IDB_RAM_P,    K_STEPPER,  668, 280,  38, 38 },
    { IDB_CPU_M,    K_STEPPER, 1242, 280,  38, 38 },
    { IDB_CPU_P,    K_STEPPER, 1288, 280,  38, 38 },
    { IDB_RES,      K_CYCLE,    565, 520, 190,  44 },
    { IDB_DATA,     K_PILL,     190, 672, 190,  46 },
    { IDB_LOGS,     K_PILL,     400, 672, 190,  46 },
    { IDB_HELP,     K_PILL,     610, 672, 190,  46 },
    { IDB_DEBUG,    K_PILL,    1245, 672, 250,  46 },
    { IDB_REFRESH,  K_PILL,    1372, 105, 150,  42 },
    { IDB_RESTART,  K_PILL,    1178, 105, 180,  42 },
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
    wchar_t  resolution[32];   /* 1280x720 */
    wchar_t  machine[32];      /* pc */
    wchar_t  extraArgs[512];
    wchar_t  isoFile[160];     /* file name inside Runtime\Android */
    wchar_t  apkFile[160];     /* relative to base dir */
    wchar_t  kernelFile[96];   /* file name inside Runtime\Android */
    wchar_t  initrdFile[96];   /* file name inside Runtime\Android */
    int      debugMode;        /* 0 | 1  guest_errors + verbose logging */
} Config;

/* ------------------------------------------------------------------ */
/*  Globals                                                            */
/* ------------------------------------------------------------------ */
static HINSTANCE g_hInst;
static HWND      g_hWnd;
static HFONT     g_fTitle, g_fBig, g_fBtn, g_fLbl, g_fHint, g_fVal;
static HFONT     g_fHero, g_fPage, g_fMono, g_fPersian, g_fSplashT, g_fSplashS;
static int       g_page = PAGE_HOME;
static int       g_hoverNav = -1;
static wchar_t   g_consoleText[10000] = L"No logs yet. Launch Android to see runtime output here.";
static ULONGLONG g_lastConsoleRefresh = 0;
static HDC       g_backDC = NULL;
static HBITMAP   g_backBmp = NULL;
static HBITMAP   g_backOldBmp = NULL;
static int       g_backW = 0, g_backH = 0;
static HDC       g_bgDC = NULL;
static HBITMAP   g_bgBitmap = NULL;
static HBITMAP   g_bgOldBitmap = NULL;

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
static wchar_t g_helpPath[MAX_PATH] = L"";

static Config g_cfg;
static int    g_hostCores = 2;

static HANDLE       g_hProc   = NULL;
static DWORD        g_pid     = 0;
static ULONGLONG    g_startTick = 0;
static BOOL         g_installMode  = FALSE;
static wchar_t      g_lastExit[32]   = L"";

/* adb worker */
static volatile LONG g_adbPhase = 0;  /* 1 conn 2 boot 3 check 4 install 5 launch 6 done 99 fail */
static HANDLE        g_adbThread = NULL;

/* metrics (lightweight CPU/RAM only) */
static ULONGLONG g_lastK = 0, g_lastU = 0, g_lastTick = 0;
static double    g_cpuPct = 0.0;
static SIZE_T    g_ramBytes = 0, g_ramPeak = 0;

/* status text (Persian, drawn RTL) */
static wchar_t g_tStatus[240] = L"متوقف — برای شروع، Launch را بزنید";
static wchar_t g_tInfo[160]   = L"";

/* boot progress / stall tracking (Logs\Guest-Serial.log is always captured) */
static LONGLONG     g_serialSize = 0;
static ULONGLONG    g_serialLastChange = 0;
static wchar_t      g_lastSerialLine[220] = L"";
static int          g_bootStage = 0;
static BOOL         g_stallWarned = FALSE;
static int          g_idlePoll = 0;

/* animation state */
static ULONGLONG    g_pageAnimStart = 0;   /* page transition, 0 = idle   */

/* splash */
static HWND         g_hSplash = NULL;
static ULONGLONG    g_splashStart = 0;
static BOOL         g_splashDone = FALSE;
static HDC          g_splashBG = NULL;
static HBITMAP      g_splashBGBmp = NULL;
static HBITMAP      g_splashBGOld = NULL;

/* crash guard */
static wchar_t      g_checkpoint[128] = L"init";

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

static void SetCheckpoint(const wchar_t *cp)
{
    wcsncpy(g_checkpoint, cp, 127);
    g_checkpoint[127] = 0;
}

/* Last-resort crash guard: append exception info to Logs\crash.log.
 * The faulting module + offset is resolved too (e.g. gdi32.dll+0x1234)
 * so a remote diagnosis only needs one log line.                     */
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep)
{
    wchar_t path[MAX_PATH], mod[MAX_PATH], modName[96];
    void   *addr  = NULL;
    HMODULE modh  = NULL;
    FILE   *f;
    if (!g_logDir[0]) return EXCEPTION_CONTINUE_SEARCH;
    if (ep && ep->ExceptionRecord) addr = ep->ExceptionRecord->ExceptionAddress;
    modName[0] = 0;
    if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCWSTR)addr, &modh) && modh) {
        wchar_t *sl;
        GetModuleFileNameW(modh, mod, MAX_PATH);
        sl = wcsrchr(mod, L'\\');
        wcsncpy(modName, sl ? sl + 1 : mod, 95);
        modName[95] = 0;
    }
    wfmt(path, MAX_PATH, L"%ls\\crash.log", g_logDir);
    f = _wfopen(path, L"a");
    if (f) {
        if (modName[0] && addr && modh)
            fwprintf(f, L"[pid %lu] CRASH code=0x%08lx addr=%p %ls+0x%lx checkpoint=%ls\n",
                     (unsigned long)GetCurrentProcessId(),
                     ep && ep->ExceptionRecord ? (unsigned long)ep->ExceptionRecord->ExceptionCode : 0,
                     addr, modName,
                     (unsigned long)((ULONG_PTR)addr - (ULONG_PTR)modh),
                     g_checkpoint);
        else
            fwprintf(f, L"[pid %lu] CRASH code=0x%08lx addr=%p checkpoint=%ls\n",
                     (unsigned long)GetCurrentProcessId(),
                     ep && ep->ExceptionRecord ? (unsigned long)ep->ExceptionRecord->ExceptionCode : 0,
                     addr, g_checkpoint);
        fclose(f);
    }
    return EXCEPTION_CONTINUE_SEARCH;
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
    if (wcscmp(g_tStatus, buf) != 0) {
        wcsncpy(g_tStatus, buf, 239);
        g_tStatus[239] = 0;
        if (g_hWnd) InvalidateRect(g_hWnd, NULL, FALSE);
    }
}

static void SetInfo(const wchar_t *fmt, ...)
{
    va_list ap;
    wchar_t buf[160];
    va_start(ap, fmt);
    _vsnwprintf(buf, 159, fmt, ap);
    va_end(ap);
    buf[159] = 0;
    if (wcscmp(g_tInfo, buf) != 0) {
        wcsncpy(g_tInfo, buf, 159);
        g_tInfo[159] = 0;
        if (g_hWnd) InvalidateRect(g_hWnd, NULL, FALSE);
    }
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
                        {
                            DWORD n2 = avail;
                            if (n2 > outCap - 1 - total) n2 = outCap - 1 - total;
                            if (n2 == 0) break;
                            if (!ReadFile(rd, out + total, n2, &got, NULL) || !got) break;
                            total += got; out[total] = 0;
                        }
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
    GetPrivateProfileStringW(L"runtime", L"Resolution", L"1280x720", buf, 31, g_iniPath);
    wcsncpy(g_cfg.resolution, buf, 31); g_cfg.resolution[31] = 0;
    GetPrivateProfileStringW(L"runtime", L"Machine", L"pc", buf, 31, g_iniPath);
    wcsncpy(g_cfg.machine, buf, 31); g_cfg.machine[31] = 0;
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
    g_idlePoll = (int)GetPrivateProfileIntW(L"runtime", L"IdlePoll", 0, g_iniPath);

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
    wfmt(g_kernelPath,  MAX_PATH, L"%ls\\Runtime\\Android\\%ls", g_baseDir,
         g_cfg.kernelFile[0] ? g_cfg.kernelFile : L"kernel");
    wfmt(g_initrdPath,  MAX_PATH, L"%ls\\Runtime\\Android\\%ls", g_baseDir,
         g_cfg.initrdFile[0] ? g_cfg.initrdFile : L"initrd.img");
}

static void ResolveHelpPath(void)
{
    wfmt(g_helpPath, MAX_PATH, L"%ls\\Help.html", g_baseDir);
    if (FileExistsW_(g_helpPath)) return;
    wfmt(g_helpPath, MAX_PATH, L"%ls\\Help.txt", g_baseDir);
    if (FileExistsW_(g_helpPath)) return;
    wfmt(g_helpPath, MAX_PATH, L"%ls\\README.md", g_baseDir);
    if (FileExistsW_(g_helpPath)) return;
    g_helpPath[0] = 0;
}

static void SaveOptions(void)
{
    wchar_t v[32];
    wfmt(v, 31, L"%d", g_cfg.ramMB);
    WritePrivateProfileStringW(L"runtime", L"RamMB", v, g_iniPath);
    wfmt(v, 31, L"%d", g_cfg.cores);
    WritePrivateProfileStringW(L"runtime", L"CPUCores", v, g_iniPath);
    WritePrivateProfileStringW(L"runtime", L"Resolution", g_cfg.resolution, g_iniPath);
    WritePrivateProfileStringW(L"runtime", L"Accel", L"whpx", g_iniPath);   /* WHPX only */
    WritePrivateProfileStringW(L"runtime", L"DebugMode", g_cfg.debugMode ? L"1" : L"0", g_iniPath);
}

/* ------------------------------------------------------------------ */
/*  Runtime boot (WHPX only)                                           */
/* ------------------------------------------------------------------ */
DWORD WINAPI AdbWorker(LPVOID param);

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

static void BuildCommand(wchar_t *cmd, size_t cmdLen)
{
    int xres, yres;
    wchar_t base[3072];
    wchar_t vga[64];
    wchar_t append[512];
    wchar_t bootPart[900];
    wchar_t dbgPart[MAX_PATH + 96];

    /* Proven live-boot configuration (android-x86 9 + Houdini):
     *  - direct kernel boot with the patched initrd (no y/n prompt)
     *  - DATA=/dev/block/vda -> the qcow2 data disk (first virtio drive),
     *    auto-formatted as ext4 on first boot, persistent afterwards
     *  - ISO attached as a second read-only virtio disk = system source
     *  - HWACCEL=0 -> SwiftShader CPU rendering (GT 610 has no Vulkan)
     *  - WHPX ONLY: no TCG fallback exists in v0.6.0                    */
    ParseResolution(&xres, &yres);
    if (g_cfg.resolution[0] == 0 || lstrcmpiW(g_cfg.resolution, L"auto") == 0)
        wcsncpy(vga, L"-vga std", 63);
    else
        wfmt(vga, 63, L"-device VGA,edid=on,xres=%d,yres=%d", xres, yres);

    /* Anti-freeze set for the WHPX silent hang after "ueventd":
     *  - loglevel=7 + both consoles: full guest log, always
     *  - androidboot.loglevel=7: maximum init verbosity
     *  - nohz=off highres=off: LAPIC timer in simple periodic mode,
     *    the most robust timer mode under WHPX
     *  - processor.max_cstate=1 intel_idle.max_cstate=0: stay in C1
     *  - IdlePoll=1 in settings.ini appends idle=poll as a last resort */
    wfmt(append, 511,
         L"root=/dev/ram0 console=ttyS0,115200 console=tty0 loglevel=7 "
         L"SRC= DATA=/dev/block/vda androidboot.selinux=permissive "
         L"androidboot.loglevel=7 HWACCEL=0 "
         L"nohz=off highres=off processor.max_cstate=1 intel_idle.max_cstate=0%s",
         g_idlePoll ? L" idle=poll" : L"");

    if (FileExistsW_(g_kernelPath) && FileExistsW_(g_initrdPath) && g_isoPath[0]) {
        wfmt(bootPart, 899,
             L"-kernel \"%ls\" -initrd \"%ls\" -append \"%ls\" "
             L"-drive file=\"%ls\",format=raw,if=virtio,media=disk,readonly=on ",
             g_kernelPath, g_initrdPath, append, g_isoPath);
    } else {
        /* fallback: plain ISO boot through GRUB (still live, still works) */
        wfmt(bootPart, 899, L"-cdrom \"%ls\" -boot d ", g_isoPath);
    }

    /* serial capture ALWAYS on: boot progress + stall detection need it */
    if (g_cfg.debugMode)
        wfmt(dbgPart, MAX_PATH + 95,
             L"-no-reboot -d guest_errors -serial file:\"%ls\\Guest-Serial.log\" ",
             g_logDir);
    else
        wfmt(dbgPart, MAX_PATH + 95,
             L"-no-reboot -serial file:\"%ls\\Guest-Serial.log\" ",
             g_logDir);

    wfmt(base, 3071,
         L"\"%ls\" -name \"Alight Motion Portable - Android\" "
         L"-machine %ls -m %d -smp %d,sockets=1 -accel whpx "
         L"-L \"%ls\\share\" "
         L"%ls "
         L"%ls "
         L"-device qemu-xhci -device usb-tablet "
         L"-device intel-hda -device hda-duplex "
         L"-netdev user,id=net0,hostfwd=tcp:127.0.0.1:%d-:5555 "
         L"-device virtio-net-pci,netdev=net0 "
         L"-drive file=\"%ls\",if=virtio,format=qcow2,discard=unmap "
         L"%ls-rtc base=localtime",
         g_qemuExe,
         g_cfg.machine,
         g_cfg.ramMB,
         g_cfg.cores,
         g_baseDir,   /* -L: QEMU data files (BIOS/VGABIOS)          */
         bootPart,    /* -kernel/-initrd/-append/ISO (or -cdrom)     */
         vga,         /* -vga std / -device VGA,xres=...,yres=...    */
         g_cfg.adbPort,
         g_diskPath,
         dbgPart);

    wfmt(cmd, cmdLen, L"%ls %ls", base, g_cfg.extraArgs);
}

static BOOL StartRuntime(BOOL install)
{
    wchar_t cmd[3072];
    wchar_t logPath[MAX_PATH];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa;
    HANDLE hOut, hIn;

    SetCheckpoint(L"start:begin");
    if (!FileExistsW_(g_qemuExe)) {
        MessageBoxW(g_hWnd,
            L"فایل Runtime\\QEMU\\qemu-system-x86_64.exe پیدا نشد.\n\n"
            L"بستهٔ کامل (ZIP) را بدون حذف فایل‌ها باز کنید.",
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
        MessageBoxW(g_hWnd, L"Runtime هم‌اکنون در حال اجراست.", L"توجه",
                    MB_OK | MB_ICONINFORMATION);
        return FALSE;
    }

    EnsureDir(g_logDir);
    SetCheckpoint(L"start:cmd-build");
    BuildCommand(cmd, 3071);
    {
        wchar_t dbgLine[64];
        wfmt(dbgLine, 63, L"DebugMode=%d", g_cfg.debugMode);
        LogW_(dbgLine);
    }

    SetCheckpoint(L"start:spawn");
    ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));
    wfmt(logPath, MAX_PATH, L"%ls\\qemu-console.log", g_logDir);
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = NULL; sa.bInheritHandle = TRUE;
    hOut = CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ, &sa,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    hIn  = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       &sa, OPEN_EXISTING, 0, NULL);
    if (hOut != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = hOut; si.hStdError = hOut;
        si.hStdInput = (hIn != INVALID_HANDLE_VALUE) ? hIn : NULL;
    }

    SetStatus(L"در حال اجرای QEMU (WHPX) ...");
    if (!CreateProcessW(g_qemuExe, cmd, NULL, NULL, TRUE, 0, NULL, g_baseDir, &si, &pi)) {
        wchar_t msg[600];
        wfmt(msg, 600, L"اجرای QEMU ناموفق بود.\nکد خطا: %lu", GetLastError());
        MessageBoxW(g_hWnd, msg, L"خطا", MB_ICONERROR | MB_OK);
        LogW_(msg);
        if (hOut != INVALID_HANDLE_VALUE) CloseHandle(hOut);
        if (hIn  != INVALID_HANDLE_VALUE) CloseHandle(hIn);
        SetCheckpoint(L"start:spawn-failed");
        return FALSE;
    }
    if (hOut != INVALID_HANDLE_VALUE) CloseHandle(hOut);
    if (hIn  != INVALID_HANDLE_VALUE) CloseHandle(hIn);
    CloseHandle(pi.hThread);

    g_hProc       = pi.hProcess;
    g_pid         = pi.dwProcessId;
    g_startTick   = GetTickCount64();
    g_lastK = g_lastU = g_lastTick = 0;
    g_cpuPct = 0; g_ramBytes = g_ramPeak = 0;
    g_installMode  = install;

    /* reset boot-progress tracking for this run */
    g_serialSize = 0;
    g_serialLastChange = GetTickCount64();
    g_stallWarned = FALSE;
    g_bootStage = 0;
    g_lastSerialLine[0] = 0;

    if (install) {
        SetStatus(L"نصب خودکار اندروید شروع شد — ۱۵ تا ۴۰ دقیقه صبر کنید");
        SetInfo(L"WHPX · PID %lu", (unsigned long)g_pid);
        LogW_(L"Install-mode start");
    } else {
        SetStatus(L"Android در حال بوت است — چند دقیقه صبر کنید ...");
        SetInfo(L"WHPX · PID %lu", (unsigned long)g_pid);
        LogW_(L"Start (WHPX)");
    }
    if (g_adbThread) { CloseHandle(g_adbThread); g_adbThread = NULL; }
    InterlockedExchange(&g_adbPhase, 1);
    g_adbThread = CreateThread(NULL, 0, AdbWorker, NULL, 0, NULL);
    LogW_(cmd);
    SetCheckpoint(L"start:done");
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
    g_cpuPct = 0; g_ramBytes = 0;

    if (g_adbThread) {
        WaitForSingleObject(g_adbThread, 1500);
        CloseHandle(g_adbThread);
        g_adbThread = NULL;
    }
    if (FileExistsW_(g_adbExe)) {
        RunCaptureTimeout(g_adbExe, L"kill-server", out, sizeof(out), 5000, NULL);
    }
    LogW_(L"Stop");
    SetStatus(L"متوقف — برای شروع، Launch را بزنید");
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
    case 99: return L"اتصال adb ناموفق بود — Runtime هنوز بوت نشده؟";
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

    /* adb connect loop — patient on slow first boots */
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

    /* wait for boot completion (up to ~12 min) */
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
    AdbShellOk(L"pm path com.alightcreative.motion", out, sizeof(out), 20000);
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
    wfmt(args, 511,
         L"-s 127.0.0.1:%d shell monkey -p com.alightcreative.motion -c android.intent.category.LAUNCHER 1",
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
/*  Sampling (CPU + RAM of the QEMU process)                           */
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

    up = (GetTickCount64() - g_startTick) / 1000;
    if (!g_stallWarned) {
        if (g_adbPhase >= 3 && g_adbPhase < 90)
            SetStatus(L"%ls", AdbPhaseText(g_adbPhase));
        else if (g_installMode)
            SetStatus(L"نصب خودکار اندروید در جریان است — تا پایان صبر کنید");
        else if (g_adbPhase > 0)
            SetStatus(L"%ls", AdbPhaseText(g_adbPhase));
        else
            SetStatus(L"Android در حال اجراست — پنجرهٔ QEMU باز است");
    }

    SetInfo(L"WHPX · %ls · CPU %.0f%% · RAM %lu MB · %02d:%02d",
            g_cfg.resolution,
            g_cpuPct, (unsigned long)(g_ramBytes / 1048576),
            (int)((up / 60) % 100), (int)(up % 60));
}

/* ------------------------------------------------------------------ */
/*  Boot progress + stall detection (serial log)                       */
/* ------------------------------------------------------------------ */
/* Open a log file inside Logs\ for tailing; returns INVALID_HANDLE_VALUE
 * when the file does not exist or is still empty. */
static HANDLE OpenTailFile(LPCWSTR name, LARGE_INTEGER *size)
{
    wchar_t path[MAX_PATH];
    HANDLE h;
    wfmt(path, MAX_PATH, L"%ls\\%ls", g_logDir, name);
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    if (!GetFileSizeEx(h, size) || size->QuadPart <= 0) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

static void RefreshConsoleText(void)
{
    HANDLE h;
    LARGE_INTEGER size, pos;
    DWORD toRead = 0, got = 0;
    char raw[12000];
    int chars;

    /* serial log first: it carries the guest boot log (always captured) */
    h = OpenTailFile(L"Guest-Serial.log", &size);
    if (h == INVALID_HANDLE_VALUE) h = OpenTailFile(L"qemu-console.log", &size);
    if (h == INVALID_HANDLE_VALUE) h = OpenTailFile(L"launcher.log", &size);
    if (h == INVALID_HANDLE_VALUE) {
        wcsncpy(g_consoleText, L"No log output yet. Launch Android to see runtime activity here.", 9999);
        g_consoleText[9999] = 0;
        g_lastConsoleRefresh = GetTickCount64();
        return;
    }
    toRead = (DWORD)(size.QuadPart > (LONGLONG)(sizeof(raw) - 1) ? sizeof(raw) - 1 : size.QuadPart);
    pos.QuadPart = size.QuadPart - toRead;
    SetFilePointerEx(h, pos, NULL, FILE_BEGIN);
    if (!ReadFile(h, raw, toRead, &got, NULL)) got = 0;
    CloseHandle(h);
    raw[got] = 0;
    chars = MultiByteToWideChar(CP_UTF8, 0, raw, (int)got, g_consoleText, 9998);
    if (chars <= 0) chars = MultiByteToWideChar(CP_ACP, 0, raw, (int)got, g_consoleText, 9998);
    if (chars <= 0) {
        wcsncpy(g_consoleText, L"Unable to decode the current log file.", 9999);
        g_consoleText[9999] = 0;
    } else {
        g_consoleText[chars] = 0;
    }
    g_lastConsoleRefresh = GetTickCount64();
}

/* Watch Logs\Guest-Serial.log while the guest runs:
 *  - remember the newest serial line for the Console page
 *  - detect the classic silent freeze (no serial growth for >240 s)  */
static void TrackBootProgress(void)
{
    static const struct { const wchar_t *key; int stage; } STAGES[] = {
        { L"Run /init as init process",  1 },
        { L"init first stage started",   2 },
        { L"init second stage started",  3 },
        { L"ueventd started",            4 },
        { L"starting service",           5 },
        { L"Boot completed",             6 },
    };
    wchar_t path[MAX_PATH];
    HANDLE h;
    LARGE_INTEGER size, pos;
    DWORD toRead = 0, got = 0;
    char raw[3000];
    wchar_t decoded[3000];
    int chars, i;
    ULONGLONG now, idleMs;

    if (!g_hProc) { g_serialSize = 0; return; }
    wfmt(path, MAX_PATH, L"%ls\\Guest-Serial.log", g_logDir);
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    if (!GetFileSizeEx(h, &size)) { CloseHandle(h); return; }
    now = GetTickCount64();
    if (size.QuadPart != g_serialSize) {
        g_serialSize = size.QuadPart;
        g_serialLastChange = now;
        g_stallWarned = FALSE;
        if (size.QuadPart > 0) {
            toRead = (DWORD)(size.QuadPart > (LONGLONG)(sizeof(raw) - 1)
                             ? sizeof(raw) - 1 : size.QuadPart);
            pos.QuadPart = size.QuadPart - toRead;
            SetFilePointerEx(h, pos, NULL, FILE_BEGIN);
            if (ReadFile(h, raw, toRead, &got, NULL) && got > 0) {
                raw[got] = 0;
                chars = MultiByteToWideChar(CP_UTF8, 0, raw, (int)got, decoded, 2999);
                if (chars <= 0)
                    chars = MultiByteToWideChar(CP_ACP, 0, raw, (int)got, decoded, 2999);
                if (chars > 0) {
                    wchar_t *p, *next, *start, *e;
                    decoded[chars] = 0;
                    for (i = 0; i < 6; ++i)
                        if (wcsstr(decoded, STAGES[i].key) && STAGES[i].stage > g_bootStage)
                            g_bootStage = STAGES[i].stage;
                    /* newest non-empty line */
                    next = decoded + chars;
                    p = next;
                    while (p > decoded) {
                        p--;
                        if (*p != L'\n') continue;
                        start = p + 1;
                        while (*start == L' ' || *start == L'\r' || *start == L'\t') start++;
                        if (*start) {
                            e = next;
                            while (e > start && (e[-1] == L'\r' || e[-1] == L' ')) e--;
                            *e = 0;
                            wcsncpy(g_lastSerialLine, start, 219);
                            g_lastSerialLine[219] = 0;
                            break;
                        }
                        next = p;
                    }
                }
            }
        }
    }
    CloseHandle(h);
    idleMs = now - g_serialLastChange;
    if (!g_stallWarned && g_serialSize > 0 && idleMs > 240000 &&
        InterlockedCompareExchange(&g_adbPhase, 0, 0) != 6) {
        g_stallWarned = TRUE;
        SetStatus(L"هشدار: %d دقیقه است هیچ خروجی جدیدی از مهمان نرسیده — لاگ را برای من بفرست",
                  (int)(idleMs / 60000));
        LogW_(L"STALL WARNING: no serial output growth for >240s");
    }
}

/* ================================================================== */
/*  UI — drawing primitives (all render targets are the backbuffer)   */
/* ================================================================== */
static void FillRRect(HDC dc, int x, int y, int w, int h, int r,
                      COLORREF fill, COLORREF border)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH ob = (HBRUSH)SelectObject(dc, br);
    HPEN op = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, x, y, x + w, y + h, r * 2, r * 2);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}

static void GradientRect(HDC dc, int x, int y, int w, int h,
                         COLORREF c1, COLORREF c2, ULONG direction)
{
    TRIVERTEX v[2];
    GRADIENT_RECT gr;
    v[0].x = x; v[0].y = y;
    v[0].Red   = (COLOR16)(GetRValue(c1) << 8);
    v[0].Green = (COLOR16)(GetGValue(c1) << 8);
    v[0].Blue  = (COLOR16)(GetBValue(c1) << 8);
    v[0].Alpha = 0;
    v[1].x = x + w; v[1].y = y + h;
    v[1].Red   = (COLOR16)(GetRValue(c2) << 8);
    v[1].Green = (COLOR16)(GetGValue(c2) << 8);
    v[1].Blue  = (COLOR16)(GetBValue(c2) << 8);
    v[1].Alpha = 0;
    gr.UpperLeft = 0;
    gr.LowerRight = 1;
    GradientFill(dc, v, 2, &gr, 1, direction);
}

static void GradientRRect(HDC dc, int x, int y, int w, int h, int radius,
                          COLORREF c1, COLORREF c2, COLORREF border)
{
    int saved = SaveDC(dc);
    HRGN clip = CreateRoundRectRgn(x, y, x + w + 1, y + h + 1, radius * 2, radius * 2);
    if (clip) {
        SelectClipRgn(dc, clip);
        GradientRect(dc, x, y, w, h, c1, c2, GRADIENT_FILL_RECT_H);
        RestoreDC(dc, saved);
        DeleteObject(clip);
    } else {
        RestoreDC(dc, saved);
        FillRRect(dc, x, y, w, h, radius, c1, border);
    }
    {
        HPEN pen = CreatePen(PS_SOLID, 1, border);
        HPEN oldPen = (HPEN)SelectObject(dc, pen);
        HBRUSH oldBrush = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, x, y, x + w, y + h, radius * 2, radius * 2);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
}

static void DrawDot(HDC dc, int cx, int cy, int d, COLORREF c)
{
    HBRUSH br = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    HBRUSH ob = (HBRUSH)SelectObject(dc, br);
    HPEN op = (HPEN)SelectObject(dc, pen);
    Ellipse(dc, cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}

static void DrawTextBox(HDC dc, LPCWSTR value, RECT r, HFONT font,
                        COLORREF color, UINT flags)
{
    SetTextColor(dc, color);
    SelectObject(dc, font);
    DrawTextW(dc, value, -1, &r, flags | DT_NOPREFIX);
}

static void DrawTextBoxRtl(HDC dc, LPCWSTR value, RECT r, HFONT font,
                           COLORREF color, UINT flags)
{
    SetTextColor(dc, color);
    SelectObject(dc, font);
    DrawTextW(dc, value, -1, &r, flags | DT_NOPREFIX | DT_RTLREADING);
}

/* PS_GEOMETRIC pens REQUIRE a valid LOGBRUSH: ExtCreatePen with a NULL
 * LOGBRUSH pointer dereferences it -> 0xC0000005 inside gdi32.dll
 * (reproduced on Win10 22H2, crash log: checkpoint=splash).           */
static HPEN GeomPen(int width, COLORREF c)
{
    LOGBRUSH lb;
    lb.lbStyle = BS_SOLID;
    lb.lbColor = c;
    lb.lbHatch = 0;
    return ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
                        (DWORD)(width < 1 ? 1 : width), &lb, 0, NULL);
}

/* One smooth arc segment on a circle (screen coords, clockwise).
 * a0/a1 in degrees, 0 = 3 o'clock, angles increase clockwise.       */
static void ArcSeg(HDC dc, int cx, int cy, int r,
                   double a0deg, double a1deg, int width, COLORREF c)
{
    double a0 = a0deg * 3.14159265358979 / 180.0;
    double a1 = a1deg * 3.14159265358979 / 180.0;
    POINT s, e;
    HPEN pen, old;
    RECT bbox;
    if (a1deg <= a0deg) return;
    s.x = cx + (int)(r * cos(a0) + 0.5);
    s.y = cy + (int)(r * sin(a0) + 0.5);
    e.x = cx + (int)(r * cos(a1) + 0.5);
    e.y = cy + (int)(r * sin(a1) + 0.5);
    bbox.left = cx - r; bbox.top = cy - r; bbox.right = cx + r; bbox.bottom = cy + r;
    pen = GeomPen(width, c);
    old = (HPEN)SelectObject(dc, pen);
    SetArcDirection(dc, AD_CLOCKWISE);
    Arc(dc, bbox.left, bbox.top, bbox.right, bbox.bottom, s.x, s.y, e.x, e.y);
    SetArcDirection(dc, AD_COUNTERCLOCKWISE);
    SelectObject(dc, old);
    DeleteObject(pen);
}

/* The brand swirl: a 2.2-turn spiral drawn as a smooth polyline.
 * progress 0..1 draws the spiral progressively (splash animation). */
static void DrawBrandSpiral(HDC dc, int cx, int cy, int radius, double progress,
                            COLORREF teal, COLORREF violet)
{
    POINT pts[120];
    int n = 0, i;
    const double turns = 2.2;
    const double maxAng = turns * 360.0;
    double ang, r0, rad, sw;
    HPEN pen, old;
    int count = (int)(96 * progress);
    if (count < 2) return;
    for (i = 0; i <= count; i++) {
        ang = (double)i / 96.0 * maxAng;
        r0  = radius * 0.18;
        rad = r0 + (radius - r0) * ((double)i / 96.0);
        pts[n].x = cx + (int)(rad * cos(ang * 3.14159265358979 / 180.0 - 1.2) + 0.5);
        pts[n].y = cy + (int)(rad * sin(ang * 3.14159265358979 / 180.0 - 1.2) + 0.5);
        n++;
        if (n >= 120) break;
    }
    sw = radius > 30 ? 4.5 : 3.0;
    /* soft glow pass (dim teal, drawn wide underneath the core line) */
    {
        COLORREF glow = RGB(GetRValue(teal) / 3, GetGValue(teal) / 3, GetBValue(teal) / 3);
        pen = GeomPen((int)(sw * 2.2), glow);
        old = (HPEN)SelectObject(dc, pen);
        Polyline(dc, pts, n);
        SelectObject(dc, old);
        DeleteObject(pen);
    }
    /* core pass (teal) */
    pen = GeomPen((int)sw, teal);
    old = (HPEN)SelectObject(dc, pen);
    Polyline(dc, pts, n);
    SelectObject(dc, old);
    DeleteObject(pen);
    /* violet accent arc near the tail */
    if (progress > 0.75) {
        ArcSeg(dc, cx, cy, (int)(radius * 0.52), 150.0, 150.0 + 130.0 * progress, (int)sw, violet);
    }
    DrawDot(dc, pts[n - 1].x, pts[n - 1].y, radius > 30 ? 7 : 5, teal);
}

/* static convenience wrapper for places that just need the full swirl */
static void DrawBrandMark(HDC dc, int cx, int cy, int radius, COLORREF color)
{
    DrawBrandSpiral(dc, cx, cy, radius, 1.0, color, COL_PURPLE);
}

static void DrawAndroidIcon(HDC dc, int cx, int cy, COLORREF color)
{
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HBRUSH brush = CreateSolidBrush(color);
    HPEN oldPen = (HPEN)SelectObject(dc, pen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, brush);
    MoveToEx(dc, cx - 8, cy - 9, NULL); LineTo(dc, cx - 13, cy - 16);
    MoveToEx(dc, cx + 8, cy - 9, NULL); LineTo(dc, cx + 13, cy - 16);
    RoundRect(dc, cx - 14, cy - 10, cx + 14, cy + 7, 9, 9);
    RoundRect(dc, cx - 10, cy + 6, cx + 10, cy + 19, 4, 4);
    Rectangle(dc, cx - 18, cy - 3, cx - 14, cy + 8);
    Rectangle(dc, cx + 14, cy - 3, cx + 18, cy + 8);
    Rectangle(dc, cx - 8, cy + 18, cx - 3, cy + 24);
    Rectangle(dc, cx + 3, cy + 18, cx + 8, cy + 24);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

/* animated arc spinner (used on the launch button while starting) */
static void DrawSpinner(HDC dc, int cx, int cy, int r, double phase, COLORREF c)
{
    double a = phase * 360.0;
    ArcSeg(dc, cx, cy, r, a, a + 260.0, 4, c);
    DrawDot(dc, cx + (int)(r * cos(a * 3.14159265358979 / 180.0) + 0.5),
                 cy + (int)(r * sin(a * 3.14159265358979 / 180.0) + 0.5), 6, c);
}

static void DrawNavIcon(HDC dc, int page, int cx, int cy, COLORREF color)
{
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HPEN old = (HPEN)SelectObject(dc, pen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
    if (page == PAGE_HOME) {
        MoveToEx(dc, cx - 13, cy, NULL); LineTo(dc, cx, cy - 12);
        LineTo(dc, cx + 13, cy); LineTo(dc, cx + 10, cy);
        LineTo(dc, cx + 10, cy + 12); LineTo(dc, cx + 2, cy + 12);
        LineTo(dc, cx + 2, cy + 4); LineTo(dc, cx - 3, cy + 4);
        LineTo(dc, cx - 3, cy + 12); LineTo(dc, cx - 10, cy + 12);
        LineTo(dc, cx - 10, cy); LineTo(dc, cx - 13, cy);
    } else if (page == PAGE_CONSOLE) {
        RoundRect(dc, cx - 15, cy - 12, cx + 15, cy + 12, 4, 4);
        MoveToEx(dc, cx - 8, cy - 4, NULL); LineTo(dc, cx - 2, cy);
        LineTo(dc, cx - 8, cy + 4);
        MoveToEx(dc, cx + 1, cy + 5, NULL); LineTo(dc, cx + 9, cy + 5);
    } else if (page == PAGE_SETTINGS) {
        Ellipse(dc, cx - 10, cy - 10, cx + 10, cy + 10);
        Ellipse(dc, cx - 3, cy - 3, cx + 3, cy + 3);
        MoveToEx(dc, cx, cy - 16, NULL); LineTo(dc, cx, cy - 10);
        MoveToEx(dc, cx, cy + 10, NULL); LineTo(dc, cx, cy + 16);
        MoveToEx(dc, cx - 16, cy, NULL); LineTo(dc, cx - 10, cy);
        MoveToEx(dc, cx + 10, cy, NULL); LineTo(dc, cx + 16, cy);
        MoveToEx(dc, cx - 11, cy - 11, NULL); LineTo(dc, cx - 7, cy - 7);
        MoveToEx(dc, cx + 7, cy + 7, NULL); LineTo(dc, cx + 11, cy + 11);
        MoveToEx(dc, cx + 11, cy - 11, NULL); LineTo(dc, cx + 7, cy - 7);
        MoveToEx(dc, cx - 7, cy + 7, NULL); LineTo(dc, cx - 11, cy + 11);
    } else {
        Ellipse(dc, cx - 14, cy - 14, cx + 14, cy + 14);
        MoveToEx(dc, cx, cy - 2, NULL); LineTo(dc, cx, cy + 7);
        Ellipse(dc, cx - 1, cy - 9, cx + 1, cy - 7);
    }
    SelectObject(dc, oldBrush); SelectObject(dc, old);
    DeleteObject(pen);
}

/* ------------------------------------------------------------------ */
/*  Background artwork (Assets\launcher_background.bmp)                */
/* ------------------------------------------------------------------ */
static BOOL LoadBackgroundBitmap(void)
{
    wchar_t path[MAX_PATH];
    wfmt(path, MAX_PATH, L"%ls\\Assets\\launcher_background.bmp", g_baseDir);
    g_bgBitmap = (HBITMAP)LoadImageW(NULL, path, IMAGE_BITMAP, 0, 0,
                                    LR_LOADFROMFILE | LR_CREATEDIBSECTION);
    if (!g_bgBitmap) return FALSE;
    g_bgDC = CreateCompatibleDC(NULL);
    if (!g_bgDC) {
        DeleteObject(g_bgBitmap);
        g_bgBitmap = NULL;
        return FALSE;
    }
    g_bgOldBitmap = (HBITMAP)SelectObject(g_bgDC, g_bgBitmap);
    return TRUE;
}

static void DestroyBackgroundBitmap(void)
{
    if (g_bgDC) {
        if (g_bgOldBitmap) SelectObject(g_bgDC, g_bgOldBitmap);
        DeleteDC(g_bgDC);
    }
    if (g_bgBitmap) DeleteObject(g_bgBitmap);
    g_bgDC = NULL;
    g_bgBitmap = NULL;
    g_bgOldBitmap = NULL;
}

static void DrawBackground(HDC dc)
{
    if (g_bgDC && g_bgBitmap) {
        BitBlt(dc, 0, 0, WIN_W, WIN_H, g_bgDC, 0, 0, SRCCOPY);
        return;
    }
    /* programmatic fallback (never used when the BMP ships) */
    GradientRect(dc, 0, 0, WIN_W, WIN_H, RGB(5, 11, 27), RGB(9, 5, 31), GRADIENT_FILL_RECT_H);
    {
        POINT a[4] = { {0, 300}, {150, 270}, {310, 120}, {560, 0} };
        POINT b[4] = { {1180, 0}, {1330, 95}, {1440, 220}, {1600, 240} };
        POINT c[4] = { {1110, 900}, {1300, 790}, {1450, 790}, {1600, 680} };
        HPEN p1 = CreatePen(PS_SOLID, 3, RGB(0, 93, 120));
        HPEN p2 = CreatePen(PS_SOLID, 3, RGB(80, 35, 185));
        HPEN o;
        o = (HPEN)SelectObject(dc, p1); PolyBezier(dc, a, 4);
        SelectObject(dc, p2); PolyBezier(dc, b, 4); PolyBezier(dc, c, 4);
        SelectObject(dc, o);
        DeleteObject(p1); DeleteObject(p2);
    }
}

/* ------------------------------------------------------------------ */
/*  Backbuffer                                                         */
/* ------------------------------------------------------------------ */
static void EnsureBackBuffer(HDC dc, int w, int h)
{
    if (g_backDC && g_backW == w && g_backH == h) return;
    if (g_backDC) {
        if (g_backOldBmp) SelectObject(g_backDC, g_backOldBmp);
        if (g_backBmp) DeleteObject(g_backBmp);
        DeleteDC(g_backDC);
        g_backDC = NULL; g_backBmp = NULL; g_backOldBmp = NULL;
    }
    g_backDC = CreateCompatibleDC(dc);
    g_backBmp = CreateCompatibleBitmap(dc, w, h);
    g_backOldBmp = (HBITMAP)SelectObject(g_backDC, g_backBmp);
    g_backW = w; g_backH = h;
}

static void DestroyBackBuffer(void)
{
    if (g_backDC) {
        if (g_backOldBmp) SelectObject(g_backDC, g_backOldBmp);
        if (g_backBmp) DeleteObject(g_backBmp);
        DeleteDC(g_backDC);
    }
    g_backDC = NULL; g_backBmp = NULL; g_backOldBmp = NULL;
    g_backW = g_backH = 0;
}

/* ------------------------------------------------------------------ */
/*  Hit testing / visibility                                           */
/* ------------------------------------------------------------------ */
static BOOL IsButtonVisible(int id)
{
    if (id == IDB_CLOSE || id == IDB_MINIMIZE || id == IDB_MAXIMIZE) return TRUE;
    if (g_page == PAGE_HOME) return id == IDB_START;
    if (g_page == PAGE_SETTINGS)
        return id == IDB_RAM_M || id == IDB_RAM_P || id == IDB_CPU_M || id == IDB_CPU_P ||
               id == IDB_RES || id == IDB_DATA || id == IDB_LOGS ||
               id == IDB_HELP || id == IDB_DEBUG;
    if (g_page == PAGE_CONSOLE) return id == IDB_REFRESH || id == IDB_RESTART;
    return FALSE;
}

static int HitNav(POINT pt)
{
    static const int ys[4] = { 126, 260, 394, 528 };
    int i;
    for (i = 0; i < 4; ++i) {
        RECT r = { 8, ys[i], 116, ys[i] + 94 };
        if (PtInRect(&r, pt)) return i;
    }
    return -1;
}

static int HitButton(POINT pt)
{
    int i;
    for (i = 0; i < BTN_COUNT; ++i) {
        RECT r;
        if (!IsButtonVisible(BTN_DEF[i].id)) continue;
        r.left = g_btns[i].x; r.top = g_btns[i].y;
        r.right = r.left + g_btns[i].w; r.bottom = r.top + g_btns[i].h;
        if (PtInRect(&r, pt)) return i;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/*  Buttons                                                            */
/* ------------------------------------------------------------------ */
static void DrawButton(HDC dc, int i)
{
    Btn *b = &g_btns[i];
    int id = BTN_DEF[i].id;
    RECT r = { b->x, b->y, b->x + b->w, b->y + b->h };
    COLORREF fill, border;
    wchar_t value[80];
    if (!IsButtonVisible(id)) return;

    if (id == IDB_CLOSE) {
        FillRRect(dc, b->x, b->y, b->w, b->h, 8,
                  b->hover ? RGB(85, 29, 49) : COL_SURFACE,
                  b->hover ? COL_RED : COL_SURFACE);
        { HPEN p = CreatePen(PS_SOLID, 2, b->hover ? RGB(255, 220, 226) : COL_TXT_DIM);
          HPEN o = (HPEN)SelectObject(dc, p);
          MoveToEx(dc, b->x + 11, b->y + 11, NULL); LineTo(dc, b->x + 23, b->y + 23);
          MoveToEx(dc, b->x + 23, b->y + 11, NULL); LineTo(dc, b->x + 11, b->y + 23);
          SelectObject(dc, o); DeleteObject(p); }
        return;
    }
    if (id == IDB_MINIMIZE) {
        FillRRect(dc, b->x, b->y, b->w, b->h, 8,
                  b->hover ? COL_CARD2 : COL_SURFACE, COL_SURFACE);
        { HPEN p = CreatePen(PS_SOLID, 2, COL_TXT_DIM); HPEN o = (HPEN)SelectObject(dc, p);
          MoveToEx(dc, b->x + 10, b->y + 18, NULL); LineTo(dc, b->x + 24, b->y + 18);
          SelectObject(dc, o); DeleteObject(p); }
        return;
    }
    if (id == IDB_MAXIMIZE) {
        FillRRect(dc, b->x, b->y, b->w, b->h, 8,
                  b->hover ? COL_CARD2 : COL_SURFACE, COL_SURFACE);
        {
            HPEN p = CreatePen(PS_SOLID, 2, COL_TXT_DIM);
            HPEN o = (HPEN)SelectObject(dc, p);
            HBRUSH oldBrush = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, b->x + 11, b->y + 11, b->x + 27, b->y + 27);
            SelectObject(dc, oldBrush);
            SelectObject(dc, o);
            DeleteObject(p);
        }
        return;
    }
    if (id == IDB_START) {
        ULONGLONG t = GetTickCount64();
        double pulse, grow;
        COLORREF glowA, glowB;
        LONG phase = InterlockedCompareExchange(&g_adbPhase, 0, 0);
        BOOL starting = (g_hProc != NULL) && (phase >= 1 && phase <= 5);
        BOOL stopping = (g_hProc != NULL) && !(phase >= 1 && phase <= 5);

        /* animated glow ring (idle pulse / active when starting) */
        pulse = 0.5 + 0.5 * sin((t % 1700) * (3.14159265358979 / 850.0));
        grow = starting ? 9.0 : 3.0 + pulse * 6.0;
        glowA = starting ? COL_PURPLE : COL_ACCENT;
        glowB = starting ? COL_ACCENT : COL_PURPLE;
        GradientRRect(dc, b->x - (int)grow - 3, b->y - (int)grow - 3,
                      b->w + 2 * (int)grow + 6, b->h + 2 * (int)grow + 6, 30,
                      glowA, glowB, glowA);
        fill = b->down ? RGB(5, 73, 91) : b->hover ? RGB(9, 46, 73) : RGB(8, 25, 50);
        border = b->hover ? COL_PURPLE : COL_ACCENT;
        GradientRRect(dc, b->x, b->y, b->w, b->h, 24,
                      RGB(7, 44, 58), RGB(12, 14, 43), border);

        if (starting) {
            /* animated spinner + starting text */
            DrawSpinner(dc, b->x + 66, b->y + b->h / 2, 17,
                        (double)(t % 1000) / 1000.0, COL_ACCENT);
            r.left = b->x + 92; r.right = b->x + b->w - 24;
            DrawTextBox(dc, L"Starting Android ...", r, g_fBig, COL_TXT,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return;
        }
        DrawDot(dc, b->x + 3, b->y + b->h / 2, 8, stopping ? COL_RED : COL_ACCENT);
        { HPEN p = CreatePen(PS_SOLID, 3, stopping ? COL_RED : COL_ACCENT);
          HPEN o = (HPEN)SelectObject(dc, p);
          if (stopping) {
              Rectangle(dc, b->x + 56, b->y + 21, b->x + 74, b->y + 39);
          } else {
              POINT tri[3] = { { b->x + 57, b->y + 15 }, { b->x + 57, b->y + 45 }, { b->x + 78, b->y + 30 } };
              HBRUSH br = CreateSolidBrush(COL_ACCENT); HBRUSH ob = (HBRUSH)SelectObject(dc, br);
              Polygon(dc, tri, 3); SelectObject(dc, ob); DeleteObject(br);
          }
          SelectObject(dc, o); DeleteObject(p); }
        r.left = b->x + 82; r.right = b->x + b->w - 24;
        DrawTextBox(dc, stopping ? L"Stop Alight Motion" : L"Launch Alight Motion",
                    r, g_fBig, COL_TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    if (b->kind == K_STEPPER) {
        fill = b->down ? RGB(26, 62, 83) : b->hover ? RGB(22, 48, 72) : COL_STEPPER;
        FillRRect(dc, b->x, b->y, b->w, b->h, 9, fill, COL_CARD_BRD);
        { HPEN p = CreatePen(PS_SOLID, 2, COL_ACCENT); HPEN o = (HPEN)SelectObject(dc, p);
          int cx = b->x + b->w / 2, cy = b->y + b->h / 2;
          MoveToEx(dc, cx - 7, cy, NULL); LineTo(dc, cx + 7, cy);
          if (id == IDB_RAM_P || id == IDB_CPU_P) {
              MoveToEx(dc, cx, cy - 7, NULL); LineTo(dc, cx, cy + 7);
          }
          SelectObject(dc, o); DeleteObject(p); }
        return;
    }
    if (b->kind == K_CYCLE) {
        fill = b->hover ? RGB(20, 46, 70) : COL_STEPPER;
        FillRRect(dc, b->x, b->y, b->w, b->h, 10, fill, COL_CARD_BRD);
        if (id == IDB_RES) {
            wchar_t *px;
            wcsncpy(value, g_cfg.resolution, 79); value[79] = 0;
            px = wcschr(value, L'x'); if (px) *px = 0xD7;
        }
        DrawTextBox(dc, value, r, g_fBtn, COL_TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    if (b->kind == K_PILL) {
        fill = b->hover ? RGB(21, 43, 70) : COL_CARD2;
        border = b->hover ? COL_ACCENT : COL_CARD_BRD;
        if (id == IDB_DEBUG) wfmt(value, 79, L"Debug Mode: %ls", g_cfg.debugMode ? L"ON" : L"OFF");
        else if (id == IDB_DATA) wfmt(value, 79, L"Open Data Folder");
        else if (id == IDB_LOGS) wfmt(value, 79, L"Open Logs Folder");
        else if (id == IDB_HELP) wfmt(value, 79, L"Open Guide");
        else if (id == IDB_REFRESH) wfmt(value, 79, L"Refresh Console");
        else if (id == IDB_RESTART) wfmt(value, 79, L"Restart Runtime");
        else wfmt(value, 79, L"Open");
        FillRRect(dc, b->x, b->y, b->w, b->h, 11, fill, border);
        DrawTextBox(dc, value, r, g_fBtn, COL_TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

/* ------------------------------------------------------------------ */
/*  Pages                                                              */
/* ------------------------------------------------------------------ */
static void DrawTopBar(HDC dc)
{
    RECT r = { 0, 0, WIN_W, 70 };
    GradientRRect(dc, 0, 0, WIN_W, 70, 0, RGB(5, 11, 27), RGB(8, 9, 30), RGB(5, 11, 27));
    DrawBrandMark(dc, 48, 34, 20, COL_ACCENT);
    r.left = 91; r.top = 12; r.right = 335; r.bottom = 55;
    DrawTextBox(dc, APP_TITLE, r, g_fTitle, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    GradientRRect(dc, 346, 20, 84, 30, 15, RGB(12, 27, 55), RGB(20, 20, 58), RGB(31, 48, 91));
    r.left = 346; r.top = 20; r.right = 430; r.bottom = 50;
    DrawTextBox(dc, APP_VERSION, r, g_fHint, COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(20, 44, 72));
        HPEN o = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, 0, 69, NULL); LineTo(dc, WIN_W, 69);
        SelectObject(dc, o); DeleteObject(p);
    }
}

static void DrawSidebar(HDC dc)
{
    RECT r = { 0, 70, 124, WIN_H };
    HBRUSH br = CreateSolidBrush(RGB(5, 12, 29));
    FillRect(dc, &r, br); DeleteObject(br);
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(18, 42, 69));
        HPEN o = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, 123, 70, NULL); LineTo(dc, 123, WIN_H);
        SelectObject(dc, o); DeleteObject(p);
    }
    {
        static const int ys[4] = { 126, 260, 394, 528 };
        static const wchar_t *labels[4] = { L"Home", L"Console", L"Settings", L"About" };
        int i;
        for (i = 0; i < 4; ++i) {
            BOOL active = (g_page == i);
            BOOL hover = (g_hoverNav == i);
            COLORREF accent = active ? COL_ACCENT : (hover ? COL_TXT : COL_TXT_DIM);
            if (active || hover) {
                GradientRRect(dc, 10, ys[i], 104, 92, 17,
                              active ? RGB(5, 48, 66) : RGB(12, 27, 50),
                              active ? RGB(8, 29, 59) : RGB(11, 20, 43),
                              active ? RGB(0, 142, 153) : RGB(27, 49, 80));
            }
            if (active) FillRRect(dc, 7, ys[i] + 12, 4, 68, 2, COL_ACCENT, COL_ACCENT);
            DrawNavIcon(dc, i, 62, ys[i] + 31, accent);
            r.left = 14; r.top = ys[i] + 57; r.right = 110; r.bottom = ys[i] + 84;
            DrawTextBox(dc, labels[i], r, g_fHint, active ? COL_ACCENT : COL_TXT_DIM,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    DrawBrandMark(dc, 62, 818, 27, COL_ACCENT);
}

static LPCWSTR HomeStatusTitle(void)
{
    LONG phase = InterlockedCompareExchange(&g_adbPhase, 0, 0);
    if (!g_hProc) return phase == 99 ? L"Runtime needs attention" : L"Ready to Launch!";
    switch (phase) {
    case 1: return L"Connecting to Android...";
    case 2: return L"Waiting for Android boot...";
    case 3: return L"Checking Alight Motion...";
    case 4: return L"Installing Alight Motion...";
    case 5: return L"Launching Alight Motion...";
    case 6: return L"Alight Motion launched!";
    case 99: return L"ADB connection failed";
    default: return L"Android Runtime Active";
    }
}

static void DrawHome(HDC dc)
{
    RECT r;
    wchar_t value[80];
    BOOL running = (g_hProc != NULL);
    COLORREF stateColor = running ? COL_GREEN : COL_ACCENT;
    ULONGLONG t = GetTickCount64();
    LONG phase = InterlockedCompareExchange(&g_adbPhase, 0, 0);
    BOOL starting = running && (phase >= 1 && phase <= 5);

    GradientRRect(dc, 748, 184, 104, 104, 24,
                  RGB(7, 34, 62), RGB(7, 16, 43), RGB(0, 187, 201));
    DrawBrandMark(dc, 800, 236, 29, COL_ACCENT);
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(30, 82, 112));
        HPEN o = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, 655, 326, NULL); LineTo(dc, 742, 326);
        MoveToEx(dc, 858, 326, NULL); LineTo(dc, 945, 326);
        SelectObject(dc, o); DeleteObject(p);
    }

    r.left = 610; r.top = 307; r.right = 780; r.bottom = 365;
    DrawTextBox(dc, L"Alight", r, g_fHero, COL_TXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    r.left = 782; r.right = 990;
    DrawTextBox(dc, L"Motion", r, g_fHero, COL_ACCENT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = 610; r.top = 366; r.right = 990; r.bottom = 405;
    DrawTextBox(dc, L"Create     ·     Edit     ·     Inspire", r,
                g_fBtn, COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    {
        int i;
        for (i = 0; i < BTN_COUNT; ++i)
            if (BTN_DEF[i].id == IDB_START) DrawButton(dc, i);
    }

    /* Android Runtime Status card */
    GradientRRect(dc, 255, 555, 580, 194, 22,
                  RGB(7, 29, 46), RGB(8, 16, 38), RGB(0, 157, 167));
    r.left = 302; r.top = 568; r.right = 630; r.bottom = 606;
    DrawTextBox(dc, L"Android Runtime Status", r, g_fLbl, COL_TXT,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawAndroidIcon(dc, 280, 588, COL_ACCENT);
    GradientRRect(dc, 720, 570, 91, 32, 16,
                  RGB(5, 70, 56), RGB(6, 45, 54), RGB(0, 115, 93));
    DrawDot(dc, 737, 586, 10, stateColor);
    r.left = 748; r.top = 570; r.right = 810; r.bottom = 602;
    DrawTextBox(dc, running ? L"ACTIVE" : L"READY", r, g_fHint, stateColor,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(22, 55, 74));
        HPEN o = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, 280, 617, NULL); LineTo(dc, 810, 617);
        SelectObject(dc, o); DeleteObject(p);
    }
    /* status ring: pulsing while running, check when ready */
    {
        double pulse = 0.5 + 0.5 * sin((t % 2400) * (3.14159265358979 / 1200.0));
        int ringR = starting ? (int)(40 + pulse * 8) : 40;
        ArcSeg(dc, 360, 681, ringR, 0.0, 360.0, 3, RGB(6, 76, 70));
        DrawDot(dc, 360, 681, 86, RGB(4, 55, 58));
        DrawDot(dc, 360, 681, 72, stateColor);
        DrawDot(dc, 360, 681, 61, RGB(7, 24, 42));
        if (!running) {
            HPEN p = CreatePen(PS_SOLID, 5, stateColor);
            HPEN o = (HPEN)SelectObject(dc, p);
            MoveToEx(dc, 340, 681, NULL); LineTo(dc, 354, 696); LineTo(dc, 384, 661);
            SelectObject(dc, o); DeleteObject(p);
        } else {
            DrawSpinner(dc, 360, 681, 20, (double)(t % 1000) / 1000.0, stateColor);
        }
    }
    r.left = 428; r.top = 652; r.right = 800; r.bottom = 687;
    DrawTextBox(dc, HomeStatusTitle(), r, g_fBig, COL_TXT,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    r.left = 428; r.top = 688; r.right = 810; r.bottom = 726;
    DrawTextBoxRtl(dc, g_tStatus, r, g_fPersian ? g_fPersian : g_fHint, COL_TXT_DIM,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    /* Runtime Info card */
    GradientRRect(dc, 870, 555, 580, 194, 22,
                  RGB(10, 21, 47), RGB(12, 13, 43), RGB(83, 43, 167));
    DrawNavIcon(dc, PAGE_SETTINGS, 910, 588, COL_TXT_DIM);
    r.left = 945; r.top = 568; r.right = 1255; r.bottom = 606;
    DrawTextBox(dc, L"Runtime Info", r, g_fLbl, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(33, 38, 78));
        HPEN o = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, 900, 617, NULL); LineTo(dc, 1420, 617);
        MoveToEx(dc, 1283, 630, NULL); LineTo(dc, 1283, 726);
        SelectObject(dc, o); DeleteObject(p);
    }
    DrawAndroidIcon(dc, 913, 649, COL_TXT_DIM);
    r.left = 945; r.top = 632; r.right = 1175; r.bottom = 660;
    DrawTextBox(dc, L"Android Version", r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = 1190; r.right = 1259;
    DrawTextBox(dc, L"9.0", r, g_fBtn, COL_TXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    FillRRect(dc, 905, 674, 17, 18, 3, COL_TXT_DIM, COL_TXT_DIM);
    r.left = 945; r.top = 668; r.right = 1175; r.bottom = 696;
    DrawTextBox(dc, L"RAM Allocated", r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wfmt(value, 79, L"%d MB", g_cfg.ramMB);
    r.left = 1190; r.right = 1259;
    DrawTextBox(dc, value, r, g_fBtn, COL_TXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    DrawNavIcon(dc, PAGE_SETTINGS, 913, 716, COL_TXT_DIM);
    r.left = 945; r.top = 704; r.right = 1175; r.bottom = 733;
    DrawTextBox(dc, L"CPU Cores", r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wfmt(value, 79, L"%d", g_cfg.cores);
    r.left = 1190; r.right = 1259;
    DrawTextBox(dc, value, r, g_fBtn, COL_TXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    GradientRRect(dc, 1320, 626, 76, 96, 16,
                  RGB(8, 22, 54), RGB(11, 11, 42), RGB(83, 87, 181));
    DrawBrandMark(dc, 1358, 672, 21, COL_ACCENT);
}

static void DrawConsole(HDC dc)
{
    RECT r;
    int i;
    r.left = 160; r.top = 104; r.right = 900; r.bottom = 156;
    DrawTextBox(dc, L"Console", r, g_fPage, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 151; r.bottom = 184;
    DrawTextBox(dc, L"Live output from the Android runtime and launcher logs.",
                r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    GradientRRect(dc, 150, 178, 1380, 652, 20,
                  RGB(4, 14, 31), RGB(7, 10, 28), RGB(37, 61, 104));
    /* boot progress strip: newest guest serial line + output idle time */
    {
        COLORREF stripColor = COL_TXT_DIM;
        wchar_t leftLine[280], rightLine[64];
        ULONGLONG idleMs = g_serialLastChange ? (GetTickCount64() - g_serialLastChange) : 0;
        if (g_hProc)
            wfmt(leftLine, 279, L"Last event: %ls",
                 g_lastSerialLine[0] ? g_lastSerialLine : L"waiting for serial output ...");
        else
            wfmt(leftLine, 279, L"Last event: -");
        if (g_hProc && idleMs > 60000)
            wfmt(rightLine, 63, L"idle %02d:%02d",
                 (int)((idleMs / 1000) / 60), (int)((idleMs / 1000) % 60));
        else
            rightLine[0] = 0;
        if (g_hProc && idleMs > 240000)      stripColor = COL_RED;
        else if (g_hProc && idleMs > 120000) stripColor = COL_AMBER;
        r.left = 178; r.top = 196; r.right = 1330; r.bottom = 226;
        DrawTextBox(dc, leftLine, r, g_fMono, stripColor,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (rightLine[0]) {
            r.left = 1340; r.right = 1512;
            DrawTextBox(dc, rightLine, r, g_fMono, stripColor,
                        DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        {
            HPEN p = CreatePen(PS_SOLID, 1, RGB(22, 45, 74));
            HPEN o = (HPEN)SelectObject(dc, p);
            MoveToEx(dc, 178, 231, NULL); LineTo(dc, 1512, 231);
            SelectObject(dc, o); DeleteObject(p);
        }
    }
    r.left = 178; r.top = 244; r.right = 1512; r.bottom = 810;
    DrawTextBox(dc, g_consoleText, r, g_fMono, RGB(180, 207, 226),
                DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
    for (i = 0; i < BTN_COUNT; ++i)
        if (BTN_DEF[i].id == IDB_REFRESH || BTN_DEF[i].id == IDB_RESTART)
            DrawButton(dc, i);
}

static void DrawSettings(HDC dc)
{
    RECT r;
    r.left = 160; r.top = 104; r.right = 900; r.bottom = 156;
    DrawTextBox(dc, L"Settings", r, g_fPage, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 151; r.bottom = 184;
    DrawTextBox(dc, L"Configure the Android runtime used by the launcher.",
                r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    GradientRRect(dc, 165, 215, 610, 165, 20, RGB(8, 30, 49), RGB(9, 17, 39), RGB(0, 131, 150));
    GradientRRect(dc, 805, 215, 610, 165, 20, RGB(10, 25, 50), RGB(11, 15, 42), RGB(67, 55, 145));
    GradientRRect(dc, 165, 420, 610, 165, 20, RGB(8, 28, 48), RGB(10, 17, 40), RGB(0, 112, 140));
    GradientRRect(dc, 805, 420, 610, 165, 20, RGB(14, 22, 51), RGB(13, 15, 43), RGB(91, 51, 166));

    DrawNavIcon(dc, PAGE_SETTINGS, 207, 258, COL_ACCENT);
    r.left = 245; r.top = 234; r.right = 560; r.bottom = 269;
    DrawTextBox(dc, L"RAM Allocation", r, g_fLbl, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 270; r.bottom = 302;
    DrawTextBox(dc, L"Memory assigned to Android", r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = 570; r.top = 278; r.right = 615; r.bottom = 318;
    { wchar_t v[48]; wfmt(v, 47, L"%d MB", g_cfg.ramMB);
      DrawTextBox(dc, v, r, g_fBtn, COL_ACCENT, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }

    DrawNavIcon(dc, PAGE_SETTINGS, 847, 258, COL_TXT_DIM);
    r.left = 885; r.top = 234; r.right = 1155; r.bottom = 269;
    DrawTextBox(dc, L"CPU Cores", r, g_fLbl, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 270; r.bottom = 302;
    DrawTextBox(dc, L"Virtual processor count", r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = 1190; r.top = 278; r.right = 1235; r.bottom = 318;
    { wchar_t v[48]; wfmt(v, 47, L"%d", g_cfg.cores);
      DrawTextBox(dc, v, r, g_fBtn, COL_ACCENT, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }

    DrawNavIcon(dc, PAGE_HOME, 207, 463, COL_ACCENT);
    r.left = 245; r.top = 439; r.right = 560; r.bottom = 474;
    DrawTextBox(dc, L"Display Resolution", r, g_fLbl, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 475; r.bottom = 507;
    DrawTextBox(dc, L"Lower values can reduce rendering load", r, g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Acceleration badge — WHPX only, nothing to cycle */
    DrawNavIcon(dc, PAGE_CONSOLE, 847, 463, COL_TXT_DIM);
    r.left = 885; r.top = 439; r.right = 1185; r.bottom = 474;
    DrawTextBox(dc, L"Acceleration", r, g_fLbl, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 475; r.bottom = 507;
    DrawTextBox(dc, L"Windows Hypervisor Platform (hardware speed)", r,
                g_fHint, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    FillRRect(dc, 1212, 522, 190, 44, 10, COL_STEPPER, COL_ACCENT);
    DrawDot(dc, 1238, 544, 10, COL_GREEN);
    r.left = 1252; r.top = 524; r.right = 1392; r.bottom = 564;
    DrawTextBox(dc, L"WHPX", r, g_fBtn, COL_TXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    r.left = 170; r.top = 620; r.right = 700; r.bottom = 652;
    DrawTextBox(dc, L"Quick Actions", r, g_fLbl, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = 900; r.right = 1405;
    DrawTextBox(dc, L"Diagnostics", r, g_fLbl, COL_TXT_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    {
        int i;
        for (i = 0; i < BTN_COUNT; ++i) {
            int id = BTN_DEF[i].id;
            if (id != IDB_CLOSE && id != IDB_MINIMIZE && id != IDB_MAXIMIZE &&
                id != IDB_START && id != IDB_REFRESH && id != IDB_RESTART)
                DrawButton(dc, i);
        }
    }
}

static void DrawAbout(HDC dc)
{
    RECT r;
    GradientRRect(dc, 350, 205, 900, 500, 26,
                  RGB(7, 31, 52), RGB(11, 12, 42), RGB(55, 67, 151));
    GradientRRect(dc, 475, 280, 120, 120, 26,
                  RGB(7, 41, 66), RGB(8, 17, 45), RGB(0, 183, 197));
    DrawBrandMark(dc, 535, 340, 42, COL_ACCENT);
    r.left = 635; r.top = 286; r.right = 1160; r.bottom = 344;
    DrawTextBox(dc, L"Alight Motion Portable", r, g_fHero, COL_TXT,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.top = 349; r.bottom = 393;
    DrawTextBox(dc, APP_VERSION, r, g_fBtn, COL_ACCENT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = 475; r.top = 445; r.right = 1200; r.bottom = 490;
    DrawTextBox(dc, L"A lightweight native Windows launcher for the Android runtime.",
                r, g_fHint, COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    r.top = 500; r.bottom = 540;
    DrawTextBox(dc, L"Win32  ·  QEMU  ·  WHPX  ·  ADB", r, g_fHint, COL_TXT_FAINT,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    r.top = 585; r.bottom = 630;
    DrawTextBox(dc, L"Create  ·  Edit  ·  Inspire", r, g_fBtn, COL_TXT_DIM,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

/* ------------------------------------------------------------------ */
/*  Frame painter (backbuffer + dirty-rect blit)                       */
/* ------------------------------------------------------------------ */
static void DrawPageInto(HDC mem)
{
    ULONGLONG now = GetTickCount64();
    int dy = 0;
    DrawBackground(mem);
    DrawTopBar(mem);
    DrawSidebar(mem);
    /* page transition slide (footer + window buttons stay fixed) */
    if (g_pageAnimStart && now < g_pageAnimStart + PAGE_ANIM_MS) {
        double k = (double)(now - g_pageAnimStart) / (double)PAGE_ANIM_MS;
        double e = 1.0 - (1.0 - k) * (1.0 - k) * (1.0 - k);
        dy = (int)((1.0 - e) * 26.0);
    }
    {
        int saved = SaveDC(mem);
        if (dy) SetViewportOrgEx(mem, 0, dy, NULL);
        if (g_page == PAGE_HOME) DrawHome(mem);
        else if (g_page == PAGE_CONSOLE) DrawConsole(mem);
        else if (g_page == PAGE_SETTINGS) DrawSettings(mem);
        else DrawAbout(mem);
        RestoreDC(mem, saved);
    }
    /* footer */
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(20, 45, 75));
        HPEN o = (HPEN)SelectObject(mem, p);
        MoveToEx(mem, 124, 866, NULL); LineTo(mem, WIN_W, 866);
        SelectObject(mem, o); DeleteObject(p);
    }
    DrawDot(mem, 151, 883, 10, g_hProc ? COL_GREEN : COL_ACCENT);
    {
        RECT r = { 170, 870, 560, 896 };
        DrawTextBox(mem, L"Alight Motion Portable   ·   " APP_VERSION, r, g_fHint,
                    COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    {
        RECT r = { 620, 870, 1540, 896 };
        DrawTextBoxRtl(mem, g_tStatus, r, g_fPersian ? g_fPersian : g_fHint,
                       COL_TXT_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    {
        int i;
        for (i = 0; i < BTN_COUNT; ++i)
            if (BTN_DEF[i].id == IDB_CLOSE || BTN_DEF[i].id == IDB_MINIMIZE ||
                BTN_DEF[i].id == IDB_MAXIMIZE)
                DrawButton(mem, i);
    }
}

static void OnPaint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc;
    RECT rc;
    HDC mem;
    int saved;

    SetCheckpoint(L"paint");
    dc = BeginPaint(hwnd, &ps);
    GetClientRect(hwnd, &rc);
    EnsureBackBuffer(dc, WIN_W, WIN_H);
    mem = g_backDC;
    if (!mem) { EndPaint(hwnd, &ps); return; }
    SetBkMode(mem, TRANSPARENT);

    /* clip all drawing to the damaged region: cheap partial repaints */
    saved = SaveDC(mem);
    IntersectClipRect(mem, ps.rcPaint.left, ps.rcPaint.top,
                      ps.rcPaint.right, ps.rcPaint.bottom);
    DrawPageInto(mem);
    RestoreDC(mem, saved);

    if (rc.right == WIN_W && rc.bottom == WIN_H) {
        /* 1:1 — blit only the damaged region */
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top,
               ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
               mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
    } else {
        /* scaled window: stretch only the damaged region */
        double sx = (double)rc.right / (double)WIN_W;
        double sy = (double)rc.bottom / (double)WIN_H;
        int dx = (int)(ps.rcPaint.left * sx);
        int dy = (int)(ps.rcPaint.top * sy);
        int dw = (int)((ps.rcPaint.right - ps.rcPaint.left) * sx) + 1;
        int dh = (int)((ps.rcPaint.bottom - ps.rcPaint.top) * sy) + 1;
        if (dx + dw > rc.right) dw = rc.right - dx;
        if (dy + dh > rc.bottom) dh = rc.bottom - dy;
        if (dw > 0 && dh > 0) {
            SetStretchBltMode(dc, HALFTONE);
            StretchBlt(dc, dx, dy, dw, dh, mem,
                       ps.rcPaint.left, ps.rcPaint.top,
                       ps.rcPaint.right - ps.rcPaint.left,
                       ps.rcPaint.bottom - ps.rcPaint.top, SRCCOPY);
        }
    }
    EndPaint(hwnd, &ps);
}

/* ================================================================== */
/*  Animation engine — 30 ms driver, dirty-rect only                  */
/* ================================================================== */
static BOOL g_animOn = FALSE;

static void DesignToClient(const RECT *d, RECT *c)
{
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) { *c = *d; return; }
    c->left   = MulDiv(d->left,   rc.right,  WIN_W);
    c->top    = MulDiv(d->top,    rc.bottom, WIN_H);
    c->right  = MulDiv(d->right,  rc.right,  WIN_W);
    c->bottom = MulDiv(d->bottom, rc.bottom, WIN_H);
    if (c->right <= c->left)   c->right  = c->left + 1;
    if (c->bottom <= c->top)   c->bottom = c->top + 1;
}

static void RectUnion(RECT *u, const RECT *r)
{
    if (r->left   < u->left)   u->left   = r->left;
    if (r->top    < u->top)    u->top    = r->top;
    if (r->right  > u->right)  u->right  = r->right;
    if (r->bottom > u->bottom) u->bottom = r->bottom;
}

/* Which regions are animating right now (design space). The timer
 * only runs while this returns TRUE -> zero idle CPU cost.          */
static BOOL CollectAnimRect(RECT *u)
{
    BOOL any = FALSE;
    RECT r;
    ULONGLONG now = GetTickCount64();

    if (g_page == PAGE_HOME) {
        /* launch button glow pulse + start spinner */
        r.left = 550; r.top = 386; r.right = 1050; r.bottom = 532;
        if (!any) { *u = r; any = TRUE; } else RectUnion(u, &r);
        if (g_hProc) {
            /* status ring pulse in the runtime card */
            r.left = 295; r.top = 610; r.right = 430; r.bottom = 755;
            RectUnion(u, &r);
        }
    }
    if (g_hProc) {
        /* footer status dot pulse */
        r.left = 135; r.top = 866; r.right = 175; r.bottom = 900;
        if (!any) { *u = r; any = TRUE; } else RectUnion(u, &r);
    }
    if (g_pageAnimStart && now < g_pageAnimStart + PAGE_ANIM_MS) {
        r.left = 124; r.top = 70; r.right = WIN_W; r.bottom = 866;
        if (!any) { *u = r; any = TRUE; } else RectUnion(u, &r);
        if (now >= g_pageAnimStart + PAGE_ANIM_MS) g_pageAnimStart = 0;
    }
    return any;
}

static void AnimTick(HWND hwnd)
{
    RECT u, cr;
    if (CollectAnimRect(&u)) {
        DesignToClient(&u, &cr);
        InvalidateRect(hwnd, &cr, FALSE);
        if (!g_animOn) {
            SetTimer(hwnd, ANIM_TIMER_ID, ANIM_TIMER_MS, NULL);
            g_animOn = TRUE;
        }
    } else {
        if (g_animOn) {
            KillTimer(hwnd, ANIM_TIMER_ID);
            g_animOn = FALSE;
        }
    }
}

/* ================================================================== */
/*  Splash screen — the brand swirl draws itself, then fades away      */
/* ================================================================== */
#define SPLASH_W  520
#define SPLASH_H  420

static HDC      g_splashMem = NULL;
static HBITMAP  g_splashMemBmp = NULL;
static HBITMAP  g_splashMemOld = NULL;

static double SplashEase(double k)
{
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    { double x = 1.0 - k; return 1.0 - x * x * x; }
}

static void RenderSplashBG(HDC dc)
{
    RECT r = { 0, 0, SPLASH_W, SPLASH_H };
    HBRUSH b;
    int x, y;
    b = CreateSolidBrush(RGB(5, 9, 24));
    FillRect(dc, &r, b); DeleteObject(b);
    GradientRect(dc, 0, 0, SPLASH_W, SPLASH_H, RGB(6, 14, 32), RGB(11, 8, 36), GRADIENT_FILL_RECT_H);
    /* soft aurora blobs */
    DrawDot(dc, 70, 400, 260, RGB(6, 28, 40));
    DrawDot(dc, 90, 385, 200, RGB(8, 38, 52));
    DrawDot(dc, 460, 40, 230, RGB(16, 10, 46));
    DrawDot(dc, 445, 55, 170, RGB(24, 14, 62));
    DrawDot(dc, 480, 380, 150, RGB(10, 12, 44));
    /* faint dot grid */
    for (y = 0; y < SPLASH_H; y += 26)
        for (x = 0; x < SPLASH_W; x += 26)
            if (((x * 31 + y * 17) % 97) < 14)
                DrawDot(dc, x + 13, y + 13, 2, RGB(26, 42, 70));
    /* rounded border */
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(26, 46, 76));
        HPEN o = (HPEN)SelectObject(dc, pen);
        HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, 9, 9, SPLASH_W - 9, SPLASH_H - 9, 22, 22);
        SelectObject(dc, ob); SelectObject(dc, o); DeleteObject(pen);
    }
}

static void SplashPaint(HWND hwnd, HDC dc)
{
    ULONGLONG t = GetTickCount64() - g_splashStart;
    RECT r;
    int cx = SPLASH_W / 2, cy = 175;
    double k1, e1, k2, e2, k3, e3, dy;
    if (!g_splashMem) return;
    SetBkMode(g_splashMem, TRANSPARENT);
    /* static bg + animated layers into the splash backbuffer */
    BitBlt(g_splashMem, 0, 0, SPLASH_W, SPLASH_H, g_splashBG, 0, 0, SRCCOPY);
    {
        double pl = 0.5 + 0.5 * sin((t % 1300) * (3.14159265358979 / 650.0));
        int gr = (int)(118 + pl * 10);
        DrawDot(g_splashMem, cx, cy, gr + 44, RGB(5, 20, 30));
        DrawDot(g_splashMem, cx, cy, gr, RGB(7, 32, 46));
        DrawDot(g_splashMem, cx, cy, gr - 26, RGB(9, 40, 54));
    }
    k1 = (double)(t - 150) / 1000.0;
    e1 = SplashEase(k1);
    if (e1 > 0.0)
        DrawBrandSpiral(g_splashMem, cx, cy, 110, e1, COL_ACCENT, COL_PURPLE);

    k2 = (double)(t - 780) / 420.0;
    if (k2 > 0) {
        e2 = SplashEase(k2);
        dy = (1.0 - e2) * 16.0;
        r.left = 60; r.top = (int)(315 + dy); r.right = SPLASH_W - 60; r.bottom = (int)(365 + dy);
        DrawTextBox(g_splashMem, L"Alight Motion", r, g_fSplashT, COL_TXT,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    k3 = (double)(t - 980) / 380.0;
    if (k3 > 0) {
        e3 = SplashEase(k3);
        dy = (1.0 - e3) * 10.0;
        r.left = 60; r.top = (int)(368 + dy); r.right = SPLASH_W - 60; r.bottom = (int)(398 + dy);
        DrawTextBox(g_splashMem, L"Create   ·   Edit   ·   Inspire", r, g_fSplashS,
                    COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    /* slim progress line while the splash finishes */
    if (t > 1100) {
        double p = (t - 1100) / 600.0; if (p > 1) p = 1;
        GradientRRect(g_splashMem, SPLASH_W / 2 - 90, SPLASH_H - 26,
                      (int)(180 * p), 4, 2, COL_ACCENT, COL_PURPLE, RGB(20, 40, 66));
    }
    BitBlt(dc, 0, 0, SPLASH_W, SPLASH_H, g_splashMem, 0, 0, SRCCOPY);
}

static void FinishSplash(void)
{
    if (g_splashDone) return;
    g_splashDone = TRUE;
    if (g_hSplash) {
        DestroyWindow(g_hSplash);
        g_hSplash = NULL;
    }
}

static LRESULT CALLBACK SplashProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_TIMER:
        if (wp == SPLASH_TIMER_ID) {
            ULONGLONG t = GetTickCount64() - g_splashStart;
            int alpha;
            if (t < 300)          alpha = (int)(t * 255 / 300);
            else if (t < 1600)    alpha = 255;
            else                  alpha = (int)(255 * (1900 - t) / 300);
            if (alpha < 0) alpha = 0;
            if (alpha > 255) alpha = 255;
            SetLayeredWindowAttributes(hwnd, 0, (BYTE)alpha, LWA_ALPHA);
            if (t >= 1900) { FinishSplash(); return 0; }
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
    case WM_KEYDOWN:
        FinishSplash();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        SplashPaint(hwnd, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd, SPLASH_TIMER_ID);
        if (g_splashMem) {
            if (g_splashMemOld) SelectObject(g_splashMem, g_splashMemOld);
            if (g_splashMemBmp) DeleteObject(g_splashMemBmp);
            DeleteDC(g_splashMem);
        }
        g_splashMem = NULL; g_splashMemBmp = NULL; g_splashMemOld = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void RunSplash(HINSTANCE hInst)
{
    WNDCLASSEXW wc;
    MSG msg;
    HDC wdc;
    int sx, sy;

    SetCheckpoint(L"splash");
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SplashProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"AMPSplash6";
    RegisterClassExW(&wc);

    /* pre-render the static splash artwork + frame buffer */
    wdc = GetDC(NULL);
    g_splashBG = CreateCompatibleDC(wdc);
    g_splashBGBmp = CreateCompatibleBitmap(wdc, SPLASH_W, SPLASH_H);
    g_splashBGOld = (HBITMAP)SelectObject(g_splashBG, g_splashBGBmp);
    RenderSplashBG(g_splashBG);
    g_splashMem = CreateCompatibleDC(wdc);
    g_splashMemBmp = CreateCompatibleBitmap(wdc, SPLASH_W, SPLASH_H);
    g_splashMemOld = (HBITMAP)SelectObject(g_splashMem, g_splashMemBmp);
    ReleaseDC(NULL, wdc);

    sx = (GetSystemMetrics(SM_CXSCREEN) - SPLASH_W) / 2;
    sy = (GetSystemMetrics(SM_CYSCREEN) - SPLASH_H) / 2 - 50;
    if (sy < 16) sy = 16;

    g_splashStart = GetTickCount64();
    g_hSplash = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                L"AMPSplash6", L"", WS_POPUP,
                                sx, sy, SPLASH_W, SPLASH_H,
                                NULL, NULL, hInst, NULL);
    if (!g_hSplash) {
        g_splashDone = TRUE;   /* splash unavailable -> skip straight to the UI */
        return;
    }
    SetLayeredWindowAttributes(g_hSplash, 0, 0, LWA_ALPHA);
    SetTimer(g_hSplash, SPLASH_TIMER_ID, SPLASH_TIMER_MS, NULL);
    ShowWindow(g_hSplash, SW_SHOW);
    UpdateWindow(g_hSplash);
    /* modal splash loop */
    while (!g_splashDone && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

/* ================================================================== */
/*  Actions                                                            */
/* ================================================================== */
static void OnStartClicked(void)
{
    if (g_hProc) { StopRuntime(); return; }
    if (!FileExistsW_(g_diskPath)) {
        int r = MessageBoxW(g_hWnd,
            L"اجرای اول:\n"
            L"· دیسک مجازی اندروید ساخته می‌شود.\n"
            L"· اندروید از ISO بوت می‌شود.\n"
            L"· Alight Motion نصب و باز می‌شود.\n\n"
            L"ادامه می‌دهی؟",
            L"اجرای اول", MB_YESNO | MB_ICONINFORMATION);
        if (r != IDYES) return;
        if (!FileExistsW_(g_isoPath)) {
            MessageBoxW(g_hWnd, L"فایل ISO اندروید در Runtime\\Android پیدا نشد.",
                        L"ISO موجود نیست", MB_ICONWARNING | MB_OK);
            return;
        }
        if (!CreateAndroidDisk()) return;
    }
    StartRuntime(FALSE);
}

static void OnBtn(int id)
{
    switch (id) {
    case IDB_CLOSE:
        SendMessageW(g_hWnd, WM_CLOSE, 0, 0);
        break;
    case IDB_MINIMIZE:
        ShowWindow(g_hWnd, SW_MINIMIZE);
        break;
    case IDB_MAXIMIZE: {
        static BOOL maximized = FALSE;
        static RECT restoreRect = { 0, 0, 0, 0 };
        if (!maximized) {
            GetWindowRect(g_hWnd, &restoreRect);
            SetWindowPos(g_hWnd, NULL, 0, 0,
                         GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            maximized = TRUE;
        } else {
            int rw = restoreRect.right - restoreRect.left;
            int rh = restoreRect.bottom - restoreRect.top;
            if (rw <= 0 || rh <= 0) { rw = WIN_W; rh = WIN_H; }
            SetWindowPos(g_hWnd, NULL, restoreRect.left, restoreRect.top, rw, rh,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            maximized = FALSE;
        }
        break;
    }
    case IDB_START:
        OnStartClicked();
        break;
    case IDB_RAM_M:
        g_cfg.ramMB -= 256; if (g_cfg.ramMB < 1024) g_cfg.ramMB = 1024; SaveOptions(); break;
    case IDB_RAM_P:
        g_cfg.ramMB += 256; if (g_cfg.ramMB > 4096) g_cfg.ramMB = 4096; SaveOptions(); break;
    case IDB_CPU_M:
        g_cfg.cores = 1; SaveOptions(); break;
    case IDB_CPU_P:
        g_cfg.cores = 2; SaveOptions(); break;
    case IDB_RES: {
        static const wchar_t *list[] = { L"1280x720", L"1024x576", L"960x540", L"800x450" };
        int k, cur = 0;
        for (k = 0; k < 4; ++k) if (lstrcmpiW(g_cfg.resolution, list[k]) == 0) { cur = k; break; }
        wcsncpy(g_cfg.resolution, list[(cur + 1) % 4], 31); g_cfg.resolution[31] = 0;
        SaveOptions(); break;
    }
    case IDB_DATA: {
        wchar_t p[MAX_PATH];
        wfmt(p, MAX_PATH, L"%ls\\Data", g_baseDir); OpenFolder(p); break;
    }
    case IDB_LOGS:
        OpenFolder(g_logDir); break;
    case IDB_HELP:
        if (g_helpPath[0]) ShellOpenFile(g_helpPath);
        else OpenFolder(g_logDir);
        break;
    case IDB_DEBUG:
        g_cfg.debugMode = g_cfg.debugMode ? 0 : 1;
        SaveOptions();
        LogW_(g_cfg.debugMode ? L"DebugMode -> 1 (guest_errors on)" : L"DebugMode -> 0");
        break;
    case IDB_REFRESH:
        RefreshConsoleText();
        break;
    case IDB_RESTART:
        if (g_hProc) StopRuntime();
        StartRuntime(FALSE);
        break;
    }
    InvalidateRect(g_hWnd, NULL, FALSE);
    AnimTick(g_hWnd);
}

static void UpdateHover(POINT pt)
{
    int i, hit = HitButton(pt), nav = HitNav(pt);
    BOOL changed = (nav != g_hoverNav);
    if (changed) g_hoverNav = nav;
    for (i = 0; i < BTN_COUNT; ++i) {
        BOOL inside = (i == hit);
        if (g_btns[i].hover != inside) {
            RECT r, cr;
            g_btns[i].hover = inside;
            changed = TRUE;
            /* dirty-rect only: the button plus its glow margin */
            r.left = g_btns[i].x - 16; r.top = g_btns[i].y - 16;
            r.right = g_btns[i].x + g_btns[i].w + 16;
            r.bottom = g_btns[i].y + g_btns[i].h + 16;
            DesignToClient(&r, &cr);
            InvalidateRect(g_hWnd, &cr, FALSE);
        }
    }
    if (nav >= 0) {
        RECT r = { 0, 0, 124, WIN_H }, cr;
        DesignToClient(&r, &cr);
        InvalidateRect(g_hWnd, &cr, FALSE);
    }
    if (changed && g_page != PAGE_HOME) InvalidateRect(g_hWnd, NULL, FALSE);
}

/* ================================================================== */
/*  WndProc                                                            */
/* ================================================================== */
static POINT ToDesignPoint(HWND hwnd, POINT pt)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    if (rc.right > 0) pt.x = MulDiv(pt.x, WIN_W, rc.right);
    if (rc.bottom > 0) pt.y = MulDiv(pt.y, WIN_H, rc.bottom);
    return pt;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        pt = ToDesignPoint(hwnd, pt);
        if (pt.y >= 0 && pt.y < 70) {
            int hit = HitButton(pt);
            if (hit < 0 || (BTN_DEF[hit].id != IDB_CLOSE &&
                            BTN_DEF[hit].id != IDB_MINIMIZE &&
                            BTN_DEF[hit].id != IDB_MAXIMIZE))
                return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        TRACKMOUSEEVENT tme;
        pt = ToDesignPoint(hwnd, pt);
        UpdateHover(pt);
        tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd; tme.dwHoverTime = 0;
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: {
        int i; BOOL changed = (g_hoverNav != -1);
        g_hoverNav = -1;
        for (i = 0; i < BTN_COUNT; ++i) {
            if (g_btns[i].hover) { g_btns[i].hover = FALSE; changed = TRUE; }
        }
        if (changed) InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit;
        pt = ToDesignPoint(hwnd, pt);
        hit = HitButton(pt);
        if (hit >= 0) {
            g_btns[hit].down = TRUE;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit, nav, i;
        pt = ToDesignPoint(hwnd, pt);
        hit = HitButton(pt);
        nav = HitNav(pt);
        ReleaseCapture();
        for (i = 0; i < BTN_COUNT; ++i) g_btns[i].down = FALSE;
        if (hit >= 0) {
            OnBtn(BTN_DEF[hit].id);
        } else if (nav >= 0) {
            g_page = nav;
            g_hoverNav = nav;
            if (g_page == PAGE_CONSOLE) RefreshConsoleText();
            g_pageAnimStart = GetTickCount64();
            InvalidateRect(hwnd, NULL, FALSE);
            AnimTick(hwnd);
        } else {
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == ANIM_TIMER_ID) {
            AnimTick(hwnd);
            return 0;
        }
        {
            wchar_t line[160];
            BOOL changed = FALSE;
            SetCheckpoint(L"timer");
            if (g_hProc) {
                DWORD code = 0;
                TrackBootProgress();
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
                    if (wasInstall) {
                        g_installMode = FALSE;
                        LogW_(L"Install session ended");
                        SetStatus(L"پایان نصب — دوباره Launch بزنید تا اندروید اجرا شود");
                        SetInfo(L"");
                    } else if (life < 10000 && code != 0) {
                        /* WHPX ONLY: no TCG fallback — show the fix guide */
                        MessageBoxW(g_hWnd,
                            L"اندروید با WHPX شروع نشد (QEMU سریع خارج شد).\n\n"
                            L"چک‌لیست:\n"
                            L"۱) Control Panel → Programs → Turn Windows features on or off\n"
                            L"    گزینهٔ «Windows Hypervisor Platform» فعال باشد.\n"
                            L"۲) بعد از تغییر Windows Features حتماً ویندوز را ری‌استارت کن.\n"
                            L"۳) اگر خطای «hv: lookup failed» دیدی، WHPX نصب نیست.\n"
                            L"۴) جزئیات بیشتر: Logs\\qemu-console.log و Logs\\launcher.log",
                            L"WHPX در دسترس نیست", MB_ICONWARNING | MB_OK);
                        SetStatus(L"اجرای WHPX ناموفق بود (کد %ls) — راهنما را ببین", g_lastExit);
                        SetInfo(L"");
                    } else {
                        SetStatus(L"متوقف (کد خروج %ls) — برای اجرای دوباره Launch بزنید", g_lastExit);
                        SetInfo(L"");
                    }
                    changed = TRUE;
                } else {
                    SampleRuntime();
                    changed = TRUE;
                }
            }
            if (g_page == PAGE_CONSOLE && GetTickCount64() - g_lastConsoleRefresh >= 2000) {
                RefreshConsoleText();
                changed = TRUE;
            }
            AnimTick(hwnd);
            if (changed) InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
    case WM_APP_ADB:
        InterlockedExchange(&g_adbPhase, (LONG)wp);
        SetStatus(L"%ls", AdbPhaseText((LONG)wp));
        InvalidateRect(hwnd, NULL, FALSE);
        AnimTick(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_PAINT:
        OnPaint(hwnd);
        return 0;
    case WM_CLOSE:
        if (g_hProc) {
            if (MessageBoxW(hwnd,
                    L"اندروید در حال اجراست. Runtime متوقف و لانچر بسته شود؟",
                    L"خروج", MB_YESNO | MB_ICONQUESTION) == IDNO)
                return 0;
            StopRuntime();
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_hProc) StopRuntime();
        KillTimer(hwnd, TIMER_ID);
        if (g_animOn) { KillTimer(hwnd, ANIM_TIMER_ID); g_animOn = FALSE; }
        DestroyBackBuffer();
        DestroyBackgroundBitmap();
        if (g_fTitle) DeleteObject(g_fTitle);
        if (g_fBig) DeleteObject(g_fBig);
        if (g_fBtn) DeleteObject(g_fBtn);
        if (g_fLbl) DeleteObject(g_fLbl);
        if (g_fHint) DeleteObject(g_fHint);
        if (g_fVal) DeleteObject(g_fVal);
        if (g_fHero) DeleteObject(g_fHero);
        if (g_fPage) DeleteObject(g_fPage);
        if (g_fMono) DeleteObject(g_fMono);
        if (g_fPersian) DeleteObject(g_fPersian);
        if (g_fSplashT) DeleteObject(g_fSplashT);
        if (g_fSplashS) DeleteObject(g_fSplashS);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ================================================================== */
/*  Entry                                                              */
/* ================================================================== */
/* Modular resources: the Persian font is loaded from App\fonts (external
 * file, keeps the EXE small). Falls back to Segoe UI silently.        */
static void LoadAppFonts(void)
{
    wchar_t path[MAX_PATH];
    wfmt(path, MAX_PATH, L"%ls\\App\\fonts\\Vazirmatn-Regular.ttf", g_baseDir);
    if (FileExistsW_(path)) AddFontResourceExW(path, FR_PRIVATE, NULL);
    wfmt(path, MAX_PATH, L"%ls\\App\\fonts\\Vazirmatn-Bold.ttf", g_baseDir);
    if (FileExistsW_(path)) AddFontResourceExW(path, FR_PRIVATE, NULL);
}

static void MakeFonts(void)
{
    g_fTitle = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fBig   = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fBtn   = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fLbl   = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fHint  = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fVal   = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fHero  = CreateFontW(-43, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fPage  = CreateFontW(-30, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fMono  = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           FIXED_PITCH | FF_MODERN, L"Consolas");
    g_fPersian = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Vazirmatn");
    g_fSplashT = CreateFontW(-36, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fSplashS = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int show)
{
    WNDCLASSEXW wc;
    MSG msg;
    wchar_t exePath[MAX_PATH];
    wchar_t *slash;
    int cx, cy, i;
    HANDLE mutex;
    HMODULE dwm;
    static const int DWMWA_WINDOW_CORNER_PREFERENCE_ = 33;
    int pref = 2;

    (void)hPrev; (void)cmdLine; (void)show;

    SetUnhandledExceptionFilter(CrashFilter);

    mutex = CreateMutexW(NULL, TRUE, L"AlightMotionPortable_v6_Instance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND prev = FindWindowW(L"AlightMotionPortableWnd6", NULL);
        if (prev) {
            if (IsIconic(prev)) ShowWindow(prev, SW_RESTORE);
            SetForegroundWindow(prev);
        }
        CloseHandle(mutex);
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
    SetCheckpoint(L"config");
    ReadConfig();
    ResolveHelpPath();
    { SYSTEM_INFO si; GetSystemInfo(&si); g_hostCores = (int)si.dwNumberOfProcessors; if (g_hostCores < 1) g_hostCores = 1; }
    SetCheckpoint(L"fonts");
    LoadAppFonts();
    MakeFonts();
    SetCheckpoint(L"bg");
    LoadBackgroundBitmap();

    for (i = 0; i < BTN_COUNT; ++i) {
        g_btns[i].kind = BTN_DEF[i].kind;
        g_btns[i].x = BTN_DEF[i].x; g_btns[i].y = BTN_DEF[i].y;
        g_btns[i].w = BTN_DEF[i].w; g_btns[i].h = BTN_DEF[i].h;
        g_btns[i].hover = FALSE; g_btns[i].down = FALSE;
    }

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, (LPCWSTR)(INT_PTR)1);
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"AlightMotionPortableWnd6";
    if (!RegisterClassExW(&wc)) return 1;

    {
        int screenW = GetSystemMetrics(SM_CXSCREEN);
        int screenH = GetSystemMetrics(SM_CYSCREEN);
        int viewW = WIN_W;
        int viewH = WIN_H;

        /* keep the 16:9 design intact on displays smaller than 1600x900 */
        if (screenW < WIN_W || screenH < WIN_H) {
            if ((long long)screenW * WIN_H <= (long long)screenH * WIN_W) {
                viewW = screenW;
                viewH = MulDiv(WIN_H, viewW, WIN_W);
            } else {
                viewH = screenH;
                viewW = MulDiv(WIN_W, viewH, WIN_H);
            }
        }
        cx = (screenW - viewW) / 2;
        cy = (screenH - viewH) / 2;
        SetCheckpoint(L"main-create");
        g_hWnd = CreateWindowExW(WS_EX_APPWINDOW, L"AlightMotionPortableWnd6", APP_TITLE,
                                 WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                                 cx, cy, viewW, viewH,
                                 NULL, NULL, hInst, NULL);
    }
    if (!g_hWnd) return 2;

    dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm) {
        typedef HRESULT (WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);
        DwmSetAttrFn fn = (DwmSetAttrFn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        if (fn) fn(g_hWnd, (DWORD)DWMWA_WINDOW_CORNER_PREFERENCE_, (LPCVOID)&pref, sizeof(pref));
    }

    RefreshConsoleText();
    SetInfo(L"Android runtime · WHPX");

    /* animated intro first, then the launcher appears */
    RunSplash(hInst);

    SetCheckpoint(L"main-show");
    SetTimer(g_hWnd, TIMER_ID, TIMER_MS, NULL);
    g_pageAnimStart = GetTickCount64();   /* entrance slide */
    ShowWindow(g_hWnd, SW_SHOW);
    UpdateWindow(g_hWnd);
    AnimTick(g_hWnd);

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return (int)msg.wParam;
}
