// (1.12.1, ZIGMon 5.93.1) Flash an ESP and Set up over USB - the web flasher of ZIGMon (Settings → Devices) in the desktop
// app, step for step: the port (an ESP's own USB or a CP210x / CH34x / FTDI bridge first), into its bootloader (DTR/RTS, or
// held by BOOT), the chip and what is on it, the board and what goes on it, a backup, the write verified by MD5, then its
// console - Wi-Fi from its own scan, names, the admin password, pairing with ZIGMon. Set up over USB reads a running gateway,
// says what is wrong, mends it, pairs it again and updates it over the cable into the slot it is not running.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using ZigmonNotifier.Core.Esp;
using ZigmonNotifier.Esp;

namespace ZigmonNotifier.Views;

public partial class EspWindow : Window
{
    public enum Mode { Flash, Setup }

    private readonly AppController _app;
    private readonly Mode _mode;
    private readonly string[] _steps;
    private readonly CancellationTokenSource _cts = new();
    private bool _busy;

    // the port and the ESP
    private SerialPortInfo? _portInfo;
    private WinSerialPort? _port;
    private EspLoader? _loader;
    private ProbeResult? _probe;
    private Task<FirmwareCatalog>? _catalogAsk;
    private FirmwareCatalog? _catalog;
    private string _catalogErr = "";
    // (1.13.1) the same signed firmware.json straight from GitHub, without ZIGMon: target "github"
    private FirmwareCatalog? _gh;
    private string _ghErr = "";
    private bool _ghAsking;
    private Task? _ghAsk;
    private bool Ours => _target == "zigmon" || _target == "github";
    private FirmwareCatalog? Cat => _target == "github" ? _gh : _catalog;
    // the set-up's update over USB: ZIGMon's catalogue, else GitHub's
    private FirmwareCatalog? SetupCat => _catalog ?? _gh;
    private string _board = "", _target = "zigmon";
    private bool _update, _backup, _erase = true;
    private string? _backupFile;
    private (byte[] Data, string Name, string Sha, FirmwareMark? Mark)? _own;
    private bool _ownTrust;

    // the console
    private GatewayConsole? _con;
    private GatewayStatus? _status;
    private IReadOnlyList<KnownGateway> _known = Array.Empty<KnownGateway>();
    private SetupForm? _form;
    private IReadOnlyList<WifiNetwork>? _nets;
    private string _pairedId = "";

    // (1.13.0) ports plugged in and pulled out while the window is open
    private PortWatcher? _watch;
    private readonly HashSet<string> _fresh = new(StringComparer.OrdinalIgnoreCase);
    private bool _unplugged;

    internal EspWindow(AppController app, Mode mode)
    {
        _app = app;
        _mode = mode;
        InitializeComponent();
        _wifiPair.Changed += PairsChanged;
        _adminPair.Changed += PairsChanged;
        Closed += (_, _) => { _wifiPair.Clear(); _adminPair.Clear(); };
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);   // (1.13.1) dark like every other window
        _steps = mode == Mode.Flash ? new[] { "Connect", "Board", "Backup", "Flash", "Set up", "Done" } : new[] { "Connect", "Check", "Set up", "Done" };
        Title = (mode == Mode.Flash ? "Flash an ESP" : "Set up over USB") + " \u2013 ZIGMon Notifier";
        ModeTitle.Text = mode == Mode.Flash ? "Flash an ESP" : "Set up over USB";
        ModeLede.Text = mode == Mode.Flash ? "ZIGMon's gateway firmware into an ESP over USB, then set up and paired."
            : "Talk to a gateway over its USB console: fix its settings, pair it again, update it.";
        _catalogAsk = _app.FirmwareCatalogAsync(_cts.Token);
        _catalogAsk.ContinueWith(t =>
        {
            if (t.IsCompletedSuccessfully) _catalog = t.Result;
            else _catalogErr = t.Exception?.InnerException?.Message ?? "ZIGMon has nothing to flash";
        }, TaskScheduler.Default);
        _ghAsk = AskGitHub(false);
        // (1.13.0) the port list follows the plugging by itself: Windows' device message, and a look once a second
        _watch = new PortWatcher(WinSerialPort.List);
        _watch.Changed += c => Dispatcher.BeginInvoke(() => OnPorts(c));
        _watch.Start(1000);
        SourceInitialized += (_, _) =>
        {
            if (System.Windows.Interop.HwndSource.FromHwnd(new System.Windows.Interop.WindowInteropHelper(this).Handle) is { } src)
                src.AddHook((IntPtr h, int msg, IntPtr w, IntPtr l, ref bool handled) =>
                {
                    if (msg == 0x0219) Task.Run(() => _watch?.Poke());   // WM_DEVICECHANGE: a device arrived or left
                    return IntPtr.Zero;
                });
        };
        Closed += (_, _) => { _watch?.Dispose(); _watch = null; };
        Closing += (_, e) =>
        {
            if (_busy && MessageBox.Show(this, "It is still working. Stop and close? A write cut short leaves the ESP waiting in its bootloader for the next try - nothing worse.",
                    "ZIGMon Notifier", MessageBoxButton.YesNo, MessageBoxImage.Warning) != MessageBoxResult.Yes) { e.Cancel = true; return; }
            _cts.Cancel();
            ClosePort();
        };
        ConnectStep(null);
    }

    // ---- building blocks ------------------------------------------------------------------------------------------

    private Brush B(string key) => (Brush)FindResource(key);

    private void Stepper(string at)
    {
        Steps.Children.Clear();
        int now = Array.IndexOf(_steps, at);
        for (int i = 0; i < _steps.Length; i++)
        {
            bool done = i < now, cur = i == now;
            var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 12) };
            var dot = new Border { Width = 24, Height = 24, CornerRadius = new CornerRadius(12), BorderThickness = new Thickness(1.5),
                BorderBrush = cur ? B("InfoBrush") : done ? B("OkBrush") : B("LineBrush"),
                Background = cur ? B("InfoSoftBrush") : done ? B("OkSoftBrush") : Brushes.Transparent };
            dot.Child = new TextBlock { Text = done ? "\uE73E" : (i + 1).ToString(System.Globalization.CultureInfo.InvariantCulture),
                FontFamily = done ? (FontFamily)FindResource("IconFont") : (FontFamily)FindResource("UiFont"), FontSize = done ? 11 : 12,
                Foreground = cur ? B("InfoBrush") : done ? B("OkBrush") : B("TextMutedBrush"), HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center, FontWeight = cur ? FontWeights.SemiBold : FontWeights.Normal };
            row.Children.Add(dot);
            row.Children.Add(new TextBlock { Text = _steps[i], Margin = new Thickness(10, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center,
                Foreground = cur ? B("TextBrush") : done ? B("TextDimBrush") : B("TextMutedBrush"), FontWeight = cur ? FontWeights.SemiBold : FontWeights.Normal });
            Steps.Children.Add(row);
        }
    }

    private string _shown = "";
    private void Show(string step, Action<StackPanel> body, params (string Words, string Kind, Action? Go)[] buttons)
    {
        _shown = step;
        Stepper(step);
        Body.Children.Clear();
        Body.Tag = null;   // (1.13.0) each step says which it is (the port list redraws only the Connect step)
        body(Body);
        Foot.Children.Clear();
        foreach (var (words, kind, go) in buttons)
        {
            if (kind == "spacer") continue;
            var b = new Button { Content = words, Margin = new Thickness(kind == "left" ? 0 : 10, 0, kind == "left" ? 10 : 0, 0), IsEnabled = go != null,
                Style = (Style)FindResource(kind == "primary" ? "PrimaryButton" : kind == "danger" ? "DangerButton" : "GhostButton") };
            if (go != null) b.Click += (_, _) => go();
            if (kind == "primary") _primary = b;
            DockPanel.SetDock(b, kind == "left" ? Dock.Left : Dock.Right);
            Foot.Children.Add(b);
        }
        // the right-hand buttons were given right to left: the last one given is the leftmost of them
        var rights = Foot.Children.OfType<Button>().Where(x => DockPanel.GetDock(x) == Dock.Right).ToList();
        foreach (var r in rights) Foot.Children.Remove(r);
        for (int i = rights.Count - 1; i >= 0; i--) Foot.Children.Add(rights[i]);
    }

    private UIElement Hero(string glyph, string title, string words, bool spin = false, string tone = "InfoBrush")
    {
        var g = new Grid { Margin = new Thickness(0, 0, 0, 18) };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        var ic = new Border { Width = 52, Height = 52, CornerRadius = new CornerRadius(14), Background = B(tone == "OkBrush" ? "OkSoftBrush" : tone == "CritBrush" ? "CritSoftBrush" : tone == "WarnBrush" ? "WarnSoftBrush" : "InfoSoftBrush"),
            Child = new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 24, Foreground = B(tone),
                HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center, RenderTransformOrigin = new Point(0.5, 0.5) } };
        if (spin && ic.Child is TextBlock tb)
        {
            var rt = new RotateTransform();
            tb.RenderTransform = rt;
            rt.BeginAnimation(RotateTransform.AngleProperty, new System.Windows.Media.Animation.DoubleAnimation(0, 360, TimeSpan.FromSeconds(1.6)) { RepeatBehavior = System.Windows.Media.Animation.RepeatBehavior.Forever });
        }
        g.Children.Add(ic);
        var t = new StackPanel { Margin = new Thickness(16, 2, 0, 0) };
        t.Children.Add(new TextBlock { Text = title, FontSize = 18, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
        if (words.Length > 0) t.Children.Add(new TextBlock { Text = words, Margin = new Thickness(0, 4, 0, 0), TextWrapping = TextWrapping.Wrap, Foreground = B("TextDimBrush") });
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        return g;
    }

    private UIElement Note(string words, string tone = "WarnBrush", string glyph = "\uE7BA")
    {
        var soft = tone == "CritBrush" ? "CritSoftBrush" : tone == "OkBrush" ? "OkSoftBrush" : tone == "InfoBrush" ? "InfoSoftBrush" : "WarnSoftBrush";
        var edge = tone == "CritBrush" ? "CritEdgeBrush" : tone == "OkBrush" ? "OkEdgeBrush" : tone == "InfoBrush" ? "InfoEdgeBrush" : "WarnEdgeBrush";
        var sp = new StackPanel { Orientation = Orientation.Horizontal };
        sp.Children.Add(new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), Foreground = B(tone), FontSize = 15, Margin = new Thickness(0, 1, 10, 0) });
        sp.Children.Add(new TextBlock { Text = words, TextWrapping = TextWrapping.Wrap, MaxWidth = 500 });
        return new Border { Background = B(soft), BorderBrush = B(edge), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14, 10, 14, 10), Margin = new Thickness(0, 0, 0, 12), Child = sp };
    }

    private TextBlock H(string words) => new() { Text = words, Style = (Style)FindResource("Label"), Margin = new Thickness(0, 14, 0, 8) };

    private Border Card(UIElement child, bool on = false, Action? click = null, bool off = false)
    {
        var c = new Border { CornerRadius = new CornerRadius(12), BorderThickness = new Thickness(on ? 1.6 : 1), Padding = new Thickness(14, 12, 14, 12),
            Margin = new Thickness(0, 0, 0, 10), Background = on ? B("InfoSoftBrush") : B("PanelBrush"), BorderBrush = on ? B("InfoEdgeBrush") : B("LineBrush"),
            Child = child, Opacity = off ? 0.5 : 1, Cursor = click != null && !off ? Cursors.Hand : null };
        if (click != null && !off)
        {
            c.MouseLeftButtonUp += (_, _) => click();
            c.MouseEnter += (_, _) => { if (!on) c.Background = B("HoverBrush"); };
            c.MouseLeave += (_, _) => { if (!on) c.Background = B("PanelBrush"); };
        }
        return c;
    }

    private Border Choice(string glyph, string title, string words, string tag, bool on, Action? click, bool off = false)
    {
        var g = new Grid();
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 20, Foreground = on ? B("InfoBrush") : B("TextDimBrush"), Margin = new Thickness(0, 2, 14, 0) });
        var t = new StackPanel();
        var head = new StackPanel { Orientation = Orientation.Horizontal };
        head.Children.Add(new TextBlock { Text = title, FontWeight = FontWeights.SemiBold });
        if (tag.Length > 0)
            head.Children.Add(new Border { Margin = new Thickness(8, 0, 0, 0), Padding = new Thickness(7, 1, 7, 2), CornerRadius = new CornerRadius(8), Background = B("OkSoftBrush"),
                Child = new TextBlock { Text = tag, FontSize = 11, Foreground = B("OkBrush") } });
        t.Children.Add(head);
        t.Children.Add(new TextBlock { Text = words, Margin = new Thickness(0, 3, 0, 0), TextWrapping = TextWrapping.Wrap, FontSize = 12.5, Foreground = B("TextDimBrush") });
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        return Card(g, on, click, off);
    }

    private UIElement Facts(params (string K, string V)[] rows)
    {
        var g = new Grid { Margin = new Thickness(0, 0, 0, 12) };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(150) });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        int r = 0;
        foreach (var (k, v) in rows.Where(x => x.V.Length > 0))
        {
            g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var a = new TextBlock { Text = k, Foreground = B("TextMutedBrush"), Margin = new Thickness(0, 3, 0, 3) };
            var b = new TextBlock { Text = v, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 3, 0, 3) };
            Grid.SetRow(a, r); Grid.SetRow(b, r); Grid.SetColumn(b, 1);
            g.Children.Add(a); g.Children.Add(b);
            r++;
        }
        return Card(g);
    }

    private void Log(string line) => Dispatcher.BeginInvoke(() =>
    {
        if (TermText.Text.Length > 200_000) TermText.Text = TermText.Text[^100_000..];
        TermText.AppendText(line.TrimEnd() + Environment.NewLine);
        TermText.ScrollToEnd();
    });

    private void Busy(bool on) { _busy = on; Mouse.OverrideCursor = on ? Cursors.AppStarting : null; }

    /// <summary>Work on the serial port, off the window's thread; its error said in words on the window.</summary>
    private async Task<bool> Work(Action<CancellationToken> what, Action<string> failed)
    {
        Busy(true);
        try
        {
            await Task.Run(() => what(_cts.Token));
            return true;
        }
        catch (OperationCanceledException) { return false; }
        catch (Exception e) when (e is EspException or IOException or UnauthorizedAccessException or AggregateException)
        {
            string w = e is AggregateException ae ? ae.InnerException?.Message ?? ae.Message : e.Message;
            Log("! " + w);
            // (1.13.0) the port gone from Windows' list: it was pulled out - said as such, and it carries on when it is back
            if (!_unplugged && _portInfo != null)
                try { _unplugged = PortPick.IsUnplugged(_portInfo.Name, WinSerialPort.List()); } catch (Exception) { }
            if (_unplugged && !_cts.IsCancellationRequested) { _unplugged = false; UnpluggedStep(w); return false; }
            if (!_cts.IsCancellationRequested) failed(w);
            return false;
        }
        finally { Busy(false); }
    }

    private void ClosePort()
    {
        try { _port?.Dispose(); } catch (Exception) { }
        _port = null;
        _loader = null;
        _con = null;
    }

    // ---- 1. Connect ---------------------------------------------------------------------------------------------------

    private void ConnectStep(string? err)
    {
        ClosePort();
        IReadOnlyList<SerialPortInfo> ports;
        try { ports = WinSerialPort.List(); } catch (Exception) { ports = Array.Empty<SerialPortInfo>(); }
        if (_portInfo != null && !ports.Any(p => p.Name == _portInfo.Name)) _portInfo = null;
        _portInfo ??= ports.FirstOrDefault(p => _mode == Mode.Flash ? p.IsEspLike : p.IsGatewayLike);
        Show("Connect", b =>
        {
            b.Tag = "connect";
            b.Children.Add(_mode == Mode.Flash
                ? Hero("\uE88E", "Connect the ESP to this computer", "Over USB, with a cable that carries data. The signed firmware comes from ZIGMon; a backup and the passwords stay on this computer and the ESP.")
                : Hero("\uE756", "Talk to a gateway over USB", "For an ESP that runs ZIGMon's gateway firmware: read what it says, fix its settings, pair it again, update it - over the cable, even when the network does not reach it."));
            if (err != null) b.Children.Add(Note(err, "CritBrush"));
            b.Children.Add(H("Port"));
            if (ports.Count == 0)
            {
                // (1.13.0) waiting for it: the list fills in by itself the moment it is plugged in
                b.Children.Add(Hero("\uE88E", "Plug in your ESP\u2026", "Waiting for a serial port - it shows here the moment the cable goes in, nothing to press.", spin: true));
                b.Children.Add(Note("A cable that carries data, not only power. A CH340 or CP210x bridge may need its driver from the maker's site.", "InfoBrush", "\uE946"));
            }
            foreach (var p in ports)
            {
                string words = (p.Description.Length > 0 ? p.Description : "Serial port") + (p.BridgeName.Length > 0 ? " · " + p.BridgeName : "");
                string tag = _fresh.Contains(p.Name) ? (p.IsEspLike ? "just plugged in \u00b7 likely the ESP" : "just plugged in") : p.IsEspLike ? "likely the ESP" : "";
                b.Children.Add(Choice(p.IsUsbJtag ? "\uE88E" : p.IsKnownBridge ? "\uE957" : "\uE8B1", p.Name, words,
                    tag, _portInfo?.Name == p.Name, () => { _portInfo = p; ConnectStep(null); }));
            }
            b.Children.Add(H("Tips"));
            b.Children.Add(Note(_mode == Mode.Flash
                ? "Not found, or it does not answer? Hold BOOT, press and let go of RESET (or plug it in), then let go of BOOT - it waits in its bootloader. Two USB ports on the board: either works; the one marked UART or COM also shows its console afterwards."
                : "Its console is on the USB port marked UART or COM (on the SLZB-06Mg26U: its only USB-C). Opening the port leaves the gateway running; only an update over USB restarts it.",
                "InfoBrush", "\uE946"));
        }, ("Close", "left", Close), ("Look again", "ghost", () => ConnectStep(null)),
           // (Pico) the Raspberry Pi Pico 2 W: a UF2 onto its BOOTSEL drive, no serial bootloader
           (_mode == Mode.Flash ? "A Raspberry Pi Pico 2 W\u2026" : "", _mode == Mode.Flash ? "ghost" : "spacer", _mode == Mode.Flash ? PicoStep : null),
           (_mode == Mode.Flash ? "Talk to its bootloader" : "Open its console", "primary", _portInfo == null ? null : (_mode == Mode.Flash ? Talk : UsbRead)));
    }

    // ---- (Pico) the Raspberry Pi Pico 2 W: hold BOOTSEL, plug it in, the RP2350 drive appears, the UF2 copied onto it ----
    // Only a drive the guard takes (PicoDrive.Check: removable, INFO_UF2.TXT naming the RP2350, nothing but the
    // bootloader's files) is offered, and it is checked again right before the write (PicoDrive.Write).

    private System.Windows.Threading.DispatcherTimer? _picoTimer;
    private (DriveSeen Drive, string Info)? _picoDrive;

    private static IEnumerable<DriveSeen> PicoDrives() => DriveInfo.GetDrives().Select(d =>
    {
        string label = "";
        try { if (d.IsReady) label = d.VolumeLabel; } catch (IOException) { }
        return new DriveSeen(d.RootDirectory.FullName, d.DriveType == DriveType.Removable, label);
    });

    private void PicoStep() => PicoStep(null);

    private void PicoStep(string? err)
    {
        ClosePort();
        _picoTimer?.Stop();
        IReadOnlyList<(DriveSeen Drive, string Info)> found;
        try { found = PicoDrive.Find(PicoDrives(), PicoDrive.ListRoot, PicoDrive.ReadInfo); } catch (Exception) { found = Array.Empty<(DriveSeen, string)>(); }
        if (_picoDrive is { } had && !found.Any(f => f.Drive.Root == had.Drive.Root)) _picoDrive = null;
        _picoDrive ??= found.Count > 0 ? found[0] : null;
        Show("Connect", b =>
        {
            b.Children.Add(Hero("\uE88E", "Put the Pico 2 W into its bootloader",
                "Hold the white BOOTSEL button, plug the USB cable in, then let go: the RP2350 drive appears and shows here by itself. The signed UF2 comes from ZIGMon (or GitHub) and is copied onto that drive only."));
            if (err != null) b.Children.Add(Note(err, "CritBrush"));
            b.Children.Add(H("RP2350 drive"));
            if (found.Count == 0)
                b.Children.Add(Hero("\uE88E", "Waiting for the RP2350 drive\u2026", "Only the Pico's bootloader drive is taken: INFO_UF2.TXT naming the RP2350 and nothing else on it.", spin: true));
            foreach (var f in found)
            {
                var model = System.Text.RegularExpressions.Regex.Match(f.Info, @"Model:\s*(.+)");
                b.Children.Add(Choice("\uE88E", f.Drive.Root + " " + f.Drive.Label, model.Success ? model.Groups[1].Value.Trim() : "RP2350 bootloader",
                    "the Pico's bootloader drive", _picoDrive?.Drive.Root == f.Drive.Root, () => { _picoDrive = f; PicoStep(null); }));
            }
            b.Children.Add(H("Tips"));
            b.Children.Add(Note("The Pico runs the gateway (or another program) already? Choose its port in Set up over USB and update it there, or restart it into BOOTSEL from here: ZIGMon opens its USB port at 1200 baud, which arduino-pico takes as that sign.", "InfoBrush", "\uE946"));
        }, ("Back", "left", () => { _picoTimer?.Stop(); ConnectStep(null); }),
           ("Restart a running Pico into BOOTSEL", "ghost", () => PicoTouch(WinSerialPort.List().FirstOrDefault(p => p.IsPico))),
           ("Flash it", "primary", _picoDrive == null ? null : PicoFlash));
        _picoTimer ??= new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _picoTimer.Tick -= PicoTick;
        _picoTimer.Tick += PicoTick;
        _picoTimer.Start();
    }

    private int _picoSeen = -1;
    private void PicoTick(object? sender, EventArgs e)
    {
        if (_shown != "Connect" || _busy) return;
        int n;
        try { n = PicoDrive.Find(PicoDrives(), PicoDrive.ListRoot, PicoDrive.ReadInfo).Count; } catch (Exception) { n = 0; }
        if (n != _picoSeen) { _picoSeen = n; PicoStep(null); }
    }

    private void PicoTouch(SerialPortInfo? p)
    {
        if (p == null) { PicoStep("No Pico's USB serial port (Raspberry Pi, VID 2E8A) is plugged in: hold BOOTSEL while plugging it in instead."); return; }
        try { using var t = WinSerialPort.Open(p.Name, 1200); Thread.Sleep(200); }
        catch (EspException ex) { PicoStep(p.Name + ": " + ex.Message); return; }
        PicoStep("It restarts into its bootloader: the RP2350 drive shows here in a moment.");
    }

    private async void PicoFlash()
    {
        _picoTimer?.Stop();
        var drive = _picoDrive!.Value.Drive;
        var cat = _catalog ?? _gh;
        var bd = cat?.Builds.FirstOrDefault(x => x.IsUf2 && x.Chip == "rp2350" && x.Board == "rpi-pico2w");
        if (cat == null || bd == null) { PicoStep(_catalog == null && _gh == null ? "Neither ZIGMon nor GitHub has said what there is to flash yet (" + (_catalogErr.Length > 0 ? _catalogErr : _ghErr) + ")." : "The firmware " + cat!.Version + " has no build for the Pico 2 W."); return; }
        var bar = new ProgressBar { Height = 8, Minimum = 0, Maximum = 1000, Margin = new Thickness(0, 6, 0, 6) };
        var say = new TextBlock { Foreground = B("TextDimBrush") };
        Show("Flash", b =>
        {
            b.Children.Add(Hero("\uE896", "Flashing the Pico 2 W\u2026", "Firmware " + cat.Version + " (" + (ReferenceEquals(cat, _gh) ? "from GitHub" : "from ZIGMon, signed by " + cat.SignedBy) + ") onto " + drive.Root, spin: true));
            b.Children.Add(bar);
            b.Children.Add(say);
        });
        var before = WinSerialPort.List().Select(p => p.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        bool ok = await Work(ct =>
        {
            Dispatcher.Invoke(() => say.Text = "Fetching the UF2…");
            var uf2 = ImageFor(cat, bd, ct);
            Dispatcher.Invoke(() => say.Text = "Copying it onto " + drive.Root + "…");
            PicoDrive.Write(drive, uf2, PicoDrive.ListRoot, PicoDrive.ReadInfo, PicoDrive.WriteFile,
                f => Dispatcher.BeginInvoke(() => { bar.Value = f * 1000; say.Text = "Copying… " + (int)(f * 100) + " %"; }));
            Log("UF2 written onto " + drive.Root + ": the Pico restarts into the gateway");
            Dispatcher.Invoke(() => say.Text = "Waiting for its USB serial port…");
            SerialPortInfo? port = null;
            for (int i = 0; i < 40 && port == null; i++)
            {
                ct.ThrowIfCancellationRequested();
                Thread.Sleep(500);
                port = WinSerialPort.List().FirstOrDefault(p => p.IsPico);
            }
            _portInfo = port ?? throw new EspException("the UF2 is on it, but its USB serial port did not show within 20 s: plug it in again and use Set up over USB");
        }, w => Show("Flash", b =>
        {
            b.Children.Add(Hero("\uE7BA", "Not flashed", "", tone: "CritBrush"));
            b.Children.Add(Note(w, "CritBrush"));
        }, ("Close", "left", Close), ("Start again", "primary", () => PicoStep(null))));
        if (!ok) return;
        SetupStart();
    }

    // (Pico) Update over USB: restarted into BOOTSEL (1200 baud), the UF2 onto the RP2350 drive (its settings stay: the UF2
    // writes only the program), its port back
    private async void PicoUsbUpdate(FactoryBuild bd)
    {
        string from = _status!.Fw;
        var say = new TextBlock { Foreground = B("TextDimBrush") };
        Show("Check", b =>
        {
            b.Children.Add(Hero("\uE896", "Updating the Pico 2 W over USB\u2026", "Firmware " + SetupCat!.Version + ": into its bootloader, the UF2 onto the RP2350 drive. Its settings stay.", spin: true));
            b.Children.Add(say);
        });
        var info = _portInfo!;
        bool ok = await Work(ct =>
        {
            var uf2 = ImageFor(SetupCat!, bd, ct);
            Dispatcher.Invoke(() => say.Text = "Into its bootloader…");
            ClosePort();
            using (WinSerialPort.Open(info.Name, 1200)) Thread.Sleep(200);
            (DriveSeen Drive, string Info)? d = null;
            for (int i = 0; i < 30 && d == null; i++)
            {
                ct.ThrowIfCancellationRequested();
                Thread.Sleep(500);
                var f = PicoDrive.Find(PicoDrives(), PicoDrive.ListRoot, PicoDrive.ReadInfo);
                if (f.Count > 0) d = f[0];
            }
            if (d == null) throw new EspException("its RP2350 drive did not show within 15 s: hold BOOTSEL while plugging it in, then Flash a new ESP → A Raspberry Pi Pico 2 W");
            Dispatcher.Invoke(() => say.Text = "Copying the UF2 onto " + d.Value.Drive.Root + "…");
            PicoDrive.Write(d.Value.Drive, uf2, PicoDrive.ListRoot, PicoDrive.ReadInfo, PicoDrive.WriteFile);
            Dispatcher.Invoke(() => say.Text = "Restarting into " + SetupCat!.Version + "…");
            OpenConsole(null, ct);
            _con!.Hello(40000);
            _status = _con.Status();
        }, w => Show("Check", b =>
        {
            b.Children.Add(Hero("\uE7BA", "The update did not finish", "", tone: "CritBrush"));
            b.Children.Add(Note(w + ". Until a UF2 is copied it keeps the firmware it had (" + from + ").", "CritBrush"));
        }, ("Close", "left", Close), ("Back", "primary", () => ConnectStep(null))));
        if (!ok) return;
        CheckDraw();
    }

    private async void Talk()
    {
        var info = _portInfo!;
        Show("Connect", b => b.Children.Add(Hero("\uE945", "Talking to its bootloader…", "Restarting it into the bootloader and asking what it is. A few seconds.", spin: true)));
        bool ok = await Work(ct =>
        {
            _port = WinSerialPort.Open(info.Name);
            _loader = new EspLoader(_port, Log);
            _loader.Connect(info.IsUsbJtag, ct);
            _loader.Detect(info.IsUsbJtag);
            Log("chip: " + _loader.ChipName + (_loader.Mac.Length > 0 ? ", MAC " + _loader.Mac : ""));
            if (_loader.Chip == null) return;
            _loader.RunStub();
            try { _loader.ChangeBaud(info.FastBaud); }
            catch (EspException e) { Log("stays at 115200 baud: " + e.Message); }
            _loader.DetectFlash();
            var l = _loader;
            _probe = EspProbe.Probe(l.Chip.Key, (a, n) => l.ReadFlash(a, n), l.FlashSize, Log);
            if (l.FlashSize == null && _probe.FlashSize is long fs) l.SetFlashSize(fs);
        }, w => ConnectStep(w + (w.Contains("Hold BOOT") ? "" : " Hold BOOT down, press and let go of RESET (EN), keep BOOT down and try again.")));
        if (!ok) { ClosePort(); return; }
        if (_catalogAsk != null) try { await _catalogAsk; } catch (Exception) { }
        if (_ghAsk != null) await Task.WhenAny(_ghAsk, Task.Delay(5000));   // (1.13.1) GitHub's catalogue, a few seconds at most
        _board = "";
        _target = "zigmon";
        BoardStep();
    }

    // ---- 2. Board -----------------------------------------------------------------------------------------------------

    private string ChipKey => _loader?.Chip?.Key ?? "";

    private void BoardStep()
    {
        var l = _loader!;
        string chip = ChipKey;
        // (1.13.1) no ZIGMon catalogue but GitHub's: GitHub's; GitHub's gone: ZIGMon's again
        if (_target == "zigmon" && (_catalog == null || !_catalog.For(chip).Any()) && _gh != null && _gh.For(chip).Any()) _target = "github";
        if (_target == "github" && _gh == null) _target = "zigmon";
        var builds = Cat?.For(chip).ToList() ?? new List<FactoryBuild>();
        if (_board.Length == 0 || !builds.Any(x => x.Board == _board))
        {
            string guess = EspImage.GuessBoard(chip, _portInfo?.Vid ?? 0, _probe?.OnIt);
            _board = builds.Any(x => x.Board == guess) ? guess : builds.FirstOrDefault()?.Board ?? "";
        }
        bool slzbChip = EspImage.Slzb.ContainsKey(chip);
        bool slzbBoard = slzbChip && (chip == "esp32" || _board.StartsWith("slzb", StringComparison.Ordinal) || (_probe?.SlzbOs ?? false));
        if (builds.Count == 0 && slzbChip && _target != "own") _target = "slzbos";
        if (!slzbBoard && _target == "slzbos") _target = "zigmon";
        long need = 16L << 20;
        bool small = l.FlashSize is long fs && fs < need && Ours;
        bool can = l.Chip != null && !small && (_target == "slzbos" ? slzbChip : _target == "own" ? _own != null && _ownTrust : builds.Count > 0);
        Show("Board", b =>
        {
            b.Children.Add(Facts(("Chip", l.ChipName), ("MAC", l.Mac.ToUpperInvariant()), ("Flash", l.FlashSize is long f ? EspChip.SizeText(f) + (_probe?.FlashFrom is { Length: > 0 } ff ? " · from " + ff : "") : "not read"),
                ("USB", _portInfo?.BridgeName ?? "")));
            if (_probe?.OnIt is { } on)
            {
                bool newer = Cat != null && Newer(Cat.Version, on.Fw);
                b.Children.Add(Note("ZIGMon Gateway " + on.Fw + " is on it · " + (on.Board == "generic" ? "generic build" : on.Board) + ", running from " + on.Apps[on.Slot].Label
                    + (Cat != null ? newer ? " · " + Cat.Version + " can replace it and keep its settings" : " · the newest already" : ""), "OkBrush", "\uE73E"));
            }
            else if (_probe?.SlzbOs == true)
                b.Children.Add(Note("SMLIGHT SLZB-OS is on it: ZIGMon's firmware can replace it (back it up first), or a newer SLZB-OS can go on.", "InfoBrush", "\uE701"));
            if (l.Chip == null)
            {
                b.Children.Add(Note("ZIGMon's gateway firmware is built for the ESP32-S3, the ESP32-C5 and (the M5Stack Core2) the classic ESP32. This is " + l.ChipName + ": there is nothing to flash into it.", "CritBrush"));
                return;
            }
            if (small) b.Children.Add(Note("Its flash is " + EspChip.SizeText(l.FlashSize!.Value) + ". The gateway firmware needs 16 MB: two app slots of 6 MB each, so that it can update itself and fall back.", "CritBrush"));
            b.Children.Add(H("What goes on it?"));
            var zb = _catalog?.For(chip).ToList() ?? new List<FactoryBuild>();
            b.Children.Add(Choice("\uE950", "ZIGMon Gateway", zb.Count == 0 ? "Not built for " + l.ChipName + " yet." + (_catalogErr.Length > 0 ? " (" + _catalogErr + ")" : "")
                : "ZIGMon's gateway firmware " + _catalog!.Version + ", signed by " + _catalog.SignedBy + " - checked here against the release key: Ethernet, the radio, every module, updates from ZIGMon.",
                "", _target == "zigmon", () => { _target = "zigmon"; BoardStep(); }, off: zb.Count == 0));
            // (1.13.1) the same firmware straight from GitHub: works without ZIGMon
            var gb = _gh?.For(chip).ToList() ?? new List<FactoryBuild>();
            b.Children.Add(Choice("\uE774", "ZIGMon Gateway from GitHub", _ghAsking ? "Checking github.com/" + Core.GitHubSource.Repo + "…"
                : gb.Count > 0 ? "Firmware " + _gh!.Version + " from github.com/" + Core.GitHubSource.Repo + ", firmware.json signed by " + _gh.SignedBy + " - checked here; each image's SHA-256 from that signed file. No ZIGMon needed."
                : _gh != null ? "Not built for " + l.ChipName + " in the release on GitHub." : (_ghErr.Length > 0 ? _ghErr : "Not checked yet."),
                gb.Count > 0 ? "v" + _gh!.Version : "", _target == "github", () => { _target = "github"; BoardStep(); }, off: gb.Count == 0));
            var again = new Button { Content = _ghAsking ? "Checking GitHub…" : "Check GitHub", Style = (Style)FindResource("GhostButton"), IsEnabled = !_ghAsking,
                HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 10) };
            again.Click += (_, _) => _ = AskGitHub(true);
            b.Children.Add(again);
            if (slzbBoard || (slzbChip && builds.Count == 0))
                b.Children.Add(Choice("\uE701", "SMLIGHT SLZB-OS", "SMLIGHT's own firmware, the newest release, fetched by ZIGMon from updates.smlight.tech - not signed by ZIGMon. For "
                    + EspImage.Slzb[chip].Name + ".", _probe?.SlzbOs == true ? "back to factory" : "", _target == "slzbos", () => { _target = "slzbos"; BoardStep(); }));
            b.Children.Add(Choice("\uE898", "Your own image", "A full image from this computer - a build to try before it is released, or another firmware - written at 0x0. Not signed by ZIGMon: checked for this chip, its SHA-256 shown.",
                "", _target == "own", () => { _target = "own"; BoardStep(); }));
            if (_target == "own") { OwnPicker(b); return; }
            if (!Ours || builds.Count == 0) return;
            b.Children.Add(H("Which board is it?"));
            string guess = EspImage.GuessBoard(chip, _portInfo?.Vid ?? 0, _probe?.OnIt);
            foreach (var bd in builds)
            {
                string words = EspImage.Boards.TryGetValue(bd.Chip + "/" + bd.Board, out var w) ? w.Words : "";
                b.Children.Add(Choice(bd.Board.StartsWith("slzb", StringComparison.Ordinal) ? "\uE701" : bd.Board == "generic" ? "\uE950" : "\uE7F4", bd.BoardName,
                    words + (words.Length > 0 ? " · " : "") + "Firmware " + Cat!.Version + " · " + EspChip.SizeText(bd.Size), bd.Board == guess ? "likely" : "",
                    bd.Board == _board, () => { _board = bd.Board; BoardStep(); }));
            }
        }, ("Cancel", "left", Close), ("Another port", "ghost", () => ConnectStep(null)), ("Next", "primary", can ? BackupStep : null));
    }

    // (1.13.1) firmware.json and its signature from GitHub, checked against the release keys this app trusts
    private async Task AskGitHub(bool redraw)
    {
        if (_ghAsking) return;
        _ghAsking = true;
        if (redraw) Dispatcher.Invoke(BoardStep);
        try
        {
            using var http = Core.GitHubSource.Client();
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            _gh = await Core.GitHubSource.EspCatalogAsync(http, Core.ReleaseKeys.Embedded, cts.Token);
            _ghErr = "";
        }
        catch (Exception e) when (e is EspException || e is HttpRequestException || e is IOException || e is TaskCanceledException || e is System.Text.Json.JsonException)
        {
            _gh = null;
            _ghErr = e is TaskCanceledException ? "GitHub did not answer in 30 s" : e is EspException ? e.Message : "GitHub could not be reached: " + e.Message;
        }
        _ghAsking = false;
        if (redraw) Dispatcher.Invoke(() => { if (_loader != null && _shown == "Board") BoardStep(); });
    }

    // the image for a build of a catalogue: from GitHub when that is where the catalogue came from, else from ZIGMon
    private byte[] ImageFor(FirmwareCatalog cat, FactoryBuild bd, CancellationToken ct)
    {
        if (ReferenceEquals(cat, _gh))
        {
            using var http = Core.GitHubSource.Client();
            return Core.GitHubSource.EspImageAsync(http, bd, ct).GetAwaiter().GetResult();
        }
        return _app.FactoryImageAsync(cat, bd, ct).GetAwaiter().GetResult();
    }

    private void OwnPicker(StackPanel b)
    {
        b.Children.Add(H("Your image"));
        var pick = new Button { Content = _own == null ? "Choose the image…" : "Another file…", Style = (Style)FindResource("GhostButton"), HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 10) };
        pick.Click += (_, _) =>
        {
            var dlg = new Microsoft.Win32.OpenFileDialog { Filter = "Full ESP images (*.bin)|*.bin|All files|*.*", Title = "The full image written at 0x0 (…-factory.bin, or Arduino's …ino.merged.bin)" };
            if (dlg.ShowDialog(this) != true) return;
            try
            {
                var fi = new FileInfo(dlg.FileName);
                if (fi.Length > 64L << 20) throw new IOException("it is larger than any ESP's flash");
                var data = File.ReadAllBytes(dlg.FileName);
                var (err, mark) = EspImage.CheckOwn(data, ChipKey, _loader?.FlashSize);
                if (err != null) { MessageBox.Show(this, fi.Name + ": " + err, "Your own image", MessageBoxButton.OK, MessageBoxImage.Warning); return; }
                _own = (data, fi.Name, Convert.ToHexStringLower(SHA256.HashData(data)), mark);
                _ownTrust = false;
                Log("your image: " + fi.Name + ", " + data.Length + " bytes, SHA-256 " + _own.Value.Sha + (mark != null ? " - ZIGMon Gateway " + mark.Version + " (" + mark.Chip + "/" + mark.Board + ")" : " - another firmware"));
            }
            catch (IOException e) { MessageBox.Show(this, "It could not be read: " + e.Message, "Your own image", MessageBoxButton.OK, MessageBoxImage.Warning); return; }
            BoardStep();
        };
        b.Children.Add(pick);
        if (_own is not { } o) return;
        b.Children.Add(Facts(("File", o.Name), ("Size", EspChip.SizeText(o.Data.Length) + " · written at 0x0"),
            ("What it is", o.Mark != null ? "ZIGMon Gateway " + o.Mark.Version + " · " + o.Mark.Chip + "/" + o.Mark.Board : "Another firmware (no ZIGMon marker)"), ("SHA-256", o.Sha)));
        b.Children.Add(Note("Not signed by ZIGMon: checked only that it is a full image for this " + (_loader?.ChipName ?? "chip") + ". Flash only an image you built yourself or trust where it came from."
            + (o.Mark != null ? " After it: the set-up over USB and pairing, as with ZIGMon's own." : " After it: nothing of ZIGMon's is set up."), "WarnBrush"));
        var trust = new CheckBox { Content = "I trust this image - I built it, or I know where it came from", Style = (Style)FindResource("Switch"), IsChecked = _ownTrust };
        trust.Click += (_, _) => { _ownTrust = trust.IsChecked == true; BoardStep(); };
        b.Children.Add(trust);
    }

    private static bool Newer(string a, string b)
    {
        int[] P(string v) => v.Split('.').Select(x => int.TryParse(x, out int n) ? n : 0).Concat(new[] { 0, 0, 0 }).Take(3).ToArray();
        var x = P(a); var y = P(b);
        for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] > y[i];
        return false;
    }

    // ---- 3. Backup ----------------------------------------------------------------------------------------------------

    private void BackupStep()
    {
        bool onIt = Ours && _probe?.OnIt is { } on && on.Chip == ChipKey;
        // a working gateway: updated, its settings kept - unless another choice is made here
        if (onIt && !_updateAsked) { _updateAsked = true; _update = true; _backup = false; }
        if (!onIt) _update = false;
        bool slzbish = _probe?.SlzbOs == true || _board.StartsWith("slzb", StringComparison.Ordinal);
        long size = _loader?.FlashSize ?? 16L << 20;
        int mins = Math.Max(1, (int)Math.Round(size / ((_portInfo?.IsUsbJtag ?? false) ? 400000.0 : 75000.0) / 60));
        Show("Backup", b =>
        {
            b.Children.Add(H("Keep what is on it now?"));
            if (onIt)
            {
                var on = _probe!.OnIt!;
                b.Children.Add(Choice("\uE72C", "Update it - keep its settings", "ZIGMon Gateway " + on.Fw + " runs on it: the new firmware goes into the slot it is not running ("
                    + on.Apps[1 - on.Slot].Label + "), then it starts from there. Wi-Fi, the pairing and every setting stay.", "usual", _update,
                    () => { _update = true; _backup = false; BackupStep(); }));
                b.Children.Add(Choice("\uE945", "Start over", "Everything on it is erased, and it is set up again from the start.", "", !_update && !_backup,
                    () => { _update = false; _backup = false; BackupStep(); }));
            }
            else
                b.Children.Add(Choice("\uE945", "No - it is new", "Nothing on it to keep: straight to flashing.", slzbish ? "" : "usual", !_backup,
                    () => { _backup = false; BackupStep(); }));
            b.Children.Add(Choice("\uE74E", "Back it up first", "All " + EspChip.SizeText(size) + " read into a file on this computer, about " + mins + " min. Put back with this window (Your own image) or esptool: write_flash 0x0 <file>.",
                _probe?.SlzbOs == true ? "its SLZB-OS and settings" : slzbish ? "for SLZB-OS" : "", _backup && !_update, () => { _backup = true; _update = false; BackupStep(); }));
            if (_backupFile != null) b.Children.Add(Note("Backed up into " + _backupFile, "OkBrush", "\uE73E"));
        }, ("Back", "left", BoardStep), ("Cancel", "ghost", Close),
           (_backup && !_update && _backupFile == null ? "Back it up" : "Next", "primary", () => { if (_backup && !_update && _backupFile == null) BackupRun(); else FlashStep(); }));
    }
    private bool _updateAsked;

    private async void BackupRun()
    {
        string name = "esp-" + ChipKey + "-" + (_loader?.Mac ?? "").Replace(":", "") + "-backup-" + DateTime.Now.ToString("yyyyMMdd-HHmm", System.Globalization.CultureInfo.InvariantCulture) + ".bin";
        var dlg = new Microsoft.Win32.SaveFileDialog { Filter = "ESP flash backup (*.bin)|*.bin", FileName = name, Title = "Back the ESP up into",
            InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments) };
        if (dlg.ShowDialog(this) != true) return;
        string path = dlg.FileName;
        long size = _loader?.FlashSize ?? 16L << 20;
        var bar = new ProgressBar { Height = 8, Minimum = 0, Maximum = 1000, Margin = new Thickness(0, 10, 0, 6) };
        var say = new TextBlock { Foreground = B("TextDimBrush") };
        Show("Backup", b => { b.Children.Add(Hero("\uE74E", "Backing it up…", "All " + EspChip.SizeText(size) + " read into " + Path.GetFileName(path) + ", checked against the MD5 the ESP computes.", spin: true)); b.Children.Add(bar); b.Children.Add(say); });
        var t0 = DateTime.UtcNow;
        var prog = new Progress<FlashProgress>(p =>
        {
            bar.Value = p.Fraction * 1000;
            double s = (DateTime.UtcNow - t0).TotalSeconds, f = Math.Max(p.Fraction, 0.0001);
            say.Text = (int)(p.Fraction * 100) + " %" + (p.Fraction > 0.02 ? " · about " + Eta(s / f - s) + " left" : "");
        });
        byte[]? data = null;
        bool ok = await Work(ct => data = _loader!.ReadFlash(0, (int)size, prog, ct), w => { BackupStep(); MessageBox.Show(this, "The backup did not finish: " + w, "Backup", MessageBoxButton.OK, MessageBoxImage.Warning); });
        if (!ok || data == null) return;
        try
        {
            string tmp = path + ".part";
            await File.WriteAllBytesAsync(tmp, data);
            if (File.Exists(path)) File.Move(path, path + ".old-" + DateTime.Now.ToString("HHmmss", System.Globalization.CultureInfo.InvariantCulture));
            File.Move(tmp, path);
            _backupFile = path;
            Log("backed up: " + path + " (" + data.Length + " bytes, SHA-256 " + Convert.ToHexStringLower(SHA256.HashData(data))[..16] + "…)");
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            MessageBox.Show(this, "The backup was read but could not be saved: " + e.Message, "Backup", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        BackupStep();
    }

    private static string Eta(double s) => s < 60 ? Math.Max(1, (int)s) + " s" : (int)(s / 60) + " min " + (int)(s % 60) + " s";

    // ---- 4. Flash -----------------------------------------------------------------------------------------------------

    private void FlashStep()
    {
        var l = _loader!;
        bool up = _update && _probe?.OnIt != null && Ours;
        var bd = Cat?.For(ChipKey).FirstOrDefault(x => x.Board == _board);
        Show("Flash", b =>
        {
            if (_target == "slzbos")
                b.Children.Add(Hero("\uE701", "Ready to put SLZB-OS back", "SMLIGHT's own firmware, its newest release - written at 0x0 with its bootloader and partition table, then checked. Its settings start over."));
            else if (_target == "own")
                b.Children.Add(Hero("\uE898", "Ready to flash your image", _own!.Value.Name + " - written at 0x0 with its bootloader and partition table, then checked."));
            else if (up)
                b.Children.Add(Hero("\uE72C", "Ready to update", "Firmware " + Cat!.Version + " for the " + bd!.BoardName + " - written into " + _probe!.OnIt!.Apps[1 - _probe.OnIt.Slot].Label + ", the slot it is not running, then it starts from there. Its settings stay."));
            else
                b.Children.Add(Hero("\uE945", "Ready to flash", "Firmware " + Cat!.Version + " for the " + bd!.BoardName + " - written at 0x0 with its bootloader and partition table, then checked."));
            b.Children.Add(Facts(("ESP", l.ChipName + (l.Mac.Length > 0 ? " · " + l.Mac.ToUpperInvariant() : "")),
                ("Firmware", _target == "slzbos" ? "SLZB-OS, the newest release (fetched when you start)" : _target == "own" ? (_own!.Value.Mark is { } m ? "ZIGMon Gateway " + m.Version : "Another firmware") + " · " + EspChip.SizeText(_own.Value.Data.Length) : Cat!.Version + " · " + EspChip.SizeText(bd!.Size)),
                ("SHA-256", _target == "own" ? _own!.Value.Sha[..16] + "…" : Ours ? bd!.Sha256[..16] + "… (from the signed firmware.json)" : ""),
                ("Signed", Ours ? "by " + Cat!.SignedBy + ", checked here" : _target == "own" ? "no - your own file" : "no - SMLIGHT's, not ZIGMon's"),
                ("Backup", _backupFile ?? ""),
                ("Settings", up ? "kept - Wi-Fi, admin password, pairing, modules" : "")));
            if (!up)
            {
                var er = new CheckBox { Content = "Erase the whole flash first (recommended: no earlier Wi-Fi, keys or other firmware's settings stay behind)", Style = (Style)FindResource("Switch"), IsChecked = _erase };
                er.Click += (_, _) => _erase = er.IsChecked == true;
                b.Children.Add(er);
            }
        }, ("Back", "left", BackupStep), ("Cancel", "ghost", Close), (up ? "Update it" : _target == "slzbos" ? "Flash SLZB-OS" : "Flash it", "primary", FlashRun));
    }

    private async void FlashRun()
    {
        var l = _loader!;
        bool up = _update && _probe?.OnIt != null && Ours;
        var bd = Cat?.For(ChipKey).FirstOrDefault(x => x.Board == _board);
        var phases = new List<(string Key, string Words)> { ("get", _target == "own" ? "Your file read" : _target == "github" ? "Firmware from GitHub" : _target == "slzbos" ? "SLZB-OS fetched" : "Firmware from ZIGMon"), ("check", "Its SHA-256 checked") };
        if (_erase && !up) phases.Add(("erase", "Flash erased"));
        phases.AddRange(new[] { ("write", up ? "Written, settings kept" : "Written"), ("verify", "Verified (MD5)"), ("restart", "Restarted") });
        var marks = new Dictionary<string, TextBlock>();
        var bar = new ProgressBar { Height = 8, Minimum = 0, Maximum = 1000, Margin = new Thickness(0, 4, 0, 6) };
        var say = new TextBlock { Foreground = B("TextDimBrush"), Margin = new Thickness(0, 0, 0, 12) };
        Show("Flash", b =>
        {
            b.Children.Add(Hero("\uE945", up ? "Updating…" : "Flashing…", "Keep it plugged in: an interrupted write leaves it waiting for the next try, nothing worse.", spin: true));
            b.Children.Add(bar);
            b.Children.Add(say);
            foreach (var (k, w) in phases)
            {
                var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 3, 0, 3) };
                var dot = new TextBlock { Text = "\uE91F", FontFamily = (FontFamily)FindResource("IconFont"), Foreground = B("TextMutedBrush"), Width = 22 };
                marks[k] = dot;
                row.Children.Add(dot);
                row.Children.Add(new TextBlock { Text = w });
                b.Children.Add(row);
            }
        });
        void Phase(string k, string state) => Dispatcher.BeginInvoke(() =>
        {
            if (!marks.TryGetValue(k, out var d)) return;
            d.Text = state == "done" ? "\uE73E" : state == "now" ? "\uE768" : "\uE91F";
            d.Foreground = state == "done" ? B("OkBrush") : state == "now" ? B("InfoBrush") : B("TextMutedBrush");
        });
        var t0 = DateTime.UtcNow;
        var prog = new Progress<FlashProgress>(p =>
        {
            if (p.Phase == "erase") { say.Text = "Erasing the flash - up to a minute…"; return; }
            bar.Value = p.Fraction * 1000;
            double s = (DateTime.UtcNow - t0).TotalSeconds, f = Math.Max(p.Fraction, 0.0001);
            say.Text = (p.Phase == "verify" ? "Checking… " : "Writing… ") + (int)(p.Fraction * 100) + " %" + (p.Fraction > 0.02 ? " · about " + Eta(s / f - s) + " left" : "");
        });
        string version = "";
        bool ok = await Work(ct =>
        {
            Phase("get", "now");
            byte[] img;
            if (_target == "own")
            {
                img = _own!.Value.Data;
                if (Convert.ToHexStringLower(SHA256.HashData(img)) != _own.Value.Sha) throw new EspException("your file changed since it was checked - nothing written");
                version = _own.Value.Mark?.Version ?? _own.Value.Name;
            }
            else if (_target == "slzbos")
            {
                var s = _app.SlzbOsAsync(ChipKey, ct).GetAwaiter().GetResult();
                img = s.Data; version = s.Version;
            }
            else
            {
                img = ImageFor(Cat!, bd!, ct);
                version = Cat!.Version;
            }
            Phase("get", "done"); Phase("check", "done");
            Log("firmware " + version + ": " + img.Length + " bytes, SHA-256 " + Convert.ToHexStringLower(SHA256.HashData(img))[..16] + "…");
            IReadOnlyList<FlashFile> files;
            if (up)
            {
                var (f, how) = EspImage.SlotPlan(_probe!.OnIt!, img);
                Log("update: " + how);
                files = f;
            }
            else files = new[] { new FlashFile(0, img) };
            if (_erase && !up) Phase("erase", "now");
            var p2 = new Progress<FlashProgress>(p => { ((IProgress<FlashProgress>)prog).Report(p); if (p.Phase == "write") { if (_erase && !up) Phase("erase", "done"); Phase("write", "now"); } });
            l.WriteFlash(files, _erase && !up, p2, ct);
            Phase("write", "done"); Phase("verify", "done");
            Phase("restart", "now");
            l.HardReset();
            Phase("restart", "done");
            Log((up ? "updated: " : "flashed: ") + version);
        }, w => Show("Flash", b =>
        {
            b.Children.Add(Hero("\uE7BA", "The flash did not finish", "", tone: "CritBrush"));
            b.Children.Add(Note(w + ". The ESP is safe to try again: its ROM bootloader is never written.", "CritBrush"));
        }, ("Close", "left", Close), ("Try again", "primary", () => ConnectStep(null))));
        if (!ok) return;
        if (_target == "slzbos") { SlzbDone(version); return; }
        if (_target == "own" && _own?.Mark == null) { DoneStep("Your image is on it", _own!.Value.Name + " was written and verified, and the ESP restarted into it. It is another firmware, so ZIGMon sets nothing up on it."); return; }
        SetupStart();
    }

    private void SlzbDone(string version)
    {
        ClosePort();
        DoneStep("SLZB-OS " + version + " is on it", "It starts as from the factory. With an Ethernet cable it takes an address by DHCP: open http://slzb-06.local (or its address from your router). "
            + "Without one it opens its own Wi-Fi network (SLZB-06...) - join it and open http://192.168.1.1. Its Zigbee radio keeps the firmware it has.");
    }

    // ---- 5. Set up: the gateway's console -----------------------------------------------------------------------------

    /// <summary>The console after a flash: the same port opened again (the ESP's own USB comes back as a new one).</summary>
    private async void SetupStart()
    {
        var before = WinSerialPort.List().Select(p => p.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        Show("Set up", b => b.Children.Add(Hero("\uE756", "Starting it…", "Listening to its console for the first start: a key and a certificate of its own, a few seconds.", spin: true)),
            ("Skip", "left", () => { ClosePort(); DoneStep("Flashed", "The firmware is on it. Set it up any time: Set up over USB, or its own Wi-Fi network."); }));
        bool ok = await Work(ct =>
        {
            OpenConsole(before, ct);
            _con!.Hello(30000);
            _status = _con.Status();
            try { _known = _app.KnownGatewaysAsync(ct).GetAwaiter().GetResult(); } catch (EspException e) { Log("ZIGMon's gateways not read: " + e.Message); }
        }, w => Show("Set up", b =>
        {
            b.Children.Add(Hero("\uE7BA", "Its console does not answer", "", tone: "WarnBrush"));
            b.Children.Add(Note(w + ". Press its RESET button, or unplug and plug it in again, then try once more. Two USB ports: its console is on the one marked UART or COM.", "WarnBrush"));
        }, ("Skip", "left", () => { ClosePort(); DoneStep("Flashed", "The firmware is on it. Set it up any time: Set up over USB."); }), ("Try again", "primary", SetupStart)));
        if (!ok) return;
        _form = null; _wifiPair.Clear(); _adminPair.Clear();
        _nets = null;
        SetupDraw(null);
        Scan();
    }

    private void OpenConsole(HashSet<string>? before, CancellationToken ct)
    {
        string name = _portInfo!.Name;
        if (_port != null)
        {
            // (Pico) the RP2350's own USB CDC sends nothing until DTR is set; an ESP's lines are let go
            try { _port.BaudRate = 115200; _port.Dtr = _portInfo.IsPico; _port.Rts = _portInfo.IsPico; _con = new GatewayConsole(_port, Log); return; }
            catch (EspException) { ClosePort(); }
        }
        for (int i = 0; i < 12; i++)
        {
            ct.ThrowIfCancellationRequested();
            try
            {
                _port = WinSerialPort.Open(name);
                if (_portInfo!.IsPico) { _port.Dtr = true; _port.Rts = true; }   // (Pico) its CDC console wants DTR
                _con = new GatewayConsole(_port, Log);
                _unplugged = false;   // a re-enumeration seen on the way is not an unplug
                return;
            }
            catch (EspException) { Thread.Sleep(800); }
            if (i >= 2)
            {
                // (1.13.0) gone from the list (its own USB re-enumerating after the reset): waited for, up to 10 s - by its
                // name, or as the same vendor and product under a new name - and taken again
                var back = PortPick.WaitForReturn(WinSerialPort.List, _portInfo!, before, 10000, ct);
                if (back == null) break;
                if (!string.Equals(back.Name, name, StringComparison.OrdinalIgnoreCase)) Log("its USB came back as " + back.Name);
                _portInfo = back;
                name = back.Name;
                _unplugged = false;
            }
        }
        throw new EspException("the port is gone (" + name + ") and did not come back within 10 s");
    }

    private KnownGateway? Known => _status is { } s && s.Id.Length > 0 ? _known.FirstOrDefault(k => k.Id == s.Id) : null;
    private bool FpBad => Known is { } k && _status is { } s && k.Fingerprint.Length > 0 && s.Fingerprint.Length > 0 && k.Fingerprint != s.Fingerprint;

    private async void Scan()
    {
        var con = _con;
        if (con == null) return;
        IReadOnlyList<WifiNetwork> nets = Array.Empty<WifiNetwork>();
        await Work(_ => nets = con.Scan(), w => Log("scan: " + w));
        if (con != _con) return;
        _nets = nets;
        if (Body.Tag as string == "setup") SetupDraw(null);
    }

    private void SetupDraw(string? said)
    {
        var st = _status!;
        _form ??= SetupForm.From(st, Known, FpBad);
        var f = _form;
        Show("Set up", b =>
        {
            Body.Tag = "setup";
            b.Children.Add(Hero("\uE713", st.Name.Length > 0 ? "Set up " + st.Name : "Set it up", "ZIGMon Gateway " + st.Fw + " · " + st.Chip + "/" + st.Board
                + (st.Ip.Length > 0 ? " · at " + st.Ip : " · no network yet") + ". Each step is typed into its console, then checked."));
            if (said != null) b.Children.Add(Note(said, "CritBrush"));
            b.Children.Add(H("Names"));
            b.Children.Add(Field("Name shown in ZIGMon", f.Name, v => f.Name = v, 40, "Capitals kept, as typed"));
            var host = Field("Hostname (mDNS)", f.Host, v => f.Host = v, 32, ".local - a-z, 0-9 and -", lower: true);
            b.Children.Add(host);
            b.Children.Add(H("Network"));
            if (st.Eth.Used) b.Children.Add(Toggle("On Ethernet (" + (st.Eth.Up ? "up" : "cable not up") + ")", f.OnEthernet, v => { f.OnEthernet = v; SetupDraw(null); }));
            {
                var nets = new StackPanel();
                if (_nets == null) nets.Children.Add(new TextBlock { Text = "Its own scan of the Wi-Fi networks around it…", Foreground = B("TextMutedBrush"), Margin = new Thickness(0, 0, 0, 8) });
                else if (_nets.Count == 0) nets.Children.Add(new TextBlock { Text = "It hears no network. Type a hidden one below, or scan again.", Foreground = B("TextMutedBrush"), Margin = new Thickness(0, 0, 0, 8) });
                foreach (var n in (_nets ?? Array.Empty<WifiNetwork>()).Take(12))
                {
                    int bars = n.Rssi >= -55 ? 4 : n.Rssi >= -65 ? 3 : n.Rssi >= -75 ? 2 : 1;
                    nets.Children.Add(Choice(n.Secure ? "\uE72E" : "\uE701", n.Ssid, new string('▮', bars) + new string('▯', 4 - bars) + "  " + n.Rssi + " dBm · channel " + n.Channel + (n.Secure ? " · WPA" : " · open"),
                        n.Ssid == st.Wifi.Ssid && st.Wifi.Connected ? "connected" : "", f.Ssid == n.Ssid, () => { f.Ssid = n.Ssid; f.Secure = n.Secure; f.Hidden = false; SetupDraw(null); }));
                }
                b.Children.Add(nets);
                var scan = new Button { Content = _nets == null ? "Scanning…" : "Scan again", Style = (Style)FindResource("GhostButton"), IsEnabled = _nets != null, HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 8) };
                scan.Click += (_, _) => { _nets = null; SetupDraw(null); Scan(); };
                b.Children.Add(scan);
                b.Children.Add(Field("Network (SSID)", f.Ssid, v => { f.Ssid = v; f.Hidden = !(_nets ?? Array.Empty<WifiNetwork>()).Any(n => n.Ssid == v); }, 32, "Picked above, or typed for a hidden one"));
                // (1.13.3) typed twice, in the shared pair (kept across the form's redraws)
                b.Children.Add(Pair(_wifiPair, "Wi-Fi password", st.Wifi.Ssid.Length > 0 && f.Ssid == st.Wifi.Ssid ? "Empty keeps the one it has" : "8 to 63 characters; empty for an open network"));
            }
            b.Children.Add(Toggle("Static IP address (else automatic, DHCP)", f.StaticIp, v => { f.StaticIp = v; SetupDraw(null); }));
            if (f.StaticIp)
            {
                b.Children.Add(Field("IP address", f.Ip, v => f.Ip = v, 15, "192.168.1.40"));
                b.Children.Add(Field("Mask", f.Mask, v => f.Mask = v, 15, "255.255.255.0"));
                b.Children.Add(Field("Gateway", f.Gw, v => f.Gw = v, 15, "192.168.1.1"));
                b.Children.Add(Field("DNS (optional)", f.Dns, v => f.Dns = v, 15, "empty: the gateway's"));
            }
            b.Children.Add(H("Admin password of its web page"));
            if (st.Password) b.Children.Add(Toggle("Change it", f.ChangePassword, v => { f.ChangePassword = v; SetupDraw(null); }));
            else b.Children.Add(Note("A new gateway needs one: its web page is open to the first comer until it is set.", "WarnBrush"));
            if (f.ChangePassword || !st.Password)
            {
                f.ChangePassword = true;
                b.Children.Add(Pair(_adminPair, "Admin password", "8 to 64 characters - typed to the ESP only"));
            }
            b.Children.Add(H("ZIGMon"));
            string pairWords = Known is { } k ? (st.Paired && !FpBad ? "ZIGMon has it as " + k.Name + ", paired." : "ZIGMon has it as " + k.Name + ", but it needs pairing again" + (FpBad ? " (its certificate changed)." : "."))
                : st.Paired ? "It is paired with another ZIGMon" + (st.Zigmon.Length > 0 ? " (" + st.Zigmon + ")" : "") + "." : "Not in ZIGMon yet.";
            b.Children.Add(Toggle((Known != null ? "Pair it again with ZIGMon" : "Add it to ZIGMon") + " - " + pairWords, f.Pair, v => f.Pair = v));
            if (_mode == Mode.Setup && _upgradeOffer != null) b.Children.Add(_upgradeOffer);
        }, (_mode == Mode.Setup ? "Back" : "Skip", "left", _mode == Mode.Setup ? CheckDraw : () => { ClosePort(); DoneStep("Flashed", "Set it up any time: Set up over USB."); }),
           ("Apply", "primary", Apply));
        PairsChanged();
    }
    private UIElement? _upgradeOffer;

    private UIElement Field(string label, string value, Action<string> set, int max, string hint, bool lower = false)
    {
        var g = new Grid { Margin = new Thickness(0, 3, 0, 3) };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(170) });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center });
        var box = new TextBox { Text = value, MaxLength = max, Style = (Style)FindResource("Field"), ToolTip = hint };
        box.TextChanged += (_, _) =>
        {
            if (lower)
            {
                // a hostname as it is typed or pasted: lower case, made one at once (the name keeps its capitals)
                string c = GatewayConsole.HostClean(box.Text, typing: true);
                if (c != box.Text) { int at = box.CaretIndex; box.Text = c; box.CaretIndex = Math.Min(at, c.Length); }
            }
            set(box.Text);
        };
        Grid.SetColumn(box, 1);
        g.Children.Add(box);
        var sp = new StackPanel();
        sp.Children.Add(g);
        if (hint.Length > 0) sp.Children.Add(new TextBlock { Text = hint, FontSize = 11.5, Foreground = B("TextMutedBrush"), Margin = new Thickness(170, 0, 0, 4) });
        return sp;
    }

    // (1.13.3) every new password typed twice: one shared PasswordPair each, made once so a redraw of the form keeps them
    private readonly PasswordPair _wifiPair = new("Wi-Fi password", 8, 63, true);
    private readonly PasswordPair _adminPair = new("admin password", 8, 64, true);
    private Button? _primary;

    private UIElement Pair(PasswordPair pair, string label, string hint)
    {
        pair.Detach();
        var sp = new StackPanel();
        foreach (var (words, field) in new (string, FrameworkElement)[] { (label, pair.First), ("Again", pair.Again) })
        {
            var g = new Grid { Margin = new Thickness(0, 3, 0, 3) };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(170) });
            g.ColumnDefinitions.Add(new ColumnDefinition());
            g.Children.Add(new TextBlock { Text = words, VerticalAlignment = VerticalAlignment.Center });
            Grid.SetColumn(field, 1);
            g.Children.Add(field);
            sp.Children.Add(g);
            if (field == pair.First && hint.Length > 0)
                sp.Children.Add(new TextBlock { Text = hint, FontSize = 11.5, Foreground = B("TextMutedBrush"), Margin = new Thickness(170, 0, 0, 4) });
        }
        pair.Status.Margin = new Thickness(170, 0, 0, 4);
        sp.Children.Add(pair.Status);
        return sp;
    }

    // the form's passwords as the pairs have them, and Apply only once each typed twice matches
    private void PairsChanged()
    {
        if (_form is { } f)
        {
            f.WifiPassword = _wifiPair.Password; f.WifiPassword2 = _wifiPair.Repeat;
            f.Password1 = _adminPair.Password; f.Password2 = _adminPair.Repeat;
        }
        if (_primary is not null && _shown == "Set up")
        {
            string? why = _wifiPair.Problem ?? (_form?.ChangePassword == true ? _adminPair.Problem : null);
            _primary.IsEnabled = why is null;
            _primary.ToolTip = why;
        }
    }

    private UIElement Toggle(string words, bool on, Action<bool> set)
    {
        var c = new CheckBox { Content = new TextBlock { Text = words, TextWrapping = TextWrapping.Wrap, MaxWidth = 500 }, IsChecked = on, Style = (Style)FindResource("Switch"), Margin = new Thickness(0, 4, 0, 6) };
        c.Click += (_, _) => set(c.IsChecked == true);
        return c;
    }

    private async void Apply()
    {
        var st = _status!;
        var f = _form!;
        string? bad = SetupPlan.Problem(f, st);
        if (bad != null) { SetupDraw(bad); return; }
        var tasks = SetupPlan.Tasks(f, st, Known != null, con =>
        {
            var code = con.PairCode();
            var now = _status ?? st;
            string addr = now.Ip.Length > 0 ? now.Ip : code.Ip;
            var (ok, words, id) = _app.PairGatewayAsync(addr, code, f.Name.Trim(), _cts.Token).GetAwaiter().GetResult();
            if (!ok) throw new EspException(words);
            _pairedId = id;
        });
        var marks = new Dictionary<string, (TextBlock Dot, TextBlock Say)>();
        Show("Set up", b =>
        {
            Body.Tag = "apply";
            b.Children.Add(Hero("\uE713", "Setting it up…", "Each step typed into its console, then checked.", spin: true));
            foreach (var t in tasks)
            {
                var row = new Grid { Margin = new Thickness(0, 4, 0, 4) };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(26) });
                row.ColumnDefinitions.Add(new ColumnDefinition());
                var dot = new TextBlock { Text = "\uE91F", FontFamily = (FontFamily)FindResource("IconFont"), Foreground = B("TextMutedBrush") };
                var sp = new StackPanel();
                sp.Children.Add(new TextBlock { Text = t.Words, FontWeight = FontWeights.SemiBold });
                var say = new TextBlock { Foreground = B("TextDimBrush"), TextWrapping = TextWrapping.Wrap };
                sp.Children.Add(say);
                Grid.SetColumn(sp, 1);
                row.Children.Add(dot); row.Children.Add(sp);
                marks[t.Key] = (dot, say);
                b.Children.Add(row);
            }
        });
        void Mark(string k, string state, string words = "") => Dispatcher.BeginInvoke(() =>
        {
            if (!marks.TryGetValue(k, out var m)) return;
            m.Dot.Text = state == "done" ? "\uE73E" : state == "bad" ? "\uE711" : "\uE768";
            m.Dot.Foreground = state == "done" ? B("OkBrush") : state == "bad" ? B("CritBrush") : B("InfoBrush");
            m.Say.Text = words;
        });
        string failedAt = "";
        bool okAll = await Work(ct =>
        {
            foreach (var t in tasks)
            {
                ct.ThrowIfCancellationRequested();
                failedAt = t.Key;
                Mark(t.Key, "now");
                try { t.Run(_con!); }
                catch (EspException e) { Mark(t.Key, "bad", e.Message); throw; }
                if (t.Key is "net" or "wifi") _status = _con!.Status();
                Mark(t.Key, "done", t.Key == "net" && _status?.Ip.Length > 0 ? "at " + _status.Ip : "");
            }
            _status = _con!.Status();
        }, w => Dispatcher.BeginInvoke(() =>
        {
            Foot.Children.Clear();
            var back = new Button { Content = "Back to the settings", Style = (Style)FindResource("GhostButton") };
            back.Click += (_, _) => SetupDraw("One step did not go through (" + failedAt + "): " + w + ". The ones before it are kept. Fix it and apply again.");
            DockPanel.SetDock(back, Dock.Left);
            Foot.Children.Add(back);
            Term.IsExpanded = true;
        }));
        if (!okAll) return;
        var s = _status!;
        ClosePort();
        DoneStep((s.Name.Length > 0 ? s.Name : "The gateway") + " is set up",
            "At " + (s.Ip.Length > 0 ? s.Ip : "?") + " and https://" + s.Hostname + ".local/" + (_pairedId.Length > 0 ? " - paired with ZIGMon." : Known != null ? " - ZIGMon has it." : " - add it to ZIGMon any time."),
            _pairedId.Length > 0 || Known != null ? (_pairedId.Length > 0 ? _pairedId : Known!.Id) : null);
    }

    // ---- Set up over USB: read, check, update -------------------------------------------------------------------------

    private async void UsbRead()
    {
        var info = _portInfo!;
        Show("Connect", b => b.Children.Add(Hero("\uE756", "Asking it…", "Opening its console and pressing Enter until it shows its prompt.", spin: true)));
        bool ok = await Work(ct =>
        {
            _port = WinSerialPort.Open(info.Name);
            _con = new GatewayConsole(_port, Log);
            _con.Hello(12000);
            _status = _con.Status();
            if (_status.Fw.Length == 0) throw new EspException("it answers, but not as a ZIGMon gateway");
            try { _known = _app.KnownGatewaysAsync(ct).GetAwaiter().GetResult(); } catch (EspException e) { Log("ZIGMon's gateways not read: " + e.Message); }
        }, w => ConnectStep("No gateway console on that port (" + w + "). A new ESP without the gateway firmware: use Flash an ESP. Two USB ports: try the other one."));
        if (!ok) { ClosePort(); return; }
        if (_catalogAsk != null) try { await _catalogAsk; } catch (Exception) { }
        if (_ghAsk != null) await Task.WhenAny(_ghAsk, Task.Delay(5000));   // (1.13.1) GitHub's catalogue, a few seconds at most
        _form = null; _wifiPair.Clear(); _adminPair.Clear();
        CheckDraw();
    }

    private void CheckDraw()
    {
        var st = _status!;
        var known = Known;
        var bd = SetupCat?.For(st.Chip).FirstOrDefault(x => x.Board == st.Board);
        bool newer = bd != null && Newer(SetupCat!.Version, st.Fw);
        var issues = new List<(string Glyph, string Title, string Words, string Tone)>();
        if (!st.Password) issues.Add(("\uE72E", "No admin password", "Its web page is open to the first comer until one is set.", "WarnBrush"));
        if (st.Ip.Length == 0) issues.Add(("\uE701", "No network", st.Wifi.Ssid.Length > 0 ? "“" + st.Wifi.Ssid + "” does not take it: the password, or too far?" : "Nothing set up yet.", "WarnBrush"));
        if (FpBad) issues.Add(("\uE7BA", "Its certificate is not the one ZIGMon paired with", "A factory reset or a new board: pair it again.", "WarnBrush"));
        else if (known != null && !st.Paired) issues.Add(("\uE7BA", "It forgot ZIGMon", "ZIGMon has it as " + known.Name + ", but it is not paired: pair it again.", "WarnBrush"));
        else if (known == null && st.Paired) issues.Add(("\uE72E", "Paired with another ZIGMon", st.Zigmon, "InfoBrush"));
        else if (known == null) issues.Add(("\uE72E", "Not in ZIGMon yet", "Set up adds it.", "InfoBrush"));
        if (newer) issues.Add(("\uE896", "Firmware " + SetupCat!.Version + " is out", "It runs " + st.Fw + ".", "InfoBrush"));
        _upgradeOffer = null;
        Show("Check", b =>
        {
            Body.Tag = "check";
            b.Children.Add(Hero("\uE950", (st.Name.Length > 0 ? st.Name : "ZIGMon Gateway") + " · " + st.Fw,
                string.Join(" · ", new[] { st.Chip, st.Board, st.Ip.Length > 0 ? st.Ip : "no address", st.Hostname.Length > 0 ? st.Hostname + ".local" : "", st.Id.Length > 0 ? "id " + st.Id : "" }.Where(x => x.Length > 0)),
                tone: issues.Any(x => x.Tone == "WarnBrush") ? "WarnBrush" : "OkBrush"));
            string up = st.Uptime >= 86400 ? st.Uptime / 86400 + " d " + st.Uptime % 86400 / 3600 + " h" : st.Uptime >= 3600 ? st.Uptime / 3600 + " h " + st.Uptime % 3600 / 60 + " min" : st.Uptime / 60 + " min";
            b.Children.Add(Facts(("Network", st.Eth.Up ? "Ethernet " + st.Eth.Address : st.Wifi.Connected ? "Wi-Fi “" + st.Wifi.Ssid + "”" + (st.Wifi.Rssi is int r ? " " + r + " dBm" : "") : "none"),
                ("Address", (st.Ip.Length > 0 ? st.Ip : "none") + ((st.Eth.Up ? st.Eth.Dhcp : st.Wifi.Dhcp) == false ? " · static" : st.Ip.Length > 0 ? " · DHCP" : "")),
                ("Admin password", st.Password ? "set" : "not set"),
                ("ZIGMon", known != null ? (st.Paired && !FpBad ? "paired as " + known.Name : "needs pairing again") : st.Paired ? "another ZIGMon" : "not added"),
                ("Running for", st.Uptime > 0 ? up : ""), ("Firmware", st.Fw + (newer ? " → " + SetupCat!.Version + " out" : SetupCat != null ? " · the newest" : ""))));
            if (issues.Count == 0) b.Children.Add(Note("All good: online, protected, paired with this ZIGMon, on the newest firmware.", "OkBrush", "\uE73E"));
            foreach (var x in issues)
            {
                var n = Note(x.Title + (x.Words.Length > 0 ? " - " + x.Words : ""), x.Tone, x.Glyph);
                b.Children.Add(n);
            }
            if (newer && bd != null)
            {
                var upd = new Button { Content = "Update over USB to " + SetupCat!.Version + " (settings kept)", Style = (Style)FindResource("PrimaryButton"), HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 10) };
                upd.Click += (_, _) => UsbUpdate(bd);
                b.Children.Add(upd);
            }
            b.Children.Add(H("Ask it"));
            var asks = new WrapPanel();
            foreach (var (cmd, words) in new[] { ("status", "Status"), ("net", "Network"), ("modules", "Modules"), ("mem", "Memory"), ("log", "Recent log"), ("coredump", "Last crash"), ("fw", "Firmware slots"), ("identify 10", "Blink its LED") })
            {
                var a = new Button { Content = words, Style = (Style)FindResource("GhostButton"), Margin = new Thickness(0, 0, 8, 8) };
                a.Click += (_, _) => Ask(cmd);
                asks.Children.Add(a);
            }
            b.Children.Add(asks);
            var line = new Grid();
            line.ColumnDefinitions.Add(new ColumnDefinition());
            line.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var cmdBox = new TextBox { Style = (Style)FindResource("Field"), FontFamily = (FontFamily)FindResource("MonoFont"), ToolTip = "Any command - help lists them" };
            var send = new Button { Content = "Send", Style = (Style)FindResource("GhostButton"), Margin = new Thickness(8, 0, 0, 0) };
            void Go()
            {
                string c = cmdBox.Text.Trim();
                if (c.Length == 0) return;
                if (System.Text.RegularExpressions.Regex.IsMatch(c, @"^(password|webinit)\b")) { MessageBox.Show(this, "Set the admin password in Set up: it is typed there without showing.", "Ask it"); return; }
                if (System.Text.RegularExpressions.Regex.IsMatch(c, @"^factory-reset\b")) { MessageBox.Show(this, "A factory reset erases everything on it, the Wi-Fi and the pairing too: do it on its web page or type it on a serial terminal.", "Ask it"); return; }
                cmdBox.Text = "";
                Ask(c);
            }
            send.Click += (_, _) => Go();
            cmdBox.KeyDown += (_, e) => { if (e.Key == Key.Enter) { e.Handled = true; Go(); } };
            Grid.SetColumn(send, 1);
            line.Children.Add(cmdBox); line.Children.Add(send);
            b.Children.Add(line);
            var rb = new Button { Content = "Restart it", Style = (Style)FindResource("GhostButton"), HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 10, 0, 0) };
            rb.Click += async (_, _) =>
            {
                await Work(_ => { _con!.Send("reboot\n"); Thread.Sleep(4000); _con.Hello(25000); _status = _con.Status(); }, w => Log("restart: " + w));
                CheckDraw();
            };
            b.Children.Add(rb);
        }, ("Close", "left", Close), ("Set up", "primary", () => { _form = null; _wifiPair.Clear(); _adminPair.Clear(); _nets = null; SetupDraw(null); Scan(); }));
        Term.IsExpanded = true;
    }

    private async void Ask(string cmd)
    {
        Log("> " + cmd);
        await Work(_ => _con!.Run(cmd, 15000), w => Log("(" + w + ")"));
    }

    /// <summary>An update over USB that keeps every setting: into its bootloader, the app into the slot it is not running, otadata pointed at it.</summary>
    private async void UsbUpdate(FactoryBuild bd)
    {
        if (bd.IsUf2) { PicoUsbUpdate(bd); return; }   // (Pico) through BOOTSEL and its drive, not esptool
        var info = _portInfo!;
        string from = _status!.Fw;
        var bar = new ProgressBar { Height = 8, Minimum = 0, Maximum = 1000, Margin = new Thickness(0, 6, 0, 6) };
        var say = new TextBlock { Foreground = B("TextDimBrush") };
        Show("Check", b =>
        {
            b.Children.Add(Hero("\uE896", "Updating over USB…", "Firmware " + SetupCat!.Version + " for " + bd.Chip + "/" + bd.Board + ". Its settings stay: only the program is written.", spin: true));
            b.Children.Add(bar);
            b.Children.Add(say);
        });
        var before = WinSerialPort.List().Select(p => p.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var prog = new Progress<FlashProgress>(p => { bar.Value = p.Fraction * 1000; say.Text = (p.Phase == "verify" ? "Checking… " : "Writing… ") + (int)(p.Fraction * 100) + " %"; });
        bool ok = await Work(ct =>
        {
            Dispatcher.Invoke(() => say.Text = "Fetching the firmware from ZIGMon…");
            var img = ImageFor(SetupCat!, bd, ct);
            Dispatcher.Invoke(() => say.Text = "Into its bootloader…");
            _con = null;
            _loader = new EspLoader(_port!, Log);
            _loader.Connect(info.IsUsbJtag, ct);
            _loader.Detect(info.IsUsbJtag);
            _loader.RunStub();
            try { _loader.ChangeBaud(info.FastBaud); } catch (EspException e) { Log("stays at 115200 baud: " + e.Message); }
            _loader.DetectFlash();
            var l = _loader;
            var probe = EspProbe.Probe(l.Chip!.Key, (a, n) => l.ReadFlash(a, n), l.FlashSize, Log);
            if (probe.OnIt == null) throw new EspException("its firmware slots could not be read - nothing written");
            var (files, how) = EspImage.SlotPlan(probe.OnIt, img);
            Log("update: " + how);
            l.WriteFlash(files, false, prog, ct);
            l.HardReset();
            Dispatcher.Invoke(() => say.Text = "Restarting into " + SetupCat!.Version + "…");
            OpenConsole(before, ct);
            _con!.Hello(40000);
            _status = _con.Status();
        }, w => Show("Check", b =>
        {
            b.Children.Add(Hero("\uE7BA", "The update did not finish", "", tone: "CritBrush"));
            b.Children.Add(Note(w + ". It keeps the firmware it had (" + from + ") until a write completes.", "CritBrush"));
        }, ("Close", "left", Close), ("Back", "primary", () => ConnectStep(null))));
        if (!ok) return;
        CheckDraw();
    }

    // ---- (1.13.0) plugged in, pulled out --------------------------------------------------------------------------------

    private void OnPorts(PortChange c)
    {
        foreach (var p in c.Added) { _fresh.Add(p.Name); Log("port plugged in: " + p.Name + (p.Description.Length > 0 ? " (" + p.Description + ")" : "")); }
        foreach (var p in c.Removed) { _fresh.Remove(p.Name); Log("port pulled out: " + p.Name); }
        bool mineGone = _portInfo != null && c.Removed.Any(p => string.Equals(p.Name, _portInfo.Name, StringComparison.OrdinalIgnoreCase));
        if (mineGone && (_busy || _port != null)) _unplugged = true;
        string tag = Body.Tag as string ?? "";
        if (tag == "connect" && !_busy)
        {
            _portInfo = PortPick.After(c, _portInfo);
            ConnectStep(null);
        }
        else if (tag == "unplugged" && !_busy && _portInfo != null && c.Added.FirstOrDefault(p => PortPick.SameDevice(p, _portInfo)) is { } back)
        {
            _portInfo = back;
            ConnectStep(null);
        }
        else if (mineGone && !_busy && _port != null)
        {
            ClosePort();
            UnpluggedStep(null);
        }
    }

    private void UnpluggedStep(string? said)
    {
        ClosePort();
        string name = _portInfo?.Name ?? "its port";
        Show("Connect", b =>
        {
            b.Tag = "unplugged";
            b.Children.Add(Hero("\uE7BA", "The ESP was unplugged", "Its port (" + name + ") went away. Plug it back in: this window notices by itself and takes you back to Connect with it chosen.", tone: "WarnBrush", spin: false));
            if (!string.IsNullOrEmpty(said)) b.Children.Add(Note("What it was doing stopped: " + said + ". A write cut short leaves it waiting in its bootloader for the next try - nothing worse.", "WarnBrush"));
        }, ("Close", "left", Close), ("Start again", "primary", () => ConnectStep(null)));
        Body.Tag = "unplugged";
    }

    // ---- Done ---------------------------------------------------------------------------------------------------------

    private void DoneStep(string title, string words, string? gatewayId = null)
    {
        ClosePort();
        Show("Done", b =>
        {
            b.Children.Add(Hero("\uE73E", title, words, tone: "OkBrush"));
            if (_backupFile != null) b.Children.Add(Note("The backup is in " + _backupFile + ".", "InfoBrush", "\uE74E"));
        }, gatewayId != null ? ("Open it in ZIGMon", "ghost", () => _app.OpenGatewayInZigmon(gatewayId)) : ("", "spacer", null),
           ("Close", "primary", Close));
    }
}
