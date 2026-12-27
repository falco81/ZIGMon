using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;

using System.Windows.Automation;
using System.Windows.Threading;
using ZigmonNotifier.Core.SdCard;
using ZigmonNotifier.SdCard;

namespace ZigmonNotifier.Views;

/// <summary>
/// (Pi) The Raspberry Pi SD card writer (CLAUDE.md "Disk writer"); (1.13.0) a wizard - Image, Card, First start, Write.
/// A card can be chosen only when it was put in while this window is open and passes every DiskGuard rule (CardTracker:
/// the card or the reader pulled out and put back in counts as put in now); the list follows the reader or the card being
/// plugged in or pulled out at once (WM_DEVICECHANGE, a 1 s look as well). The write itself is the elevated helper's
/// (SdHelper), which checks every rule again on its own. The gateway's first-start settings go only onto the card.
/// </summary>
public partial class SdCardWindow : Window
{
    private readonly AppController _app;
    private readonly WindowsDisks _disks = new();
    private readonly CardTracker _tracker;
    private readonly DispatcherTimer _poll = new() { Interval = TimeSpan.FromSeconds(1) };
    private readonly DispatcherTimer _soon = new() { Interval = TimeSpan.FromMilliseconds(350) };
    private IReadOnlyList<CardRow> _rows = Array.Empty<CardRow>();
    private string _rowsSig = "";
    private DiskInfo? _chosen;
    private string? _lostWords;          // the chosen card went away: said on the Card and Write steps
    private SdSource _src = SdSource.Zigmon;
    private PiImageInfo? _zigmonImage;
    private string _zigmonWhy = "";
    private bool _zigmonAsked;
    // (1.13.1) the newest image on GitHub's releases, without ZIGMon
    private PiImageInfo? _ghImage;
    private string _ghWhy = "";
    private bool _ghAsking, _ghAsked;
    private string? _file;
    private string _fileSha = "";
    private long _fileSize;
    private bool _fileTrusted;
    private int _step;
    private bool _busy;
    private CancellationTokenSource? _cts;
    private IntPtr _devNotify = IntPtr.Zero;

    // the first-start settings: made once, kept across the steps
    private readonly ComboBox _ssid;
    private readonly PasswordBox _wifiPw = new() { MaxLength = 63 };
    private readonly TextBox _wifiPwShown = new() { MaxLength = 63, Visibility = Visibility.Collapsed };
    private readonly ComboBox _country;
    private readonly TextBox _gwName = new() { MaxLength = 40 };
    private readonly TextBox _host = new() { MaxLength = 32 };
    private readonly PasswordBox _adminPw = new() { MaxLength = 128 };
    private readonly CheckBox _ssh = new();
    private readonly TextBox _confirm = new() { MaxLength = 16 };
    private readonly TextBlock _strength = new() { FontSize = 11.5, Margin = new Thickness(150, 0, 0, 4), TextWrapping = TextWrapping.Wrap };
    private ProgressBar? _bar;
    private TextBlock? _status, _pace;
    private Button? _goButton;

    private static readonly string[] Countries = { "CZ", "SK", "DE", "AT", "PL", "HU", "GB", "IE", "FR", "NL", "BE", "LU", "CH", "IT", "ES",
        "PT", "DK", "SE", "NO", "FI", "EE", "LV", "LT", "SI", "HR", "RO", "BG", "GR", "UA", "US", "CA", "AU", "NZ", "JP" };

    internal SdCardWindow(AppController app)
    {
        InitializeComponent();
        Menus.ForWindow(this);
        Ui.ApplyIcon(this);
        _app = app;
        // what is there now never qualifies; (1.12.0) and if Windows could not list the disks just now, nothing is ever
        // offered in this window (an empty first list would make every disk look new)
        IReadOnlyList<DiskInfo>? first;
        try { first = _disks.List(); }
        catch (Exception e) when (e is Win32Exception || e is IOException || e is UnauthorizedAccessException) { first = null; }
        _tracker = new CardTracker(first);

        _ssid = new ComboBox { IsEditable = true, Style = (Style)FindResource("Drop") };
        _country = new ComboBox { IsEditable = true, Style = (Style)FindResource("Drop"), Text = "CZ" };
        foreach (var c in Countries) _country.Items.Add(c);
        _country.Text = "CZ";
        _wifiPw.Style = (Style)FindResource("SecretField");
        _wifiPwShown.Style = (Style)FindResource("Field");
        _gwName.Style = (Style)FindResource("Field");
        _host.Style = (Style)FindResource("Field");
        _adminPw.Style = (Style)FindResource("SecretField");
        _confirm.Style = (Style)FindResource("Field");
        _ssh.Style = (Style)FindResource("Switch");
        _ssh.Content = new TextBlock { TextWrapping = TextWrapping.Wrap,
            Text = "SSH on - for a terminal on the Pi. Users and their keys are added on the gateway's System page afterwards; password and root logins stay off until you turn them on there." };
        _host.TextChanged += (_, _) =>
        {
            // a hostname as it is typed or pasted: lower case at once (the gateway name keeps its capitals)
            string c = SdWizard.HostTyped(_host.Text);
            if (c != _host.Text) { int at = _host.CaretIndex; _host.Text = c; _host.CaretIndex = Math.Min(at, c.Length); }
        };
        _confirm.TextChanged += (_, _) => UpdateGo();
        _adminPw.PasswordChanged += (_, _) => Score();
        AutomationProperties.SetName(_confirm, "Confirmation: the card's size or ERASE");

        SourceInitialized += (_, _) => { Native.DarkTitleBar(this); HookDeviceChanges(); };
        _poll.Tick += (_, _) => RefreshCards();
        _soon.Tick += (_, _) => { _soon.Stop(); RefreshCards(); };
        _poll.Start();
        Closed += (_, _) =>
        {
            _poll.Stop(); _soon.Stop(); _cts?.Cancel();
            _wifiPw.Clear(); _wifiPwShown.Clear(); _adminPw.Clear();
            if (_devNotify != IntPtr.Zero) { UnregisterDeviceNotification(_devNotify); _devNotify = IntPtr.Zero; }
        };
        Loaded += async (_, _) => { _ = AskGitHub(); await AskZigmon(); _ = LoadNetworks(); };
        RefreshCards();
        Draw();
    }

    // ---- the card reader plugged in or pulled out: WM_DEVICECHANGE (and the 1 s look as well) --------------------------

    private const int WM_DEVICECHANGE = 0x0219, DBT_DEVICEARRIVAL = 0x8000, DBT_DEVICEREMOVECOMPLETE = 0x8004, DBT_DEVNODES_CHANGED = 0x0007;
    [StructLayout(LayoutKind.Sequential)]
    private struct DevBroadcastInterface { public int Size; public int DeviceType; public int Reserved; public Guid ClassGuid; public short Name; }
    [DllImport("user32.dll", SetLastError = true)] private static extern IntPtr RegisterDeviceNotification(IntPtr recipient, ref DevBroadcastInterface filter, int flags);
    [DllImport("user32.dll")] private static extern bool UnregisterDeviceNotification(IntPtr handle);
    private static readonly Guid DiskInterface = new("53f56307-b6bf-11d0-94f2-00a0c91efb8b");   // GUID_DEVINTERFACE_DISK

    private void HookDeviceChanges()
    {
        var src = HwndSource.FromHwnd(new WindowInteropHelper(this).Handle);
        if (src is null) return;
        src.AddHook(WndProc);
        var f = new DevBroadcastInterface { Size = Marshal.SizeOf<DevBroadcastInterface>(), DeviceType = 5 /* DBT_DEVTYP_DEVICEINTERFACE */, ClassGuid = DiskInterface };
        _devNotify = RegisterDeviceNotification(src.Handle, ref f, 0 /* DEVICE_NOTIFY_WINDOW_HANDLE */);
    }

    private IntPtr WndProc(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (msg == WM_DEVICECHANGE)
        {
            int ev = wParam.ToInt32();
            if (ev == DBT_DEVICEARRIVAL || ev == DBT_DEVICEREMOVECOMPLETE || ev == DBT_DEVNODES_CHANGED) { _soon.Stop(); _soon.Start(); }
        }
        return IntPtr.Zero;
    }

    private IReadOnlyList<DiskInfo> SafeList()
    {
        try { return _disks.List(); }
        catch (Exception e) when (e is Win32Exception || e is IOException || e is UnauthorizedAccessException) { return Array.Empty<DiskInfo>(); }
    }

    private void RefreshCards()
    {
        var now = SafeList();
        var rows = _tracker.Rows(now);
        string sig = string.Join("|", rows.Select(r => r.Disk.Number + ":" + r.Disk.Serial + ":" + r.Disk.SizeBytes + ":" + r.State + ":" + string.Join(",", r.Why)));
        var still = CardTracker.StillChosen(_chosen, rows);
        if (_chosen is not null && still is null)
        {
            _lostWords = _busy
                ? "The card was taken out while it was being written: what is on it now is not usable. Put it back in and write it again."
                : "The card you chose was taken out (or changed). Put it back in and choose it again.";
            _chosen = null;
        }
        if (sig == _rowsSig) return;
        _rowsSig = sig;
        _rows = rows;
        // one card ready and none chosen: chosen for you
        if (_chosen is null && !_busy && rows.Count(r => r.CanChoose) == 1) { _chosen = rows.First(r => r.CanChoose).Disk; _lostWords = null; }
        if (!_busy && (_step == 1 || _step == 3)) Draw();
        else DrawRail();
    }

    // ---- ZIGMon's image, the networks Windows sees ---------------------------------------------------------------------

    private async Task AskZigmon()
    {
        var (info, why) = await _app.PiImageAsync(CancellationToken.None);
        _zigmonImage = info;
        _zigmonWhy = why ?? "";
        _zigmonAsked = true;
        if (info is null && _src == SdSource.Zigmon && _file is not null) _src = SdSource.File;
        if (_step == 0) Draw(); else DrawRail();
    }

    // (1.13.1) GitHub's releases asked directly (no key, no ZIGMon): the newest one with a Raspberry Pi image
    private async Task AskGitHub()
    {
        if (_ghAsking) return;
        _ghAsking = true;
        if (_step == 0) Draw();
        try
        {
            using var http = Core.GitHubSource.Client();
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            var (info, why) = await Core.GitHubSource.PiImageAsync(http, cts.Token);
            _ghImage = info;
            _ghWhy = why;
        }
        catch (Exception e) when (e is HttpRequestException || e is IOException || e is TaskCanceledException || e is System.Text.Json.JsonException)
        {
            _ghImage = null;
            _ghWhy = "GitHub could not be reached: " + (e is TaskCanceledException ? "no answer in 30 s" : e.Message);
        }
        _ghAsking = false;
        _ghAsked = true;
        if (_ghImage is null && _src == SdSource.GitHub) _src = _file is not null ? SdSource.File : SdSource.Zigmon;
        if (_step == 0) Draw(); else DrawRail();
    }

    private async Task LoadNetworks()
    {
        try
        {
            string output = await Task.Run(() =>
            {
                var psi = new ProcessStartInfo("netsh", "wlan show networks") { RedirectStandardOutput = true, UseShellExecute = false, CreateNoWindow = true };
                using var p = Process.Start(psi);
                if (p is null) return "";
                string o = p.StandardOutput.ReadToEnd();
                p.WaitForExit(5000);
                return o;
            });
            foreach (var n in SdWizard.NetshNetworks(output)) if (!_ssid.Items.Contains(n)) _ssid.Items.Add(n);
        }
        catch (Exception e) when (e is Win32Exception || e is InvalidOperationException || e is IOException) { }   // no Wi-Fi on this PC: typed by hand
    }

    // ---- drawing -------------------------------------------------------------------------------------------------------

    private Brush B(string key) => (Brush)FindResource(key);
    private PiImageInfo? NetImage => _src == SdSource.Zigmon ? _zigmonImage : _src == SdSource.GitHub ? _ghImage : null;
    private bool HaveImage => _src == SdSource.Backup || ((_src == SdSource.Zigmon || _src == SdSource.GitHub) && NetImage is not null) || (_src == SdSource.File && _file is not null && _fileTrusted);

    private void DrawRail()
    {
        Steps.Children.Clear();
        for (int i = 0; i < SdWizard.Steps.Length; i++)
        {
            int at = i;
            bool open = SdWizard.StepOpen(i, _src, HaveImage, _chosen is not null) && !(_src == SdSource.Backup && i == 2);
            bool cur = i == _step, done = i < _step && open;
            var row = new Button { Style = (Style)FindResource("MenuRow"), Margin = new Thickness(-8, 0, 0, 6), IsEnabled = open && !_busy,
                Padding = new Thickness(8, 6, 8, 6), HorizontalContentAlignment = HorizontalAlignment.Left };
            AutomationProperties.SetName(row, "Step " + (i + 1) + ": " + SdWizard.Steps[i]);
            var sp = new StackPanel { Orientation = Orientation.Horizontal };
            var dot = new Border { Width = 26, Height = 26, CornerRadius = new CornerRadius(13), BorderThickness = new Thickness(1.5),
                BorderBrush = cur ? B("InfoBrush") : done ? B("OkBrush") : B("LineBrush"),
                Background = cur ? B("InfoSoftBrush") : done ? B("OkSoftBrush") : Brushes.Transparent,
                Child = new TextBlock { Text = done ? "\uE73E" : (i + 1).ToString(System.Globalization.CultureInfo.InvariantCulture),
                    FontFamily = done ? (FontFamily)FindResource("IconFont") : (FontFamily)FindResource("UiFont"), FontSize = done ? 11 : 12,
                    Foreground = cur ? B("InfoBrush") : done ? B("OkBrush") : B("TextMutedBrush"), HorizontalAlignment = HorizontalAlignment.Center,
                    VerticalAlignment = VerticalAlignment.Center, FontWeight = cur ? FontWeights.SemiBold : FontWeights.Normal } };
            sp.Children.Add(dot);
            var words = new StackPanel { Margin = new Thickness(11, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center };
            words.Children.Add(new TextBlock { Text = SdWizard.Steps[i], Foreground = cur ? B("TextBrush") : open ? B("TextDimBrush") : B("TextMutedBrush"),
                FontWeight = cur ? FontWeights.SemiBold : FontWeights.Normal });
            string sub = i switch
            {
                0 => _src == SdSource.Backup ? "a backup of a card" : _src == SdSource.File ? (_file is null ? "a file" : Path.GetFileName(_file)) : NetImage is { } zi ? "gateway " + zi.Version + (_src == SdSource.GitHub ? " (GitHub)" : "") : "",
                1 => _chosen is { } c ? DiskGuard.SizeText(c.SizeBytes) + " · " + (c.Model.Length > 0 ? c.Model : "card") : "",
                2 => _src == SdSource.Backup ? "not for a backup" : (_ssid.Text ?? "").Trim().Length > 0 ? (_ssid.Text ?? "").Trim() : "",
                _ => "",
            };
            if (sub.Length > 0) words.Children.Add(new TextBlock { Text = sub, FontSize = 11.5, Foreground = B("TextMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 140 });
            sp.Children.Add(words);
            row.Content = sp;
            row.Click += (_, _) => { _step = at; Draw(); };
            Steps.Children.Add(row);
        }
    }

    private void Draw()
    {
        DrawRail();
        Body.Children.Clear();
        Foot.Children.Clear();
        _bar = null; _status = null; _pace = null; _goButton = null;
        switch (_step)
        {
            case 0: DrawImage(); break;
            case 1: DrawCard(); break;
            case 2: DrawFirstStart(); break;
            default: DrawWrite(); break;
        }
    }

    private void Buttons(params (string Words, string Kind, Action? Go)[] buttons)
    {
        var close = new Button { Content = "Close", Style = (Style)FindResource("GhostButton"), IsCancel = true };
        close.Click += (_, _) => Close();
        DockPanel.SetDock(close, Dock.Left);
        Foot.Children.Add(close);
        foreach (var (words, kind, go) in buttons.Reverse())
        {
            var b = new Button { Content = words, Margin = new Thickness(10, 0, 0, 0), IsEnabled = go != null && !_busy,
                Style = (Style)FindResource(kind == "primary" ? "PrimaryButton" : kind == "danger" ? "DangerButton" : "GhostButton") };
            if (kind == "primary" || kind == "danger") b.IsDefault = true;
            if (go != null) b.Click += (_, _) => go();
            DockPanel.SetDock(b, Dock.Right);
            Foot.Children.Add(b);
            if (kind == "danger") _goButton = b;
        }
    }

    private UIElement Heading(string glyph, string title, string words)
    {
        var g = new Grid { Margin = new Thickness(0, 0, 0, 20) };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(new Border { Width = 48, Height = 48, CornerRadius = new CornerRadius(14), Background = B("InfoSoftBrush"), VerticalAlignment = VerticalAlignment.Top,
            Child = new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 22, Foreground = B("InfoBrush"),
                HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center } });
        var t = new StackPanel { Margin = new Thickness(16, 2, 0, 0) };
        t.Children.Add(new TextBlock { Text = title, FontSize = 19, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
        t.Children.Add(new TextBlock { Text = words, Margin = new Thickness(0, 4, 0, 0), TextWrapping = TextWrapping.Wrap, Foreground = B("TextDimBrush") });
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        return g;
    }

    private UIElement Note(string words, string tone = "WarnBrush", string glyph = "\uE7BA")
    {
        var soft = tone == "CritBrush" ? "CritSoftBrush" : tone == "OkBrush" ? "OkSoftBrush" : tone == "InfoBrush" ? "InfoSoftBrush" : "WarnSoftBrush";
        var edge = tone == "CritBrush" ? "CritEdgeBrush" : tone == "OkBrush" ? "OkEdgeBrush" : tone == "InfoBrush" ? "InfoEdgeBrush" : "WarnEdgeBrush";
        var g = new Grid();
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), Foreground = B(tone), FontSize = 15, Margin = new Thickness(0, 1, 10, 0) });
        var t = new TextBlock { Text = words, TextWrapping = TextWrapping.Wrap };
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        return new Border { Background = B(soft), BorderBrush = B(edge), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14, 10, 14, 10), Margin = new Thickness(0, 0, 0, 12), Child = g };
    }

    private Border Card(UIElement child, bool on = false, Action? click = null, bool off = false)
    {
        var c = new Border { CornerRadius = new CornerRadius(12), BorderThickness = new Thickness(on ? 1.6 : 1), Padding = new Thickness(16, 14, 16, 14),
            Margin = new Thickness(0, 0, 0, 10), Background = on ? B("InfoSoftBrush") : B("PanelBrush"), BorderBrush = on ? B("InfoEdgeBrush") : B("LineBrush"),
            Child = child, Opacity = off ? 0.55 : 1, Cursor = click != null && !off ? Cursors.Hand : null, Focusable = click != null && !off };
        if (click != null && !off)
        {
            c.MouseLeftButtonUp += (_, _) => click();
            c.KeyDown += (_, e) => { if (e.Key == Key.Enter || e.Key == Key.Space) { click(); e.Handled = true; } };
            c.MouseEnter += (_, _) => { if (!on) c.Background = B("HoverBrush"); };
            c.MouseLeave += (_, _) => { if (!on) c.Background = B("PanelBrush"); };
            KeyboardNavigation.SetIsTabStop(c, true);
        }
        return c;
    }

    private static Border Badge(string words, Brush fg, Brush bg) => new()
    {
        Margin = new Thickness(8, 0, 0, 0), Padding = new Thickness(8, 1, 8, 2), CornerRadius = new CornerRadius(8), Background = bg, VerticalAlignment = VerticalAlignment.Center,
        Child = new TextBlock { Text = words, FontSize = 11, Foreground = fg },
    };

    private Border Tile(string glyph, string title, string words, bool on, Action? click, bool off = false, UIElement? extra = null, string badge = "", string badgeTone = "Ok")
    {
        var g = new Grid();
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(new Border { Width = 40, Height = 40, CornerRadius = new CornerRadius(11), VerticalAlignment = VerticalAlignment.Top,
            Background = on ? B("InfoBrush") : B("Panel2Brush"),
            Child = new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 19, Foreground = on ? B("BgBrush") : B("TextDimBrush"),
                HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center } });
        var t = new StackPanel { Margin = new Thickness(14, 0, 0, 0) };
        var head = new WrapPanel();
        head.Children.Add(new TextBlock { Text = title, FontWeight = FontWeights.SemiBold, FontSize = 14.5, TextWrapping = TextWrapping.Wrap });
        if (badge.Length > 0) head.Children.Add(Badge(badge, B(badgeTone + "Brush"), B(badgeTone + "SoftBrush")));
        t.Children.Add(head);
        t.Children.Add(new TextBlock { Text = words, Margin = new Thickness(0, 4, 0, 0), TextWrapping = TextWrapping.Wrap, FontSize = 12.5, Foreground = B("TextDimBrush") });
        if (extra is not null) t.Children.Add(extra);
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        return Card(g, on, click, off);
    }

    private UIElement Row(string label, UIElement field, string hint = "")
    {
        var g = new Grid { Margin = new Thickness(0, 4, 0, 4) };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(150) });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, Foreground = B("TextDimBrush"), TextWrapping = TextWrapping.Wrap });
        Grid.SetColumn(field, 1);
        if (field is FrameworkElement fe && fe.Parent is Panel old) old.Children.Remove(fe);
        g.Children.Add(field);
        var sp = new StackPanel();
        sp.Children.Add(g);
        if (hint.Length > 0) sp.Children.Add(new TextBlock { Text = hint, FontSize = 11.5, TextWrapping = TextWrapping.Wrap, Foreground = B("TextMutedBrush"), Margin = new Thickness(150, 0, 0, 4) });
        return sp;
    }

    private UIElement Group(string glyph, string title, params UIElement[] rows)
    {
        var sp = new StackPanel();
        var head = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 8) };
        head.Children.Add(new TextBlock { Text = glyph, FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 15, Foreground = B("InfoBrush"), Margin = new Thickness(0, 1, 9, 0) });
        head.Children.Add(new TextBlock { Text = title, FontWeight = FontWeights.SemiBold });
        sp.Children.Add(head);
        foreach (var r in rows) sp.Children.Add(r);
        return Card(sp);
    }

    // ---- 1 the image ---------------------------------------------------------------------------------------------------

    private void DrawImage()
    {
        Body.Children.Add(Heading("\uE8B7", "What goes on the card", "ZIGMon's newest gateway image, a file of your own (also a backup to put back), or a backup of a card into a file."));

        string zWords; string zBadge = ""; bool zOff = false;
        if (!_zigmonAsked) zWords = "Asking ZIGMon which image is newest…";
        else if (_zigmonImage is { } zi)
        {
            zWords = "ZIGMon Gateway " + zi.Version + " for Raspberry Pi Zero 2 W" + (zi.Size is long s ? " · " + (s / 1e9).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) + " GB download" : "")
                     + " · downloaded once and its SHA-256 checked";
            zBadge = "signed ✓";
        }
        else { zWords = "Not available: " + (_zigmonWhy.Length > 0 ? _zigmonWhy : "ZIGMon did not say") + ". Choose a file instead."; zOff = true; }
        Body.Children.Add(Tile("\uE753", "The newest image from ZIGMon", zWords, _src == SdSource.Zigmon && !zOff, zOff ? null : () => { _src = SdSource.Zigmon; Draw(); }, zOff, null, zBadge));

        // (1.13.1) straight from GitHub's releases, without ZIGMon
        string gWords; string gBadge = ""; bool gOff = false;
        if (_ghAsking || !_ghAsked) gWords = "Checking GitHub's releases…";
        else if (_ghImage is { } gi)
        {
            gWords = "ZIGMon Gateway " + gi.Version + " for Raspberry Pi Zero 2 W, from github.com/" + Core.GitHubSource.Repo + (gi.Size is long gs ? " · " + (gs / 1e9).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) + " GB download" : "")
                     + " · its SHA-256 from the release checked";
            gBadge = "v" + gi.Version;
        }
        else { gWords = _ghWhy.Length > 0 ? _ghWhy : Core.GitHubSource.NoPiImage; gOff = true; }
        var gExtra = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 10, 0, 0) };
        var again = new Button { Content = _ghAsking ? "Checking…" : "Check GitHub", Style = (Style)FindResource("GhostButton"), IsEnabled = !_ghAsking };
        again.Click += (_, _) => _ = AskGitHub();
        gExtra.Children.Add(again);
        Body.Children.Add(Tile("\uE774", "The newest image from GitHub", gWords, _src == SdSource.GitHub && !gOff, gOff ? null : () => { _src = SdSource.GitHub; Draw(); }, gOff, gExtra, gBadge));

        var fileExtra = new StackPanel { Margin = new Thickness(0, 10, 0, 0) };
        var drop = new Border { BorderBrush = B("LineBrush"), BorderThickness = new Thickness(1.2), CornerRadius = new CornerRadius(10), Padding = new Thickness(14, 12, 14, 12),
            Background = B("Panel2Brush"), AllowDrop = true, Cursor = Cursors.Hand };
        var dropWords = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Center };
        dropWords.Children.Add(new TextBlock { Text = "\uE898", FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 16, Foreground = B("TextDimBrush"), Margin = new Thickness(0, 1, 10, 0) });
        dropWords.Children.Add(new TextBlock { Text = _file is null ? "Drop an .img, .img.gz or .zip here, or click to choose" : "Drop another file, or click to choose", Foreground = B("TextDimBrush"), TextWrapping = TextWrapping.Wrap });
        drop.Child = dropWords;
        drop.MouseLeftButtonUp += (_, _) => Browse();
        drop.DragOver += (_, e) => { e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None; e.Handled = true; };
        drop.Drop += (_, e) => { if (e.Data.GetData(DataFormats.FileDrop) is string[] f && f.Length > 0) UseFile(f[0]); };
        fileExtra.Children.Add(drop);
        if (_file is not null)
        {
            var facts = new StackPanel { Margin = new Thickness(0, 10, 0, 0) };
            facts.Children.Add(new TextBlock { Text = Path.GetFileName(_file) + " · " + (_fileSize / 1e9).ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " GB", FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
            facts.Children.Add(new TextBlock { Text = "SHA-256 " + (_fileSha.Length > 0 ? _fileSha : "being worked out…"), FontFamily = (FontFamily)FindResource("MonoFont"), FontSize = 11.5,
                Foreground = B("TextMutedBrush"), TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 3, 0, 6) });
            var trust = new CheckBox { Style = (Style)FindResource("Tick"), IsChecked = _fileTrusted, IsEnabled = _fileSha.Length > 0,
                Content = new TextBlock { Text = "I trust this image (it is not signed by ZIGMon: it is written as it is)", TextWrapping = TextWrapping.Wrap } };
            trust.Click += (_, _) => { _fileTrusted = trust.IsChecked == true; _src = SdSource.File; Draw(); };
            facts.Children.Add(trust);
            fileExtra.Children.Add(facts);
        }
        Body.Children.Add(Tile("\uE8E5", "A file on this computer", "An image of your own, or a backup made here to put back.", _src == SdSource.File, () => { _src = SdSource.File; Draw(); }, false, fileExtra,
            _file is not null && _fileTrusted ? "trusted" : "", "Warn"));

        Body.Children.Add(Tile("\uE896", "Back a card up into a file", "The whole card is read into an .img file in your own folders. Nothing is written to the card.", _src == SdSource.Backup,
            () => { _src = SdSource.Backup; Draw(); }));

        Buttons(("Next: the card", "primary", HaveImage ? () => { _step = 1; Draw(); } : null));
    }

    private void Browse()
    {
        var dlg = new Microsoft.Win32.OpenFileDialog { Filter = "Raspberry Pi images (*.img;*.img.gz;*.zip)|*.img;*.gz;*.zip|All files|*.*", Title = "An image for the card" };
        if (dlg.ShowDialog(this) == true) UseFile(dlg.FileName);
    }

    private async void UseFile(string path)
    {
        _file = path;
        _fileSha = "";
        _fileTrusted = false;
        _src = SdSource.File;
        try { _fileSize = new FileInfo(path).Length; } catch (IOException) { _fileSize = 0; }
        Draw();
        string want = path;
        string sha = await Task.Run(() => { try { return Core.SdCard.ImageSource.Sha256Of(want); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { return ""; } });
        if (_file != want) return;
        _fileSha = sha.Length > 0 ? sha : "not readable";
        if (_step == 0) Draw();
    }

    // ---- 2 the card ----------------------------------------------------------------------------------------------------

    private void DrawCard()
    {
        Body.Children.Add(Heading("\uE88E", "The microSD card", "Put the microSD card into its USB card reader now. It shows here the moment it is in - the reader or the card plugged in or pulled out is followed as it happens."));
        if (_lostWords is not null) Body.Children.Add(Note(_lostWords, "WarnBrush"));
        if (_tracker.FirstLookFailed)
        {
            Body.Children.Add(Note("Windows could not list the disks when this window opened, so no card can be told apart from the PC's disks: close the window and open it again.", "CritBrush", "\uEA39"));
        }
        var list = new StackPanel { Name = "CardList" };
        AutomationProperties.SetName(list, "Cards");
        if (_rows.Count == 0 && !_tracker.FirstLookFailed) list.Children.Add(Waiting());
        foreach (var r in _rows) list.Children.Add(CardTile(r));
        if (_rows.Count > 0 && !_rows.Any(r => r.CanChoose))
            list.Children.Add(new TextBlock { Text = "Waiting for a card put in now…", Margin = new Thickness(2, 4, 0, 0), Foreground = B("TextMutedBrush"), TextWrapping = TextWrapping.Wrap });
        Body.Children.Add(list);
        Buttons(("Look again", "ghost", () => { _rowsSig = ""; RefreshCards(); if (_step == 1) Draw(); }),
                ("Back", "ghost", () => { _step = 0; Draw(); }),
                (_src == SdSource.Backup ? "Next: back it up" : "Next: its first start", "primary",
                 _chosen is not null ? () => { _step = _src == SdSource.Backup ? 3 : 2; Draw(); } : null));
    }

    private UIElement Waiting()
    {
        var g = new StackPanel { HorizontalAlignment = HorizontalAlignment.Center, Margin = new Thickness(0, 18, 0, 18) };
        var ring = new Grid { Width = 74, Height = 74, HorizontalAlignment = HorizontalAlignment.Center };
        var pulse = new System.Windows.Shapes.Ellipse { Width = 74, Height = 74, Fill = B("InfoSoftBrush"), RenderTransformOrigin = new Point(0.5, 0.5) };
        var sc = new ScaleTransform(1, 1);
        pulse.RenderTransform = sc;
        var anim = new DoubleAnimation(0.7, 1.0, TimeSpan.FromSeconds(1.1)) { AutoReverse = true, RepeatBehavior = RepeatBehavior.Forever, EasingFunction = new SineEase() };
        sc.BeginAnimation(ScaleTransform.ScaleXProperty, anim);
        sc.BeginAnimation(ScaleTransform.ScaleYProperty, anim);
        ring.Children.Add(pulse);
        ring.Children.Add(new TextBlock { Text = "\uE88E", FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 28, Foreground = B("InfoBrush"),
            HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center });
        g.Children.Add(ring);
        g.Children.Add(new TextBlock { Text = "Waiting for a microSD card…", FontSize = 15, FontWeight = FontWeights.SemiBold, HorizontalAlignment = HorizontalAlignment.Center, Margin = new Thickness(0, 14, 0, 4) });
        g.Children.Add(new TextBlock { Text = "Put it into the USB card reader now. A card that is already in: take it out and put it back in.", TextWrapping = TextWrapping.Wrap,
            TextAlignment = TextAlignment.Center, MaxWidth = 420, Foreground = B("TextDimBrush") });
        return Card(g);
    }

    private UIElement CardTile(CardRow r)
    {
        bool on = r.CanChoose && _chosen is not null && DiskGuard.SameDisk(_chosen, r.Disk);
        var g = new Grid();
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        string tone = r.State == CardState.Ready ? "Info" : r.State == CardState.Refused ? "Crit" : "Warn";
        g.Children.Add(new Border { Width = 44, Height = 44, CornerRadius = new CornerRadius(12), VerticalAlignment = VerticalAlignment.Top,
            Background = on ? B("InfoBrush") : B(tone + "SoftBrush"),
            Child = new TextBlock { Text = r.State == CardState.Refused ? "\uE7BA" : "\uE88E", FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 20,
                Foreground = on ? B("BgBrush") : B(tone + "Brush"), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center } });
        var t = new StackPanel { Margin = new Thickness(14, 0, 0, 0) };
        var head = new WrapPanel();
        head.Children.Add(new TextBlock { Text = r.Title, FontWeight = FontWeights.SemiBold, FontSize = 14.5, TextWrapping = TextWrapping.Wrap });
        if (r.Disk.Bus == BusType.Usb) head.Children.Add(Badge("USB card reader", B("InfoBrush"), B("InfoSoftBrush")));
        else head.Children.Add(Badge(r.Bus, B("InfoBrush"), B("InfoSoftBrush")));
        t.Children.Add(head);
        string facts = r.Size + " · disk " + r.Disk.Number + (r.Volumes.Length > 0 ? " · " + r.Volumes : "");
        t.Children.Add(new TextBlock { Text = facts, Margin = new Thickness(0, 3, 0, 0), Foreground = B("TextDimBrush"), TextWrapping = TextWrapping.Wrap });
        t.Children.Add(new TextBlock { Text = r.Words, Margin = new Thickness(0, 5, 0, 0), FontSize = 12.5, TextWrapping = TextWrapping.Wrap,
            Foreground = r.State == CardState.Ready ? B("OkBrush") : r.State == CardState.Refused ? B("CritBrush") : B("WarnBrush") });
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        var size = new TextBlock { Text = r.Size, FontSize = 18, FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0, 0, 0),
            Foreground = r.CanChoose ? B("TextBrush") : B("TextMutedBrush") };
        Grid.SetColumn(size, 2);
        g.Children.Add(size);
        var card = Card(g, on, r.CanChoose ? () => { _chosen = r.Disk; _lostWords = null; Draw(); } : null, !r.CanChoose);
        AutomationProperties.SetName(card, r.Title + ", " + r.Size + ", " + r.Words);
        return card;
    }

    // ---- 3 the gateway's first start -----------------------------------------------------------------------------------

    private void DrawFirstStart()
    {
        Body.Children.Add(Heading("\uE713", "Its first start", "Written into zigmon-gw.txt on the card only - never sent anywhere. Everything here can be changed later on the gateway's own pages."));
        Body.Children.Add(Note("Leave the Wi-Fi empty to fill zigmon-gw.txt on the card yourself (it has every setting, with an example each).", "InfoBrush", "\uE946"));

        var pwHost = new Grid();
        pwHost.ColumnDefinitions.Add(new ColumnDefinition());
        pwHost.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        if (_wifiPw.Parent is Panel p1) p1.Children.Remove(_wifiPw);
        if (_wifiPwShown.Parent is Panel p2) p2.Children.Remove(_wifiPwShown);
        pwHost.Children.Add(_wifiPw);
        pwHost.Children.Add(_wifiPwShown);
        var eye = new Button { Style = (Style)FindResource("IconButton"), Content = new TextBlock { Text = "\uE7B3", FontFamily = (FontFamily)FindResource("IconFont") }, Margin = new Thickness(6, 0, 0, 0), ToolTip = "Show or hide the password" };
        AutomationProperties.SetName(eye, "Show the Wi-Fi password");
        eye.Click += (_, _) =>
        {
            bool show = _wifiPwShown.Visibility != Visibility.Visible;
            if (show) _wifiPwShown.Text = _wifiPw.Password; else _wifiPw.Password = _wifiPwShown.Text;
            _wifiPwShown.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
            _wifiPw.Visibility = show ? Visibility.Collapsed : Visibility.Visible;
            if (!show) _wifiPwShown.Clear();
        };
        Grid.SetColumn(eye, 1);
        pwHost.Children.Add(eye);

        string ssidHint = _ssid.Items.Count > 0 ? "Choose one Windows sees, or type its name" : "Type the network's name (this PC sees no Wi-Fi networks)";
        Body.Children.Add(Group("\uE701", "Wi-Fi",
            Row("Network", _ssid, ssidHint),
            Row("Password", pwHost, "8 to 63 characters; empty for an open network"),
            Row("Country", _country, "Its two-letter code, for the channels allowed there")));

        Body.Children.Add(Group("\uE977", "The gateway",
            Row("Name", _gwName, "As ZIGMon shows it - capitals kept, e.g. ZigmonGW-Kitchen"),
            Row("Host name", _host, "Lower case as you type; a-z, 0-9 and -, e.g. zigmon-gw-kitchen (reached as zigmon-gw-kitchen.local)")));

        Score();
        var sec = new StackPanel();
        sec.Children.Add(Row("Admin password", _adminPw));
        if (_strength.Parent is Panel ps) ps.Children.Remove(_strength);
        sec.Children.Add(_strength);
        if (_ssh.Parent is Panel p3) p3.Children.Remove(_ssh);
        _ssh.Margin = new Thickness(0, 8, 0, 2);
        sec.Children.Add(_ssh);
        Body.Children.Add(Group("\uE72E", "Security", sec));

        Buttons(("Back", "ghost", () => { _step = 1; Draw(); }), ("Next: write", "primary", _chosen is not null ? () => { _step = 3; Draw(); } : null));
    }

    private void Score()
    {
        var (s, w) = SdWizard.Strength(_adminPw.Password);
        _strength.Text = s == 0 ? "Empty: the gateway asks for one at its first visit" : "Strength: " + w;
        _strength.Foreground = B(s == 0 ? "TextMutedBrush" : s <= 1 ? "CritBrush" : s == 2 ? "WarnBrush" : "OkBrush");
    }

    // ---- 4 the write ---------------------------------------------------------------------------------------------------

    private void DrawWrite()
    {
        bool backup = _src == SdSource.Backup;
        Body.Children.Add(Heading(backup ? "\uE896" : "\uE7B8", backup ? "Back the card up" : "Write the card",
            backup ? "The whole card is read into a file you choose, in your own folders." : "Everything on the card is erased and the gateway written onto it, then read back to check."));
        if (_lostWords is not null) Body.Children.Add(Note(_lostWords, "WarnBrush"));
        if (_chosen is null)
        {
            Body.Children.Add(Note("Choose a card first.", "InfoBrush", "\uE946"));
            Buttons(("Back", "ghost", () => { _step = 1; Draw(); }));
            return;
        }
        var sum = new Grid();
        sum.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(130) });
        sum.ColumnDefinitions.Add(new ColumnDefinition());
        var rows = new List<(string, string)>
        {
            ("Image", backup ? "a backup of the card" : _src == SdSource.Zigmon && _zigmonImage is { } zi ? "ZIGMon Gateway " + zi.Version + " (signed)" : _src == SdSource.GitHub && _ghImage is { } gh ? "ZIGMon Gateway " + gh.Version + " (GitHub release, SHA-256 checked)" : _file is null ? "" : Path.GetFileName(_file) + " (trusted by you)"),
            ("Card", (_chosen.Model.Length > 0 ? _chosen.Model : "a card") + " · " + DiskGuard.SizeText(_chosen.SizeBytes) + " · " + DiskGuard.BusWords(_chosen.Bus) + " · disk " + _chosen.Number),
        };
        if (!backup)
        {
            string ssid = (_ssid.Text ?? "").Trim();
            rows.Add(("First start", ssid.Length == 0 ? "zigmon-gw.txt left for you to fill" :
                "Wi-Fi " + ssid + (_gwName.Text.Trim().Length > 0 ? " · name " + _gwName.Text.Trim() : "") + (_host.Text.Trim().Length > 0 ? " · " + _host.Text.Trim() + ".local" : "") + (_ssh.IsChecked == true ? " · SSH on" : "")));
        }
        int ri = 0;
        foreach (var (k, v) in rows)
        {
            sum.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var a = new TextBlock { Text = k, Foreground = B("TextMutedBrush"), Margin = new Thickness(0, 4, 0, 4) };
            var b = new TextBlock { Text = v, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 4, 0, 4) };
            Grid.SetRow(a, ri); Grid.SetRow(b, ri); Grid.SetColumn(b, 1);
            sum.Children.Add(a); sum.Children.Add(b);
            ri++;
        }
        Body.Children.Add(Card(sum));
        if (!backup)
        {
            Body.Children.Add(Note("Everything on this card is erased. Make sure it is the card you mean: " + DiskGuard.Describe(_chosen) + ".", "CritBrush", "\uE7BA"));
            var lbl = new TextBlock { Text = SdWizard.ConfirmLabel(_chosen.SizeBytes), Style = (Style)FindResource("Label"), Margin = new Thickness(0, 6, 0, 6), TextWrapping = TextWrapping.Wrap };
            lbl.Name = "ConfirmLabel";
            Body.Children.Add(lbl);
            if (_confirm.Parent is Panel pc) pc.Children.Remove(_confirm);
            _confirm.MaxWidth = 320;
            _confirm.HorizontalAlignment = HorizontalAlignment.Left;
            _confirm.Width = 320;
            Body.Children.Add(_confirm);
        }
        _bar = new ProgressBar { Height = 8, Margin = new Thickness(0, 18, 0, 0), Minimum = 0, Maximum = 1000, Visibility = _busy ? Visibility.Visible : Visibility.Collapsed };
        Body.Children.Add(_bar);
        _status = new TextBlock { Margin = new Thickness(0, 8, 0, 0), TextWrapping = TextWrapping.Wrap, FontSize = 12.5, Foreground = B("TextDimBrush") };
        _pace = new TextBlock { Margin = new Thickness(0, 2, 0, 0), FontSize = 11.5, Foreground = B("TextMutedBrush") };
        Body.Children.Add(_status);
        Body.Children.Add(_pace);
        Buttons(("Back", "ghost", () => { _step = backup ? 1 : 2; Draw(); }), (backup ? "Back the card up" : "Write the card", "danger", Go));
        UpdateGo();
    }

    private void UpdateGo()
    {
        if (_goButton is null) return;
        _goButton.IsEnabled = SdWizard.CanGo(_src, HaveImage, _chosen, _confirm.Text, _busy);
    }

    private void Say(string words, string tone = "TextDimBrush")
    {
        if (_status is null) return;
        _status.Text = words;
        _status.Foreground = B(tone);
    }

    private void Done(string title, string words, bool ok)
    {
        Body.Children.Clear();
        Foot.Children.Clear();
        Body.Children.Add(Heading(ok ? "\uE73E" : "\uE7BA", title, words));
        if (ok && _src != SdSource.Backup)
        {
            var steps = new StackPanel();
            foreach (var (n, w) in new[] { ("1", "Take the card out and put it into the Raspberry Pi Zero 2 W."), ("2", "Power the Pi: its first start takes a few minutes (it sets itself up and joins the Wi-Fi)."),
                                           ("3", "In ZIGMon, Settings → Devices → ESP32 gateways → Add gateway: it shows up by its name, or at its host name .local.") })
            {
                var r = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 4, 0, 4) };
                r.Children.Add(new Border { Width = 22, Height = 22, CornerRadius = new CornerRadius(11), Background = B("OkSoftBrush"), Margin = new Thickness(0, 0, 10, 0),
                    Child = new TextBlock { Text = n, FontSize = 11.5, Foreground = B("OkBrush"), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center } });
                r.Children.Add(new TextBlock { Text = w, TextWrapping = TextWrapping.Wrap, MaxWidth = 520, VerticalAlignment = VerticalAlignment.Center });
                steps.Children.Add(r);
            }
            Body.Children.Add(Card(steps));
        }
        var close = new Button { Content = "Close", Style = (Style)FindResource(ok ? "PrimaryButton" : "GhostButton"), IsDefault = true };
        close.Click += (_, _) => Close();
        DockPanel.SetDock(close, Dock.Right);
        Foot.Children.Add(close);
        var again = new Button { Content = ok ? "Another card" : "Back", Style = (Style)FindResource("GhostButton"), Margin = new Thickness(0, 0, 10, 0) };
        again.Click += (_, _) => { _step = 1; _chosen = null; _confirm.Clear(); _rowsSig = ""; RefreshCards(); Draw(); };
        DockPanel.SetDock(again, Dock.Right);
        Foot.Children.Add(again);
    }

    private Dictionary<string, string> GwValues()
    {
        var v = new Dictionary<string, string> { ["wifi_ssid"] = (_ssid.Text ?? "").Trim() };
        string pw = _wifiPwShown.Visibility == Visibility.Visible ? _wifiPwShown.Text : _wifiPw.Password;
        if (pw.Length > 0) v["wifi_password"] = pw;
        if ((_country.Text ?? "").Trim().Length > 0) v["wifi_country"] = (_country.Text ?? "").Trim().ToUpperInvariant();
        if (_gwName.Text.Trim().Length > 0) v["name"] = _gwName.Text.Trim();
        if (_host.Text.Trim('-').Length > 0) v["hostname"] = Core.Esp.GatewayConsole.HostClean(_host.Text);
        if (_adminPw.Password.Length > 0) v["admin_password"] = _adminPw.Password;
        if (_ssh.IsChecked == true) v["ssh"] = "on";
        return v;
    }

    private static string WorkDir(string sub)
    {
        var d = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "ZIGMonNotifier", sub);
        Directory.CreateDirectory(d);
        return d;
    }

    // ZIGMon's image, downloaded from GitHub into the app's own folder and its SHA-256 checked (kept for the next card)
    private async Task<string> Download(PiImageInfo info, CancellationToken ct)
    {
        string path = Path.Combine(WorkDir("images"), info.Name);
        if (File.Exists(path) && Core.SdCard.ImageSource.Sha256Of(path) == info.Sha256) return path;
        Say("Downloading " + info.Name + "…");
        if (_bar is not null) _bar.Visibility = Visibility.Visible;
        if (!Core.GitHubSource.Allowed(info.Url)) throw new SdWriteException("the image is not on GitHub: not downloaded");
        using var http = Core.GitHubSource.Client();   // (1.13.1) redirects followed only within GitHub's hosts
        using var rsp = await http.GetAsync(info.Url, HttpCompletionOption.ResponseHeadersRead, ct);
        rsp.EnsureSuccessStatusCode();
        if ((rsp.Content.Headers.ContentLength ?? 0) > Core.GitHubSource.MaxPiImage) throw new SdWriteException("the download is larger than 2 GB: not taken");
        long total = rsp.Content.Headers.ContentLength ?? info.Size ?? 0;
        string part = path + ".part";
        var watch = Stopwatch.StartNew();
        using (var src = await rsp.Content.ReadAsStreamAsync(ct))
        using (var dst = File.Create(part))
        using (var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
        {
            var buf = new byte[1 << 20];
            long done = 0;
            int n;
            while ((n = await src.ReadAsync(buf, ct)) > 0)
            {
                await dst.WriteAsync(buf.AsMemory(0, n), ct);
                sha.AppendData(buf, 0, n);
                done += n;
                if (done > Core.GitHubSource.MaxPiImage) throw new SdWriteException("the download is larger than 2 GB: not taken");
                if (total > 0 && _bar is not null) _bar.Value = 1000.0 * done / total;
                if (_pace is not null) _pace.Text = SdWizard.Pace(done, total, watch.Elapsed.TotalSeconds);
            }
            if (Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant() != info.Sha256)
            {
                dst.Close();
                File.Delete(part);
                throw new SdWriteException("the download's SHA-256 is not the one named for it: not used");
            }
        }
        File.Move(part, path, true);
        return path;
    }

    private async void Go()
    {
        if (_chosen is null || _busy) return;
        var chosen = _chosen;
        bool backup = _src == SdSource.Backup;
        var values = backup ? null : GwValues();
        if (values is not null && values["wifi_ssid"].Length > 0)
        {
            var bad = GwTxt.Check(values);
            if (bad.Count > 0) { Say(string.Join("; ", bad), "CritBrush"); return; }
        }
        string? outFile = null, aside = null;
        if (backup)
        {
            // (1.12.0, the fourth bug hunt) the helper makes a backup only inside your own folders: the dialog starts there,
            // and a place it would refuse is said before anything is touched
            string profile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            string docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
            var dlg = new Microsoft.Win32.SaveFileDialog
            {
                Filter = "Disk image (*.img)|*.img", FileName = "zigmon-gw-pi-backup.img", Title = "Back the card up into",
                InitialDirectory = SdHelperPaths.Chain(profile, docs) is not null && Directory.Exists(docs) ? docs : profile,
            };
            if (dlg.ShowDialog(this) != true) return;
            outFile = dlg.FileName;
            var why = SdHelperPaths.BackupProblem(profile, outFile, existingIsFine: true);
            if (why is not null) { Say("Not backed up: " + why + " (" + profile + ").", "CritBrush"); return; }
        }
        _busy = true;
        _lostWords = null;
        _cts = new CancellationTokenSource();
        UpdateGo();
        DrawRail();
        foreach (var b in Foot.Children.OfType<Button>()) b.IsEnabled = false;
        bool ok = false;
        string title = "", words = "";
        try
        {
            string image = "";
            if (!backup) image = NetImage is { } net ? await Download(net, _cts.Token) : _file!;
            // the card list looked at once more right before the request: the card must still be there and the same
            var now = SafeList();
            var rowsNow = _tracker.Rows(now);
            if (CardTracker.StillChosen(chosen, rowsNow) is null) throw new SdWriteException("the card is not there any more, or not the same card - nothing was written");
            var req = new SdRequest
            {
                Op = backup ? "backup" : "write", Disk = chosen.Number, Serial = chosen.Serial, Instance = chosen.InstancePath,
                Size = chosen.SizeBytes, NewDisks = _tracker.NewDisks(now).ToList(), Typed = backup ? "" : _confirm.Text, Image = image, Out = outFile ?? "",
            };
            string dir = Path.Combine(WorkDir("sd"), Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            // (1.12.0) the request on the helper's command line, never in a file another program could swap
            Say("Windows asks for administrator rights: the card is opened only by the helper, which checks it all again.");
            var psi = new ProcessStartInfo(Environment.ProcessPath!, "--sd-helper \"" + dir + "\" --sd-request " + SdHelper.Encode(req)) { UseShellExecute = true, Verb = "runas" };
            // (1.12.0, the fourth bug hunt) the helper never replaces a file: one you agreed to overwrite is moved aside just
            // before the helper starts, and put back unless the new backup is made
            if (outFile is not null && File.Exists(outFile))
            {
                aside = outFile + ".zgw-old-" + Guid.NewGuid().ToString("N")[..8];
                try { File.Move(outFile, aside); }
                catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException) { aside = null; throw new SdWriteException(ex.Message); }
            }
            Process? p;
            try { p = Process.Start(psi); }
            catch (Win32Exception) { throw new SdWriteException("administrator rights were not given"); }
            if (_bar is not null) _bar.Visibility = Visibility.Visible;
            var watch = Stopwatch.StartNew();
            string lastStep = "";
            while (p is not null && !p.HasExited)
            {
                await Task.Delay(300);
                try
                {
                    // (1.12.0) shared read and delete: the helper replaces the file meanwhile and must never be refused
                    string txt;
                    using (var f = new FileStream(Path.Combine(dir, SdHelper.ProgressFile), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var rd = new StreamReader(f)) txt = rd.ReadToEnd();
                    var pr = JsonSerializer.Deserialize<SdProgress>(txt);
                    if (pr is not null && pr.Total > 0)
                    {
                        if (pr.Step != lastStep) { lastStep = pr.Step; watch.Restart(); }
                        if (_bar is not null) _bar.Value = 1000.0 * pr.Done / pr.Total;
                        Say(char.ToUpperInvariant(pr.Step[0]) + pr.Step[1..] + ": " + (pr.Done / 1e9).ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " of "
                            + (pr.Total / 1e9).ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " GB");
                        if (_pace is not null) _pace.Text = SdWizard.Pace(pr.Done, pr.Total, watch.Elapsed.TotalSeconds);
                    }
                }
                catch (Exception x) when (x is IOException || x is JsonException) { }
            }
            var res = JsonSerializer.Deserialize<SdResult>(File.ReadAllText(Path.Combine(dir, SdHelper.ResultFile)));
            try { Directory.Delete(dir, true); } catch (IOException) { }
            if (res is null || !res.Ok) throw new SdWriteException(res?.Message ?? "the helper said nothing");
            if (backup)
            {
                if (aside is not null) { try { File.Delete(aside); } catch (Exception x) when (x is IOException || x is UnauthorizedAccessException) { } aside = null; }
                ok = true; title = "Backed up"; words = "The card is in " + outFile + ".";
            }
            else
            {
            ok = true; title = "Written and checked"; words = "The gateway is on the card and was read back.";
            if (values is not null && values["wifi_ssid"].Length > 0)
            {
                string? root = null;
                for (int i = 0; i < 60 && root is null; i++) { root = WindowsDisks.BootfsRoot(chosen.Number); if (root is null) await Task.Delay(500); }
                if (root is null) words += " Its boot partition did not show up, so zigmon-gw.txt is not filled: put your Wi-Fi into it yourself.";
                else
                {
                    File.WriteAllText(Path.Combine(root, "zigmon-gw.txt"), GwTxt.Render(values));
                    words += " Its first-start settings are on it.";
                }
            }
            else words += " Fill zigmon-gw.txt on its boot partition (an example for each setting is in it).";
            }
        }
        catch (Exception x) when (x is SdWriteException || x is IOException || x is HttpRequestException || x is UnauthorizedAccessException || x is TaskCanceledException)
        {
            ok = false;
            title = backup ? "Not backed up" : "Not written";
            words = x.Message.Length > 0 ? char.ToUpperInvariant(x.Message[0]) + x.Message[1..] + "." : "Something went wrong.";
            if (_lostWords is not null) words += " " + _lostWords;
        }
        finally
        {
            // (the fourth bug hunt) an old backup moved aside comes back when no new one was made
            if (aside is not null)
            {
                try { File.Move(aside, outFile!, overwrite: true); }   // over a half-made new one, if any
                catch (Exception x) when (x is IOException || x is UnauthorizedAccessException) { words += " The old backup is kept as " + aside + "."; }
            }
            _wifiPw.Clear();
            _wifiPwShown.Clear();
            _adminPw.Clear();
            values?.Clear();
            _busy = false;
            _rowsSig = "";
        }
        DrawRail();
        Done(title, words, ok);
    }
}
