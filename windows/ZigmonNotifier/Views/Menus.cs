using System;
using System.Collections.Generic;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.1) Right-click menus made in code, in the theme's dark style (Theme.xaml: DarkMenu,
/// DarkMenuItem, MenuLine). Shift+F10 and the Menu key open them too: WPF raises the same
/// ContextMenuOpening for the keyboard, with the cursor at -1.
/// </summary>
internal static class Menus
{
    public static ContextMenu New()
    {
        var m = new ContextMenu();
        if (Application.Current?.TryFindResource("DarkMenu") is Style s) m.Style = s;
        return m;
    }

    /// <summary>One row: an icon glyph (Segoe Fluent Icons), the words (with _ for the access key), what it does.</summary>
    public static MenuItem Item(string header, string glyph, Action click, bool enabled = true, string? gesture = null, bool danger = false)
    {
        var item = new MenuItem
        {
            Header = header,
            IsEnabled = enabled,
            InputGestureText = gesture ?? "",
            Icon = new TextBlock
            {
                Text = glyph,
                FontSize = 12,
                FontFamily = Application.Current?.TryFindResource("IconFont") as FontFamily ?? new FontFamily("Segoe Fluent Icons, Segoe MDL2 Assets"),
                Foreground = danger ? Ui.Brush(Palette.Crit) : Ui.Brush(Palette.TextDim),
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
            },
        };
        if (Application.Current?.TryFindResource("DarkMenuItem") is Style s) item.Style = s;
        if (danger) item.Foreground = Ui.Brush(Palette.Crit);
        item.Click += (_, _) => click();
        return item;
    }

    /// <summary>A row with a tick when on.</summary>
    public static MenuItem Toggle(string header, bool on, Action click)
    {
        var item = Item(header, "", click);
        item.IsCheckable = false; // the click decides; the tick only shows the state
        item.IsChecked = on;
        return item;
    }

    public static Separator Line()
    {
        var s = new Separator();
        if (Application.Current?.TryFindResource("MenuLine") is Style st) s.Style = st;
        return s;
    }

    /// <summary>
    /// (1.8.0) A window's own right-click menu, wherever nothing else has one: what the window offers there (built at the
    /// moment, may be empty), then Close. Fields keep theirs (cut, copy, paste); an element with a menu of its own keeps it.
    /// </summary>
    public static void ForWindow(Window w, Func<DependencyObject?, IEnumerable<Control>>? extra = null, string closeWords = "C_lose", Action? close = null)
    {
        w.ContextMenu = New();
        w.ContextMenuOpening += (_, e) =>
        {
            var src = e.OriginalSource as DependencyObject;
            for (var d = src; d is not null and not Window; d = d is Visual ? VisualTreeHelper.GetParent(d) : LogicalTreeHelper.GetParent(d))
                if (d is TextBoxBase or PasswordBox or ComboBox || d is FrameworkElement { ContextMenu: not null } fe && !ReferenceEquals(fe, w))
                    return;
            var m = New();
            if (extra is not null)
            {
                int before = m.Items.Count;
                foreach (var item in extra(src)) m.Items.Add(item);
                if (m.Items.Count > before) m.Items.Add(Line());
            }
            m.Items.Add(Item(closeWords, "\uE711", close ?? w.Close, true, "Esc"));
            Open(m, w, e);
        };
    }

    /// <summary>
    /// Opens a menu built for this moment. From the mouse it opens at the pointer; from the keyboard
    /// (Shift+F10, the Menu key) under the element it is about.
    /// </summary>
    public static void Open(ContextMenu menu, UIElement target, ContextMenuEventArgs e)
    {
        e.Handled = true;
        if (menu.Items.Count == 0) return;
        bool keyboard = e.CursorLeft < 0 && e.CursorTop < 0;
        menu.PlacementTarget = target;
        if (keyboard)
        {
            menu.Placement = PlacementMode.Bottom;
            menu.HorizontalOffset = 16;
            menu.VerticalOffset = -6;
        }
        else
        {
            menu.Placement = PlacementMode.MousePoint;
            menu.HorizontalOffset = 0;
            menu.VerticalOffset = 0;
        }
        menu.IsOpen = true;
        // from the keyboard the first row is highlighted, so the arrows and Enter work at once
        if (keyboard)
            menu.Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Input, new Action(() =>
            {
                foreach (var i in menu.Items)
                    if (i is MenuItem { IsEnabled: true } mi) { mi.Focus(); break; }
            }));
    }
}
