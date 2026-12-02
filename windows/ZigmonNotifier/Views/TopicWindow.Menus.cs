using System;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

// ---- (1.8.0) a right-click menu everywhere in a topic window, and a device's details on a click ---------------------------
// Over a device (a battery, a window, a socket, a Zigbee device, one offline, a node of the map): its Details, Rename (each
// greyed with why while ZIGMon does not allow it), Copy the name - and a socket's switches. Anywhere: Read it again, Find,
// Close. A click on a device opens its details when the key may (controls.details); the switches, the fields and the
// buttons keep their own clicks.

public partial class TopicWindow
{
    private IDeviceRef? _pressed;
    private object? _hoverSource;

    private void WireMenus()
    {
        Root.ContextMenu = Menus.New();
        Root.ContextMenuOpening += OnRootMenu;
        Root.PreviewMouseLeftButtonDown += (_, e) => _pressed = ClickableRow(e.OriginalSource as DependencyObject);
        Root.MouseLeftButtonUp += OnRowClick;
        Root.PreviewMouseMove += OnHover;
        _app.DevicesRenamed += OnRenamed;
        Closed += (_, _) => _app.DevicesRenamed -= OnRenamed;
    }

    private void OnRenamed() => _ = RefreshAsync();

    /// <summary>The device a click is about - not when it landed on a switch, a button, a field or a link of the row.</summary>
    private static IDeviceRef? ClickableRow(DependencyObject? d)
    {
        if (d is null || Ui.FindParent<ButtonBase>(d) is not null || Ui.FindParent<TextBoxBase>(d) is not null
            || Ui.FindParent<ScrollBar>(d) is not null || Ui.FindParent<System.Windows.Documents.Hyperlink>(d) is not null)
            return null;
        return Ui.DeviceRowAt(d);
    }

    private void OnRowClick(object sender, MouseButtonEventArgs e)
    {
        var row = ClickableRow(e.OriginalSource as DependencyObject);
        var pressed = _pressed;
        _pressed = null;
        if (row is null || !_app.MayShowDetails || !ReferenceEquals(row, pressed)) return;
        e.Handled = true;
        _app.ShowDetails(row, this);
    }

    /// <summary>A hand over a device that opens: worked out only when the element under the mouse changes.</summary>
    private void OnHover(object sender, MouseEventArgs e)
    {
        if (ReferenceEquals(e.OriginalSource, _hoverSource)) return;
        _hoverSource = e.OriginalSource;
        Root.Cursor = _app.MayShowDetails && ClickableRow(e.OriginalSource as DependencyObject) is not null ? Cursors.Hand : null;
    }

    private void OnRootMenu(object sender, ContextMenuEventArgs e)
    {
        var src = e.OriginalSource as DependencyObject;
        if (src is not null && Ui.FindParent<TextBoxBase>(src) is not null) return;   // a field keeps its own (cut, copy, paste)
        IDeviceRef? row = src is null ? null : Ui.DeviceRowAt(src);
        if (row is null && src is not null && Ui.FindParent<ZigbeeMapCanvas>(src) is { } canvas
            && canvas.NodeAt(Mouse.GetPosition(canvas)) is { } node)
            row = new DeviceRefOf(node.Id, node.Name);
        var m = Menus.New();
        if (row is not null)
        {
            foreach (var item in _app.DeviceMenuItems(row, this)) m.Items.Add(item);
            if (row is PlugRow { Id: { } id } plug)
            {
                m.Items.Add(Menus.Line());
                m.Items.Add(Menus.Item("Switch _on", "", () => _ = SwitchAsync(id, true, false, null), plug.CanSwitch));
                m.Items.Add(Menus.Item("Switch o_ff", "", () => _ = SwitchAsync(id, false, false, null), plug.CanSwitch));
                m.Items.Add(Menus.Item("Switch on and _keep it on (the rules leave it alone)", "", () => _ = SwitchAsync(id, true, true, null), plug.CanSwitch));
                m.Items.Add(Menus.Item("Switch off and _give it back to the rules", "", () => _ = SwitchAsync(id, false, true, null), plug.CanSwitch));
            }
            m.Items.Add(Menus.Line());
        }
        m.Items.Add(Menus.Item("_Read it again", "", () => _ = RefreshAsync(), true, "F5"));
        var find = Topic == TopicNames.Batteries ? BattSearch : Topic == TopicNames.Offline ? OfflineSearch : Topic == TopicNames.ZigbeeMap ? MapFind : null;
        if (find is not null)
            m.Items.Add(Menus.Item("_Find…", "", () => { find.Focus(); find.SelectAll(); }, true, "Ctrl+F"));
        m.Items.Add(Menus.Item("C_lose", "", Close, true, "Esc"));
        Menus.Open(m, row is null ? Root : (UIElement?)(src as UIElement) ?? Root, e);
    }
}
