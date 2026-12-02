using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Controls;
using ZigmonNotifier.Core;
using ZigmonNotifier.Views;

namespace ZigmonNotifier;

// ---- (1.8.0, ZIGMon 5.68) a device's details and its name, from any window: a click on a device opens its details
// (controls.details), the right-click menu offers them, Rename where the key may (controls.configure). Both are ZIGMon's
// to allow - asked each time, and a change there is seen at once (the permissions' mark): taken away, the windows close.

internal sealed partial class AppController
{
    private readonly Dictionary<string, DetailWindow> _detailWindows = new(StringComparer.Ordinal);

    /// <summary>A device was renamed from the app: the windows showing it ask again.</summary>
    public event Action? DevicesRenamed;

    /// <summary>Whether a click on a device opens its details.</summary>
    public bool MayShowDetails => _controls.Details;
    public bool MayRename => _controls.Configure;

    public async Task<(DeviceDetail? Detail, string Message)> DetailAsync(string id)
    {
        var client = _client;
        if (client is null) return (null, "Not connected to ZIGMon just now.");
        try
        {
            return await Task.Run(() => client.DetailAsync(id, CancellationToken.None));
        }
        catch (ZigmonException ex)
        {
            return (null, ex.Message);
        }
        catch (Exception ex)
        {
            Log("detail: " + ex.GetType().Name);
            return (null, "ZIGMon could not be asked just now.");
        }
    }

    public async Task<(bool Ok, string Message, string? Name)> RenameAsync(string id, string name)
    {
        var client = _client;
        if (client is null) return (false, "Not connected to ZIGMon just now.", null);
        try
        {
            var r = await Task.Run(() => client.RenameAsync(id, name, CancellationToken.None));
            if (r.Ok)
            {
                _topicCache.Clear();
                DevicesRenamed?.Invoke();
                _service?.Nudge();
            }
            return r;
        }
        catch (ZigmonException ex)
        {
            return (false, ex.Message, null);
        }
        catch (Exception ex)
        {
            Log("rename: " + ex.GetType().Name);
            return (false, "ZIGMon could not be asked just now.", null);
        }
    }

    /// <summary>A device's details: its window brought to the front if open, else opened (rename: straight to its name).</summary>
    public void ShowDetails(IDeviceRef row, System.Windows.Window? owner, bool rename = false)
    {
        if (row.DeviceRef is not { } id || !DeviceRefs.IsValid(id) || !_controls.Details) return;
        if (_detailWindows.TryGetValue(id, out var open))
        {
            if (open.WindowState == System.Windows.WindowState.Minimized) open.WindowState = System.Windows.WindowState.Normal;
            BringForward(open);
            return;
        }
        var w = new DetailWindow(this, id, row.Name, rename);
        // centred on the window it came from, but never owned by it: an alert's card closes by itself, and the details
        // must not close (or minimise) with it
        if (owner is { IsVisible: true, WindowState: System.Windows.WindowState.Normal } && owner.ActualWidth > 0)
        {
            w.WindowStartupLocation = System.Windows.WindowStartupLocation.Manual;
            w.Left = owner.Left + (owner.ActualWidth - w.Width) / 2;
            w.Top = Math.Max(owner.Top, owner.Top + (owner.ActualHeight - w.Height) / 2);
            var area = System.Windows.SystemParameters.WorkArea;
            if (owner is AlertWindow or NoticeWindow || w.Top + 80 > area.Bottom || w.Left + 80 > area.Right || w.Left + w.Width < 80)
                w.WindowStartupLocation = System.Windows.WindowStartupLocation.CenterScreen;
        }
        else w.WindowStartupLocation = System.Windows.WindowStartupLocation.CenterScreen;
        w.Closed += (_, _) =>
        {
            if (_detailWindows.TryGetValue(id, out var x) && ReferenceEquals(x, w)) _detailWindows.Remove(id);
        };
        _detailWindows[id] = w;
        w.Show();
        BringForward(w);
    }

    /// <summary>The permissions changed: details taken away close their windows; the open ones read again (Rename may come or go).</summary>
    private void DetailsFollowPermissions()
    {
        foreach (var w in _detailWindows.Values.ToList())
        {
            if (!_controls.Details) w.Close();
            else _ = w.LoadAsync();
        }
    }

    /// <summary>
    /// The rows a device's right-click menu starts with, in every window: Details, Rename (each greyed with why while ZIGMon
    /// does not allow it), Copy the name. The window adds its own after them.
    /// </summary>
    public IEnumerable<Control> DeviceMenuItems(IDeviceRef row, System.Windows.Window owner)
    {
        bool has = row.DeviceRef is { } id && DeviceRefs.IsValid(id);
        var details = Menus.Item(_controls.Details ? "_Details…" : "Details (not allowed in ZIGMon)", "",
            () => ShowDetails(row, owner), has && _controls.Details, "Enter");
        if (!_controls.Details) details.ToolTip = "An administrator allows it in ZIGMon under Settings - Messages - Desktop app (Device details).";
        yield return details;
        var rename = Menus.Item(_controls.Configure ? "Re_name…" : "Rename (not allowed in ZIGMon)", "",
            () => ShowDetails(row, owner, rename: true), has && _controls.Configure && _controls.Details, "F2");
        if (!_controls.Configure) rename.ToolTip = "An administrator allows it in ZIGMon under Settings - Messages - Desktop app (Rename devices).";
        yield return rename;
        yield return Menus.Item("_Copy the name", "", () => Ui.CopyText(row.Name));
    }
}
