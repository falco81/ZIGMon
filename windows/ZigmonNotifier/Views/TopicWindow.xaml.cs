using System;
using System.ComponentModel;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.7) One topic's overview - network security, windows and doors, batteries, the Zigbee network, the house's
/// power or the heating - opened by a Stream Deck key (pressed again, it closes). It costs nothing while closed: it
/// is made when opened, shows what was read last time at once, asks ZIGMon in the background (never on the UI
/// thread) every few seconds while it is open and not minimised, and stops with the window.
/// </summary>
public partial class TopicWindow : Window, INotifyPropertyChanged
{
    private readonly AppController _app;
    private readonly DispatcherTimer _timer;
    private readonly DispatcherTimer _clock;
    private readonly DispatcherTimer _toastTimer;
    private readonly DispatcherTimer _nudge;
    private bool _busy;
    private DateTimeOffset? _readAt;
    private PowerView? _power;
    private double _roomWidth = 260;

    public string Topic { get; }

    public event PropertyChangedEventHandler? PropertyChanged;

    /// <summary>The width of a room's card (two to a row when there is room, else one).</summary>
    public double RoomWidth
    {
        get => _roomWidth;
        private set
        {
            if (Math.Abs(value - _roomWidth) < 0.5) return;
            _roomWidth = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(RoomWidth)));
        }
    }

    internal TopicWindow(AppController app, string topic)
    {
        if (!TopicNames.IsTopic(topic)) throw new ArgumentOutOfRangeException(nameof(topic));
        InitializeComponent();
        Ui.ApplyIcon(this);
        _app = app;
        Topic = topic;
        DataContext = this;
        WindowPlacer.Attach(this, TopicNames.PlacementKey(topic), app); // its own size and place, on its own monitor
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);

        string title = TopicNames.Title(topic);
        Title = title + " – ZIGMon Notifier";
        TitleText.Text = title;
        string accent = TopicIcons.Accent(topic);
        TopicTile.Background = Ui.Brush(accent, 0x1F);
        TopicTile.BorderBrush = Ui.Brush(accent, 0x59);
        TopicIcon.Data = Ui.Geometry(TopicIcons.For(topic));
        TopicIcon.Stroke = Ui.Brush(accent);
        if (topic == TopicNames.Batteries)
        {
            Width = 820;
            MinWidth = 520;
        }
        else if (topic == TopicNames.Zigbee) Width = 860;
        else if (topic == TopicNames.Heating) { Width = 900; Height = 640; }
        else if (topic == TopicNames.Power) Height = 720;

        _timer = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TopicNames.RefreshEvery(topic) };
        _timer.Tick += (_, _) => { if (WindowState != WindowState.Minimized) _ = RefreshAsync(); };
        _clock = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(5) };
        _clock.Tick += (_, _) => UpdatedWords();
        _toastTimer = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(6) };
        _toastTimer.Tick += (_, _) => { _toastTimer.Stop(); Toast.Visibility = Visibility.Collapsed; };
        // a sensor of this topic changed (the app's own long poll heard it): asked again, once, a moment later
        _nudge = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromMilliseconds(700) };
        _nudge.Tick += (_, _) => { _nudge.Stop(); _ = RefreshAsync(); };

        _app.TopicNudged += OnNudged;
        _app.StatusChanged += OnStatus;
        Closed += (_, _) =>
        {
            _timer.Stop();
            _clock.Stop();
            _toastTimer.Stop();
            _nudge.Stop();
            _app.TopicNudged -= OnNudged;
            _app.StatusChanged -= OnStatus;
        };
        Activated += (_, _) => { if (_readAt is not { } at || DateTimeOffset.UtcNow - at > TimeSpan.FromSeconds(3)) _ = RefreshAsync(); };
        SizeChanged += (_, _) => Arrange();
        PreviewKeyDown += OnKeys;
        Loaded += (_, _) =>
        {
            Appear();
            Arrange();
            _timer.Start();
            _clock.Start();
        };

        // what was read last time, at once; then fresh from ZIGMon
        if (_app.CachedTopic(topic) is { } cached) Render(cached);
        else ShowSkeleton();
        _ = RefreshAsync();
    }

    // ---- reading -------------------------------------------------------------------------------------------

    public async Task RefreshAsync()
    {
        if (_busy) return;
        _busy = true;
        SpinRefresh();
        try
        {
            var got = await _app.FetchTopicAsync(Topic); // the request runs off the UI thread; only the drawing is here
            if (got.Snapshot is { } s)
            {
                Render(s);
                SetLive(true);
            }
            else if (got.Locked)
            {
                ShowState(TopicIconsX.Lock, Tones.Warn, "ZIGMon does not allow this window here yet",
                    (got.Problem ?? "") + " The window fills in by itself once it is allowed.", "Open ZIGMon");
                SetLive(false, "Not allowed");
            }
            else
            {
                // what was shown stays (a moment's trouble is no reason to blank the window); said in the header
                if (_readAt is null)
                    ShowState(TopicIconsX.Cloud, Tones.Crit, "ZIGMon cannot be reached just now", got.Problem ?? "", null);
                SetLive(false, "Offline");
                if (got.Problem is { } p && _readAt is not null) UpdatedText.Text = "not updated - " + p;
            }
        }
        finally
        {
            _busy = false;
        }
    }

    private void OnNudged(string topic)
    {
        if (topic != Topic) return;
        _nudge.Stop();
        _nudge.Start();
    }

    private void OnStatus()
    {
        if (_app.Status.State != ConnectionState.Connected) SetLive(false, "Offline");
    }

    private void Render(TopicSnapshot s)
    {
        _readAt = s.At;
        var now = DateTimeOffset.UtcNow;
        StatePanel.Visibility = Visibility.Collapsed;
        Skeleton.Visibility = Visibility.Collapsed;
        Stats.Visibility = Visibility.Visible;
        switch (s.Data)
        {
            case SecurityData d:
            {
                var v = TopicViews.Security(d, now);
                Show(SecurityView, v.Stats, v.Summary);
                HourChart.Bars = v.Hours;
                AlertList.ItemsSource = v.Alerts;
                AlertCount.Text = v.Alerts.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                AlertCountPill.Visibility = v.Alerts.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
                NoAlerts.Visibility = v.Alerts.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                SourceList.ItemsSource = v.Sources;
                EventList.ItemsSource = v.Events;
                EventCount.Text = v.Events.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                var twin = d.EvilTwins.FirstOrDefault();
                TwinCard.Visibility = twin is null ? Visibility.Collapsed : Visibility.Visible;
                if (twin is not null)
                {
                    TwinText.Text = twin.Text;
                    TwinWho.Text = twin.Gateway is { } g ? "Seen by the " + g + " gateway's Wi-Fi sniffer" : "Seen by a gateway's Wi-Fi sniffer";
                    TwinWhen.Text = TimeText.Ago(twin.At, now);
                }
                break;
            }
            case OpeningsData d:
            {
                var v = TopicViews.Openings(d, now);
                Show(OpeningsView, v.Stats, v.Summary);
                RoomList.ItemsSource = v.Rooms;
                ActivityList.ItemsSource = v.Recent;
                NoActivity.Visibility = v.Recent.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                if (d.Sensors.Count == 0) ShowEmpty(TopicIcons.Window, "No window or door sensor reports yet", "Contact sensors show here once ZIGMon hears them.");
                break;
            }
            case BatteriesData d:
            {
                var v = TopicViews.Batteries(d, now);
                Show(BatteriesView, v.Stats, v.Summary);
                BatteryList.ItemsSource = v.Rows;
                CritLegend.Text = "≤ " + d.Crit.ToString("0", System.Globalization.CultureInfo.InvariantCulture) + " %";
                WarnLegend.Text = "≤ " + d.Warn.ToString("0", System.Globalization.CultureInfo.InvariantCulture) + " %";
                if (v.Rows.Count == 0) ShowEmpty(TopicIcons.Battery, "No device reports a battery", "Battery devices show here, the lowest first.");
                break;
            }
            case ZigbeeData d:
            {
                var v = TopicViews.Zigbee(d, now);
                Show(ZigbeeView, v.Stats, v.Summary);
                ZigbeeList.ItemsSource = v.Rows;
                if (v.Rows.Count == 0) ShowEmpty(TopicIcons.Mesh, "No Zigbee device yet", "The Zigbee network shows here once Zigbee2MQTT reports its devices.");
                break;
            }
            case PowerData d:
            {
                var v = TopicViews.Power(d, now);
                _power = v;
                Show(PowerView, v.Stats, v.Summary);
                PlugList.ItemsSource = v.Plugs;
                PowerChart.Points = SpanDay.IsChecked == true ? v.Day : v.Hour;
                if (v.Plugs.Count == 0) ShowEmpty(TopicIcons.Bolt, "No metered socket yet", "The house's power shows here once ZIGMon reads a metered socket.");
                break;
            }
            case HeatingData d:
            {
                var v = TopicViews.Heating(d, now);
                Show(HeatingView, v.Stats, v.Summary);
                HeatList.ItemsSource = v.Rooms;
                if (v.Rooms.Count == 0) ShowEmpty(TopicIcons.Flame, "No heated room in ZIGMon", "Rooms show here once the heating is set up in ZIGMon.");
                break;
            }
        }
        UpdatedWords();
        Arrange();
    }

    private void Show(FrameworkElement view, System.Collections.Generic.IReadOnlyList<TopicStat> stats, string summary)
    {
        foreach (var v in new FrameworkElement[] { SecurityView, OpeningsView, BatteriesView, ZigbeeView, PowerView, HeatingView })
            v.Visibility = ReferenceEquals(v, view) ? Visibility.Visible : Visibility.Collapsed;
        Stats.ItemsSource = stats;
        SummaryText.Text = summary;
    }

    private void UpdatedWords()
    {
        SummaryDot.Visibility = _readAt is null ? Visibility.Collapsed : Visibility.Visible;
        if (_readAt is { } at) UpdatedText.Text = "updated " + TimeText.Ago(at, DateTimeOffset.UtcNow);
        else UpdatedText.Text = "";
    }

    // ---- the states: loading, not allowed, cannot be reached, nothing here --------------------------------

    private void ShowSkeleton()
    {
        Stats.ItemsSource = Enumerable.Range(0, 4).Select(_ => new TopicStat("", "", Tones.Muted)).ToList();
        Stats.Visibility = Visibility.Hidden;
        SummaryText.Text = "reading from ZIGMon…";
        SkeletonRows.Children.Clear();
        var shimmer = new LinearGradientBrush(Color.FromRgb(0x1C, 0x22, 0x2B), Color.FromRgb(0x23, 0x2A, 0x35), 0);
        for (int i = 0; i < 5; i++)
        {
            var row = new Grid { Margin = new Thickness(0, 10, 0, 10) };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(34) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.Children.Add(new Border { Height = 34, CornerRadius = new CornerRadius(10), Background = shimmer });
            var lines = new StackPanel { Margin = new Thickness(12, 2, 12, 0) };
            lines.Children.Add(new Border { Height = 12, Width = 150, HorizontalAlignment = HorizontalAlignment.Left, CornerRadius = new CornerRadius(6), Background = shimmer });
            lines.Children.Add(new Border { Height = 10, Width = 90, Margin = new Thickness(0, 7, 0, 0), HorizontalAlignment = HorizontalAlignment.Left, CornerRadius = new CornerRadius(5), Background = shimmer });
            Grid.SetColumn(lines, 1);
            row.Children.Add(lines);
            var bar = new Border { Height = 8, CornerRadius = new CornerRadius(4), Background = shimmer, VerticalAlignment = VerticalAlignment.Center };
            Grid.SetColumn(bar, 2);
            row.Children.Add(bar);
            SkeletonRows.Children.Add(row);
        }
        Skeleton.Visibility = Visibility.Visible;
        var pulse = new DoubleAnimation(0.55, 1, TimeSpan.FromMilliseconds(900)) { AutoReverse = true, RepeatBehavior = RepeatBehavior.Forever };
        Skeleton.BeginAnimation(OpacityProperty, pulse);
        SetLive(false, "Connecting");
    }

    private string? _statePrimary;

    private void ShowState(string icon, string tone, string title, string body, string? primary)
    {
        foreach (var v in new FrameworkElement[] { SecurityView, OpeningsView, BatteriesView, ZigbeeView, PowerView, HeatingView, Skeleton })
            v.Visibility = Visibility.Collapsed;
        Skeleton.BeginAnimation(OpacityProperty, null);
        Stats.Visibility = Visibility.Collapsed;
        StateTile.Background = ToneColors.Brush(tone, 0x1F);
        StateTile.BorderBrush = ToneColors.Brush(tone, 0x59);
        StateIcon.Data = Ui.Geometry(icon);
        StateIcon.Stroke = ToneColors.Brush(tone);
        StateTitle.Text = title;
        StateBody.Text = body.Trim();
        _statePrimary = primary;
        StatePrimary.Visibility = primary is null ? Visibility.Collapsed : Visibility.Visible;
        StatePrimary.Content = primary ?? "";
        StateAgain.Visibility = Visibility.Visible;
        StatePanel.Visibility = Visibility.Visible;
        SummaryText.Text = title;
    }

    /// <summary>Nothing of this kind in the house: the figures stay, the overview says so.</summary>
    private void ShowEmpty(string icon, string title, string body)
    {
        ShowState(icon, Tones.Info, title, body, null);
        Stats.Visibility = Visibility.Visible;
        StateAgain.Visibility = Visibility.Collapsed;
    }

    private void SetLive(bool live, string word = "Live")
    {
        LiveText.Text = live ? "Live" : word;
        var tone = live ? Tones.Ok : word == "Not allowed" ? Tones.Warn : Tones.Muted;
        LivePill.Background = live ? ToneColors.Brush(tone, 0x1F) : Ui.Brush(Palette.Panel2);
        LivePill.BorderBrush = live ? ToneColors.Brush(tone, 0x59) : Ui.Brush(Palette.Line);
        LiveText.Foreground = live ? ToneColors.Brush(tone) : Ui.Brush(Palette.TextDim);
        LiveDot.Fill = LiveHalo.Fill = live ? ToneColors.Brush(tone) : Ui.Brush(Palette.TextDim);
        LiveHalo.Visibility = live ? Visibility.Visible : Visibility.Hidden;
    }

    // ---- motion and layout --------------------------------------------------------------------------------

    private void Appear()
    {
        bool calm = !SystemParameters.ClientAreaAnimation;
        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        Root.BeginAnimation(OpacityProperty, new DoubleAnimation(1, calm ? TimeSpan.Zero : TimeSpan.FromMilliseconds(180)));
        Lift.BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(0, calm ? TimeSpan.Zero : TimeSpan.FromMilliseconds(260)) { EasingFunction = ease });
        if (!calm && FindResource("Pulse") is Storyboard pulse) pulse.Begin(this, true);
    }

    private void SpinRefresh()
    {
        if (!SystemParameters.ClientAreaAnimation) return;
        Spin.BeginAnimation(RotateTransform.AngleProperty, new DoubleAnimation(0, 360, TimeSpan.FromMilliseconds(650))
        {
            EasingFunction = new CubicEase { EasingMode = EasingMode.EaseInOut },
        });
    }

    /// <summary>Narrow, the two columns stack and the figures go two by two; wide, side by side.</summary>
    private void Arrange()
    {
        double w = Root.ActualWidth > 0 ? Root.ActualWidth : ActualWidth - 48;
        bool narrow = w < 760;
        if (FindVisual<UniformGrid>(Stats) is { } sg)
        {
            sg.Columns = narrow ? 2 : 4;
            sg.Rows = narrow ? 2 : 1;
        }
        // security: the right column under the left
        SecLeft.Width = new GridLength(narrow ? 1 : 1.5, GridUnitType.Star);
        SecGap.Width = new GridLength(narrow ? 0 : 14);
        SecRight.Width = narrow ? new GridLength(0) : new GridLength(1, GridUnitType.Star);
        SecSecondRow.Height = narrow ? new GridLength(1, GridUnitType.Star) : new GridLength(0);
        Grid.SetColumn(SecRightPanel, narrow ? 0 : 2);
        Grid.SetRow(SecRightPanel, narrow ? 1 : 0);
        SecRightPanel.Margin = new Thickness(0, narrow ? 14 : 0, 0, 0);
        // windows & doors: the activity under the rooms
        OpRight.Width = narrow ? new GridLength(0) : new GridLength(1, GridUnitType.Star);
        ActivityCard.Visibility = narrow ? Visibility.Collapsed : Visibility.Visible;
        double roomsWidth = narrow ? w : w * 1.75 / 2.75;
        RoomWidth = Math.Max(200, Math.Floor((roomsWidth - (roomsWidth >= 460 ? 28 : 14)) / (roomsWidth >= 460 ? 2 : 1)));
        if (FindVisual<UniformGrid>(HeatList) is { } hg) hg.Columns = w < 600 ? 1 : w < 860 ? 2 : 3;
    }

    private static T? FindVisual<T>(DependencyObject root) where T : DependencyObject
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
        {
            var c = VisualTreeHelper.GetChild(root, i);
            if (c is T t) return t;
            if (FindVisual<T>(c) is { } deeper) return deeper;
        }
        return null;
    }

    // ---- what is clicked ------------------------------------------------------------------------------------

    private void OnKeys(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.F5)
        {
            _ = RefreshAsync();
            e.Handled = true;
        }
        else if (e.Key == Key.Escape)
        {
            Close();
            e.Handled = true;
        }
    }

    private void OnRefresh(object sender, RoutedEventArgs e) => _ = RefreshAsync();

    private static readonly System.Collections.Generic.Dictionary<string, string> Pages = new(StringComparer.Ordinal)
    {
        [TopicNames.Security] = "#events", [TopicNames.Openings] = "#sensors", [TopicNames.Batteries] = "#devices",
        [TopicNames.Zigbee] = "#devices", [TopicNames.Power] = "#plugs", [TopicNames.Heating] = "#heating",
    };

    private void OnOpenZigmon(object sender, RoutedEventArgs e)
    {
        if (!_app.OpenDashboard(Pages.TryGetValue(Topic, out var page) ? page : null)) Say("The browser could not be opened.");
    }

    private void OnShowLink(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string link } && !_app.OpenDashboard(link)) Say("The browser could not be opened.");
    }

    private async void OnAck(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string id } b) return;
        b.IsEnabled = false;
        var (ok, message) = await _app.AckAlertAsync(id);
        if (!ok)
        {
            b.IsEnabled = true;
            Say(message);
            return;
        }
        Say("Acknowledged - the alert no longer stands.");
        await RefreshAsync();
    }

    private void OnSpan(object sender, RoutedEventArgs e)
    {
        if (_power is { } v) PowerChart.Points = SpanDay.IsChecked == true ? v.Day : v.Hour;
    }

    private void OnStatePrimary(object sender, RoutedEventArgs e)
    {
        if (_statePrimary is not null) _app.OpenDashboard("#control");
    }

    private void Say(string words)
    {
        ToastText.Text = words;
        Toast.Visibility = Visibility.Visible;
        _toastTimer.Stop();
        _toastTimer.Start();
    }
}
