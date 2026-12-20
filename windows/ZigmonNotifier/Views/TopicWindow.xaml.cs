using System;
using System.Collections.Generic;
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
/// The tray's at-a-glance rows open these too - House power (a switch on each socket), Batteries (All / Low, search),
/// Offline devices (the kinds, search, "back online") and Alerts (acknowledge, hush) - everything in the app.
/// </summary>
public partial class TopicWindow : Window, INotifyPropertyChanged
{
    private readonly AppController _app;
    private readonly DispatcherTimer _timer;
    private readonly DispatcherTimer _clock;
    private readonly DispatcherTimer _toastTimer;
    private readonly DispatcherTimer _ackRefresh;
    private readonly DispatcherTimer _nudge;
    private bool _busy;
    private DateTimeOffset? _readAt;
    private PowerView? _power;
    private EnergyView? _energy;      // (1.7.0)
    private double _roomWidth = 260;
    private TopicSnapshot? _shown;
    private string? _focus;
    private bool _focusScrolled;
    private IReadOnlyList<TopicStat>? _lastStats;
    // batteries and offline: what is filtered and searched; the devices back online while open
    private BatteriesView? _batteries;
    private OfflineData? _offline;
    private string _offlineKind = "all";
    private readonly BackOnlineTracker _back = new();
    private static readonly TimeSpan BackKeep = TimeSpan.FromSeconds(90);

    public string Topic { get; }

    /// <summary>When this window last lost the focus (the tray's toggle: was it in front when the menu opened?).</summary>
    public DateTimeOffset? DeactivatedAt { get; private set; }

    public event PropertyChangedEventHandler? PropertyChanged;

    private bool _wideRows = true;
    private double _sideWidth = 190;

    /// <summary>Wide enough for the kind's chip on an offline device's row (narrow: the chip goes, the times keep their room).</summary>
    public bool WideRows
    {
        get => _wideRows;
        private set
        {
            if (value == _wideRows) return;
            _wideRows = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(WideRows)));
        }
    }

    /// <summary>The width of a row's right-hand column (how long gone, last seen).</summary>
    public double SideWidth
    {
        get => _sideWidth;
        private set
        {
            if (Math.Abs(value - _sideWidth) < 0.5) return;
            _sideWidth = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(SideWidth)));
        }
    }

    private double _gatewayWidth = 420;

    /// <summary>(1.6.0) The width of a gateway's card (two or three to a row when there is room, else one).</summary>
    public double GatewayWidth
    {
        get => _gatewayWidth;
        private set
        {
            if (Math.Abs(value - _gatewayWidth) < 0.5) return;
            _gatewayWidth = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(GatewayWidth)));
        }
    }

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

    internal TopicWindow(AppController app, string topic, string? focus = null)
    {
        if (!TopicNames.IsTopic(topic)) throw new ArgumentOutOfRangeException(nameof(topic));
        InitializeComponent();
        Ui.ApplyIcon(this);
        _app = app;
        Topic = topic;
        _focus = focus;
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
            Width = 860;
            MinWidth = 520;
        }
        else if (topic == TopicNames.Zigbee) Width = 860;
        else if (topic == TopicNames.Heating) { Width = 900; Height = 640; }
        else if (topic == TopicNames.Power) { Width = 960; Height = 760; }
        else if (topic == TopicNames.Offline) { Width = 880; Height = 680; MinWidth = 520; }
        else if (topic == TopicNames.Alerts) { Width = 1000; Height = 720; }
        else if (topic == TopicNames.Gateways) { Width = 980; Height = 720; }
        else if (topic == TopicNames.Energy) { Width = 1180; Height = 880; MinWidth = 760; }
        else if (topic == TopicNames.Smoke) { Width = 1000; Height = 640; MinWidth = 640; }
        else if (topic == TopicNames.ZigbeeMap) { Width = 1240; Height = 860; MinWidth = 640; MinHeight = 520; }
        if (topic == TopicNames.ZigbeeMap) SetUpMap();

        _timer = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TopicNames.RefreshEvery(topic) };
        _timer.Tick += (_, _) => { if (WindowState != WindowState.Minimized) _ = RefreshAsync(); };
        _clock = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(5) };
        _clock.Tick += (_, _) => UpdatedWords();
        _toastTimer = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(6) };
        _toastTimer.Tick += (_, _) => { _toastTimer.Stop(); Toast.Visibility = Visibility.Collapsed; };
        // (1.9.1) acknowledgements in a row: the list asked again once they stop
        _ackRefresh = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromMilliseconds(1500) };
        _ackRefresh.Tick += (_, _) => { _ackRefresh.Stop(); _ = RefreshAsync(); };
        // a sensor of this topic changed (the app's own long poll heard it): asked again, once, a moment later
        _nudge = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromMilliseconds(700) };
        _nudge.Tick += (_, _) => { _nudge.Stop(); _ = RefreshAsync(); };

        _app.TopicNudged += OnNudged;
        _app.StatusChanged += OnStatus;
        _app.TopicPermissionsChanged += OnPermissions;
        Closed += (_, _) =>
        {
            _timer.Stop();
            _clock.Stop();
            _toastTimer.Stop();
            _nudge.Stop();
            _app.TopicNudged -= OnNudged;
            _app.StatusChanged -= OnStatus;
            _app.TopicPermissionsChanged -= OnPermissions;
        };
        Activated += (_, _) => { if (_readAt is not { } at || DateTimeOffset.UtcNow - at > TimeSpan.FromSeconds(3)) _ = RefreshAsync(); };
        Deactivated += (_, _) => DeactivatedAt = DateTimeOffset.UtcNow;
        SizeChanged += (_, _) => Arrange();
        PreviewKeyDown += OnKeys;
        WireMenus();                        // (1.8.0) a right-click menu everywhere, a device's details on a click
        Loaded += (_, _) =>
        {
            Appear();
            Arrange();
            _timer.Start();
            _clock.Start();
        };

        // not allowed here: said at once (which permission to ask for) - else what was read last time, then fresh
        if (NativeViews.Lock(topic, _app.Topics, _app.Controls) is { } locked && _app.Topics.Offered) ShowLocked(locked);
        else if (_app.CachedTopic(topic) is { } cached) Render(cached);
        else ShowSkeleton();
        _ = RefreshAsync();
    }

    /// <summary>Show this first (an alert's id in Alerts, a device's name elsewhere) - scrolled to and marked.</summary>
    internal void FocusOn(string focus)
    {
        _focus = focus;
        _focusScrolled = false;
        if (_shown is { } s) Render(s);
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
                ShowLocked(NativeViews.Lock(Topic, _app.Topics, _app.Controls)
                    ?? new LockedView("ZIGMon does not allow this window here yet", got.Problem ?? "", NativeViews.ViewPermission,
                        NativeViews.Where + " → " + NativeViews.ViewPermission));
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

    private void OnPermissions() => _ = RefreshAsync();

    private void Render(TopicSnapshot s)
    {
        _shown = s;
        _readAt = s.At;
        var now = DateTimeOffset.UtcNow;
        StatePanel.Visibility = Visibility.Collapsed;
        Skeleton.Visibility = Visibility.Collapsed;
        Skeleton.BeginAnimation(OpacityProperty, null);
        Stats.Visibility = Visibility.Visible;
        switch (s.Data)
        {
            case SecurityData d:
            {
                var v = TopicViews.Security(d, now);
                Show(SecurityView, v.Stats, v.Summary);
                HourChart.Bars = v.Hours;
                var alerts = NotAcked(v.Alerts, a => a.Id);   // (1.9.1) not the ones acknowledged here a moment ago
                AlertList.ItemsSource = alerts;
                AlertCount.Text = alerts.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                AlertCountPill.Visibility = alerts.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
                NoAlerts.Visibility = alerts.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                SourceList.ItemsSource = v.Sources;
                EventList.ItemsSource = v.Events;
                EventCount.Text = v.Events.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                // (1.6.2) the attacks on your own devices and access points
                MineList.ItemsSource = v.Mine;
                MineCount.Text = v.Mine.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                MineCard.Visibility = v.Mine.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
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
            case SmokeData d:                    // (1.10.0)
            {
                var v = TopicViews.Smoke(d, now);
                Show(SmokeView, v.Stats, v.Summary);
                SmokeList.ItemsSource = v.Rows;
                SmokeRecentList.ItemsSource = v.Recent;
                NoSmokeRecent.Visibility = v.Recent.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                if (d.Detectors.Count == 0) ShowEmpty(TopicIcons.Smoke, "No smoke detector yet", "Smoke, gas and carbon monoxide detectors show here once ZIGMon hears them.");
                break;
            }
            case BatteriesData d:
            {
                var v = TopicViews.Batteries(d, now);
                _batteries = v;
                Show(BatteriesView, v.Stats, v.Summary);
                CritLegend.Text = "≤ " + d.Crit.ToString("0", System.Globalization.CultureInfo.InvariantCulture) + " %";
                WarnLegend.Text = "≤ " + d.Warn.ToString("0", System.Globalization.CultureInfo.InvariantCulture) + " %";
                FillBatteries();
                if (v.Rows.Count == 0) ShowEmpty(TopicIcons.Battery, "No device reports a battery", "Battery devices show here, the lowest first.");
                break;
            }
            case ZigbeeData d when Topic == TopicNames.ZigbeeMap:
            {
                var v = TopicViews.Zigbee(d, now);
                Show(MapView, v.Stats, v.Summary);
                DrawMap(d);
                break;
            }
            case EnergyData d:
            {
                var v = EnergyViews.Build(d, now);
                _energy = v;
                Show(EnergyView, v.Stats, v.Summary);
                EnergyTiles.ItemsSource = v.Tiles;
                FillEnergyDays();
                EnergyDaysAvg.Text = v.DaysAverage;
                EnergyDaysSeg.Visibility = v.HasCost ? Visibility.Visible : Visibility.Collapsed;
                EnergyHeadingList.ItemsSource = v.Heading;
                EnergyHeadingNote.Text = v.HeadingNote;
                EnergyDeviceList.ItemsSource = v.Devices;
                EnergyDevicesMore.Text = v.DevicesMore;
                EnergyDevicesMore.Visibility = v.DevicesMore.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
                EnergySpotChart.Spot = d.Spot;
                EnergySpotChart.Visibility = v.HasSpot ? Visibility.Visible : Visibility.Collapsed;
                EnergySpotNowPill.Visibility = v.HasSpot && v.SpotNow.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
                EnergySpotNow.Text = "now " + v.SpotNow;
                EnergySpotRange.Text = v.HasSpot ? v.SpotRange : "your price";
                EnergyCheapHead.Visibility = v.Cheapest.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
                EnergyCheapList.ItemsSource = v.Cheapest;
                EnergyPriceNote.Text = v.PriceNote;
                EnergyMonthsChart.Bars = v.Months;
                EnergyMonthsChart.Unit = v.HasCost ? d.Currency ?? "" : "kWh";
                EnergyMonthsHead.Text = v.HasCost ? "Twelve months, in money" : "Twelve months";
                EnergyMonthsAvg.Text = v.MonthsAverage;
                EnergyTypicalChart.Bars = v.Typical;
                EnergyTypicalPeak.Text = v.TypicalPeak.Length > 0 ? "the last seven days, hour by hour · " + v.TypicalPeak : "the last seven days, hour by hour";
                if (d.Devices.Count == 0)
                    ShowEmpty(TopicIcons.Coin, "No metered socket or light yet", "Energy and its cost show here once ZIGMon reads a socket's or a light's meter.");
                break;
            }
            case GatewaysData d:
            {
                var v = TopicViews.Gateways(d, now);
                Show(GatewaysView, v.Stats, v.Summary);
                GatewayList.ItemsSource = v.Cards;
                if (v.Cards.Count == 0) ShowEmpty(TopicIcons.Mesh, "No ESP32 gateway in ZIGMon", "The gateways show here once one is added in ZIGMon (Settings → Devices → ESP32 gateways).");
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
                string? focusedPlug = Keyboard.FocusedElement is CheckBox { Tag: string fid } ? fid : null;
                PlugList.ItemsSource = v.Plugs;
                PowerChart.Points = SpanDay.IsChecked == true ? v.Day : v.Hour;
                PriceText.Text = v.PriceLine;
                PricePill.Visibility = v.PriceLine.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
                PlugHint.Text = v.CanSwitch ? "now, by socket · switch from here" : "now, by socket";
                SwitchNoteText.Text = v.SwitchNote;
                SwitchNote.Visibility = v.SwitchNote.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
                if (focusedPlug is not null) RefocusSwitch(focusedPlug); // the keyboard stays on its socket across a refresh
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
            case OfflineData d:
            {
                _offline = d;
                _back.Update(d.Devices, now, BackKeep);
                FillOffline(now);
                break;
            }
            case AlertsData d:
            {
                var v = NativeViews.Alerts(d, now, _focus);
                Show(AlertsView, v.Stats, v.Summary);
                var rows = NotAcked(v.Rows, r => r.Id);   // (1.9.1) not the ones acknowledged here a moment ago
                AlertsList.ItemsSource = rows;
                AlertsCount.Text = rows.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                AlertsPill.Visibility = rows.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
                AllQuiet.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                TimelineList.ItemsSource = v.Timeline;
                NoTimeline.Visibility = v.Timeline.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                HushBanner.Visibility = v.Muted ? Visibility.Visible : Visibility.Collapsed;
                HushText.Text = v.MuteWord;
                UnhushButton.Visibility = v.CanHush ? Visibility.Visible : Visibility.Collapsed;
                HushButton.Visibility = v.CanHush ? Visibility.Visible : Visibility.Collapsed;
                _alertsMuted = v.Muted;
                string note = string.Join("\n", new[] { v.Rows.Any(r => r.Group == "Standing") ? v.AckNote : "", v.HushNote }.Where(x => x.Length > 0));
                AlertsNoteText.Text = note;
                AlertsNote.Visibility = note.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
                if (v.FocusIndex >= 0 && !_focusScrolled) ScrollToRow(AlertsList, v.FocusIndex);
                break;
            }
        }
        UpdatedWords();
        Arrange();
    }

    private IEnumerable<FrameworkElement> Views => new FrameworkElement[]
        { SecurityView, OpeningsView, BatteriesView, ZigbeeView, PowerView, HeatingView, OfflineView, AlertsView, GatewaysView, MapView, EnergyView, SmokeView };

    private void Show(FrameworkElement view, IReadOnlyList<TopicStat> stats, string summary)
    {
        foreach (var v in Views)
            v.Visibility = ReferenceEquals(v, view) ? Visibility.Visible : Visibility.Collapsed;
        var before = _lastStats;
        Stats.ItemsSource = stats;
        _lastStats = stats;
        SummaryText.Text = summary;
        if (before is not null && before.Count == stats.Count) AnimateChangedStats(before, stats);
    }

    /// <summary>A figure that changed since the last answer lifts in softly; the rest stay still (no flicker every refresh).</summary>
    private void AnimateChangedStats(IReadOnlyList<TopicStat> before, IReadOnlyList<TopicStat> now)
    {
        if (!SystemParameters.ClientAreaAnimation) return;
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, () =>
        {
            for (int i = 0; i < now.Count; i++)
            {
                if (before[i].Value == now[i].Value) continue;
                if (Stats.ItemContainerGenerator.ContainerFromIndex(i) is not UIElement c) continue;
                c.BeginAnimation(OpacityProperty, new DoubleAnimation(0.35, 1, TimeSpan.FromMilliseconds(320)) { EasingFunction = new CubicEase { EasingMode = EasingMode.EaseOut } });
            }
        });
    }

    private void UpdatedWords()
    {
        SummaryDot.Visibility = _readAt is null ? Visibility.Collapsed : Visibility.Visible;
        if (_readAt is { } at) UpdatedText.Text = "updated " + TimeText.Ago(at, DateTimeOffset.UtcNow);
        else UpdatedText.Text = "";
        if (_offline is not null && OfflineView.Visibility == Visibility.Visible && _back.Now(DateTimeOffset.UtcNow, BackKeep).Count > 0)
            FillOffline(DateTimeOffset.UtcNow); // a "back online" row goes after a while
    }

    // ---- batteries: All / Low, search ----------------------------------------------------------------------

    private void FillBatteries()
    {
        if (_batteries is not { } v) return;
        string q = BattSearch.Text;
        var rows = NativeViews.FilterBatteries(v.Rows, BattLow.IsChecked == true, q);
        BattAll.Content = "All  " + v.Rows.Count;
        BattLow.Content = "Low  " + v.Rows.Count(r => r.Tone != Tones.Ok);
        BatteryList.ItemsSource = rows;
        BattHead.Text = rows.Count == v.Rows.Count ? "Every battery" : rows.Count + " of " + v.Rows.Count;
        bool none = rows.Count == 0 && v.Rows.Count > 0;
        NoBatteryMatch.Visibility = none ? Visibility.Visible : Visibility.Collapsed;
        NoBatteryMatchText.Text = q.Trim().Length > 0 ? "No battery matches “" + q.Trim() + "”" : "No battery is low - all above the line";
        if (_focus is { } f && !_focusScrolled)
        {
            int i = rows.ToList().FindIndex(r => r.Name == f);
            if (i >= 0) ScrollToRow(BatteryList, i);
        }
    }

    private void OnBatteryFilter(object sender, RoutedEventArgs e) => FillBatteries();
    private void OnBatterySearch(object sender, TextChangedEventArgs e) => FillBatteries();

    // ---- offline: the kinds, search, back online ---------------------------------------------------------------

    private void FillOffline(DateTimeOffset now)
    {
        if (_offline is not { } d) return;
        var v = NativeViews.Offline(d, now, _offlineKind, OfflineSearch.Text, _back.Now(now, BackKeep));
        Show(OfflineView, v.Stats, v.Summary);
        OfflineList.ItemsSource = v.Rows;
        OfflineHead.Text = v.Shown == v.All ? "Offline now" : v.Shown + " of " + v.All;
        AllOnline.Visibility = v.All == 0 && v.Rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        bool none = v.Rows.Count == 0 && v.All > 0;
        NoOfflineMatch.Visibility = none ? Visibility.Visible : Visibility.Collapsed;
        NoOfflineMatchText.Text = "Nothing matches “" + OfflineSearch.Text.Trim() + "”";
        if (!v.Kinds.Any(k => k.Kind == _offlineKind)) _offlineKind = "all";
        string sig = string.Join("|", v.Kinds.Select(k => k.Kind + k.Count)) + "#" + _offlineKind;
        if (KindChips.Tag as string != sig)
        {
            KindChips.Tag = sig;
            KindChips.Children.Clear();
            foreach (var k in v.Kinds)
            {
                var chip = new RadioButton
                {
                    GroupName = "kind", Tag = k.Kind, IsChecked = k.Kind == _offlineKind, Margin = new Thickness(0, 0, 8, 8),
                    Content = k.Word + "  " + k.Count.ToString(System.Globalization.CultureInfo.InvariantCulture),
                };
                chip.SetResourceReference(StyleProperty, "FilterChip");
                AutomationProperties_Name(chip, k.Word);
                chip.Click += (_, _) => { _offlineKind = k.Kind; FillOffline(DateTimeOffset.UtcNow); };
                KindChips.Children.Add(chip);
            }
        }
        if (_focus is { } f && !_focusScrolled)
        {
            int i = v.Rows.ToList().FindIndex(r => r.Name == f);
            if (i >= 0) ScrollToRow(OfflineList, i);
        }
    }

    private static void AutomationProperties_Name(DependencyObject d, string name) =>
        System.Windows.Automation.AutomationProperties.SetName(d, name);

    private void OnOfflineSearch(object sender, TextChangedEventArgs e) => FillOffline(DateTimeOffset.UtcNow);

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

    private void ShowState(string icon, string tone, string title, string body, LockedView? locked)
    {
        foreach (var v in Views) v.Visibility = Visibility.Collapsed;
        Skeleton.Visibility = Visibility.Collapsed;
        Skeleton.BeginAnimation(OpacityProperty, null);
        Stats.Visibility = Visibility.Collapsed;
        StateTile.Background = ToneColors.Brush(tone, 0x1F);
        StateTile.BorderBrush = ToneColors.Brush(tone, 0x59);
        StateIcon.Data = Ui.Geometry(icon);
        StateIcon.Stroke = ToneColors.Brush(tone);
        StateTitle.Text = title;
        StateBody.Text = body.Trim();
        bool perm = locked is { Permission.Length: > 0 };
        PermChip.Visibility = perm ? Visibility.Visible : Visibility.Collapsed;
        PermName.Text = locked?.Permission ?? "";
        PermWhere.Visibility = perm ? Visibility.Visible : Visibility.Collapsed;
        PermWhere.Text = locked?.Where ?? "";
        StateAgain.Visibility = Visibility.Visible;
        StatePanel.Visibility = Visibility.Visible;
        SummaryText.Text = title;
        _shown = null;
    }

    /// <summary>Not allowed here: what to ask the administrator for, by its exact name - and nothing opens the browser.</summary>
    private void ShowLocked(LockedView l)
    {
        ShowState(TopicIconsX.Lock, Tones.Warn, l.Title, l.Body, l);
        SummaryText.Text = l.Permission.Length > 0 ? "needs “" + l.Permission + "”" : "needs a newer ZIGMon";
        SetLive(false, "Not allowed");
    }

    /// <summary>Nothing of this kind in the house: the figures stay, the overview says so.</summary>
    private void ShowEmpty(string icon, string title, string body)
    {
        ShowState(icon, Tones.Info, title, body, null);
        Stats.Visibility = Visibility.Visible;
        StateAgain.Visibility = Visibility.Collapsed;
        _shown = null;
    }

    private void SetLive(bool live, string word = "Live")
    {
        LiveText.Text = live ? "Live" : word;
        var tone = live ? Tones.Ok : word == "Not allowed" ? Tones.Warn : Tones.Muted;
        LivePill.Background = live ? ToneColors.Brush(tone, 0x1F) : word == "Not allowed" ? ToneColors.Brush(tone, 0x1F) : Ui.Brush(Palette.Panel2);
        LivePill.BorderBrush = live ? ToneColors.Brush(tone, 0x59) : word == "Not allowed" ? ToneColors.Brush(tone, 0x59) : Ui.Brush(Palette.Line);
        LiveText.Foreground = live || word == "Not allowed" ? ToneColors.Brush(tone) : Ui.Brush(Palette.TextDim);
        LiveDot.Fill = LiveHalo.Fill = live || word == "Not allowed" ? ToneColors.Brush(tone) : Ui.Brush(Palette.TextDim);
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
        // alerts: the timeline under the list
        AlGap.Width = new GridLength(narrow ? 0 : 14);
        AlRight.Width = narrow ? new GridLength(0) : new GridLength(1, GridUnitType.Star);
        AlSecondRow.Height = narrow ? new GridLength(0.7, GridUnitType.Star) : new GridLength(0);
        Grid.SetColumn(TimelineCard, narrow ? 0 : 2);
        Grid.SetRow(TimelineCard, narrow ? 2 : 1);
        TimelineCard.Margin = new Thickness(0, narrow ? 14 : 0, 0, 0);
        // (1.6.0) the gateways' cards: as many to a row as fit at 380 px or more
        int perRow = Math.Max(1, (int)((w + 14) / (380 + 14)));
        GatewayWidth = Math.Floor((w + 14) / perRow - 14);
        // offline: narrow, the kind's chip goes and the times take less room
        WideRows = w >= 680;
        SideWidth = w >= 680 ? 190 : 140;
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

    private static IEnumerable<T> FindAll<T>(DependencyObject root) where T : DependencyObject
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
        {
            var c = VisualTreeHelper.GetChild(root, i);
            if (c is T t) yield return t;
            foreach (var deeper in FindAll<T>(c)) yield return deeper;
        }
    }

    /// <summary>The row asked for (an alert from the card's Show, a device from the tray) scrolled into view and given the focus.</summary>
    private void ScrollToRow(ItemsControl list, int index)
    {
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, () =>
        {
            if (list.ItemContainerGenerator.ContainerFromIndex(index) is FrameworkElement c)
            {
                c.BringIntoView();
                RowBorder(c)?.Focus();
                _focusScrolled = true;
            }
        });
    }

    /// <summary>A row's own border (named Bd; a battery's is its first): what takes the keyboard's focus.</summary>
    private static Border? RowBorder(DependencyObject container) =>
        FindAll<Border>(container).FirstOrDefault(b => b.Name == "Bd") ?? FindVisual<Border>(container);

    private void RefocusSwitch(string id) =>
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, () =>
        {
            if (FindAll<CheckBox>(PlugList).FirstOrDefault(c => c.Tag as string == id) is { } cb) cb.Focus();
        });

    // ---- what is clicked ------------------------------------------------------------------------------------

    private void OnKeys(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.F5)
        {
            _ = RefreshAsync();
            e.Handled = true;
        }
        else if (Topic == TopicNames.ZigbeeMap && Keyboard.FocusedElement is not TextBox && MapKeys(e.Key)) e.Handled = true;
        else if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
        {
            var box = Topic == TopicNames.Batteries ? BattSearch : Topic == TopicNames.Offline ? OfflineSearch : Topic == TopicNames.ZigbeeMap ? MapFind : null;
            if (box is not null)
            {
                box.Focus();
                box.SelectAll();
                e.Handled = true;
            }
        }
        else if (e.Key == Key.Escape)
        {
            // a search with words in it is cleared first; then the window closes
            if (Keyboard.FocusedElement is TextBox { Text.Length: > 0 } t)
                t.Clear();
            else Close();
            e.Handled = true;
        }
        else if ((e.Key == Key.Down || e.Key == Key.Up) && Keyboard.FocusedElement is TextBox)
        {
            // from the search into the list
            var list = Topic == TopicNames.Batteries ? BatteryList : OfflineList;
            if (list.ItemContainerGenerator.ContainerFromIndex(0) is FrameworkElement c && RowBorder(c) is { } b)
            {
                b.Focusable = true;
                b.Focus();
                e.Handled = true;
            }
        }
    }

    private void OnRefresh(object sender, RoutedEventArgs e) => _ = RefreshAsync();

    private static readonly Dictionary<string, string> Pages = new(StringComparer.Ordinal)
    {
        [TopicNames.Security] = "#events", [TopicNames.Openings] = "#sensors", [TopicNames.Batteries] = "#devices",
        [TopicNames.Zigbee] = "#devices", [TopicNames.Power] = "#plugs", [TopicNames.Heating] = "#heating",
        [TopicNames.Offline] = "#devices", [TopicNames.Alerts] = "#alerts", [TopicNames.Smoke] = "#sensors",
    };

    private void OnOpenZigmon(object sender, RoutedEventArgs e)
    {
        if (!_app.OpenDashboard(Pages.TryGetValue(Topic, out var page) ? page : null)) Say("The browser could not be opened.");
    }

    private void OnShowLink(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string link } && !_app.OpenDashboard(link)) Say("The browser could not be opened.");
    }

    // (1.9.1) acknowledged here: gone from the list at once, the next one moving up under the same button, so a row
    // of them is acknowledged click after click. The ids stay hidden until ZIGMon's list no longer has them (or 2 min).
    private readonly Dictionary<string, DateTimeOffset> _acked = new(StringComparer.Ordinal);

    private bool Acked(string id)
    {
        if (!_acked.TryGetValue(id, out var at)) return false;
        if (DateTimeOffset.UtcNow - at < TimeSpan.FromMinutes(2)) return true;
        _acked.Remove(id);
        return false;
    }

    /// <summary>Rows not acknowledged here; what ZIGMon no longer lists is forgotten.</summary>
    private IReadOnlyList<T> NotAcked<T>(IReadOnlyList<T> rows, Func<T, string> id)
    {
        if (_acked.Count == 0) return rows;
        var listed = new HashSet<string>(rows.Select(id), StringComparer.Ordinal);
        foreach (var k in _acked.Keys.Where(k => !listed.Contains(k)).ToList()) _acked.Remove(k);
        return rows.Where(r => !Acked(id(r))).ToList();
    }

    private void DropRow(ItemsControl? list, string id)
    {
        if (list?.ItemsSource is not System.Collections.IEnumerable src) return;
        var rest = src.Cast<object>().Where(o => o switch { AlertRow a => a.Id != id, SecurityRow r => r.Id != id, _ => true }).ToList();
        list.ItemsSource = rest;
        string n = rest.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
        if (ReferenceEquals(list, AlertsList))
        {
            AlertsCount.Text = n;
            AlertsPill.Visibility = rest.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            AllQuiet.Visibility = rest.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        }
        else if (ReferenceEquals(list, AlertList))
        {
            AlertCount.Text = n;
            AlertCountPill.Visibility = rest.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            NoAlerts.Visibility = rest.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        }
    }

    private async void OnAck(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string id } b) return;
        if (Acked(id)) return;
        _acked[id] = DateTimeOffset.UtcNow;
        DropRow(Ui.FindParent<ItemsControl>(b), id);   // at once: the next alert moves up under the mouse
        var (ok, message) = await _app.AckAlertAsync(id);
        // already gone in ZIGMon (acknowledged elsewhere, or a click that came twice): what was wanted
        if (!ok && !message.Contains("not standing", StringComparison.OrdinalIgnoreCase))
        {
            _acked.Remove(id);
            Say(message);
            await RefreshAsync();   // back in the list, as ZIGMon has it
            return;
        }
        Say("Acknowledged - the alert no longer stands.");
        _ackRefresh.Stop();      // one refresh after the clicks stop, not one per click
        _ackRefresh.Start();
    }

    /// <summary>(1.7.0) The thirty days in money or in kilowatt-hours.</summary>
    private void FillEnergyDays()
    {
        if (_energy is not { } v) return;
        bool cost = v.HasCost && EnergyDaysCost.IsChecked == true;
        EnergyDaysChart.Bars = cost ? v.DaysCost : v.DaysKwh;
        EnergyDaysChart.Unit = cost ? "" : "kWh";
    }

    private void OnEnergyDays(object sender, RoutedEventArgs e) => FillEnergyDays();

    private void OnSpan(object sender, RoutedEventArgs e)
    {
        if (_power is { } v) PowerChart.Points = SpanDay.IsChecked == true ? v.Day : v.Hour;
    }

    // ---- power: a socket switched from here ----------------------------------------------------------------

    private async Task SwitchAsync(string id, bool on, bool byHand, CheckBox? box)
    {
        if (box is not null) box.IsEnabled = false;
        var (ok, message, now) = await _app.SwitchPlugAsync(id, on, byHand);
        if (box is not null)
        {
            box.IsEnabled = true;
            box.IsChecked = ok ? now ?? on : !on;     // refused: the switch goes back to where it was
        }
        Say(message);
        await RefreshAsync();
    }

    private void OnPlugSwitch(object sender, RoutedEventArgs e)
    {
        if (sender is not CheckBox { Tag: string id } cb || !PlugIds.IsValid(id)) return;
        _ = SwitchAsync(id, cb.IsChecked == true, false, cb);
    }


    // ---- alerts: hush ------------------------------------------------------------------------------------------

    private bool _alertsMuted;

    private void OnHushMenu(object sender, RoutedEventArgs e)
    {
        var menu = Menus.New();
        foreach (var c in NativeViews.HushChoices(DateTimeOffset.UtcNow, _alertsMuted))
        {
            var choice = c;
            menu.Items.Add(Menus.Item(c.Words, c.Off ? "\uE767" : "\uE74F", () => _ = HushAsync(choice)));
        }
        menu.PlacementTarget = HushButton;
        menu.Placement = PlacementMode.Bottom;
        menu.IsOpen = true;
    }

    private void OnUnhush(object sender, RoutedEventArgs e) => _ = HushAsync(new HushChoice("Hear them again", null, null, true));

    private async Task HushAsync(HushChoice choice)
    {
        HushButton.IsEnabled = UnhushButton.IsEnabled = false;
        var (ok, message, _) = await _app.HushAsync(choice);
        HushButton.IsEnabled = UnhushButton.IsEnabled = true;
        Say(message);
        if (ok) await RefreshAsync();
    }

    private void Say(string words)
    {
        ToastText.Text = words;
        Toast.Visibility = Visibility.Visible;
        if (SystemParameters.ClientAreaAnimation)
            Toast.BeginAnimation(OpacityProperty, new DoubleAnimation(0, 1, TimeSpan.FromMilliseconds(160)));
        _toastTimer.Stop();
        _toastTimer.Start();
    }
}
