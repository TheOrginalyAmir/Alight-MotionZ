using System;
using System.ComponentModel;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace AMP
{
    // PF27's launcher UI, restored for PF30 (the user approved this exact
    // design: ALIGHT MOTION PORTABLE header, START VM / STOP buttons,
    // Launcher / Guest (serial) / QEMU log tabs, status + elapsed row,
    // Debug + Open Logs pills, Persian guide footer).
    public class MainWindow : Window
    {
        private class LogTab
        {
            public readonly TextBlock View;
            public readonly LogBuffer Buffer;

            public LogTab(string label, LogBuffer buf)
            {
                Buffer = buf;
                View = new TextBlock
                {
                    Text = "  " + label + "  ",
                    Padding = new Thickness(10, 6, 10, 6),
                    FontSize = 12.5
                };
            }
        }

        private readonly Engine _eng;
        private Button _startBtn;
        private Button _stopBtn;
        private TextBlock _status;
        private TextBlock _elapsed;
        private TextBlock _hostLine;
        private TextBlock _debugPill;
        private ListBox _log;
        private LogTab[] _tabs;
        private LogBuffer _view;
        private int _lastLauncher;
        private int _lastGuest;
        private int _lastQemu;
        private readonly DispatcherTimer _poll;

        private static readonly Brush Bg = new SolidColorBrush(Color.FromRgb(18, 21, 26));
        private static readonly Brush Panel = new SolidColorBrush(Color.FromRgb(26, 31, 39));
        private static readonly Brush Accent = new SolidColorBrush(Color.FromRgb(43, 217, 162));
        private static readonly Brush Danger = new SolidColorBrush(Color.FromRgb(255, 84, 112));
        private static readonly Brush Fg = new SolidColorBrush(Color.FromRgb(220, 226, 232));
        private static readonly Brush Dim = new SolidColorBrush(Color.FromRgb(138, 147, 159));

        public MainWindow(Engine eng)
        {
            _eng = eng;
            Title = "Alight Motion Portable - " + Engine.PFTAG + "-NET (launcher " + Engine.LauncherVersion + ")";
            Width = 1000; Height = 660;
            MinWidth = 760; MinHeight = 520;
            Background = Bg;
            Foreground = Fg;
            FontFamily = new FontFamily("Segoe UI");

            var grid = new Grid();
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            grid.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

            var header = BuildHeader();
            Grid.SetRow(header, 0);
            grid.Children.Add(header);

            var controls = BuildControls();
            Grid.SetRow(controls, 1);
            grid.Children.Add(controls);

            var statusRow = BuildStatusRow();
            Grid.SetRow(statusRow, 2);
            grid.Children.Add(statusRow);

            var logPanel = BuildLogPanel();
            Grid.SetRow(logPanel, 3);
            grid.Children.Add(logPanel);

            var note = new TextBlock
            {
                Text = "راهنمای PF34: هر پنج مشکل گزارش شما از لاگ ۱۲/۱۶ پیدا و ریشه‌ای درست شد. (۱) عامل اصلی: کانکشن سریال دوطرفه برقرار نمی‌شد - لانچر روی ۵۵۵۹۵ گوش می‌داد و QEMU هم بسته به نسخه ممکن بود همان‌جا گوش بدهد؛ نتیجه: صفر بایت در همه سشن‌ها در حالی که الایت موشن روی صفحه بود. الان QEMU صریحاً با ‎-serial tcp:...:55595,server,nowait گوش می‌دهد و لانچر کلاینت ماندگار است که هر نیم ثانیه تلاش می‌کند و همه اتصال‌ها/قطع‌ها را لاگ می‌کند. (۲) واچ‌داگ PF33 بوت زنده شما را کشت: در لاگ شما الایت موشن دیده می‌شد ولی چون کپچر صفر بایت شمرده بود، واچ‌داگ در ثانیه ۱۲۲ کیو‌ای‌م‌يو را کشت و ری‌استارت کرد (همان «کرش کرد و خودش ریبوت شد»). الان واچ‌داگ فقط وقتی کپچر وصل است می‌شمارد و قبل از هر kill با راندتریپ واقعی adb مرگ گست را تأیید می‌کند - سشن زنده هرگز کشته نمی‌شود. (۳) حلقه adb بعد از خروج QEMU چهار دقیقه زامبی‌وار می‌چرخید - الان با خروج QEMU تمام می‌شود. (۴) دیسک دیتای شما در سشن ۰۴:۵۸ غیب شده بود و بوت با دیسک خالی بدون هیچ AM انجام شد («الایت موشن اصلا لانچ نشد»)؛ عضو APK دوباره داخل initrd برگشته و اگر دیسک دیتا غیب/خالی باشد، همین بوت AM را خودکار به‌صورت armeabi-v7a نصب می‌کند؛ اگر خودتان پاکش نکرده‌اید، کارنتاین آنتی‌ویروس را چک کنید. (۵) initrd فقط وقتی ورودی‌ها عوض شده باشند بازسازی می‌شود (مسیر سریع). مهم: بعد از START صبر کنید - ترنسلیشن اول houdini روی این CPU چند دقیقه طول می‌کشد؛ تب Guest (serial) الان زنده است و اگر CPU در حال رشد باشد یعنی برنامه دارد کار می‌کند و پنجره را نبندید. اگر باز هم مشکل شد، پوشه Logs را کامل بفرست - این‌بار لاگ دقیقاً می‌گوید کجا گیر کرده.",
                Margin = new Thickness(16, 8, 16, 12),
                FontSize = 12,
                Foreground = Dim,
                TextWrapping = TextWrapping.Wrap
            };
            Grid.SetRow(note, 4);
            grid.Children.Add(note);

            Content = grid;

            _view = _eng.LauncherLog;
            RefreshLog(true);
            _poll = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(300) };
            _poll.Tick += PollTick;
            _poll.Start();
        }

        private Grid BuildHeader()
        {
            var g = new Grid { Margin = new Thickness(16, 14, 16, 6) };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            var left = new StackPanel { Orientation = Orientation.Vertical };
            left.Children.Add(new TextBlock
            {
                Text = "ALIGHT MOTION PORTABLE",
                FontSize = 22,
                FontWeight = FontWeights.Bold,
                Foreground = Accent
            });
            left.Children.Add(new TextBlock
            {
                Text = Engine.PFTAG + "-NET - native .NET/WPF client - FIVE ROOT CAUSES FROM YOUR 12/16 BUNDLE FIXED: (1) serial capture flipped to the deterministic topology - QEMU listens with '-serial tcp:...:55595,server,nowait', the launcher is a persistent client with a 0.5 s retry (0 bytes in every session is structurally impossible now), every connect/disconnect is logged; (2) the PF33 watchdog that KILLED your live AM session (visible on screen, 0 bytes counted = killed at t=122 s) now acts only while the capture is CONNECTED and only after an adb roundtrip confirms the guest is really dead - a live session is never killed, and the restart-once flag resets on every START press; (3) the adb monitor loop ends the moment QEMU exits (your 4-minute zombie polling is gone); (4) the APK seed is back INSIDE the initrd - a vanished/fresh data disk now self-installs Alight Motion as armeabi-v7a automatically (your 04:58 launch booted with NO Alight Motion anywhere = 'AM never launched'; the launcher never deletes the data disk - if it vanished without you, check the antivirus quarantine); (5) the initrd rebuilds only when an input changed (fast path). 4 GB RAM + 2 vCPUs honored; QEMU -append and hostfwd bytes UNCHANGED; UI and icon unchanged (PF27 design)",
                FontSize = 12,
                Foreground = Dim,
                Margin = new Thickness(0, 2, 0, 0),
                TextWrapping = TextWrapping.Wrap
            });
            Grid.SetColumn(left, 0);
            g.Children.Add(left);

            ulong totalMB, availMB;
            _eng.HostMemory(out totalMB, out availMB);
            _hostLine = new TextBlock
            {
                Text = "host RAM " + totalMB + " MB (free " + availMB + ") - VM " + _eng.Cfg.RamMB + " MB - vCPU " + Engine.EffCores() + " - cores " + Environment.ProcessorCount,
                FontSize = 12,
                Foreground = Dim,
                HorizontalAlignment = HorizontalAlignment.Right,
                VerticalAlignment = VerticalAlignment.Center
            };
            Grid.SetColumn(_hostLine, 1);
            g.Children.Add(_hostLine);
            return g;
        }

        private StackPanel BuildControls()
        {
            var sp = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(16, 4, 16, 4) };

            _startBtn = MakeButton("START VM", Accent, Colors.Black);
            _startBtn.Click += delegate { StartClicked(); };
            _startBtn.Width = 190; _startBtn.Height = 44;
            _startBtn.FontSize = 15; _startBtn.FontWeight = FontWeights.Bold;
            sp.Children.Add(_startBtn);

            _stopBtn = MakeButton("STOP", Danger, Colors.Black);
            _stopBtn.Click += delegate { StopClicked(); };
            _stopBtn.Width = 110; _stopBtn.Height = 44;
            _stopBtn.FontSize = 15; _stopBtn.FontWeight = FontWeights.Bold;
            _stopBtn.Margin = new Thickness(10, 0, 0, 0);
            _stopBtn.IsEnabled = false;
            sp.Children.Add(_stopBtn);

            _debugPill = MakePill("Debug: " + (_eng.Cfg.DebugMode == 1 ? "ON" : "OFF"));
            _debugPill.Margin = new Thickness(18, 0, 0, 0);
            _debugPill.Cursor = Cursors.Hand;
            _debugPill.MouseDown += delegate
            {
                _eng.Cfg.DebugMode = _eng.Cfg.DebugMode == 1 ? 0 : 1;
                _eng.Cfg.Save();
                _debugPill.Text = "Debug: " + (_eng.Cfg.DebugMode == 1 ? "ON" : "OFF");
                _eng.Log("DebugMode=" + _eng.Cfg.DebugMode + " (saved)");
            };
            sp.Children.Add(_debugPill);

            var logsPill = MakePill("Open Logs folder");
            logsPill.Margin = new Thickness(10, 0, 0, 0);
            logsPill.Cursor = Cursors.Hand;
            logsPill.MouseDown += delegate { Engine.OpenLogsFolder(); };
            sp.Children.Add(logsPill);

            return sp;
        }

        private static Button MakeButton(string text, Brush fill, Color textColor)
        {
            return new Button
            {
                Content = text,
                Background = fill,
                Foreground = new SolidColorBrush(textColor),
                BorderThickness = new Thickness(0),
                Padding = new Thickness(14, 8, 14, 8)
            };
        }

        private static TextBlock MakePill(string text)
        {
            return new TextBlock
            {
                Text = text,
                Padding = new Thickness(12, 7, 12, 7),
                Background = Panel,
                Foreground = Fg,
                FontSize = 13,
                VerticalAlignment = VerticalAlignment.Center
            };
        }

        private Grid BuildStatusRow()
        {
            var g = new Grid { Margin = new Thickness(16, 8, 16, 8) };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            _status = new TextBlock
            {
                Text = "idle - press START VM",
                FontSize = 16,
                FontWeight = FontWeights.SemiBold,
                Foreground = Fg,
                VerticalAlignment = VerticalAlignment.Center
            };
            Grid.SetColumn(_status, 0);
            g.Children.Add(_status);

            _elapsed = new TextBlock
            {
                Text = "",
                FontSize = 14,
                Foreground = Dim,
                VerticalAlignment = VerticalAlignment.Center
            };
            Grid.SetColumn(_elapsed, 1);
            g.Children.Add(_elapsed);
            return g;
        }

        private Grid BuildLogPanel()
        {
            var g = new Grid { Margin = new Thickness(16, 0, 16, 0) };
            g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            g.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });

            var tabsRow = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 6) };
            _tabs = new[]
            {
                new LogTab("Launcher", _eng.LauncherLog),
                new LogTab("Guest (serial)", _eng.GuestLog),
                new LogTab("QEMU", _eng.QemuLog)
            };
            foreach (var t in _tabs)
            {
                var captured = t;
                t.View.MouseLeftButtonDown += delegate
                {
                    _view = captured.Buffer;
                    _lastLauncher = _lastGuest = _lastQemu = 0;
                    RefreshLog(true);
                    UpdateTabColors();
                };
                tabsRow.Children.Add(t.View);
            }
            UpdateTabColors();
            Grid.SetRow(tabsRow, 0);
            g.Children.Add(tabsRow);

            _log = new ListBox
            {
                Background = Panel,
                Foreground = Fg,
                BorderThickness = new Thickness(0),
                FontFamily = new FontFamily("Consolas"),
                FontSize = 11.5,
                Padding = new Thickness(8, 6, 8, 6)
            };
            ScrollViewer.SetHorizontalScrollBarVisibility(_log, ScrollBarVisibility.Auto);
            Grid.SetRow(_log, 1);
            g.Children.Add(_log);
            return g;
        }

        private void UpdateTabColors()
        {
            if (_tabs == null) return;
            foreach (var t in _tabs)
            {
                var sel = t.Buffer == _view;
                t.View.Background = sel ? Accent : Panel;
                t.View.Foreground = sel ? Brushes.Black : Fg;
            }
        }

        private void StartClicked()
        {
            _startBtn.IsEnabled = false;
            _stopBtn.IsEnabled = true;
            _eng.SetStatus("starting...");
            Task.Run(delegate
            {
                string err = _eng.StartVm();
                if (!string.IsNullOrEmpty(err))
                {
                    _eng.SetStatus("launch failed: " + err);
                    FlightBack();
                }
            });
        }

        private void FlightBack()
        {
            try
            {
                Dispatcher.Invoke(delegate
                {
                    _startBtn.IsEnabled = true;
                    _stopBtn.IsEnabled = false;
                });
            }
            catch { }
        }

        private void StopClicked()
        {
            _stopBtn.IsEnabled = false;
            _eng.SetStatus("graceful shutdown (protects the data disk)...");
            Task.Run(delegate
            {
                _eng.Stop();
                FlightBack();
            });
        }

        private void PollTick(object sender, EventArgs e)
        {
            _status.Text = _eng.StatusText;
            if (_eng.IsRunning && _eng.Phase != "stopped")
            {
                _elapsed.Text = "VM " + _eng.Phase + " - " + _eng.ElapsedSec().ToString("0") + " s";
            }
            else
            {
                _elapsed.Text = "";
                if (_stopBtn != null && !_stopBtn.IsEnabled && !_eng.IsRunning && _eng.Phase == "stopped" && _eng.ElapsedSec() > 0)
                    FlightBack();
            }
            RefreshLog(false);
        }

        private void RefreshLog(bool full)
        {
            if (_log == null || _view == null) return;
            bool isL = _view == _eng.LauncherLog;
            bool isG = _view == _eng.GuestLog;
            int count = _view.Count;
            int seen = isL ? _lastLauncher : (isG ? _lastGuest : _lastQemu);
            if (full || count < seen)
            {
                _log.Items.Clear();
                foreach (var line in _view.All()) _log.Items.Add(line);
                seen = count;
            }
            else if (count > seen)
            {
                var all = _view.All();
                bool stick = _log.Items.Count == 0 || (_log.SelectedIndex < 0 && IsNearBottom());
                for (int i = seen; i < count && i < all.Length; i++) _log.Items.Add(all[i]);
                seen = count;
                if (stick && _log.Items.Count > 0)
                    _log.ScrollIntoView(_log.Items[_log.Items.Count - 1]);
            }
            if (isL) _lastLauncher = seen;
            else if (isG) _lastGuest = seen;
            else _lastQemu = seen;
        }

        private bool IsNearBottom()
        {
            try
            {
                var sv = _log.Template.FindName("ScrollViewer", _log) as ScrollViewer;
                if (sv != null)
                    return sv.VerticalOffset + sv.ViewportHeight >= sv.ExtentHeight - 40.0;
            }
            catch { }
            return true;
        }

        protected override void OnClosing(CancelEventArgs e)
        {
            base.OnClosing(e);
            try
            {
                if (_eng.IsRunning)
                {
                    _eng.Log("WINDOW CLOSE: graceful VM shutdown starts - do not force-kill the process");
                    _poll.Stop();
                    Task.Run(delegate { _eng.Stop(); });
                }
                else
                {
                    _poll.Stop();
                }
            }
            catch { }
        }
    }
}
