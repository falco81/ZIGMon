using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.3) The one place for the app's settings. (1.4.4) The only one: the tray menu keeps the quick
/// actions (pause among them) and no switch, and the Alert settings window is the Alerts section here
/// (sound, pop-up window, SMS pop-ups). Saved at once. The list on the left goes to a section and marks
/// the one at the top while the page scrolls; <see cref="ShowSection"/> opens one (alert settings → Alerts).
/// </summary>
public partial class SettingsWindow : Window
{
    private readonly AppController _app;
    private readonly Dictionary<TrayGesture, (ComboBox Box, TextBlock Note)> _rows = new();
    private readonly Dictionary<string, RadioButton> _soundRows = new();
    private readonly List<(string Id, FrameworkElement Target, RadioButton Nav)> _sections = new();
    private bool _filling;
    private bool _testing;
    /// <summary>A section the list was clicked to (or opened at): marked until the page is scrolled by hand.</summary>
    private string? _navTarget;

    internal SettingsWindow(AppController app)
    {
        InitializeComponent();
        Menus.ForWindow(this);    // (1.8.0) right-click anywhere: Close (fields keep their own)
        Ui.ApplyIcon(this);
        _app = app;
        WindowPlacer.Attach(this, WindowPlacement.Settings, app); // where it was, on which monitor
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);
        _app.StatusChanged += Fill;
        Closed += (_, _) =>
        {
            if (_testing) Sounds.Stop();
            _app.StatusChanged -= Fill;
        };
        VersionText.Text = AppInfo.Name + " " + AppInfo.Version;
        BindSections();
        BuildGestures();
        BuildAlerts();
        BuildRemote();
        Fill();
    }

    private NotifierSettings S => _app.Settings;

    // ---- the section list ----------------------------------------------------------------------

    private void BindSections()
    {
        var targets = new Dictionary<string, FrameworkElement>
        {
            [SettingsSections.Tray] = TraySection, [SettingsSections.Alerts] = AlertsSection, [SettingsSections.Sound] = SoundSection,
            [SettingsSections.Popups] = PopupsSection, [SettingsSections.Sms] = SmsSection, [SettingsSections.Remote] = RemoteSection,
            [SettingsSections.Start] = StartSection,
            [SettingsSections.Connection] = ConnectionSection, [SettingsSections.Windows] = WindowsSection,
        };
        var navs = Nav.Children.OfType<RadioButton>().ToDictionary(r => (string)r.Tag);
        foreach (var s in SettingsSections.All) _sections.Add((s.Id, targets[s.Id], navs[s.Id]));
    }

    /// <summary>Scrolls to a section (one of <see cref="SettingsSections"/>), once the page is laid out.</summary>
    internal void ShowSection(string id)
    {
        if (!SettingsSections.IsKnown(id)) return;
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(() => ScrollTo(id)));
    }

    private void ScrollTo(string id)
    {
        var s = _sections.FirstOrDefault(x => x.Id == id);
        if (s.Target is null) return;
        _navTarget = id;
        s.Nav.IsChecked = true;
        double top = s.Target.TransformToAncestor(Page).Transform(new Point(0, 0)).Y + Page.Margin.Top;
        Scroller.ScrollToVerticalOffset(Math.Max(0, top - 14));
    }

    private void OnNav(object sender, RoutedEventArgs e)
    {
        if (sender is RadioButton { Tag: string id }) ScrollTo(id);
    }

    private void OnScrolled(object sender, ScrollChangedEventArgs e)
    {
        if (_sections.Count == 0 || !IsLoaded) return;
        if (_navTarget is not null)
        {
            // the scroll the list asked for: its section stays marked (the last ones cannot reach the top)
            if (e.VerticalChange != 0 || e.ExtentHeightChange != 0 || e.ViewportHeightChange != 0) _navTarget = null;
            return;
        }
        var tops = _sections.Select(s => s.Target.TransformToAncestor(Page).Transform(new Point(0, 0)).Y + Page.Margin.Top).ToList();
        int at = SettingsSections.Current(tops, Scroller.VerticalOffset, Scroller.ViewportHeight, Scroller.ExtentHeight);
        if (at >= 0) _sections[at].Nav.IsChecked = true;
    }

    // ---- the tray icon -----------------------------------------------------------------------

    private void BuildGestures()
    {
        foreach (var g in TrayActions.Gestures)
        {
            var grid = new Grid { Margin = new Thickness(0, 0, 0, 8) };
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(130) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

            var name = new TextBlock { Text = TrayActions.GestureLabel(g), Style = (Style)FindResource("GestureName") };
            grid.Children.Add(name);

            var box = new ComboBox
            {
                Style = (Style)FindResource("Drop"),
                ItemsSource = TrayActions.All.Select(i => new ComboBoxItem { Content = i.Label, Tag = i.Action }).ToList(),
                ToolTip = "What " + TrayActions.GestureLabel(g).ToLowerInvariant() + " on the tray icon does",
            };
            System.Windows.Automation.AutomationProperties.SetName(box, TrayActions.GestureLabel(g));
            box.SelectionChanged += (_, _) =>
            {
                if (_filling || box.SelectedItem is not ComboBoxItem { Tag: TrayAction a }) return;
                _app.SetTrayAction(g, a);
            };
            Grid.SetColumn(box, 1);
            grid.Children.Add(box);

            var note = new TextBlock { Style = (Style)FindResource("Hint"), Margin = new Thickness(2, 4, 0, 0), Visibility = Visibility.Collapsed };
            Grid.SetColumn(note, 1);
            Grid.SetRow(note, 1);
            grid.Children.Add(note);

            _rows[g] = (box, note);
            GestureRows.Children.Add(grid);
        }
    }

    private void FillGestures()
    {
        bool connected = _app.Status.State == ConnectionState.Connected;
        foreach (var (g, (box, note)) in _rows)
        {
            var a = S.TrayClicks.Get(g);
            box.SelectedItem = ((IEnumerable<ComboBoxItem>)box.ItemsSource).FirstOrDefault(i => (TrayAction)i.Tag == a);
            // a choice ZIGMon does not allow now still can be chosen: the click then says what to switch on
            var gate = TrayActionGate.Decide(a, S.HasConnection, connected, _app.Address is not null, _app.Sms, _app.Remote);
            string text = gate.Kind switch
            {
                TrayGateKind.Locked => "Locked now – the click shows why. " + gate.Why,
                TrayGateKind.Connect => "Opens Connection until the app is connected to ZIGMon.",
                _ => "",
            };
            note.Text = text;
            note.Foreground = gate.Kind == TrayGateKind.Locked ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.TextMuted);
            note.Visibility = text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        }
        DefaultsButton.IsEnabled = !S.TrayClicks.IsDefault;

        var delay = TrayActions.DoubleClickDelay(System.Windows.Forms.SystemInformation.DoubleClickTime);
        bool waits = S.TrayClicks.Get(TrayGesture.DoubleClick) != TrayAction.Nothing
            && TrayActions.Gestures.Where(TrayActions.IsLeft).Any(g => S.TrayClicks.Get(g) != TrayAction.Nothing);
        DelayNote.Text = waits
            ? "A click waits " + ((int)delay.TotalMilliseconds).ToString(CultureInfo.InvariantCulture)
              + " ms (Windows' double-click time) before it acts, so a double-click does not also do the click's action."
            : "";
        DelayNote.Visibility = waits ? Visibility.Visible : Visibility.Collapsed;
    }

    private void OnTrayDefaults(object sender, RoutedEventArgs e)
    {
        foreach (var g in TrayActions.Gestures) _app.SetTrayAction(g, TrayActions.Default(g));
        Fill();
    }

    // ---- alerts: (1.4.4) what the Alert settings window had ------------------------------------

    private void BuildAlerts()
    {
        foreach (var a in AlarmSounds.All)
        {
            var row = new RadioButton { GroupName = "sound", Style = (Style)FindResource("ChoiceRow"), Tag = a.Id };
            var grid = new Grid();
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var words = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            words.Children.Add(new TextBlock { Text = a.Name, FontWeight = FontWeights.SemiBold });
            words.Children.Add(new TextBlock { Text = a.Note, Style = (Style)FindResource("Hint") });
            grid.Children.Add(words);
            var play = new Button { Style = (Style)FindResource("IconButton"), ToolTip = "Play " + a.Name, Tag = a.Id };
            play.Content = new TextBlock { Style = (Style)FindResource("Glyph"), FontSize = 12, Text = "" };
            play.Click += (_, e) =>
            {
                Sounds.Play(a.Id, null, S.Volume, AlertChoices.Once);
                e.Handled = true;
            };
            Grid.SetColumn(play, 1);
            grid.Children.Add(play);
            row.Content = grid;
            row.Click += (_, _) => Choose(a.Id);
            _soundRows[a.Id] = row;
            SoundList.Children.Add(row);
        }

        foreach (int s in AlertChoices.SoundLengths)
        {
            var pill = new RadioButton { GroupName = "length", Style = (Style)FindResource("Choice"), Content = AlertChoices.SoundLengthText(s), Tag = s };
            pill.Click += (_, _) => { S.SoundSeconds = s; _app.Save(); };
            LengthChoices.Children.Add(pill);
        }
        foreach (int s in AlertChoices.CloseAfter)
        {
            var pill = new RadioButton { GroupName = "close", Style = (Style)FindResource("Choice"), Content = AlertChoices.CloseAfterText(s), Tag = s };
            pill.Click += (_, _) => { S.AutoCloseSeconds = s; _app.Save(); FillSms(); };
            CloseChoices.Children.Add(pill);
        }
        BuildMonitors();

        // (1.4.0) the SMS sound: the gentle ones only, once
        foreach (var id in new[] { "chime", "doorbell", "bell", "beeps" })
        {
            var a = AlarmSounds.Find(id);
            var pill = new RadioButton { GroupName = "smssound", Style = (Style)FindResource("Choice"), Content = a.Name, Tag = a.Id, ToolTip = a.Note };
            pill.Click += (_, _) =>
            {
                S.SmsSoundId = a.Id;
                _app.Save();
                Sounds.Play(a.Id, null, S.Volume, AlertChoices.Once);
            };
            SmsSoundChoices.Children.Add(pill);
        }

        // (1.8.1) how an SMS marks what to copy: A link (the default), B chip, C highlighter + chips, D big code
        foreach (var (id, name, note) in SmsHighlight.All)
        {
            var pill = new RadioButton { GroupName = "smshighlight", Style = (Style)FindResource("Choice"), Content = name, Tag = id, ToolTip = note };
            pill.Click += (_, _) =>
            {
                S.SmsHighlight = id;
                _app.Save();
                FillSmsHighlight();
            };
            SmsHighlightChoices.Children.Add(pill);
        }
    }

    /// <summary>(1.8.1) The chosen way, its words, and a made-up message drawn that way (clicks in it copy, as in the card).</summary>
    private void FillSmsHighlight()
    {
        string id = SmsHighlight.Clean(S.SmsHighlight);
        foreach (RadioButton p in SmsHighlightChoices.Children) p.IsChecked = (string)p.Tag == id;
        SmsHighlightNote.Text = SmsHighlight.All.First(x => x.Id == id).Note;
        const string sample = "Your login code is 482 913. Questions: +420 800 123 456 or help@bank.example.";
        SmsHighlightPreview.Child = SmsTextView.Build(sample, id, Palette.Water, 13.5, 19, Ui.Brush(Palette.Text), extras: true,
            null, out var under);
        SmsHighlightUnder.Content = under;
    }

    private void BuildMonitors()
    {
        _filling = true;
        var monitors = MonitorChoice.Ordered(Native.Monitors());
        var items = new List<ComboBoxItem>
        {
            new() { Content = "The primary monitor", Tag = AlertChoices.MonitorPrimary },
            new() { Content = "The monitor with the mouse pointer", Tag = AlertChoices.MonitorCursor },
        };
        foreach (var m in monitors) items.Add(new ComboBoxItem { Content = MonitorChoice.Describe(m, monitors), Tag = m.Device });
        // a monitor chosen earlier that is not connected now stays chosen (alerts use the primary meanwhile)
        if (S.Monitor is { } dev && dev is not (AlertChoices.MonitorPrimary or AlertChoices.MonitorCursor)
            && monitors.All(m => !string.Equals(m.Device, dev, StringComparison.OrdinalIgnoreCase)))
            items.Add(new ComboBoxItem { Content = dev + " (not connected now)", Tag = dev });
        MonitorBox.ItemsSource = items;
        string want = S.Monitor ?? AlertChoices.MonitorPrimary;
        MonitorBox.SelectedItem = items.FirstOrDefault(i => string.Equals((string)i.Tag, want, StringComparison.OrdinalIgnoreCase)) ?? items[0];
        MonitorNote.Text = monitors.Count > 1
            ? monitors.Count + " monitors connected. When the chosen one is unplugged, alerts show on the primary one."
            : "One monitor connected. With more, choose here which one alerts show on.";
        _filling = false;
    }

    // ---- showing what is set -----------------------------------------------------------------

    private void Fill()
    {
        _filling = true;
        try
        {
            FillGestures();
            FillAlerts();

            StartOn.IsChecked = Autostart.IsEnabled;
            FillUpdates();
            FillConnection();

            int kept = S.Windows.Count;
            PlacesText.Text = kept == 0 ? "No window positions are kept yet."
                : kept == 1 ? "1 window remembers where it was." : kept + " windows remember where they were.";
            ResetPlacesButton.IsEnabled = kept > 0;
            // the Stream Deck link: registered (for which exe) or why not, and what the last key press asked
            var link = _app.DeckLink;
            DeckLinkText.Text = DeckLinkStatus.Registration(link.Wanted, link.Exe);
            DeckLastText.Text = DeckLinkStatus.Last(link.Last, DateTimeOffset.UtcNow);
            DeckLastText.Foreground = Ui.Brush(link.Last is { Ok: false } ? Palette.Warn : Palette.TextMuted);
        }
        finally
        {
            _filling = false;
        }
        FillSms();
        FillRemote();
    }

    // ---- (1.4.4) the TV remote ----------------------------------------------------------------

    private void BuildRemote()
    {
        HotkeyBox.ItemsSource = RemoteHotkeys.All.Select(h => new ComboBoxItem { Content = h.Label, Tag = h.Id }).ToList();
        foreach (var (mode, id, label) in RemoteWheel.All)
        {
            var pill = new RadioButton { GroupName = "wheel", Style = (Style)FindResource("Choice"), Content = label, Tag = id };
            pill.Click += (_, _) => _app.SetRemoteOption(r => r.Wheel = id);
            WheelChoices.Children.Add(pill);
        }
    }

    private void FillRemote()
    {
        bool was = _filling;
        _filling = true;
        try
        {
            var r = S.Remote;
            HotkeyOn.IsChecked = r.Hotkey;
            HotkeyBox.IsEnabled = r.Hotkey;
            HotkeyBox.SelectedItem = ((IEnumerable<ComboBoxItem>)HotkeyBox.ItemsSource).FirstOrDefault(i => (string)i.Tag == RemoteHotkeys.For(r.HotkeyId).Id);
            string? problem = r.Hotkey ? _app.HotkeyProblem : null;
            HotkeyNote.Text = problem ?? (r.Hotkey ? RemoteHotkeys.For(r.HotkeyId).Label + " opens the TV remote from any app."
                : "Off by default. Only this one combination is watched for - never the other keys.");
            HotkeyNote.Foreground = problem is null ? Ui.Brush(Palette.TextMuted) : Ui.Brush(Palette.Warn);
            foreach (RadioButton p in WheelChoices.Children) p.IsChecked = (string)p.Tag == r.Wheel;
            TypeLettersOn.IsChecked = r.TypeLetters;

            var perms = _app.Remote;
            bool connected = _app.Status.State == ConnectionState.Connected;
            RemoteAllowedText.Text = !connected ? "Connect to ZIGMon to see whether this computer may use the TVs. These choices are kept on this computer either way."
                : perms.LockedReason() is { } why ? why
                : "ZIGMon lets this computer control the TVs" + (perms.Text ? " and type on them." : " (not type on them: \"TV remote: type text\" is off).");
            RemoteAllowed.BorderBrush = connected && perms.Control ? Ui.Brush(Palette.Ok, 0x59) : Ui.Brush(Palette.Line);
            OpenRemoteButton.IsEnabled = S.HasConnection;
        }
        finally
        {
            _filling = was;
        }
    }

    private void OnHotkey(object sender, RoutedEventArgs e)
    {
        bool on = HotkeyOn.IsChecked == true;
        _app.SetRemoteOption(r => r.Hotkey = on);
    }

    private void OnHotkeyChoice(object sender, SelectionChangedEventArgs e)
    {
        if (_filling || HotkeyBox.SelectedItem is not ComboBoxItem { Tag: string id }) return;
        _app.SetRemoteOption(r => r.HotkeyId = id);
    }

    private void OnTypeLetters(object sender, RoutedEventArgs e)
    {
        bool on = TypeLettersOn.IsChecked == true;
        _app.SetRemoteOption(r => r.TypeLetters = on);
    }

    private void OnOpenRemote(object sender, RoutedEventArgs e) => _app.RunTrayAction(TrayAction.Remote);

    private void FillAlerts()
    {
        // paused: a status line with Resume (pausing itself is the tray menu's quick action)
        bool paused = _app.IsPaused;
        PausedBar.Visibility = paused ? Visibility.Visible : Visibility.Collapsed;
        PausedText.Text = paused ? "Alerts paused " + _app.PauseText : "";

        SoundOn.IsChecked = S.Sound;
        SoundPanel.IsEnabled = S.Sound;
        SoundPanel.Opacity = S.Sound ? 1 : 0.5;
        foreach (var (id, row) in _soundRows) row.IsChecked = S.SoundId == id;
        FileChoice.IsChecked = S.SoundId == AlarmSounds.FileId;
        FileName.Text = S.SoundFile is { } f ? System.IO.Path.GetFileName(f) : "A .wav file on this computer (up to 20 MB)";
        FileName.ToolTip = S.SoundFile;
        FilePlay.IsEnabled = S.SoundFile is not null;
        foreach (RadioButton p in LengthChoices.Children) p.IsChecked = (int)p.Tag == S.SoundSeconds;
        foreach (RadioButton p in CloseChoices.Children) p.IsChecked = (int)p.Tag == S.AutoCloseSeconds;
        VolumeSlider.Value = S.Volume;
        VolumeText.Text = S.Volume + " %";
        FrontOn.IsChecked = S.BringToFront;
        ShowFileProblem();
    }

    /// <summary>(1.4.0) The SMS switches, and what ZIGMon allows this computer.</summary>
    private void FillSms()
    {
        FillSmsHighlight();
        SmsPopupsOn.IsChecked = S.SmsPopups;
        SmsSoundOn.IsChecked = S.SmsSound;
        DeckOn.IsChecked = S.DeckPopups;
        SmsSoundChoices.IsEnabled = S.SmsSound;
        SmsSoundChoices.Opacity = S.SmsSound ? 1 : 0.5;
        foreach (RadioButton p in SmsSoundChoices.Children) p.IsChecked = (string)p.Tag == S.SmsSoundId;
        SmsFollowsText.Text = AutoCloseClock.SmsFollowsText(S.AutoCloseSeconds, S.BringToFront);

        var sms = _app.Sms;
        var can = new List<string>();
        if (sms.Read) can.Add("read incoming and sent SMS");
        if (sms.Send) can.Add(sms.Ready ? "send" : "send (once ZIGMon's SMS gateway is set up)");
        if (sms.Contacts) can.Add("see the contacts");
        bool connected = _app.Status.State == ConnectionState.Connected;
        SmsAllowedText.Text = !connected
            ? "Connect to ZIGMon to see what this computer may do with SMS. These switches are kept on this computer either way."
            : can.Count == 0
                ? "ZIGMon does not share SMS with this computer. An administrator can allow it: Settings → Messages → Desktop app → this key → SMS (ZIGMon 5.59.4 or newer)."
                : "ZIGMon lets this computer " + string.Join(", ", can) + ". The switches below decide what it does with that.";
        string accent = connected && can.Count > 0 ? Palette.Ok : Palette.TextDim;
        SmsAllowedGlyph.Text = connected && can.Count > 0 ? "" : "";
        SmsAllowedGlyph.Foreground = Ui.Brush(accent);
        SmsAllowed.BorderBrush = connected && can.Count > 0 ? Ui.Brush(Palette.Ok, 0x59) : Ui.Brush(Palette.Line);
    }

    private void FillUpdates()
    {
        var u = _app.Update;
        AutoUpdateOn.IsChecked = _app.AutoUpdate;
        bool offer = u.State == UpdateState.Available;
        UpdateButtonText.Text = offer ? "Install " + u.Version : "Check now";
        UpdateGlyph.Text = offer ? "" : "";
        UpdateButton.IsEnabled = _app.CanCheckForUpdates;
        UpdateButton.ToolTip = S.HasConnection ? null : "Connect to ZIGMon first - updates come from it.";
        UpdateText.Text = u.State == UpdateState.Idle
            ? (S.HasConnection ? "Not checked yet. Updates come from your ZIGMon." : "Updates come from your ZIGMon, once connected.")
            : u.Text;
        UpdateText.Foreground = u.State == UpdateState.Failed ? Ui.Brush(Palette.Text) : Ui.Brush(Palette.TextDim);
        UpdateDot.Fill = u.State switch
        {
            UpdateState.UpToDate or UpdateState.NotOffered => Ui.Brush(Palette.Ok),
            UpdateState.Available or UpdateState.Checking or UpdateState.Updating or UpdateState.Restarting => Ui.Brush(Palette.Info),
            UpdateState.Failed => Ui.Brush(Palette.Crit),
            _ => Ui.Brush(Palette.TextMuted),
        };
    }

    private void FillConnection()
    {
        string house = S.House ?? "";
        ConnHouse.Text = house.Length > 0 ? house : _app.Address?.Host ?? "Not connected yet";
        // the connection only: a pause is the Alerts section's status, not this one's
        bool connected = _app.Status.State == ConnectionState.Connected;
        ConnStatus.Text = connected ? "Connected" + (_app.Address is { } a ? " to " + a.Host : "") : _app.ShortStatus;
        ConnDot.Fill = connected ? Ui.Brush(Palette.Ok) : _app.Dot switch
        {
            Core.StatusDot.Green => Ui.Brush(Palette.Ok),
            Core.StatusDot.Red => Ui.Brush(Palette.Crit),
            Core.StatusDot.Amber => Ui.Brush(Palette.Warn),
            _ => Ui.Brush(Palette.TextDim),
        };
    }

    private void ShowFileProblem()
    {
        string p = S.SoundId == AlarmSounds.FileId ? Sounds.FileProblem : "";
        FileProblem.Text = p.Length > 0 ? p + " The default sound plays instead." : "";
        FileProblem.Visibility = p.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    // ---- changes: alerts ---------------------------------------------------------------------

    private void OnSound(object sender, RoutedEventArgs e) => _app.SetSoundOn(SoundOn.IsChecked == true);

    private void OnFront(object sender, RoutedEventArgs e) => _app.SetBringToFront(FrontOn.IsChecked == true);

    private void OnResume(object sender, RoutedEventArgs e) => _app.Resume();

    private void OnTestAlert(object sender, RoutedEventArgs e) => _app.TestAlert();

    private void Choose(string id)
    {
        S.SoundId = id;
        _app.Save();
        Fill();
        Sounds.Play(id, null, S.Volume, AlertChoices.Once);
    }

    private void OnFileChoice(object sender, RoutedEventArgs e)
    {
        if (S.SoundFile is null)
        {
            OnChooseFile(sender, e);
            return;
        }
        S.SoundId = AlarmSounds.FileId;
        _app.Save();
        Fill();
    }

    private void OnChooseFile(object sender, RoutedEventArgs e)
    {
        e.Handled = true;
        string? file = _app.PickSoundFile();
        if (file is not null)
        {
            S.SoundFile = file;
            S.SoundId = AlarmSounds.FileId;
            _app.Save();
            Sounds.Play(AlarmSounds.FileId, file, S.Volume, AlertChoices.Once);
        }
        Fill();
    }

    private void OnPlayFile(object sender, RoutedEventArgs e)
    {
        e.Handled = true;
        if (S.SoundFile is null) return;
        Sounds.Play(AlarmSounds.FileId, S.SoundFile, S.Volume, AlertChoices.Once);
        ShowFileProblem();
    }

    private void OnVolume(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_filling) return;
        S.Volume = (int)Math.Round(VolumeSlider.Value);
        VolumeText.Text = S.Volume + " %";
    }

    /// <summary>Let go of the slider: saved, and heard at the new volume.</summary>
    private void OnVolumeDone(object sender, RoutedEventArgs e)
    {
        _app.Save();
        var (id, file) = S.SoundFor(null);
        Sounds.Play(id, file, S.Volume, AlertChoices.Once);
    }

    /// <summary>Plays the default sound for as long as set; a second click stops it.</summary>
    private void OnTestSound(object sender, RoutedEventArgs e)
    {
        if (_testing)
        {
            Sounds.Stop();
            _testing = false;
            TestSoundText.Text = "Test";
            return;
        }
        var (id, file) = S.SoundFor(null);
        Sounds.Play(id, file, S.Volume, S.SoundSeconds);
        ShowFileProblem();
        if (S.SoundSeconds != AlertChoices.Once)
        {
            _testing = true;
            TestSoundText.Text = "Stop";
        }
    }

    private void OnMonitor(object sender, SelectionChangedEventArgs e)
    {
        if (_filling || MonitorBox.SelectedItem is not ComboBoxItem { Tag: string tag }) return;
        S.Monitor = tag == AlertChoices.MonitorPrimary ? null : tag;
        _app.Save();
    }

    private void OnSmsPopups(object sender, RoutedEventArgs e)
    {
        S.SmsPopups = SmsPopupsOn.IsChecked == true;
        _app.Save();
    }

    private void OnSmsSound(object sender, RoutedEventArgs e)
    {
        S.SmsSound = SmsSoundOn.IsChecked == true;
        _app.Save();
        FillSms();
        if (S.SmsSound) Sounds.Play(S.SmsSoundId, null, S.Volume, AlertChoices.Once);
    }

    private void OnDeck(object sender, RoutedEventArgs e)
    {
        S.DeckPopups = DeckOn.IsChecked == true;
        _app.Save();
    }

    // ---- changes: start, updates, connection, windows ----------------------------------------

    private void OnStart(object sender, RoutedEventArgs e) => StartOn.IsChecked = _app.SetAutostart(StartOn.IsChecked == true);

    private void OnAutoUpdate(object sender, RoutedEventArgs e) => _app.SetAutoUpdate(AutoUpdateOn.IsChecked == true);

    private void OnUpdate(object sender, RoutedEventArgs e)
    {
        if (_app.Update.State == UpdateState.Available) _app.InstallUpdateNow();
        else _app.CheckForUpdatesNow();
        FillUpdates();
    }

    private void OnConnection(object sender, RoutedEventArgs e) => _app.ShowConnection();

    private void OnResetPlaces(object sender, RoutedEventArgs e)
    {
        int n = _app.ResetWindowPlaces();
        Fill();
        PlacesText.Text = n == 1 ? "1 window position was forgotten." : n + " window positions were forgotten.";
    }

    private void OnDone(object sender, RoutedEventArgs e) => Close();
}
