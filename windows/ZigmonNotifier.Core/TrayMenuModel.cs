using System;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core;

/// <summary>(1.4.4) The rows the tray menu can show. Quick actions and status only: every setting is in Settings.</summary>
public enum TrayMenuRow
{
    /// <summary>"Update to 1.4.5 ready - Install", only while an update waits or is being installed.</summary>
    Update,
    Sensors,
    /// <summary>Only while the app is not set up or not connected: the first-run path.</summary>
    Connection,
    Compose,
    Messages,
    Contacts,
    /// <summary>(1.4.4) The TV remote: once set up, when ZIGMon knows it (dimmed with the reason while it does not allow it).</summary>
    /// <summary>(1.6.0) "Windows ›": every overview window of the app, in a panel beside the menu (once set up).</summary>
    Windows,
    Remote,
    /// <summary>(ZIGMon 5.90) "Audio ›": the siren, stop, a sound, listen live - once set up, when ZIGMon offers the gateways' audio.</summary>
    Audio,
    /// <summary>Pause alerts (15 min, 1 h, until resumed) and Resume: a quick action, not a setting.</summary>
    Pause,
    TestAlert,
    OpenZigmon,
    /// <summary>(1.4.5) "Check for updates", back in the menu as before 1.4.4 (with automatic updates on, a found update installs).</summary>
    CheckUpdates,
    Settings,
    Exit,
}

/// <summary>The update row's words: what it says, and the action word at its right end (empty when there is nothing to click).</summary>
public sealed record TrayUpdateRow(string Text, string Action, bool Clickable);

/// <summary>(1.4.5) The "Check for updates" row: the note at its right end (how the last check went) and whether it can be clicked.</summary>
/// <summary>(1.4.6) How the last check went, coloured as before 1.4.4: green up to date, blue checking or found, red failed.</summary>
public enum CheckTone { None, Ok, Info, Crit }

/// <summary>(1.4.5) The Check for updates row: its note, whether it can be clicked; (1.4.6) its colour, whether its
/// glyph turns (a check running) and the line under it that says how the check went (the menu stays open).</summary>
public sealed record TrayCheckRow(string Note, bool Clickable, CheckTone Tone = CheckTone.None, bool Spinning = false, string Detail = "");

/// <summary>
/// (1.4.4) What the tray menu shows. Before, it repeated Settings' switches (Sound, Bring to front,
/// Start with Windows, Update automatically), "Check for updates now", Alert settings… and Connection…;
/// now it is the quick actions and the app's status, and Settings… is the way to every setting.
/// (1.4.5) Check for updates is an action, not a setting: it is back in the menu.
/// </summary>
public static class TrayMenuModel
{
    /// <summary>Connection… is in the menu while the app is not set up, or not connected to ZIGMon just now.</summary>
    public static bool ShowsConnection(bool hasConnection, bool connected) => !hasConnection || !connected;

    /// <summary>The highlighted update row, or null when there is no update to install (the rest is in Settings).</summary>
    public static TrayUpdateRow? UpdateRow(UpdateStatus u)
    {
        string v = string.IsNullOrEmpty(u.Version) ? "" : " " + u.Version;
        return u.State switch
        {
            UpdateState.Available => new TrayUpdateRow("Update to" + (v.Length > 0 ? v : " a new version") + " ready", "Install", true),
            UpdateState.Updating => new TrayUpdateRow("Installing" + v + "…", "", false),
            UpdateState.Restarting => new TrayUpdateRow("Restarting into" + (v.Length > 0 ? v : " the new version") + "…", "", false),
            _ => null,
        };
    }

    /// <summary>
    /// (1.4.5) "Check for updates": a click asks ZIGMon now, and with automatic updates on installs what it finds
    /// (an update found with them off becomes the highlighted Install row). It needs the connection's client.
    /// </summary>
    public static TrayCheckRow CheckRow(UpdateStatus u, bool canCheck) => u.State switch
    {
        UpdateState.Checking => new TrayCheckRow("checking…", false, CheckTone.Info, true, u.Text),
        UpdateState.UpToDate => new TrayCheckRow("up to date", canCheck, CheckTone.Ok, false, u.Text),
        UpdateState.NotOffered => new TrayCheckRow("not offered", canCheck, CheckTone.Ok, false, u.Text),
        UpdateState.Failed => new TrayCheckRow("failed", canCheck, CheckTone.Crit, false, u.Text),
        _ => new TrayCheckRow("", canCheck && !u.IsBusy),
    };

    /// <summary>The rows shown now, top to bottom (the SMS rows once set up: dimmed with the reason when ZIGMon does not allow them).</summary>
    public static IReadOnlyList<TrayMenuRow> Rows(bool hasConnection, bool connected, UpdateStatus update, bool remoteOffered = false,
                                                  bool audioOffered = false)
    {
        var rows = new List<TrayMenuRow>();
        if (UpdateRow(update) is not null) rows.Add(TrayMenuRow.Update);
        rows.Add(TrayMenuRow.Sensors);
        if (ShowsConnection(hasConnection, connected)) rows.Add(TrayMenuRow.Connection);
        if (hasConnection) rows.AddRange(new[] { TrayMenuRow.Compose, TrayMenuRow.Messages, TrayMenuRow.Contacts });
        if (hasConnection) rows.Add(TrayMenuRow.Windows);
        if (hasConnection && remoteOffered) rows.Add(TrayMenuRow.Remote);
        if (hasConnection && audioOffered) rows.Add(TrayMenuRow.Audio);
        rows.AddRange(new[] { TrayMenuRow.Pause, TrayMenuRow.TestAlert, TrayMenuRow.OpenZigmon });
        // (1.4.5) back as before 1.4.4; not while the Install row (or an install) is at the top
        if (hasConnection && UpdateRow(update) is null) rows.Add(TrayMenuRow.CheckUpdates);
        rows.AddRange(new[] { TrayMenuRow.Settings, TrayMenuRow.Exit });
        return rows;
    }
}

/// <summary>(1.6.0) One window in the tray's "Windows ›" panel: its topic, its title, a line under it, and why it cannot open
/// here yet (null: it can; it opens all the same and says what to switch on).</summary>
public sealed record TrayWindow(string Topic, string Title, string Hint, string? Locked);

/// <summary>(1.6.0) The tray's "Windows ›" panel: every window of the app, in the order a house is looked at.</summary>
public static class TrayWindows
{
    public static readonly IReadOnlyList<(string Topic, string Hint)> Order = new[]
    {
        (TopicNames.Security, "alerts, blocked, evil twins"),
        (TopicNames.Alerts, "standing and recent"),
        (TopicNames.Openings, "what is open, by room"),
        (TopicNames.Smoke, "alarms, tests, batteries"),
        (TopicNames.Power, "now, today, every socket"),
        (TopicNames.Energy, "what it costs, where it is heading"),
        (TopicNames.Heating, "every room"),
        (TopicNames.Batteries, "the lowest first"),
        (TopicNames.Offline, "what has gone quiet"),
        (TopicNames.Zigbee, "every device and its signal"),
        (TopicNames.ZigbeeMap, "who talks through whom"),
        (TopicNames.Gateways, "the ESP32 gateways' health"),
    };

    public static IReadOnlyList<TrayWindow> List(TopicPermissions topics, ControlPermissions controls) =>
        Order.Select(o => new TrayWindow(o.Topic, TopicNames.Title(o.Topic), o.Hint,
            NativeViews.Lock(o.Topic, topics, controls) is { } l ? l.Title : null)).ToList();
}

/// <summary>One entry of the Settings window's section list: its id, its words, and whether it is a part of Alerts.</summary>
public sealed record SettingsSection(string Id, string Label, bool Sub);

/// <summary>(1.4.4) The Settings window's sections, in order: the list on its left and where "alert settings" lands.</summary>
public static class SettingsSections
{
    public const string Tray = "tray", Alerts = "alerts", Sound = "sound", Popups = "popups", Sms = "sms",
        Remote = "remote", Start = "start", Connection = "connection", Windows = "windows";

    public static readonly IReadOnlyList<SettingsSection> All = new SettingsSection[]
    {
        new(Tray, "Tray icon", false),
        new(Alerts, "Alerts", false),
        new(Sound, "Sound", true),
        new(Popups, "Pop-up window", true),
        new(Sms, "SMS pop-ups", true),
        new(Remote, "TV remote", false), // (1.4.4)
        new(Start, "Start and updates", false),
        new(Connection, "Connection", false),
        new(Windows, "Windows", false),
    };

    public static bool IsKnown(string? id) => All.Any(s => s.Id == id);

    /// <summary>
    /// Where a tray action opens Settings, or null when it does not. The Alert settings window went into
    /// Settings in 1.4.4: a click set to "alertSettings" (kept in settings.json) lands on Settings → Alerts.
    /// </summary>
    public static string? For(TrayAction a) => a == TrayAction.AlertSettings ? Alerts : null;

    /// <summary>
    /// Which section the list marks while the page scrolls: the last one whose top has reached the top of
    /// the view (within <paramref name="slack"/>); the last one once the page is scrolled to its end.
    /// <paramref name="tops"/> are the sections' tops in the page, in order.
    /// </summary>
    public static int Current(IReadOnlyList<double> tops, double offset, double viewport, double extent, double slack = 40)
    {
        if (tops.Count == 0) return -1;
        if (offset > 0 && offset + viewport >= extent - 1) return tops.Count - 1;
        int at = 0;
        for (int i = 0; i < tops.Count; i++)
            if (tops[i] <= offset + slack) at = i;
        return at;
    }
}
