using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.6.0) The Zigbee network drawn as a map: the coordinator glowing in the middle, the routers round it, every device by
/// the one it talks through, each link coloured by its quality. The wheel zooms where the mouse is, a drag of the
/// background moves the map, a drag of a device moves the device (kept: <see cref="NodesMoved"/>); Ctrl+click and a Shift box pick several, dragged together, a click picks one
/// (<see cref="Picked"/>), a double-click of the background fits the whole network. Drawn in one pass (no element per
/// device), so a few hundred devices cost nothing; nothing runs while the map is still.
/// </summary>
public sealed class ZigbeeMapCanvas : FrameworkElement
{
    private List<MapNode> _nodes = new();
    private List<MapLink> _links = new();
    private Dictionary<string, MapNode> _byId = new(StringComparer.Ordinal);
    private double _zoom = 1, _cx, _cy;
    private MapNode? _hover, _picked, _drag;
    private HashSet<string> _lit = new(StringComparer.Ordinal);
    private Point _down, _last;
    private bool _panning, _moved;
    private string _find = "";
    private readonly DispatcherTimer _anim;
    private (double Z, double X, double Y) _from, _to;
    private DateTime _animStart;
    private readonly Dictionary<(string, double, int), FormattedText> _texts = new();

    /// <summary>Devices dropped somewhere new (map units): the one dragged, or the whole set picked together.</summary>
    public event Action<IReadOnlyList<MapNode>>? NodesMoved;
    /// <summary>The view moved or zoomed by hand (zoom, centre).</summary>
    public event Action<double, double, double>? ViewChanged;
    /// <summary>A device clicked (or nothing: null).</summary>
    public event Action<MapNode?>? Picked;

    public double Zoom => _zoom;
    public double CenterX => _cx;
    public double CenterY => _cy;
    public MapNode? PickedNode => _picked;

    static readonly Brush Bg = Frozen(new SolidColorBrush(Color.FromRgb(0x0B, 0x0F, 0x15)));
    static readonly Brush Dot = Frozen(new SolidColorBrush(Color.FromArgb(0x26, 0x8B, 0x94, 0xA3)));
    static readonly Brush SelFill = Frozen(new SolidColorBrush(Color.FromArgb(0x30, 0x4C, 0x9A, 0xFF)));
    static readonly Pen SelPen = Frozen(new Pen(Frozen(new SolidColorBrush(Color.FromArgb(0xF0, 0x6C, 0xB4, 0xFF))), 2));
    static readonly Brush BandFill = Frozen(new SolidColorBrush(Color.FromArgb(0x1E, 0x4C, 0x9A, 0xFF)));
    static readonly Pen BandPen = Frozen(new Pen(Frozen(new SolidColorBrush(Color.FromArgb(0xB0, 0x6C, 0xB4, 0xFF))), 1.2));
    static readonly Typeface Face = new(new FontFamily("Segoe UI Variable Text, Segoe UI"), FontStyles.Normal, FontWeights.SemiBold, FontStretches.Normal);
    static readonly Typeface FaceThin = new(new FontFamily("Segoe UI Variable Text, Segoe UI"), FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);
    static readonly Typeface Glyphs = new(new FontFamily("Segoe Fluent Icons, Segoe MDL2 Assets"), FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);

    public ZigbeeMapCanvas()
    {
        Focusable = true;
        FocusVisualStyle = null;
        ClipToBounds = true;
        Cursor = Cursors.Arrow;
        _anim = new DispatcherTimer(DispatcherPriority.Render) { Interval = TimeSpan.FromMilliseconds(15) };
        _anim.Tick += (_, _) => Step();
        Unloaded += (_, _) => _anim.Stop();
    }

    private static T Frozen<T>(T f) where T : Freezable { f.Freeze(); return f; }

    // ---- data and view ---------------------------------------------------------------------------------------

    /// <summary>The network, laid out already (positions in the nodes). A device kept picked stays picked.</summary>
    public void SetData(List<MapNode> nodes, List<MapLink> links)
    {
        if (_drag is not null || _banding) return;   // not while a device is held or a box drawn: the next answer brings it
        _nodes = nodes;
        _links = links;
        _byId = nodes.ToDictionary(n => n.Id, StringComparer.Ordinal);
        _picked = _picked is not null && _byId.TryGetValue(_picked.Id, out var p) ? p : null;
        _hover = _hover is not null && _byId.TryGetValue(_hover.Id, out var h) ? h : null;
        int had = _sel.Count;
        _sel.IntersectWith(_byId.Keys);   // a device gone from the network leaves the set
        if (_sel.Count != had) SelectionChanged?.Invoke(_sel.Count);
        Relight();
        InvalidateVisual();
    }

    public IReadOnlyList<MapNode> Nodes => _nodes;

    public void SetView(double zoom, double cx, double cy)
    {
        _anim.Stop();
        _zoom = Math.Clamp(zoom, ZigbeeMapModel.MinZoom, ZigbeeMapModel.MaxZoom);
        _cx = cx;
        _cy = cy;
        InvalidateVisual();
    }

    /// <summary>The whole network in the window (animated unless <paramref name="now"/>).</summary>
    public void FitAll(bool now = false)
    {
        if (ActualWidth <= 0 || ActualHeight <= 0) return;
        var (z, x, y) = ZigbeeMapModel.Fit(_nodes, ActualWidth, ActualHeight);
        GoTo(z, x, y, now);
    }

    /// <summary>A device in the middle, picked (the search).</summary>
    public void Show(MapNode n)
    {
        _picked = n;
        Relight();
        GoTo(Math.Max(_zoom, 1.1), n.X, n.Y, false);
        Picked?.Invoke(n);
    }

    public void ZoomBy(double f) => ZoomAt(new Point(ActualWidth / 2, ActualHeight / 2), f, true);

    /// <summary>Names that hold these letters light up; the rest dims.</summary>
    public string Find
    {
        get => _find;
        set { _find = (value ?? "").Trim(); InvalidateVisual(); }
    }

    private void GoTo(double z, double x, double y, bool now)
    {
        z = Math.Clamp(z, ZigbeeMapModel.MinZoom, ZigbeeMapModel.MaxZoom);
        if (now || !SystemParameters.ClientAreaAnimation)
        {
            _anim.Stop();
            (_zoom, _cx, _cy) = (z, x, y);
            InvalidateVisual();
            ViewChanged?.Invoke(_zoom, _cx, _cy);
            return;
        }
        _from = (_zoom, _cx, _cy);
        _to = (z, x, y);
        _animStart = DateTime.UtcNow;
        _anim.Start();
    }

    private void Step()
    {
        double t = Math.Min(1, (DateTime.UtcNow - _animStart).TotalMilliseconds / 380);
        double e = 1 - Math.Pow(1 - t, 3);
        // the zoom eases on a log scale, so it feels even in and out
        _zoom = Math.Exp(Math.Log(_from.Z) + (Math.Log(_to.Z) - Math.Log(_from.Z)) * e);
        _cx = _from.X + (_to.X - _from.X) * e;
        _cy = _from.Y + (_to.Y - _from.Y) * e;
        InvalidateVisual();
        if (t >= 1)
        {
            _anim.Stop();
            ViewChanged?.Invoke(_zoom, _cx, _cy);
        }
    }

    private Point ToScreen(double x, double y) => new((x - _cx) * _zoom + ActualWidth / 2, (y - _cy) * _zoom + ActualHeight / 2);
    private Point ToMap(Point s) => new((s.X - ActualWidth / 2) / _zoom + _cx, (s.Y - ActualHeight / 2) / _zoom + _cy);

    private static double Radius(MapNode n) => n.Role switch { "coordinator" => 22, "router" => 15, _ => 9 };

    /// <summary>(1.8.0) The device at a point of the canvas (for its right-click menu, its details), or null.</summary>
    public MapNode? NodeAt(Point s) => HitTest(s) is { Placeholder: false } n ? n : null;

    private MapNode? HitTest(Point s)
    {
        for (int i = _nodes.Count - 1; i >= 0; i--)
        {
            var n = _nodes[i];
            var p = ToScreen(n.X, n.Y);
            double r = Math.Max(8, Radius(n) * Math.Clamp(_zoom, 0.6, 1.6)) + 5;
            if ((p - s).LengthSquared <= r * r) return n;
        }
        return null;
    }

    /// <summary>The highlight: the way from the device under the mouse (or the picked one) to the coordinator.</summary>
    private void Relight()
    {
        var focus = _hover ?? _picked;
        _lit = focus is null ? new HashSet<string>(StringComparer.Ordinal) : ZigbeeMapModel.PathUp(focus.Id, _links).ToHashSet(StringComparer.Ordinal);
        if (focus is not null)
            foreach (var l in _links)
                if (l.To == focus.Id) _lit.Add(l.From);   // and its own children
    }

    // ---- the mouse ---------------------------------------------------------------------------------------------

    protected override void OnMouseWheel(MouseWheelEventArgs e)
    {
        ZoomAt(e.GetPosition(this), Math.Pow(1.0018, e.Delta), false);
        e.Handled = true;
    }

    private void ZoomAt(Point s, double f, bool animate)
    {
        double z = Math.Clamp(_zoom * f, ZigbeeMapModel.MinZoom, ZigbeeMapModel.MaxZoom);
        var m = ToMap(s);
        // the point under the mouse stays under it
        double cx = m.X - (s.X - ActualWidth / 2) / z, cy = m.Y - (s.Y - ActualHeight / 2) / z;
        if (animate) GoTo(z, cx, cy, false);
        else
        {
            _anim.Stop();
            (_zoom, _cx, _cy) = (z, cx, cy);
            InvalidateVisual();
            ViewChanged?.Invoke(_zoom, _cx, _cy);
        }
    }

    // (1.6.1) more than one device at a time: Ctrl+click adds or takes one away, a box drawn with Shift picks every
    // device in it (with what was picked before), a drag of a picked device moves the whole set
    private readonly HashSet<string> _sel = new(StringComparer.Ordinal);
    private bool _banding;
    private Rect _band;
    private List<(MapNode N, double X, double Y)> _carry = new();

    /// <summary>The devices picked together (Ctrl+click, a Shift box).</summary>
    public IReadOnlyCollection<string> Selected => _sel;
    /// <summary>The set changed (how many are picked).</summary>
    public event Action<int>? SelectionChanged;

    public bool ClearSelection()
    {
        if (_sel.Count == 0) return false;
        _sel.Clear();
        SelectionChanged?.Invoke(0);
        InvalidateVisual();
        return true;
    }

    public void SelectAll()
    {
        foreach (var n in _nodes) _sel.Add(n.Id);
        SelectionChanged?.Invoke(_sel.Count);
        InvalidateVisual();
    }

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        Focus();
        _down = _last = e.GetPosition(this);
        _moved = false;
        _anim.Stop();
        var mods = Keyboard.Modifiers;
        var hit = HitTest(_down);
        if (e.ClickCount == 2 && hit is null && mods == ModifierKeys.None)
        {
            FitAll();
            e.Handled = true;
            return;
        }
        if (hit is not null && mods.HasFlag(ModifierKeys.Control))
        {
            // Ctrl+click: in the set or out of it
            if (!_sel.Remove(hit.Id)) _sel.Add(hit.Id);
            SelectionChanged?.Invoke(_sel.Count);
            InvalidateVisual();
            e.Handled = true;
            return;
        }
        if (hit is null && mods.HasFlag(ModifierKeys.Shift))
        {
            _banding = true;
            _band = new Rect(_down, _down);
            CaptureMouse();
            Cursor = Cursors.Cross;
            e.Handled = true;
            return;
        }
        _drag = hit;
        _panning = hit is null;
        if (hit is not null)
        {
            // a picked device carries the whole set; any other only itself - and each takes along the devices
            // below it that were not put anywhere by hand
            var moving = _sel.Contains(hit.Id) ? _nodes.Where(n => _sel.Contains(n.Id)).ToList() : new List<MapNode> { hit };
            _carry = moving.Concat(ZigbeeMapModel.Followers(moving, _nodes, _links)).Select(n => (n, n.X, n.Y)).ToList();
        }
        CaptureMouse();
        Cursor = hit is null ? Cursors.SizeAll : Cursors.Hand;
        e.Handled = true;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        var s = e.GetPosition(this);
        if (IsMouseCaptured && _banding)
        {
            _moved |= (s - _down).Length >= 3;
            _band = new Rect(_down, s);
            InvalidateVisual();
            return;
        }
        if (IsMouseCaptured && (_drag is not null || _panning))
        {
            if (!_moved && (s - _down).Length < 3) return;
            _moved = true;
            if (_drag is not null)
            {
                double dx = (s.X - _down.X) / _zoom, dy = (s.Y - _down.Y) / _zoom;
                foreach (var (n, x, y) in _carry)
                {
                    n.X = Math.Round(x + dx, 1);
                    n.Y = Math.Round(y + dy, 1);
                }
            }
            else
            {
                _cx -= (s.X - _last.X) / _zoom;
                _cy -= (s.Y - _last.Y) / _zoom;
            }
            _last = s;
            InvalidateVisual();
            return;
        }
        var h = HitTest(s);
        if (!ReferenceEquals(h, _hover))
        {
            _hover = h;
            Relight();
            Cursor = h is null ? Cursors.Arrow : Cursors.Hand;
            InvalidateVisual();
        }
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        if (!IsMouseCaptured) return;
        // (1.6.1) what the drag did is settled BEFORE the capture is let go: letting it go raises LostMouseCapture at
        // once, which forgets the device held - 1.6.0 let go first, so a device moved was never kept
        Finish(true);
        ReleaseMouseCapture();
        Cursor = _hover is null ? Cursors.Arrow : Cursors.Hand;
        InvalidateVisual();
        e.Handled = true;
    }

    /// <summary>The end of a press: the devices moved are kept, a click picks, a box picks what is in it. Also when the
    /// mouse is taken away mid-drag (another window, Alt+Tab) - what was moved so far is kept then too.</summary>
    private void Finish(bool released)
    {
        var drag = _drag;
        var carry = _carry;
        bool moved = _moved, panning = _panning, banding = _banding;
        _drag = null;
        _carry = new();
        _panning = _banding = _moved = false;
        if (banding)
        {
            if (moved)
            {
                var a = ToMap(_band.TopLeft);
                var b = ToMap(_band.BottomRight);
                foreach (var n in ZigbeeMapModel.Inside(_nodes, a.X, a.Y, b.X, b.Y)) _sel.Add(n.Id);
                SelectionChanged?.Invoke(_sel.Count);
            }
            _band = Rect.Empty;
        }
        else if (drag is not null)
        {
            if (moved)
            {
                // the devices taken along are not pinned: they follow their parent's place, as the layout does
                var put = carry.Select(c => c.N).Where(n => ReferenceEquals(n, drag) || _sel.Contains(drag.Id) && _sel.Contains(n.Id)).ToList();
                foreach (var n in put) n.Pinned = true;
                NodesMoved?.Invoke(put);
            }
            else if (released)
            {
                // a plain click: this one picked (again: not); the set is let go
                if (_sel.Count > 0) { _sel.Clear(); SelectionChanged?.Invoke(0); }
                _picked = ReferenceEquals(_picked, drag) ? null : drag;
                Relight();
                Picked?.Invoke(_picked);
            }
        }
        else if (panning)
        {
            if (moved) ViewChanged?.Invoke(_zoom, _cx, _cy);
            else if (released)
            {
                if (_sel.Count > 0) { _sel.Clear(); SelectionChanged?.Invoke(0); }
                if (_picked is not null) { _picked = null; Relight(); Picked?.Invoke(null); }
            }
        }
    }

    protected override void OnMouseLeave(MouseEventArgs e)
    {
        if (_hover is null) return;
        _hover = null;
        Relight();
        InvalidateVisual();
    }

    protected override void OnLostMouseCapture(MouseEventArgs e)
    {
        // taken away mid-press (not by the button let go: Finish has run then, nothing is left)
        if (_drag is not null || _panning || _banding)
        {
            Finish(false);
            Cursor = Cursors.Arrow;
            InvalidateVisual();
        }
        base.OnLostMouseCapture(e);
    }

    // ---- drawing -------------------------------------------------------------------------------------------------

    private static Color C(string hex, byte a = 255)
    {
        var c = (Color)ColorConverter.ConvertFromString(hex);
        c.A = a;
        return c;
    }

    private static Color ToneColor(string tone) => tone switch
    {
        "ok" => C(Palette.Ok),
        "warn" => C(Palette.Warn),
        "crit" => C(Palette.Crit),
        _ => C(Palette.TextMuted),
    };

    private FormattedText Text(string s, double size, int kind, Brush brush)
    {
        var key = (s, Math.Round(size * 2) / 2, kind);
        if (!_texts.TryGetValue(key, out var t))
        {
            if (_texts.Count > 3000) _texts.Clear();
            t = new FormattedText(s, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, kind == 2 ? Glyphs : kind == 1 ? FaceThin : Face,
                key.Item2, brush, VisualTreeHelper.GetDpi(this).PixelsPerDip) { MaxLineCount = 1, Trimming = TextTrimming.CharacterEllipsis };
            if (kind != 2) t.MaxTextWidth = 190;
            _texts[key] = t;
        }
        t.SetForegroundBrush(brush);
        return t;
    }

    private bool Matches(MapNode n) => _find.Length == 0 || n.Name.Contains(_find, StringComparison.CurrentCultureIgnoreCase)
        || (n.Room?.Contains(_find, StringComparison.CurrentCultureIgnoreCase) ?? false);

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth, h = ActualHeight;
        dc.DrawRectangle(Bg, null, new Rect(0, 0, w, h));
        // a soft glow behind the middle of the network
        var mid = ToScreen(0, 0);
        var glow = new RadialGradientBrush(C(Palette.Info, 0x22), Colors.Transparent) { Center = new Point(0.5, 0.5), GradientOrigin = new Point(0.5, 0.5) };
        double gr = 520 * _zoom;
        dc.DrawEllipse(glow, null, mid, gr, gr);
        // the dot grid: 40 map units, doubled while the dots would crowd
        double step = 40 * _zoom;
        while (step < 16) step *= 2;
        double ox = ((-_cx * _zoom + w / 2) % step + step) % step, oy = ((-_cy * _zoom + h / 2) % step + step) % step;
        if (w * h / (step * step) < 9000)
            for (double x = ox; x < w; x += step)
                for (double y = oy; y < h; y += step)
                    dc.DrawRectangle(Dot, null, new Rect(x - 0.75, y - 0.75, 1.5, 1.5));

        bool focus = _lit.Count > 0;
        bool finding = _find.Length > 0;
        double z = Math.Clamp(_zoom, 0.6, 1.6);

        // ---- the links: a soft curve, thicker and brighter the better the link
        foreach (var l in _links)
        {
            if (!_byId.TryGetValue(l.From, out var a) || !_byId.TryGetValue(l.To, out var b)) continue;
            var p = ToScreen(a.X, a.Y);
            var q = ToScreen(b.X, b.Y);
            if (Math.Max(p.X, q.X) < -40 || Math.Min(p.X, q.X) > w + 40 || Math.Max(p.Y, q.Y) < -40 || Math.Min(p.Y, q.Y) > h + 40) continue;
            bool lit = focus && _lit.Contains(l.From) && _lit.Contains(l.To);
            byte alpha = (byte)(focus ? (lit ? 0xF0 : 0x26) : finding ? (Matches(a) ? 0xA0 : 0x22) : 0x8C);
            string tone = ZigbeeMapModel.LinkTone(l.Lqi);
            var col = ToneColor(tone);
            col.A = alpha;
            double th = (1.1 + 2.2 * Math.Clamp((l.Lqi ?? 60) / 255.0, 0, 1)) * Math.Clamp(_zoom, 0.7, 1.4) + (lit ? 1.2 : 0);
            var pen = new Pen(new SolidColorBrush(col), th) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
            if (l.Neighbour) pen.DashStyle = new DashStyle(new[] { 3.0, 2.2 }, 0);
            var v = q - p;
            double len = v.Length;
            var nrm = len > 0.1 ? new Vector(-v.Y / len, v.X / len) : new Vector();
            var ctl = p + v / 2 + nrm * Math.Min(40, len * 0.12);
            var g = new StreamGeometry();
            using (var c = g.Open())
            {
                c.BeginFigure(p, false, false);
                c.QuadraticBezierTo(ctl, q, true, true);
            }
            g.Freeze();
            dc.DrawGeometry(null, pen, g);
            // the quality on the link, where it can be read
            if (l.Lqi is { } lq && (lit || _zoom >= 1.15 && !focus))
            {
                var at = new Point(0.25 * p.X + 0.5 * ctl.X + 0.25 * q.X, 0.25 * p.Y + 0.5 * ctl.Y + 0.25 * q.Y);
                var t = Text(lq.ToString(CultureInfo.InvariantCulture), 10.5, 0, new SolidColorBrush(ToneColor(tone)));
                var box = new Rect(at.X - t.Width / 2 - 5, at.Y - t.Height / 2 - 1, t.Width + 10, t.Height + 2);
                dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromArgb(0xE6, 0x0B, 0x0F, 0x15)), new Pen(new SolidColorBrush(ToneColor(tone) with { A = 0x66 }), 1), box, 8, 8);
                dc.DrawText(t, new Point(box.X + 5, box.Y + 1));
            }
        }

        // ---- the devices: end devices first, routers over them, the coordinator on top
        foreach (var n in _nodes.OrderBy(n => n.Role == "coordinator" ? 2 : n.Role == "router" ? 1 : 0))
        {
            var p = ToScreen(n.X, n.Y);
            double r = Radius(n) * z;
            if (p.X < -r - 120 || p.X > w + r + 120 || p.Y < -r - 40 || p.Y > h + r + 40) continue;
            bool dim = focus ? !_lit.Contains(n.Id) : finding && !Matches(n);
            byte a = (byte)(dim ? 0x4A : 0xFF);
            string tone = !n.Online ? "crit" : n.Level == "crit" ? "crit" : n.Level == "warn" ? "warn" : "ok";
            Color main = n.Role switch
            {
                "coordinator" => C("#F2C94C"),
                "router" => C(Palette.Info),
                _ => ToneColor(n.Online ? tone : "none"),
            };
            if (!dim && (n.Role != "end" || ReferenceEquals(n, _picked) || ReferenceEquals(n, _hover)))
            {
                // the halo
                var halo = new RadialGradientBrush(main with { A = 0x55 }, Colors.Transparent);
                dc.DrawEllipse(halo, null, p, r * 2.4, r * 2.4);
            }
            if (!n.Online)
            {
                var off = new Pen(new SolidColorBrush(C(Palette.Crit, a)), 1.6) { DashStyle = new DashStyle(new[] { 2.0, 1.6 }, 0) };
                dc.DrawEllipse(new SolidColorBrush(C("#161B22", a)), off, p, r, r);
            }
            else
            {
                var fill = new RadialGradientBrush(Lighter(main, 0.35) with { A = a }, main with { A = a })
                    { Center = new Point(0.35, 0.3), GradientOrigin = new Point(0.35, 0.3), RadiusX = 0.9, RadiusY = 0.9 };
                dc.DrawEllipse(fill, new Pen(new SolidColorBrush(Color.FromArgb((byte)(a * 0.7), 0x0B, 0x0F, 0x15)), 2), p, r, r);
            }
            // a router's or the coordinator's mark in it
            if (n.Role != "end" && r >= 10)
            {
                var gt = Text(n.Role == "coordinator" ? "" : "", r * 0.95, 2, new SolidColorBrush(Color.FromArgb(a, 0x0B, 0x0F, 0x15)));
                dc.DrawText(gt, new Point(p.X - gt.Width / 2, p.Y - gt.Height / 2));
            }
            // a low battery: a small amber dot on its edge
            if (n.Battery is { } bt && bt <= 20 && n.Online)
                dc.DrawEllipse(new SolidColorBrush(C(Palette.Warn, a)), new Pen(Bg, 1.5), new Point(p.X + r * 0.75, p.Y - r * 0.75), 3.4, 3.4);
            if (ReferenceEquals(n, _picked))
                dc.DrawEllipse(null, new Pen(new SolidColorBrush(C(Palette.Text, 0xDD)), 2), p, r + 5, r + 5);
            if (_sel.Contains(n.Id) || _banding && _moved && _band.Contains(p))
            {
                // (1.6.1) picked together: a soft blue disc under it and a ring round it
                dc.DrawEllipse(SelFill, SelPen, p, r + 7, r + 7);
            }

            // its name under it: always for the coordinator and routers, for the rest once there is room for them
            bool label = n.Role != "end" || _zoom >= 0.62 || ReferenceEquals(n, _hover) || ReferenceEquals(n, _picked) || finding && Matches(n);
            if (!label) continue;
            double fs = n.Role == "coordinator" ? 13 : n.Role == "router" ? 12 : 11;
            var nt = Text(n.Name, fs, 0, new SolidColorBrush(C(dim ? Palette.TextMuted : Palette.Text)));
            double ty = p.Y + r + 6;
            var nb = new Rect(p.X - nt.Width / 2 - 6, ty - 1, nt.Width + 12, nt.Height + 2);
            dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromArgb((byte)(dim ? 0x66 : 0xCC), 0x0B, 0x0F, 0x15)), null, nb, 7, 7);
            dc.DrawText(nt, new Point(p.X - nt.Width / 2, ty));
            if (n.Room is { Length: > 0 } room && (_zoom >= 1.0 || ReferenceEquals(n, _hover) || ReferenceEquals(n, _picked)) && !dim)
            {
                var rt = Text(room, 10, 1, new SolidColorBrush(C(Palette.TextDim)));
                dc.DrawText(rt, new Point(p.X - rt.Width / 2, ty + nt.Height + 1));
            }
        }

        if (_banding && _moved)
            dc.DrawRoundedRectangle(BandFill, BandPen, _band, 4, 4);

        if (_nodes.Count == 0)
        {
            var t = Text("No Zigbee device yet", 14, 0, new SolidColorBrush(C(Palette.TextDim)));
            dc.DrawText(t, new Point((w - t.Width) / 2, (h - t.Height) / 2));
        }
    }

    private static Color Lighter(Color c, double f) =>
        Color.FromArgb(c.A, (byte)(c.R + (255 - c.R) * f), (byte)(c.G + (255 - c.G) * f), (byte)(c.B + (255 - c.B) * f));
}
