using System;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Animation;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>The right-click menu of the tray icon: a small dark window at the cursor that closes when it loses focus.</summary>
public partial class TrayMenu : Window
{
    private readonly AppController _app;
    private Native.POINT _cursor;
    private bool _closing;

    internal TrayMenu(AppController app)
    {
        InitializeComponent();
        _app = app;
        Mark.Data = Ui.Geometry(Icons.Radar);
        VersionNote.Text = "v" + AppInfo.Version;

        SourceInitialized += (_, _) =>
        {
            Native.MakeToolWindow(this);
            Place();
        };
        Loaded += (_, _) =>
        {
            Place();
            var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
            Root.BeginAnimation(OpacityProperty, new DoubleAnimation(1, TimeSpan.FromMilliseconds(130)));
            Slide.BeginAnimation(System.Windows.Media.TranslateTransform.YProperty,
                new DoubleAnimation(0, TimeSpan.FromMilliseconds(180)) { EasingFunction = ease });
        };
        DpiChanged += (_, _) => Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(Place));
        SizeChanged += (_, _) => Place();
        Deactivated += (_, _) => SafeClose();
        PreviewKeyDown += OnKey;
        _app.StatusChanged += Refresh;
        Closed += (_, _) => _app.StatusChanged -= Refresh;
        Refresh();
    }

    internal void ShowAtCursor()
    {
        _cursor = Native.CursorPosition();
        Show();
        Activate();
        Native.SetForegroundWindow(new System.Windows.Interop.WindowInteropHelper(this).Handle);
    }

    /// <summary>The card's corner at the cursor, opening up and to the left, kept inside the cursor's monitor.</summary>
    private void Place()
    {
        double w = ActualWidth, h = ActualHeight;
        if (w <= 0 || h <= 0)
        {
            if (Content is not FrameworkElement c) return;
            c.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            w = c.DesiredSize.Width;
            h = c.DesiredSize.Height;
        }
        var (work, scale) = Native.WorkAreaAt(_cursor);
        // (1.4.7) the overview gives way on a short screen: it scrolls, the rest of the menu stays whole
        if (OverviewSection.Visibility == Visibility.Visible && scale > 0)
        {
            double room = (work.Bottom - work.Top) / scale - (h - OverviewScroll.ActualHeight) - 8;
            double most = Math.Max(150, room);
            if (Math.Abs(OverviewScroll.MaxHeight - most) > 1) OverviewScroll.MaxHeight = most;
        }
        int wpx = (int)Math.Ceiling(w * scale), hpx = (int)Math.Ceiling(h * scale);
        int m = (int)Math.Round(Root.Margin.Left * scale); // the see-through edge round the card

        int x = _cursor.X - wpx + m;
        if (x < work.Left - m) x = _cursor.X - m;
        int y = _cursor.Y - hpx + m;
        if (y < work.Top - m) y = _cursor.Y - m;
        x = Math.Clamp(x, work.Left - m, Math.Max(work.Left - m, work.Right - wpx + m));
        y = Math.Clamp(y, work.Top - m, Math.Max(work.Top - m, work.Bottom - hpx + m));
        Native.MoveWindow(this, x, y);
    }

    private void Refresh()
    {
        var s = _app.Status;
        string house = _app.Settings.House ?? "";
        HouseText.Text = house.Length > 0 ? house : _app.Address?.Host ?? "Not connected yet";

        StatusDot.Fill = _app.Dot switch
        {
            Core.StatusDot.Green => Ui.Brush(Palette.Ok),
            Core.StatusDot.Red => Ui.Brush(Palette.Crit),
            Core.StatusDot.Amber => Ui.Brush(Palette.Warn),
            _ => Ui.Brush(Palette.TextDim),
        };
        StatusText.Text = _app.ShortStatus;
        bool problem = s.State is ConnectionState.Retrying or ConnectionState.NeedsAttention;
        ProblemText.Text = problem ? s.Message + (s.RetryIn is { } r ? " (again in " + (int)Math.Ceiling(r.TotalSeconds) + " s)" : "") : "";
        ProblemText.Visibility = problem ? Visibility.Visible : Visibility.Collapsed;

        int watched = _app.Settings.Watched.Count;
        SensorsNote.Text = _app.Sensors.Count > 0 ? watched + " of " + _app.Sensors.Count : watched > 0 ? watched + " watched" : "";
        SensorsRow.IsEnabled = _app.Settings.HasConnection;
        // (1.4.4) the rows TrayMenuModel lists: Connection… only until set up and connected, the update row only with one
        var rows = TrayMenuModel.Rows(_app.Settings.HasConnection, s.State == ConnectionState.Connected, _app.Update,
            remoteOffered: _app.Remote.Offered, audioOffered: _app.Audio.Offered);
        ConnectionRow.Visibility = rows.Contains(TrayMenuRow.Connection) ? Visibility.Visible : Visibility.Collapsed;

        var sms = _app.Sms;
        // (1.4.1) always there once connected; dimmed, saying why, when ZIGMon does not allow them
        SmsSection.Visibility = rows.Contains(TrayMenuRow.Compose) ? Visibility.Visible : Visibility.Collapsed;
        string? sendWhy = sms.LockedReason(send: true), readWhy = sms.LockedReason(send: false);
        ComposeRow.Opacity = sendWhy is null ? 1 : 0.55;
        ComposeRow.ToolTip = sendWhy ?? "A new SMS through ZIGMon, to your contacts or any number";
        MessagesRow.Opacity = readWhy is null ? 1 : 0.55;
        int unread = _app.UnreadSms;
        UnreadText.Text = unread > 99 ? "99+" : unread.ToString(System.Globalization.CultureInfo.InvariantCulture);
        UnreadBadge.Visibility = unread > 0 ? Visibility.Visible : Visibility.Collapsed;
        MessagesRow.ToolTip = readWhy ?? (unread > 0 ? unread + (unread == 1 ? " new SMS" : " new SMS") : "SMS in and out, by person");
        // (1.4.2) the contacts: dimmed with the reason when not shared; "read-only" without "Contacts: edit"
        string? seeWhy = sms.ContactsLockedReason(edit: false);
        ContactsRow.Opacity = seeWhy is null ? 1 : 0.55;
        ContactsNote.Text = seeWhy is null && !sms.ContactsEdit ? "read-only" : "";
        ContactsRow.ToolTip = seeWhy ?? (sms.ContactsEdit ? "ZIGMon's contacts: find, add, change, import and export"
            : "ZIGMon's contacts, read-only. " + sms.ContactsLockedReason(edit: true));

        // (1.6.0) every window of the app, beside the menu
        WindowsRow.Visibility = rows.Contains(TrayMenuRow.Windows) ? Visibility.Visible : Visibility.Collapsed;
        int open = TopicNames.All.Count(_app.IsTopicOpen);
        WindowsNote.Text = open > 0 ? open + " open" : "";

        // (1.4.4) the TV remote: dimmed, saying why, when ZIGMon does not allow it
        RemoteRow.Visibility = rows.Contains(TrayMenuRow.Remote) ? Visibility.Visible : Visibility.Collapsed;
        string? remoteWhy = _app.Remote.LockedReason();
        RemoteRow.Opacity = remoteWhy is null ? 1 : 0.55;
        RemoteNote.Text = _app.Settings.Remote.Hotkey ? RemoteHotkeys.For(_app.Settings.Remote.HotkeyId).Label : "";
        RemoteRow.ToolTip = remoteWhy ?? (_app.Remote.Text ? "Control the TVs and type on them from this computer"
            : "Control the TVs from this computer");

        // (ZIGMon 5.90) the gateways' audio: dimmed, saying why, when ZIGMon does not allow it
        AudioRow.Visibility = rows.Contains(TrayMenuRow.Audio) ? Visibility.Visible : Visibility.Collapsed;
        string? audioWhy = _app.Audio.LockedReason();
        AudioRow.Opacity = audioWhy is null ? 1 : 0.55;
        AudioRow.ToolTip = audioWhy ?? (_app.ListeningTo is not null ? "Listening live - open to stop" : "The siren, stop the sound, a sound, listen live");

        // (1.12.1) the hardware tools: each dimmed, saying which switch on the key in ZIGMon allows it
        foreach (var (row, tool, does) in new[] { (SdRow, "sd", "Write the Raspberry Pi gateway onto a microSD card in a USB card reader"),
                                                  (FlashRow, "flash", "Flash ZIGMon's gateway firmware into an ESP over USB - a backup first, SLZB-OS back, an image of your own"),
                                                  (UsbSetupRow, "usb", "Talk to a gateway over its USB console: its Wi-Fi, names, password, pairing with ZIGMon, an update") })
        {
            string? why = _app.HardwareLockedReason(tool);
            row.Opacity = why is null ? 1 : 0.55;
            row.ToolTip = why ?? does;
        }

        bool paused = _app.IsPaused;
        PauseWords.Text = paused ? "Alerts paused" : "Pause alerts";
        PauseNote.Text = paused ? _app.PauseText : "";
        PauseGlyph.Foreground = paused ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.TextDim);
        ResumeRow.Visibility = paused ? Visibility.Visible : Visibility.Collapsed;

        OpenRow.IsEnabled = _app.Address is not null;
        RefreshOverview(s.State == ConnectionState.Connected);
        RefreshUpdate(rows.Contains(TrayMenuRow.Update));
        RefreshCheck(rows.Contains(TrayMenuRow.CheckUpdates));
    }

    // ---- (1.4.7) the overview: the power now, the low batteries, what is offline, the standing alerts ------

    private string _overviewDrawn = "";

    /// <summary>Drawn from the overview the app holds - never waiting for the network; redrawn only when it changed.</summary>
    private void RefreshOverview(bool connected)
    {
        var v = TrayOverviewModel.View(_app.Overview, connected, DateTimeOffset.UtcNow);
        OverviewSection.Visibility = v.Visible ? Visibility.Visible : Visibility.Collapsed;
        if (!v.Visible) { OverviewHost.Children.Clear(); _overviewDrawn = ""; return; }
        OverviewUpdated.Text = v.Updated;
        string sig = OverviewSignature(v);
        if (sig == _overviewDrawn) return;
        _overviewDrawn = sig;
        OverviewHost.Children.Clear();
        // every row opens its window of the app - House power, Batteries, Offline devices, Alerts - never the browser;
        // clicked again while that window is in front, it closes (as a Stream Deck key does)
        foreach (var g in v.Groups)
        {
            OverviewHost.Children.Add(OverviewViews.Header(g, g.Id == "power" ? v.Spark : null, () => OpenWindow(g.Topic, null)));
            foreach (var line in g.Lines)
                OverviewHost.Children.Add(OverviewViews.Line(line, () => OpenWindow(line.Topic.Length > 0 ? line.Topic : g.Topic,
                    line.Focus ?? (g.Id == "alerts" ? null : line.Text))));
            if (g.More > 0)
                OverviewHost.Children.Add(OverviewViews.More(g.More, () => OpenWindow(g.Topic, null)));
        }
    }

    private static string OverviewSignature(OverviewView v) =>
        string.Join("|", v.Groups.Select(g => g.Id + ":" + g.Figure + ":" + g.Tone + ":" + g.More + ":" + g.Empty + ":"
            + string.Join(";", g.Lines.Select(l => l.Text + "/" + l.Note + "/" + l.Tone + "/" + l.Link))))
        + "|" + string.Join(",", v.Spark.Select(x => x.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture)));

    /// <summary>When the menu opened: a window in front then (deactivated by the click on the tray icon) closes on its row.</summary>
    private readonly DateTimeOffset _openedAt = DateTimeOffset.UtcNow;

    private void OpenWindow(string topic, string? focus) => Then(() => _app.ToggleFromTray(topic, focus, _openedAt));

    /// <summary>(1.4.5) "Check for updates", with how the last check went at its right end; (1.4.6) as before 1.4.4:
    /// a turning glyph while ZIGMon is asked, then a coloured dot and the result in words under the row.</summary>
    private void RefreshCheck(bool shown)
    {
        CheckRow.Visibility = shown ? Visibility.Visible : Visibility.Collapsed;
        if (!shown) { Spin(false); return; }
        var row = TrayMenuModel.CheckRow(_app.Update, _app.CanCheckForUpdates);
        CheckNote.Text = row.Note;
        CheckRow.IsEnabled = row.Clickable || row.Spinning;
        CheckRow.IsHitTestVisible = row.Clickable;
        string? tone = row.Tone switch
        {
            CheckTone.Ok => Palette.Ok,
            CheckTone.Info => Palette.Info,
            CheckTone.Crit => Palette.Crit,
            _ => null,
        };
        CheckDot.Visibility = tone is null ? Visibility.Collapsed : Visibility.Visible;
        if (tone is not null) CheckDot.Fill = Ui.Brush(tone);
        CheckGlyph.Foreground = tone is null ? Ui.Brush(Palette.TextDim) : Ui.Brush(tone);
        CheckDetail.Text = row.Detail;
        CheckDetail.Visibility = row.Detail.Length > 0 && _checkedHere ? Visibility.Visible : Visibility.Collapsed;
        Spin(row.Spinning);
    }

    private bool _spinning, _checkedHere;

    private void Spin(bool on)
    {
        if (on == _spinning) return;
        _spinning = on;
        CheckTurn.BeginAnimation(System.Windows.Media.RotateTransform.AngleProperty, on
            ? new DoubleAnimation(0, 360, TimeSpan.FromMilliseconds(900)) { RepeatBehavior = RepeatBehavior.Forever }
            : null);
    }

    /// <summary>(1.4.4) An update waiting ("Update to 1.4.5 ready - Install") or being installed; the switch and the check are in Settings.</summary>
    private void RefreshUpdate(bool shown)
    {
        var row = TrayMenuModel.UpdateRow(_app.Update);
        UpdateSection.Visibility = shown && row is not null ? Visibility.Visible : Visibility.Collapsed;
        if (row is null) return;
        UpdateRowText.Text = row.Text;
        UpdateAction.Text = row.Action;
        UpdateRow.IsHitTestVisible = row.Clickable;
        UpdateRow.Focusable = row.Clickable;
        UpdateRow.ToolTip = row.Clickable ? "Checked against ZIGMon's release key before it is installed" : null;
    }

    private void OnKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            SafeClose();
            e.Handled = true;
        }
        else if ((e.Key == Key.Down || e.Key == Key.Up) && Keyboard.FocusedElement is not System.Windows.Controls.Primitives.ButtonBase)
        {
            (SensorsRow.IsEnabled ? SensorsRow : ConnectionRow.IsVisible ? ConnectionRow : SettingsRow).Focus();
            e.Handled = true;
        }
    }

    private void SafeClose()
    {
        if (_closing) return;
        _closing = true;
        Dispatcher.BeginInvoke(new Action(Close));
    }

    /// <summary>Close the menu, then do the thing (so a window that opens gets the focus).</summary>
    private void Then(Action a)
    {
        SafeClose();
        Dispatcher.BeginInvoke(DispatcherPriority.Background, a);
    }

    private void OnSensors(object sender, RoutedEventArgs e) => Then(_app.ShowSensors);
    private void OnConnection(object sender, RoutedEventArgs e) => Then(_app.ShowConnection);
    // (1.4.3) the same path as a tray click set to them: locked, the notice says what to switch on in ZIGMon
    private void OnCompose(object sender, RoutedEventArgs e) => Then(() => _app.RunTrayAction(TrayAction.Compose));
    private void OnMessages(object sender, RoutedEventArgs e) => Then(() => _app.RunTrayAction(TrayAction.Messages));
    private void OnContacts(object sender, RoutedEventArgs e) => Then(() => _app.RunTrayAction(TrayAction.Contacts));
    private void OnRemote(object sender, RoutedEventArgs e) => Then(() => _app.RunTrayAction(TrayAction.Remote));

    // ---- (ZIGMon 5.90) Audio ›: a menu beside the row - the siren, stop, each sound (on every output), listening live
    private async void OnAudioRow(object sender, RoutedEventArgs e)
    {
        if (_app.Audio.LockedReason() is { } why) { Then(() => NoticeWindow.ShowInfo("Audio", "Not allowed", why)); return; }
        var list = await _app.RefreshAudioAsync();
        var menu = new System.Windows.Controls.ContextMenu { PlacementTarget = AudioRow, Placement = System.Windows.Controls.Primitives.PlacementMode.Right };
        System.Windows.Controls.MenuItem Item(string header, Action go, bool enabled = true)
        {
            var mi = new System.Windows.Controls.MenuItem { Header = header, IsEnabled = enabled };
            mi.Click += (_, _) => Then(go);
            return mi;
        }
        if (_app.Audio.Siren)
            menu.Items.Add(_app.SirenOn ? Item("Stop the siren", () => _app.Siren(false)) : Item("Sound the siren (every output)", () => _app.Siren(true)));
        if (_app.Audio.Play || _app.Audio.Siren) menu.Items.Add(Item("Stop the sound", _app.StopSound));
        if (_app.Audio.Play && list is not null && list.Sounds.Count > 0)
        {
            var play = new System.Windows.Controls.MenuItem { Header = "Play on every output" };
            foreach (var s in list.Sounds) play.Items.Add(Item(s.Name, () => _app.PlaySound(s.Id, s.Name)));
            menu.Items.Add(play);
        }
        if (_app.Audio.Listen && list is not null)
        {
            if (_app.ListeningTo is not null) menu.Items.Add(Item("Stop listening", () => _app.StopListening()));
            var hear = new System.Windows.Controls.MenuItem { Header = "Listen live" };
            foreach (var g in list.Gateways) hear.Items.Add(Item(g.Name, () => _app.ListenLive(g.Id), g.Online));
            menu.Items.Add(hear);
        }
        if (menu.Items.Count == 0) menu.Items.Add(Item("Nothing ZIGMon allows here", () => { }, false));
        menu.IsOpen = true;
    }

    // ---- (1.6.0) Windows ›: every window, in a panel beside the menu; a click opens it (or closes it, when it was in front)

    private void OnWindowsRow(object sender, RoutedEventArgs e)
    {
        if (WindowsPopup.IsOpen) { WindowsPopup.IsOpen = false; return; }
        FillWindows();
        WindowsPopup.IsOpen = true;
        WindowsRow.Background = (System.Windows.Media.Brush)FindResource("HoverBrush");
        if (WindowsList.Children.OfType<Button>().FirstOrDefault(b => b.IsEnabled) is { } first) first.Focus();
    }

    private void OnWindowsClosed(object? sender, EventArgs e) => WindowsRow.ClearValue(BackgroundProperty);

    // (1.13.0) the hardware tools' panel, as Windows'
    private void OnDevicesRow(object sender, RoutedEventArgs e) => DevicesPopup.IsOpen = !DevicesPopup.IsOpen;
    private void OnDevicesClosed(object? sender, EventArgs e) => DevicesRow.ClearValue(BackgroundProperty);

    private void FillWindows()
    {
        WindowsList.Children.Clear();
        string? why = null;
        foreach (var w in TrayWindows.List(_app.Topics, _app.Controls))
        {
            bool open = _app.IsTopicOpen(w.Topic);
            var grid = new Grid();
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var icon = new System.Windows.Shapes.Path
            {
                Style = (Style)FindResource("StrokeIcon"), Data = Ui.Geometry(TopicIcons.For(w.Topic)), Stroke = Ui.Brush(TopicIcons.Accent(w.Topic)),
            };
            var tile = new Border
            {
                Width = 26, Height = 26, CornerRadius = new CornerRadius(8), Margin = new Thickness(0, 0, 11, 0), BorderThickness = new Thickness(1),
                Background = Ui.Brush(TopicIcons.Accent(w.Topic), 0x1F), BorderBrush = Ui.Brush(TopicIcons.Accent(w.Topic), 0x4D),
                Child = new Viewbox { Width = 15, Height = 15, Child = icon },
            };
            grid.Children.Add(tile);
            var words = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            words.Children.Add(new TextBlock { Text = w.Title, FontSize = 13 });
            if (w.Hint.Length > 0)
                words.Children.Add(new TextBlock { Text = w.Hint, FontSize = 11, Foreground = (System.Windows.Media.Brush)FindResource("TextMutedBrush") });
            Grid.SetColumn(words, 1);
            grid.Children.Add(words);
            if (open)
            {
                var dot = new System.Windows.Shapes.Ellipse
                {
                    Width = 7, Height = 7, Fill = (System.Windows.Media.Brush)FindResource("InfoBrush"), VerticalAlignment = VerticalAlignment.Center,
                    Margin = new Thickness(10, 0, 2, 0), ToolTip = "Open now - a click closes it when it is in front",
                };
                Grid.SetColumn(dot, 2);
                grid.Children.Add(dot);
            }
            var b = new Button { Style = (Style)FindResource("MenuRow"), Content = grid, Padding = new Thickness(8, 6, 10, 6), Tag = w.Topic };
            System.Windows.Automation.AutomationProperties.SetName(b, w.Title);
            if (w.Locked is { } l) { b.Opacity = 0.5; b.ToolTip = l; why ??= l; }
            b.Click += (_, _) => { WindowsPopup.IsOpen = false; OpenWindow(w.Topic, null); };
            WindowsList.Children.Add(b);
        }
        WindowsWhy.Text = why ?? "";
        WindowsWhy.Visibility = why is null ? Visibility.Collapsed : Visibility.Visible;
    }
    private void OnTest(object sender, RoutedEventArgs e) => Then(_app.TestAlert);
    private void OnSdCard(object sender, RoutedEventArgs e) => Then(() => _app.ShowSdCard());   // (Pi)
    private void OnEspFlash(object sender, RoutedEventArgs e) => Then(() => _app.ShowEspFlash());   // (1.12.1)
    private void OnEspSetup(object sender, RoutedEventArgs e) => Then(() => _app.ShowEspSetup());
    private void OnOpen(object sender, RoutedEventArgs e) => Then(_app.OpenDashboard);
    private void OnExit(object sender, RoutedEventArgs e) => Then(_app.RequestExit);

    private void OnPauseRow(object sender, RoutedEventArgs e)
    {
        bool open = PausePanel.Visibility != Visibility.Visible;
        PausePanel.Visibility = open ? Visibility.Visible : Visibility.Collapsed;
        ChevronTurn.BeginAnimation(System.Windows.Media.RotateTransform.AngleProperty,
            new DoubleAnimation(open ? 180 : 0, TimeSpan.FromMilliseconds(150)));
    }

    private void OnPause15(object sender, RoutedEventArgs e) => Then(() => _app.Pause(TimeSpan.FromMinutes(15)));
    private void OnPause60(object sender, RoutedEventArgs e) => Then(() => _app.Pause(TimeSpan.FromHours(1)));
    private void OnPauseForever(object sender, RoutedEventArgs e) => Then(() => _app.Pause(null));
    private void OnResume(object sender, RoutedEventArgs e) => Then(_app.Resume);

    private void OnSettings(object sender, RoutedEventArgs e) => Then(() => _app.ShowSettings());

    /// <summary>(1.4.5) Ask ZIGMon now; with automatic updates on what it finds installs, else it becomes the Install row.
    /// (1.4.6) Stays open: the row shows the check turning, then how it went.</summary>
    private void OnCheckUpdates(object sender, RoutedEventArgs e)
    {
        // (1.4.6) the menu stays open, as before 1.4.4: the glyph turns, then the result shows on the row
        if (!_app.CanCheckForUpdates) return;
        _checkedHere = true;
        _app.CheckForUpdatesNow();
        Refresh();
    }

    /// <summary>(1.4.4) Only shown with an update waiting: install it (signed by ZIGMon, checked first).</summary>
    private void OnUpdateRow(object sender, RoutedEventArgs e)
    {
        if (_app.Update.State == UpdateState.Available) Then(_app.InstallUpdateNow);
    }
}
