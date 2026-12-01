using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

// ---- (1.4.7) what the topic windows draw with: the tones as the dashboard's colours, and vector charts drawn
// with WPF's own DrawingContext (no chart library) - crisp at any scale, hover read-outs drawn in place.

internal static class ToneColors
{
    public static Color Of(string? tone) => ((SolidColorBrush)Ui.Brush(tone switch
    {
        Tones.Ok => Palette.Ok,
        Tones.Warn => Palette.Warn,
        Tones.Crit => Palette.Crit,
        Tones.Info => Palette.Info,
        Tones.Accent => Palette.Load,
        Tones.Muted => Palette.TextMuted,
        _ => Palette.Text,
    })).Color;

    public static SolidColorBrush Brush(string? tone, byte alpha = 255)
    {
        var c = Of(tone);
        return Ui.Brush("#" + c.R.ToString("X2") + c.G.ToString("X2") + c.B.ToString("X2"), alpha);
    }
}

/// <summary>A tone ("ok", "crit" ...) as a brush. Parameter: fg (default), value (info and muted read as text),
/// soft (the tinted background), edge (the tinted border), sub (crit stays red, the rest dim).</summary>
public sealed class ToneBrushConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
    {
        string tone = value as string ?? "";
        return (parameter as string) switch
        {
            "value" => tone is Tones.Info or Tones.Muted ? Ui.Brush(Palette.Text) : ToneColors.Brush(tone),
            "soft" => ToneColors.Brush(tone, 0x1A),
            "edge" => ToneColors.Brush(tone, 0x4D),
            "sub" => tone == Tones.Crit ? ToneColors.Brush(tone) : Ui.Brush(Palette.TextDim),
            "solid" => ToneColors.Brush(tone, 0xE6),
            _ => ToneColors.Brush(tone),
        };
    }

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}

/// <summary>A stroke icon's path data (a string) as a frozen geometry.</summary>
public sealed class IconGeometryConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture) =>
        Ui.Geometry(value as string ?? parameter as string ?? "");

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}

/// <summary>Shown when the value is true, a non-empty string or a non-zero number; "invert" turns it round.</summary>
public sealed class ShownConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
    {
        bool on = value switch
        {
            bool b => b,
            string s => s.Length > 0,
            int i => i != 0,
            double d => !double.IsNaN(d),
            null => false,
            _ => true,
        };
        if (parameter as string == "invert") on = !on;
        return on ? Visibility.Visible : Visibility.Collapsed;
    }

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}

/// <summary>A window or a door, by the sensor's kind.</summary>
public sealed class OpeningIconConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture) =>
        Ui.Geometry(value as string == "window" ? TopicIcons.Window : TopicIcons.Door);

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}

/// <summary>An offline device's kind (zigbee, socket, gateway, bluetooth, tv, network, other) as its stroke icon.</summary>
public sealed class KindIconConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture) =>
        Ui.Geometry(NativeViews.KindIcon(value as string ?? ""));

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}

internal static class Draw
{
    public static readonly Typeface Face = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);
    public static readonly Typeface Bold = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.SemiBold, FontStretches.Normal);

    public static FormattedText Text(Visual v, string s, double size, Brush brush, bool bold = false) =>
        new(s, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, bold ? Bold : Face, size, brush, VisualTreeHelper.GetDpi(v).PixelsPerDip);

    /// <summary>The hover read-out: a dark rounded box with lines of text, kept inside the control.</summary>
    public static void Tip(DrawingContext dc, Visual v, Point at, Size area, IReadOnlyList<(string Text, Brush Brush, bool Bold)> lines)
    {
        var texts = lines.Select(l => Text(v, l.Text, 12, l.Brush, l.Bold)).ToList();
        double w = texts.Max(t => t.Width) + 20, h = texts.Sum(t => t.Height) + 14;
        double x = at.X + 14, y = at.Y - h - 8;
        if (x + w > area.Width) x = at.X - w - 14;
        if (x < 0) x = 0;
        if (y < 0) y = Math.Min(area.Height - h, at.Y + 12);
        var shadow = new SolidColorBrush(Color.FromArgb(0x66, 0, 0, 0));
        dc.DrawRoundedRectangle(shadow, null, new Rect(x + 1, y + 4, w, h), 9, 9);
        dc.DrawRoundedRectangle(Ui.Brush("#222A35"), new Pen(Ui.Brush("#3A4352"), 1), new Rect(x, y, w, h), 8, 8);
        double ty = y + 7;
        foreach (var t in texts)
        {
            dc.DrawText(t, new Point(x + 10, ty));
            ty += t.Height;
        }
    }
}

/// <summary>Security: the last 24 hours, critical over warnings, hour by hour; hover an hour for its count.</summary>
public sealed class HourBarsChart : FrameworkElement
{
    public static readonly DependencyProperty BarsProperty = DependencyProperty.Register(nameof(Bars), typeof(IReadOnlyList<ChartBar>),
        typeof(HourBarsChart), new FrameworkPropertyMetadata(null, FrameworkPropertyMetadataOptions.AffectsRender));

    public IReadOnlyList<ChartBar>? Bars
    {
        get => (IReadOnlyList<ChartBar>?)GetValue(BarsProperty);
        set => SetValue(BarsProperty, value);
    }

    private int _hover = -1;
    private const double Axis = 20;

    public HourBarsChart()
    {
        MinHeight = 120;
        Cursor = Cursors.Arrow;
        MouseMove += (_, e) => Hover(e.GetPosition(this));
        MouseLeave += (_, _) => { _hover = -1; InvalidateVisual(); };
    }

    private void Hover(Point p)
    {
        int n = Bars?.Count ?? 0;
        int i = n == 0 ? -1 : (int)Math.Floor(p.X / (ActualWidth / n));
        if (i >= n) i = -1;
        if (i != _hover) { _hover = i; InvalidateVisual(); }
    }

    protected override void OnRender(DrawingContext dc)
    {
        dc.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize)); // the whole area takes the mouse
        var bars = Bars;
        if (bars is null || bars.Count == 0) return;
        double h = Math.Max(10, ActualHeight - Axis), slot = ActualWidth / bars.Count, gap = Math.Min(6, slot * 0.28), bw = slot - gap;
        var crit = ToneColors.Brush(Tones.Crit);
        var warn = ToneColors.Brush(Tones.Warn, 0xE6);
        var ghost = new SolidColorBrush(Color.FromArgb(0x08, 0xFF, 0xFF, 0xFF));
        var muted = Ui.Brush(Palette.TextMuted);
        for (int i = 0; i < bars.Count; i++)
        {
            var b = bars[i];
            double x = i * slot + gap / 2;
            dc.DrawRoundedRectangle(ghost, null, new Rect(x, 0, bw, h), 3, 3);
            double hc = b.Crit * h, hw = b.Warn * h;
            if (hw > 0.5) dc.DrawRoundedRectangle(warn, null, new Rect(x, h - hc - hw, bw, hw), 3, 3);
            if (hc > 0.5) dc.DrawRoundedRectangle(crit, null, new Rect(x, h - hc, bw, hc), 3, 3);
            if (b.Label.Length > 0)
            {
                var t = Draw.Text(this, b.Label, 11, muted);
                dc.DrawText(t, new Point(x + bw / 2 - t.Width / 2, h + 4));
            }
        }
        if (_hover >= 0 && _hover < bars.Count)
        {
            double x = _hover * slot + gap / 2;
            dc.DrawRoundedRectangle(null, new Pen(Ui.Brush(Palette.TextDim, 0x8C), 1), new Rect(x - 1.5, -1, bw + 3, h + 2), 4, 4);
            var lines = bars[_hover].Tip.Split('\n');
            Draw.Tip(dc, this, new Point(x + bw / 2, 8), RenderSize,
                lines.Select((l, k) => (l, (Brush)(k == 0 ? Ui.Brush(Palette.Text) : Ui.Brush(Palette.TextDim)), k == 0)).ToList());
        }
    }
}

/// <summary>Power: the house over the last hour or the day, as a line over a soft area; hover for the watts then.</summary>
public sealed class PowerAreaChart : FrameworkElement
{
    public static readonly DependencyProperty PointsProperty = DependencyProperty.Register(nameof(Points), typeof(IReadOnlyList<PowerPoint>),
        typeof(PowerAreaChart), new FrameworkPropertyMetadata(null, FrameworkPropertyMetadataOptions.AffectsRender));

    public IReadOnlyList<PowerPoint>? Points
    {
        get => (IReadOnlyList<PowerPoint>?)GetValue(PointsProperty);
        set => SetValue(PointsProperty, value);
    }

    private Point? _mouse;
    private const double Axis = 20, Right = 44;

    public PowerAreaChart()
    {
        MinHeight = 140;
        MouseMove += (_, e) => { _mouse = e.GetPosition(this); InvalidateVisual(); };
        MouseLeave += (_, _) => { _mouse = null; InvalidateVisual(); };
    }

    /// <summary>A round top for the scale: 0.5, 1, 2, 2.5, 5 x 10^n.</summary>
    public static double NiceMax(double v)
    {
        if (v <= 0) return 100;
        double p = Math.Pow(10, Math.Floor(Math.Log10(v)));
        foreach (double m in new[] { 1, 2, 2.5, 5, 10 })
            if (v <= m * p) return m * p;
        return 10 * p;
    }

    protected override void OnRender(DrawingContext dc)
    {
        dc.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize));
        var pts = Points;
        double w = Math.Max(10, ActualWidth - Right), h = Math.Max(10, ActualHeight - Axis);
        var muted = Ui.Brush(Palette.TextMuted);
        var grid = new Pen(Ui.Brush(Palette.Line), 1) { DashStyle = new DashStyle(new double[] { 3, 4 }, 0) };
        if (pts is null || pts.Count < 2)
        {
            var t = Draw.Text(this, "No figures for this span yet", 12.5, Ui.Brush(Palette.TextDim));
            dc.DrawText(t, new Point(w / 2 - t.Width / 2, h / 2 - t.Height / 2));
            return;
        }
        double max = NiceMax(pts.Max(p => p.W) * 1.08);
        var t0 = pts[0].At;
        double span = Math.Max(1, (pts[^1].At - t0).TotalSeconds);
        Point P(PowerPoint p) => new((p.At - t0).TotalSeconds / span * w, h - Math.Clamp(p.W / max, 0, 1) * h);

        for (int g = 0; g <= 2; g++)
        {
            double v = max * g / 2, y = h - h * g / 2;
            dc.DrawLine(g == 0 ? new Pen(Ui.Brush(Palette.Line), 1) : grid, new Point(0, y), new Point(w, y));
            var t = Draw.Text(this, g == 0 ? "0" : TopicFormat.Watts(v), 11, muted);
            dc.DrawText(t, new Point(w + 8, y - t.Height / 2));
        }
        var line = new StreamGeometry();
        var area = new StreamGeometry();
        using (var c = line.Open())
        {
            c.BeginFigure(P(pts[0]), false, false);
            c.PolyLineTo(pts.Skip(1).Select(P).ToList(), true, true);
        }
        using (var c = area.Open())
        {
            c.BeginFigure(new Point(0, h), true, true);
            c.PolyLineTo(pts.Select(P).Append(new Point(P(pts[^1]).X, h)).ToList(), false, true);
        }
        line.Freeze();
        area.Freeze();
        var load = ToneColors.Of(Tones.Accent);
        var fill = new LinearGradientBrush(Color.FromArgb(0x61, load.R, load.G, load.B), Color.FromArgb(0, load.R, load.G, load.B), 90);
        fill.Freeze();
        dc.DrawGeometry(fill, null, area);
        dc.DrawGeometry(null, new Pen(new SolidColorBrush(load), 2) { LineJoin = PenLineJoin.Round }, line);
        var last = P(pts[^1]);
        dc.DrawEllipse(new SolidColorBrush(Color.FromArgb(0x33, load.R, load.G, load.B)), null, last, 9, 9);
        dc.DrawEllipse(new SolidColorBrush(load), null, last, 4, 4);

        // the times along the bottom: five, the last one "now"
        for (int k = 0; k <= 4; k++)
        {
            var at = t0.AddSeconds(span * k / 4).ToLocalTime();
            var t = Draw.Text(this, k == 4 ? "now" : at.ToString("HH:mm", CultureInfo.InvariantCulture), 11, muted);
            double x = w * k / 4 - (k == 0 ? 0 : k == 4 ? t.Width : t.Width / 2);
            dc.DrawText(t, new Point(x, h + 5));
        }
        if (_mouse is { } m && m.X >= 0 && m.X <= w)
        {
            var near = pts.OrderBy(p => Math.Abs(P(p).X - m.X)).First();
            var at = P(near);
            dc.DrawLine(new Pen(Ui.Brush(Palette.TextDim, 0x80), 1) { DashStyle = new DashStyle(new double[] { 2, 3 }, 0) }, new Point(at.X, 0), new Point(at.X, h));
            dc.DrawEllipse(new SolidColorBrush(load), new Pen(Ui.Brush(Palette.Bg), 2), at, 4.5, 4.5);
            Draw.Tip(dc, this, at, RenderSize, new (string, Brush, bool)[]
            {
                (near.At.ToLocalTime().ToString("HH:mm", CultureInfo.InvariantCulture), Ui.Brush(Palette.Text), true),
                (TopicFormat.Watts(near.W), Ui.Brush(Palette.TextDim), false),
            });
        }
    }
}

/// <summary>A level as a rounded bar in its tone (a battery, a socket's share, a link quality, a room's warmth),
/// with a tick where a target is (the heating).</summary>
public sealed class FractionBar : FrameworkElement
{
    public static readonly DependencyProperty FractionProperty = DependencyProperty.Register(nameof(Fraction), typeof(double), typeof(FractionBar),
        new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.AffectsRender, OnFraction));
    public static readonly DependencyProperty ShownProperty = DependencyProperty.Register(nameof(Shown), typeof(double), typeof(FractionBar),
        new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty ToneProperty = DependencyProperty.Register(nameof(Tone), typeof(string), typeof(FractionBar),
        new FrameworkPropertyMetadata(Tones.Info, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty TickProperty = DependencyProperty.Register(nameof(Tick), typeof(double), typeof(FractionBar),
        new FrameworkPropertyMetadata(double.NaN, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty WarmProperty = DependencyProperty.Register(nameof(Warm), typeof(bool), typeof(FractionBar),
        new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));

    public double Fraction { get => (double)GetValue(FractionProperty); set => SetValue(FractionProperty, value); }
    /// <summary>What is drawn: eases to <see cref="Fraction"/> (a short animation when it changes).</summary>
    public double Shown { get => (double)GetValue(ShownProperty); set => SetValue(ShownProperty, value); }
    public string Tone { get => (string)GetValue(ToneProperty); set => SetValue(ToneProperty, value); }
    public double Tick { get => (double)GetValue(TickProperty); set => SetValue(TickProperty, value); }
    /// <summary>The heating's bar: from blue (cold) to the tone.</summary>
    public bool Warm { get => (bool)GetValue(WarmProperty); set => SetValue(WarmProperty, value); }

    private static void OnFraction(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        var bar = (FractionBar)d;
        double to = Math.Clamp((double)e.NewValue, 0, 1);
        if (!bar.IsLoaded || System.Windows.SystemParameters.ClientAreaAnimation == false)
        {
            bar.Shown = to;
            return;
        }
        bar.BeginAnimation(ShownProperty, new System.Windows.Media.Animation.DoubleAnimation(to, TimeSpan.FromMilliseconds(420))
        {
            EasingFunction = new System.Windows.Media.Animation.CubicEase { EasingMode = System.Windows.Media.Animation.EasingMode.EaseOut },
        });
    }

    public FractionBar()
    {
        Height = 8;
        Loaded += (_, _) => Shown = Math.Clamp(Fraction, 0, 1);
    }

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth, h = ActualHeight, r = h / 2;
        dc.DrawRoundedRectangle(Ui.Brush(Palette.Line), null, new Rect(0, 0, w, h), r, r);
        double f = Math.Clamp(Shown, 0, 1);
        if (f > 0)
        {
            var c = ToneColors.Of(Tone);
            var from = Warm ? ToneColors.Of(Tones.Info) : Color.FromArgb(0xB3, c.R, c.G, c.B);
            var fill = new LinearGradientBrush(from, c, 0);
            fill.Freeze();
            dc.DrawRoundedRectangle(fill, null, new Rect(0, 0, Math.Max(h, w * f), h), r, r);
        }
        if (!double.IsNaN(Tick))
        {
            double x = Math.Clamp(Tick, 0, 1) * w;
            dc.DrawRoundedRectangle(Ui.Brush(Palette.Text), null, new Rect(x - 1, -4, 2, h + 8), 1, 1);
        }
    }
}

/// <summary>Zigbee: four signal bars, as many lit as the link is good.</summary>
public sealed class SignalBars : FrameworkElement
{
    public static readonly DependencyProperty BarsProperty = DependencyProperty.Register(nameof(Bars), typeof(int), typeof(SignalBars),
        new FrameworkPropertyMetadata(0, FrameworkPropertyMetadataOptions.AffectsRender));
    public static readonly DependencyProperty ToneProperty = DependencyProperty.Register(nameof(Tone), typeof(string), typeof(SignalBars),
        new FrameworkPropertyMetadata(Tones.Ok, FrameworkPropertyMetadataOptions.AffectsRender));

    public int Bars { get => (int)GetValue(BarsProperty); set => SetValue(BarsProperty, value); }
    public string Tone { get => (string)GetValue(ToneProperty); set => SetValue(ToneProperty, value); }

    public SignalBars()
    {
        Width = 18;
        Height = 14;
    }

    protected override void OnRender(DrawingContext dc)
    {
        var on = ToneColors.Brush(Tone);
        var off = Ui.Brush(Palette.Line);
        for (int i = 0; i < 4; i++)
        {
            double bh = 5 + i * 3;
            dc.DrawRoundedRectangle(i < Bars ? on : off, null, new Rect(i * 5, Height - bh, 3, bh), 1, 1);
        }
    }
}
