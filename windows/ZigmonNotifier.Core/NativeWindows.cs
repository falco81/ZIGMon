using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

// ---- the at-a-glance windows, native: every row of the tray's overview opens a window of the app, never the browser ----
// House power (with the sockets switched from it, where ZIGMon allows), Batteries (filter, search), Offline devices and
// Alerts (acknowledge one, hush the notifications for a while). What each shows is worked out here, without WPF, and tested.

/// <summary>A socket's id as ZIGMon gives it to the app: "p" and 12 hex - opaque, never an address.</summary>
public static class PlugIds
{
    public static bool IsValid(string? id) =>
        id is { Length: 13 } s && s[0] == 'p' && s.Skip(1).All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f');
}

/// <summary>What the key may do from the windows (hello.controls): switch sockets, hush the alerts. <see cref="Offered"/>: ZIGMon
/// has the app's own windows (Offline devices, Alerts) at all; <see cref="None"/> from a ZIGMon without them.</summary>
public sealed record ControlPermissions(bool Switch, bool Hush)
{
    public static readonly ControlPermissions None = new(false, false);
    /// <summary>(1.8.0, ZIGMon 5.68) A device's details on a click (controls.details), its name changed from the app (controls.configure).</summary>
    public bool Details { get; init; }
    public bool Configure { get; init; }
    public bool Offered { get; init; }
    /// <summary>(1.6.0) The windows of the app's own this ZIGMon has (hello.controls.topics: offline, alerts, gateways ...).</summary>
    public IReadOnlyList<string> Topics { get; init; } = Array.Empty<string>();
}

public sealed record OfflineDevice(string Name, string? Room, string Kind, DateTimeOffset? LastSeen, DateTimeOffset? OfflineAt, string? Via,
    string? Model, int? Battery)
{
    /// <summary>(1.8.0, ZIGMon 5.68) Its opaque id ("z" and 12 hex), for its details; null from an older ZIGMon.</summary>
    public string? Ref { get; init; }
}
public sealed record OfflineData(IReadOnlyList<OfflineDevice> Devices, int Count, int Total);

/// <summary>One alert of the Alerts window: a standing one (until seen) or a security alert of the last 24 hours.</summary>
public sealed record AlertItem(string Id, bool Standing, DateTimeOffset? At, string Text, string? What, string Source, string Severity,
    string? Gateway, string? Ssid, int? Channel, string Link);
public sealed record AlertsData(IReadOnlyList<AlertItem> Standing, IReadOnlyList<AlertItem> Security, int IdsCount, string? IdsSeverity,
    IReadOnlyList<SecurityEvent> Timeline, bool CanAck, bool CanHush, DateTimeOffset? MutedUntil);

public static partial class ProtocolParser
{
    private static ControlPermissions ControlPerms(JsonElement root)
    {
        if (!root.TryGetProperty("controls", out var o) || o.ValueKind != JsonValueKind.Object) return ControlPermissions.None;
        var topics = new List<string>();
        if (o.TryGetProperty("topics", out var tl) && tl.ValueKind == JsonValueKind.Array)
            foreach (var x in tl.EnumerateArray())
                if (x.ValueKind == JsonValueKind.String && x.GetString() is { } s && TopicNames.IsTopic(s) && !topics.Contains(s) && topics.Count < 32) topics.Add(s);
        return new ControlPermissions(Bool(o, "switch") == true, Bool(o, "hush") == true)
        {
            Offered = true, Topics = topics, Details = Bool(o, "details") == true || Bool(o, "configure") == true, Configure = Bool(o, "configure") == true,
        };
    }

    /// <summary>hello.controls, read on its own.</summary>
    public static ControlPermissions ControlPermissionsOf(JsonElement root) => ControlPerms(root);

    private static readonly string[] OfflineKinds = { "zigbee", "socket", "gateway", "bluetooth", "tv", "network", "other" };

    private static OfflineData OfflineOf(JsonElement r)
    {
        var list = new List<OfflineDevice>();
        foreach (var d in Rows(r, "devices"))
        {
            if (d.ValueKind != JsonValueKind.Object) continue;
            list.Add(new OfflineDevice(Str(d, "name", NameMax) is { Length: > 0 } n ? n : "Device", Opt(d, "room", RoomMax),
                OneOf(d, "kind", "other", OfflineKinds), Time(d, "last_seen"), Time(d, "offline_at"), Opt(d, "via", NameMax), Opt(d, "model", 60),
                Int(d, "battery") is { } b ? Math.Clamp(b, 0, 100) : null) { Ref = MapId(d, "ref", 'z') });
        }
        int count = Math.Max(list.Count, Math.Clamp(Int(r, "count") ?? 0, 0, 100000));
        return new OfflineData(list, count, Math.Max(count, Math.Clamp(Int(r, "total") ?? 0, 0, 100000)));
    }

    private static AlertItem? AlertItemOf(JsonElement a, bool standing)
    {
        if (a.ValueKind != JsonValueKind.Object) return null;
        string id = Str(a, "id", 32, clean: false);
        if (id.Length is < 4 or > 32 || !id.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f')) return null;
        string what = SafeText.Identifier(Str(a, "kind", 24, clean: false), 24);
        int? ch = Int(a, "channel") is { } c && c is > 0 and < 200 ? c : null;
        return new AlertItem(id, standing, Time(a, "at"), Str(a, "text", 240), what.Length > 0 ? what : null,
            OneOf(a, "source", "zigmon", "suricata", "sniffer", "ble", "zigmon"),
            standing ? "crit" : OneOf(a, "severity", "medium", "high", "medium", "low"), Opt(a, "gateway", 60), Opt(a, "ssid", 32), ch,
            SafeLink(Str(a, "link", 81, clean: false)));
    }

    private static AlertsData AlertsOf(JsonElement r)
    {
        var standing = Rows(r, "standing", 60).Select(a => AlertItemOf(a, true)).OfType<AlertItem>().ToList();
        var security = Rows(r, "security", 60).Select(a => AlertItemOf(a, false)).OfType<AlertItem>().ToList();
        int ids = 0;
        string? idsSev = null;
        if (r.TryGetProperty("ids", out var i) && i.ValueKind == JsonValueKind.Object)
        {
            ids = Math.Clamp(Int(i, "count") ?? 0, 0, 1000000);
            idsSev = ids > 0 ? OneOf(i, "severity", "low", "high", "medium", "low") : null;
        }
        var timeline = new List<SecurityEvent>();
        foreach (var e in Rows(r, "timeline", 100))
        {
            if (e.ValueKind != JsonValueKind.Object || Time(e, "at") is not { } at) continue;
            timeline.Add(new SecurityEvent(at, Str(e, "text", TextMax), OneOf(e, "level", "warn", "crit", "warn"),
                OneOf(e, "source", "zigmon", "suricata", "sniffer", "ble", "zigmon")));
        }
        return new AlertsData(standing, security, ids, idsSev, timeline, Bool(r, "can_ack") == true, Bool(r, "can_hush") == true, Time(r, "muted_until"));
    }
}

// ---- what the windows show ----------------------------------------------------------------------------------------

public sealed record KindChip(string Kind, string Word, int Count);

public sealed record OfflineRow(string Key, string Name, string Room, string Kind, string KindWord, string Gone, string Seen, string Via,
    string Model, string Tone, bool BackOnline) : IDeviceRef
{
    public string? Ref { get; init; }
    string? IDeviceRef.DeviceRef => Ref;
    /// <summary>The line under its name: room · via · model.</summary>
    public string Sub => string.Join(" · ", new[] { Room, Via.Length > 0 ? "via " + Via : "", Model }.Where(x => x.Length > 0));
}

public sealed record OfflineView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<OfflineRow> Rows, IReadOnlyList<KindChip> Kinds, string Summary,
    int Shown, int All);

public sealed record AlertRow(string Id, string Group, string Title, string Text, string SeverityWord, string Tone, string When, string Clock,
    string SourceWord, string Details, bool CanAck, bool EvilTwin, string Link)
{
    public bool Focused { get; init; }
    /// <summary>The first row of its group carries the group's heading (Standing, Security alerts, Intrusion detection); "" otherwise.</summary>
    public string Header { get; init; } = "";
    /// <summary>The line under it: where it came from and when ("Wi-Fi sniffer · 17:58 · 2 min ago").</summary>
    public string Meta { get; init; } = "";
}

public sealed record AlertsView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<AlertRow> Rows, IReadOnlyList<EventRow> Timeline, bool Muted,
    string MuteWord, bool CanHush, bool CanAck, string Summary, int FocusIndex, string AckNote, string HushNote);

/// <summary>A window that cannot show itself here: a title, one clear sentence, the exact permission to ask for, and where.</summary>
public sealed record LockedView(string Title, string Body, string Permission, string Where);

/// <summary>How the alerts may be hushed from the window: its words and how long.</summary>
public sealed record HushChoice(string Words, int? Minutes, DateTimeOffset? Until, bool Off);

public static class NativeViews
{
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    public const string ViewPermission = "Topic windows", AckPermission = "Topic windows: acknowledge",
        SwitchPermission = "Switch from the app", HushPermission = "Hush alerts";
    public const string Where = "ZIGMon → Settings → Messages → Desktop app → this computer's key";

    /// <summary>Why a window cannot show itself, or null when it can.</summary>
    public static LockedView? Lock(string topic, TopicPermissions topics, ControlPermissions controls)
    {
        string title = TopicNames.Title(topic);
        if (!topics.Offered)
            return new LockedView("This ZIGMon is too old for the " + title + " window",
                "The windows of the app need ZIGMon 5.63 or newer - update ZIGMon, and this window fills in by itself.", "", "");
        if (TopicNames.IsAppOnly(topic) && (!controls.Offered || TopicNames.NeedsListed(topic) && !controls.Topics.Contains(topic)))
            return new LockedView("This ZIGMon has no " + title + " window yet",
                "It comes with the ZIGMon this app was shipped with - update ZIGMon, and this window fills in by itself.", "", "");
        if (!topics.View)
            return new LockedView("Ask the administrator for “" + ViewPermission + "”",
                "ZIGMon does not allow this computer to open the " + title + " window yet. An administrator switches on “"
                + ViewPermission + "” for this computer's key; the window then fills in by itself.", ViewPermission, Where + " → " + ViewPermission);
        return null;
    }

    /// <summary>The line said where an action is not allowed: "Switching needs “Switch from the app” - …".</summary>
    public static string ActionLock(string permission) => permission switch
    {
        SwitchPermission => "Switching needs “" + SwitchPermission + "” - an administrator allows it: " + Where + ".",
        HushPermission => "Hushing needs “" + HushPermission + "” - an administrator allows it: " + Where + ".",
        AckPermission => "Acknowledging needs “" + AckPermission + "” - an administrator allows it: " + Where + ".",
        _ => "An administrator allows it: " + Where + ".",
    };

    // ---- power -----------------------------------------------------------------------------------------------

    public static string Money(double v, string? currency) =>
        v.ToString(v >= 100 ? "0" : "0.00", Inv) + (string.IsNullOrEmpty(currency) ? "" : " " + currency);

    /// <summary>"≈ 27.63 Kč so far" from today's cost; "" with no price set.</summary>
    public static string CostWords(PowerData d) => d.CostToday is { } c ? "≈ " + Money(c, d.Currency) + " so far" : "";

    public static string PriceLine(PowerData d, DateTimeOffset now)
    {
        if (d.Spot is { } s)
            return "Spot " + s.Price.ToString("0.00", Inv) + (s.Unit.Length > 0 ? " " + s.Unit : "")
                + (s.Until is { } u && u > now ? " until " + u.ToLocalTime().ToString("HH:mm", Inv) : "");
        if (d.PricePerKwh is { } p) return p.ToString("0.00", Inv) + (string.IsNullOrEmpty(d.Currency) ? "" : " " + d.Currency) + "/kWh";
        return "";
    }

    public static string SwitchTip(PowerPlug p, bool keyMaySwitch)
    {
        if (p.Id is null) return "";
        if (!p.Switchable) return "Only measured - ZIGMon does not switch it";
        if (!keyMaySwitch) return ActionLock(SwitchPermission);
        if (!p.CanSwitch) return "Not on this computer's list - an administrator chooses which sockets under “" + SwitchPermission + "”";
        if (!p.Online) return "Not answering just now";
        return p.On ? "Switch off" : "Switch on";
    }

    // ---- batteries --------------------------------------------------------------------------------------------

    /// <summary>All, or the low ones only (warn or crit), and those the search finds - in the order given (lowest first).</summary>
    public static IReadOnlyList<BatteryRow> FilterBatteries(IReadOnlyList<BatteryRow> rows, bool lowOnly, string? query) =>
        rows.Where(r => (!lowOnly || r.Tone != Tones.Ok) && Search.Matches(query, r.Name, r.Room, r.Model)).ToList();

    // ---- offline ------------------------------------------------------------------------------------------------

    public static string KindWord(string kind) => kind switch
    {
        "zigbee" => "Zigbee",
        "socket" => "Socket",
        "gateway" => "Gateway",
        "bluetooth" => "Bluetooth",
        "tv" => "TV",
        "network" => "Network",
        _ => "Other",
    };

    public static string KindIcon(string kind) => kind switch
    {
        "zigbee" => TopicIcons.Zigbee,
        "socket" => TopicIconsX.Plug,
        "light" => TopicIconsX.Bulb,      // (1.7.0) the Energy window's lights
        "gateway" => TopicIcons.Gateway,
        "bluetooth" => TopicIcons.Bluetooth,
        "tv" => TopicIcons.Tv,
        "network" => TopicIconsX.Wifi,
        _ => TopicIcons.Device,
    };

    public static readonly TimeSpan LongGone = TimeSpan.FromDays(1);

    private static string KeyOf(OfflineDevice d) => d.Name + "\u001F" + (d.Room ?? "");

    public static OfflineView Offline(OfflineData d, DateTimeOffset now, string kind = "all", string? query = null,
        IReadOnlyList<(OfflineDevice Device, DateTimeOffset At)>? back = null)
    {
        OfflineRow RowOf(OfflineDevice x)
        {
            var since = x.OfflineAt ?? x.LastSeen;
            string gone = since is { } s ? TopicFormat.Duration(now - s) : "never heard";
            string seen = x.LastSeen is { } ls ? "last seen " + When(ls, now) : "no report yet";
            string tone = since is null || now - since.Value >= LongGone ? Tones.Crit : Tones.Warn;
            return new OfflineRow(KeyOf(x), x.Name, x.Room ?? "", x.Kind, KindWord(x.Kind), gone, seen, x.Via ?? "", x.Model ?? "", tone, false) { Ref = x.Ref };
        }
        // the longest gone first; one never heard from at all before them
        var ordered = d.Devices.OrderBy(x => x.OfflineAt ?? x.LastSeen ?? DateTimeOffset.MinValue)
            .ThenBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase).ToList();
        var kinds = new List<KindChip> { new("all", "All", ordered.Count) };
        kinds.AddRange(ordered.GroupBy(x => x.Kind).OrderByDescending(g => g.Count()).ThenBy(g => g.Key, StringComparer.Ordinal)
            .Select(g => new KindChip(g.Key, KindWord(g.Key), g.Count())));
        bool Wanted(OfflineDevice x) => (kind == "all" || x.Kind == kind) && Search.Matches(query, x.Name, x.Room, x.Via, x.Model, KindWord(x.Kind));
        var rows = new List<OfflineRow>();
        if (back is not null)
            foreach (var (dev, at) in back.Where(b => Wanted(b.Device)).OrderByDescending(b => b.At))
                rows.Add(new OfflineRow(KeyOf(dev), dev.Name, dev.Room ?? "", dev.Kind, KindWord(dev.Kind), "back " + TimeText.Ago(at, now, Inv),
                    (dev.OfflineAt ?? dev.LastSeen) is { } was ? "was gone " + TopicFormat.Duration(at - was) : "heard again", dev.Via ?? "", dev.Model ?? "",
                    Tones.Ok, true) { Ref = dev.Ref });
        rows.AddRange(ordered.Where(Wanted).Select(RowOf));
        var longest = ordered.FirstOrDefault();
        int online = Math.Max(0, d.Total - d.Count);
        var stats = new List<TopicStat>
        {
            new("Offline", d.Count.ToString(Inv), d.Count > 0 ? Tones.Crit : Tones.Ok, d.Count > 0 ? "not heard as they should" : "everything answers"),
            new("Longest gone", longest is null ? "—" : RowOf(longest).Gone, longest is null ? Tones.Muted : RowOf(longest).Tone,
                longest?.Name ?? "nobody missing"),
            new("Online", d.Total > 0 ? online + " of " + d.Total : "—", Tones.Ok,
                d.Total > 0 ? Math.Round(100.0 * online / d.Total).ToString(Inv) + " % of the devices" : ""),
            new("Back online", (back?.Count ?? 0).ToString(Inv), back is { Count: > 0 } ? Tones.Ok : Tones.Muted, "while this window is open"),
        };
        string summary = d.Count == 0 ? "Everything is online" : TopicFormat.Count(d.Count, "device offline", "devices offline")
            + (d.Total > 0 ? " of " + d.Total : "");
        return new OfflineView(stats, rows, kinds, summary, rows.Count(r => !r.BackOnline), ordered.Count);
    }

    /// <summary>"14:50 · 3 h ago" within six hours; then the clock (today) or the date and the clock.</summary>
    public static string When(DateTimeOffset at, DateTimeOffset now) =>
        now - at < TimeSpan.FromHours(6) ? ClockOrDate(at, now) + " · " + TimeText.Ago(at, now, Inv) : ClockOrDate(at, now);

    private static string ClockOrDate(DateTimeOffset at, DateTimeOffset now)
    {
        var l = at.ToLocalTime();
        return l.Date == now.ToLocalTime().Date ? l.ToString("HH:mm", Inv) : l.ToString("d MMM HH:mm", Inv);
    }

    // ---- alerts --------------------------------------------------------------------------------------------------

    public static string WhatWords(string? what) => what switch
    {
        "evil_twin" => "Evil twin",
        "weak_twin" => "Weaker twin of your Wi-Fi",
        "deauth_flood" => "Deauthentication flood",
        "disassoc_flood" => "Disassociation flood",
        "beacon_flood" => "Beacon flood",
        "rogue_ap" => "Unknown access point",
        // (1.10.1, ZIGMon 5.87) a Bluetooth sniffer's
        "tracker_following" => "Unknown tracker following",
        "ble_spam" => "Bluetooth popup spam",
        "impersonation" => "Your device's name used",
        "adv_flood" => "Bluetooth advertising flood",
        null or "" => "",
        _ => char.ToUpperInvariant(what[0]) + what[1..].Replace('_', ' '),
    };

    private static (string Word, string Tone) Severity(AlertItem a) => a.Standing ? ("Critical", Tones.Crit) : a.Severity switch
    {
        "high" => ("High", Tones.Crit),
        "medium" => ("Medium", Tones.Warn),
        _ => ("Low", Tones.Info),
    };

    public static string Details(AlertItem a) => string.Join(" · ", new[]
    {
        a.Gateway is { } g ? "Gateway " + g : "",
        a.Ssid is { } s ? "SSID “" + s + "”" : "",
        a.Channel is { } c ? "channel " + c.ToString(Inv) : "",
    }.Where(x => x.Length > 0));

    public static AlertsView Alerts(AlertsData d, DateTimeOffset now, string? focusId = null)
    {
        AlertRow RowOf(AlertItem a)
        {
            var (sev, tone) = Severity(a);
            string what = WhatWords(a.What);
            string title = a.What == "evil_twin" && a.Ssid is { } ssid ? "Evil twin of “" + ssid + "”"
                : what.Length > 0 ? what : a.Standing ? "Standing alert" : a.Source == "ble" ? "Bluetooth alert" : "Wi-Fi alert";
            string source = a.Standing ? "until seen" : TopicViews.SourceWord(a.Source);
            return new AlertRow(a.Id, a.Standing ? "Standing" : "Security · 24 h", title, a.Text, sev, tone,
                a.At is { } at ? TimeText.Ago(at, now, Inv) : "", a.At is { } at2 ? ClockOrDate(at2, now) : "",
                source, Details(a), a.Standing && d.CanAck,
                a.What is { } w && w.Contains("twin", StringComparison.Ordinal), a.Link)
            {
                Focused = focusId is not null && a.Id == focusId,
                Meta = source + (a.At is { } at3 ? " · " + When(at3, now) : ""),
            };
        }
        var rows = d.Standing.OrderByDescending(a => a.At).Select(RowOf).Select((r, i) => i == 0 ? r with { Header = "Standing - until someone saw them" } : r).ToList();
        rows.AddRange(d.Security.OrderByDescending(a => a.At).Select(RowOf).Select((r, i) => i == 0 ? r with { Header = "Security alerts - the last 24 hours" } : r));
        if (d.IdsCount > 0)
        {
            var sev = d.IdsSeverity switch { "high" => ("High", Tones.Crit), "medium" => ("Medium", Tones.Warn), _ => ("Low", Tones.Info) };
            rows.Add(new AlertRow("ids", "Intrusion detection", "Suricata: " + TopicFormat.Count(d.IdsCount, "alert", "alerts"),
                "The intrusion detection of the server in front counted these; the details stay on the server.", sev.Item1, sev.Item2, "", "",
                "Suricata", "", false, false, "#approvals/blocked") { Header = "Intrusion detection", Meta = "Suricata · the server in front" });
        }
        int focus = focusId is null ? -1 : rows.FindIndex(r => r.Id == focusId);
        bool muted = d.MutedUntil is { } mu && mu > now;
        int high = d.Security.Count(a => a.Severity == "high");
        // (1.10.1) which sniffers they came from: the Wi-Fi ones, the Bluetooth ones (ZIGMon 5.87) or both
        bool fromBle = d.Security.Any(a => a.Source == "ble"), fromWifi = d.Security.Any(a => a.Source != "ble");
        string sniffers = fromBle && fromWifi ? "Wi-Fi & Bluetooth sniffers" : fromBle ? "Bluetooth sniffers" : "Wi-Fi sniffers";
        var stats = new List<TopicStat>
        {
            new("Standing", d.Standing.Count.ToString(Inv), d.Standing.Count > 0 ? Tones.Crit : Tones.Ok,
                d.Standing.Count > 0 ? "until someone saw them" : "nothing waiting"),
            new("Security · 24 h", d.Security.Count.ToString(Inv), high > 0 ? Tones.Crit : d.Security.Count > 0 ? Tones.Warn : Tones.Ok,
                d.Security.Count > 0 ? TopicFormat.Count(high, "high", "high") + " · " + sniffers : "the sniffers are quiet"),
            new("Intrusion detection", d.IdsCount.ToString(Inv), d.IdsCount > 0 ? Tones.Warn : Tones.Ok, "Suricata, the server in front"),
            new("Notifications", muted ? "Hushed" : "On", muted ? Tones.Warn : Tones.Ok,
                muted ? "until " + d.MutedUntil!.Value.ToLocalTime().ToString("HH:mm", Inv) : "every alert is heard"),
        };
        int all = d.Standing.Count + d.Security.Count + (d.IdsCount > 0 ? 1 : 0);
        string summary = all == 0 ? "All quiet" : TopicFormat.Count(d.Standing.Count, "standing", "standing") + " · "
            + TopicFormat.Count(d.Security.Count, "security alert", "security alerts") + " in 24 h";
        var timeline = d.Timeline.OrderByDescending(e => e.At).Take(60)
            .Select(e => new EventRow(e.Text, TopicViews.SourceWord(e.Source), When(e.At, now),
                e.Level == "crit" ? Tones.Crit : Tones.Warn)).ToList();
        return new AlertsView(stats, rows, timeline, muted, muted ? "Hushed until " + d.MutedUntil!.Value.ToLocalTime().ToString("HH:mm", Inv) : "Notifications on",
            d.CanHush, d.CanAck, summary, focus, d.CanAck ? "" : ActionLock(AckPermission), d.CanHush ? "" : ActionLock(HushPermission));
    }

    /// <summary>The hush menu: an hour, four hours, until 7 tomorrow morning - and "heard again" while hushed.</summary>
    public static IReadOnlyList<HushChoice> HushChoices(DateTimeOffset now, bool muted)
    {
        var list = new List<HushChoice> { new("For 1 hour", 60, null, false), new("For 4 hours", 240, null, false) };
        var local = now.ToLocalTime();
        var morning = new DateTimeOffset(local.Date.AddDays(local.Hour < 7 ? 0 : 1).AddHours(7), local.Offset);
        if (morning - now <= TimeSpan.FromHours(24)) list.Add(new HushChoice("Until 07:00", null, morning, false));
        if (muted) list.Add(new HushChoice("Hear them again", null, null, true));
        return list;
    }

    /// <summary>The alert id an overview line's link names ("#alerts/1a2b3c4d" → "1a2b3c4d"), or null.</summary>
    public static string? AlertIdOf(string? link)
    {
        if (link is null || !link.StartsWith("#alerts/", StringComparison.Ordinal)) return null;
        string id = link[8..];
        return id.Length is >= 4 and <= 32 && id.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f') ? id : null;
    }
}

/// <summary>A search as the windows do it: every word must be found in one of the fields, ignoring case and accents.</summary>
public static class Search
{
    public static string Fold(string? s)
    {
        if (string.IsNullOrEmpty(s)) return "";
        var sb = new StringBuilder(s.Length);
        foreach (char c in s.Normalize(NormalizationForm.FormD))
            if (CharUnicodeInfo.GetUnicodeCategory(c) != UnicodeCategory.NonSpacingMark) sb.Append(char.ToLowerInvariant(c));
        return sb.ToString();
    }

    public static bool Matches(string? query, params string?[] fields)
    {
        var words = Fold(query).Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (words.Length == 0) return true;
        var hay = string.Join("\u0001", fields.Select(Fold));
        return words.All(w => hay.Contains(w, StringComparison.Ordinal));
    }
}

/// <summary>
/// The devices that came back while the Offline window is open: one offline at the last answer and not at this one is
/// "back online" for <paramref name="keep"/> (a green row at the top), then goes. The first answer names none.
/// </summary>
public sealed class BackOnlineTracker
{
    private Dictionary<string, OfflineDevice>? _last;
    private readonly Dictionary<string, (OfflineDevice Device, DateTimeOffset At)> _back = new(StringComparer.Ordinal);

    private static string Key(OfflineDevice d) => d.Name + "\u001F" + (d.Room ?? "");

    public IReadOnlyList<(OfflineDevice Device, DateTimeOffset At)> Update(IReadOnlyList<OfflineDevice> offline, DateTimeOffset now, TimeSpan keep)
    {
        var current = new Dictionary<string, OfflineDevice>(StringComparer.Ordinal);
        foreach (var d in offline) current[Key(d)] = d;
        if (_last is not null)
            foreach (var (k, d) in _last)
                if (!current.ContainsKey(k)) _back[k] = (d, now);
        foreach (var k in _back.Keys.ToList())
            if (current.ContainsKey(k) || now - _back[k].At > keep) _back.Remove(k);
        _last = current;
        return _back.Values.OrderByDescending(x => x.At).ToList();
    }

    public IReadOnlyList<(OfflineDevice Device, DateTimeOffset At)> Now(DateTimeOffset now, TimeSpan keep) =>
        _back.Values.Where(x => now - x.At <= keep).OrderByDescending(x => x.At).ToList();
}

/// <summary>
/// A click on a row of the tray's overview toggles its window as a deck key does: opens it, brings it to the front when
/// it is behind, closes it when it was in front. The tray menu itself takes the focus, so "in front" is the window that
/// was the foreground one when the menu opened: still it, or deactivated in the moment the tray icon was clicked.
/// </summary>
public static class TrayToggle
{
    public static readonly TimeSpan Moment = TimeSpan.FromSeconds(1.5);

    public static bool WasInFront(bool foregroundNow, DateTimeOffset? deactivatedAt, DateTimeOffset menuOpenedAt) =>
        foregroundNow || deactivatedAt is { } d && (menuOpenedAt - d).Duration() <= Moment;

    public static ToggleAction Decide(bool open, bool visible, bool minimized, bool wasInFront) =>
        DeckToggle.Decide(open, visible, minimized, wasInFront);
}

public sealed partial class ZigmonClient
{
    /// <summary>POST topic-switch {"id", "on", "by_hand"} (needs controls.switch): one socket switched. ZIGMon's refusal in its words.</summary>
    public async Task<(bool Ok, string Message, bool? On)> SwitchPlugAsync(string id, bool on, bool byHand, CancellationToken cancellationToken)
    {
        if (!PlugIds.IsValid(id)) return (false, "That socket cannot be switched from here.", null);
        byte[] body = JsonSerializer.SerializeToUtf8Bytes(new Dictionary<string, object> { ["id"] = id, ["on"] = on, ["by_hand"] = byHand });
        byte[] got;
        try
        {
            got = await FetchAsync(Address.Endpoint("topic-switch"), RequestTimeout, "application/json", MaxErrorBytes, cancellationToken,
                System.Net.Http.HttpMethod.Post, body, refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return (false, r.Words, null);
        }
        bool? now = null;
        string said = on ? "Switched on." : "Switched off.";
        try
        {
            using var doc = JsonDocument.Parse(got);
            if (doc.RootElement.ValueKind == JsonValueKind.Object)
            {
                if (doc.RootElement.TryGetProperty("on", out var o) && o.ValueKind is JsonValueKind.True or JsonValueKind.False) now = o.GetBoolean();
                if (ProtocolParser.Str(doc.RootElement, "said", 120) is { Length: > 0 } s) said = char.ToUpperInvariant(s[0]) + s[1..] + ".";
            }
        }
        catch (JsonException)
        {
        }
        return (true, said, now);
    }

    /// <summary>POST topic-hush (needs controls.hush): {"minutes"} | {"until"} | {"off": true}. The hush until when, or null (heard).</summary>
    public async Task<(bool Ok, string Message, DateTimeOffset? Until)> HushAsync(HushChoice choice, CancellationToken cancellationToken)
    {
        var o = new Dictionary<string, object>();
        if (choice.Off) o["off"] = true;
        else if (choice.Until is { } u) o["until"] = u.ToUnixTimeSeconds();
        else if (choice.Minutes is { } m && m is >= 1 and <= 1440) o["minutes"] = m;
        else return (false, "That is not a time to hush for.", null);
        byte[] got;
        try
        {
            got = await FetchAsync(Address.Endpoint("topic-hush"), RequestTimeout, "application/json", MaxErrorBytes, cancellationToken,
                System.Net.Http.HttpMethod.Post, JsonSerializer.SerializeToUtf8Bytes(o), refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return (false, r.Words, null);
        }
        DateTimeOffset? until = null;
        try
        {
            using var doc = JsonDocument.Parse(got);
            if (doc.RootElement.ValueKind == JsonValueKind.Object && doc.RootElement.TryGetProperty("muted_until", out var mu)
                && mu.ValueKind == JsonValueKind.Number && mu.TryGetInt64(out long t) && t > 978307200 && t < 7258118400)
                until = DateTimeOffset.FromUnixTimeSeconds(t);
        }
        catch (JsonException)
        {
        }
        return (true, choice.Off ? "Alerts are heard again." : until is { } x ? "Alerts hushed until " + x.ToLocalTime().ToString("HH:mm", CultureInfo.InvariantCulture) + "." : "Alerts hushed.", until);
    }
}
