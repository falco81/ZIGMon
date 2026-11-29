using System;
using System.Windows;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier;

/// <summary>
/// (1.4.2) A window remembers where it was: its size, its position, maximised or not, and on which
/// monitor - across several monitors of different scales. The rules are <see cref="WindowPlacement"/>'s
/// (the Core, tested); this only reads and sets the window. Saved under its name in settings.json,
/// a moment after it is moved or resized, and when it closes. The pop-up cards (alerts, SMS) are not
/// placed here: they follow the monitor chosen in Settings → Alerts.
/// </summary>
internal sealed class WindowPlacer
{
    private static readonly TimeSpan Quiet = TimeSpan.FromMilliseconds(700);

    private readonly Window _w;
    private readonly string _name;
    private readonly AppController _app;
    private readonly DispatcherTimer _later;
    private PixelRect? _normal;
    private bool _placing;
    /// <summary>(1.4.3) Settings' "Reset window positions" came: nothing is saved until the window is moved or resized.</summary>
    private bool _forgotten;

    private WindowPlacer(Window w, string name, AppController app)
    {
        _w = w;
        _name = name;
        _app = app;
        _later = new DispatcherTimer(DispatcherPriority.Background, w.Dispatcher) { Interval = Quiet };
        _later.Tick += (_, _) => { _later.Stop(); Save(); };
        // a place kept: the window opens there, not where its XAML centres it
        if (app.Settings.Windows.ContainsKey(name)) w.WindowStartupLocation = WindowStartupLocation.Manual;
        w.SourceInitialized += (_, _) => Restore();
        w.LocationChanged += (_, _) => Changed();
        w.SizeChanged += (_, _) => Changed();
        w.StateChanged += (_, _) => Changed();
        w.Closing += (_, _) => { _later.Stop(); if (!_forgotten) Save(); };
        app.WindowPlacesReset += OnReset;
        w.Closed += (_, _) => app.WindowPlacesReset -= OnReset;
    }

    private void OnReset()
    {
        _later.Stop();
        _forgotten = true;
        _normal = null;
    }

    /// <summary>Call in the window's constructor, before it is shown.</summary>
    public static void Attach(Window w, string name, AppController app) => _ = new WindowPlacer(w, name, app);

    /// <summary>A window that sizes itself (SizeToContent) or cannot be resized keeps its size: only its corner is placed.</summary>
    private bool PositionOnly => _w.SizeToContent != SizeToContent.Manual || _w.ResizeMode is ResizeMode.NoResize or ResizeMode.CanMinimize;

    private void Restore()
    {
        if (!_app.Settings.Windows.TryGetValue(_name, out var saved)) return;
        var monitors = Native.Monitors();
        var cursor = Native.CursorPosition();
        var now = Native.WindowRect(_w);
        var r = WindowPlacement.Restore(saved, monitors, _w.MinWidth, _w.MinHeight, cursor.X, cursor.Y, PositionOnly, now?.Width, now?.Height);
        if (r is null) return;
        _placing = true;
        try
        {
            Native.PlaceWindow(_w, r.Bounds, size: !PositionOnly);
            _normal = Native.WindowRect(_w) ?? r.Bounds;
            // maximised on the monitor it was kept on: the window is on it now
            if (r.Maximized && !PositionOnly) _w.WindowState = WindowState.Maximized;
        }
        finally
        {
            _placing = false;
        }
    }

    private void Changed()
    {
        if (_placing || !_w.IsLoaded) return;
        _forgotten = false; // moved after the reset: kept again
        if (_w.WindowState == WindowState.Normal && Native.WindowRect(_w) is { } r) _normal = r;
        _later.Stop();
        _later.Start();
    }

    private void Save()
    {
        try
        {
            var actual = Native.WindowRect(_w);
            if (actual is null) return;
            var state = _w.WindowState switch
            {
                WindowState.Maximized => PlaceState.Maximized,
                WindowState.Minimized => PlaceState.Minimized,
                _ => PlaceState.Normal,
            };
            var normal = state == PlaceState.Normal ? actual.Value : _normal ?? FromRestoreBounds() ?? actual.Value;
            _app.Settings.Windows.TryGetValue(_name, out var previous);
            var place = WindowPlacement.Capture(normal, actual.Value, state, Native.Monitors(), previous);
            if (place is null || ReferenceEquals(place, previous) || Same(place, previous)) return;
            _app.Settings.Windows[_name] = place;
            _app.Save();
        }
        catch (Exception ex)
        {
            AppController.Log("window place: " + ex.GetType().Name);
        }
    }

    /// <summary>WPF's restore bounds (WPF units) in pixels, at the window's own DPI.</summary>
    private PixelRect? FromRestoreBounds()
    {
        var b = _w.RestoreBounds;
        if (b.IsEmpty || b.Width <= 0 || b.Height <= 0) return null;
        double k = System.Windows.Media.VisualTreeHelper.GetDpi(_w).DpiScaleX;
        return new PixelRect((int)Math.Round(b.Left * k), (int)Math.Round(b.Top * k), (int)Math.Round(b.Right * k), (int)Math.Round(b.Bottom * k));
    }

    private static bool Same(WindowPlace a, WindowPlace? b) => b is not null
        && a.Left == b.Left && a.Top == b.Top && a.Width == b.Width && a.Height == b.Height && a.Maximized == b.Maximized
        && a.Monitor == b.Monitor && a.Work == b.Work && Math.Abs(a.Scale - b.Scale) < 0.001;
}
