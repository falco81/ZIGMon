using System;
using System.Runtime.InteropServices;
using System.Windows.Interop;
using ZigmonNotifier.Core;

namespace ZigmonNotifier;

/// <summary>
/// (1.4.4) The shortcut that opens the TV remote from anywhere - off unless switched on in Settings → TV remote.
/// Windows' own RegisterHotKey on a message-only window of this app: nothing listens on the network, and only
/// that one key combination is seen (never the other keys typed).
/// </summary>
internal sealed class GlobalHotkey : IDisposable
{
    private const int WM_HOTKEY = 0x0312;
    private const int Id = 0x5A4D; // "ZM"
    private static readonly IntPtr HWND_MESSAGE = new(-3);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool RegisterHotKey(IntPtr hwnd, int id, uint modifiers, uint vk);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool UnregisterHotKey(IntPtr hwnd, int id);

    private readonly HwndSource _source;
    private readonly Action _pressed;
    private bool _registered;

    public GlobalHotkey(Action pressed)
    {
        _pressed = pressed;
        _source = new HwndSource(new HwndSourceParameters("ZIGMon Notifier hotkey") { ParentWindow = HWND_MESSAGE, Width = 0, Height = 0 });
        _source.AddHook(Hook);
    }

    /// <summary>Why the shortcut is not working (taken by another app), or null.</summary>
    public string? Problem { get; private set; }

    /// <summary>The shortcut as Settings says: registered when on, let go when off.</summary>
    public void Apply(RemoteSettings s)
    {
        Release();
        Problem = null;
        if (!s.Hotkey) return;
        var k = RemoteHotkeys.For(s.HotkeyId);
        _registered = RegisterHotKey(_source.Handle, Id, k.Modifiers | RemoteHotkeys.ModNoRepeat, k.VirtualKey);
        if (!_registered) Problem = k.Label + " is taken by another app - choose another shortcut.";
    }

    private IntPtr Hook(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (msg == WM_HOTKEY && wParam.ToInt32() == Id)
        {
            handled = true;
            _pressed();
        }
        return IntPtr.Zero;
    }

    private void Release()
    {
        if (!_registered) return;
        UnregisterHotKey(_source.Handle, Id);
        _registered = false;
    }

    public void Dispose()
    {
        Release();
        _source.RemoveHook(Hook);
        _source.Dispose();
    }
}
