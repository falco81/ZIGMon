using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Media;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.8.0) A device's main reading over the last day, in the details window: a soft area under a line, its lowest and
/// highest marked, the times along the bottom, the value under the mouse. Drawn with WPF's own DrawingContext, as the
/// topic windows' charts are.
/// </summary>
public sealed class DetailTrendChart : FrameworkElement
{
    public static readonly DependencyProperty PointsProperty = DependencyProperty.Register(nameof(Points), typeof(IReadOnlyList<DetailPoint>),
        typeof(DetailTrendChart), new FrameworkPropertyMetadata(null, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty UnitProperty = DependencyProperty.Register(nameof(Unit), typeof(string),
        typeof(DetailTrendChart), new FrameworkPropertyMetadata("", FrameworkPropertyMetadataOptions.AffectsRender));

    public IReadOnlyList<DetailPoint>? Points
    {
        get => (IReadOnlyList<DetailPoint>?)GetValue(PointsProperty);
        set => SetValue(PointsProperty, value);
    }

    public string Unit
    {
        get => (string)GetValue(UnitProperty);
        set => SetValue(UnitProperty, value);
    }

    private Point? _mouse;
    private const double Axis = 20, Right = 46, Top = 8;

    public DetailTrendChart()
    {
        MinHeight = 120;
        MouseMove += (_, e) => { _mouse = e.GetPosition(this); InvalidateVisual(); };
        MouseLeave += (_, _) => { _mouse = null; InvalidateVisual(); };
    }

    private string Fmt(double v)
    {
        string s = Math.Abs(v) >= 100 ? v.ToString("0", CultureInfo.InvariantCulture) : v.ToString("0.#", CultureInfo.InvariantCulture);
        return string.IsNullOrEmpty(Unit) ? s : s + " " + Unit;
    }

    protected override void OnRender(DrawingContext dc)
    {
        dc.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize));
        var pts = Points;
        double w = Math.Max(10, ActualWidth - Right), h = Math.Max(10, ActualHeight - Axis - Top);
        var muted = Ui.Brush(Palette.TextMuted);
        if (pts is null || pts.Count < 2)
        {
            var t = Draw.Text(this, "No readings for the last day", 12.5, Ui.Brush(Palette.TextDim));
            dc.DrawText(t, new Point(w / 2 - t.Width / 2, Top + h / 2 - t.Height / 2));
            return;
        }
        double lo = pts.Min(p => p.Value), hi = pts.Max(p => p.Value);
        double pad = Math.Max((hi - lo) * 0.15, Math.Abs(hi) * 0.02 + 0.1);
        double min = lo - pad, max = hi + pad;
        var t0 = pts[0].At;
        double span = Math.Max(1, (pts[^1].At - t0).TotalSeconds);
        Point P(DetailPoint p) => new((p.At - t0).TotalSeconds / span * w, Top + h - Math.Clamp((p.Value - min) / (max - min), 0, 1) * h);

        var grid = new Pen(Ui.Brush(Palette.Line), 1) { DashStyle = new DashStyle(new double[] { 3, 4 }, 0) };
        grid.Freeze();
        foreach (var (v, label) in new[] { (hi, Fmt(hi)), (lo, Fmt(lo)) })
        {
            double y = Top + h - (v - min) / (max - min) * h;
            dc.DrawLine(grid, new Point(0, y), new Point(w, y));
            var t = Draw.Text(this, label, 11, muted);
            dc.DrawText(t, new Point(w + 8, y - t.Height / 2));
        }
        dc.DrawLine(new Pen(Ui.Brush(Palette.Line), 1), new Point(0, Top + h), new Point(w, Top + h));

        var line = new StreamGeometry();
        var area = new StreamGeometry();
        using (var c = line.Open())
        {
            c.BeginFigure(P(pts[0]), false, false);
            c.PolyLineTo(pts.Skip(1).Select(P).ToList(), true, true);
        }
        using (var c = area.Open())
        {
            c.BeginFigure(new Point(0, Top + h), true, true);
            c.PolyLineTo(pts.Select(P).Append(new Point(P(pts[^1]).X, Top + h)).ToList(), false, true);
        }
        line.Freeze();
        area.Freeze();
        var tone = ToneColors.Of(Tones.Info);
        var fill = new LinearGradientBrush(Color.FromArgb(0x55, tone.R, tone.G, tone.B), Color.FromArgb(0, tone.R, tone.G, tone.B), 90);
        fill.Freeze();
        dc.DrawGeometry(fill, null, area);
        dc.DrawGeometry(null, new Pen(new SolidColorBrush(tone), 2) { LineJoin = PenLineJoin.Round }, line);
        var last = P(pts[^1]);
        dc.DrawEllipse(new SolidColorBrush(Color.FromArgb(0x33, tone.R, tone.G, tone.B)), null, last, 9, 9);
        dc.DrawEllipse(new SolidColorBrush(tone), null, last, 4, 4);

        for (int k = 0; k <= 4; k++)
        {
            var at = t0.AddSeconds(span * k / 4).ToLocalTime();
            var t = Draw.Text(this, k == 4 ? "now" : at.ToString("HH:mm", CultureInfo.InvariantCulture), 11, muted);
            double x = w * k / 4 - (k == 0 ? 0 : k == 4 ? t.Width : t.Width / 2);
            dc.DrawText(t, new Point(x, Top + h + 5));
        }
        if (_mouse is { } m && m.X >= 0 && m.X <= w)
        {
            var near = pts.OrderBy(p => Math.Abs(P(p).X - m.X)).First();
            var at = P(near);
            dc.DrawLine(new Pen(Ui.Brush(Palette.TextDim, 0x80), 1) { DashStyle = new DashStyle(new double[] { 2, 3 }, 0) }, new Point(at.X, Top), new Point(at.X, Top + h));
            dc.DrawEllipse(new SolidColorBrush(tone), new Pen(Ui.Brush(Palette.Bg), 2), at, 4.5, 4.5);
            Draw.Tip(dc, this, at, RenderSize, new (string, Brush, bool)[]
            {
                (near.At.ToLocalTime().ToString("HH:mm", CultureInfo.InvariantCulture), Ui.Brush(Palette.Text), true),
                (Fmt(near.Value), Ui.Brush(Palette.TextDim), false),
            });
        }
    }
}
