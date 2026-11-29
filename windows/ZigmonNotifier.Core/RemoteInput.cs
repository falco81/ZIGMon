using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

// ---- (1.4.4) the TV remote's input: the PC's keys, the wheel, a held button, typing as you go ----------
// Everything here is plain logic (no WPF), so it is tested: the Remote window turns WPF's keys into PcKey
// and runs what these say.

/// <summary>The PC keys the remote knows (the window maps WPF's Key to these; anything else is Other).</summary>
public enum PcKey
{
    Other,
    Up, Down, Left, Right, Enter, Escape, Backspace, Delete, Space, Tab, Home, End, PageUp, PageDown,
    Apps, F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
    NumPad0, NumPad1, NumPad2, NumPad3, NumPad4, NumPad5, NumPad6, NumPad7, NumPad8, NumPad9,
    Add, Subtract, Letter, V, K,
    MediaPlayPause, MediaStop, MediaNext, MediaPrev, VolumeUp, VolumeDown, VolumeMute,
    BrowserBack, BrowserHome, BrowserSearch,
}

[Flags]
public enum PcMods { None = 0, Ctrl = 1, Shift = 2, Alt = 4, Win = 8 }

/// <summary>What a PC key does on the TV, by what the TV can do.</summary>
public static class PcKeyMap
{
    /// <summary>
    /// The command for a key, or null when it sends nothing. <paramref name="typing"/>: letters, digits and the
    /// space bar type text (they come as text input, so here they send nothing); without it the digits are the
    /// number keys and the space bar is play/pause.
    /// </summary>
    public static RemoteCommand? Map(PcKey key, PcMods mods, RemoteCaps caps, bool typing)
    {
        if ((mods & (PcMods.Alt | PcMods.Win)) != 0) return null;
        bool ctrl = (mods & PcMods.Ctrl) != 0;
        switch (key)
        {
            case PcKey.Up: return ctrl ? RemoteCommand.Volume("up") : RemoteCommand.Key(RemoteKeys.Up);
            case PcKey.Down: return ctrl ? RemoteCommand.Volume("down") : RemoteCommand.Key(RemoteKeys.Down);
            case PcKey.Left: return ctrl ? RemoteCommand.Key(RemoteKeys.PrevFor(caps)) : RemoteCommand.Key(RemoteKeys.Left);
            case PcKey.Right: return ctrl ? RemoteCommand.Key(RemoteKeys.NextFor(caps)) : RemoteCommand.Key(RemoteKeys.Right);
            case PcKey.Enter: return RemoteCommand.Key(RemoteKeys.Ok);
            case PcKey.Escape:
            case PcKey.BrowserBack: return RemoteCommand.Key(RemoteKeys.Back);
            case PcKey.Backspace:
                // typing: the TV's own text field loses its last letter; else Back, as on a remote
                return RemoteCommand.Key(typing && caps.Backspace ? RemoteKeys.Backspace : RemoteKeys.Back);
            case PcKey.Delete: return caps.Has(RemoteKeys.Delete) ? RemoteCommand.Key(RemoteKeys.Delete) : null;
            case PcKey.Tab: return caps.Has(RemoteKeys.Tab) ? RemoteCommand.Key(RemoteKeys.Tab) : null;
            case PcKey.Home:
            case PcKey.BrowserHome: return RemoteCommand.Key(RemoteKeys.Home);
            case PcKey.End: return RemoteCommand.Key(caps.Has(RemoteKeys.Exit) ? RemoteKeys.Exit : RemoteKeys.Back);
            case PcKey.PageUp:
                return caps.Channels ? RemoteCommand.Channel("up") : caps.Has(RemoteKeys.PageUp) ? RemoteCommand.Key(RemoteKeys.PageUp) : null;
            case PcKey.PageDown:
                return caps.Channels ? RemoteCommand.Channel("down") : caps.Has(RemoteKeys.PageDown) ? RemoteCommand.Key(RemoteKeys.PageDown) : null;
            case PcKey.Apps: return RemoteCommand.Key(RemoteKeys.Menu);
            case PcKey.F1: return caps.Has(RemoteKeys.Info) ? RemoteCommand.Key(RemoteKeys.Info) : null;
            case PcKey.F2: return caps.Has(RemoteKeys.Guide) ? RemoteCommand.Key(RemoteKeys.Guide) : null;
            case PcKey.BrowserSearch: return caps.Has(RemoteKeys.Search) ? RemoteCommand.Key(RemoteKeys.Search) : null;
            case PcKey.Space: return typing ? null : RemoteCommand.Key(RemoteKeys.PlayPauseFor(caps));
            // + and - are the volume; while typing they are letters like the others
            case PcKey.Add: return typing ? null : RemoteCommand.Volume("up");
            case PcKey.Subtract: return typing ? null : RemoteCommand.Volume("down");
            case PcKey.MediaPlayPause: return RemoteCommand.Key(RemoteKeys.PlayPauseFor(caps));
            case PcKey.MediaStop: return RemoteCommand.Key(RemoteKeys.Stop);
            case PcKey.MediaNext: return RemoteCommand.Key(RemoteKeys.NextFor(caps));
            case PcKey.MediaPrev: return RemoteCommand.Key(RemoteKeys.PrevFor(caps));
            case PcKey.VolumeUp: return RemoteCommand.Volume("up");
            case PcKey.VolumeDown: return RemoteCommand.Volume("down");
            case PcKey.VolumeMute: return caps.Mute ? RemoteCommand.Volume("mute") : null;
        }
        if (Digit(key) is { } n)
            return typing || !caps.Numbers ? null : RemoteCommand.Key(RemoteKeys.Digit(n));
        return null;
    }

    /// <summary>0-9 for the digit keys of the row and the number pad, else null.</summary>
    public static int? Digit(PcKey key) => key switch
    {
        >= PcKey.D0 and <= PcKey.D9 => key - PcKey.D0,
        >= PcKey.NumPad0 and <= PcKey.NumPad9 => key - PcKey.NumPad0,
        _ => null,
    };

    /// <summary>The keys the capture help lists, in words.</summary>
    public static readonly IReadOnlyList<(string Keys, string Does)> Help = new[]
    {
        ("Arrows, Enter", "move, OK"),
        ("Esc, Backspace", "Back (Backspace deletes while typing over Bluetooth)"),
        ("Home, End", "Home, Exit"),
        ("Page Up / Down", "channel up / down"),
        ("Ctrl + ↑ / ↓, + / −, volume keys", "volume"),
        ("Space, media keys", "play / pause, previous, next, stop"),
        ("Menu key, F1, F2", "Menu, Info, Guide"),
        ("Letters and digits", "typed on the TV (or the number keys)"),
        ("Ctrl + V", "paste the clipboard as text"),
        ("Hold Esc, or Ctrl + Shift + K", "stop sending the keyboard"),
    };
}

/// <summary>What one key event comes to while the keyboard goes to the TV (or not).</summary>
public enum CaptureStepKind
{
    /// <summary>Not the remote's: the window handles it as it always does.</summary>
    None,
    /// <summary>The remote's, but nothing to send (an unknown key, a repeat Windows makes).</summary>
    Swallow,
    /// <summary>Send this once.</summary>
    Send,
    /// <summary>Send this now and again while the key is held (the hold-repeat).</summary>
    Hold,
    /// <summary>The held key was let go.</summary>
    Release,
    /// <summary>Paste the clipboard as text.</summary>
    Paste,
    /// <summary>The keyboard goes to the TV from now on.</summary>
    Started,
    /// <summary>The keyboard is the PC's again.</summary>
    Stopped,
}

public sealed record CaptureStep(CaptureStepKind Kind, RemoteCommand? Command = null)
{
    public static readonly CaptureStep None = new(CaptureStepKind.None);
    public static readonly CaptureStep Swallow = new(CaptureStepKind.Swallow);
    public bool Handled => Kind != CaptureStepKind.None;
}

/// <summary>
/// (1.4.4) The keyboard sent to the TV while the Remote window has the focus and capture is on. Esc pressed
/// briefly is Back; held (<see cref="EscHold"/>) it gives the keyboard back, as does Ctrl + Shift + K (which
/// also turns it on). Alt and Windows-key combinations are never taken, so Alt + F4 and Alt + Tab work. A key
/// held down repeats by the app's own pace (<see cref="HoldRepeater"/>), not Windows' repeat.
/// </summary>
public sealed class KeyCapture
{
    public static readonly TimeSpan EscHold = TimeSpan.FromMilliseconds(900);

    private DateTimeOffset? _escDown;
    private PcKey? _held;

    public bool On { get; private set; }
    public event Action<bool>? Changed;

    public void Set(bool on)
    {
        if (on == On) return;
        On = on;
        _escDown = null;
        _held = null;
        Changed?.Invoke(on);
    }

    public static bool IsToggle(PcKey key, PcMods mods) => key == PcKey.K && mods == (PcMods.Ctrl | PcMods.Shift);

    /// <summary>A key went down (<paramref name="repeat"/>: Windows' auto-repeat of a key already down).</summary>
    public CaptureStep KeyDown(PcKey key, PcMods mods, bool repeat, DateTimeOffset now, RemoteCaps caps, bool typing)
    {
        if (IsToggle(key, mods))
        {
            if (repeat) return CaptureStep.Swallow;
            bool was = On;
            Set(!On);
            return new CaptureStep(was ? CaptureStepKind.Stopped : CaptureStepKind.Started);
        }
        if (!On) return CaptureStep.None;
        if ((mods & (PcMods.Alt | PcMods.Win)) != 0) return CaptureStep.None;
        if (key == PcKey.Escape)
        {
            if (!repeat) _escDown = now;
            else _escDown ??= now;
            return HeldEsc(now) ? Stop() : CaptureStep.Swallow;
        }
        if (key == PcKey.V && mods == PcMods.Ctrl) return repeat ? CaptureStep.Swallow : new CaptureStep(CaptureStepKind.Paste);
        // typing: a letter's key is left alone, so Windows makes it the letter of the keyboard's own layout (text input)
        if (typing && IsTypingKey(key) && (mods & PcMods.Ctrl) == 0) return CaptureStep.None;
        if (repeat) return CaptureStep.Swallow;
        var cmd = PcKeyMap.Map(key, mods, caps, typing);
        if (cmd is null) return CaptureStep.Swallow;
        if (cmd.Repeats)
        {
            _held = key;
            return new CaptureStep(CaptureStepKind.Hold, cmd);
        }
        return new CaptureStep(CaptureStepKind.Send, cmd);
    }

    /// <summary>The keys that are letters while typing: letters, digits, the space bar, + and -, punctuation.</summary>
    public static bool IsTypingKey(PcKey key) =>
        key is PcKey.Letter or PcKey.Space or PcKey.Other or PcKey.Add or PcKey.Subtract or PcKey.V or PcKey.K
        || PcKeyMap.Digit(key) is not null;

    public CaptureStep KeyUp(PcKey key, DateTimeOffset now)
    {
        if (!On) return CaptureStep.None;
        if (key == PcKey.Escape)
        {
            if (_escDown is null) return CaptureStep.Swallow;
            bool held = HeldEsc(now);
            _escDown = null;
            return held ? Stop() : new CaptureStep(CaptureStepKind.Send, RemoteCommand.Key(RemoteKeys.Back));
        }
        if (_held == key)
        {
            _held = null;
            return new CaptureStep(CaptureStepKind.Release);
        }
        return CaptureStep.Swallow;
    }

    /// <summary>Called by a timer while Esc is down: once it has been held long enough, the keyboard is given back.</summary>
    public CaptureStep Tick(DateTimeOffset now) => On && _escDown is not null && HeldEsc(now) ? Stop() : CaptureStep.Swallow;

    /// <summary>The window lost the focus: whatever is held is let go (the keyboard stays the TV's once it is back).</summary>
    public bool LostFocus()
    {
        bool had = _held is not null;
        _held = null;
        _escDown = null;
        return had;
    }

    /// <summary>How long Esc has been down, for the window's "keep holding" hint; null when it is not.</summary>
    public TimeSpan? EscHeldFor(DateTimeOffset now) => _escDown is { } d ? now - d : null;

    private bool HeldEsc(DateTimeOffset now) => _escDown is { } d && now - d >= EscHold;

    private CaptureStep Stop()
    {
        Set(false);
        return new CaptureStep(CaptureStepKind.Stopped);
    }
}

/// <summary>Starts a tick after a while and again every so often until stopped (a DispatcherTimer in the app).</summary>
public interface IRepeatTimer
{
    void Start(TimeSpan first, TimeSpan every, Action tick);
    void Stop();
}

/// <summary>
/// (1.4.4) A button (or a PC key) held down: sent at once, then - after <see cref="FirstDelay"/> - again every
/// <see cref="Every"/> until let go. A tick is skipped while the last one is still on its way (a slow TV gets no
/// queue of presses), and a hold ends by itself after <see cref="Longest"/> in case the let-go is lost. Only what
/// repeats on a remote repeats here (<see cref="RemoteCommand.Repeats"/>): OK, power, an app are sent once.
/// </summary>
public sealed class HoldRepeater
{
    public static readonly TimeSpan FirstDelay = TimeSpan.FromMilliseconds(450);
    public static readonly TimeSpan Every = TimeSpan.FromMilliseconds(160);
    public static readonly TimeSpan Longest = TimeSpan.FromSeconds(20);

    private readonly Func<RemoteCommand, Task<bool>> _send;
    private readonly IRepeatTimer _timer;
    private readonly Func<DateTimeOffset> _now;
    private RemoteCommand? _held;
    private DateTimeOffset _since;
    private bool _busy;
    private int _hold;

    /// <param name="send">Sends one; false when it was refused (the hold stops then).</param>
    public HoldRepeater(Func<RemoteCommand, Task<bool>> send, IRepeatTimer timer, Func<DateTimeOffset> now)
    {
        _send = send;
        _timer = timer;
        _now = now;
    }

    public RemoteCommand? Held => _held;
    public int Repeats { get; private set; }

    /// <summary>Pressed: sent now; held, it repeats.</summary>
    public void Press(RemoteCommand cmd)
    {
        Release();
        if (!cmd.Repeats)
        {
            _ = Fire(cmd, ++_hold);
            return;
        }
        _held = cmd;
        _since = _now();
        Repeats = 0;
        int hold = ++_hold;
        _ = Fire(cmd, hold);
        _timer.Start(FirstDelay, Every, () => Tick(hold));
    }

    /// <summary>Let go (or the window lost the focus).</summary>
    public void Release()
    {
        if (_held is null) return;
        _held = null;
        _timer.Stop();
    }

    private void Tick(int hold)
    {
        if (hold != _hold || _held is not { } cmd) return;
        if (_now() - _since > Longest)
        {
            Release();
            return;
        }
        if (_busy) return;
        Repeats++;
        _ = Fire(cmd, hold);
    }

    private async Task Fire(RemoteCommand cmd, int hold)
    {
        _busy = true;
        bool ok;
        try
        {
            ok = await _send(cmd).ConfigureAwait(true);
        }
        catch
        {
            ok = false;
        }
        finally
        {
            _busy = false;
        }
        if (!ok && hold == _hold) Release();
    }
}

/// <summary>One step of typing as you go: delete this many letters on the TV, then type this.</summary>
public sealed record LiveStep(int Deletes, string Insert, string Sent, bool OutOfStep)
{
    public bool Nothing => Deletes == 0 && Insert.Length == 0 && !OutOfStep;
}

/// <summary>
/// (1.4.4) "Send as you type": what the TV still needs so that its text field says what the box says. What was
/// sent and what the box says now share a start; the rest of what was sent is deleted (Backspace - only a
/// Bluetooth remote has it; without, the two are out of step), and the rest of the box is typed. Spaces at the
/// end wait for the next letter where the TV is typed on over the network (ZIGMon trims a text's end there).
/// At most <see cref="RemoteText.Most"/> letters a step.
/// </summary>
public static class LiveTyping
{
    public const int MostDeletes = 60;

    public static LiveStep Next(string sent, string box, bool backspace, bool spacesAtEnd)
    {
        sent ??= "";
        box = RemoteText.Clean(box);
        int p = 0;
        while (p < sent.Length && p < box.Length && sent[p] == box[p]) p++;
        int deletes = sent.Length - p;
        if (deletes > 0 && !backspace) return new LiveStep(0, "", sent, true);
        deletes = Math.Min(deletes, MostDeletes);
        string kept = sent[..(sent.Length - deletes)];
        if (kept.Length > p) return new LiveStep(deletes, "", kept, false); // more to delete next time
        string insert = box[p..];
        if (!spacesAtEnd) insert = insert.TrimEnd(' ');
        if (insert.Length > RemoteText.Most) insert = insert[..RemoteText.Most];
        return new LiveStep(deletes, insert, kept + insert, false);
    }
}

/// <summary>
/// (1.4.4) Letters typed while the keyboard goes to the TV: gathered for a moment and sent as one text (fewer
/// requests than one a letter); Backspace takes back a letter not sent yet, else deletes on the TV.
/// </summary>
public sealed class TypingBuffer
{
    private readonly System.Text.StringBuilder _pending = new();

    public int Length => _pending.Length;

    public void Add(string text) => _pending.Append(RemoteText.Clean(text));

    /// <summary>True when a letter not yet sent was taken back; false when the TV's own letter must go.</summary>
    public bool Backspace()
    {
        if (_pending.Length == 0) return false;
        _pending.Length--;
        return true;
    }

    /// <summary>
    /// What to send now (at most <see cref="RemoteText.Most"/>): where spaces at the end cannot be typed, they
    /// wait - unless <paramref name="final"/>, when they are dropped (a text never ends in a space over the network).
    /// </summary>
    public string Take(bool spacesAtEnd, bool final = false)
    {
        string all = _pending.ToString();
        string send = spacesAtEnd ? all : all.TrimEnd(' ');
        if (send.Length > RemoteText.Most) send = send[..RemoteText.Most];
        _pending.Remove(0, send.Length);
        if (final && !spacesAtEnd && _pending.ToString().Trim(' ').Length == 0) _pending.Clear();
        return send;
    }

    public void Clear() => _pending.Clear();
}

/// <summary>What the mouse wheel does over the Remote window (Settings → TV remote).</summary>
public enum WheelMode { Volume, Channel, Arrows, Nothing }

public static class RemoteWheel
{
    public static readonly IReadOnlyList<(WheelMode Mode, string Id, string Label)> All = new[]
    {
        (WheelMode.Volume, "volume", "Volume"),
        (WheelMode.Channel, "channel", "Channel up / down"),
        (WheelMode.Arrows, "arrows", "Up / down arrows"),
        (WheelMode.Nothing, "nothing", "Nothing"),
    };

    public static WheelMode FromId(string? id) => All.FirstOrDefault(x => x.Id == id).Id is null ? WheelMode.Volume
        : All.First(x => x.Id == id).Mode;

    public static string Id(WheelMode m) => All.First(x => x.Mode == m).Id;

    /// <summary>The command for one notch up (or down), or null.</summary>
    public static RemoteCommand? For(WheelMode mode, bool up, RemoteCaps caps) => mode switch
    {
        WheelMode.Volume => RemoteCommand.Volume(up ? "up" : "down"),
        WheelMode.Channel => caps.Channels ? RemoteCommand.Channel(up ? "up" : "down") : null,
        WheelMode.Arrows => RemoteCommand.Key(up ? RemoteKeys.Up : RemoteKeys.Down),
        _ => null,
    };
}

/// <summary>A wheel's turns in notches: a mouse gives 120 a notch, a touchpad small bits that add up.</summary>
public sealed class WheelAccumulator
{
    public const int Notch = 120;
    public const int MostAtOnce = 4;
    private int _sum;

    /// <summary>Whole notches turned now: positive up, negative down (at most <see cref="MostAtOnce"/> either way).</summary>
    public int Add(int delta)
    {
        if (delta == 0) return 0;
        if (Math.Sign(delta) != Math.Sign(_sum)) _sum = 0;   // turned the other way: start again
        _sum += delta;
        int n = _sum / Notch;
        _sum -= n * Notch;
        return Math.Clamp(n, -MostAtOnce, MostAtOnce);
    }
}

/// <summary>(1.4.4) The global shortcut that opens the remote (off by default): a few that Windows leaves free.</summary>
public sealed record RemoteHotkey(string Id, string Label, uint Modifiers, uint VirtualKey);

public static class RemoteHotkeys
{
    // RegisterHotKey's MOD_ALT 1, MOD_CONTROL 2, MOD_SHIFT 4, MOD_NOREPEAT 0x4000
    public const uint ModAlt = 1, ModCtrl = 2, ModShift = 4, ModNoRepeat = 0x4000;

    public static readonly IReadOnlyList<RemoteHotkey> All = new RemoteHotkey[]
    {
        new("ctrl+alt+r", "Ctrl + Alt + R", ModCtrl | ModAlt, 0x52),
        new("ctrl+shift+r", "Ctrl + Shift + R", ModCtrl | ModShift, 0x52),
        new("ctrl+alt+t", "Ctrl + Alt + T", ModCtrl | ModAlt, 0x54),
        new("ctrl+alt+f12", "Ctrl + Alt + F12", ModCtrl | ModAlt, 0x7B),
    };

    public const string DefaultId = "ctrl+alt+r";

    public static RemoteHotkey For(string? id) => All.FirstOrDefault(h => h.Id == id) ?? All.First(h => h.Id == DefaultId);
}

/// <summary>(1.4.4) settings.json "remote": the TV remote's own choices. The keyboard capture always starts off.</summary>
public sealed class RemoteSettings
{
    /// <summary>The TV or remote chosen last (tv:… or remote:…), opened again next time.</summary>
    public string? LastDevice { get; set; }
    /// <summary>The global shortcut that opens the remote: off unless switched on in Settings.</summary>
    public bool Hotkey { get; set; }
    public string HotkeyId { get; set; } = RemoteHotkeys.DefaultId;
    /// <summary>What the mouse wheel does over the remote: volume, channel, arrows, nothing.</summary>
    public string Wheel { get; set; } = "volume";
    /// <summary>While the keyboard goes to the TV: letters and digits type text (off: digits are the number keys).</summary>
    public bool TypeLetters { get; set; } = true;
    /// <summary>The "Type on TV" box sends as you type (where the TV can).</summary>
    public bool Live { get; set; }
    /// <summary>Enter after the text is sent from the box.</summary>
    public bool Enter { get; set; }
    /// <summary>The remote stays above other windows.</summary>
    public bool OnTop { get; set; }

    public WheelMode WheelMode => RemoteWheel.FromId(Wheel);

    public static RemoteSettings Sanitize(RemoteSettings? s)
    {
        var c = new RemoteSettings();
        if (s is null) return c;
        c.LastDevice = RemoteIds.IsValid(s.LastDevice) ? s.LastDevice : null;
        c.Hotkey = s.Hotkey;
        c.HotkeyId = RemoteHotkeys.For(s.HotkeyId).Id;
        c.Wheel = RemoteWheel.Id(RemoteWheel.FromId(s.Wheel));
        c.TypeLetters = s.TypeLetters;
        c.Live = s.Live;
        c.Enter = s.Enter;
        c.OnTop = s.OnTop;
        return c;
    }
}

/// <summary>(1.4.4) Which device the remote opens on: the one used last when it is still there, else the first one on.</summary>
public static class RemotePick
{
    public static RemoteDevice? Choose(IReadOnlyList<RemoteDevice> devices, string? last)
    {
        if (devices.Count == 0) return null;
        return devices.FirstOrDefault(d => d.Id == last)
            ?? devices.FirstOrDefault(d => d.On == true || d.IsRemote && d.Connected)
            ?? devices[0];
    }
}

/// <summary>
/// (1.4.4) What a button of the Remote window sends, and whether the TV has it. A button says what it is by a
/// spec: "key:KEY_UP", "volume:up", "channel:down", "power:toggle", "media:playpause|next|prev" (the TV's own
/// key for it: play/pause or play, next or fast forward).
/// </summary>
public static class RemoteButtons
{
    public static (RemoteCommand? Command, bool Enabled) Resolve(string? spec, RemoteCaps? caps)
    {
        if (string.IsNullOrEmpty(spec) || caps is null) return (null, false);
        int at = spec.IndexOf(':');
        if (at <= 0) return (null, false);
        string head = spec[..at], arg = spec[(at + 1)..];
        switch (head)
        {
            case "key":
                return RemoteIds.IsKeyCode(arg) ? (RemoteCommand.Key(arg), caps.Has(arg)) : (null, false);
            case "volume":
                if (arg is not ("up" or "down" or "mute")) return (null, false);
                return (RemoteCommand.Volume(arg), arg == "mute" ? caps.Mute : caps.Volume);
            case "channel":
                return arg is "up" or "down" ? (RemoteCommand.Channel(arg), caps.Channels) : (null, false);
            case "power":
                return arg is "toggle" or "on" or "off" ? (RemoteCommand.Power(arg), caps.Power) : (null, false);
            case "media":
                string? code = arg switch
                {
                    "playpause" => RemoteKeys.PlayPauseFor(caps),
                    "next" => RemoteKeys.NextFor(caps),
                    "prev" => RemoteKeys.PrevFor(caps),
                    _ => null,
                };
                return code is null ? (null, false) : (RemoteCommand.Key(code), caps.Has(code));
            default:
                return (null, false);
        }
    }

    /// <summary>The number pad: 1-9, then the previous channel, 0 and the channel list where the TV has them.</summary>
    public static IReadOnlyList<(string Label, string Spec)> NumberPad(RemoteCaps caps)
    {
        var keys = new List<(string, string)>();
        for (int i = 1; i <= 9; i++) keys.Add((i.ToString(System.Globalization.CultureInfo.InvariantCulture), "key:" + RemoteKeys.Digit(i)));
        keys.Add(caps.Has("KEY_PRECH") ? ("Prev", "key:KEY_PRECH") : ("", ""));
        keys.Add(("0", "key:" + RemoteKeys.Digit(0)));
        keys.Add(caps.Has("KEY_CH_LIST") ? ("List", "key:KEY_CH_LIST") : caps.Has(RemoteKeys.Guide) ? ("Guide", "key:" + RemoteKeys.Guide) : ("", ""));
        return keys;
    }
}
