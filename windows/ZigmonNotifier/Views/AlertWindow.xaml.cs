using System;
using System.Linq;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>One alert card. Shown on top without taking the keyboard (unless the user asked for that).</summary>
public partial class AlertWindow : Window, IStackCard
{
    private readonly AppController _app;
    private readonly bool _test;
    private readonly DispatcherTimer _clock;
    private TriggerEvent _event;
    private readonly AutoCloseClock _closeClock = new(DateTimeOffset.UtcNow);
    private int _count = 1;
    private bool _shown;
    /// <summary>(1.5.0) Its source's "closes by itself after" (0 never).</summary>
    private int _closeAfter;

    internal event Action? HeightSettled;

    public string Device => _event.Device;
    public bool IsClosing { get; private set; }

    /// <summary>The scale of the monitor the card goes to (its pixels per unit).</summary>
    internal double TargetScale { get; init; } = 1;

    /// <summary>The height to stack by: the real one once laid out.</summary>
    public double ExpectedHeight => ActualHeight > 0 ? ActualHeight : 156;

    internal AlertWindow(AppController app, TriggerEvent e, bool test, int closeAfter)
    {
        InitializeComponent();
        Ui.ApplyIcon(this);
        _app = app;
        _test = test;
        _closeAfter = closeAfter;
        _event = e;
        Fill();

        _clock = new DispatcherTimer(DispatcherPriority.Background) { Interval = TimeSpan.FromSeconds(1) };
        _clock.Tick += (_, _) => Tick();
        SizeChanged += (_, args) => { if (args.HeightChanged) HeightSettled?.Invoke(); };
        KeyDown += (_, args) =>
        {
            if (args.Key == Key.Escape) { Sounds.Stop(); Dismiss(); args.Handled = true; }
        };
        Closed += (_, _) => _clock.Stop();
        // put the window on its monitor in pixels before it shows, so it takes that monitor's scale
        SourceInitialized += (_, _) => Native.MoveWindow(this, (int)Math.Round(Left * TargetScale), (int)Math.Round(Top * TargetScale));
        // reading it: the auto-close waits, and starts again when the mouse leaves
        MouseEnter += (_, _) => _closeClock.Restart(DateTimeOffset.UtcNow);
        MouseLeave += (_, _) => _closeClock.Restart(DateTimeOffset.UtcNow);
        // (1.8.0) right-click: the sensor's details and name (as ZIGMon allows), Dismiss
        Menus.ForWindow(this, _ => SensorItems(), "_Dismiss", () => { Sounds.Stop(); Dismiss(); });
    }

    private System.Collections.Generic.IEnumerable<System.Windows.Controls.Control> SensorItems()
    {
        _closeClock.Restart(DateTimeOffset.UtcNow);      // reading the menu: the card waits
        if (_alert is not null || _test || _event.Kind == "sms") yield break;
        if (_app.Sensors.FirstOrDefault(s => s.Id == _event.Device) is not { } sensor) yield break;
        foreach (var item in _app.DeviceMenuItems(new DeviceRefOf(sensor.Id, sensor.Name), this)) yield return item;
    }

    internal void Update(TriggerEvent e, int closeAfter)
    {
        _event = e;
        _closeAfter = closeAfter;
        _count++;
        _closeClock.Restart(DateTimeOffset.UtcNow);
        Fill();
    }

    /// <summary>(1.4.7) A standing alert of ZIGMon's (an evil twin of the Wi-Fi, ...): its card, with Show.</summary>
    private AlertCardView? _alert;

    private void Fill()
    {
        _alert = AlertCards.For(_event, _app.Address);
        if (_alert is { } a) { FillAlert(a); return; }
        var style = KindStyle.For(_event.Kind);
        // a sensor going quiet again is good news: green; else the kind's own colour
        bool clearing = _event.Kind != SensorKinds.Button && _event.Active == false;
        string accent = clearing ? Palette.Ok : style.Accent;

        Stripe.Background = Ui.Brush(accent);
        Tile.Background = Ui.Brush(accent, 0x1F);
        Tile.BorderBrush = Ui.Brush(accent, 0x59);
        Pulse.BorderBrush = Ui.Brush(accent);
        KindIcon.Stroke = Ui.Brush(accent);
        KindIcon.Data = Ui.Geometry(style.IconPath);
        Headline.Foreground = Ui.Brush(accent);

        // everything below is plain text from the server, cleaned by the core; never markup
        Headline.Text = _test ? "Test alert" : style.Headline(_event.What, _event.Active);
        KindLabel.Text = "· " + style.Label;
        SensorName.Text = _event.Name;
        CountText.Text = "×" + _count.ToString(System.Globalization.CultureInfo.InvariantCulture);
        CountBadge.Visibility = _count > 1 ? Visibility.Visible : Visibility.Collapsed;
        Title = "ZIGMon: " + _event.Name + " – " + Headline.Text;
        MuteButton.IsEnabled = !_test;
        OpenButton.IsEnabled = _app.Address is not null;
        Tick();
    }

    private void FillAlert(AlertCardView a)
    {
        Stripe.Background = Ui.Brush(a.Accent);
        Tile.Background = Ui.Brush(a.Accent, 0x1F);
        Tile.BorderBrush = Ui.Brush(a.Accent, 0x59);
        Pulse.BorderBrush = Ui.Brush(a.Accent);
        KindIcon.Stroke = Ui.Brush(a.Accent);
        KindIcon.Data = Ui.Geometry(Icons.Shield);
        Headline.Foreground = Ui.Brush(a.Accent);
        Headline.Text = a.Label;
        KindLabel.Text = "· Security";
        SensorName.Text = a.Headline;
        AlertText.Text = a.Text;
        AlertText.Visibility = Visibility.Visible;
        AlertText.ToolTip = a.Text;
        CountBadge.Visibility = Visibility.Collapsed;
        Title = "ZIGMon: " + a.Headline;
        OpenWords.Text = "Show";
        OpenButton.ToolTip = "Show this alert in the Alerts window";
        OpenButton.IsEnabled = true;
        MuteButton.Visibility = Visibility.Collapsed; // no sensor behind it to mute
        Tick();
    }

    private void Tick()
    {
        var now = DateTimeOffset.UtcNow;
        string when = TimeText.Ago(_event.At, now);
        if (_alert is not null)
            Meta.Text = "ZIGMon · " + when;
        else if (_test && _event.Kind == SensorKinds.Test)
            Meta.Text = (string.IsNullOrEmpty(_event.What) ? "Sent from ZIGMon" : _event.What) + " · " + when;
        else if (_test) Meta.Text = "This is how alerts will look · " + when;
        else Meta.Text = string.IsNullOrEmpty(_event.Room) ? when : _event.Room + " · " + when;

        // Settings → Alerts → Pop-up window → "Close by itself after" (the same clock as the SMS cards')
        // (1.5.0) or its sensor's / its kind's own
        if (_closeClock.ShouldClose(now, _closeAfter, AutoCloseClock.AlertHold(IsMouseOver))) Dismiss();
    }

    // ---- showing, moving, leaving --------------------------------------------------------

    internal void Appear(double left, double top, bool takeFocus)
    {
        CardMotion.SlideIn(this, Root, left, top, takeFocus);
        _shown = true;
        _closeClock.Restart(DateTimeOffset.UtcNow);
        _clock.Start();
        Attention(takeFocus);
    }

    public void MoveTo(double left, double top) => CardMotion.MoveTo(this, _shown, left, top);

    /// <summary>Flash the taskbar button, pulse the ring, and take the focus when that is wanted.</summary>
    internal void Attention(bool takeFocus)
    {
        Native.Flash(this);
        CardMotion.Pulse(Pulse, PulseScale, 1.35);
        if (takeFocus)
        {
            Activate();
            Topmost = true;
        }
    }

    public void Dismiss()
    {
        if (IsClosing) return;
        IsClosing = true;
        _clock.Stop();
        CardMotion.SlideOut(this, Root);
    }

    private void OnDismiss(object sender, RoutedEventArgs e)
    {
        Sounds.Stop();
        Dismiss();
    }

    private void OnMute(object sender, RoutedEventArgs e)
    {
        Sounds.Stop();
        if (!_test) _app.Mute(_event.Device, TimeSpan.FromHours(1));
        Dismiss();
    }

    private void OnOpen(object sender, RoutedEventArgs e)
    {
        Sounds.Stop();
        if (_alert is { } a) _app.ShowAlertsWindow(a.AlertId); // Show: that alert in the app's Alerts window, never the browser
        else _app.OpenDashboard();
        Dismiss();
    }
}
