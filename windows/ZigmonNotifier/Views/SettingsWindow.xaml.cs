using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.3) The one place for the app's settings: what the tray icon's clicks do, sound and focus,
/// pausing, start with Windows, updates, the connection and the windows' remembered places.
/// Saved at once. The tray menu's switches stay; both follow each other through StatusChanged.
/// </summary>
public partial class SettingsWindow : Window
{
    private readonly AppController _app;
    private readonly Dictionary<TrayGesture, (ComboBox Box, TextBlock Note)> _rows = new();
    private bool _filling;

    internal SettingsWindow(AppController app)
    {
        InitializeComponent();
        Ui.ApplyIcon(this);
        _app = app;
        WindowPlacer.Attach(this, WindowPlacement.Settings, app); // where it was, on which monitor
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);
        _app.StatusChanged += Fill;
        Closed += (_, _) => _app.StatusChanged -= Fill;
        VersionText.Text = AppInfo.Name + " " + AppInfo.Version;
        BuildGestures();
        Fill();
    }

    private NotifierSettings S => _app.Settings;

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
            var gate = TrayActionGate.Decide(a, S.HasConnection, connected, _app.Address is not null, _app.Sms);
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

    // ---- showing what is set -----------------------------------------------------------------

    private void Fill()
    {
        _filling = true;
        try
        {
            FillGestures();

            SoundOn.IsChecked = S.Sound;
            FrontOn.IsChecked = S.BringToFront;

            bool paused = _app.IsPaused;
            PauseText.Text = paused ? "Alerts are paused " + _app.PauseText + "." : "Alerts are on.";
            PauseText.Foreground = paused ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.TextDim);
            PauseDot.Fill = paused ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.Ok);
            ResumeButton.Visibility = paused ? Visibility.Visible : Visibility.Collapsed;

            StartOn.IsChecked = Autostart.IsEnabled;
            FillUpdates();
            FillConnection();

            int kept = S.Windows.Count;
            PlacesText.Text = kept == 0 ? "No window positions are kept yet."
                : kept == 1 ? "1 window remembers where it was." : kept + " windows remember where they were.";
            ResetPlacesButton.IsEnabled = kept > 0;
        }
        finally
        {
            _filling = false;
        }
    }

    private void FillUpdates()
    {
        var u = _app.Update;
        AutoUpdateOn.IsChecked = _app.AutoUpdate;
        bool offer = u.State == UpdateState.Available && !_app.AutoUpdate;
        UpdateButtonText.Text = offer ? "Install " + u.Version : "Check now";
        UpdateGlyph.Text = offer ? "" : "";
        UpdateButton.IsEnabled = _app.CanCheckForUpdates;
        UpdateButton.ToolTip = S.HasConnection ? null : "Connect to ZIGMon first - updates come from it.";
        UpdateText.Text = u.State == UpdateState.Idle ? "Version " + AppInfo.Version : u.Text;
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
        ConnStatus.Text = _app.ShortStatus;
        ConnDot.Fill = _app.Dot switch
        {
            Core.StatusDot.Green => Ui.Brush(Palette.Ok),
            Core.StatusDot.Red => Ui.Brush(Palette.Crit),
            Core.StatusDot.Amber => Ui.Brush(Palette.Warn),
            _ => Ui.Brush(Palette.TextDim),
        };
        OpenButton.IsEnabled = _app.Address is not null;
    }

    // ---- changes -------------------------------------------------------------------------------

    private void OnSound(object sender, RoutedEventArgs e) => _app.SetSoundOn(SoundOn.IsChecked == true);

    private void OnFront(object sender, RoutedEventArgs e) => _app.SetBringToFront(FrontOn.IsChecked == true);

    private void OnPause15(object sender, RoutedEventArgs e) => _app.Pause(TimeSpan.FromMinutes(15));
    private void OnPause60(object sender, RoutedEventArgs e) => _app.Pause(TimeSpan.FromHours(1));
    private void OnPauseForever(object sender, RoutedEventArgs e) => _app.Pause(null);
    private void OnResume(object sender, RoutedEventArgs e) => _app.Resume();

    private void OnAlertSettings(object sender, RoutedEventArgs e) => _app.ShowAlertSettings();

    private void OnStart(object sender, RoutedEventArgs e) => StartOn.IsChecked = _app.SetAutostart(StartOn.IsChecked == true);

    private void OnAutoUpdate(object sender, RoutedEventArgs e) => _app.SetAutoUpdate(AutoUpdateOn.IsChecked == true);

    private void OnUpdate(object sender, RoutedEventArgs e)
    {
        if (_app.Update.State == UpdateState.Available && !_app.AutoUpdate) _app.InstallUpdateNow();
        else _app.CheckForUpdatesNow();
        FillUpdates();
    }

    private void OnConnection(object sender, RoutedEventArgs e) => _app.ShowConnection();

    private void OnOpen(object sender, RoutedEventArgs e) => _app.OpenDashboard();

    private void OnResetPlaces(object sender, RoutedEventArgs e)
    {
        int n = _app.ResetWindowPlaces();
        Fill();
        PlacesText.Text = n == 1 ? "1 window position was forgotten." : n + " window positions were forgotten.";
    }

    private void OnDone(object sender, RoutedEventArgs e) => Close();
}
