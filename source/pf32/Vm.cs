using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;

namespace AMP
{
    // adb over TCP 5555: reconnect handshake every 5 polls (PF23 fix),
    // async logcat stream to Logs\logcat-live.log once device is online,
    // crash log pull for the evidence chain.
    //
    // PF33: THE FAKE 'DEVICE ONLINE' FIX.  Your 02:54 boot: launcher.log
    // printed 'adb: device online - boot milestone reached' FOUR SECONDS
    // after QEMU start - physically impossible for a guest that boots in
    // ~50 s.  Cause: GetState() ran 'adb get-state' WITHOUT '-s', so the
    // adb server answered with WHATEVER device it still had registered
    // (a stale entry can survive in the server for days).  The launcher
    // then declared Android up and started a logcat stream against a
    // device that was not the guest.  PF33:
    //   1. every adb call targets '-s 127.0.0.1:5555' explicitly
    //   2. before ANY 'device online' milestone, a REAL shell roundtrip
    //      ('adb -s ... shell echo amp-ok' -> 'amp-ok') must succeed; a
    //      stale entry is disconnected and ignored
    //   3. the logcat stream flushes per line (AutoFlush) and reports a
    //      heartbeat, so silence is distinguishable from a dead stream.
    public class Vm
    {
        private readonly Engine _eng;
        private Thread _thread;
        private Process _logcat;
        private volatile bool _streaming;
        private int _pollCount;
        private long _logcatLines;

        public Vm(Engine eng) { _eng = eng; }

        public void Start()
        {
            // PF34: idempotent - ONE adb monitor thread per process.  PF33
            // spawned a new poll thread on EVERY Start() (watchdog restart,
            // START re-press) and NONE of them ever exited, so three adb
            // pollers ran in parallel after a few launches (your bundle's
            // doubled handshake lines) and kept polling for 4 minutes after
            // QEMU died.
            if (_thread != null && _thread.IsAlive) return;
            _thread = new Thread(PollLoop) { IsBackground = true };
            _thread.Start();
        }

        private void Log(string s) { _eng.Log(s); }

        private string Target() { return "-s 127.0.0.1:" + Engine.AdbPort; }

        private void PollLoop()
        {
            var adb = _eng.AdbExe;
            if (!File.Exists(adb))
            {
                Log("adb: Tools\\adb.exe missing - device monitoring disabled");
                return;
            }
            var lastState = "";
            Log("adb: initial device state " + GetState() + " (state is now per-target: adb " + Target() + ")");
            while (true)
            {
                try { Thread.Sleep(5000); } catch { return; }
                // PF34: the monitor ENDS the moment QEMU is gone - the old
                // loop polled forever (your bundle shows 4 minutes of adb
                // polls after QEMU exited at 04:54:40).
                if (!_eng.IsRunning)
                {
                    Log("adb: QEMU is not running - adb monitor ends (PF34: no zombie polling after exit)");
                    StopStreamingSafe();
                    return;
                }
                _pollCount++;
                try
                {
                    string state;
                    if (_pollCount % 12 == 0 && _streaming == false)
                    {
                        // reconnect handshake every 60 s (PF34: was every 15 s;
                        // three adb processes per handshake on a 2-core host
                        // steal real CPU from the guest's first translation)
                        RunAdb(Target() + " disconnect", 8000);
                        RunAdb("connect 127.0.0.1:" + Engine.AdbPort, 8000);
                        state = GetState();
                        Log("adb: reconnect handshake done, state=" + state);
                    }
                    else
                    {
                        state = GetState();
                    }

                    if (state == "device" && lastState != "device")
                    {
                        // PF33: a 'device' report is only trusted after a REAL
                        // shell roundtrip - a stale adb-server entry cannot
                        // answer 'amp-ok' (and the guest cannot be up seconds
                        // after QEMU start).
                        var probe = RunAdb(Target() + " shell echo amp-ok", 8000);
                        if ((probe ?? "").Trim() != "amp-ok")
                        {
                            Log("adb: get-state said 'device' but the shell roundtrip failed ('" + (probe ?? "").Trim() + "') - STALE adb-server entry ignored and disconnected (the guest cannot answer this early)");
                            RunAdb(Target() + " disconnect", 8000);
                            state = "unknown";
                        }
                        else
                        {
                            Log("adb: shell roundtrip ok - the device is REAL (t=" + Math.Round(_eng.ElapsedSec()) + "s after QEMU start)");
                        }
                    }

                    if (state != lastState)
                    {
                        Log("adb: state " + (lastState.Length == 0 ? "(none)" : lastState) + " -> " + state);
                        lastState = state;
                        if (state == "device") OnDeviceOnline();
                        else if (_streaming) StopStreaming();
                    }
                    else if (state == "device")
                    {
                        // periodic evidence pull while alive
                        if (_pollCount % 20 == 0) PullCrashLog();
                        if (_pollCount % 12 == 6)
                            Log("LOGCAT: " + Interlocked.Read(ref _logcatLines) + " lines streamed so far (heartbeat - silence here means the stream is dead)");
                    }
                }
                catch { }
            }
        }

        private string GetState()
        {
            try
            {
                var outp = RunAdb(Target() + " get-state", 8000);
                var s = (outp ?? "").Trim();
                if (s == "device" || s == "offline" || s == "unknown") return s;
                return s.Length == 0 ? "unknown" : s;
            }
            catch { return "unknown"; }
        }

        private void OnDeviceOnline()
        {
            Log("adb: device VERIFIED online (shell roundtrip passed) - boot milestone reached, t=" + Math.Round(_eng.ElapsedSec()) + "s after QEMU start");
            _eng.SetStatus("Android is up (adb online, verified) - the kiosk is launching Alight Motion");
            if (_eng.Phase == "booting" || _eng.Phase == "handoff") _eng.Phase = "android-up";
            StartLogcatStream();
            PullCrashLog();
        }

        private void StartLogcatStream()
        {
            if (_streaming) return;
            try
            {
                var psi = new ProcessStartInfo(_eng.AdbExe, Target() + " logcat -b all -v time")
                {
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    CreateNoWindow = true
                };
                _logcat = Process.Start(psi);
                _streaming = true;
                var path = Path.Combine(_eng.LogsDir, "logcat-live.log");
                try { Program.Rotate(path); } catch { }
                var sink = new Thread(delegate()
                {
                    try
                    {
                        using (var w = new StreamWriter(path, false))
                        {
                            w.AutoFlush = true;   // PF33: the file on disk is NEVER behind the stream
                            while (true)
                            {
                                var line = _logcat.StandardOutput.ReadLine();
                                if (line == null) break;
                                _logcatLines++;
                                w.WriteLine(line);
                            }
                        }
                    }
                    catch { }
                }) { IsBackground = true };
                sink.Start();
                Log("adb: logcat stream -> Logs\\logcat-live.log (AutoFlush, heartbeat every 60 s)");
            }
            catch (Exception ex) { Log("adb: logcat stream failed: " + ex.Message); }
        }

        public void StopStreaming()
        {
            try { if (_logcat != null && !_logcat.HasExited) _logcat.Kill(); } catch { }
            _streaming = false;
        }

        public void StopStreamingSafe()
        {
            try { StopStreaming(); } catch { }
        }

        private void PullCrashLog()
        {
            try
            {
                var dst = Path.Combine(_eng.LogsDir, "last-crash-pulled.log");
                var psi = new ProcessStartInfo(_eng.AdbExe, Target() + " pull /data/amp/last-crash.log \"" + dst + "\"")
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true };
                var p = Process.Start(psi);
                p.WaitForExit(15000);
                if (p.ExitCode == 0 && File.Exists(dst)) Log("adb: crash evidence pulled -> Logs\\last-crash-pulled.log");
            }
            catch { }
        }

        private string RunAdb(string args, int timeoutMs)
        {
            var psi = new ProcessStartInfo(_eng.AdbExe, args)
            { UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true, CreateNoWindow = true };
            using (var p = Process.Start(psi))
            {
                if (!p.WaitForExit(timeoutMs)) { try { p.Kill(); } catch { } return ""; }
                return p.StandardOutput.ReadToEnd();
            }
        }
    }
}
