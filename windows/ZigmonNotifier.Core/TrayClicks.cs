using System;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core;

/// <summary>(1.4.3) What a mouse action on the tray icon can do. Right-click always opens the menu.</summary>
public enum TrayAction
{
    Nothing,
    Menu,
    Messages,
    Compose,
    Contacts,
    Sensors,
    OpenZigmon,
    AlertSettings,
    PauseResume,
    TestAlert,
    Connection,
    /// <summary>(1.4.4) The TV remote.</summary>
    Remote,
}

/// <summary>(1.4.3) The mouse actions on the tray icon that can be set in Settings.</summary>
public enum TrayGesture
{
    Click,
    DoubleClick,
    MiddleClick,
    CtrlClick,
    ShiftClick,
}

/// <summary>One choice of the drop-downs: the action, its id in settings.json, and its words.</summary>
public sealed record TrayActionInfo(TrayAction Action, string Id, string Label);

/// <summary>(1.4.3) The tray actions, their ids in settings.json and their words.</summary>
public static class TrayActions
{
    public static readonly IReadOnlyList<TrayActionInfo> All = new TrayActionInfo[]
    {
        new(TrayAction.Menu, "menu", "Show the tray menu"),
        new(TrayAction.Messages, "messages", "Messages"),
        new(TrayAction.Compose, "compose", "Write an SMS"),
        new(TrayAction.Contacts, "contacts", "Contacts"),
        new(TrayAction.Remote, "remote", "TV remote"), // (1.4.4)
        new(TrayAction.Sensors, "sensors", "Watched sensors"),
        new(TrayAction.OpenZigmon, "open", "Open ZIGMon (browser)"),
        new(TrayAction.AlertSettings, "alertSettings", "Settings: Alerts"), // (1.4.4) the Alert settings window is in Settings now; the id stays
        new(TrayAction.PauseResume, "pause", "Pause / resume alerts"),
        new(TrayAction.TestAlert, "test", "Test alert"),
        new(TrayAction.Connection, "connection", "Connection"),
        new(TrayAction.Nothing, "nothing", "Nothing"),
    };

    public static readonly IReadOnlyList<TrayGesture> Gestures =
        new[] { TrayGesture.Click, TrayGesture.DoubleClick, TrayGesture.MiddleClick, TrayGesture.CtrlClick, TrayGesture.ShiftClick };

    public static TrayActionInfo Info(TrayAction a) => All.First(i => i.Action == a);

    public static string Id(TrayAction a) => Info(a).Id;

    public static string Label(TrayAction a) => Info(a).Label;

    /// <summary>The action an id stands for, or null when it is not one.</summary>
    public static TrayAction? FromId(string? id) => All.FirstOrDefault(i => i.Id == id)?.Action;

    /// <summary>
    /// What each mouse action did before Settings existed (1.4.2), and still does by default:
    /// a double-click opens Watched sensors (Connection while the app is not set up), the rest do nothing.
    /// </summary>
    public static TrayAction Default(TrayGesture g) => g == TrayGesture.DoubleClick ? TrayAction.Sensors : TrayAction.Nothing;

    public static string GestureLabel(TrayGesture g) => g switch
    {
        TrayGesture.Click => "Click",
        TrayGesture.DoubleClick => "Double-click",
        TrayGesture.MiddleClick => "Middle click",
        TrayGesture.CtrlClick => "Ctrl + click",
        TrayGesture.ShiftClick => "Shift + click",
        _ => g.ToString(),
    };

    /// <summary>Which gesture a left or middle click is, with the keys held (Ctrl wins over Shift); null for other buttons.</summary>
    public static TrayGesture? ForClick(bool left, bool middle, bool ctrl, bool shift)
    {
        if (middle) return TrayGesture.MiddleClick;
        if (!left) return null;
        if (ctrl) return TrayGesture.CtrlClick;
        if (shift) return TrayGesture.ShiftClick;
        return TrayGesture.Click;
    }

    /// <summary>Whether a left-button gesture (it may be the first half of a double-click).</summary>
    public static bool IsLeft(TrayGesture g) => g is TrayGesture.Click or TrayGesture.CtrlClick or TrayGesture.ShiftClick;

    /// <summary>Windows' double-click time, kept sane (Windows allows 200..5000 ms; a broken value is 500).</summary>
    public static TimeSpan DoubleClickDelay(int systemMs) =>
        TimeSpan.FromMilliseconds(systemMs is >= 100 and <= 5000 ? systemMs : 500);
}

/// <summary>(1.4.3) settings.json "trayClicks": the action of each mouse action, by its id.</summary>
public sealed class TrayClickSettings
{
    public string Click { get; set; } = TrayActions.Id(TrayActions.Default(TrayGesture.Click));
    public string DoubleClick { get; set; } = TrayActions.Id(TrayActions.Default(TrayGesture.DoubleClick));
    public string MiddleClick { get; set; } = TrayActions.Id(TrayActions.Default(TrayGesture.MiddleClick));
    public string CtrlClick { get; set; } = TrayActions.Id(TrayActions.Default(TrayGesture.CtrlClick));
    public string ShiftClick { get; set; } = TrayActions.Id(TrayActions.Default(TrayGesture.ShiftClick));

    public TrayAction Get(TrayGesture g) => TrayActions.FromId(Raw(g)) ?? TrayActions.Default(g);

    public void Set(TrayGesture g, TrayAction a)
    {
        string id = TrayActions.Id(a);
        switch (g)
        {
            case TrayGesture.Click: Click = id; break;
            case TrayGesture.DoubleClick: DoubleClick = id; break;
            case TrayGesture.MiddleClick: MiddleClick = id; break;
            case TrayGesture.CtrlClick: CtrlClick = id; break;
            case TrayGesture.ShiftClick: ShiftClick = id; break;
        }
    }

    private string? Raw(TrayGesture g) => g switch
    {
        TrayGesture.Click => Click,
        TrayGesture.DoubleClick => DoubleClick,
        TrayGesture.MiddleClick => MiddleClick,
        TrayGesture.CtrlClick => CtrlClick,
        TrayGesture.ShiftClick => ShiftClick,
        _ => null,
    };

    /// <summary>Whether every action is the default one (as in 1.4.2).</summary>
    public bool IsDefault => TrayActions.Gestures.All(g => Get(g) == TrayActions.Default(g));

    /// <summary>A copy where an id that is not known (a newer app's, rubbish) is the gesture's default.</summary>
    public static TrayClickSettings Sanitize(TrayClickSettings? s)
    {
        var clean = new TrayClickSettings();
        if (s is null) return clean;
        foreach (var g in TrayActions.Gestures) clean.Set(g, s.Get(g));
        return clean;
    }
}

/// <summary>Starts one action after a while; a new start or a cancel drops the one waiting.</summary>
public interface IDelayTimer
{
    void Start(TimeSpan after, Action then);
    void Cancel();
}

/// <summary>
/// (1.4.3) Turns the tray icon's clicks into actions. A left click is a single click unless a second
/// one follows within Windows' double-click time - so when the double-click has an action, a left
/// click's action waits that long and is dropped when the double-click comes. Without a
/// double-click action (or without a click action) nothing waits.
/// </summary>
public sealed class TrayClickDispatcher
{
    private readonly Func<TrayGesture, TrayAction> _actionFor;
    private readonly Func<TimeSpan> _doubleClickTime;
    private readonly IDelayTimer _timer;
    private readonly Action<TrayAction> _run;
    private TrayAction? _pending;

    public TrayClickDispatcher(Func<TrayGesture, TrayAction> actionFor, Func<TimeSpan> doubleClickTime, IDelayTimer timer, Action<TrayAction> run)
    {
        _actionFor = actionFor;
        _doubleClickTime = doubleClickTime;
        _timer = timer;
        _run = run;
    }

    /// <summary>A left click's action that waits for a possible double-click, or null.</summary>
    public TrayAction? Pending => _pending;

    /// <summary>A single click (WinForms' MouseClick: not raised for the second click of a double-click).</summary>
    public void OnClick(TrayGesture g)
    {
        if (g == TrayGesture.DoubleClick)
        {
            OnDoubleClick();
            return;
        }
        var a = _actionFor(g);
        if (!TrayActions.IsLeft(g))
        {
            if (a != TrayAction.Nothing) _run(a); // a middle click is never half of a left double-click
            return;
        }
        // a click before this one is still waiting: that one was a click of its own
        FirePending();
        if (a == TrayAction.Nothing) return;
        if (_actionFor(TrayGesture.DoubleClick) == TrayAction.Nothing)
        {
            _run(a);
            return;
        }
        _pending = a;
        _timer.Start(_doubleClickTime(), () =>
        {
            if (_pending is not { } p) return;
            _pending = null;
            _run(p);
        });
    }

    /// <summary>A left double-click: the single click's action waiting is dropped.</summary>
    public void OnDoubleClick()
    {
        _pending = null;
        _timer.Cancel();
        var a = _actionFor(TrayGesture.DoubleClick);
        if (a != TrayAction.Nothing) _run(a);
    }

    private void FirePending()
    {
        if (_pending is not { } p) return;
        _pending = null;
        _timer.Cancel();
        _run(p);
    }
}

/// <summary>What happens when a tray action is asked for now.</summary>
public enum TrayGateKind
{
    /// <summary>Do it.</summary>
    Run,
    /// <summary>ZIGMon does not allow it (or is not reached): the notice with the reason, like a locked menu row.</summary>
    Locked,
    /// <summary>The app is not set up yet: the Connection window instead.</summary>
    Connect,
}

public sealed record TrayGate(TrayGateKind Kind, string Title = "", string Why = "");

/// <summary>(1.4.3) Whether a tray action can run now - the same checks as the tray menu's rows.</summary>
public static class TrayActionGate
{
    public const string NotConnected = "Not connected to ZIGMon just now. It works again once the app is connected.";

    public static TrayGate Decide(TrayAction a, bool hasConnection, bool connected, bool hasAddress, SmsPermissions sms,
        RemotePermissions? remote = null)
    {
        switch (a)
        {
            case TrayAction.Remote:
                // (1.4.4) as the SMS rows: Connection before it is set up; locked, the notice says what to switch on
                if (!hasConnection) return new TrayGate(TrayGateKind.Connect);
                string? lockedWhy = (remote ?? RemotePermissions.None).LockedReason();
                if (lockedWhy is not null && !connected) lockedWhy = NotConnected;
                return lockedWhy is null ? new TrayGate(TrayGateKind.Run) : new TrayGate(TrayGateKind.Locked, "TV remote", lockedWhy);
            case TrayAction.Messages:
            case TrayAction.Compose:
            case TrayAction.Contacts:
                if (!hasConnection) return new TrayGate(TrayGateKind.Connect);
                string title = a == TrayAction.Compose ? "Write an SMS" : TrayActions.Label(a);
                string? why = a == TrayAction.Contacts ? sms.ContactsLockedReason(edit: false) : sms.LockedReason(send: a == TrayAction.Compose);
                // the permissions come with the connection: before it, "older than 5.59.4" would be wrong
                if (why is not null && !connected) why = NotConnected;
                return why is null ? new TrayGate(TrayGateKind.Run) : new TrayGate(TrayGateKind.Locked, title, why);
            case TrayAction.Sensors:
                // as the double-click did in 1.4.2: Connection until the app is set up
                return hasConnection ? new TrayGate(TrayGateKind.Run) : new TrayGate(TrayGateKind.Connect);
            case TrayAction.OpenZigmon:
                return hasAddress ? new TrayGate(TrayGateKind.Run) : new TrayGate(TrayGateKind.Connect);
            default:
                return new TrayGate(TrayGateKind.Run);
        }
    }
}
