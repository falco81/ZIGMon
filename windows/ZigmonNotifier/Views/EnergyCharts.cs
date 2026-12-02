using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.7.0) The Energy window's bars - thirty days, twelve months, a typical day: rounded columns in one tone with a soft
/// gradient, the current one (today, this month, this hour) lit, a dashed line at the average of the others, a light
/// scale on the right, and the value of the one under the mouse in a tip.
/// </summary>
public sealed class EnergyBarsChart : FrameworkElement
{
    public static readonly DependencyProperty BarsProperty = DependencyProperty.Register(nameof(Bars), typeof(IReadOnlyList<EnergyBar>),
        typeof(EnergyBarsChart), new FrameworkPropertyMetadata(null, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty ToneProperty = DependencyProperty.Register(nameof(Tone), typeof(string),
        typeof(EnergyBarsChart), new FrameworkPropertyMetadata(Tones.Accent, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty UnitProperty = DependencyProperty.Register(nameof(Unit), typeof(string),
        typeof(EnergyBarsChart), new FrameworkPropertyMetadata("", FrameworkPropertyMetadataOptions.AffectsRender));

    public IReadOnlyList<EnergyBar>? Bars { get => (IReadOnlyList<EnergyBar>?)GetValue(BarsProperty); set => SetValue(BarsProperty, value); }
    public string Tone { get => (string)GetValue(ToneProperty); set => SetValue(ToneProperty, value); }
    /// <summary>What the scale's numbers are ("kWh", "Kč", "W"); empty: none.</summary>
    public string Unit { get => (string)GetValue(UnitProperty); set => SetValue(UnitProperty, value); }

    private int _hover = -1;
    private const double Axis = 20, Right = 46;

    public EnergyBarsChart()
    {
        MinHeight = 120;
        Cursor = Cursors.Arrow;
        MouseMove += (_, e) => Hover(e.GetPosition(this));
        MouseLeave += (_, _) => { _hover = -1; InvalidateVisual(); };
    }

    private void Hover(Point p)
    {
        int n = Bars?.Count ?? 0;
        double w = Math.Max(10, ActualWidth - Right);
        int i = n == 0 || p.X > w ? -1 : (int)Math.Floor(p.X / (w / n));
        if (i >= n) i = -1;
        if (i != _hover) { _hover = i; InvalidateVisual(); }
    }

    private static string Short(double v) =>
        v >= 1000 ? (v / 1000).ToString("0.#", CultureInfo.InvariantCulture) + "k"
        : v >= 10 ? v.ToString("0", CultureInfo.InvariantCulture) : v.ToString("0.#", CultureInfo.InvariantCulture);

    protected override void OnRender(DrawingContext dc)
    {
        dc.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize));
        var bars = Bars;
        double w = Math.Max(10, ActualWidth - Right), h = Math.Max(10, ActualHeight - Axis);
        var muted = Ui.Brush(Palette.TextMuted);
        if (bars is null || bars.Count == 0 || bars.All(b => b.Value <= 0))
        {
            var t = Draw.Text(this, "No figures for this span yet", 12.5, Ui.Brush(Palette.TextDim));
            dc.DrawText(t, new Point(w / 2 - t.Width / 2, h / 2 - t.Height / 2));
            return;
        }
        double max = PowerAreaChart.NiceMax(bars.Max(b => b.Value) * 1.06);
        var grid = new Pen(Ui.Brush(Palette.Line), 1) { DashStyle = new DashStyle(new double[] { 3, 4 }, 0) };
        grid.Freeze();
        for (int g = 0; g <= 2; g++)
        {
            double y = h - h * g / 2;
            dc.DrawLine(g == 0 ? new Pen(Ui.Brush(Palette.Line), 1) : grid, new Point(0, y), new Point(w, y));
            var t = Draw.Text(this, g == 0 ? "0" : Short(max * g / 2) + (Unit.Length > 0 && g == 2 ? " " + Unit : ""), 11, muted);
            dc.DrawText(t, new Point(w + 8, y - t.Height / 2));
        }
        var tone = ToneColors.Of(Tone);
        var fill = new LinearGradientBrush(Color.FromArgb(0xCC, tone.R, tone.G, tone.B), Color.FromArgb(0x55, tone.R, tone.G, tone.B), 90);
        fill.Freeze();
        var lit = new LinearGradientBrush(Color.FromArgb(0xFF, tone.R, tone.G, tone.B), Color.FromArgb(0xB0, tone.R, tone.G, tone.B), 90);
        lit.Freeze();
        var ghost = new SolidColorBrush(Color.FromArgb(0x07, 0xFF, 0xFF, 0xFF));
        ghost.Freeze();
        double slot = w / bars.Count, gap = Math.Min(8, slot * 0.3), bw = Math.Max(1.5, slot - gap);
        double r = Math.Min(4, bw / 2);
        for (int i = 0; i < bars.Count; i++)
        {
            var b = bars[i];
            double x = i * slot + gap / 2;
            dc.DrawRoundedRectangle(ghost, null, new Rect(x, 0, bw, h), r, r);
            double bh = Math.Clamp(b.Value / max, 0, 1) * h;
            if (bh > 0.5) dc.DrawRoundedRectangle(b.Current ? lit : fill, null, new Rect(x, h - bh, bw, bh), r, r);
            if (b.Current && bh > 0.5)
                dc.DrawRoundedRectangle(null, new Pen(new SolidColorBrush(Color.FromArgb(0x66, tone.R, tone.G, tone.B)), 2),
                    new Rect(x - 1.5, h - bh - 1.5, bw + 3, bh + 3), r + 1, r + 1);
            if (b.Label.Length > 0)
            {
                var t = Draw.Text(this, b.Label, 10.5, b.Current ? Ui.Brush(Palette.TextDim) : muted, b.Current);
                double tx = Math.Clamp(x + bw / 2 - t.Width / 2, 0, w - t.Width);
                dc.DrawText(t, new Point(tx, h + 4));
            }
        }
        // the average of the others, dashed
        var others = bars.Where(b => !b.Current && b.Value > 0).ToList();
        if (others.Count >= 3)
        {
            double avg = others.Average(b => b.Value), y = h - Math.Clamp(avg / max, 0, 1) * h;
            var pen = new Pen(Ui.Brush(Palette.TextDim, 0xB0), 1.2) { DashStyle = new DashStyle(new double[] { 4, 3 }, 0) };
            dc.DrawLine(pen, new Point(0, y), new Point(w, y));
            var t = Draw.Text(this, "Ø", 10.5, Ui.Brush(Palette.TextDim));
            dc.DrawText(t, new Point(w + 8 + (Right - 8 - t.Width) - 2, y - t.Height - 1));
        }
        if (_hover >= 0 && _hover < bars.Count)
        {
            double x = _hover * slot + gap / 2;
            dc.DrawRoundedRectangle(null, new Pen(Ui.Brush(Palette.TextDim, 0x8C), 1), new Rect(x - 2, -1, bw + 4, h + 2), r + 1, r + 1);
            var lines = bars[_hover].Tip.Split('\n');
            Draw.Tip(dc, this, new Point(x + bw / 2, 8), RenderSize,
                lines.Select((l, k) => (l, (Brush)(k == 0 ? Ui.Brush(Palette.Text) : Ui.Brush(Palette.TextDim)), k == 0)).ToList());
        }
    }
}

/// <summary>
/// (1.7.0) Today's and tomorrow's spot prices as a step line over a soft area, coloured by how cheap each slot is, the
/// cheapest hour ahead shaded, a line where tomorrow starts and a dot at now; hover for the price then.
/// </summary>
public sealed class SpotPriceChart : FrameworkElement
{
    public static readonly DependencyProperty SpotProperty = DependencyProperty.Register(nameof(Spot), typeof(SpotInfo),
        typeof(SpotPriceChart), new FrameworkPropertyMetadata(null, FrameworkPropertyMetadataOptions.AffectsRender));

    public SpotInfo? Spot { get => (SpotInfo?)GetValue(SpotProperty); set => SetValue(SpotProperty, value); }

    private Point? _mouse;
    private const double Axis = 20, Right = 46;

    public SpotPriceChart()
    {
        MinHeight = 150;
        MouseMove += (_, e) => { _mouse = e.GetPosition(this); InvalidateVisual(); };
        MouseLeave += (_, _) => { _mouse = null; InvalidateVisual(); };
    }

    protected override void OnRender(DrawingContext dc)
    {
        dc.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize));
        var s = Spot;
        double w = Math.Max(10, ActualWidth - Right), h = Math.Max(10, ActualHeight - Axis);
        var muted = Ui.Brush(Palette.TextMuted);
        var slots = s is null ? new List<SpotSlot>() : s.Today.Concat(s.Tomorrow).OrderBy(x => x.Start).ToList();
        if (slots.Count < 2)
        {
            var t = Draw.Text(this, "No spot prices yet", 12.5, Ui.Brush(Palette.TextDim));
            dc.DrawText(t, new Point(w / 2 - t.Width / 2, h / 2 - t.Height / 2));
            return;
        }
        double lo = Math.Min(0, slots.Min(x => x.Price)), hi = PowerAreaChart.NiceMax(slots.Max(x => x.Price) * 1.08);
        var t0 = slots[0].Start;
        double span = Math.Max(1, (slots[^1].End - t0).TotalSeconds);
        double X(DateTimeOffset at) => Math.Clamp((at - t0).TotalSeconds / span, 0, 1) * w;
        double Y(double p) => h - Math.Clamp((p - lo) / Math.Max(1e-6, hi - lo), 0, 1) * h;

        var grid = new Pen(Ui.Brush(Palette.Line), 1) { DashStyle = new DashStyle(new double[] { 3, 4 }, 0) };
        for (int g = 0; g <= 2; g++)
        {
            double v = lo + (hi - lo) * g / 2, y = Y(v);
            dc.DrawLine(g == 0 ? new Pen(Ui.Brush(Palette.Line), 1) : grid, new Point(0, y), new Point(w, y));
            var t = Draw.Text(this, v.ToString(v >= 10 ? "0" : "0.0", CultureInfo.InvariantCulture), 11, muted);
            dc.DrawText(t, new Point(w + 8, y - t.Height / 2));
        }
        // the cheapest hour ahead, shaded under everything
        if (s!.Cheapest.FirstOrDefault(c => c.Hours == 1) is { } best)
        {
            var ok = ToneColors.Of(Tones.Ok);
            dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromArgb(0x24, ok.R, ok.G, ok.B)), null,
                new Rect(X(best.Start), 0, Math.Max(2, X(best.End) - X(best.Start)), h), 4, 4);
            var t = Draw.Text(this, "cheapest", 10.5, ToneColors.Brush(Tones.Ok), true);
            dc.DrawText(t, new Point(Math.Clamp((X(best.Start) + X(best.End)) / 2 - t.Width / 2, 0, w - t.Width), 2));
        }
        // each slot a flat step, coloured from green (cheap) through amber to red (dear) against the day's range
        double pmin = slots.Min(x => x.Price), pmax = slots.Max(x => x.Price);
        Color ToneOf(double p)
        {
            double f = pmax - pmin < 1e-6 ? 0.5 : (p - pmin) / (pmax - pmin);
            return f < 0.33 ? ToneColors.Of(Tones.Ok) : f < 0.66 ? ToneColors.Of(Tones.Warn) : ToneColors.Of(Tones.Crit);
        }
        foreach (var sl in slots)
        {
            double x0 = X(sl.Start), x1 = X(sl.End), y = Y(sl.Price);
            var c = ToneOf(sl.Price);
            var area = new LinearGradientBrush(Color.FromArgb(0x40, c.R, c.G, c.B), Color.FromArgb(0x05, c.R, c.G, c.B), 90);
            area.Freeze();
            dc.DrawRectangle(area, null, new Rect(x0, y, Math.Max(0.5, x1 - x0), Math.Max(0, h - y)));
            dc.DrawLine(new Pen(new SolidColorBrush(c), 2) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round },
                new Point(x0, y), new Point(x1, y));
        }
        // tomorrow starts here
        if (s.Tomorrow.Count > 0)
        {
            double xt = X(s.Tomorrow[0].Start);
            dc.DrawLine(new Pen(Ui.Brush(Palette.TextDim, 0x90), 1) { DashStyle = new DashStyle(new double[] { 2, 3 }, 0) }, new Point(xt, 0), new Point(xt, h));
            var t = Draw.Text(this, "tomorrow", 10.5, Ui.Brush(Palette.TextDim));
            dc.DrawText(t, new Point(Math.Min(xt + 5, w - t.Width), h - t.Height - 2));
        }
        // the hours along the bottom
        var first = t0.ToLocalTime();
        for (var at = new DateTimeOffset(first.Year, first.Month, first.Day, first.Hour, 0, 0, first.Offset); at <= slots[^1].End; at = at.AddHours(6))
        {
            if (at < t0) continue;
            var t = Draw.Text(this, at.ToLocalTime().ToString("HH:mm", CultureInfo.InvariantCulture), 10.5, muted);
            double x = X(at);
            dc.DrawText(t, new Point(Math.Clamp(x - t.Width / 2, 0, w - t.Width), h + 4));
        }
        // now
        var now = DateTimeOffset.UtcNow;
        if (now > t0 && now < slots[^1].End && slots.FirstOrDefault(x => x.Start <= now && now < x.End) is { } cur)
        {
            var p = new Point(X(now), Y(cur.Price));
            var c = ToneOf(cur.Price);
            dc.DrawLine(new Pen(Ui.Brush(Palette.Text, 0x50), 1), new Point(p.X, 0), new Point(p.X, h));
            dc.DrawEllipse(new SolidColorBrush(Color.FromArgb(0x40, c.R, c.G, c.B)), null, p, 9, 9);
            dc.DrawEllipse(new SolidColorBrush(c), new Pen(Ui.Brush(Palette.Bg), 2), p, 4.5, 4.5);
        }
        if (_mouse is { } m && m.X >= 0 && m.X <= w)
        {
            var at = t0.AddSeconds(m.X / w * span);
            if (slots.FirstOrDefault(x => x.Start <= at && at < x.End) is { } hv)
            {
                var p = new Point(m.X, Y(hv.Price));
                dc.DrawLine(new Pen(Ui.Brush(Palette.TextDim, 0x80), 1) { DashStyle = new DashStyle(new double[] { 2, 3 }, 0) }, new Point(p.X, 0), new Point(p.X, h));
                Draw.Tip(dc, this, p, RenderSize, new (string, Brush, bool)[]
                {
                    (hv.Start.ToLocalTime().ToString("ddd HH:mm", CultureInfo.InvariantCulture) + "–" + hv.End.ToLocalTime().ToString("HH:mm", CultureInfo.InvariantCulture),
                        Ui.Brush(Palette.Text), true),
                    (EnergyViews.Price(hv.Price, s.Unit), new SolidColorBrush(ToneOf(hv.Price)), false),
                });
            }
        }
    }
}
