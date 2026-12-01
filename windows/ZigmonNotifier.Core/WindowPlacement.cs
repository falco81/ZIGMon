using System;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core;

/// <summary>
/// (1.4.2) Where a window was, kept in settings.json under "windows" by the window's name: its normal
/// bounds in screen pixels (the restore bounds while maximised), whether it was maximised, and the
/// monitor it was on - its device name, its work area then and its scale (1.0 = 96 DPI).
/// </summary>
public sealed class WindowPlace
{
    public int Left { get; set; }
    public int Top { get; set; }
    public int Width { get; set; }
    public int Height { get; set; }
    public bool Maximized { get; set; }
    /// <summary>\\.\DISPLAY2, as Windows names it.</summary>
    public string? Monitor { get; set; }
    public int WorkLeft { get; set; }
    public int WorkTop { get; set; }
    public int WorkRight { get; set; }
    public int WorkBottom { get; set; }
    /// <summary>The monitor's scale when it was saved: 1.0 at 96 DPI, 1.5 at 144.</summary>
    public double Scale { get; set; } = 1;

    [System.Text.Json.Serialization.JsonIgnore] public PixelRect Bounds => new(Left, Top, Left + Width, Top + Height);
    [System.Text.Json.Serialization.JsonIgnore] public PixelRect Work => new(WorkLeft, WorkTop, WorkRight, WorkBottom);

    public WindowPlace Copy() => (WindowPlace)MemberwiseClone();

    /// <summary>A copy that makes sense, or null: sizes 1..100000 px, coordinates within a million, a scale 0.5..8.</summary>
    public WindowPlace? Sane()
    {
        static bool Coord(int v) => v is > -1_000_000 and < 1_000_000;
        if (Width is < 1 or > 100_000 || Height is < 1 or > 100_000) return null;
        if (!Coord(Left) || !Coord(Top) || !Coord(WorkLeft) || !Coord(WorkTop) || !Coord(WorkRight) || !Coord(WorkBottom)) return null;
        var c = Copy();
        c.Monitor = NotifierSettings.CleanMonitor(Monitor);
        if (!double.IsFinite(Scale) || Scale < 0.5 || Scale > 8) c.Scale = 1;
        if (c.WorkRight <= c.WorkLeft || c.WorkBottom <= c.WorkTop) c.WorkLeft = c.WorkTop = c.WorkRight = c.WorkBottom = 0;
        return c;
    }
}

/// <summary>A window's state as WPF has it.</summary>
public enum PlaceState { Normal, Maximized, Minimized }

/// <summary>Where to put a window: its normal bounds in screen pixels, maximised or not, on which monitor.</summary>
public sealed record PlaceResult(PixelRect Bounds, bool Maximized, MonitorInfo Monitor, bool Moved);

/// <summary>
/// (1.4.2) The windows remember where they were - across several monitors of different scales. Pure: the
/// monitors are handed in (Native.Monitors() in the app, a list in the tests), so every rule is tested.
/// </summary>
public static class WindowPlacement
{
    /// <summary>A window less visible than this (of its area, on the monitors' work areas) is "mostly off-screen".</summary>
    public const double MostlyVisible = 0.5;
    /// <summary>How much of the title bar must be on a screen to be caught with the mouse.</summary>
    public const int GripPixels = 40;
    /// <summary>The names the windows are kept under. (1.4.4: the Alert settings window, "alertSettings", is part of
    /// Settings now; a place an older version kept under that name is left as it is and goes with Reset.)</summary>
    public const string Messages = "messages", Contacts = "contacts",
        Sensors = "sensors", Connection = "connection", Settings = "settings", Remote = "remote";
    public const int MaxWindows = 48; // (1.4.7) the topic windows and a remote per TV each keep their own place

    /// <summary>
    /// What to keep of a window now, or <paramref name="previous"/> (unchanged) when it is minimised -
    /// a minimised window is never saved. <paramref name="normal"/> is the normal bounds (the restore
    /// bounds while maximised), <paramref name="actual"/> where the window is now (it decides the
    /// monitor: a maximised window is kept on the monitor it is maximised on).
    /// </summary>
    public static WindowPlace? Capture(PixelRect normal, PixelRect actual, PlaceState state, IReadOnlyList<MonitorInfo> monitors,
        WindowPlace? previous = null)
    {
        if (state == PlaceState.Minimized) return previous;
        if (normal.Width <= 0 || normal.Height <= 0) return previous;
        var mon = Best(monitors, actual.Width > 0 && actual.Height > 0 ? actual : normal);
        if (mon is null)
            return new WindowPlace { Left = normal.Left, Top = normal.Top, Width = normal.Width, Height = normal.Height,
                Maximized = state == PlaceState.Maximized, Scale = 1 };
        var n = normal;
        // maximised on a monitor its restore bounds are not on (Win+Shift+arrow): those bounds go along with it
        if (state == PlaceState.Maximized && Overlap(n, mon.Work) == 0) n = Clamp(Center(n, mon.Work), mon.Work);
        return new WindowPlace
        {
            Left = n.Left, Top = n.Top, Width = n.Width, Height = n.Height, Maximized = state == PlaceState.Maximized,
            Monitor = mon.Device, WorkLeft = mon.Work.Left, WorkTop = mon.Work.Top, WorkRight = mon.Work.Right, WorkBottom = mon.Work.Bottom,
            Scale = mon.Scale > 0 ? mon.Scale : 1,
        };
    }

    /// <summary>The monitor a place was kept on, if it is still connected: by device name, else by its work area.</summary>
    public static MonitorInfo? Match(WindowPlace p, IReadOnlyList<MonitorInfo> monitors)
    {
        if (!string.IsNullOrEmpty(p.Monitor))
        {
            var byName = monitors.FirstOrDefault(m => string.Equals(m.Device, p.Monitor, StringComparison.OrdinalIgnoreCase));
            if (byName is not null) return byName;
        }
        if (p.WorkRight > p.WorkLeft && p.WorkBottom > p.WorkTop)
            return monitors.FirstOrDefault(m => m.Work == p.Work);
        return null;
    }

    /// <summary>
    /// Where a window goes when it opens, or null (no place kept, or no monitor: it opens where its XAML says).
    /// <list type="bullet">
    /// <item>Its monitor still connected: the same place there - moved with the monitor's work area, and
    /// scaled when the monitor's scale changed, so it keeps its size in WPF units.</item>
    /// <item>The monitor gone, or the place mostly off-screen (less than half on the screens, or the title
    /// bar out of reach): on the monitor under the cursor (when given) or the primary one, clamped fully
    /// inside its work area, its size kept in WPF units when it fits.</item>
    /// <item>Never smaller than <paramref name="minWidth"/> × <paramref name="minHeight"/> (WPF units).</item>
    /// <item><paramref name="positionOnly"/> (a window that sizes itself): only the top-left corner is placed.</item>
    /// </list>
    /// </summary>
    public static PlaceResult? Restore(WindowPlace? saved, IReadOnlyList<MonitorInfo> monitors, double minWidth, double minHeight,
        int? cursorX = null, int? cursorY = null, bool positionOnly = false, int? currentWidth = null, int? currentHeight = null)
    {
        var p = saved?.Sane();
        if (p is null || monitors.Count == 0) return null;
        double savedScale = p.Scale > 0 ? p.Scale : 1;
        var mon = Match(p, monitors);
        if (mon is not null)
        {
            double ratio = mon.Scale / savedScale;
            var work0 = p.Work.Width > 0 ? p.Work : mon.Work;
            int left = mon.Work.Left + (int)Math.Round((p.Left - work0.Left) * ratio);
            int top = mon.Work.Top + (int)Math.Round((p.Top - work0.Top) * ratio);
            var (w, h) = Size(p, ratio, mon, minWidth, minHeight, positionOnly, currentWidth, currentHeight);
            var r = new PixelRect(left, top, left + w, top + h);
            if (OnScreen(r, monitors))
            {
                // larger than its monitor now (a smaller resolution): it fits it
                if (r.Width > mon.Work.Width || r.Height > mon.Work.Height) r = Clamp(r, mon.Work);
                return new PlaceResult(r, p.Maximized, mon, false);
            }
        }
        var target = Under(monitors, cursorX, cursorY) ?? Primary(monitors);
        double k = target.Scale / savedScale;
        var (tw, th) = Size(p, k, target, minWidth, minHeight, positionOnly, currentWidth, currentHeight);
        // as far into its work area as it was into the old one, then fully inside
        var from = p.Work.Width > 0 ? p.Work : new PixelRect(p.Left, p.Top, p.Left + 1, p.Top + 1);
        int tl = target.Work.Left + (int)Math.Round((p.Left - from.Left) * k);
        int tt = target.Work.Top + (int)Math.Round((p.Top - from.Top) * k);
        var moved = Clamp(new PixelRect(tl, tt, tl + tw, tt + th), target.Work);
        return new PlaceResult(moved, p.Maximized, target, true);
    }

    private static (int W, int H) Size(WindowPlace p, double ratio, MonitorInfo mon, double minWidth, double minHeight,
        bool positionOnly, int? currentWidth, int? currentHeight)
    {
        if (positionOnly && currentWidth is > 0 && currentHeight is > 0) return (currentWidth.Value, currentHeight.Value);
        int w = (int)Math.Round(p.Width * ratio), h = (int)Math.Round(p.Height * ratio);
        int minW = (int)Math.Ceiling(Math.Max(0, minWidth) * mon.Scale), minH = (int)Math.Ceiling(Math.Max(0, minHeight) * mon.Scale);
        return (Math.Max(w, minW), Math.Max(h, minH));
    }

    /// <summary>At least half of it on the monitors' work areas, and enough of its title bar to catch.</summary>
    public static bool OnScreen(PixelRect r, IReadOnlyList<MonitorInfo> monitors)
    {
        long area = (long)r.Width * r.Height;
        if (area <= 0) return false;
        long seen = monitors.Sum(m => Overlap(r, m.Work));   // work areas never overlap one another
        if (seen < area * MostlyVisible) return false;
        var grip = new PixelRect(r.Left, r.Top, r.Right, r.Top + Math.Min(GripPixels, r.Height));
        long gripSeen = monitors.Sum(m => Overlap(grip, m.Work));
        return gripSeen >= (long)Math.Min(GripPixels * 3, grip.Width) * grip.Height / 2;
    }

    /// <summary>Moved (and, larger than it, shrunk) so it lies fully inside <paramref name="work"/>.</summary>
    public static PixelRect Clamp(PixelRect r, PixelRect work)
    {
        int w = Math.Min(r.Width, work.Width), h = Math.Min(r.Height, work.Height);
        int left = Math.Clamp(r.Left, work.Left, work.Right - w);
        int top = Math.Clamp(r.Top, work.Top, work.Bottom - h);
        return new PixelRect(left, top, left + w, top + h);
    }

    private static PixelRect Center(PixelRect r, PixelRect work)
    {
        int left = work.Left + (work.Width - r.Width) / 2, top = work.Top + (work.Height - r.Height) / 2;
        return new PixelRect(left, top, left + r.Width, top + r.Height);
    }

    public static long Overlap(PixelRect a, PixelRect b)
    {
        long w = Math.Min(a.Right, b.Right) - Math.Max(a.Left, b.Left);
        long h = Math.Min(a.Bottom, b.Bottom) - Math.Max(a.Top, b.Top);
        return w > 0 && h > 0 ? w * h : 0;
    }

    /// <summary>The monitor a rectangle is most on (its whole bounds, as Windows' MonitorFromRect has it).</summary>
    public static MonitorInfo? Best(IReadOnlyList<MonitorInfo> monitors, PixelRect r)
    {
        if (monitors.Count == 0) return null;
        var best = monitors.OrderByDescending(m => Overlap(r, m.Bounds)).First();
        if (Overlap(r, best.Bounds) > 0) return best;
        int cx = r.Left + r.Width / 2, cy = r.Top + r.Height / 2;
        return monitors.OrderBy(m => Distance(m.Bounds, cx, cy)).First();
    }

    private static long Distance(PixelRect b, int x, int y)
    {
        long dx = x < b.Left ? b.Left - x : x >= b.Right ? x - b.Right + 1 : 0;
        long dy = y < b.Top ? b.Top - y : y >= b.Bottom ? y - b.Bottom + 1 : 0;
        return dx * dx + dy * dy;
    }

    private static MonitorInfo Primary(IReadOnlyList<MonitorInfo> monitors) => monitors.FirstOrDefault(m => m.Primary) ?? monitors[0];

    private static MonitorInfo? Under(IReadOnlyList<MonitorInfo> monitors, int? x, int? y) =>
        x is { } cx && y is { } cy ? monitors.FirstOrDefault(m => m.Bounds.Contains(cx, cy)) : null;

    /// <summary>The places kept, put in order: known names, sane values, at most <see cref="MaxWindows"/>.</summary>
    public static Dictionary<string, WindowPlace> Sanitize(Dictionary<string, WindowPlace>? places)
    {
        var outMap = new Dictionary<string, WindowPlace>(StringComparer.Ordinal);
        foreach (var (name, place) in places ?? new())
        {
            if (outMap.Count >= MaxWindows) break;
            string key = SafeText.Identifier(name, 40);
            if (key.Length == 0 || !key.All(char.IsAsciiLetterOrDigit) || place is null) continue;
            if (place.Sane() is { } ok) outMap[key] = ok;
        }
        return outMap;
    }

    /// <summary>(1.4.3) Settings' "Reset window positions": every window opens where its XAML puts it again.
    /// Returns how many places were forgotten.</summary>
    public static int Forget(Dictionary<string, WindowPlace> places)
    {
        int n = places.Count;
        places.Clear();
        return n;
    }
}
