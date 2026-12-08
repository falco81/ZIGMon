using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.8.1) An SMS's text as the SMS card and Messages draw it: selectable (drag, Ctrl+C, Ctrl+A), with the codes,
/// passwords, numbers, links, e-mails, VS and amounts in it (<see cref="SmsTokens"/>) marked and copied with a click -
/// marked as Settings → SMS pop-ups chooses (<see cref="SmsHighlight"/>): A a link (the default), B a chip, C a
/// highlighter's stroke and a row of chips under the text, D a one-time code large under the text. A copy turns
/// what was copied green for a moment and tells the caller (the card's "Copied" note). Plain text only, never markup;
/// a link is copied, never opened.
/// </summary>
internal static class SmsTextView
{
    private static readonly TimeSpan DoneFor = TimeSpan.FromSeconds(1.4);
    private const int MaxChips = 6;

    /// <summary>The text (selectable, the marks in it), and in <paramref name="under"/> what the style puts under
    /// the message - C's row of chips, D's big code - or null (none, or <paramref name="extras"/> false).</summary>
    /// <param name="fitWidth">In a bubble that is as wide as its words (Messages): the most it may take; the text box is
    /// then as wide as its words, as the plain text box before it was. Null: as wide as where it is put (the card).</param>
    internal static RichTextBox Build(string text, string style, string accent, double fontSize, double lineHeight,
        Brush foreground, bool extras, Action<SmsPiece>? copied, out FrameworkElement? under, double? fitWidth = null)
    {
        style = SmsHighlight.Clean(style);
        var pieces = SmsTokens.Split(text);
        var marks = new List<(string Copy, Action<bool> Done)>();
        var rtb = new RichTextBox
        {
            IsReadOnly = true,
            IsDocumentEnabled = true,        // the marks take a click while the text stays read-only
            IsReadOnlyCaretVisible = false,
            IsTabStop = false,
            Background = Brushes.Transparent,
            BorderThickness = new Thickness(0),
            Padding = new Thickness(0),
            Margin = new Thickness(0),
            Foreground = foreground,
            FontSize = fontSize,
            SelectionBrush = Ui.Brush(Palette.Info),
            SelectionOpacity = 0.38,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
            FocusVisualStyle = null,
            Cursor = Cursors.IBeam,
            AcceptsReturn = true,
        };
        if (Application.Current?.TryFindResource("UiFont") is FontFamily ui) rtb.FontFamily = ui;
        under = null;

        void Copy(SmsPiece p)
        {
            if (!Ui.CopyText(p.Copy)) return;
            foreach (var m in marks.Where(m => m.Copy == p.Copy)) m.Done(true);
            var t = new DispatcherTimer { Interval = DoneFor };
            t.Tick += (_, _) => { t.Stop(); foreach (var m in marks.Where(m => m.Copy == p.Copy)) m.Done(false); };
            t.Start();
            copied?.Invoke(p);
        }

        // a mark in the text: a drag that selected words over it is a selection, not a click
        void CopyInText(SmsPiece p)
        {
            if (rtb.Selection.IsEmpty) Copy(p);
        }

        // (1.8.2) chips are taller than a line of words: their lines get the room, or they cover each other
        var para = new Paragraph { Margin = new Thickness(0), LineHeight = SmsHighlight.LineFor(style, fontSize, lineHeight), LineStackingStrategy = LineStackingStrategy.BlockLineHeight };
        foreach (var p in pieces)
        {
            if (!p.IsToken) { AddPlain(para, p.Text); continue; }
            if (style == SmsHighlight.Chip) para.Inlines.Add(InlineChip(p, accent, fontSize, marks, Copy));
            else para.Inlines.Add(InlineLink(p, accent, foreground, style == SmsHighlight.Marker, marks, CopyInText));
        }
        var doc = new FlowDocument(para)
        {
            PagePadding = new Thickness(0),
            FontSize = fontSize,
            FontFamily = rtb.FontFamily,
            Foreground = foreground,
            TextAlignment = TextAlignment.Left,
        };
        rtb.Document = doc;
        if (fitWidth is { } most) rtb.Width = Fit(pieces, style, fontSize, lineHeight, rtb.FontFamily, most);

        // Ctrl+C and the menu's Copy: what is selected as it reads, a chip's words included (WPF would leave them out)
        CommandManager.AddPreviewExecutedHandler(rtb, (_, e) =>
        {
            if (e.Command != ApplicationCommands.Copy) return;
            e.Handled = true;
            string sel = SelectedText(rtb);
            if (sel.Length > 0) Ui.CopyText(sel);
        });
        // the wheel scrolls what the text sits in (the card's, the conversation's), not the text box
        rtb.PreviewMouseWheel += (s, e) =>
        {
            if (e.Handled || rtb.Parent is not UIElement parent) return;
            e.Handled = true;
            parent.RaiseEvent(new MouseWheelEventArgs(e.MouseDevice, e.Timestamp, e.Delta) { RoutedEvent = UIElement.MouseWheelEvent, Source = s });
        };
        // clicked away: the selection goes, as in any text
        rtb.LostKeyboardFocus += (_, _) => { if (!rtb.IsKeyboardFocusWithin) rtb.Selection.Select(rtb.Document.ContentStart, rtb.Document.ContentStart); };

        if (!extras) return rtb;
        if (style == SmsHighlight.Marker)
        {
            var row = SmsTokens.Distinct(pieces).Take(MaxChips).ToList();
            if (row.Count > 0)
            {
                var wrap = new WrapPanel { Margin = new Thickness(0, 9, 0, 0) };
                foreach (var p in row) wrap.Children.Add(RowChip(p, accent, marks, Copy));
                under = wrap;
            }
        }
        else if (style == SmsHighlight.BigCode && SmsTokens.MainCode(pieces) is { } code)
        {
            under = BigCode(code, accent, marks, Copy);
        }
        return rtb;
    }

    /// <summary>The selected words, as they read: a line break as a new line, a chip as its words.</summary>
    internal static string SelectedText(RichTextBox rtb)
    {
        var sel = rtb.Selection;
        if (sel.IsEmpty) return "";
        var sb = new StringBuilder();
        TextPointer? p = sel.Start;
        while (p is not null && p.CompareTo(sel.End) < 0)
        {
            switch (p.GetPointerContext(LogicalDirection.Forward))
            {
                case TextPointerContext.Text:
                    string run = p.GetTextInRun(LogicalDirection.Forward);
                    int left = p.GetOffsetToPosition(sel.End);
                    if (run.Length > left) run = run[..left];
                    sb.Append(run);
                    p = p.GetPositionAtOffset(run.Length) ?? p.GetNextContextPosition(LogicalDirection.Forward);
                    break;
                case TextPointerContext.ElementStart:
                    var el = p.GetAdjacentElement(LogicalDirection.Forward);
                    if (el is LineBreak) sb.Append('\n');
                    if (el is InlineUIContainer c)
                    {
                        if (c.Tag is string words) sb.Append(words);
                        p = c.ElementEnd;
                        break;
                    }
                    p = p.GetNextContextPosition(LogicalDirection.Forward);
                    break;
                default:
                    p = p.GetNextContextPosition(LogicalDirection.Forward);
                    break;
            }
        }
        return sb.ToString();
    }

    /// <summary>How wide the words are, laid out as the text box lays them out (the marks semibold, a chip with its
    /// padding and copy mark), wrapped at <paramref name="most"/>.</summary>
    private static double Fit(IReadOnlyList<SmsPiece> pieces, string style, double fontSize, double lineHeight, FontFamily face, double most)
    {
        var tb = new TextBlock { FontSize = fontSize, FontFamily = face, TextWrapping = TextWrapping.Wrap, LineHeight = lineHeight };
        var mono = Application.Current?.TryFindResource("MonoFont") as FontFamily;
        foreach (var p in pieces)
        {
            if (!p.IsToken) { tb.Inlines.Add(new Run(p.Text)); continue; }
            if (style == SmsHighlight.Chip)
            {
                tb.Inlines.Add(new Run(p.Text) { FontWeight = FontWeights.SemiBold, FontSize = fontSize - 1, FontFamily = mono ?? face });
                tb.Inlines.Add(new InlineUIContainer(new Border { Width = SmsHighlight.PillExtraWidth, Height = 1 }));
            }
            else tb.Inlines.Add(new Run(p.Text) { FontWeight = FontWeights.SemiBold });
        }
        tb.Measure(new Size(most, double.PositiveInfinity));
        return Math.Min(most, Math.Ceiling(tb.DesiredSize.Width) + 4);
    }

    private static void AddPlain(Paragraph para, string text)
    {
        var lines = text.Replace("\r\n", "\n").Split('\n');
        for (int i = 0; i < lines.Length; i++)
        {
            if (i > 0) para.Inlines.Add(new LineBreak());
            if (lines[i].Length > 0) para.Inlines.Add(new Run(lines[i]));
        }
    }

    private static string Tip(SmsPiece p) => "Click to copy the " + SmsTokens.Label(p.Kind!.Value).ToLowerInvariant()
        + (p.Copy != p.Text ? " (" + p.Copy + ")" : "");

    private static TextDecorationCollection Line(Brush brush, bool dashed)
    {
        var pen = new Pen(brush, 1);
        if (dashed) pen.DashStyle = new DashStyle(new double[] { 2.5, 2 }, 0);
        pen.Freeze();
        var d = new TextDecoration(TextDecorationLocation.Underline, pen, 1.5, TextDecorationUnit.Pixel, TextDecorationUnit.Pixel);
        var c = new TextDecorationCollection { d };
        c.Freeze();
        return c;
    }

    /// <summary>A (link) and D's other things: the card's colour, a dashed line under it, solid under the mouse;
    /// C (marker): a highlighter's stroke under the lower half, in the text's own colour.</summary>
    private static Inline InlineLink(SmsPiece p, string accent, Brush text, bool marker, List<(string, Action<bool>)> marks, Action<SmsPiece> copy)
    {
        var link = new Hyperlink(new Run(p.Text))
        {
            Cursor = Cursors.Hand,
            Focusable = false,
            ToolTip = Tip(p),
            FontWeight = FontWeights.SemiBold,
        };
        Brush stroke = Stroke(accent, 0x4A);
        void Paint(bool done, bool over)
        {
            if (marker)
            {
                link.Foreground = text;
                link.TextDecorations = null;
                link.Background = done ? Ui.Brush(Palette.Ok, 0x33) : over ? Ui.Brush(accent, 0x38) : stroke;
                return;
            }
            var b = done ? Ui.Brush(Palette.Ok) : Ui.Brush(accent);
            link.Foreground = b;
            link.TextDecorations = Line(done ? Ui.Brush(Palette.Ok) : Ui.Brush(accent, over ? (byte)0xFF : (byte)0x99), !over && !done);
        }
        bool isDone = false;
        Paint(false, false);
        link.MouseEnter += (_, _) => Paint(isDone, true);
        link.MouseLeave += (_, _) => Paint(isDone, false);
        link.Click += (_, _) => copy(p);
        marks.Add((p.Copy, d => { isDone = d; Paint(d, link.IsMouseOver); }));
        return link;
    }

    /// <summary>A highlighter's stroke: transparent above, the colour under the lower 42 %.</summary>
    private static Brush Stroke(string accent, byte alpha)
    {
        var c = ((SolidColorBrush)Ui.Brush(accent, alpha)).Color;
        var b = new LinearGradientBrush { StartPoint = new Point(0, 0), EndPoint = new Point(0, 1) };
        b.GradientStops.Add(new GradientStop(Colors.Transparent, 0));
        b.GradientStops.Add(new GradientStop(Colors.Transparent, 0.58));
        b.GradientStops.Add(new GradientStop(c, 0.58));
        b.GradientStops.Add(new GradientStop(c, 1));
        b.Freeze();
        return b;
    }

    /// <summary>B: the words in a pill of their own, in a fixed-width face, with a copy mark. (1.8.3) The words sit
    /// on the sentence's line and in the middle of the pill (<see cref="SmsHighlight.PillLayout"/>); a click anywhere
    /// on the pill copies, not only on its mark - the pill takes the press, so it never starts a selection.</summary>
    private static Inline InlineChip(SmsPiece p, string accent, double fontSize, List<(string, Action<bool>)> marks, Action<SmsPiece> copy)
    {
        double size = fontSize - 1;
        var words = new TextBlock { Text = p.Text, FontSize = size, FontWeight = FontWeights.SemiBold, IsHitTestVisible = false, VerticalAlignment = VerticalAlignment.Top };
        if (Application.Current?.TryFindResource("MonoFont") is FontFamily mono) words.FontFamily = mono;
        double caps = 0.7;
        if (new Typeface(words.FontFamily, FontStyles.Normal, FontWeights.SemiBold, FontStretches.Normal).TryGetGlyphTypeface(out var gt)) caps = gt.CapsHeight;
        var (height, top, baseline) = SmsHighlight.PillLayout(fontSize, size, words.FontFamily.Baseline, caps);
        words.Margin = new Thickness(0, top - 1, 0, 0);    // inside the frame's 1 px
        var glyph = Glyph("\uE8C8", 10);
        OwnLine(words);
        OwnLine(glyph);
        glyph.Margin = new Thickness(6, 0, 0, 0);
        glyph.IsHitTestVisible = false;
        glyph.VerticalAlignment = VerticalAlignment.Center;
        var row = new Grid { IsHitTestVisible = false };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(glyph, 1);
        row.Children.Add(words);
        row.Children.Add(glyph);
        var chip = new Border
        {
            CornerRadius = new CornerRadius(height / 2),
            Padding = new Thickness(10, 0, 9, 0),
            Margin = new Thickness(2, 0, 2, 0),
            Height = SmsHighlight.ChipHeight(fontSize),
            BorderThickness = new Thickness(1),
            Child = row,
            Cursor = Cursors.Hand,
            ToolTip = Tip(p),
            SnapsToDevicePixels = true,
        };
        TextBlock.SetBaselineOffset(chip, baseline);
        bool done = false, pressed = false;
        void Paint()
        {
            string c = done ? Palette.Ok : accent;
            chip.Background = Ui.Brush(c, done ? (byte)0x29 : chip.IsMouseOver ? (byte)0x3D : (byte)0x14);
            chip.BorderBrush = Ui.Brush(c, done ? (byte)0x6B : (byte)0x80);
            words.Foreground = Ui.Brush(c);
            glyph.Foreground = Ui.Brush(c);
            glyph.Opacity = chip.IsMouseOver || done ? 1 : 0.6;
            glyph.Text = done ? "\uE73E" : "\uE8C8";
        }
        Paint();
        chip.MouseEnter += (_, _) => Paint();
        chip.MouseLeave += (_, _) => Paint();
        // the whole pill is the button: it takes the press (the text box would start a selection and keep the release)
        chip.PreviewMouseLeftButtonDown += (_, e) => { e.Handled = true; pressed = chip.CaptureMouse(); };
        chip.PreviewMouseLeftButtonUp += (_, e) =>
        {
            if (!pressed) return;
            e.Handled = true;
            pressed = false;
            bool inside = chip.InputHitTest(e.GetPosition(chip)) is not null;
            chip.ReleaseMouseCapture();
            if (inside) copy(p);
        };
        chip.LostMouseCapture += (_, _) => pressed = false;
        marks.Add((p.Copy, d => { done = d; Paint(); }));
        return new InlineUIContainer(chip) { BaselineAlignment = BaselineAlignment.Baseline, Tag = p.Text };
    }

    /// <summary>(1.8.4) A text inside a pill lays out its own line: the paragraph's tall line (room for the pills,
    /// <see cref="SmsHighlight.LineFor"/>) is inherited, and in it the words sank to the pill's bottom and were cut.</summary>
    private static void OwnLine(TextBlock t)
    {
        t.LineHeight = double.NaN;
        t.LineStackingStrategy = LineStackingStrategy.MaxHeight;
    }

    /// <summary>C: a chip in the row under the text - what it is, its value, a copy mark.</summary>
    private static UIElement RowChip(SmsPiece p, string accent, List<(string, Action<bool>)> marks, Action<SmsPiece> copy)
    {
        var kind = new TextBlock { Text = SmsTokens.Label(p.Kind!.Value), FontSize = 12, Foreground = Ui.Brush(Palette.TextDim), VerticalAlignment = VerticalAlignment.Center };
        string shown = p.Kind is SmsTokenKind.Email or SmsTokenKind.Link ? p.Text : p.Copy;
        var value = new TextBlock
        {
            Text = shown, FontSize = 12.5, FontWeight = FontWeights.SemiBold, Margin = new Thickness(6, 0, 0, 0), MaxWidth = 190,
            TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center,
        };
        if (Application.Current?.TryFindResource("MonoFont") is FontFamily mono) value.FontFamily = mono;
        var glyph = Glyph("", 11);
        glyph.Margin = new Thickness(7, 1, 0, 0);
        var row = new StackPanel { Orientation = Orientation.Horizontal };
        row.Children.Add(kind);
        row.Children.Add(value);
        row.Children.Add(glyph);
        var chip = new Border
        {
            CornerRadius = new CornerRadius(12),
            Padding = new Thickness(9, 3, 10, 4),
            Margin = new Thickness(0, 0, 6, 6),
            BorderThickness = new Thickness(1),
            Child = row,
            Cursor = Cursors.Hand,
            ToolTip = Tip(p),
            SnapsToDevicePixels = true,
        };
        bool done = false;
        void Paint()
        {
            chip.Background = done ? Ui.Brush(Palette.Ok, 0x29) : chip.IsMouseOver ? Ui.Brush("#222A35") : Ui.Brush(Palette.Panel2);
            chip.BorderBrush = done ? Ui.Brush(Palette.Ok, 0x99) : chip.IsMouseOver ? Ui.Brush(accent, 0x6B) : Ui.Brush(Palette.Line);
            value.Foreground = Ui.Brush(done ? Palette.Ok : accent);
            glyph.Foreground = Ui.Brush(done ? Palette.Ok : Palette.TextDim);
            glyph.Text = done ? "" : "";
        }
        Paint();
        chip.MouseEnter += (_, _) => Paint();
        chip.MouseLeave += (_, _) => Paint();
        chip.MouseLeftButtonUp += (_, e) => { e.Handled = true; copy(p); };
        marks.Add((p.Copy, d => { done = d; Paint(); }));
        return chip;
    }

    /// <summary>D: the one-time code large, the whole box a button to copy it.</summary>
    private static FrameworkElement BigCode(SmsPiece p, string accent, List<(string, Action<bool>)> marks, Action<SmsPiece> copy)
    {
        var label = new TextBlock { Text = SmsTokens.Label(p.Kind!.Value).ToUpperInvariant(), FontSize = 10.5, FontWeight = FontWeights.SemiBold, Foreground = Ui.Brush(Palette.TextDim) };
        var digits = new TextBlock
        {
            Text = p.Kind == SmsTokenKind.Code ? SmsTokens.Grouped(p.Copy) : p.Copy,
            FontSize = 24, FontWeight = FontWeights.SemiBold, Foreground = Ui.Brush(Palette.Text), Margin = new Thickness(0, 1, 0, 0),
            TextTrimming = TextTrimming.CharacterEllipsis,
        };
        if (Application.Current?.TryFindResource("MonoFont") is FontFamily mono) digits.FontFamily = mono;
        var left = new StackPanel();
        left.Children.Add(label);
        left.Children.Add(digits);
        var glyph = Glyph("", 13);
        var word = new TextBlock { Text = "Copy", FontSize = 12.5, FontWeight = FontWeights.SemiBold, Margin = new Thickness(6, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center };
        var right = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0, 2, 0) };
        right.Children.Add(glyph);
        right.Children.Add(word);
        var grid = new Grid();
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.Children.Add(left);
        Grid.SetColumn(right, 1);
        grid.Children.Add(right);
        var box = new Border
        {
            CornerRadius = new CornerRadius(12),
            Padding = new Thickness(12, 9, 12, 10),
            Margin = new Thickness(0, 10, 0, 0),
            BorderThickness = new Thickness(1),
            Child = grid,
            Cursor = Cursors.Hand,
            ToolTip = Tip(p),
            SnapsToDevicePixels = true,
        };
        var soft = ((SolidColorBrush)Ui.Brush(accent, 0x24)).Color;
        var info = ((SolidColorBrush)Ui.Brush(Palette.Info, 0x12)).Color;
        var wash = new LinearGradientBrush(soft, info, 20);
        wash.Freeze();
        bool done = false;
        void Paint()
        {
            box.Background = done ? Ui.Brush(Palette.Ok, 0x24) : wash;
            box.BorderBrush = done ? Ui.Brush(Palette.Ok) : Ui.Brush(accent, box.IsMouseOver ? (byte)0xFF : (byte)0x6B);
            var c = Ui.Brush(done ? Palette.Ok : accent);
            glyph.Foreground = c;
            word.Foreground = c;
            glyph.Text = done ? "" : "";
            word.Text = done ? "Copied" : "Copy";
        }
        Paint();
        box.MouseEnter += (_, _) => Paint();
        box.MouseLeave += (_, _) => Paint();
        box.MouseLeftButtonUp += (_, e) => { e.Handled = true; copy(p); };
        marks.Add((p.Copy, d => { done = d; Paint(); }));
        return box;
    }

    private static TextBlock Glyph(string g, double size)
    {
        var t = new TextBlock { Text = g, FontSize = size, VerticalAlignment = VerticalAlignment.Center };
        if (Application.Current?.TryFindResource("Glyph") is Style s) t.Style = s;
        t.FontSize = size;
        return t;
    }
}
