/*
 *  Alight Motion Portable  —  Native Win32 Launcher  v0.7.0
 *  --------------------------------------------------------
 *  Dependency-free launcher for the bundled QEMU + Android runtime.
 *  No .NET, no frameworks, no admin rights required.
 *
 *  v0.7.0 (full UI rebuild, matching the approved neon reference):
 *      - COMPLETE UI REBUILD: new neon design (cyan/violet waves, glass
 *        cards, pill buttons) drawn from scratch. NOTHING is taken from
 *        the old user-made v0.5.x panel.
 *      - UNIFORM SCALING: the whole UI is designed on a 1600x900 canvas
 *        and scaled with ONE factor, so circles stay circles and text
 *        never stretches. The old non-uniform stretch (dirty/distorted
 *        rendering on 1366x768 screens) is gone.
 *      - WINDOWED, NOT LOCKED FULLSCREEN: the launcher opens as a normal
 *        floating window (~82% of the screen), resizable on all edges,
 *        with a real minimize / maximize / restore behavior.
 *      - REAL APP ICON: the genuine Alight Motion swirl was recovered
 *        and cleaned (transparent corners). It is embedded as the EXE
 *        icon and used as the hero/logo artwork (Assets\app_icon.bin).
 *      - NUNITO FONT: bundled in App\fonts (Regular/SemiBold/Bold/
 *        ExtraBold), loaded privately; Segoe UI fallback; Vazirmatn is
 *        still used for the Persian status line.
 *      - ANIMATED EVERYTHING, ZERO IDLE COST: animated splash (icon pops
 *        in with an overshoot + ring sweep), page slide transitions,
 *        hover glow easing, pulsing status dots, floating hero icon,
 *        launch spinner. All dirty-rect based; the animation timer
 *        kills itself when nothing moves.
 *      - RUNTIME FIX (the "only logs, never launches" bug): the kernel
 *        boot path attached the ISO as the FIRST virtio disk, so it
 *        became /dev/block/vda while the guest cmdline still said
 *        DATA=/dev/block/vda -> /data was the READONLY ISO, never
 *        mounted -> keystore/zygote aborted in a loop and Android never
 *        finished booting. DATA now resolves to vdb (kernel path) or
 *        vda (plain -cdrom fallback).
 *      - APK PATH FIX: the app is looked up in App\ (App\AlightMotion.apk
 *        first), with probing + a clear log line; the old default
 *        pointed into Data\APK\ which does not exist in the bundle.
 *      - WHPX ONLY. There is no TCG path anywhere.
 *      - Crash guard kept: unhandled exceptions append code + address +
 *        faulting module + last checkpoint to Logs\crash.log.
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
#include <math.h>
#include <stdarg.h>

#include <wingdi.h>

/* ------------------------------------------------------------------ */
/*  Constants                                                          */
/* ------------------------------------------------------------------ */
#define APP_TITLE      L"Alight Motion Portable"
#define APP_VERSION    L"v0.7.2"
#define WIN_W          1600
#define WIN_H          900

#define TIMER_ID         1        /* 1 s status / exit watcher            */
#define ANIM_TIMER_ID    2        /* 33 ms animation heartbeat            */
#define SPLASH_TIMER_ID  3        /* splash heartbeat                     */
#define TIMER_MS         1000
#define ANIM_TIMER_MS    33

#define WM_APP_ADB   (WM_APP + 7)

/* control ids */
#define IDB_CLOSE      1
#define IDB_MAXIMIZE   2
#define IDB_MINIMIZE   3
#define IDB_START      4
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
#define IDB_IDLEPOLL   16
#define IDB_LOGS2      21   /* console page: Open Logs (own rect) */
#define IDB_HELP2      22   /* about page: Open Help (own rect)   */
#define IDB_NAV_HOME    17
#define IDB_NAV_CONSOLE 18
#define IDB_NAV_SETTINGS 19
#define IDB_NAV_ABOUT   20

enum { PAGE_HOME, PAGE_CONSOLE, PAGE_SETTINGS, PAGE_ABOUT };
enum { K_CLOSE, K_MAX, K_MIN, K_PRIMARY, K_STEPPER, K_CYCLE, K_PILL, K_TOGGLE };

/* Neon palette (the approved reference artwork) */
#define COL_BG0       RGB(4, 7, 18)
#define COL_BG1       RGB(10, 14, 34)
#define COL_CARD      RGB(11, 18, 38)
#define COL_CARD_HI   RGB(16, 27, 54)
#define COL_CARD_BRD  RGB(38, 62, 102)
#define COL_TERMINAL  RGB(6, 10, 24)
#define COL_TXT       RGB(238, 243, 255)
#define COL_TXT_DIM   RGB(158, 172, 205)
#define COL_TXT_FAINT RGB(104, 122, 158)
#define COL_CYAN      RGB(34, 224, 214)
#define COL_CYAN_HI   RGB(90, 247, 236)
#define COL_CYAN_DK   RGB(10, 92, 96)
#define COL_BLUE      RGB(34, 197, 240)
#define COL_PURPLE    RGB(138, 84, 255)
#define COL_PURPLE_HI RGB(172, 128, 255)
#define COL_GREEN     RGB(46, 213, 137)
#define COL_GREEN_DK  RGB(17, 78, 56)
#define COL_AMBER     RGB(246, 184, 76)
#define COL_RED       RGB(255, 92, 112)

/* ------------------------------------------------------------------ */
/*  Types                                                              */
/* ------------------------------------------------------------------ */
typedef struct {
    int  kind;
    int  x, y, w, h;      /* design coords (1600x900 canvas) */
    BOOL hover, down;
    float glow;           /* animated hover glow 0..1 */
} Btn;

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
    wchar_t  kernelFile[96];
    wchar_t  initrdFile[96];
    int      debugMode;        /* 0 | 1 */
} Config;

typedef struct {
    int         id, page;
    int         x, y, w, h;
    const wchar_t *label;
    BOOL        active;
    float       glow;
} NavItem;

/* ------------------------------------------------------------------ */
/*  Globals                                                            */
/* ------------------------------------------------------------------ */
static HINSTANCE g_hInst;
static HWND      g_hWnd;
static HFONT     g_fTitle, g_fNav, g_fHero, g_fTag, g_fBig, g_fBtn;
static HFONT     g_fCard, g_fCardBig, g_fBody, g_fLbl, g_fVal, g_fPage;
static HFONT     g_fMono, g_fPersian, g_fPill, g_fSplashW, g_fSplashT;
static int       g_page = PAGE_HOME;
static int       g_hoverNav = -1;

static wchar_t   g_consoleText[10000] = L"No logs yet. Launch Android to see runtime output here.";
static ULONGLONG g_lastConsoleRefresh = 0;

/* backbuffer + baked background */
static HDC       g_backDC = NULL;
static HBITMAP   g_backBmp = NULL;
static HBITMAP   g_backOldBmp = NULL;
static int       g_backW = 0, g_backH = 0;
static HDC       g_bgDC = NULL;
static HBITMAP   g_bgBmp = NULL;
static HBITMAP   g_bgOldBmp = NULL;

/* uniform design->client transform */
static float     g_sc = 1.0f;
static int       g_ox = 0, g_oy = 0;
static float     g_scFont = 0.0f;   /* last scale fonts were built for */

/* window state */
static BOOL      g_maximized = FALSE;
static RECT      g_restoreRect = { 0, 0, 0, 0 };

/* splash */
static HWND      g_hSplash = NULL;
static ULONGLONG g_splashStart = 0;
static BOOL      g_splashDone = FALSE;
static HDC       g_splashMem = NULL;
static HBITMAP   g_splashMemBmp = NULL;
static HBITMAP   g_splashMemOld = NULL;
static HDC       g_splashBG = NULL;
static HBITMAP   g_splashBGBmp = NULL;
static HBITMAP   g_splashBGOld = NULL;
static HDC       g_heroDC = NULL;      /* pre-composited tile + swirl */
static HBITMAP   g_heroBmp = NULL;
static HBITMAP   g_heroOldBmp = NULL;
static int       g_heroW = 0, g_heroH = 0;

/* glow sprites */
static HDC       g_glowCyanDC = NULL;
static HBITMAP   g_glowCyanBmp = NULL, g_glowCyanOld = NULL;
static HDC       g_glowPurpleDC = NULL;
static HBITMAP   g_glowPurpleBmp = NULL, g_glowPurpleOld = NULL;
static HDC       g_glowGreenDC = NULL;
static HBITMAP   g_glowGreenBmp = NULL, g_glowGreenOld = NULL;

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
static int    g_idlePoll = 0;

static HANDLE       g_hProc   = NULL;
static DWORD        g_pid     = 0;
static ULONGLONG    g_startTick = 0;
static BOOL         g_installMode  = FALSE;
static wchar_t      g_lastExit[32]   = L"";

/* adb worker */
static volatile LONG g_adbPhase = 0;  /* 1 conn 2 boot 3 check 4 install 5 launch 6 done 7 no-launch 99 fail */
static HANDLE        g_adbThread = NULL;
static wchar_t       g_adbError[320] = L"";  /* real failure text shown in the status bar */

/* metrics */
static ULONGLONG g_lastK = 0, g_lastU = 0, g_lastTick2 = 0;
static double    g_cpuPct = 0.0;
static SIZE_T    g_ramBytes = 0, g_ramPeak = 0;

/* status text (Persian, drawn RTL) */
static wchar_t g_tStatus[240] = L"متوقف — برای شروع، Launch را بزنید";
static wchar_t g_tInfo[160]   = L"";

/* boot progress / stall tracking */
static LONGLONG     g_serialSize = 0;
static ULONGLONG    g_serialLastChange = 0;
static BOOL         g_stallWarned = FALSE;
static int          g_bootStage = 0;
static wchar_t      g_lastSerialLine[220] = L"";

/* crash guard */
static wchar_t      g_checkpoint[128] = L"init";
static BOOL         g_animOn = FALSE;
static ULONGLONG    g_pageAnimStart = 0;
static ULONGLONG    g_bootAnimStart = 0;
static int          g_bgW = 0, g_bgH = 0;
static ULONGLONG    g_entranceStart = 0;

/* forward decls (defined in the UI section) */
static void DesignToClient(const RECT *dr, RECT *cr);
static void AnimTick(HWND hwnd);

/* AlphaBlend is loaded dynamically so the link never breaks */
typedef BOOL (WINAPI *ALPHABLEND_FN)(HDC, int, int, int, int, HDC,
                                     int, int, int, int, BLENDFUNCTION);
static ALPHABLEND_FN pAlphaBlend = NULL;

/* ------------------------------------------------------------------ */
/*  Buttons + nav layout (1600x900 design canvas)                      */
/* ------------------------------------------------------------------ */
static const struct { int id, kind, x, y, w, h; } BTN_DEF[] = {
    { IDB_CLOSE,    K_CLOSE,   1532,  14,  44, 36 },
    { IDB_MAXIMIZE, K_MAX,     1484,  14,  44, 36 },
    { IDB_MINIMIZE, K_MIN,     1436,  14,  44, 36 },
    { IDB_START,    K_PRIMARY,  570, 414, 460, 66 },
    { IDB_RAM_M,    K_STEPPER,  215, 292,  44, 44 },
    { IDB_RAM_P,    K_STEPPER,  545, 292,  44, 44 },
    { IDB_CPU_M,    K_STEPPER,  875, 292,  44, 44 },
    { IDB_CPU_P,    K_STEPPER, 1205, 292,  44, 44 },
    { IDB_DEBUG,    K_TOGGLE,   200, 505, 225,  44 },
    { IDB_IDLEPOLL, K_TOGGLE,   515, 505, 225,  44 },
    { IDB_RES,      K_CYCLE,    975, 505, 280,  44 },
    { IDB_DATA,     K_PILL,     165, 640, 200,  48 },
    { IDB_LOGS,     K_PILL,     385, 640, 200,  48 },
    { IDB_HELP,     K_PILL,     605, 640, 200,  48 },
    { IDB_RESTART,  K_PILL,    1060, 108, 160,  44 },
    { IDB_LOGS2,    K_PILL,    1240, 108, 160,  44 },
    { IDB_REFRESH,  K_PILL,    1420, 108, 160,  44 },
    { IDB_HELP2,    K_PILL,     725, 625, 150,  44 },
};
#define BTN_COUNT (int)(sizeof(BTN_DEF) / sizeof(BTN_DEF[0]))
static Btn g_btns[BTN_COUNT];

static NavItem NAV[] = {
    { IDB_NAV_HOME,     PAGE_HOME,     20, 108, 108, 78, L"Home",     FALSE, 0 },
    { IDB_NAV_CONSOLE,  PAGE_CONSOLE,  20, 206, 108, 78, L"Console",  FALSE, 0 },
    { IDB_NAV_SETTINGS, PAGE_SETTINGS, 20, 304, 108, 78, L"Settings", FALSE, 0 },
    { IDB_NAV_ABOUT,    PAGE_ABOUT,    20, 402, 108, 78, L"About",    FALSE, 0 },
};
#define NAV_COUNT (int)(sizeof(NAV) / sizeof(NAV[0]))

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
 * The faulting module + offset is resolved too (e.g. gdi32.dll+0x1234). */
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

/* Run a console tool hidden, capture combined stdout+stderr (ANSI). */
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
    CloseHandle(wr);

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
    return TRUE;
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
    /* the bundle ships the app inside App\ — not Data\APK\ */
    GetPrivateProfileStringW(L"android", L"ApkFile", L"App\\AlightMotion.apk", buf, 159, g_iniPath);
    wcsncpy(g_cfg.apkFile, buf, 159); g_cfg.apkFile[159] = 0;
    GetPrivateProfileStringW(L"android", L"KernelFile", L"kernel", buf, 95, g_iniPath);
    wcsncpy(g_cfg.kernelFile, buf, 95); g_cfg.kernelFile[95] = 0;
    GetPrivateProfileStringW(L"android", L"InitrdFile", L"initrd.img", buf, 95, g_iniPath);
    wcsncpy(g_cfg.initrdFile, buf, 95); g_cfg.initrdFile[95] = 0;
    g_cfg.debugMode = (int)GetPrivateProfileIntW(L"runtime", L"DebugMode", 0, g_iniPath);
    g_idlePoll      = (int)GetPrivateProfileIntW(L"runtime", L"IdlePoll", 0, g_iniPath);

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

/* The user's bundle keeps the app in App\. Probe the known locations and
 * log the result, so "the app is never found" is visible in the logs.  */
static void ResolveApk(void)
{
    static const wchar_t *CAND[] = {
        L"App\\AlightMotion.apk",
        L"App\\alight-motion.apk",
        L"App\\Alight Motion.apk",
        L"Data\\APK\\AlightMotion.apk",
        L"Data\\APK\\alight-motion.apk",
    };
    wchar_t p[MAX_PATH], old[MAX_PATH];
    int i;
    if (FileExistsW_(g_apkPath)) { LogW_(L"APK found (settings)"); return; }
    wcsncpy(old, g_apkPath, MAX_PATH - 1); old[MAX_PATH - 1] = 0;
    for (i = 0; i < 5; ++i) {
        wfmt(p, MAX_PATH, L"%ls\\%ls", g_baseDir, CAND[i]);
        if (FileExistsW_(p)) {
            wcsncpy(g_apkPath, p, MAX_PATH - 1); g_apkPath[MAX_PATH - 1] = 0;
            LogW_(L"APK auto-detected");
            return;
        }
    }
    /* last resort: any *.apk directly inside App\ */
    wfmt(p, MAX_PATH, L"%ls\\App\\*.apk", g_baseDir);
    {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(p, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            wfmt(g_apkPath, MAX_PATH, L"%ls\\App\\%ls", g_baseDir, fd.cFileName);
            FindClose(h);
            LogW_(L"APK auto-detected (first *.apk in App)");
            return;
        }
    }
    wfmt(p, MAX_PATH, L"APK NOT FOUND: %ls", old);
    LogW_(p);
}

static void ResolveHelpPath(void)
{
    wfmt(g_helpPath, MAX_PATH, L"%ls\\Help.html", g_baseDir);
    if (FileExistsW_(g_helpPath)) return;
    wfmt(g_helpPath, MAX_PATH, L"%ls\\Help.txt", g_baseDir);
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
    WritePrivateProfileStringW(L"runtime", L"IdlePoll", g_idlePoll ? L"1" : L"0", g_iniPath);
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
    if (p) { *x = _wtoi(g_cfg.resolution); *y = _wtoi(p + 1); }
    if (*x < 400 || *x > 3840) *x = 1280;
    if (*y < 240 || *y > 2160) *y = 720;
}

static const wchar_t *AdbPhaseText(LONG ph)
{
    switch (ph) {
    case 1:  return L"در حال اتصال به Android (adb) ...";
    case 2:  return L"در انتظار بوت کامل Android ...";
    case 3:  return L"بررسی نصب Alight Motion ...";
    case 4:  return L"در حال نصب Alight Motion — این مرحله چند دقیقه طول می‌کشد ...";
    case 5:  return L"در حال باز کردن Alight Motion ...";
    case 6:  return L"Alight Motion اجرا شد — موفق باشی!";
    case 7:  return L"برنامه نصب شد ولی خودکار باز نشد — داخل اندروید از منو اجرایش کن";
    case 8:  return L"فعال‌سازی ترجمهٔ ARM (Native Bridge) — ممکن است چند دقیقه طول بکشد ...";
    case 98: return L"ترجمهٔ ARM فعال شد — اندروید باید یک بار ری‌استارت شود؛ Launch را دوباره بزنید";
    case 99: return g_adbError[0] ? g_adbError
                                  : L"اتصال adb ناموفق بود — Runtime هنوز بوت نشده؟";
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

/* Build the full QEMU command line.
 * IMPORTANT (v0.7.0): with the kernel/initrd boot path the ISO is the
 * FIRST virtio disk -> the writable data disk is vdb.  The old cmdline
 * said DATA=/dev/block/vda which pointed at the READONLY ISO, so /data
 * never mounted and Android crash-looped forever (keystore/zygote).   */
static void BuildCommand(wchar_t *cmd, size_t cmdLen)
{
    wchar_t base[3072], bootPart[900], dbgPart[MAX_PATH + 95];
    wchar_t append[520], vga[80];
    int xres, yres;
    BOOL useKernel;
    const wchar_t *dataDev;

    ParseResolution(&xres, &yres);
    useKernel = (FileExistsW_(g_kernelPath) && FileExistsW_(g_initrdPath) && g_isoPath[0]);
    dataDev = useKernel ? L"/dev/block/vdb" : L"/dev/block/vda";

    if (xres != 1280 || yres != 720)
        wfmt(vga, 79, L"-device VGA,edid=on,xres=%d,yres=%d ", xres, yres);
    else
        wcsncpy(vga, L"-device VGA,edid=on ", 79), vga[79] = 0;

    /* Anti-freeze set for the WHPX silent hang after "ueventd":
     *  - loglevel=7 + both consoles: full guest log, always
     *  - androidboot.loglevel=7: maximum init verbosity
     *  - nohz=off highres=off: LAPIC timer in simple periodic mode,
     *    the most robust timer mode under WHPX
     *  - processor.max_cstate=1 intel_idle.max_cstate=0: stay in C1
     *  - IdlePoll=1 in settings.ini appends idle=poll as a last resort */
    wfmt(append, 519,
         L"root=/dev/ram0 console=ttyS0,115200 console=tty0 loglevel=7 "
         L"SRC= DATA=%ls androidboot.selinux=permissive "
         L"androidboot.loglevel=7 HWACCEL=0 "
         L"nohz=off highres=off processor.max_cstate=1 intel_idle.max_cstate=0%s",
         dataDev,
         g_idlePoll ? L" idle=poll" : L"");

    if (useKernel) {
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
        wfmt(dbgPart, MAX_PATH + 94,
             L"-no-reboot -d guest_errors -serial file:\"%ls\\Guest-Serial.log\" ",
             g_logDir);
    else
        wfmt(dbgPart, MAX_PATH + 94,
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
        MessageBoxW(g_hWnd, L"فایل ISO اندروید در Runtime\\Android پیدا نشد.",
                    L"ISO موجود نیست", MB_ICONWARNING | MB_OK);
        return FALSE;
    }
    if (g_hProc) {
        MessageBoxW(g_hWnd, L"Runtime هم‌اکنون در حال اجراست.", L"توجه",
                    MB_OK | MB_ICONINFORMATION);
        return FALSE;
    }
    if (!FileExistsW_(g_apkPath))
        LogW_(L"WARNING: APK not found - Android will boot but Alight Motion cannot be installed");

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
    g_lastK = g_lastU = g_lastTick2 = 0;
    g_cpuPct = 0; g_ramBytes = g_ramPeak = 0;
    g_installMode  = install;

    /* reset boot-progress tracking for this run */
    g_serialSize = 0;
    g_serialLastChange = GetTickCount64();
    g_stallWarned = FALSE;
    g_bootStage = 0;
    g_lastSerialLine[0] = 0;
    g_bootAnimStart = GetTickCount64();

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

static BOOL CALLBACK ForegroundEnumProc(HWND hwnd, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == (DWORD)lp && IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return FALSE;
    }
    return TRUE;
}

static void ForegroundQemu(void)
{
    if (g_pid) EnumWindows(ForegroundEnumProc, (LPARAM)g_pid);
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
/*  adb worker: wait for boot -> tune guest -> install APK once ->     */
/*  launch the app (package id AUTO-DISCOVERED — mods may rename it)   */
/* ------------------------------------------------------------------ */
static const char *istrstr(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    if (!nl) return hay;
    for (; *hay; ++hay) {
        size_t i;
        for (i = 0; i < nl; ++i) {
            char a = hay[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
        }
        if (i == nl) return hay;
    }
    return NULL;
}

static void Utf8ToWide(const char *s, wchar_t *w, DWORD cap)
{
    int n;
    if (cap == 0) return;
    w[0] = 0;
    if (!s || !*s) return;
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, w, (int)cap);
    if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, s, -1, w, (int)cap);
    if (n <= 0) w[0] = 0;
    w[cap - 1] = 0;
}

static void Flatten(char *s)
{
    for (; *s; ++s)
        if (*s == '\n' || *s == '\r') *s = ' ';
}

static void SetAdbFail(const wchar_t *what)
{
    wcsncpy(g_adbError, what, 319);
    g_adbError[319] = 0;
    LogW_(what);
}

/* scan `pm list packages` output; return the first package whose name
 * contains "alight" (mods may ship another id), else one with
 * "motion".  Fills pkg WITHOUT the "package:" prefix.                */
static BOOL FindInstalledApp(char *pkg, DWORD cap)
{
    static const char *keys[] = { "alight", "motion", NULL };
    int k;
    if (cap == 0) return FALSE;
    pkg[0] = 0;
    for (k = 0; keys[k]; ++k) {
        char out[8192];
        const char *p;
        out[0] = 0;
        if (!AdbShellOk(k == 0 ? L"pm list packages -3" : L"pm list packages",
                        out, sizeof(out), 30000)) continue;
        p = out;
        while ((p = istrstr(p, keys[k])) != NULL) {
            const char *ls = p, *e;
            size_t n;
            while (ls > out && ls[-1] != '\n' && ls[-1] != '\r') ls--;
            if (strncmp(ls, "package:", 8) == 0) {
                e = ls + 8;
                while (*e && *e != '\n' && *e != '\r') e++;
                n = (size_t)(e - (ls + 8));
                if (n > 0 && n < cap) {
                    memcpy(pkg, ls + 8, n);
                    pkg[n] = 0;
                    return TRUE;
                }
            }
            p += strlen(keys[k]);
        }
    }
    return FALSE;
}

/* one-time guest tuning after boot: system animations OFF so every
 * frame goes to the app itself (big win on software rendering), and
 * the screen never sleeps mid-session.                              */
static void GuestTune(void)
{
    char out[512];
    AdbShellOk(L"settings put global window_animation_scale 0.0",     out, sizeof(out), 15000);
    AdbShellOk(L"settings put global transition_animation_scale 0.0", out, sizeof(out), 15000);
    AdbShellOk(L"settings put global animator_duration_scale 0.0",    out, sizeof(out), 15000);
    AdbShellOk(L"svc power stayon true", out, sizeof(out), 15000);
    LogW_(L"Guest tuned: system animations off, screen stays awake");
}

DWORD WINAPI AdbWorker(LPVOID param)
{
    char out[2048], pkg[128];
    wchar_t args[512], wpkg[128], msg[300], msg2[300];
    int tries;
    DWORD code;
    BOOL launched;

    (void)param;
    g_adbError[0] = 0;
    pkg[0] = 0;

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
        if (tries >= maxTries) {
            SetAdbFail(L"اتصال adb ناموفق بود — Runtime هنوز بوت نشده؟");
            AdbPost(99); return 0;
        }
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
    if (tries >= 240) {
        SetAdbFail(L"Android بوت کامل نشد — Logs\\Guest-Serial.log را بفرست");
        AdbPost(99); return 0;
    }

    /* v0.7.2: Alight Motion ships ARM-ONLY native libs (arm64-v8a +
     * armeabi-v7a, no x86). Android-x86 9.0-r2 ships its ARM translation
     * layer (native bridge / houdini) DISABLED, so `pm install` fails
     * with INSTALL_FAILED_NO_MATCHING_ABIS and the app never appears.
     * Detect that and enable the bridge automatically.               */
    {
        char ab[512];
        ab[0] = 0;
        AdbShellOk(L"getprop ro.product.cpu.abilist", ab, sizeof(ab), 15000);
        if (strstr(ab, "arm") == NULL) {
            AdbPost(8);
            LogW_(L"ARM translation not active - enabling native bridge");
            wfmt(args, 511, L"-s 127.0.0.1:%d shell enable_nativebridge",
                 g_cfg.adbPort);
            out[0] = 0;
            code = 0;
            RunCaptureTimeout(g_adbExe, args, out, sizeof(out), 600000, &code);
            Flatten(out);
            Utf8ToWide(out, msg, 240);
            wfmt(msg2, 299, L"enable_nativebridge: %ls", msg);
            LogW_(msg2);
            ab[0] = 0;
            AdbShellOk(L"getprop ro.product.cpu.abilist", ab, sizeof(ab), 15000);
            if (strstr(ab, "arm") == NULL) {
                if (strstr(out, "not found") || strstr(out, "No such") ||
                    strstr(out, "cannot") || strstr(out, "failed")) {
                    SetAdbFail(L"فعال‌سازی ترجمهٔ ARM ناموفق بود — در اندروید: Settings → Android x86 Options → Enable Native Bridge را روشن کن و Launch را دوباره بزن");
                } else {
                    /* native bridge takes effect after a guest restart;
                     * QEMU runs with -no-reboot, so stop cleanly and let
                     * the user press Launch again (state persists on the
                     * data disk).                                       */
                    AdbPost(98);
                    return 0;
                }
                AdbPost(99);
                return 0;
            }
            LogW_(L"Native bridge active (ARM ABIs available)");
        }
    }

    GuestTune();

    /* is Alight Motion (or the mod clone with its own id) installed? */
    AdbPost(3);
    FindInstalledApp(pkg, sizeof(pkg));
    if (pkg[0]) {
        Utf8ToWide(pkg, wpkg, 128);
        wfmt(msg, 299, L"برنامهٔ نصب‌شده پیدا شد: %ls", wpkg);
        LogW_(msg);
    } else if (FileExistsW_(g_apkPath)) {
        AdbPost(4);
        wfmt(args, 511, L"-s 127.0.0.1:%d install -r \"%ls\"", g_cfg.adbPort, g_apkPath);
        out[0] = 0;
        if (!RunCaptureTimeout(g_adbExe, args, out, sizeof(out), 1800000, &code) ||
            strstr(out, "Success") == NULL) {
            Flatten(out);
            Utf8ToWide(out, msg, 240);
            wfmt(g_adbError, 319, L"نصب Alight Motion ناموفق بود: %ls", msg);
            LogW_(g_adbError);
            AdbPost(99);
            return 0;
        }
        LogW_(L"APK installed successfully");
        pkg[0] = 0;
        FindInstalledApp(pkg, sizeof(pkg));
    } else {
        SetAdbFail(L"APK در پوشهٔ App پیدا نشد — فایل APK را آنجا بگذار و Launch بزن");
        AdbPost(99); return 0;
    }

    if (pkg[0] == 0) {
        /* install said Success but the id is still unknown */
        LogW_(L"Installed but package id not found in pm list");
        SetAdbFail(L"نصب انجام شد ولی شناسهٔ برنامه پیدا نشد — داخل اندروید از منو اجرایش کن");
        if (g_hProc) AdbPost(7);
        return 0;
    }

    /* launch the discovered package */
    AdbPost(5);
    AdbShellOk(L"input keyevent KEYCODE_WAKEUP", out, sizeof(out), 15000);
    Utf8ToWide(pkg, wpkg, 128);
    wfmt(args, 511,
         L"-s 127.0.0.1:%d shell monkey -p %ls -c android.intent.category.LAUNCHER 1",
         g_cfg.adbPort, wpkg);
    out[0] = 0;
    code = 0;
    launched = RunCaptureTimeout(g_adbExe, args, out, sizeof(out), 60000, &code)
               && code == 0 && strstr(out, "aborted") == NULL;
    if (launched) {
        wfmt(msg, 299, L"Alight Motion launched (%ls)", wpkg);
        LogW_(msg);
        if (g_hProc) AdbPost(6);
    } else {
        Flatten(out);
        Utf8ToWide(out, msg, 240);
        wfmt(msg2, 299, L"launch failed: %ls", msg);
        LogW_(msg2);
        if (g_hProc) AdbPost(7);
    }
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

    if (g_lastTick2) {
        dt = now - g_lastTick2;
        if (dt > 200) {
            ULONGLONG used = (k.QuadPart - g_lastK) + (u.QuadPart - g_lastU);
            g_cpuPct = 100.0 * (double)used / ((double)dt * 10000.0) / (double)g_hostCores;
            if (g_cpuPct < 0) g_cpuPct = 0;
            if (g_cpuPct > 100) g_cpuPct = 100;
        }
    }
    g_lastK = k.QuadPart; g_lastU = u.QuadPart; g_lastTick2 = now;

    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(g_hProc, &pmc, sizeof(pmc))) {
        g_ramBytes = pmc.WorkingSetSize;
        if (pmc.PeakWorkingSetSize > g_ramPeak) g_ramPeak = pmc.PeakWorkingSetSize;
    }

    up = (GetTickCount64() - g_startTick) / 1000;
    if (!g_stallWarned) {
        if (g_adbPhase >= 3 && g_adbPhase <= 99)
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

/* Watch Logs\Guest-Serial.log while the guest runs. */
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
/*  Design-space transform (1600x900 canvas -> client, UNIFORM scale)  */
/* ================================================================== */
static int SX(int v) { return g_ox + (int)(v * g_sc + 0.5f); }
static int SY(int v) { return g_oy + (int)(v * g_sc + 0.5f); }
static int SW(int v) { return (int)(v * g_sc + 0.5f); }
static int SH(int v) { return (int)(v * g_sc + 0.5f); }

static RECT DRECT(int x, int y, int w, int h)
{
    RECT r;
    r.left = SX(x); r.top = SY(y);
    r.right = SX(x + w); r.bottom = SY(y + h);
    return r;
}

/* ================================================================== */
/*  Drawing primitives                                                 */
/* ================================================================== */
/* PS_GEOMETRIC pens REQUIRE a valid LOGBRUSH (NULL -> 0xC0000005). */
static HPEN GeomPen(int width, COLORREF c)
{
    LOGBRUSH lb;
    lb.lbStyle = BS_SOLID;
    lb.lbColor = c;
    lb.lbHatch = 0;
    return ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
                        (DWORD)(width < 1 ? 1 : width), &lb, 0, NULL);
}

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

/* rounded rect filled with a horizontal gradient + thin border */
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

/* stroke a rounded rect with a cyan->purple gradient (clipped halves) */
static void NeonStroke(HDC dc, int x, int y, int w, int h, int radius,
                       COLORREF cLeft, COLORREF cRight, int thick)
{
    HRGN l, r;
    HPEN penL, penR, oPen;
    HBRUSH oBrush;
    l = CreateRectRgn(x, y - 2, x + w / 2 + 1, y + h + 2);
    r = CreateRectRgn(x + w / 2 + 1, y - 2, x + w + 2, y + h + 2);
    penL = GeomPen(thick, cLeft);
    penR = GeomPen(thick, cRight);
    oPen = (HPEN)SelectObject(dc, penL);
    oBrush = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
    SelectClipRgn(dc, l);
    RoundRect(dc, x, y, x + w, y + h, radius * 2, radius * 2);
    (void)SelectObject(dc, penR);
    SelectClipRgn(dc, r);
    RoundRect(dc, x, y, x + w, y + h, radius * 2, radius * 2);
    SelectClipRgn(dc, NULL);
    SelectObject(dc, oPen);
    SelectObject(dc, oBrush);
    DeleteObject(penL); DeleteObject(penR);
    DeleteObject(l); DeleteObject(r);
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

static void DrawTextD(HDC dc, LPCWSTR value, int x, int y, int w, int h,
                      HFONT font, COLORREF color, UINT flags)
{
    RECT r = DRECT(x, y, w, h);
    SetTextColor(dc, color);
    SelectObject(dc, font);
    DrawTextW(dc, value, -1, &r, flags | DT_NOPREFIX);
}

static void DrawTextRtlD(HDC dc, LPCWSTR value, int x, int y, int w, int h,
                         HFONT font, COLORREF color, UINT flags)
{
    RECT r = DRECT(x, y, w, h);
    SetTextColor(dc, color);
    SelectObject(dc, font);
    DrawTextW(dc, value, -1, &r, flags | DT_NOPREFIX | DT_RTLREADING);
}

static void DrawTextSplash(HDC dc, LPCWSTR value, RECT r, HFONT font,
                           COLORREF color, UINT flags)
{
    SetTextColor(dc, color);
    SelectObject(dc, font);
    DrawTextW(dc, value, -1, &r, flags | DT_NOPREFIX);
}

/* One smooth arc segment on a circle (screen coords, clockwise). */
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

/* 2.2-turn brand swirl as a smooth polyline (vector fallback). */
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
    {
        COLORREF glow = RGB(GetRValue(teal) / 3, GetGValue(teal) / 3, GetBValue(teal) / 3);
        pen = GeomPen((int)(sw * 2.2), glow);
        old = (HPEN)SelectObject(dc, pen);
        Polyline(dc, pts, n);
        SelectObject(dc, old);
        DeleteObject(pen);
    }
    pen = GeomPen((int)sw, teal);
    old = (HPEN)SelectObject(dc, pen);
    Polyline(dc, pts, n);
    SelectObject(dc, old);
    DeleteObject(pen);
    if (progress > 0.75) {
        ArcSeg(dc, cx, cy, (int)(radius * 0.52), 150.0, 150.0 + 130.0 * progress, (int)sw, violet);
    }
    DrawDot(dc, pts[n - 1].x, pts[n - 1].y, radius > 30 ? 7 : 5, teal);
}

/* animated arc spinner (launch button while starting) */
static void DrawSpinner(HDC dc, int cx, int cy, int r, double phase, COLORREF c)
{
    double a = phase * 360.0;
    ArcSeg(dc, cx, cy, r, a, a + 270.0, 4, c);
    DrawDot(dc, cx + (int)(r * cos(a * 3.14159265358979 / 180.0) + 0.5),
                 cy + (int)(r * sin(a * 3.14159265358979 / 180.0) + 0.5), 6, c);
}

/* ================================================================== */
/*  Sprites (32bpp premultiplied DIB sections + AlphaBlend)            */
/* ================================================================== */
static HDC MakeSpriteDC(int w, int h, HBITMAP *bmpOut, HBITMAP *oldOut,
                        unsigned char **bitsOut)
{
    BITMAPINFO bi;
    HDC dc, screen;
    unsigned char *bits = NULL;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;          /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    screen = GetDC(NULL);
    dc = CreateCompatibleDC(screen);
    *bmpOut = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    ReleaseDC(NULL, screen);
    if (bitsOut) *bitsOut = bits;
    *oldOut = (HBITMAP)SelectObject(dc, *bmpOut);
    return dc;
}

static BOOL LoadAlphaBlend(void)
{
    HMODULE m = LoadLibraryW(L"msimg32.dll");
    if (!m) return FALSE;
    pAlphaBlend = (ALPHABLEND_FN)(void *)GetProcAddress(m, "AlphaBlend");
    return pAlphaBlend != NULL;
}

static void BlitSpriteStretch(HDC dst, HDC src, int sw, int sh,
                              int dx, int dy, int dw, int dh, BYTE alpha)
{
    BLENDFUNCTION bf;
    if (!pAlphaBlend) return;
    SetStretchBltMode(dst, HALFTONE);
    SetBrushOrgEx(dst, 0, 0, NULL);
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;
    pAlphaBlend(dst, dx, dy, dw, dh, src, 0, 0, sw, sh, bf);
}

/* soft radial glow sprite */
static void MakeRadialSprite(HDC *dcOut, HBITMAP *bmpOut, HBITMAP *oldOut,
                             COLORREF c, float inner)
{
    int size = 128, x, y;
    unsigned char *bits = NULL;
    float cx = size / 2.0f - 0.5f, cy = size / 2.0f - 0.5f;
    *dcOut = MakeSpriteDC(size, size, bmpOut, oldOut, &bits);
    if (!bits) return;
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            float dx = x - cx, dy = y - cy;
            float r = sqrtf(dx * dx + dy * dy) / (size / 2.0f);
            unsigned char *px = bits + (y * size + x) * 4;
            float a = 1.0f - r;
            if (a <= 0) { px[0] = px[1] = px[2] = px[3] = 0; continue; }
            a = a * a * (3.0f - 2.0f * a);          /* smoothstep falloff */
            if (a < inner) a = a * a / (inner > 0.001f ? inner : 1.0f);
            {
                float af = a;
                px[0] = (unsigned char)(GetBValue(c) * af);
                px[1] = (unsigned char)(GetGValue(c) * af);
                px[2] = (unsigned char)(GetRValue(c) * af);
                px[3] = (unsigned char)(af * 255.0f);
            }
        }
    }
}

/* ================================================================== */
/*  Hero sprite: rounded dark tile + cyan swirl (the brand mark)       */
/* ================================================================== */
static BOOL LoadSwirlBin(unsigned char **bufOut, int *wOut, int *hOut)
{
    wchar_t path[MAX_PATH];
    FILE *f;
    unsigned char hdr[8];
    long size;
    unsigned char *buf;
    int w, h;
    wfmt(path, MAX_PATH, L"%ls\\Assets\\app_icon.bin", g_baseDir);
    f = _wfopen(path, L"rb");
    if (!f) return FALSE;
    if (fread(hdr, 1, 8, f) != 8 || memcmp(hdr, "AMPI", 4) != 0) { fclose(f); return FALSE; }
    w = hdr[4] | (hdr[5] << 8) | (hdr[6] << 16) | ((int)hdr[7] << 24);
    h = hdr[4] | (hdr[5] << 8) | (hdr[6] << 16) | ((int)hdr[7] << 24); /* placeholder */
    fclose(f);
    (void)w; (void)h;
    /* re-open properly (single reader, simple format) */
    f = _wfopen(path, L"rb");
    if (!f) return FALSE;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 16 || fread(hdr, 1, 8, f) != 8) { fclose(f); return FALSE; }
    w = (int)((unsigned int)hdr[4] | ((unsigned int)hdr[5] << 8) |
              ((unsigned int)hdr[6] << 16) | ((unsigned int)hdr[7] << 24));
    fread(hdr, 1, 4, f);   /* height low 4 bytes actually: read again */
    h = (int)((unsigned int)hdr[0] | ((unsigned int)hdr[1] << 8) |
              ((unsigned int)hdr[2] << 16) | ((unsigned int)hdr[3] << 24));
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || size < 8 + (long)w * h * 4) {
        fclose(f); return FALSE;
    }
    buf = (unsigned char *)malloc((size_t)w * h * 4);
    if (!buf) { fclose(f); return FALSE; }
    if (fread(buf, 1, (size_t)w * h * 4, f) != (size_t)w * h * 4) {
        free(buf); fclose(f); return FALSE;
    }
    fclose(f);
    *bufOut = buf; *wOut = w; *hOut = h;
    return TRUE;
}

/* signed distance to the rounded-rect edge (negative inside) */
static float TileDist(float x, float y, int w, int h, int rad)
{
    float fx = x + 0.5f, fy = y + 0.5f;
    float qx = fabsf(fx - w * 0.5f) - (w * 0.5f - rad);
    float qy = fabsf(fy - h * 0.5f) - (h * 0.5f - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float mx = qx > qy ? qx : qy;
    float inner = mx < 0 ? mx : 0;
    return sqrtf(ox * ox + oy * oy) + inner - rad;
}

static float clamp01f(float v)
{
    if (v < 0) return 0;
    if (v > 1) return 1;
    return v;
}

static void BuildHeroSprite(void)
{
    const int W = 240, H = 240, R = 54;
    unsigned char *bits = NULL;
    unsigned char *swirl = NULL;
    int sw = 0, sh = 0, x, y;
    if (g_heroDC) return;
    LoadSwirlBin(&swirl, &sw, &sh);
    g_heroDC = MakeSpriteDC(W, H, &g_heroBmp, &g_heroOldBmp, &bits);
    if (!bits) { if (swirl) free(swirl); return; }
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            unsigned char *px = bits + (y * W + x) * 4;
            float dist = TileDist((float)x, (float)y, W, H, R);
            float cov = clamp01f(0.5f - dist);
            if (cov <= 0) { px[0] = px[1] = px[2] = px[3] = 0; continue; }
            {
                float f = y / (float)H;
                int r0 = 13 + (int)((18 - 13) * f);
                int g0 = 20 + (int)((30 - 20) * f);
                int b0 = 40 + (int)((58 - 40) * f);
                /* neon rim: full cyan within 3.2 px of the edge,
                 * fading over a soft 9 px inner halo                */
                float rim = clamp01f((dist + 3.2f) / 3.2f);
                float halo = clamp01f((dist + 9.0f) / 5.8f) * (1.0f - rim);
                int r = r0 + (int)((34 - r0) * rim) + (int)(10 * halo);
                int g = g0 + (int)((224 - g0) * rim) + (int)(70 * halo);
                int b = b0 + (int)((214 - b0) * rim) + (int)(64 * halo);
                if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
                px[0] = (unsigned char)(b * cov);
                px[1] = (unsigned char)(g * cov);
                px[2] = (unsigned char)(r * cov);
                px[3] = (unsigned char)(cov * 255.0f);
            }
        }
    }
    /* composite the swirl sprite centered (proper resample via AlphaBlend) */
    if (swirl && sw > 0 && sh > 0) {
        HDC sdc;
        HBITMAP sbmp, sold;
        unsigned char *sbits = NULL;
        sdc = MakeSpriteDC(sw, sh, &sbmp, &sold, &sbits);
        if (sdc && sbits) {
            memcpy(sbits, swirl, (size_t)sw * sh * 4);
            BlitSpriteStretch(g_heroDC, sdc, sw, sh,
                              (W - 176) / 2, (H - 176) / 2, 176, 176, 255);
        }
        if (sdc) {
            SelectObject(sdc, sold);
            DeleteObject(sbmp);
            DeleteDC(sdc);
        }
        free(swirl);
    }
    g_heroW = W; g_heroH = H;
}

/* ================================================================== */
/*  Vector icon set (small UI glyphs, drawn directly)                  */
/* ================================================================== */
static void DrawHomeGlyph(HDC dc, int cx, int cy, int s, COLORREF c, int thick)
{
    HPEN pen = GeomPen(thick, c), op;
    op = (HPEN)SelectObject(dc, pen);
    MoveToEx(dc, cx - s, cy, NULL);
    LineTo(dc, cx, cy - s);
    LineTo(dc, cx + s, cy);
    LineTo(dc, cx + s - s / 4, cy);
    LineTo(dc, cx + s - s / 4, cy + s);
    LineTo(dc, cx - s + s / 4, cy + s);
    LineTo(dc, cx - s + s / 4, cy);
    LineTo(dc, cx - s, cy);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawConsoleGlyph(HDC dc, int cx, int cy, int s, COLORREF c, int thick)
{
    HPEN pen = GeomPen(thick, c), op;
    op = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, cx - s, cy - s * 3 / 4, cx + s, cy + s * 3 / 4, s / 2, s / 2);
    MoveToEx(dc, cx - s / 2, cy - s / 4, NULL); LineTo(dc, cx - s / 8, cy);
    LineTo(dc, cx - s / 2, cy + s / 4);
    MoveToEx(dc, cx - s / 8 + s / 6, cy + s / 3, NULL); LineTo(dc, cx + s / 2, cy + s / 3);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawGearGlyph(HDC dc, int cx, int cy, int s, COLORREF c, int thick)
{
    HPEN pen = GeomPen(thick, c), op;
    int i;
    op = (HPEN)SelectObject(dc, pen);
    for (i = 0; i < 8; i++) {
        double a = i * 3.14159265358979 / 4.0 + 0.4;
        MoveToEx(dc, cx + (int)(s * 0.62 * cos(a)), cy + (int)(s * 0.62 * sin(a)), NULL);
        LineTo(dc, cx + (int)(s * 1.05 * cos(a)), cy + (int)(s * 1.05 * sin(a)));
    }
    Ellipse(dc, cx - s * 62 / 100, cy - s * 62 / 100, cx + s * 62 / 100, cy + s * 62 / 100);
    SelectObject(dc, op);
    DeleteObject(pen);
    DrawDot(dc, cx, cy, s * 62 / 100 - thick * 2, COL_CARD);
}

static void DrawInfoGlyph(HDC dc, int cx, int cy, int s, COLORREF c, int thick)
{
    HPEN pen = GeomPen(thick, c), op;
    op = (HPEN)SelectObject(dc, pen);
    Ellipse(dc, cx - s, cy - s, cx + s, cy + s);
    SelectObject(dc, op);
    DeleteObject(pen);
    DrawDot(dc, cx, cy - s / 2 + 1, thick + 2, c);
    {
        HBRUSH br = CreateSolidBrush(c);
        RECT r = { cx - thick / 2 - 1, cy - 1, cx + thick / 2 + 1, cy + s / 2 };
        HBRUSH ob = (HBRUSH)SelectObject(dc, br);
        FillRect(dc, &r, ob);
        SelectObject(dc, ob);
        DeleteObject(br);
    }
}

static void DrawAndroidGlyph(HDC dc, int cx, int cy, COLORREF color)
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

static void DrawChipGlyph(HDC dc, int cx, int cy, COLORREF c)
{
    HPEN pen = CreatePen(PS_SOLID, 2, c), op;
    op = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, cx - 10, cy - 10, cx + 10, cy + 10, 4, 4);
    {
        int i;
        for (i = -1; i <= 1; i++) {
            MoveToEx(dc, cx + i * 6, cy - 10, NULL); LineTo(dc, cx + i * 6, cy - 15);
            MoveToEx(dc, cx + i * 6, cy + 10, NULL); LineTo(dc, cx + i * 6, cy + 15);
            MoveToEx(dc, cx - 10, cy + i * 6, NULL); LineTo(dc, cx - 15, cy + i * 6);
            MoveToEx(dc, cx + 10, cy + i * 6, NULL); LineTo(dc, cx + 15, cy + i * 6);
        }
    }
    Rectangle(dc, cx - 4, cy - 4, cx + 4, cy + 4);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawCheckCircle(HDC dc, int cx, int cy, int r, COLORREF c, int thick)
{
    ArcSeg(dc, cx, cy, r, 0.0, 360.0, thick, c);
    {
        HPEN pen = GeomPen(thick, c), op;
        op = (HPEN)SelectObject(dc, pen);
        MoveToEx(dc, cx - r / 2, cy, NULL);
        LineTo(dc, cx - r / 6, cy + r / 2);
        LineTo(dc, cx + r / 2, cy - r / 2);
        SelectObject(dc, op);
        DeleteObject(pen);
    }
}

static void DrawPlayGlyph(HDC dc, int cx, int cy, int s, COLORREF c)
{
    HBRUSH br = CreateSolidBrush(c);
    POINT pts[3];
    HBRUSH ob;
    pts[0].x = cx - s / 2; pts[0].y = cy - s;
    pts[1].x = cx - s / 2; pts[1].y = cy + s;
    pts[2].x = cx + s;     pts[2].y = cy;
    ob = (HBRUSH)SelectObject(dc, br);
    /* slight rounding: use Polygon */
    Polygon(dc, pts, 3);
    SelectObject(dc, ob);
    DeleteObject(br);
}

static void DrawChevron(HDC dc, int cx, int cy, int s, COLORREF c, int thick)
{
    HPEN pen = GeomPen(thick, c), op;
    op = (HPEN)SelectObject(dc, pen);
    MoveToEx(dc, cx - s / 2, cy - s / 2, NULL);
    LineTo(dc, cx + s / 2, cy);
    LineTo(dc, cx - s / 2, cy + s / 2);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawSparkle(HDC dc, int cx, int cy, int s, COLORREF c)
{
    HPEN pen = GeomPen(1, c), op;
    op = (HPEN)SelectObject(dc, pen);
    MoveToEx(dc, cx - s, cy, NULL); LineTo(dc, cx + s, cy);
    MoveToEx(dc, cx, cy - s, NULL); LineTo(dc, cx, cy + s);
    MoveToEx(dc, cx - s / 2, cy - s / 2, NULL); LineTo(dc, cx + s / 2, cy + s / 2);
    MoveToEx(dc, cx - s / 2, cy + s / 2, NULL); LineTo(dc, cx + s / 2, cy - s / 2);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawPhoneWire(HDC dc, int cx, int cy, int w, int h, COLORREF cEdge)
{
    HPEN pen = GeomPen(3, cEdge), op;
    op = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, w / 4, w / 4);
    SelectObject(dc, op);
    DeleteObject(pen);
    /* screen line */
    {
        HPEN p2 = GeomPen(2, RGB(90, 130, 190)), o2;
        o2 = (HPEN)SelectObject(dc, p2);
        MoveToEx(dc, cx - w / 4, cy + h / 2 - 12, NULL);
        LineTo(dc, cx + w / 4, cy + h / 2 - 12);
        SelectObject(dc, o2);
        DeleteObject(p2);
    }
    if (g_heroDC)
        BlitSpriteStretch(dc, g_heroDC, g_heroW, g_heroH,
                          cx - w / 3, cy - h / 3, w / 3 + 2, w / 3 + 2, 255);
    DrawDot(dc, cx - w / 2 + 14, cy - h / 2 + 16, 4, RGB(120, 160, 220));
}

/* ================================================================== */
/*  Background bake: neon waves, dot grids, sparkles, corner stripes   */
/* ================================================================== */
static void SineStroke(HDC dc, int W, int H, float yBase, float amp, float freq,
                       float phase, int thick, COLORREF c)
{
    POINT pts[97];
    int i;
    HPEN pen, op;
    for (i = 0; i <= 96; i++) {
        float t = i / 96.0f;
        float px = t * (float)W;
        float py = yBase
                 + amp * sinf(t * freq * 6.28318f + phase)
                 + amp * 0.35f * sinf(t * freq * 2.7f * 6.28318f + phase * 1.7f);
        pts[i].x = (int)px;
        pts[i].y = (int)py;
        (void)H;
    }
    pen = GeomPen(thick, c);
    op = (HPEN)SelectObject(dc, pen);
    Polyline(dc, pts, 97);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void WaveNeon(HDC dc, int W, int H, float yBase, float amp, float freq,
                     float phase, COLORREF glow, COLORREF mid, COLORREF core)
{
    SineStroke(dc, W, H, yBase, amp, freq, phase, (W / 44) + 10, glow);
    SineStroke(dc, W, H, yBase, amp, freq, phase, (W / 130) + 3, mid);
    SineStroke(dc, W, H, yBase, amp, freq, phase, 2, core);
}

static void DotGrid(HDC dc, int x0, int y0, int cols, int rows, int step, COLORREF c)
{
    int r, c2;
    for (r = 0; r < rows; r++)
        for (c2 = 0; c2 < cols; c2++)
            DrawDot(dc, x0 + c2 * step, y0 + r * step, 3, c);
}

static void Parallelogram(HDC dc, int x, int y, int w, int h, int skew, COLORREF c)
{
    POINT pts[4];
    HBRUSH br = CreateSolidBrush(c), ob;
    HPEN pen = CreatePen(PS_SOLID, 1, c), op;
    pts[0].x = x + skew; pts[0].y = y;
    pts[1].x = x + w;    pts[1].y = y;
    pts[2].x = x + w - skew; pts[2].y = y + h;
    pts[3].x = x;        pts[3].y = y + h;
    ob = (HBRUSH)SelectObject(dc, br);
    op = (HPEN)SelectObject(dc, pen);
    Polygon(dc, pts, 4);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}

static void CornerStripes(HDC dc, int W, int H, int corner /* 0=tr 1=br */)
{
    int i;
    static const COLORREF cols[5] = {
        RGB(9, 40, 52), RGB(14, 84, 96), RGB(24, 140, 150),
        RGB(90, 84, 220), RGB(130, 80, 235)
    };
    for (i = 0; i < 5; i++) {
        int bw = 34, bh = 12, gap = 44;
        int x = W - 210 + i * gap - 110;
        int y = (corner == 0) ? 92 : H - 104;
        Parallelogram(dc, x, y, bw, bh, 10, cols[i]);
    }
}

static void BakeBackground(int w, int h)
{
    if (g_bgDC) {
        if (g_bgOldBmp) SelectObject(g_bgDC, g_bgOldBmp);
        if (g_bgBmp) DeleteObject(g_bgBmp);
        DeleteDC(g_bgDC);
        g_bgDC = NULL; g_bgBmp = NULL; g_bgOldBmp = NULL;
    }
    {
        HDC screen = GetDC(NULL);
        g_bgDC = CreateCompatibleDC(screen);
        g_bgBmp = CreateCompatibleBitmap(screen, w, h);
        ReleaseDC(NULL, screen);
    }
    g_bgOldBmp = (HBITMAP)SelectObject(g_bgDC, g_bgBmp);
    /* base gradient */
    GradientRect(g_bgDC, 0, 0, w, h, COL_BG0, COL_BG1, GRADIENT_FILL_RECT_V);
    /* aurora blobs (soft radial sprites) */
    if (g_glowCyanDC) {
        BlitSpriteStretch(g_bgDC, g_glowCyanDC, 128, 128, -w / 8, -h / 5, w / 2, h / 2, 110);
        BlitSpriteStretch(g_bgDC, g_glowCyanDC, 128, 128, w / 3, h / 12, w / 2, h / 3, 60);
    }
    if (g_glowPurpleDC) {
        BlitSpriteStretch(g_bgDC, g_glowPurpleDC, 128, 128, w * 5 / 9, h * 4 / 7, w * 2 / 3, h / 2, 120);
        BlitSpriteStretch(g_bgDC, g_glowPurpleDC, 128, 128, w * 2 / 3, h * 5 / 9, w / 2, h / 2, 70);
    }
    if (g_glowCyanDC)
        BlitSpriteStretch(g_bgDC, g_glowCyanDC, 128, 128, -w / 6, h * 2 / 3, w / 2, h / 2, 70);
    /* neon waves */
    WaveNeon(g_bgDC, w, h, h * 0.085f, h * 0.055f, 1.6f, 0.6f,
             RGB(7, 52, 62), RGB(9, 92, 104), COL_CYAN);
    WaveNeon(g_bgDC, w, h, h * 0.16f, h * 0.045f, 1.9f, 2.4f,
             RGB(5, 36, 44), RGB(7, 64, 74), RGB(12, 128, 140));
    WaveNeon(g_bgDC, w, h, h * 0.92f, h * 0.06f, 1.5f, 1.1f,
             RGB(34, 16, 74), RGB(64, 30, 128), COL_PURPLE);
    WaveNeon(g_bgDC, w, h, h * 0.84f, h * 0.04f, 2.1f, 3.6f,
             RGB(24, 12, 56), RGB(44, 22, 96), RGB(120, 70, 220));
    /* dot grids */
    DotGrid(g_bgDC, w / 8, h * 2 / 5, 14, 5, 26, RGB(22, 44, 70));
    DotGrid(g_bgDC, w - 160, h / 5, 4, 9, 24, RGB(24, 46, 74));
    /* sparkles */
    DrawSparkle(g_bgDC, w * 5 / 8, h * 2 / 9, 7, RGB(150, 220, 240));
    DrawSparkle(g_bgDC, w * 17 / 20, h * 3 / 5, 5, RGB(150, 170, 240));
    DrawSparkle(g_bgDC, w * 9 / 32, h * 5 / 9, 4, RGB(110, 200, 220));
    /* corner stripes */
    CornerStripes(g_bgDC, w, h, 0);
    CornerStripes(g_bgDC, w, h, 1);
}

static void BakeSplashBackground(int w, int h)
{
    if (g_splashBG) {
        if (g_splashBGOld) SelectObject(g_splashBG, g_splashBGOld);
        if (g_splashBGBmp) DeleteObject(g_splashBGBmp);
        DeleteDC(g_splashBG);
        g_splashBG = NULL; g_splashBGBmp = NULL; g_splashBGOld = NULL;
    }
    {
        HDC screen = GetDC(NULL);
        g_splashBG = CreateCompatibleDC(screen);
        g_splashBGBmp = CreateCompatibleBitmap(screen, w, h);
        ReleaseDC(NULL, screen);
    }
    g_splashBGOld = (HBITMAP)SelectObject(g_splashBG, g_splashBGBmp);
    GradientRect(g_splashBG, 0, 0, w, h, RGB(4, 7, 18), RGB(11, 14, 36), GRADIENT_FILL_RECT_V);
    if (g_glowCyanDC)
        BlitSpriteStretch(g_splashBG, g_glowCyanDC, 128, 128, -60, -40, 380, 380, 100);
    if (g_glowPurpleDC)
        BlitSpriteStretch(g_splashBG, g_glowPurpleDC, 128, 128, 260, 160, 380, 380, 100);
    WaveNeon(g_splashBG, w, h, h * 0.12f, 16.0f, 1.7f, 0.4f,
             RGB(6, 40, 50), RGB(8, 74, 86), RGB(16, 120, 134));
    WaveNeon(g_splashBG, w, h, h * 0.88f, 14.0f, 1.6f, 2.2f,
             RGB(26, 12, 58), RGB(48, 24, 100), RGB(110, 64, 210));
    DotGrid(g_splashBG, 30, h * 2 / 3, 8, 3, 22, RGB(22, 42, 68));
    DotGrid(g_splashBG, w - 130, 40, 5, 3, 22, RGB(24, 44, 72));
    DrawSparkle(g_splashBG, w - 90, h / 3, 6, RGB(140, 210, 240));
    DrawSparkle(g_splashBG, 70, h / 4, 5, RGB(120, 190, 230));
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(30, 52, 88)), op;
        HBRUSH ob;
        op = (HPEN)SelectObject(g_splashBG, pen);
        ob = (HBRUSH)SelectObject(g_splashBG, GetStockObject(NULL_BRUSH));
        RoundRect(g_splashBG, 8, 8, w - 8, h - 8, 40, 40);
        SelectObject(g_splashBG, ob);
        SelectObject(g_splashBG, op);
        DeleteObject(pen);
    }
}

/* ================================================================== */
/*  Fonts                                                              */
/* ================================================================== */
static BOOL g_fNunito = FALSE;
static BOOL g_fNunitoExtra = FALSE;

static void LoadAppFonts(void)
{
    wchar_t path[MAX_PATH];
    struct { const wchar_t *file; } F[] = {
        { L"App\\fonts\\Nunito-Regular.ttf" },
        { L"App\\fonts\\Nunito-SemiBold.ttf" },
        { L"App\\fonts\\Nunito-Bold.ttf" },
        { L"App\\fonts\\Nunito-ExtraBold.ttf" },
        { L"App\\fonts\\Vazirmatn-Regular.ttf" },
        { L"App\\fonts\\Vazirmatn-Bold.ttf" },
    };
    int i;
    for (i = 0; i < 6; ++i) {
        wfmt(path, MAX_PATH, L"%ls\\%ls", g_baseDir, F[i].file);
        if (FileExistsW_(path)) AddFontResourceExW(path, FR_PRIVATE, NULL);
    }
}

static BOOL FaceExists(const wchar_t *face)
{
    HDC dc = GetDC(NULL);
    HFONT t = CreateFontW(-20, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    HFONT o = (HFONT)SelectObject(dc, t);
    wchar_t got[64];
    BOOL ok;
    GetTextFaceW(dc, 63, got);
    got[63] = 0;
    ok = (lstrcmpiW(got, face) == 0);
    SelectObject(dc, o);
    DeleteObject(t);
    ReleaseDC(NULL, dc);
    return ok;
}

static void PickFaces(void)
{
    g_fNunito = FaceExists(L"Nunito");
    g_fNunitoExtra = FaceExists(L"Nunito ExtraBold");
}

static const wchar_t *F_REG(void)  { return g_fNunito ? L"Nunito" : L"Segoe UI"; }

/* simple caches so FaceExists is not called per font creation */
static wchar_t g_faceSemi[32] = L"";
static const wchar_t *FaceSemi(void)
{
    if (!g_faceSemi[0]) {
        HDC dc = GetDC(NULL);
        HFONT t = CreateFontW(-20, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Nunito SemiBold");
        HFONT o = (HFONT)SelectObject(dc, t);
        wchar_t got[64];
        GetTextFaceW(dc, 63, got);
        got[63] = 0;
        lstrcpynW(g_faceSemi, lstrcmpiW(got, L"Nunito SemiBold") == 0 ? L"Nunito SemiBold" : L"Segoe UI", 31);
        SelectObject(dc, o);
        DeleteObject(t);
        ReleaseDC(NULL, dc);
    }
    return g_faceSemi;
}

static HFONT MkFont(int px, int weight, const wchar_t *face)
{
    return CreateFontW(-(int)(px * g_scFont + 0.5f), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static void MakeFonts(float sc)
{
    if (g_fTitle && fabsf(sc - g_scFont) < 0.01f) return;
    g_scFont = sc;
    if (g_fTitle) DeleteObject(g_fTitle);
    if (g_fNav) DeleteObject(g_fNav);
    if (g_fHero) DeleteObject(g_fHero);
    if (g_fTag) DeleteObject(g_fTag);
    if (g_fBig) DeleteObject(g_fBig);
    if (g_fBtn) DeleteObject(g_fBtn);
    if (g_fCard) DeleteObject(g_fCard);
    if (g_fCardBig) DeleteObject(g_fCardBig);
    if (g_fBody) DeleteObject(g_fBody);
    if (g_fLbl) DeleteObject(g_fLbl);
    if (g_fVal) DeleteObject(g_fVal);
    if (g_fPage) DeleteObject(g_fPage);
    if (g_fMono) DeleteObject(g_fMono);
    if (g_fPersian) DeleteObject(g_fPersian);
    if (g_fPill) DeleteObject(g_fPill);
    g_fTitle  = MkFont(18, FW_SEMIBOLD, FaceSemi());
    g_fNav    = MkFont(13, FW_SEMIBOLD, FaceSemi());
    g_fHero   = MkFont(44, FW_HEAVY,    g_fNunitoExtra ? L"Nunito ExtraBold" : F_REG());
    g_fTag    = MkFont(15, FW_NORMAL,   F_REG());
    g_fBig    = MkFont(19, FW_BOLD,     F_REG());
    g_fBtn    = MkFont(15, FW_SEMIBOLD, FaceSemi());
    g_fCard   = MkFont(16, FW_SEMIBOLD, FaceSemi());
    g_fCardBig= MkFont(20, FW_BOLD,     F_REG());
    g_fBody   = MkFont(14, FW_NORMAL,   F_REG());
    g_fLbl    = MkFont(14, FW_NORMAL,   F_REG());
    g_fVal    = MkFont(16, FW_SEMIBOLD, FaceSemi());
    g_fPage   = MkFont(30, FW_BOLD,     F_REG());
    g_fMono   = MkFont(13, FW_NORMAL,   L"Consolas");
    g_fPersian= MkFont(14, FW_NORMAL,   L"Vazirmatn");
    g_fPill   = MkFont(13, FW_SEMIBOLD, FaceSemi());
}

/* ================================================================== */
/*  Small UI pieces                                                    */
/* ================================================================== */
#define PAGE_ANIM_MS 260

/* design-space wrappers around the client-space primitives */
static void DFillRRect(HDC dc, int x, int y, int w, int h, int r,
                       COLORREF fill, COLORREF border)
{
    RECT c = DRECT(x, y, w, h);
    FillRRect(dc, c.left, c.top, c.right - c.left, c.bottom - c.top, SW(r), fill, border);
}

static void DGradientRRect(HDC dc, int x, int y, int w, int h, int radius,
                           COLORREF c1, COLORREF c2, COLORREF border)
{
    RECT c = DRECT(x, y, w, h);
    GradientRRect(dc, c.left, c.top, c.right - c.left, c.bottom - c.top,
                  SW(radius), c1, c2, border);
}

static double EaseOut(double k)
{
    double x = k < 0 ? 0 : (k > 1 ? 1 : k);
    double v = 1 - x;
    return 1 - v * v * v;
}

static double EaseOutBack(double k)
{
    double x = k < 0 ? 0 : (k > 1 ? 1 : k);
    double c1 = 1.70158, c3 = c1 + 1;
    double v = x - 1;
    return 1 + c3 * v * v * v + c1 * v * v;
}

static Btn *BtnById(int id)
{
    int i;
    for (i = 0; i < BTN_COUNT; ++i)
        if (BTN_DEF[i].id == id) return &g_btns[i];
    return NULL;
}

static Btn *HitButton(POINT dpt)
{
    int i;
    for (i = 0; i < BTN_COUNT; ++i)
        if (dpt.x >= g_btns[i].x && dpt.x < g_btns[i].x + g_btns[i].w &&
            dpt.y >= g_btns[i].y && dpt.y < g_btns[i].y + g_btns[i].h)
            return &g_btns[i];
    return NULL;
}

static NavItem *HitNav(POINT dpt)
{
    int i;
    for (i = 0; i < NAV_COUNT; ++i)
        if (dpt.x >= NAV[i].x && dpt.x < NAV[i].x + NAV[i].w &&
            dpt.y >= NAV[i].y && dpt.y < NAV[i].y + NAV[i].h)
            return &NAV[i];
    return NULL;
}

static void DrawWindowGlyphs(HDC dc, Btn *b, int id)
{
    RECT r = DRECT(b->x, b->y, b->w, b->h);
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    COLORREF c = b->glow > 0.5f ? COL_TXT : COL_TXT_DIM;
    if (id == IDB_CLOSE && b->glow > 0.3f) {
        HBRUSH br = CreateSolidBrush(RGB(150, 44, 62));
        HRGN rg = CreateRoundRectRgn(r.left, r.top, r.right, r.bottom, 14, 14);
        FillRgn(dc, rg, br);
        DeleteObject(br); DeleteObject(rg);
        c = COL_TXT;
    } else if (b->glow > 0.05f) {
        HBRUSH br = CreateSolidBrush(RGB(26, 36, 66));
        HRGN rg = CreateRoundRectRgn(r.left, r.top, r.right, r.bottom, 14, 14);
        FillRgn(dc, rg, br);
        DeleteObject(br); DeleteObject(rg);
    }
    if (id == IDB_MINIMIZE) {
        HPEN pen = GeomPen(2, c), op;
        op = (HPEN)SelectObject(dc, pen);
        MoveToEx(dc, cx - 8, cy, NULL); LineTo(dc, cx + 8, cy);
        SelectObject(dc, op); DeleteObject(pen);
    } else if (id == IDB_MAXIMIZE) {
        HPEN pen = GeomPen(2, c), op;
        op = (HPEN)SelectObject(dc, pen);
        if (g_maximized) {
            Rectangle(dc, cx - 6, cy - 8, cx + 8, cy + 6);
            MoveToEx(dc, cx - 6, cy - 6, NULL); LineTo(dc, cx - 6, cy - 8);
            LineTo(dc, cx - 4, cy - 8);
            MoveToEx(dc, cx - 8, cy - 4, NULL); LineTo(dc, cx - 8, cy - 6);
        } else {
            RoundRect(dc, cx - 8, cy - 8, cx + 8, cy + 8, 4, 4);
        }
        SelectObject(dc, op); DeleteObject(pen);
    } else {
        HPEN pen = GeomPen(2, c), op;
        op = (HPEN)SelectObject(dc, pen);
        MoveToEx(dc, cx - 7, cy - 7, NULL); LineTo(dc, cx + 7, cy + 7);
        MoveToEx(dc, cx + 7, cy - 7, NULL); LineTo(dc, cx - 7, cy + 7);
        SelectObject(dc, op); DeleteObject(pen);
    }
}

static void DrawTitleBar(HDC dc)
{
    wchar_t v[64];
    if (g_heroDC)
        BlitSpriteStretch(dc, g_heroDC, g_heroW, g_heroH,
                          SX(24), SY(14), SW(44), SH(44), 255);
    DrawTextD(dc, APP_TITLE, 80, 8, 430, 48, g_fTitle, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    /* version pill */
    wfmt(v, 63, L"%ls", APP_VERSION);
    DGradientRRect(dc, 330, 20, 104, 28, 14, RGB(26, 22, 56), RGB(40, 28, 78), RGB(72, 56, 130));
    DrawTextD(dc, v, 330, 20, 104, 28, g_fPill, COL_PURPLE_HI,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        int i;
        for (i = 0; i < BTN_COUNT; ++i)
            if (BTN_DEF[i].id == IDB_MINIMIZE || BTN_DEF[i].id == IDB_MAXIMIZE ||
                BTN_DEF[i].id == IDB_CLOSE)
                DrawWindowGlyphs(dc, &g_btns[i], BTN_DEF[i].id);
    }
}

static void DrawNavGlyph(HDC dc, int page, int cx, int cy, COLORREF c)
{
    int s = SW(15) + 2;
    switch (page) {
    case PAGE_HOME:     DrawHomeGlyph(dc, cx, cy, s, c, 3); break;
    case PAGE_CONSOLE:  DrawConsoleGlyph(dc, cx, cy, s, c, 3); break;
    case PAGE_SETTINGS: DrawGearGlyph(dc, cx, cy, SW(12) + 2, c, 3); break;
    default:            DrawInfoGlyph(dc, cx, cy, s, c, 3); break;
    }
}

static COLORREF LerpCol(COLORREF a, COLORREF b, float t)
{
    int r = (int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t);
    int g = (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t);
    int bl = (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t);
    if (r > 255) r = 255; if (g > 255) g = 255; if (bl > 255) bl = 255;
    return RGB(r, g, bl);
}

static void DrawNav(HDC dc)
{
    int i;
    for (i = 0; i < NAV_COUNT; ++i) {
        NavItem *n = &NAV[i];
        BOOL active = (g_page == n->page);
        float glow = active ? 1.0f : n->glow;
        COLORREF ic = LerpCol(COL_TXT_DIM, COL_CYAN, glow);
        COLORREF lb = LerpCol(COL_TXT_DIM, COL_CYAN, glow);
        if (active) {
            DFillRRect(dc, n->x, n->y, n->w, n->h, 20,
                       RGB(13, 24, 48), RGB(32, 58, 94));
            DGradientRRect(dc, n->x + 8, n->y + 16, 4, n->h - 32, 2,
                           COL_CYAN, COL_BLUE, COL_CYAN);
        } else if (n->glow > 0.03f) {
            DFillRRect(dc, n->x, n->y, n->w, n->h, 20,
                       LerpCol(COL_CARD, RGB(20, 32, 60), n->glow), COL_CARD_BRD);
        }
        DrawNavGlyph(dc, n->page, SX(n->x + n->w / 2), SY(n->y + 30), ic);
        {
            RECT lr = DRECT(n->x, n->y + 42, n->w, 26);
            DrawTextBox(dc, n->label, lr, g_fNav, lb,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    if (g_heroDC)
        BlitSpriteStretch(dc, g_heroDC, g_heroW, g_heroH,
                          SX(34), SY(800), SW(64), SH(64), 255);
}

/* status card state */
static int ReadyState(void)
{
    if (g_hProc) {
        LONG ph = InterlockedCompareExchange(&g_adbPhase, 0, 0);
        if (ph == 6) return 2;      /* active */
        if (ph == 99) return 3;     /* failed */
        return 1;                   /* starting */
    }
    return 0;                       /* ready */
}

static const wchar_t *ReadyLabel(int st)
{
    switch (st) {
    case 1: return L"Booting";
    case 2: return L"Active";
    case 3: return L"Stopped";
    }
    return L"Ready";
}

static COLORREF ReadyColor(int st)
{
    switch (st) {
    case 1: return COL_AMBER;
    case 2: return COL_GREEN;
    case 3: return COL_RED;
    }
    return COL_GREEN;
}

static const wchar_t *ReadyTitle(int st)
{
    switch (st) {
    case 1: return L"Starting Android ...";
    case 2: return L"Alight Motion is running!";
    case 3: return L"Runtime stopped";
    }
    return L"Ready to Launch!";
}

static const wchar_t *ReadyBody(int st)
{
    switch (st) {
    case 1: return L"Please wait - the Android window will open.";
    case 2: return L"Close the Android window or press Launch again to stop.";
    case 3: return L"See the Console page and Logs folder for details.";
    }
    return L"Click the button above to open Alight Motion.";
}

static void DrawStatusCard(HDC dc, ULONGLONG now)
{
    int st = ReadyState();
    COLORREF cc = ReadyColor(st);
    ULONGLONG pulse = (now / 700) % 2;
    DFillRRect(dc, 250, 520, 545, 215, 24, COL_CARD, COL_CARD_BRD);
    /* top gradient accent line */
    DGradientRRect(dc, 270, 519, 200, 3, 1, COL_CYAN, COL_PURPLE, COL_CYAN);
    DrawAndroidGlyph(dc, SX(292), SY(556), COL_CYAN);
    DrawTextD(dc, L"Android Runtime Status", 320, 538, 300, 36, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    /* state pill */
    {
        const wchar_t *lab = ReadyLabel(st);
        DGradientRRect(dc, 626, 538, 142, 34, 17,
                       RGB(12 + (st == 3 ? 40 : 0), 40, 32), RGB(14, 44, 34), cc);
        DrawDot(dc, SX(650), SY(555), 10 + (int)pulse * 2, cc);
        DrawTextD(dc, lab, 660, 538, 100, 34, g_fBtn, cc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    /* body */
    if (st == 1) {
        DrawSpinner(dc, SX(330), SY(646), SW(34),
                    (double)((now % 1400)) / 1400.0, COL_AMBER);
    } else if (st == 3) {
        DrawCheckCircle(dc, SX(330), SY(646), SW(34), COL_RED, 4);
    } else {
        if (g_glowGreenDC)
            BlitSpriteStretch(dc, g_glowGreenDC, 128, 128,
                              SX(330) - SW(60), SY(646) - SH(60), SW(120), SH(120),
                              (BYTE)(st == 2 ? 120 : 70));
        DrawCheckCircle(dc, SX(330), SY(646), SW(34), cc, 5);
    }
    DrawTextD(dc, ReadyTitle(st), 392, 596, 370, 40, g_fCardBig, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, ReadyBody(st), 392, 640, 370, 60, g_fBody, COL_TXT_DIM,
              DT_LEFT | DT_WORDBREAK);
}

static void DrawInfoCard(HDC dc, ULONGLONG now)
{
    wchar_t v[64];
    (void)now;
    DFillRRect(dc, 830, 520, 575, 215, 24, COL_CARD, COL_CARD_BRD);
    DGradientRRect(dc, 850, 519, 200, 3, 1, COL_PURPLE, COL_CYAN, COL_PURPLE);
    DrawGearGlyph(dc, SX(872), SY(556), SW(12) + 2, COL_CYAN, 3);
    DrawTextD(dc, L"Runtime Info", 900, 538, 300, 36, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    /* rows */
    DrawChipGlyph(dc, SX(872), SY(596), COL_CYAN);
    DrawTextD(dc, L"Android Version", 906, 578, 220, 36, g_fLbl, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"9.0", 1080, 578, 120, 36, g_fVal, COL_TXT,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawChipGlyph(dc, SX(872), SY(636), COL_CYAN);
    DrawTextD(dc, L"RAM Allocated", 906, 618, 220, 36, g_fLbl, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wfmt(v, 63, L"%d GB", g_cfg.ramMB / 1024 ? g_cfg.ramMB / 1024 : 1);
    DrawTextD(dc, v, 1080, 618, 120, 36, g_fVal, COL_TXT,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawChipGlyph(dc, SX(872), SY(676), COL_CYAN);
    DrawTextD(dc, L"CPU Cores", 906, 658, 220, 36, g_fLbl, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wfmt(v, 63, L"%d", g_cfg.cores);
    DrawTextD(dc, v, 1080, 658, 120, 36, g_fVal, COL_TXT,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    /* separator + phone */
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(28, 46, 76)), op;
        op = (HPEN)SelectObject(dc, pen);
        MoveToEx(dc, SX(1224), SY(560), NULL); LineTo(dc, SX(1224), SY(700));
        SelectObject(dc, op); DeleteObject(pen);
    }
    DrawPhoneWire(dc, SX(1330), SY(632), SW(96), SH(168), COL_PURPLE);
}

static void DrawLaunchButton(HDC dc, ULONGLONG now)
{
    Btn *b = BtnById(IDB_START);
    RECT r;
    int gx, gy, gw, gh;
    float pulse;
    if (!b) return;
    pulse = 0.5f + 0.5f * (float)sin((double)(now % 1600) / 1600.0 * 6.28318);
    gx = SX(b->x - 34); gy = SY(b->y - 34);
    gw = SW(b->w + 68); gh = SH(b->h + 68);
    if (g_glowCyanDC && g_glowPurpleDC) {
        BYTE a = (BYTE)(110 + b->glow * 90 + (g_hProc ? pulse * 60 : 0));
        BlitSpriteStretch(dc, g_glowCyanDC, 128, 128, gx - gw / 8, gy, gw, gh, a);
        BlitSpriteStretch(dc, g_glowPurpleDC, 128, 128, gx + gw / 8, gy, gw, gh,
                          (BYTE)(90 + b->glow * 90 + (g_hProc ? pulse * 60 : 0)));
    }
    r = DRECT(b->x, b->y, b->w, b->h);
    (void)r;
    DGradientRRect(dc, b->x, b->y, b->w, b->h, 33,
                   LerpCol(RGB(10, 16, 36), RGB(18, 30, 62), b->glow),
                   LerpCol(RGB(12, 14, 38), RGB(24, 22, 62), b->glow),
                   COL_CARD_BRD);
    NeonStroke(dc, SX(b->x), SY(b->y), SW(b->w), SH(b->h), SW(33),
               COL_CYAN, COL_PURPLE, 2);
    if (g_hProc) {
        DrawSpinner(dc, SX(b->x + 130), SY(b->y + b->h / 2), SW(16) + 2,
                    (double)((now % 1200)) / 1200.0, COL_CYAN);
        DrawTextD(dc, L"Starting Android ...", b->x + 170, b->y, b->w - 200, b->h,
                  g_fBig, COL_TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        int dy = b->down ? 1 : 0;
        DrawPlayGlyph(dc, SX(b->x + 128), SY(b->y + b->h / 2 + dy), SW(16), COL_CYAN);
        DrawTextD(dc, L"Launch Alight Motion", b->x + 150, b->y + dy, b->w - 220, b->h,
                  g_fBig, COL_TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawChevron(dc, SX(b->x + b->w - 44), SY(b->y + b->h / 2 + dy), SW(16),
                    LerpCol(RGB(120, 92, 220), COL_PURPLE_HI, b->glow), 3);
    }
}

static void DrawHome(HDC dc, ULONGLONG now)
{
    float fy = (float)sin((double)(now % 2400) / 2400.0 * 6.28318);
    int iy = 168 + (int)(fy * 6.0f);
    float pulse = 0.5f + 0.5f * (float)sin((double)(now % 2200) / 2200.0 * 6.28318);
    /* hero glow + tile */
    if (g_glowCyanDC)
        BlitSpriteStretch(dc, g_glowCyanDC, 128, 128,
                          SX(800 - 110), SY(iy - 110 + 60), SW(220), SH(220),
                          (BYTE)(80 + pulse * 50));
    if (g_heroDC)
        BlitSpriteStretch(dc, g_heroDC, g_heroW, g_heroH,
                          SX(740), SY(iy), SW(120), SH(120), 255);
    else
        DrawBrandSpiral(dc, SX(800), SY(iy + 60), SW(48), 1.0, COL_CYAN, COL_PURPLE);
    /* wordmark: "Alight " white + "Motion" cyan */
    {
        SIZE w1, w2;
        int total, x0, yTxt = SY(302);
        SelectObject(dc, g_fHero);
        GetTextExtentPoint32W(dc, L"Alight ", 7, &w1);
        GetTextExtentPoint32W(dc, L"Alight Motion", 13, &w2);
        total = w2.cx;
        x0 = SX(800) - total / 2;
        SetTextColor(dc, COL_TXT);
        TextOutW(dc, x0, yTxt, L"Alight ", 7);
        SetTextColor(dc, COL_CYAN);
        TextOutW(dc, x0 + w1.cx, yTxt, L"Motion", 6);
    }
    DrawTextD(dc, L"Create   ·   Edit   ·   Inspire", 500, 360, 600, 30, g_fTag,
              COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawLaunchButton(dc, now);
    DrawStatusCard(dc, now);
    DrawInfoCard(dc, now);
}

static void DrawPillBtn(HDC dc, Btn *b, const wchar_t *label, COLORREF txt)
{
    COLORREF fill = LerpCol(RGB(15, 23, 46), RGB(22, 34, 64), b->glow);
    COLORREF brd = LerpCol(RGB(38, 62, 102), COL_CYAN_DK, b->glow);
    if (b->down) fill = RGB(26, 40, 74);
    DFillRRect(dc, b->x, b->y, b->w, b->h, b->h / 2, fill, brd);
    DrawTextD(dc, label, b->x, b->y, b->w, b->h, g_fPill,
              LerpCol(txt, COL_CYAN, b->glow), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void DrawStepper(HDC dc, Btn *b, wchar_t glyph)
{
    COLORREF fill = LerpCol(RGB(17, 27, 52), RGB(26, 42, 78), b->glow);
    COLORREF brd = LerpCol(RGB(38, 62, 102), COL_CYAN_DK, b->glow);
    RECT r = DRECT(b->x, b->y, b->w, b->h);
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    HPEN pen = GeomPen(2, LerpCol(COL_TXT_DIM, COL_CYAN, b->glow)), op;
    DFillRRect(dc, b->x, b->y, b->w, b->h, 14, fill, brd);
    op = (HPEN)SelectObject(dc, pen);
    if (glyph == L'-') {
        MoveToEx(dc, cx - 8, cy, NULL); LineTo(dc, cx + 8, cy);
    } else {
        MoveToEx(dc, cx - 8, cy, NULL); LineTo(dc, cx + 8, cy);
        MoveToEx(dc, cx, cy - 8, NULL); LineTo(dc, cx, cy + 8);
    }
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawToggleBtn(HDC dc, Btn *b, const wchar_t *label, BOOL on)
{
    COLORREF fill = on ? RGB(10, 46, 38) : RGB(18, 24, 48);
    COLORREF brd = on ? COL_GREEN : RGB(44, 54, 88);
    COLORREF txt = on ? COL_GREEN : COL_TXT_DIM;
    float gl = b->glow;
    if (gl > 0.03f) {
        fill = LerpCol(fill, on ? RGB(16, 64, 50) : RGB(28, 36, 66), gl);
        brd = LerpCol(brd, on ? COL_GREEN : COL_CYAN_DK, gl);
    }
    if (b->down) fill = LerpCol(fill, RGB(30, 60, 70), 0.5f);
    DFillRRect(dc, b->x, b->y, b->w, b->h, 22, fill, brd);
    DrawDot(dc, SX(b->x + 24), SY(b->y + b->h / 2), 10, on ? COL_GREEN : COL_TXT_FAINT);
    DrawTextD(dc, label, b->x + 34, b->y, b->w - 44, b->h, g_fPill, txt,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static void DrawConsolePage(HDC dc, ULONGLONG now)
{
    DrawTextD(dc, L"Console", 150, 84, 500, 50, g_fPage, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Live output from the Android runtime and launcher logs.",
              150, 138, 700, 26, g_fBody, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b;
        b = BtnById(IDB_RESTART);
        if (b) DrawPillBtn(dc, b, L"Restart Runtime", COL_TXT);
        b = BtnById(IDB_LOGS2);
        if (b) DrawPillBtn(dc, b, L"Open Logs", COL_TXT);
        b = BtnById(IDB_REFRESH);
        if (b) DrawPillBtn(dc, b, L"Refresh", COL_TXT);
    }
    /* terminal card */
    DFillRRect(dc, 150, 172, 1430, 608, 20, COL_TERMINAL, RGB(26, 44, 72));
    /* header strip */
    {
        RECT hr = DRECT(150, 172, 1430, 48);
        HBRUSH br = CreateSolidBrush(RGB(11, 17, 36));
        HRGN rg = CreateRoundRectRgn(hr.left, hr.top, hr.right, hr.bottom, 20, 20);
        FillRgn(dc, rg, br);
        DeleteObject(br);
        DrawDot(dc, SX(182), SY(196), 12, COL_RED);
        DrawDot(dc, SX(202), SY(196), 12, COL_AMBER);
        DrawDot(dc, SX(222), SY(196), 12, COL_GREEN);
        DrawTextD(dc, L"Guest-Serial.log  —  tail (auto-refresh)", 260, 172, 700, 48,
                  g_fMono, COL_TXT_FAINT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (g_lastSerialLine[0]) {
            COLORREF c = COL_GREEN;
            ULONGLONG since = now - g_serialLastChange;
            if (since > 240000) c = COL_RED;
            else if (since > 120000) c = COL_AMBER;
            DrawTextD(dc, L"Last event:", 900, 172, 110, 48, g_fMono, COL_TXT_FAINT,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            DrawTextBox(dc, g_lastSerialLine, DRECT(1014, 176, 540, 40),
                        g_fMono, c, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    {
        RECT body = DRECT(172, 232, 1386, 528);
        DrawTextBox(dc, g_consoleText, body, g_fMono, RGB(148, 174, 212),
                    DT_LEFT | DT_WORDBREAK);
    }
    {
        static const wchar_t *ST[] = {
            L"kernel", L"init-1", L"init-2", L"ueventd", L"services", L"booted"
        };
        int i;
        for (i = 0; i < 6; ++i) {
            COLORREF c = (g_bootStage > i) ? COL_CYAN : RGB(40, 52, 80);
            COLORREF t = (g_bootStage > i) ? COL_TXT_DIM : COL_TXT_FAINT;
            DrawDot(dc, SX(180 + i * 150), SY(802), 12, c);
            DrawTextD(dc, ST[i], 194 + i * 150, 788, 130, 28, g_fMono, t,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

static void DrawSettingsPage(HDC dc, ULONGLONG now)
{
    wchar_t v[64];
    (void)now;
    DrawTextD(dc, L"Settings", 150, 84, 500, 50, g_fPage, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Configure the Android runtime used by the launcher.",
              150, 138, 700, 26, g_fBody, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    /* RAM card */
    DFillRRect(dc, 165, 210, 610, 165, 22, COL_CARD, COL_CARD_BRD);
    DrawTextD(dc, L"RAM Allocation", 200, 232, 400, 34, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Memory assigned to Android", 200, 268, 400, 26, g_fBody,
              COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wfmt(v, 63, L"%d MB", g_cfg.ramMB);
    DrawTextD(dc, v, 289, 288, 256, 52, g_fVal, COL_CYAN,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_RAM_M);
        if (b) DrawStepper(dc, b, L'-');
        b = BtnById(IDB_RAM_P);
        if (b) DrawStepper(dc, b, L'+');
    }
    /* CPU card */
    DFillRRect(dc, 825, 210, 610, 165, 22, COL_CARD, COL_CARD_BRD);
    DrawTextD(dc, L"CPU Cores", 860, 232, 400, 34, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Virtual processor count", 860, 268, 400, 26, g_fBody,
              COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wfmt(v, 63, L"%d", g_cfg.cores);
    DrawTextD(dc, v, 949, 288, 256, 52, g_fVal, COL_CYAN,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_CPU_M);
        if (b) DrawStepper(dc, b, L'-');
        b = BtnById(IDB_CPU_P);
        if (b) DrawStepper(dc, b, L'+');
    }
    /* Debug toggle card */
    DFillRRect(dc, 165, 410, 295, 165, 22, COL_CARD, COL_CARD_BRD);
    DrawTextD(dc, L"Diagnostics", 200, 432, 240, 34, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Verbose QEMU errors", 200, 468, 240, 26, g_fBody, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_DEBUG);
        if (b) DrawToggleBtn(dc, b,
                             g_cfg.debugMode ? L"Debug: On" : L"Debug: Off",
                             g_cfg.debugMode != 0);
    }
    /* Idle poll card */
    DFillRRect(dc, 480, 410, 295, 165, 22, COL_CARD, COL_CARD_BRD);
    DrawTextD(dc, L"Idle Poll", 515, 432, 240, 34, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Last-resort boot fix", 515, 468, 240, 26, g_fBody, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_IDLEPOLL);
        if (b) DrawToggleBtn(dc, b,
                             g_idlePoll ? L"IdlePoll: On" : L"IdlePoll: Off",
                             g_idlePoll != 0);
    }
    /* Resolution card */
    DFillRRect(dc, 795, 410, 640, 165, 22, COL_CARD, COL_CARD_BRD);
    DrawTextD(dc, L"Display Resolution", 830, 432, 400, 34, g_fCard, COL_TXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Lower values can reduce rendering load", 830, 468, 400, 26,
              g_fBody, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_RES);
        if (b) DrawPillBtn(dc, b, g_cfg.resolution, COL_CYAN);
    }
    /* quick actions */
    DrawTextD(dc, L"Quick Actions", 165, 610, 400, 30, g_fCard, COL_TXT_DIM,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_DATA);
        if (b) DrawPillBtn(dc, b, L"Open Data", COL_TXT);
        b = BtnById(IDB_LOGS);
        if (b) DrawPillBtn(dc, b, L"Open Logs", COL_TXT);
        b = BtnById(IDB_HELP);
        if (b) DrawPillBtn(dc, b, L"Help (HTML)", COL_TXT);
    }
}

static void DrawAboutPage(HDC dc, ULONGLONG now)
{
    float pulse = 0.5f + 0.5f * (float)sin((double)(now % 2200) / 2200.0 * 6.28318);
    (void)pulse;
    DFillRRect(dc, 350, 170, 900, 590, 26, COL_CARD, COL_CARD_BRD);
    if (g_glowCyanDC)
        BlitSpriteStretch(dc, g_glowCyanDC, 128, 128,
                          SX(800 - 90), SY(240 - 90), SW(180), SH(180),
                          (BYTE)(70 + pulse * 40));
    if (g_heroDC)
        BlitSpriteStretch(dc, g_heroDC, g_heroW, g_heroH,
                          SX(735), SY(215), SW(130), SH(130), 255);
    DrawTextD(dc, APP_TITLE, 450, 366, 700, 56, g_fPage, COL_TXT,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DGradientRRect(dc, 745, 434, 110, 34, 17, RGB(26, 22, 56), RGB(40, 28, 78),
                   RGB(72, 56, 130));
    DrawTextD(dc, APP_VERSION, 745, 434, 110, 34, g_fPill, COL_PURPLE_HI,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"A lightweight native Windows launcher for the Android runtime.",
              450, 490, 700, 30, g_fBody, COL_TXT_DIM,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Create  ·  Edit  ·  Inspire", 450, 524, 700, 30, g_fBody,
              COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Win32  ·  QEMU  ·  WHPX  ·  ADB", 450, 570, 700, 30, g_fPill,
              COL_TXT_FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextD(dc, L"Runtime: Android-x86 9.0 (houdini)  ·  Data: 32 GB qcow2",
              450, 600, 700, 28, g_fBody, COL_TXT_FAINT,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        Btn *b = BtnById(IDB_HELP2);
        if (b) DrawPillBtn(dc, b, L"Open Help (HTML)", COL_TXT);
    }
}

static void DrawFooter(HDC dc, ULONGLONG now)
{
    ULONGLONG pulse = (now / 800) % 2;
    COLORREF dot = g_hProc ? COL_GREEN : COL_CYAN;
    DrawDot(dc, SX(38), SY(878), 12 + (int)pulse * 2, dot);
    DrawTextD(dc, L"Alight Motion Portable   ·   " APP_VERSION, 60, 862, 500, 32,
              g_fPill, COL_TXT_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextRtlD(dc, g_tStatus, 700, 860, 840, 36, g_fPersian, COL_TXT_DIM,
                 DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

static void DrawPageBody(HDC dc, ULONGLONG now)
{
    int slide = 0;
    ULONGLONG dt;
    if (g_pageAnimStart) {
        dt = now - g_pageAnimStart;
        if (dt < PAGE_ANIM_MS)
            slide = (int)((1.0 - EaseOut((double)dt / PAGE_ANIM_MS)) * 36);
        else
            g_pageAnimStart = 0;
    }
    if (slide) {
        HRGN rg;
        RECT cr = DRECT(140, 76, 1450, 780);
        rg = CreateRectRgn(cr.left, cr.top, cr.right, cr.bottom + SW(slide));
        SelectClipRgn(dc, rg);
        g_oy += SH(slide);
        switch (g_page) {
        case PAGE_HOME:     DrawHome(dc, now); break;
        case PAGE_CONSOLE:  DrawConsolePage(dc, now); break;
        case PAGE_SETTINGS: DrawSettingsPage(dc, now); break;
        default:            DrawAboutPage(dc, now); break;
        }
        g_oy -= SH(slide);
        SelectClipRgn(dc, NULL);
        DeleteObject(rg);
    } else {
        switch (g_page) {
        case PAGE_HOME:     DrawHome(dc, now); break;
        case PAGE_CONSOLE:  DrawConsolePage(dc, now); break;
        case PAGE_SETTINGS: DrawSettingsPage(dc, now); break;
        default:            DrawAboutPage(dc, now); break;
        }
    }
}

/* ================================================================== */
/*  Backbuffer + paint                                                 */
/* ================================================================== */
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

static void EnsureBackBuffer(int w, int h)
{
    HDC screen;
    if (g_backDC && g_backW == w && g_backH == h) return;
    DestroyBackBuffer();
    screen = GetDC(NULL);
    g_backDC = CreateCompatibleDC(screen);
    g_backBmp = CreateCompatibleBitmap(screen, w, h);
    ReleaseDC(NULL, screen);
    g_backOldBmp = (HBITMAP)SelectObject(g_backDC, g_backBmp);
    g_backW = w; g_backH = h;
}

static void SetViewScale(int cw, int ch)
{
    float sc = (float)cw / WIN_W;
    if (ch * WIN_W < cw * WIN_H) sc = (float)ch / WIN_H;
    if (sc <= 0) sc = 0.1f;
    g_sc = sc;
    g_ox = (cw - (int)(WIN_W * sc)) / 2;
    g_oy = (ch - (int)(WIN_H * sc)) / 2;
}

static void OnPaint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    ULONGLONG now = GetTickCount64();
    GetClientRect(hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) { EndPaint(hwnd, &ps); return; }
    SetCheckpoint(L"paint");
    EnsureBackBuffer(rc.right, rc.bottom);
    SetViewScale(rc.right, rc.bottom);
    MakeFonts(g_sc);
    SetBkMode(g_backDC, TRANSPARENT);
    /* background: baked neon waves */
    if (!g_bgDC || g_bgW != rc.right || g_bgH != rc.bottom) {
        BakeBackground(rc.right, rc.bottom);
        g_bgW = rc.right; g_bgH = rc.bottom;
    }
    BitBlt(g_backDC, 0, 0, rc.right, rc.bottom, g_bgDC, 0, 0, SRCCOPY);
    DrawTitleBar(g_backDC);
    DrawNav(g_backDC);
    DrawPageBody(g_backDC, now);
    DrawFooter(g_backDC, now);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, g_backDC, 0, 0, SRCCOPY);
    EndPaint(hwnd, &ps);
}

/* ================================================================== */
/*  Splash                                                             */
/* ================================================================== */
#define SPLASH_W 560
#define SPLASH_H 430

static double SplashEase(double k)
{
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    { double x = 1.0 - k; return 1.0 - x * x * x; }
}

static void SplashPaint(HWND hwnd, HDC dc)
{
    ULONGLONG t = GetTickCount64() - g_splashStart;
    RECT r;
    int cx = SPLASH_W / 2, cy = 165;
    double k, dy;
    if (!g_splashMem) return;
    SetBkMode(g_splashMem, TRANSPARENT);
    BitBlt(g_splashMem, 0, 0, SPLASH_W, SPLASH_H, g_splashBG, 0, 0, SRCCOPY);
    /* glow behind the tile */
    if (g_glowCyanDC) {
        int gr = 150 + (int)(18 * sin(t / 260.0));
        BlitSpriteStretch(g_splashMem, g_glowCyanDC, 128, 128,
                          cx - gr, cy - gr, gr * 2, gr * 2,
                          (BYTE)(110 * SplashEase((double)(t - 100) / 400.0)));
    }
    /* ring sweep */
    k = (double)(t - 420) / 680.0;
    if (k > 0)
        ArcSeg(g_splashMem, cx, cy, 86, 140.0, 140.0 + 250.0 * SplashEase(k), 3, COL_CYAN);
    /* hero tile: overshoot pop */
    k = (double)(t - 150) / 780.0;
    if (k > 0) {
        double s = 0.55 + 0.45 * EaseOutBack(k);
        int d = (int)(120 * s);
        BYTE a = (BYTE)(255 * SplashEase((double)(t - 150) / 260.0));
        if (g_heroDC) {
            BlitSpriteStretch(g_splashMem, g_heroDC, g_heroW, g_heroH,
                              cx - d / 2, cy - d / 2, d, d, a);
        } else {
            DrawBrandSpiral(g_splashMem, cx, cy, d / 2, 1.0, COL_CYAN, COL_PURPLE);
        }
    }
    /* wordmark */
    k = (double)(t - 1050) / 460.0;
    if (k > 0) {
        SIZE w1, w2;
        int x0;
        BYTE a = (BYTE)(255 * SplashEase((double)(t - 1050) / 300.0));
        dy = (1.0 - SplashEase(k)) * 22;
        SelectObject(g_splashMem, g_fSplashW);
        GetTextExtentPoint32W(g_splashMem, L"Alight ", 7, &w1);
        GetTextExtentPoint32W(g_splashMem, L"Alight Motion", 13, &w2);
        x0 = cx - w2.cx / 2;
        SetTextColor(g_splashMem, COL_TXT);
        TextOutW(g_splashMem, x0, (int)(268 + dy), L"Alight ", 7);
        SetTextColor(g_splashMem, COL_CYAN);
        TextOutW(g_splashMem, x0 + w1.cx, (int)(268 + dy), L"Motion", 6);
        (void)a;
    }
    k = (double)(t - 1300) / 420.0;
    if (k > 0) {
        dy = (1.0 - SplashEase(k)) * 12;
        r.left = 60; r.top = (int)(340 + dy); r.right = SPLASH_W - 60;
        r.bottom = (int)(370 + dy);
        DrawTextSplash(g_splashMem, L"Create   ·   Edit   ·   Inspire", r, g_fSplashT,
                       COL_TXT_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    /* progress line */
    if (t > 1500) {
        double p = (t - 1500) / 620.0; if (p > 1) p = 1;
        GradientRRect(g_splashMem, cx - 90, SPLASH_H - 38, (int)(180 * p), 4, 2,
                      COL_CYAN, COL_PURPLE, COL_CYAN);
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
            if (t < 260)          alpha = (int)(t * 255 / 260);
            else if (t < 2260)    alpha = 255;
            else                  alpha = (int)(255 * (2510 - t) / 250);
            if (alpha < 0) alpha = 0;
            if (alpha > 255) alpha = 255;
            SetLayeredWindowAttributes(hwnd, 0, (BYTE)alpha, LWA_ALPHA);
            if (t >= 2510) { FinishSplash(); return 0; }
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
        if (g_splashBG) {
            if (g_splashBGOld) SelectObject(g_splashBG, g_splashBGOld);
            if (g_splashBGBmp) DeleteObject(g_splashBGBmp);
            DeleteDC(g_splashBG);
        }
        g_splashMem = NULL; g_splashMemBmp = NULL; g_splashMemOld = NULL;
        g_splashBG = NULL; g_splashBGBmp = NULL; g_splashBGOld = NULL;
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
    HRGN rg;

    SetCheckpoint(L"splash");
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SplashProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"AMPSplash7";
    RegisterClassExW(&wc);

    wdc = GetDC(NULL);
    g_splashMem = CreateCompatibleDC(wdc);
    g_splashMemBmp = CreateCompatibleBitmap(wdc, SPLASH_W, SPLASH_H);
    g_splashMemOld = (HBITMAP)SelectObject(g_splashMem, g_splashMemBmp);
    BakeSplashBackground(SPLASH_W, SPLASH_H);
    ReleaseDC(NULL, wdc);

    /* splash fonts (fixed size) */
    {
        const wchar_t *faceSemi = FaceSemi();
        g_fSplashW = CreateFontW(-42, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                 g_fNunitoExtra ? L"Nunito ExtraBold" : faceSemi);
        g_fSplashT = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                 F_REG());
    }

    sx = (GetSystemMetrics(SM_CXSCREEN) - SPLASH_W) / 2;
    sy = (GetSystemMetrics(SM_CYSCREEN) - SPLASH_H) / 2 - 50;
    if (sy < 16) sy = 16;

    g_splashStart = GetTickCount64();
    g_hSplash = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                L"AMPSplash7", L"", WS_POPUP,
                                sx, sy, SPLASH_W, SPLASH_H,
                                NULL, NULL, hInst, NULL);
    if (!g_hSplash) {
        g_splashDone = TRUE;
        return;
    }
    rg = CreateRoundRectRgn(0, 0, SPLASH_W + 1, SPLASH_H + 1, 44, 44);
    SetWindowRgn(g_hSplash, rg, FALSE);
    SetLayeredWindowAttributes(g_hSplash, 0, 0, LWA_ALPHA);
    SetTimer(g_hSplash, SPLASH_TIMER_ID, 16, NULL);
    ShowWindow(g_hSplash, SW_SHOW);
    UpdateWindow(g_hSplash);
    while (!g_splashDone && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

/* ================================================================== */
/*  Animation heartbeat (dirty rects only)                             */
/* ================================================================== */
static void AnimTick(HWND hwnd)
{
    ULONGLONG now = GetTickCount64();
    BOOL active = FALSE;
    RECT u, cr;
    int i;
    BOOL any = FALSE;

    /* entrance: layered fade-in of the whole window */
    if (g_entranceStart) {
        ULONGLONG dt = now - g_entranceStart;
        int a = (int)(255 * (long long)dt / 240);
        if (a > 255) a = 255;
        SetLayeredWindowAttributes(hwnd, 0, (BYTE)a, LWA_ALPHA);
        if (dt >= 240) g_entranceStart = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        active = TRUE;
    }

    /* page transition */
    if (g_pageAnimStart && now < g_pageAnimStart + PAGE_ANIM_MS) {
        RECT r = { 140, 76, 140 + 1450, 76 + 790 };
        if (!any) { u = r; any = TRUE; } else UnionRect(&u, &u, &r);
        active = TRUE;
    } else g_pageAnimStart = 0;

    /* hover glow easing */
    for (i = 0; i < BTN_COUNT; ++i) {
        float target = (g_btns[i].hover || g_btns[i].down) ? 1.0f : 0.0f;
        if (fabsf(g_btns[i].glow - target) > 0.02f) {
            g_btns[i].glow += (target - g_btns[i].glow) * 0.28f;
            if (fabsf(g_btns[i].glow - target) <= 0.02f) g_btns[i].glow = target;
            {
                RECT r = { g_btns[i].x - 14, g_btns[i].y - 14,
                           g_btns[i].x - 14 + g_btns[i].w + 28,
                           g_btns[i].y - 14 + g_btns[i].h + 28 };
                if (!any) { u = r; any = TRUE; } else UnionRect(&u, &u, &r);
                active = TRUE;
            }
        }
    }
    for (i = 0; i < NAV_COUNT; ++i) {
        float target = (g_hoverNav == i || g_page == NAV[i].page) ? 1.0f : 0.0f;
        if (fabsf(NAV[i].glow - target) > 0.02f) {
            NAV[i].glow += (target - NAV[i].glow) * 0.25f;
            if (fabsf(NAV[i].glow - target) <= 0.02f) NAV[i].glow = target;
            {
                RECT r = { NAV[i].x - 8, NAV[i].y - 8,
                           NAV[i].x - 8 + NAV[i].w + 16,
                           NAV[i].y - 8 + NAV[i].h + 16 };
                if (!any) { u = r; any = TRUE; } else UnionRect(&u, &u, &r);
                active = TRUE;
            }
        }
    }

    /* running: launch button + status pill + footer dot pulse */
    if (g_hProc) {
        RECT r = { 520, 372, 520 + 560, 372 + 130 };
        if (!any) { u = r; any = TRUE; } else UnionRect(&u, &u, &r);
        { RECT r2 = { 600, 520, 600 + 200, 520 + 90 }; UnionRect(&u, &u, &r2); }
        { RECT r3 = { 16, 850, 16 + 640, 850 + 46 }; UnionRect(&u, &u, &r3); }
        active = TRUE;
    }
    /* home page idle life: hero float + glow pulse */
    if (g_page == PAGE_HOME) {
        RECT r = { 650, 120, 650 + 300, 120 + 290 };
        if (!any) { u = r; any = TRUE; } else UnionRect(&u, &u, &r);
        { RECT r2 = { 250, 520, 250 + 545, 520 + 215 }; UnionRect(&u, &u, &r2); }
        active = TRUE;
    }

    if (active && any) {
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
/*  Extra input mapping                                                */
/* ================================================================== */
static void DesignToClient(const RECT *dr, RECT *cr)
{
    cr->left = SX(dr->left); cr->top = SY(dr->top);
    cr->right = SX(dr->right); cr->bottom = SY(dr->bottom);
}

static POINT ToDesignPoint(HWND hwnd, POINT pt)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    (void)rc;
    pt.x = (int)((pt.x - g_ox) / g_sc);
    pt.y = (int)((pt.y - g_oy) / g_sc);
    return pt;
}

static void UpdateHover(HWND hwnd, POINT dpt)
{
    int i;
    Btn *hit = HitButton(dpt);
    NavItem *nav = HitNav(dpt);
    BOOL changed = FALSE;
    int navIdx = -1;
    for (i = 0; i < NAV_COUNT; ++i)
        if (nav == &NAV[i]) navIdx = i;
    if (navIdx != g_hoverNav) { g_hoverNav = navIdx; changed = TRUE; }
    for (i = 0; i < BTN_COUNT; ++i) {
        BOOL inside = (&g_btns[i] == hit);
        if (g_btns[i].hover != inside) { g_btns[i].hover = inside; changed = TRUE; }
    }
    if (changed) {
        InvalidateRect(hwnd, NULL, FALSE);
        AnimTick(hwnd);
    }
    (void)changed;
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

static void ToggleMaximize(HWND hwnd)
{
    if (!g_maximized) {
        RECT wa;
        GetWindowRect(hwnd, &g_restoreRect);
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        SetWindowPos(hwnd, NULL, wa.left, wa.top,
                     wa.right - wa.left, wa.bottom - wa.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        g_maximized = TRUE;
    } else {
        int rw = g_restoreRect.right - g_restoreRect.left;
        int rh = g_restoreRect.bottom - g_restoreRect.top;
        if (rw <= 0 || rh <= 0) { rw = 1120; rh = 630; }
        SetWindowPos(hwnd, NULL, g_restoreRect.left, g_restoreRect.top, rw, rh,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        g_maximized = FALSE;
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static void OnBtn(HWND hwnd, int id)
{
    switch (id) {
    case IDB_CLOSE:
        SendMessageW(hwnd, WM_CLOSE, 0, 0);
        break;
    case IDB_MINIMIZE:
        ShowWindow(hwnd, SW_MINIMIZE);
        break;
    case IDB_MAXIMIZE:
        ToggleMaximize(hwnd);
        break;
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
        for (k = 0; k < 4; ++k)
            if (lstrcmpiW(g_cfg.resolution, list[k]) == 0) { cur = k; break; }
        wcsncpy(g_cfg.resolution, list[(cur + 1) % 4], 31);
        g_cfg.resolution[31] = 0;
        SaveOptions(); break;
    }
    case IDB_DATA: {
        wchar_t p[MAX_PATH];
        wfmt(p, MAX_PATH, L"%ls\\Data", g_baseDir);
        OpenFolder(p);
        break;
    }
    case IDB_LOGS:
        OpenFolder(g_logDir);
        break;
    case IDB_LOGS2:
        OpenFolder(g_logDir);
        break;
    case IDB_HELP2:
        if (g_helpPath[0]) ShellOpenFile(g_helpPath);
        else OpenFolder(g_logDir);
        break;
    case IDB_HELP:
        if (g_helpPath[0]) ShellOpenFile(g_helpPath);
        else OpenFolder(g_logDir);
        break;
    case IDB_DEBUG:
        g_cfg.debugMode = g_cfg.debugMode ? 0 : 1;
        SaveOptions();
        LogW_(g_cfg.debugMode ? L"DebugMode -> 1 (guest_errors on)"
                              : L"DebugMode -> 0");
        break;
    case IDB_IDLEPOLL:
        g_idlePoll = g_idlePoll ? 0 : 1;
        SaveOptions();
        LogW_(g_idlePoll ? L"IdlePoll -> 1 (idle=poll appended)"
                         : L"IdlePoll -> 0");
        break;
    case IDB_REFRESH:
        RefreshConsoleText();
        break;
    case IDB_RESTART:
        if (g_hProc) StopRuntime();
        StartRuntime(FALSE);
        break;
    }
    InvalidateRect(hwnd, NULL, FALSE);
    AnimTick(hwnd);
}

/* ================================================================== */
/*  WndProc                                                            */
/* ================================================================== */
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) return 0;               /* borderless: the whole window is client */
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        mmi->ptMinTrackSize.x = 900;
        mmi->ptMinTrackSize.y = 506;
        return 0;
    }
    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        POINT dpt;
        Btn *b;
        RECT rc;
        ScreenToClient(hwnd, &pt);
        GetClientRect(hwnd, &rc);
        if (!g_maximized) {
            const int E = 8;
            int west = pt.x < E;
            int east = pt.x >= rc.right - E;
            int top = pt.y < E;
            int bot = pt.y >= rc.bottom - E;
            if (top && west) return HTTOPLEFT;
            if (top && east) return HTTOPRIGHT;
            if (bot && west) return HTBOTTOMLEFT;
            if (bot && east) return HTBOTTOMRIGHT;
            if (west) return HTLEFT;
            if (east) return HTRIGHT;
            if (top) return HTTOP;
            if (bot) return HTBOTTOM;
        }
        dpt = ToDesignPoint(hwnd, pt);
        if (dpt.y >= 0 && dpt.y < 64) {
            b = HitButton(dpt);
            if (!b || (b != BtnById(IDB_CLOSE) && b != BtnById(IDB_MINIMIZE) &&
                       b != BtnById(IDB_MAXIMIZE)))
                return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        TRACKMOUSEEVENT tme;
        UpdateHover(hwnd, ToDesignPoint(hwnd, pt));
        tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd; tme.dwHoverTime = 0;
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: {
        int i;
        for (i = 0; i < BTN_COUNT; ++i) g_btns[i].hover = FALSE;
        g_hoverNav = -1;
        InvalidateRect(hwnd, NULL, FALSE);
        AnimTick(hwnd);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt = ToDesignPoint(hwnd, (POINT){ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        Btn *hit = HitButton(pt);
        if (hit) {
            hit->down = TRUE;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = ToDesignPoint(hwnd, (POINT){ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        Btn *hit = HitButton(pt);
        NavItem *nav = HitNav(pt);
        int i;
        ReleaseCapture();
        for (i = 0; i < BTN_COUNT; ++i) g_btns[i].down = FALSE;
        if (hit) {
            OnBtn(hwnd, BTN_DEF[hit - g_btns].id);
        } else if (nav) {
            g_page = nav->page;
            g_hoverNav = nav - NAV;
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
        if ((LONG)wp == 6 || (LONG)wp == 7) ForegroundQemu();
        if ((LONG)wp == 98) {
            /* native bridge needs one guest restart: stop QEMU cleanly,
             * keep the message visible, user presses Launch again.     */
            StopRuntime();
            SetStatus(L"%ls", AdbPhaseText(98));
        }
        InvalidateRect(hwnd, NULL, FALSE);
        AnimTick(hwnd);
        return 0;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        AnimTick(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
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
    case WM_DESTROY: {
        int i;
        if (g_hProc) StopRuntime();
        KillTimer(hwnd, TIMER_ID);
        if (g_animOn) { KillTimer(hwnd, ANIM_TIMER_ID); g_animOn = FALSE; }
        DestroyBackBuffer();
        if (g_bgDC) {
            if (g_bgOldBmp) SelectObject(g_bgDC, g_bgOldBmp);
            if (g_bgBmp) DeleteObject(g_bgBmp);
            DeleteDC(g_bgDC);
            g_bgDC = NULL; g_bgBmp = NULL; g_bgOldBmp = NULL;
        }
        if (g_heroDC) {
            if (g_heroOldBmp) SelectObject(g_heroDC, g_heroOldBmp);
            if (g_heroBmp) DeleteObject(g_heroBmp);
            DeleteDC(g_heroDC);
            g_heroDC = NULL; g_heroBmp = NULL; g_heroOldBmp = NULL;
        }
        if (g_glowCyanDC) {
            if (g_glowCyanOld) SelectObject(g_glowCyanDC, g_glowCyanOld);
            if (g_glowCyanBmp) DeleteObject(g_glowCyanBmp);
            DeleteDC(g_glowCyanDC);
        }
        if (g_glowPurpleDC) {
            if (g_glowPurpleOld) SelectObject(g_glowPurpleDC, g_glowPurpleOld);
            if (g_glowPurpleBmp) DeleteObject(g_glowPurpleBmp);
            DeleteDC(g_glowPurpleDC);
        }
        if (g_glowGreenDC) {
            if (g_glowGreenOld) SelectObject(g_glowGreenDC, g_glowGreenOld);
            if (g_glowGreenBmp) DeleteObject(g_glowGreenBmp);
            DeleteDC(g_glowGreenDC);
        }
        if (g_fTitle) DeleteObject(g_fTitle);
        if (g_fNav) DeleteObject(g_fNav);
        if (g_fHero) DeleteObject(g_fHero);
        if (g_fTag) DeleteObject(g_fTag);
        if (g_fBig) DeleteObject(g_fBig);
        if (g_fBtn) DeleteObject(g_fBtn);
        if (g_fCard) DeleteObject(g_fCard);
        if (g_fCardBig) DeleteObject(g_fCardBig);
        if (g_fBody) DeleteObject(g_fBody);
        if (g_fLbl) DeleteObject(g_fLbl);
        if (g_fVal) DeleteObject(g_fVal);
        if (g_fPage) DeleteObject(g_fPage);
        if (g_fMono) DeleteObject(g_fMono);
        if (g_fPersian) DeleteObject(g_fPersian);
        if (g_fPill) DeleteObject(g_fPill);
        if (g_fSplashW) DeleteObject(g_fSplashW);
        if (g_fSplashT) DeleteObject(g_fSplashT);
        for (i = 0; i < BTN_COUNT; ++i) { g_btns[i].hover = FALSE; g_btns[i].down = FALSE; }
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ================================================================== */
/*  Entry                                                              */
/* ================================================================== */
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int show)
{
    WNDCLASSEXW wc;
    MSG msg;
    wchar_t exePath[MAX_PATH];
    wchar_t *slash;
    int cx, cy, vw, vh, i;
    HANDLE mutex;
    HMODULE dwm;
    static const int DWMWA_WINDOW_CORNER_PREFERENCE_ = 33;
    int pref = 2;
    int scrW, scrH;

    (void)hPrev; (void)cmdLine; (void)show;

    SetUnhandledExceptionFilter(CrashFilter);

    mutex = CreateMutexW(NULL, TRUE, L"AlightMotionPortable_v7_Instance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND prev = FindWindowW(L"AlightMotionPortableWnd7", NULL);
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
    {
        wchar_t cfgDir[MAX_PATH];
        wfmt(cfgDir, MAX_PATH, L"%ls\\Config", g_baseDir);
        EnsureDir(cfgDir);
    }
    EnsureDir(g_logDir);
    EnsureDir(g_dataDir);
    SetCheckpoint(L"config");
    ReadConfig();
    ResolveHelpPath();
    ResolveApk();
    { SYSTEM_INFO si; GetSystemInfo(&si); g_hostCores = (int)si.dwNumberOfProcessors; if (g_hostCores < 1) g_hostCores = 1; }

    /* startup diagnostics — makes "it only logs, nothing runs" visible */
    LogW_(L"--- launcher start ---");
    LogW_(FileExistsW_(g_qemuExe) ? L"QEMU: found" : L"QEMU: MISSING (Runtime\\QEMU)");
    LogW_(g_isoPath[0] && FileExistsW_(g_isoPath) ? L"ISO: found" : L"ISO: MISSING (Runtime\\Android)");
    LogW_(FileExistsW_(g_kernelPath) ? L"Kernel: found" : L"Kernel: MISSING");
    LogW_(FileExistsW_(g_initrdPath) ? L"Initrd: found" : L"Initrd: MISSING");
    LogW_(FileExistsW_(g_diskPath) ? L"Data disk: exists" : L"Data disk: not created yet");
    LogW_(FileExistsW_(g_apkPath) ? L"APK: found" : L"APK: MISSING (App folder)");

    SetCheckpoint(L"fonts");
    LoadAppFonts();
    PickFaces();
    SetCheckpoint(L"assets");
    if (!LoadAlphaBlend()) LogW_(L"WARNING: msimg32 AlphaBlend unavailable - sprites disabled");
    MakeRadialSprite(&g_glowCyanDC, &g_glowCyanBmp, &g_glowCyanOld, COL_CYAN, 0.0f);
    MakeRadialSprite(&g_glowPurpleDC, &g_glowPurpleBmp, &g_glowPurpleOld, COL_PURPLE, 0.0f);
    MakeRadialSprite(&g_glowGreenDC, &g_glowGreenBmp, &g_glowGreenOld, COL_GREEN, 0.0f);
    BuildHeroSprite();

    for (i = 0; i < BTN_COUNT; ++i) {
        g_btns[i].kind = BTN_DEF[i].kind;
        g_btns[i].x = BTN_DEF[i].x; g_btns[i].y = BTN_DEF[i].y;
        g_btns[i].w = BTN_DEF[i].w; g_btns[i].h = BTN_DEF[i].h;
        g_btns[i].hover = FALSE; g_btns[i].down = FALSE; g_btns[i].glow = 0.0f;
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
    wc.lpszClassName = L"AlightMotionPortableWnd7";
    if (!RegisterClassExW(&wc)) return 1;

    /* normal floating window — NEVER a locked fullscreen:
     * ~82% of the screen, 16:9, centered, resizable on all edges */
    scrW = GetSystemMetrics(SM_CXSCREEN);
    scrH = GetSystemMetrics(SM_CYSCREEN);
    vw = scrW * 82 / 100;
    vh = vw * 9 / 16;
    if (vh > scrH * 84 / 100) {
        vh = scrH * 84 / 100;
        vw = vh * 16 / 9;
    }
    if (vw > WIN_W) { vw = WIN_W; vh = WIN_H; }
    cx = (scrW - vw) / 2;
    cy = (scrH - vh) / 2;

    SetCheckpoint(L"main-create");
    g_hWnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_LAYERED,
                             L"AlightMotionPortableWnd7", APP_TITLE,
                             WS_POPUP | WS_THICKFRAME | WS_SYSMENU |
                             WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
                             cx, cy, vw, vh,
                             NULL, NULL, hInst, NULL);
    if (!g_hWnd) return 2;

    dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm) {
        typedef HRESULT (WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);
        DwmSetAttrFn fn = (DwmSetAttrFn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        if (fn) fn(g_hWnd, (DWORD)DWMWA_WINDOW_CORNER_PREFERENCE_, (LPCVOID)&pref, sizeof(pref));
    }

    {
        RECT rc;
        GetClientRect(g_hWnd, &rc);
        SetViewScale(rc.right, rc.bottom);
        MakeFonts(g_sc);
        g_bgW = 0; g_bgH = 0;
    }

    RefreshConsoleText();
    SetInfo(L"Android runtime · WHPX");

    /* animated intro first, then the launcher fades in */
    RunSplash(hInst);

    SetCheckpoint(L"main-show");
    SetTimer(g_hWnd, TIMER_ID, TIMER_MS, NULL);
    g_entranceStart = GetTickCount64();   /* layered fade-in */
    SetLayeredWindowAttributes(g_hWnd, 0, 0, LWA_ALPHA);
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
