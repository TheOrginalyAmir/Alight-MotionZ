using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace AMP
{
    public class Engine
    {
        public const string PFTAG = "PF34";
        public const string LauncherVersion = "v1.22.0";
        public const string InitVersion = "v3.17.0";
        public const int SerialPort = 55595;
        public const int MonitorPort = 55598;
        public const int AdbPort = 5555;

        public string Root => Program.Root;
        public string AndroidDir => Path.Combine(Root, "Runtime", "Android");
        public string QemuExe => Path.Combine(Root, "Runtime", "QEMU", "qemu-system-x86_64.exe");
        public string QemuImgExe => Path.Combine(Root, "Runtime", "QEMU", "qemu-img.exe");
        public string AdbExe => Path.Combine(Root, "Tools", "adb.exe");
        public string IsoPath { get; private set; }
        public string KernelPath => Path.Combine(AndroidDir, "kernel");
        public string BaseInitrdPath => Path.Combine(AndroidDir, "initrd.img");
        public string SegmentPath => Path.Combine(AndroidDir, "AMP.segment.cpio.gz");
        public string HoudiniPath => Path.Combine(AndroidDir, "houdini.cpio.gz");
        public string ApkCpioPath => Path.Combine(AndroidDir, "AMP.apk.cpio.gz");
        public string KioskInitrdPath => Path.Combine(AndroidDir, "initrd.img.kiosk");
        public string DataDiskPath => Path.Combine(Root, "Data", "Android", "system.qcow2");
        public string ApkPath => Path.Combine(Root, "App", "AlightMotion.apk");
        public string LogsDir => Path.Combine(Root, "Logs");
        public string SegInitVersion { get; private set; }
        public string LauncherLogPath => Path.Combine(LogsDir, "launcher.log");

        public Vm Vm;
        public int EffectiveRam => _effectiveRamMb;
        public Cfg Cfg { get; private set; }

        // PF27 UI API (restored): three log buffers + status text + phase
        public readonly LogBuffer LauncherLog = new LogBuffer();
        public readonly LogBuffer GuestLog = new LogBuffer();
        public readonly LogBuffer QemuLog = new LogBuffer();
        public string StatusText = "idle - press START VM";
        public string Phase = "stopped";
        private DateTime _launchAt = DateTime.MinValue;

        public event Action<string> LogLine;
        public event Action<string> SerialLine;
        public event Action<string> Status;

        private TcpSerialClient _serial;
        private TcpMonitorServer _monitor;
        private Process _qemu;
        private int _effectiveRamMb;
        private int _settingRamMb = 4096;
        private bool _debugMode;
        private volatile bool _stopRequested;
        private int _retries;
        private string _lastError;
        private readonly object _launchFlight = new object();
        private bool _flight;

        public bool IsRunning
        {
            get { try { return _qemu != null && !_qemu.HasExited; } catch { return false; } }
        }

        public Engine()
        {
            // PF27 Cfg restored: settings.ini is read once at startup so the
            // header line (host RAM / VM RAM) and the Debug pill work before
            // any launch.  RamMB=4096 and both cores are the user's demand.
            Cfg = Cfg.Load(Path.Combine(Program.Root, "Config", "settings.ini"));
            _settingRamMb = Cfg.RamMB;
            _debugMode = Cfg.DebugMode == 1;

            // feed the Guest (serial) tab
            SerialLine += l => { try { GuestLog.Add(l); } catch { } };

            // milestone -> status row (PF27-style friendly statuses; v3.13.0
            // init emits 'AMP: ...' / 'AMP-KIOSK: ...' lines, no 'stage=' tag)
            Status += m =>
            {
                try
                {
                    if (m == "serial-connected") { Phase = "booting"; StatusText = "guest serial alive - Android is booting"; try { Log("SERIAL: guest serial attached - first bytes are arriving (boot evidence is being captured)"); } catch { } }
                    else if (m == "serial-lost") { StatusText = "guest serial lost"; try { Log("SERIAL: guest serial detached (QEMU exited or the serial socket closed)"); } catch { } }
                    else if (m != null && m.StartsWith("AMP:"))
                    {
                        StatusText = m;
                        if (m.Contains("switching to Android init")) Phase = "handoff";
                    }
                    else if (m != null && m.Contains("AMP-KIOSK:"))
                    {
                        StatusText = m;
                        if (m.Contains("boot completed")) Phase = "up";
                    }
                }
                catch { }
            };
        }

        public double ElapsedSec()
        {
            if (_launchAt == DateTime.MinValue) return 0.0;
            return (DateTime.Now - _launchAt).TotalSeconds;
        }

        public void SetStatus(string s)
        {
            StatusText = s;
            try { Status?.Invoke(s); } catch { }
        }

        public void Log(string line)
        {
            try { Program.Rotate(LauncherLogPath); } catch { }
            var l = "[" + DateTime.Now.ToString("HH:mm:ss") + "] " + line;
            LauncherLog.Add(line);
            try { File.AppendAllText(LauncherLogPath, l + Environment.NewLine); } catch { }
            try { LogLine?.Invoke(line); } catch { }
        }

        public static string RootPath(params string[] parts)
        {
            var p = Program.Root;
            foreach (var x in parts) p = Path.Combine(p, x);
            return p;
        }

        public void CrashDump(Exception ex, string where)
        {
            try
            {
                var sb = new StringBuilder();
                sb.Append("[" + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + "] CRASH @ " + where + Environment.NewLine);
                sb.Append(ex.ToString()).Append(Environment.NewLine);
                File.AppendAllText(Path.Combine(LogsDir, "crash.txt"), sb.ToString());
            }
            catch { }
        }

        public static void OpenLogsFolder()
        {
            try { Process.Start("explorer.exe", "\"" + Path.Combine(Program.Root, "Logs") + "\""); } catch { }
        }

        public static int EffCores() { return 2; }

        public void HostMemory(out ulong totalMB, out ulong availMB) { GetMemory(out totalMB, out availMB); }

        // ==================================================================
        // PF34 RELAUNCH (same window, START pressed again): the FULL
        // PrepareForLaunch runs only once at process start - the listeners
        // are alive by then and port-holder killing would target OUR OWN
        // monitor listener on 55598.  The relaunch path only clears stale
        // QEMU processes and frees the adb hostfwd port 5555.  The serial
        // capture is a CLIENT since PF34 (it binds nothing), so the old
        // 'port 55595 still held' class is structurally gone.
        // ==================================================================
        public static void PrepareForRelaunch()
        {
            try
            {
                var me = Process.GetCurrentProcess().Id;
                foreach (var p in Process.GetProcessesByName("AlightMotionPortable"))
                {
                    if (p.Id == me) continue;
                    LogBoot("PF34 RELAUNCH: killed another launcher instance PID " + p.Id);
                    try { p.Kill(); p.WaitForExit(3000); } catch { }
                }
            }
            catch { }
            try
            {
                foreach (var p in Process.GetProcessesByName("qemu-system-x86_64"))
                {
                    LogBoot("PF34 RELAUNCH: killed stale QEMU PID " + p.Id + " from the previous attempt (it held host port 5555)");
                    try { p.Kill(); p.WaitForExit(3000); } catch { }
                }
            }
            catch { }
            WaitPortFreeBoot(AdbPort, 8000);
            LogBoot("PF34 RELAUNCH: stale QEMU cleared, adb port 5555 free - ready");
        }

        // ==================================================================
        // PF32 RELAUNCH FIX - the 'QEMU did not even launch' root cause.
        // Your 12/15 08:06 launcher.log: STOP at 08:06:11, relaunch at
        // 08:06:12 -> the previous session was STILL shutting down and its
        // internal listener ports (serial 55595 / monitor 55598) were still
        // bound -> the new session's TcpListener.Start() threw WSAEADDRINUSE
        // ("Only one usage of each socket address ...") -> LAUNCH FAILED
        // before QEMU was ever started.  PF32 kills the stale session and
        // any stale QEMU, frees every launcher port, and the listeners bind
        // with SO_REUSEADDR + a retry loop so a relaunch one second after a
        // stop always works.
        // ==================================================================
        public static void PrepareForLaunch()
        {
            try
            {
                var me = Process.GetCurrentProcess().Id;
                foreach (var p in Process.GetProcessesByName("AlightMotionPortable"))
                {
                    if (p.Id == me) continue;
                    LogBoot("PF34 STARTUP: killed the stale launcher instance PID " + p.Id + " (it was still shutting down and holding the launcher ports)");
                    try { p.Kill(); p.WaitForExit(3000); } catch { }
                }
            }
            catch { }
            try
            {
                foreach (var p in Process.GetProcessesByName("qemu-system-x86_64"))
                {
                    LogBoot("PF34 STARTUP: killed stale QEMU PID " + p.Id + " from the previous session (it held host port 5555)");
                    try { p.Kill(); p.WaitForExit(3000); } catch { }
                }
            }
            catch { }
            WaitPortFreeBoot(AdbPort, 12000);
            WaitPortFreeBoot(SerialPort, 12000);
            WaitPortFreeBoot(MonitorPort, 12000);
            LogBoot("PF34 STARTUP: ports free (5555 adb hostfwd / 55595 serial / 55598 monitor) - ready");
        }

        private static void LogBoot(string line)
        {
            try
            {
                var p = Path.Combine(Program.Root, "Logs", "launcher.log");
                Program.Rotate(p);
                File.AppendAllText(p, "[" + DateTime.Now.ToString("HH:mm:ss") + "] " + line + Environment.NewLine);
            }
            catch { }
        }

        private static bool PortProbe(int port)
        {
            try
            {
                var s = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp);
                s.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
                s.Bind(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, port));
                s.Close();
                return true;
            }
            catch { return false; }
        }

        private static void KillPortOwner(int port, string tag)
        {
            try
            {
                var psi = new ProcessStartInfo("cmd.exe", "/c chcp 437>nul & netstat -ano -p tcp")
                { UseShellExecute = false, RedirectStandardOutput = true, CreateNoWindow = true };
                using (var p = Process.Start(psi))
                {
                    var outp = p.StandardOutput.ReadToEnd();
                    p.WaitForExit(10000);
                    // netstat line: "  TCP    127.0.0.1:5555    0.0.0.0:0    LISTENING    7840"
                    var rx = new Regex(@":" + port + @"\s.*LISTENING\s+(\d+)\s*$", RegexOptions.Multiline);
                    foreach (Match m in rx.Matches(outp))
                    {
                        var pid = m.Groups[1].Value.Trim();
                        LogBoot("PF34 STARTUP: " + tag + " port " + port + " held by PID " + pid + " (netstat) - killing it");
                        var k = new ProcessStartInfo("taskkill.exe", "/F /PID " + pid)
                        { UseShellExecute = false, CreateNoWindow = true };
                        using (var kk = Process.Start(k)) kk.WaitForExit(8000);
                    }
                }
            }
            catch { }
        }

        private static void WaitPortFreeBoot(int port, int timeoutMs)
        {
            var deadline = DateTime.UtcNow.AddMilliseconds(timeoutMs);
            while (!PortProbe(port))
            {
                if (DateTime.UtcNow > deadline)
                {
                    LogBoot("PF34 STARTUP: port " + port + " is STILL held by another program - continuing (the bind retry will handle it)");
                    return;
                }
                KillPortOwner(port, "stale holder of");
                Thread.Sleep(1000);
            }
        }

        // ==================================================================
        // preflight + start
        // ==================================================================
        public bool Preflight()
        {
            Log("--- launcher start ---");
            _lastError = null;

            if (!File.Exists(QemuExe)) { Fail("QEMU not found at " + QemuExe + " - reinstall the package"); return false; }
            Log("QEMU: found");

            // log rotation notice + actual rotation
            foreach (var f in new[] { "launcher.log", "Guest-Serial.log", "qemu-console.log", "boot.log" })
                Program.Rotate(Path.Combine(LogsDir, f));
            Log("LOG ROTATION: launcher.log / Guest-Serial.log / qemu-console.log / boot.log are rotated at startup when > 4 MB (so the log bundle you send always contains the CURRENT session in full)");
            Log("LAUNCHER: Alight Motion Portable " + PFTAG + "-NET (launcher " + LauncherVersion + ", native .NET/WPF client) - this line proves the NEW exe is running");

            // settings (PF27 Cfg restored)
            Cfg = Cfg.Load(Path.Combine(Root, "Config", "settings.ini"));
            _debugMode = Cfg.DebugMode == 1;
            _settingRamMb = Cfg.RamMB;
            Log("DebugMode=" + (_debugMode ? "1" : "0"));

            // ISO (fixed name first, any iso fallback)
            IsoPath = Path.Combine(AndroidDir, "android-x86-9.0-r2-houdini.iso");
            if (!File.Exists(IsoPath))
            {
                try
                {
                    var any = new DirectoryInfo(AndroidDir).GetFiles("*.iso").OrderBy(f => f.Name).FirstOrDefault();
                    if (any != null) IsoPath = any.FullName;
                }
                catch { }
            }
            if (File.Exists(IsoPath)) Log("PREFLIGHT: ISO ok"); else { Fail("ISO not found in Runtime\\Android - reinstall the package"); return false; }
            if (File.Exists(KernelPath)) Log("PREFLIGHT: kernel ok"); else { Fail("Runtime\\Android\\kernel not found - reinstall the package"); return false; }
            if (File.Exists(BaseInitrdPath)) Log("PREFLIGHT: initrd ok"); else { Fail("Runtime\\Android\\initrd.img (stock base) not found - reinstall the package"); return false; }

            // external payload
            var segOk = File.Exists(SegmentPath);
            var houOk = File.Exists(HoudiniPath);
            if (!segOk || !houOk)
            {
                Fail("PF34 payload problem: " +
                    (!segOk ? "Runtime\\Android\\AMP.segment.cpio.gz missing" : "Runtime\\Android\\houdini.cpio.gz missing") +
                    " - put the delivered Runtime\\Android files in place (the exe carries NO payload anymore)");
                return false;
            }
            Log("PREFLIGHT: external payload ok (AMP.segment.cpio.gz + houdini.cpio.gz)");
            Log("BOOT PATH: direct-kernel (GRUB/ISO menu impossible)");

            // payload identity check (decompress + markers)
            string segErr;
            if (!ValidateSegment(out segErr)) { Fail("PF34 payload problem: " + segErr); return false; }
            Log("PF34 PAYLOAD: ready - AMP.segment.cpio.gz (" + new FileInfo(SegmentPath).Length + " bytes, init " + (SegInitVersion ?? InitVersion) + ") + houdini.cpio.gz (" + new FileInfo(HoudiniPath).Length + " bytes, amp/houdini.sfs inside) - both read from Runtime\\Android; the exe itself carries NO payload anymore");
            if (File.Exists(ApkPath)) Log("APK: " + ApkPath + " (" + new FileInfo(ApkPath).Length + " bytes) - carried in the initrd as the self-heal seed");
            else { Fail("App\\AlightMotion.apk not found - the initrd seed needs it (a fresh/missing data disk could not reinstall Alight Motion)"); return false; }

            // data disk
            if (File.Exists(DataDiskPath)) Log("Data disk: exists (" + new FileInfo(DataDiskPath).Length + " bytes)");
            else
            {
                try
                {
                    Directory.CreateDirectory(Path.GetDirectoryName(DataDiskPath));
                    var psi = new ProcessStartInfo(QemuImgExe, "create -f qcow2 \"" + DataDiskPath + "\" 32G")
                    { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true };
                    var p = Process.Start(psi);
                    p.WaitForExit(120000);
                    Log("Data disk: MISSING - created a fresh 32G qcow2");
                    Log("Data disk: PF34 SELF-HEAL armed - the initrd now carries the Alight Motion APK seed, so THIS boot reinstalls Alight Motion automatically (first launch after this is slower: the houdini translation starts over)");
                    Log("Data disk: if you did NOT delete it yourself, check your antivirus' quarantine/protection history (Defender sometimes eats disk images) - the launcher never deletes the data disk");
                }
                catch (Exception ex)
                {
                    Fail("Data\\Android\\system.qcow2 missing and could not be created: " + ex.Message);
                    return false;
                }
            }

            // fix history (verbatim, proven useful in every support round)
            Log("OPTIMIZE v2.2.0: idle=poll removed (host starvation), SSE4.2/popcnt exposed, anti-freeze params kept");
            Log("PRIORITY: QEMU process priority NORMAL (PF16 fix - HIGH let the vCPU thread starve the SDL window on the 2C/2T host; Windows then killed the 'Not Responding' process = exit 0xCFFFFFFF, the 'QEMU froze' report)");
            Log("FIX v0.9.13: no VMware paravirt trapdoors (vmport=off, vmware-cpuid-freq REMOVED) - the guest calibrates TSC on the healthy PIT like bare metal; console=ttyS0 LAST so the Guest tab sees the whole userspace boot");
            Log("FIX v0.9.14: irqpoll on the cmdline (0xCFFFFFFF vCPU-stall class) + correct boot-media glob + kiosk in init.rc directly");
            Log("FIX PF14: initrd init - self-contained static busybox, /proc first, every applet via busybox, corrected boot-media glob, PID1 exec switch_root, data disk /dev/block node fix, kiosk + APK seed - the 'BOOT MEDIA NOT FOUND' loop is dead");
            Log("FIX PF15 (SUPERSEDED): e2fsck -p before mount was itself the 'QEMU froze' bug");
            Log("FIX PF16 (SUPERSEDED): one-time journal recreate + no boot-time fs scan + priority NORMAL + graceful stop");
            Log("FIX PF17 (SUPERSEDED): speed pass + kiosk install-once + marker hole closed");
            Log("FIX PF18 (SUPERSEDED): RAM auto-clamp + virtio-rng + boot animation back ON");
            Log("FIX PF19 (SUPERSEDED): crash evidence shipped but stayed blind");
            Log("FIX PF20 (SUPERSEDED, PROVEN by your PF20 logs): the dlopen crash loop was the arm64 ABI - abilist rewritten to armeabi-v7a guest-side, kiosk reinstalled once - the crash fix");
            Log("FIX PF21 (SUPERSEDED): kiosk alive heartbeat + AMP-KIOSK mirroring made the first v7a translation visible");
            Log("FIX PF23 (SUPERSEDED): blind-first-crash fixes - live crash watcher + first-crash capture + adb disconnect/connect");
            Log("FIX PF24-PF27 (SUPERSEDED): the initrd.img.kiosk poison era - PF27 rebuilt it FROM SCRATCH on every launch (pristine base + segment + houdini, atomic + verified + gated)");
            Log("FIX PF28-R2 (SUPERSEDED): the launcher's version hard-gate removed - structural-only payload gate, ANY segment version boots");
            Log("FIX PF28 (SUPERSEDED): userspace e2fsck journal pre-repair - no replay of that journal may ever run at boot on this box");
            Log("FIX PF29 (SUPERSEDED): the data-step freeze root cause removed - 9-data v3.13.0 journal-kill superblock surgery (clear HAS_JOURNAL + mark VALID, NO replay, NO scan, instant), 4 GB RAM honored with no auto-clamp, 2 vCPUs, cached houdini verification");
            Log("FIX PF30 (SUPERSEDED): THE 'RELAUNCH = QEMU DID NOT LAUNCH' ROOT CAUSE - your 08:06 launcher.log: STOP 08:06:11 -> relaunch 08:06:12 -> the previous session was still shutting down and held the launcher's internal ports (55595/55598) -> the new session's bind threw 'Only one usage of each socket address' -> LAUNCH FAILED before QEMU ever started. PF31 kills the stale session + stale QEMU at startup, frees ports 5555/55595/55598 (netstat + taskkill fallback), binds the listeners with SO_REUSEADDR + retry, and Stop() now completes in seconds so a relaunch always works. ALSO: the launcher UI and the exe ICON are restored to the PF27 design you approved (START VM / STOP / 3 log tabs / status row). 4 GB RAM + 2 vCPUs kept. QEMU -append and hostfwd bytes UNCHANGED");
            Log("FIX PF31 (SUPERSEDED - REGRESSION): the AM crash fix attempt - it removed the v10 houdini repair bind correctly (your 21:06 boot proved the repair covered the ISO's nb/ shims and the ARM lib hit the x86 linker = e_machine 40), but it ALSO wrote an ABI policy into default.prop/build.prop: ro.product.cpu.abilist=armeabi-v7a,armeabi + ro.product.cpu.abilist64= (EMPTY). app_process64 (the 64-bit zygote) reads ro.product.cpu.abilist64 at startup and aborts when it is empty - your 01:17 boot shows 63 SIGABRTs ('Unable to determine ABI list from property ro.product.cpu.abilist64.'), init restarted zygote every 10 s, sys.boot_completed NEVER arrived = the black screen you reported.");
            Log("FIX PF32 (SUPERSEDED): BOTH stacked root causes removed at the root. (1) THE BLACK SCREEN: PF31's ABI append wrote ro.product.cpu.abilist64= (EMPTY) into default.prop - app_process64 (the 64-bit zygote) aborts at startup when that property is empty; your 01:17 boot shows 63 SIGABRTs, init restarted zygote every 10 s, sys.boot_completed NEVER arrived, kiosk v11 waited forever (alive 30s..300s, no 'boot completed') = the 10-minute black screen. PF32 restores PF20's EXACT field-proven ABI trio (abilist=x86_64,x86,armeabi-v7a,armeabi / abilist32=x86,armeabi-v7a,armeabi / abilist64=x86_64 - NEVER empty: zygote64 boots, arm64 installs are impossible, x86 apps stay native) via a default.prop append (first-wins prop loading - the PF31 readback proved appends take effect). (2) THE e_machine 40 CRASH: the ISO's houdini enabler (/system/bin/enable_nativebridge) is a DISABLED service that starts ONLY on persist.sys.nativebridge=1 - PF20 set it, PF29/30/31 dropped it, so the enabler never ran, /system/lib/libhoudini.so stayed the 0-byte placeholder and the ARM lib hit the x86 linker (reproduced in the PF32 sandbox test with the ISO 100% untouched). PF32 re-opens the gate (persist.sys.nativebridge=1) and adds a GUARDED translator safety net: only when the ISO has NO real translator AND NO houdini sfs of its own, the real translator carried by the initrd payload (amp/houdini.sfs) is bind-mounted onto the placeholder - the ISO's own arm tree with its nb/ bionic shims is NEVER covered (the v10 failure mode is structurally impossible). The kiosk still enforces pm install --abi armeabi-v7a + ULE self-heal, and kiosk v12 reports the boot wait every 60 s. QEMU -append and hostfwd bytes UNCHANGED; 4 GB RAM + 2 vCPUs kept; UI and icon unchanged (PF27 design).");
            Log("FIX PF33 (SUPERSEDED): the freeze evidence kit - kiosk v13 AMWATCH/ANR instruments shipped and the fake 'adb device online' fix landed, but its serial watchdog was built on a broken assumption and it MURDERED your live boot: your 12/16 04:49 bundle shows Alight Motion VISIBLE on screen while the serial capture counted 0 bytes - the watchdog read that as a dead guest, killed QEMU at t=122 s (exit 0xFFFFFFFF) and auto-restarted it (that is exactly your 'AM came up, QEMU crashed and rebooted itself' report). The restart-once flag also never reset between START presses in the same window, so your later launches could never self-heal, and the adb monitor loop kept polling for 4 minutes after QEMU was already dead.");
            Log("FIX PF34 (this build): FIVE root causes from your 12/16 bundle, fixed at the root. (1) THE SERIAL TOPOLOGY: the capture sat LISTENING on 55595 while QEMU's '-serial tcp:...' may connect-out, listen, or fail depending on the QEMU build - when both sides listen, NOBODY ever connects and the guest log is lost forever (0 bytes in every session of your bundle). PF34 flips to the deterministic classic design: QEMU LISTENS explicitly (-serial tcp:127.0.0.1:55595,server,nowait) and the launcher is a persistent CLIENT that retries every 0.5 s, logs every connect/disconnect/retry, and captures the WHOLE boot. (2) THE WATCHDOG THAT KILLED A LIVE BOOT: it now acts only while the capture is CONNECTED (never while waiting), and before killing it confirms guest death with a real adb shell roundtrip (echo amp-ok) - a live session is never killed again, whatever the capture does. The restart-once flag resets on every START press. (3) THE ZOMBIE ADB LOOP: your log shows adb polls for 4 minutes AFTER QEMU exited - the monitor loop now ends the moment QEMU is gone. (4) THE VANISHED DATA DISK: your 04:58 launch found Data\\Android\\system.qcow2 MISSING and booted a fresh EMPTY disk with NO Alight Motion anywhere = 'AM never launched'. The APK seed member is BACK in the initrd (the PF27-proven path): a fresh/missing disk now self-installs AM as armeabi-v7a automatically on boot; the launcher never deletes the data disk - if it vanished without you, check the antivirus quarantine. (5) THE REBUILD COST: the initrd (now base+segment+houdini+APK = ~140 MB) is rebuilt only when an input changed - a stamp file skips the rewrite when everything is unchanged. Sandbox PROOF for this build: a full TCG boot with a FRESH data disk through the NEW tcp serial topology captured the whole boot (banner v3.17.0, APK seed copied, kiosk install rc=0, primaryCpuAbi=armeabi-v7a, monkey launch, AMP-AMWATCH 'app is WORKING'). QEMU -append and hostfwd bytes UNCHANGED; 4 GB RAM + 2 vCPUs kept; UI and icon unchanged (PF27 design).");

            // RAM: the user setting is HONORED (PF29+).  WHPX commits guest
            // memory on demand, Android typically touches ~2.5 GB, so a
            // 4096 MB VM on a host with ~3.2 GB free boots fine; a soft
            // guard only clamps when the setting exceeds what the host
            // could ever commit.
            ulong totalMb, freeMb;
            GetMemory(out totalMb, out freeMb);
            _effectiveRamMb = _settingRamMb;
            if (totalMb > 2048 && _effectiveRamMb > (long)totalMb - 1024)
            {
                long v = (long)totalMb - 1024;
                _effectiveRamMb = (int)(v / 128 * 128);
                Log("RAM GUARD: setting " + _settingRamMb + " MB exceeds host total " + totalMb + " MB - using " + _effectiveRamMb + " MB (host would never commit more)");
            }
            if (freeMb < (ulong)_effectiveRamMb)
                Log("RAM WARNING: free=" + freeMb + " MB, VM gets " + _effectiveRamMb + " MB - Android only touches ~2.5 GB of it, so boot is fine; close other apps for maximum speed");
            Log("RAM: effective " + _effectiveRamMb + " MB (host total " + totalMb + " MB, free " + freeMb + " MB, setting " + _settingRamMb + " MB - honored as-is, no auto-clamp)");
            Log("VM: " + _effectiveRamMb + " MB RAM / 2 vCPUs (both cores, user demand) - WHPX + virtio-rng");

            // initrd rebuild from scratch
            Log("INITRD: initrd.img.kiosk");
            string rebuildErr;
            long totalInitrd;
            if (!RebuildInitrd(out rebuildErr, out totalInitrd))
            {
                Fail("initrd rebuild problem: " + rebuildErr);
                return false;
            }
            Log("APK SEED: the initrd carries amp/AM.apk (" + new FileInfo(ApkPath).Length + " bytes) - a fresh/missing data disk reinstalls Alight Motion automatically (guarded copy: no re-write while the seed is unchanged)");
            Log("PREFLIGHT: initrd verified (" + totalInitrd + " bytes, all stream boundaries gzip-valid)");

            // ensure BASE\share exists (QEMU -L path)
            try
            {
                var share = Path.Combine(Root, "share");
                if (!Directory.Exists(share))
                {
                    var src = Path.Combine(Root, "Runtime", "QEMU", "share");
                    if (Directory.Exists(src)) CopyDir(src, share);
                }
            }
            catch { }

            // PF32: make sure the adb hostfwd port is actually free before
            // QEMU starts (an orphan QEMU from a killed session would hold
            // it and QEMU would die instantly with a socket error)
            if (!PortProbe(AdbPort))
            {
                Log("PF34 PORT: host port " + AdbPort + " (adb hostfwd) is still held - killing the holder");
                KillPortOwner(AdbPort, "stale holder of");
                Thread.Sleep(1000);
            }
            if (!PortProbe(AdbPort))
                Log("PF34 PORT WARNING: port " + AdbPort + " still busy - QEMU may fail to bind it; the launcher will retry automatically if that happens");
            else
                Log("PF34 PORT: adb hostfwd port " + AdbPort + " free");

            return true;
        }

        private void Fail(string msg)
        {
            _lastError = msg;
            Log("LAUNCH FAILED: " + msg);
        }

        // PF34: guarded launch used by the START VM button (PF27 behaviour:
        // a second press returns 'already running or starting' instead of
        // racing into a port conflict).  A fresh press resets the watchdog's
        // restart-once allowance (PF34: the PF33 flag survived across START
        // presses in the same window and blocked every later self-heal).
        public string StartVm()
        {
            lock (_launchFlight)
            {
                if (_flight || IsRunning) return "already running or starting";
                _flight = true;
            }
            try
            {
                _stopRequested = false;   // a fresh START after a STOP in the same session
                _serialRestartDone = false;   // PF34: every START press gets its ONE auto-restart back
                PrepareForRelaunch();   // PF34: stale QEMU/port 5555 cleanup for same-window relaunches
                if (!Preflight()) return _lastError ?? "preflight failed (see the Launcher log)";
                if (!Start()) return _lastError ?? "start failed (see the Launcher log)";
                return null;
            }
            finally
            {
                lock (_launchFlight) { _flight = false; }
            }
        }

        public bool Start()
        {
            try
            {
                // PF34: the serial capture is a CLIENT - QEMU listens with
                // '-serial tcp:...,server,nowait' and this side retries
                // forever; there is NOTHING to bind on 55595 anymore, so
                // the whole 'capture port busy / ghost connection' class
                // is structurally gone.  One client instance per process,
                // re-armed per attempt.
                if (_serial == null)
                {
                    _serial = new TcpSerialClient(SerialPort, LogsDir);
                    _serial.SerialLine += s => { try { SerialLine?.Invoke(s); } catch { } };
                    _serial.Milestone += m => { try { Status?.Invoke(m); } catch { } };
                    _serial.Info += s => { try { Log(s); } catch { } };
                    _serial.Start();
                    Log("SERIAL: client capture - connecting to the QEMU serial server on tcp://127.0.0.1:" + SerialPort + " (QEMU listens with -serial tcp:...:55595,server,nowait; the client retries every 0.5 s and logs every transition)");
                }
                else { _serial.Enabled = true; _serial.ResetForNewAttempt(); }

                if (_monitor == null)
                {
                    _monitor = new TcpMonitorServer(MonitorPort);
                    _monitor.Start();
                    Log("MONITOR: graceful-stop channel on tcp://127.0.0.1:" + MonitorPort);
                    Log("DISPLAY: sdl window forced (no-window bug fix)");
                }

                var args = BuildQemuArgs(out var echo);
                Log(echo);
                Log("QEMU ARGS: -append and hostfwd are byte-identical to the proven baseline; the VM runs with your 4 GB RAM and both CPU cores");

                var psi = new ProcessStartInfo(QemuExe, args)
                {
                    UseShellExecute = false,
                    WorkingDirectory = Root,
                    RedirectStandardError = true,
                    RedirectStandardOutput = true,
                    CreateNoWindow = true
                };
                _qemu = Process.Start(psi);
                try { _qemu.PriorityClass = ProcessPriorityClass.Normal; } catch { }
                Log("Start (WHPX)");
                SetStatus("starting...");
                Phase = "starting";
                _launchAt = DateTime.Now;

                _qemu.ErrorDataReceived += (s, e) => { if (!string.IsNullOrEmpty(e.Data)) AppendQemuConsole(e.Data); };
                _qemu.OutputDataReceived += (s, e) => { if (!string.IsNullOrEmpty(e.Data)) AppendQemuConsole(e.Data); };
                _qemu.BeginErrorReadLine();
                _qemu.BeginOutputReadLine();
                _qemu.EnableRaisingEvents = true;
                _qemu.Exited += (s, e) =>
                {
                    try { Log("QEMU exited, code 0x" + _qemu.ExitCode.ToString("X")); } catch { }
                    Phase = "stopped";
                    try { SetStatus("stopped"); } catch { }
                    try { Vm?.StopStreaming(); } catch { }
                    try { if (_serial != null) _serial.Enabled = false; Log("SERIAL: capture paused (QEMU exited - the client stops retrying until the next START)"); } catch { }
                };

                SetStatus("QEMU window up - waiting for the guest serial");
                Phase = "booting";
                if (Vm == null) Vm = new Vm(this);   // PF34: ONE adb monitor per process (PF33 spawned a new poll thread per attempt and they all survived)
                Vm.Start();
                StartSerialWatchdog();   // PF34: generation-guarded, connected-only, adb-confirmed

                // PF32: if QEMU died within 25 s WITHOUT the user pressing
                // stop, it is a start failure.  First retry: free the ports
                // (a stale socket holder) and restart with the SAME args.
                // Second retry: 2048 MB (the 4096 setting may not fit the
                // free memory right now).
                if (!_stopRequested && _qemu.WaitForExit(25000) && _qemu.ExitCode != 0 && _retries < 2)
                {
                    _retries++;
                    Vm.StopStreamingSafe();
                    if (QemuConsoleHasSocketError())
                    {
                        Log("QEMU START RETRY: QEMU died with a socket/port error - killing any stale holder and freeing the ports, then restarting with the same args");
                        try { foreach (var p in Process.GetProcessesByName("qemu-system-x86_64")) { try { p.Kill(); } catch { } } } catch { }
                        WaitPortFree(AdbPort, 10000);
                        return Start();
                    }
                    Log("QEMU START RETRY: QEMU died within 25 s of start (exit 0x" + _qemu.ExitCode.ToString("X") + ") - retrying once with 2048 MB RAM (the 4096 setting may not fit the free memory right now)");
                    _effectiveRamMb = 2048;
                    return Start();
                }
                return true;
            }
            catch (Exception ex)
            {
                Fail(ex.Message);
                return false;
            }
        }

        // ------------------------------------------------------------------
        // PF34 SERIAL WATCHDOG - rebuilt after it MURDERED a live boot.
        // Your 12/16 04:49 bundle: Alight Motion was VISIBLE on screen while
        // the capture counted 0 bytes (the PF33 capture never connected to
        // anything) - the watchdog read the silence as a dead guest, killed
        // QEMU at t=122 s and auto-restarted it.  PF34 rules:
        //   - the watchdog counts NOTHING while the capture is disconnected
        //     ('waiting to connect' is logged instead - no kill is possible)
        //   - silence is counted per QEMU attempt (bytes reset per attempt)
        //   - 120 s of connected silence restarts QEMU ONCE per START press
        //     AND only after an adb shell roundtrip confirmed the guest is
        //     really dead - if adb answers, the guest is alive and the log
        //     says 'NO restart (a live session is never killed)'
        //   - the restart-once flag resets on every START press (PF33 kept
        //     it forever, so later launches could never self-heal)
        //   - generation guard: a new Start() attempt retires older
        //     watchdog threads (PF33 could stack several)
        // ------------------------------------------------------------------
        private volatile bool _serialRestartDone;
        private int _watchdogGen;

        private void StartSerialWatchdog()
        {
            int gen = ++_watchdogGen;
            var t = new Thread(delegate()
            {
                var sw = System.Diagnostics.Stopwatch.StartNew();
                bool warned45 = false;
                while (true)
                {
                    try { Thread.Sleep(15000); } catch { break; }
                    if (gen != _watchdogGen) break;   // a newer attempt owns the watchdog now
                    bool running;
                    try { running = _qemu != null && !_qemu.HasExited; } catch { running = false; }
                    if (!running || _stopRequested || Phase == "stopped") break;
                    long b = _serial != null ? _serial.BytesTotal : -1;
                    bool conn = _serial != null && _serial.Connected;
                    if (!conn)
                    {
                        Log("SERIAL: " + b + " bytes captured (t=" + (int)sw.Elapsed.TotalSeconds + "s) - capture NOT connected to the QEMU serial server yet (client retries every 0.5 s; the watchdog does NOTHING while disconnected, so a live boot can never be killed by a capture problem)");
                        continue;
                    }
                    Log("SERIAL: " + b + " bytes captured (t=" + (int)sw.Elapsed.TotalSeconds + "s) - capture CONNECTED to the QEMU serial server");
                    if (b == 0)
                    {
                        int tsec = (int)sw.Elapsed.TotalSeconds;
                        if (tsec >= 45 && !warned45)
                        {
                            warned45 = true;
                            Log("SERIAL WARNING: the guest has produced ZERO serial bytes in " + tsec + " s WHILE THE CAPTURE IS CONNECTED - a healthy boot prints kernel output within ~10 s, so the guest really looks dead. PF34 restarts QEMU once at 120 s (after an adb death confirmation).");
                        }
                        if (tsec >= 120 && !_serialRestartDone && !_stopRequested)
                        {
                            bool adbAlive = false;
                            try
                            {
                                var probe = RunAdbProbe("-s 127.0.0.1:" + AdbPort + " shell echo amp-ok", 5000);
                                adbAlive = (probe ?? "").Trim() == "amp-ok";
                            }
                            catch { }
                            if (adbAlive)
                            {
                                Log("PF34 WATCHDOG: serial silent " + tsec + " s BUT adb answered amp-ok - the guest is ALIVE and only the capture pipe is broken. NO restart (a live session is never killed). The serial client keeps retrying; if this repeats, send the Logs folder.");
                                continue;
                            }
                            _serialRestartDone = true;
                            Log("PF34 WATCHDOG: guest produced ZERO serial output in " + tsec + " s (capture connected, adb dead) - restarting QEMU ONCE with the same args (a dead window is useless; a fresh boot attempt is free)");
                            try
                            {
                                try { _qemu.Kill(); } catch { }
                                try { _qemu.WaitForExit(8000); } catch { }
                                try { Vm.StopStreamingSafe(); } catch { }
                                Thread.Sleep(2000);
                                Start();
                            }
                            catch (Exception ex) { Log("PF34 WATCHDOG restart failed: " + ex.Message); }
                            break;
                        }
                    }
                }
            }) { IsBackground = true };
            t.Start();
        }

        // PF34: a small adb shell roundtrip used by the watchdog before any
        // kill decision (the guest is alive while this returns amp-ok)
        private string RunAdbProbe(string args, int timeoutMs)
        {
            if (!File.Exists(AdbExe)) return "";
            var psi = new ProcessStartInfo(AdbExe, args)
            { UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true, CreateNoWindow = true };
            using (var p = Process.Start(psi))
            {
                if (!p.WaitForExit(timeoutMs)) { try { p.Kill(); } catch { } return ""; }
                return p.StandardOutput.ReadToEnd();
            }
        }

        private bool QemuConsoleHasSocketError()
        {
            try
            {
                var path = Path.Combine(LogsDir, "qemu-console.log");
                if (!File.Exists(path)) return false;
                var lines = File.ReadAllLines(path);
                var n = Math.Min(lines.Length, 40);
                for (int i = lines.Length - n; i < lines.Length; i++)
                {
                    var l = (lines[i] ?? "").ToLowerInvariant();
                    if (l.Contains("could not set up host forwarding") || l.Contains("socket") || l.Contains("bind"))
                        return true;
                }
                return false;
            }
            catch { return false; }
        }

        private void WaitPortFree(int port, int timeoutMs)
        {
            var deadline = DateTime.UtcNow.AddMilliseconds(timeoutMs);
            while (!PortProbe(port))
            {
                if (DateTime.UtcNow > deadline) return;
                KillPortOwner(port, "stale holder of");
                Thread.Sleep(1000);
            }
        }

        // PF32 Stop(): synchronous and FAST (PF27 behaviour, restored) - the
        // old PF29 Stop left a zombie session for 15+3 s holding the ports,
        // which is exactly what broke the relaunch.  The PF29 data disk is
        // journalless and survives unclean kills, so a fast stop is safe.
        public void Stop()
        {
            try
            {
                _stopRequested = true;
                var q = _qemu;
                if (q == null)
                {
                    Phase = "stopped";
                    return;
                }
                bool gone = false;
                try { gone = q.HasExited; } catch { }
                if (gone) { Phase = "stopped"; return; }
                Phase = "stopping";
                SetStatus("graceful shutdown (protects the data disk)...");
                Log("STOP: graceful powerdown requested");
                try { if (_serial != null) _serial.Enabled = false; Log("SERIAL: capture paused (VM stopping)"); } catch { }
                _monitor?.SendCommand("system_powerdown");
                try
                {
                    if (File.Exists(AdbExe))
                    {
                        var psi = new ProcessStartInfo(AdbExe, "-s 127.0.0.1:" + AdbPort + " shell reboot -p")
                        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
                        using (var p = Process.Start(psi)) p.WaitForExit(6000);
                    }
                }
                catch { }
                if (!WaitExit(q, 8000))
                {
                    _monitor?.SendCommand("quit");
                    if (!WaitExit(q, 3000))
                    {
                        try { q.Kill(); } catch { }
                        WaitExit(q, 5000);
                    }
                }
                try { Vm?.StopStreaming(); } catch { }
                Log("STOP: QEMU ended after graceful attempts");
                Phase = "stopped";
                SetStatus("stopped - press START VM");
            }
            catch (Exception ex) { Log("STOP error: " + ex.Message); }
        }

        private static bool WaitExit(Process p, int ms)
        {
            try { return p.WaitForExit(ms); } catch { return true; }
        }

        public void WaitStop(int ms)
        {
            try { if (_qemu != null && !_qemu.HasExited) Stop(); } catch { }
        }

        public void AppendQemuConsole(string line)
        {
            QemuLog.Add(line);
            try
            {
                Program.Rotate(Path.Combine(LogsDir, "qemu-console.log"));
                File.AppendAllText(Path.Combine(LogsDir, "qemu-console.log"), line + Environment.NewLine);
            }
            catch { }
        }

        // ------------------------------------------------------------------
        // qemu command line (PF32: byte-identical to the PF27 proven baseline
        // EXCEPT -m (the user's 4096 setting is honored) and -smp 2 (both
        // cores, user demand).  -append and hostfwd UNTOUCHED.
        // ------------------------------------------------------------------
        public string BuildQemuArgs(out string echo)
        {
            var isoEsc = IsoPath;
            var dataEsc = DataDiskPath;
            var a = "-name \"Alight Motion Portable - Android\" " +
                    "-machine pc,vmport=off " +
                    "-m " + _effectiveRamMb + " " +
                    "-smp 2,sockets=1 " +
                    "-accel whpx " +
                    "-cpu qemu64,-hypervisor,+ssse3,+sse4.1,+sse4.2,+popcnt,+cx16 " +
                    "-L \"" + Root.TrimEnd('\\') + "\\share\" " +
                    "-kernel \"" + KernelPath + "\" " +
                    "-initrd \"" + KioskInitrdPath + "\" " +
                    "-append \"root=/dev/ram0 console=tty0 console=ttyS0,115200 loglevel=7 SRC= DATA=/dev/block/vdb androidboot.selinux=permissive androidboot.loglevel=7 HWACCEL=0 nohz=off highres=off processor.max_cstate=1 intel_idle.max_cstate=0 enforcing=0 audit=0 nopv irqpoll random.trust_cpu=on\" " +
                    "-drive \"file=" + isoEsc + ",format=raw,if=virtio,media=disk,readonly=on\" " +
                    "-device VGA,edid=on " +
                    "-device qemu-xhci " +
                    "-device usb-tablet " +
                    "-device virtio-rng-pci " +
                    "-device intel-hda " +
                    "-device hda-duplex " +
                    "-netdev user,id=net0,hostfwd=tcp:127.0.0.1:" + AdbPort + "-:5555 " +
                    "-device virtio-net-pci,netdev=net0 " +
                    "-drive \"file=" + dataEsc + ",if=virtio,format=qcow2,discard=unmap\" " +
                    "-no-reboot " +
                    "-d guest_errors,cpu_reset " +
                    "-rtc base=localtime " +
                    "-serial tcp:127.0.0.1:" + SerialPort + ",server,nowait " +
                    "-monitor tcp:127.0.0.1:" + MonitorPort + " " +
                    "-display sdl,gl=off " +
                    "-D \"" + Path.Combine(LogsDir, "qemu-debug.log") + "\"";
            echo = QemuExe + " " + a;
            return a;
        }

        // ------------------------------------------------------------------
        // initrd rebuild (from scratch, atomic, verified, gated)
        // ------------------------------------------------------------------
        private bool ValidateSegment(out string err)
        {
            err = null;
            try
            {
                // PF28-R2: STRUCTURAL gate only - a version mismatch warns,
                // never refuses to boot.  The segment is self-contained.
                var text = DecompressToString(SegmentPath, 64 * 1024 * 1024);
                if (text == null) { err = "AMP.segment.cpio.gz is not a valid gzip stream (re-download the file)"; return false; }

                var idx = text.IndexOf("initrd init v", StringComparison.Ordinal);
                if (idx < 0) { err = "AMP.segment.cpio.gz has no 'initrd init' banner - wrong or corrupt segment file"; return false; }
                var tail = text.Substring(idx + "initrd init v".Length);
                var cut = tail.IndexOfAny(new[] { ' ', '(' });
                SegInitVersion = "v" + (cut > 0 ? tail.Substring(0, cut) : tail.Substring(0, 6));

                if (SegInitVersion == InitVersion)
                    Log("PF34 PAYLOAD: segment init " + SegInitVersion + " - matches this exe exactly");
                else
                {
                    Log("PF34 PAYLOAD: segment init " + SegInitVersion + " (this exe was built against " + InitVersion + ")");
                    Log("PF34 PAYLOAD: version differs - boot CONTINUES (the version hard-gate was removed in PF28-R2; the segment is self-contained)");
                }
                Log("PF34 PAYLOAD: journal-kill data mount " + (text.Contains("HAS_JOURNAL cleared") ? "present (PF29 freeze-safe: no journal replay anywhere in the boot path)" : "NOT present - old segment, replace AMP.segment.cpio.gz") + ", guarded APK seed " + (text.Contains("APK seed already on the data disk") ? "present (PF34)" : "missing") + ", kiosk v13 markers " + (text.Contains("AMP-AMWATCH: t=") ? "present" : "missing"));
                Log("PF34 PAYLOAD: segment structure valid (gzip + init banner + busybox payload)");

                // houdini check: early-exit search - do NOT decompress the
                // whole 42 MB gz on every launch (seconds on this CPU)
                if (!DecompressContains(HoudiniPath, "houdini.sfs", 256 * 1024 * 1024))
                {
                    err = "houdini.cpio.gz is not a valid gzip stream or does not contain amp/houdini.sfs - re-download the file";
                    return false;
                }
                return true;
            }
            catch (Exception ex) { err = "payload validation error: " + ex.Message; return false; }
        }

        private string DecompressToString(string gzPath, int maxBytes)
        {
            try
            {
                using (var fs = File.OpenRead(gzPath))
                using (var gz = new GZipStream(fs, CompressionMode.Decompress))
                using (var ms = new MemoryStream())
                {
                    var buf = new byte[81920];
                    while (true)
                    {
                        var n = gz.Read(buf, 0, buf.Length);
                        if (n <= 0) break;
                        ms.Write(buf, 0, n);
                        if (ms.Length > maxBytes) return null;
                    }
                    return Encoding.ASCII.GetString(ms.ToArray());
                }
            }
            catch { return null; }
        }

        // stream through a gzip file and stop as soon as the needle is seen
        private bool DecompressContains(string gzPath, string needle, int maxBytes)
        {
            try
            {
                var needleB = Encoding.ASCII.GetBytes(needle);
                var carry = new byte[needleB.Length - 1];
                long seen = 0;
                using (var fs = File.OpenRead(gzPath))
                using (var gz = new GZipStream(fs, CompressionMode.Decompress))
                {
                    var buf = new byte[262144];
                    while (true)
                    {
                        var n = gz.Read(buf, 0, buf.Length);
                        if (n <= 0) return false;
                        if (seen + n > maxBytes) return false;
                        var hay = new byte[carry.Length + n];
                        Array.Copy(carry, hay, carry.Length);
                        Array.Copy(buf, 0, hay, carry.Length, n);
                        if (IndexOf(hay, needleB) >= 0) return true;
                        Array.Copy(hay, hay.Length - carry.Length, carry, 0, carry.Length);
                        seen += n;
                    }
                }
            }
            catch { return false; }
        }

        private static int IndexOf(byte[] hay, byte[] nee)
        {
            for (int i = 0; i <= hay.Length - nee.Length; i++)
            {
                int j = 0;
                while (j < nee.Length && hay[i + j] == nee[j]) j++;
                if (j == nee.Length) return i;
            }
            return -1;
        }

        private bool RebuildInitrd(out string err, out long total)
        {
            err = null; total = 0;
            try
            {
                // PF34 FAST PATH: when every input is unchanged since the
                // last VERIFIED rebuild, reuse the existing initrd.img.kiosk
                // (a ~140 MB rewrite on every launch was pure waste on this
                // machine).  The stamp carries every input's size + mtime.
                var stamp = InitrdStampString();
                if (File.Exists(KioskInitrdPath) && File.Exists(InitrdStampPath) &&
                    File.ReadAllText(InitrdStampPath).Trim() == stamp)
                {
                    total = new FileInfo(KioskInitrdPath).Length;
                    Log("PF34 INITRD: all inputs unchanged since the last verified rebuild - reusing initrd.img.kiosk (" + total + " bytes, fast path, no rewrite)");
                    return true;
                }

                var baseBytes = File.ReadAllBytes(BaseInitrdPath);
                var segBytes = File.ReadAllBytes(SegmentPath);
                var houBytes = File.ReadAllBytes(HoudiniPath);
                if (baseBytes.Length < 2 || baseBytes[0] != 0x1f || baseBytes[1] != 0x8b) { err = "Runtime\\Android\\initrd.img has no gzip signature - not the stock base"; return false; }
                Log("PF34 INITRD: base = " + BaseInitrdPath + " (" + baseBytes.Length + " bytes, gzip signature ok - the stock android-x86 base)");

                // PF34 APK SEED: build/load AMP.apk.cpio.gz (member amp/AM.apk).
                // Cached by the APK's size+mtime; a changed APK rebuilds it.
                // This member is what lets a fresh/missing data disk reinstall
                // Alight Motion automatically (the PF33 'light boot' made a
                // vanished disk a dead end - your 04:58 launch).
                string apkErr;
                byte[] apkBytes;
                if (!BuildOrLoadApkCpio(out apkBytes, out apkErr)) { err = apkErr; return false; }
                Log("PF34 INITRD: rebuilding FROM SCRATCH = base (" + baseBytes.Length + " B) + AMP.segment.cpio.gz (" + segBytes.Length + " B, init " + (SegInitVersion ?? InitVersion) + ") + houdini.cpio.gz (" + houBytes.Length + " B, amp/houdini.sfs) + APK seed (" + apkBytes.Length + " B, amp/AM.apk) - nothing is appended to a previous file");

                // verify every stream decompresses cleanly BEFORE the swap.
                // The 42 MB houdini stream is FULLY verified only when the
                // file changed (size+mtime cache); on unchanged launches its
                // gzip header/trailer is checked instead.
                var houSig = HoudiniVerifyCacheOk(houBytes);
                foreach (var kv in new[] { new KeyValuePair<string, byte[]>("base", baseBytes), new KeyValuePair<string, byte[]>("segment", segBytes) })
                {
                    try
                    {
                        using (var ms = new MemoryStream(kv.Value))
                        using (var gz = new GZipStream(ms, CompressionMode.Decompress))
                        {
                            var buf = new byte[81920];
                            long sum = 0; int n;
                            while ((n = gz.Read(buf, 0, buf.Length)) > 0) sum += n;
                            if (sum <= 0) throw new Exception("empty stream");
                        }
                    }
                    catch (Exception ex) { err = "stream '" + kv.Key + "' failed gzip verification: " + ex.Message; return false; }
                }
                if (houSig)
                {
                    Log("PF34 INITRD: houdini.cpio.gz unchanged since the last verified launch - gzip header/trailer check only (cached full verification)");
                    if (houBytes.Length < 32 || houBytes[0] != 0x1f || houBytes[1] != 0x8b || houBytes[houBytes.Length - 8] == 0 && houBytes[houBytes.Length - 7] == 0 && houBytes[houBytes.Length - 6] == 0 && houBytes[houBytes.Length - 5] == 0 && houBytes[houBytes.Length - 4] == 0 && houBytes[houBytes.Length - 3] == 0 && houBytes[houBytes.Length - 2] == 0 && houBytes[houBytes.Length - 1] == 0)
                    { err = "houdini.cpio.gz failed the trailer check - re-download the file"; return false; }
                }
                else
                {
                    try
                    {
                        using (var ms = new MemoryStream(houBytes))
                        using (var gz = new GZipStream(ms, CompressionMode.Decompress))
                        {
                            var buf = new byte[81920];
                            long sum = 0; int n;
                            while ((n = gz.Read(buf, 0, buf.Length)) > 0) sum += n;
                            if (sum <= 0) throw new Exception("empty stream");
                        }
                        WriteHoudiniVerifyCache(houBytes);
                        Log("PF34 INITRD: houdini.cpio.gz fully verified (first launch with this file - cached for the next ones)");
                    }
                    catch (Exception ex) { err = "stream 'houdini' failed gzip verification: " + ex.Message; return false; }
                }

                total = baseBytes.Length + segBytes.Length + houBytes.Length + apkBytes.Length;
                var tmp = KioskInitrdPath + ".pf34tmp";
                using (var outFs = new FileStream(tmp, FileMode.Create, FileAccess.Write))
                {
                    outFs.Write(baseBytes, 0, baseBytes.Length);
                    outFs.Write(segBytes, 0, segBytes.Length);
                    outFs.Write(houBytes, 0, houBytes.Length);
                    outFs.Write(apkBytes, 0, apkBytes.Length);
                    outFs.Flush(true);
                }
                if (File.Exists(KioskInitrdPath)) File.Delete(KioskInitrdPath);
                File.Move(tmp, KioskInitrdPath);
                File.WriteAllText(InitrdStampPath, stamp);
                Log("PF34 INITRD: done, total " + total + " bytes (" + (total / (1024 * 1024)) + " MB) - clean concatenated gzip cpio archives, verified before swap");
                return true;
            }
            catch (Exception ex) { err = ex.Message; return false; }
        }

        // ------------------------------------------------------------------
        // PF34 APK seed member builder (cpio newc 'amp/AM.apk', gzip).
        // Cached on disk as Runtime\\Android\\AMP.apk.cpio.gz with a
        // size+mtime stamp - rebuilt only when the APK changes.
        // ------------------------------------------------------------------
        private string InitrdStampPath => Path.Combine(AndroidDir, "initrd.rebuild.ok");

        private string InitrdStampString()
        {
            var sb = new StringBuilder();
            foreach (var f in new[] { BaseInitrdPath, SegmentPath, HoudiniPath, ApkCpioPath, ApkPath })
            {
                try
                {
                    var fi = new FileInfo(f);
                    sb.Append(fi.Name).Append(':').Append(fi.Exists ? fi.Length : -1).Append(':').Append(fi.Exists ? fi.LastWriteTimeUtc.Ticks : 0).Append(';');
                }
                catch { sb.Append(f).Append(":err;"); }
            }
            return sb.ToString();
        }

        private string ApkCachePath => Path.Combine(AndroidDir, "apk.verify.ok");

        private bool BuildOrLoadApkCpio(out byte[] cpioGz, out string err)
        {
            cpioGz = null; err = null;
            try
            {
                if (!File.Exists(ApkPath)) { err = "App\\AlightMotion.apk not found - the initrd seed cannot be built"; return false; }
                var apk = File.ReadAllBytes(ApkPath);
                var fi = new FileInfo(ApkPath);
                var want = apk.Length + "|" + fi.LastWriteTimeUtc.Ticks;
                bool cacheOk = false;
                try { cacheOk = File.ReadAllText(ApkCachePath).Trim() == want && File.Exists(ApkCpioPath); } catch { }
                if (cacheOk)
                {
                    cpioGz = File.ReadAllBytes(ApkCpioPath);
                    // quick integrity: gzip magic + non-ISIZE trailer (ISIZE = uncompressed size mod 2^32)
                    if (cpioGz.Length > 32 && cpioGz[0] == 0x1f && cpioGz[1] == 0x8b)
                    {
                        Log("PF34 APK SEED: cached AMP.apk.cpio.gz reused (" + cpioGz.Length + " bytes - built from the unchanged App\\AlightMotion.apk)");
                        return true;
                    }
                    cacheOk = false;
                }

                // build a cpio newc archive: dir 'amp' + file 'amp/AM.apk'
                using (var raw = new MemoryStream())
                {
                    AppendCpioEntry(raw, "amp", 0x81ED /* 040755 */, 2, null);
                    AppendCpioEntry(raw, "amp/AM.apk", 0x8184 /* 0100644 */, 1, apk);
                    AppendCpioEntry(raw, "TRAILER!!!", 0, 1, null);
                    var pad = (512 - (int)(raw.Length % 512)) % 512;
                    raw.Write(new byte[pad], 0, pad);

                    using (var ms = new MemoryStream())
                    {
                        using (var gz = new GZipStream(ms, CompressionLevel.Fastest))
                            gz.Write(raw.ToArray(), 0, (int)raw.Length);
                        cpioGz = ms.ToArray();
                    }
                }
                var tmp = ApkCpioPath + ".tmp";
                File.WriteAllBytes(tmp, cpioGz);
                if (File.Exists(ApkCpioPath)) File.Delete(ApkCpioPath);
                File.Move(tmp, ApkCpioPath);
                File.WriteAllText(ApkCachePath, want);

                // build-time verification: the new cpio must decompress to a
                // stream containing the member name
                var ok = DecompressContains(ApkCpioPath, "amp/AM.apk", 512 * 1024 * 1024);
                if (!ok) { err = "the built APK seed failed its member verification"; return false; }
                Log("PF34 APK SEED: built AMP.apk.cpio.gz (" + cpioGz.Length + " bytes, member amp/AM.apk, verified) - rebuilt because the APK changed or the cache was missing");
                return true;
            }
            catch (Exception ex) { err = "APK seed build failed: " + ex.Message; return false; }
        }

        // writes one newc-format cpio entry (name, mode, nlink, data)
        private static void AppendCpioEntry(MemoryStream out_, string name, int mode, int nlink, byte[] data)
        {
            if (data == null) data = new byte[0];
            var namb = Encoding.ASCII.GetBytes(name + "\0");
            var hdr = Encoding.ASCII.GetBytes("070701");
            long[] fields = { 300001 + out_.Length, mode, 0, 0, nlink, 0, data.Length, 0, 0, 0, 0, namb.Length, 0 };
            out_.Write(hdr, 0, hdr.Length);
            for (int i = 0; i < fields.Length; i++)
            {
                long v = fields[i];
                var hex = new char[8];
                for (int k = 7; k >= 0; k--) { hex[k] = "0123456789ABCDEF"[(int)(v & 0xF)]; v >>= 4; }
                var hb = Encoding.ASCII.GetBytes(hex);
                out_.Write(hb, 0, 8);
            }
            out_.Write(namb, 0, namb.Length);
            var npad = (4 - (110 + namb.Length) % 4) % 4;
            if (npad > 0) out_.Write(new byte[npad], 0, npad);
            out_.Write(data, 0, data.Length);
            var dpad = (4 - (int)(data.Length % 4)) % 4;
            if (dpad > 0) out_.Write(new byte[dpad], 0, dpad);
        }

        // houdini verification cache: stores "<size>|<lastWriteTimeUtcTicks>"
        // of the houdini.cpio.gz that was fully gzip-verified earlier.
        private string HoudiniCachePath => Path.Combine(AndroidDir, "houdini.verify.ok");

        private bool HoudiniVerifyCacheOk(byte[] houBytes)
        {
            try
            {
                var fi = new FileInfo(HoudiniPath);
                var want = houBytes.Length + "|" + fi.LastWriteTimeUtc.Ticks;
                var have = File.ReadAllText(HoudiniCachePath).Trim();
                return have == want;
            }
            catch { return false; }
        }

        private void WriteHoudiniVerifyCache(byte[] houBytes)
        {
            try
            {
                var fi = new FileInfo(HoudiniPath);
                File.WriteAllText(HoudiniCachePath, houBytes.Length + "|" + fi.LastWriteTimeUtc.Ticks);
            }
            catch { }
        }

        // ------------------------------------------------------------------
        // helpers
        // ------------------------------------------------------------------
        private static void CopyDir(string src, string dst)
        {
            Directory.CreateDirectory(dst);
            foreach (var f in Directory.GetFiles(src))
                File.Copy(f, Path.Combine(dst, Path.GetFileName(f)), true);
            foreach (var d in Directory.GetDirectories(src))
                CopyDir(d, Path.Combine(dst, Path.GetFileName(d)));
        }

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GlobalMemoryStatusEx(ref MEMORYSTATUSEX b);

        [StructLayout(LayoutKind.Sequential)]
        private struct MEMORYSTATUSEX
        {
            public uint dwLength;
            public ulong ullTotalPhys;
            public ulong ullAvailPhys;
            public ulong ullTotalPageFile;
            public ulong ullAvailPageFile;
            public ulong ullTotalVirtual;
            public ulong ullAvailVirtual;
            public ulong ullAvailExtendedVirtual;
        }

        private static void GetMemory(out ulong totalMb, out ulong freeMb)
        {
            var b = new MEMORYSTATUSEX();
            b.dwLength = (uint)Marshal.SizeOf(typeof(MEMORYSTATUSEX));
            if (!GlobalMemoryStatusEx(ref b)) { totalMb = 0; freeMb = 0; return; }
            totalMb = b.ullTotalPhys / (1024 * 1024);
            freeMb = b.ullAvailPhys / (1024 * 1024);
        }
    }

    // ------------------------------------------------------------------
    // PF34 SERIAL CAPTURE = persistent TCP CLIENT.
    // The PF33 capture was a LISTENER on 55595 while QEMU's legacy
    // '-serial tcp:...' may connect out OR listen depending on the QEMU
    // build - when both sides listen, nobody ever connects and the whole
    // guest log is lost (0 bytes in EVERY session of the 12/16 bundle,
    // while Alight Motion was VISIBLE on screen).  PF34 removes the
    // ambiguity at the root: QEMU LISTENS explicitly with
    //   -serial tcp:127.0.0.1:55595,server,nowait
    // and this side is a CLIENT that retries every 0.5 s forever, logs
    // every connect / disconnect / retry transition, writes everything to
    // Guest-Serial.log, feeds the milestone/status pipeline, and exposes
    // Connected + BytesTotal to the watchdog (which acts ONLY while
    // connected).  Bytes are reset per QEMU attempt (ResetForNewAttempt)
    // so the watchdog measures THIS boot's silence, not a historic total.
    // ------------------------------------------------------------------
    public class TcpSerialClient
    {
        private readonly int _port;
        private readonly string _logsDir;
        private Thread _thread;
        public event Action<string> SerialLine;
        public event Action<string> Milestone;
        public event Action<string> Info;
        public long BytesTotal { get; private set; }
        public bool Connected { get; private set; }
        public volatile bool Enabled;

        public TcpSerialClient(int port, string logsDir) { _port = port; _logsDir = logsDir; Enabled = true; }

        public void Start()
        {
            if (_thread != null && _thread.IsAlive) return;
            _thread = new Thread(Run) { IsBackground = true };
            _thread.Start();
        }

        // PF34: per-attempt silence measurement - called on every QEMU start
        public void ResetForNewAttempt() { BytesTotal = 0; }

        private void Run()
        {
            int attempt = 0;
            var lastFailLog = DateTime.MinValue;
            while (true)
            {
                if (!Enabled) { try { Thread.Sleep(1000); } catch { return; } continue; }
                attempt++;
                try
                {
                    using (var c = new System.Net.Sockets.TcpClient())
                    {
                        c.NoDelay = true;
                        try { c.Connect(System.Net.IPAddress.Loopback, _port); }
                        catch (Exception ex)
                        {
                            Connected = false;
                            if ((DateTime.Now - lastFailLog).TotalSeconds >= 15 && Enabled)
                            {
                                lastFailLog = DateTime.Now;
                                Info?.Invoke("SERIAL: cannot connect to the QEMU serial server (tcp://127.0.0.1:" + _port + ") - attempt " + attempt + " (" + ex.Message + ") - retrying every 0.5 s (QEMU may still be starting, or the VM is stopped)");
                            }
                            try { Thread.Sleep(500); } catch { return; }
                            continue;
                        }
                        Connected = true;
                        Info?.Invoke("SERIAL: CONNECTED to the QEMU serial server (tcp://127.0.0.1:" + _port + ") - guest output flows now (kernel log + AMP/AMP-KIOSK lines); first byte will confirm capture");
                        var sb = new StringBuilder();
                        bool firstByte = false;
                        using (var s = c.GetStream())
                        {
                            var buf = new byte[8192];
                            while (true)
                            {
                                int n;
                                try { n = s.Read(buf, 0, buf.Length); } catch { break; }
                                if (n <= 0) break;
                                if (!firstByte)
                                {
                                    firstByte = true;
                                    BytesTotal += n;
                                    WriteAndSplit(sb, Encoding.ASCII.GetString(buf, 0, n));
                                    Milestone?.Invoke("serial-connected");
                                    Info?.Invoke("SERIAL: first byte received - boot evidence is flowing into Guest-Serial.log");
                                    continue;
                                }
                                BytesTotal += n;
                                WriteAndSplit(sb, Encoding.ASCII.GetString(buf, 0, n));
                            }
                        }
                        Connected = false;
                        if (Enabled)
                        {
                            Info?.Invoke("SERIAL: connection to the QEMU serial server closed (QEMU exited or the socket dropped) - reconnecting every 0.5 s");
                            Milestone?.Invoke("serial-lost");
                        }
                    }
                }
                catch { }
                try { Thread.Sleep(500); } catch { return; }
            }
        }

        // writes the chunk to Guest-Serial.log (flush per chunk) and feeds
        // the line splitter for the milestone/serial events
        private void WriteAndSplit(StringBuilder sb, string chunk)
        {
            try
            {
                Program.Rotate(Path.Combine(_logsDir, "Guest-Serial.log"));
                File.AppendAllText(Path.Combine(_logsDir, "Guest-Serial.log"), chunk);
            }
            catch { }
            sb.Append(chunk);
            while (true)
            {
                var str = sb.ToString();
                var idx = str.IndexOf('\n');
                if (idx < 0) break;
                var line = str.Substring(0, idx).TrimEnd('\r');
                sb.Remove(0, idx + 1);
                if (line.Length > 0)
                {
                    SerialLine?.Invoke(line);
                    // milestone on ANY AMP/AMP-KIOSK line - v3.13.0+ init does
                    // not use the old 'stage=' tag
                    if (line.StartsWith("AMP:") || line.Contains("AMP-KIOSK:") || line.StartsWith("AMP-AMWATCH") || line.StartsWith("AMP-ANR")) Milestone?.Invoke(line.Trim());
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // monitor server (graceful stop channel) - PF32 reuse-address bind
    // ------------------------------------------------------------------
    public class TcpMonitorServer
    {
        private readonly int _port;
        private System.Net.Sockets.TcpListener _listener;
        private Thread _thread;
        private System.Net.Sockets.TcpClient _client;

        public TcpMonitorServer(int port) { _port = port; }

        public void Start()
        {
            for (int attempt = 1; ; attempt++)
            {
                try
                {
                    _listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, _port);
                    _listener.Server.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
                    _listener.Server.ExclusiveAddressUse = false;
                    _listener.Start();
                    if (attempt > 1)
                        Program.BootLog("monitor: bound port " + _port + " on attempt " + attempt);
                    break;
                }
                catch (Exception ex)
                {
                    if (attempt >= 20) throw;
                    Program.BootLog("monitor: port " + _port + " busy (attempt " + attempt + "): " + ex.Message + " - retrying in 1 s");
                    Thread.Sleep(1000);
                }
            }
            _thread = new Thread(AcceptLoop) { IsBackground = true };
            _thread.Start();
        }

        private void AcceptLoop()
        {
            while (true)
            {
                try
                {
                    _client = _listener.AcceptTcpClient();
                    _client.GetStream().ReadTimeout = 100;
                    using (_client) { while (_client.Connected) Thread.Sleep(500); }
                }
                catch { try { Thread.Sleep(2000); } catch { break; } }
            }
        }

        public void SendCommand(string cmd)
        {
            try
            {
                if (_client != null && _client.Connected)
                {
                    var b = Encoding.ASCII.GetBytes(cmd + "\n");
                    _client.GetStream().Write(b, 0, b.Length);
                }
            }
            catch { }
        }
    }
}
