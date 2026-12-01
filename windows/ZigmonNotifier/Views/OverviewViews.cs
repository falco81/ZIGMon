using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>(1.4.7) The rows of the tray menu's overview, in the menu's own look: MenuRow buttons, its glyphs and colours.</summary>
internal static class OverviewViews
{
    private const double SparkWidth = 74, SparkHeight = 22;

    public static string ToneColor(OverviewTone t) => t switch
    {
        OverviewTone.Ok => Palette.Ok,
        OverviewTone.Info => Palette.Info,
        OverviewTone.Warn => Palette.Warn,
        OverviewTone.Crit => Palette.Crit,
        OverviewTone.Batt => Palette.Batt,
        _ => Palette.TextDim,
    };

    private static string GlyphOf(string id) => id switch
    {
        "power" => "",      // lightning bolt
        "batteries" => "",  // an empty battery
        "offline" => "",    // warning
        _ => "",            // shield: the alerts
    };

    private static Button Row(Thickness padding, Thickness margin, string tip, Action click)
    {
        var b = new Button { Padding = padding, Margin = margin, ToolTip = tip };
        b.SetResourceReference(FrameworkElement.StyleProperty, "MenuRow");
        AutomationProperties.SetName(b, tip);
        b.Click += (_, _) => click();
        return b;
    }

    /// <summary>A group's heading row: its glyph, its title, and the figure (or the all-is-well words) at its right end.</summary>
    public static Button Header(OverviewGroup g, IReadOnlyList<double>? spark, Action click)
    {
        var grid = new Grid();
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        var glyph = new TextBlock { Text = GlyphOf(g.Id), Foreground = Ui.Brush(ToneColor(g.Tone)) };
        glyph.SetResourceReference(FrameworkElement.StyleProperty, "RowGlyph");
        grid.Children.Add(glyph);

        bool power = g.Id == "power";
        var words = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        words.Children.Add(new TextBlock { Text = g.Title, TextTrimming = TextTrimming.CharacterEllipsis });
        if (power && g.Empty.Length > 0)
            words.Children.Add(new TextBlock { Text = g.Empty, FontSize = 11.5, Foreground = Ui.Brush(Palette.TextMuted), Margin = new Thickness(0, 1, 0, 0) });
        Grid.SetColumn(words, 1);
        grid.Children.Add(words);

        if (power && spark is { Count: >= 2 })
        {
            var s = Spark(spark);
            Grid.SetColumn(s, 2);
            grid.Children.Add(s);
        }

        FrameworkElement right;
        if (power)
        {
            right = new TextBlock
            {
                Text = g.Figure, FontSize = 14, FontWeight = FontWeights.SemiBold,
                VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(10, 0, 2, 0),
            };
        }
        else if (g.Tone == OverviewTone.Ok)
        {
            var ok = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(10, 0, 2, 0) };
            var tick = new TextBlock { Text = "", FontSize = 11, Foreground = Ui.Brush(Palette.Ok), VerticalAlignment = VerticalAlignment.Center };
            tick.SetResourceReference(FrameworkElement.StyleProperty, "Glyph");
            tick.FontSize = 11;
            ok.Children.Add(tick);
            ok.Children.Add(new TextBlock
            {
                Text = g.Empty, FontSize = 12, Foreground = Ui.Brush(Palette.TextDim), Margin = new Thickness(6, 0, 0, 0),
                MaxWidth = 150, TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center,
            });
            right = ok;
        }
        else
        {
            string c = ToneColor(g.Tone);
            right = new Border
            {
                CornerRadius = new CornerRadius(9), Padding = new Thickness(7, 0, 7, 1), Margin = new Thickness(10, 0, 2, 0),
                Background = Ui.Brush(c, 0x26), BorderBrush = Ui.Brush(c, 0x59), BorderThickness = new Thickness(1),
                VerticalAlignment = VerticalAlignment.Center, MinWidth = 22,
                Child = new TextBlock
                {
                    Text = g.Figure, FontSize = 11.5, FontWeight = FontWeights.SemiBold, Foreground = Ui.Brush(c),
                    HorizontalAlignment = HorizontalAlignment.Center,
                },
            };
        }
        Grid.SetColumn(right, 3);
        grid.Children.Add(right);

        string tip = power ? "Power now: " + g.Figure + " - open House power"
            : g.Title + ": " + (g.Tone == OverviewTone.Ok ? g.Empty : g.Figure) + " - open " + TopicNames.Title(g.Topic);
        var row = Row(new Thickness(10, 6, 10, 6), new Thickness(0), tip, click);
        row.Content = grid;
        return row;
    }

    /// <summary>One device or alert under its heading: a dot in its colour, its name, and its figure or age.</summary>
    public static Button Line(OverviewLine l, Action click)
    {
        var grid = new Grid();
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.Children.Add(new Ellipse
        {
            Width = 6, Height = 6, Fill = Ui.Brush(ToneColor(l.Tone)),
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 10, 0),
        });
        var name = new TextBlock
        {
            Text = l.Text, FontSize = 12.5, Foreground = Ui.Brush(Palette.Text),
            TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center,
        };
        Grid.SetColumn(name, 1);
        grid.Children.Add(name);
        var note = new TextBlock
        {
            Text = l.Note, FontSize = 11.5, Foreground = Ui.Brush(Palette.TextDim),
            Margin = new Thickness(10, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center,
        };
        Grid.SetColumn(note, 2);
        grid.Children.Add(note);
        var row = Row(new Thickness(10, 3, 10, 3), new Thickness(29, 0, 0, 0), l.Text + (l.Note.Length > 0 ? " · " + l.Note : ""), click);
        row.Content = grid;
        return row;
    }

    /// <summary>"and 2 more…": the rest are on the page it opens.</summary>
    public static Button More(int more, Action click)
    {
        string words = "and " + more + " more…";
        var row = Row(new Thickness(10, 2, 10, 3), new Thickness(29, 0, 0, 0), words + " - all of them in the window", click);
        row.Content = new TextBlock { Text = words, FontSize = 11.5, Foreground = Ui.Brush(Palette.TextMuted), Margin = new Thickness(16, 0, 0, 0) };
        return row;
    }

    /// <summary>The last hour: a line and a soft area under it, in the info colour.</summary>
    private static FrameworkElement Spark(IReadOnlyList<double> heights)
    {
        var canvas = new Canvas
        {
            Width = SparkWidth, Height = SparkHeight, VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(10, 0, 0, 0), ClipToBounds = true, ToolTip = "The last hour",
        };
        int n = heights.Count;
        var pts = new PointCollection(heights.Select((h, i) => new Point(i * SparkWidth / (n - 1), 1.5 + (1 - h) * (SparkHeight - 3))));
        var area = new PointCollection(pts) { new Point(SparkWidth, SparkHeight), new Point(0, SparkHeight) };
        canvas.Children.Add(new Polygon { Points = area, Fill = Ui.Brush(Palette.Info, 0x22) });
        canvas.Children.Add(new Polyline { Points = pts, Stroke = Ui.Brush(Palette.Info), StrokeThickness = 1.5, StrokeLineJoin = PenLineJoin.Round });
        return canvas;
    }
}
