using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;

namespace ZigmonNotifier.Core;

/// <summary>
/// (1.5.0) How the alerts of one source behave - a watched sensor, or a kind of ZIGMon's alerts (Wi-Fi evil twins, ...).
/// Every field left null follows Settings → Alerts, so a sensor nobody touched behaves exactly as before.
/// </summary>
public class AlertStyle
{
    /// <summary>A card pops up (null or true); false: no card - only the sound, played once.</summary>
    public bool? Popup { get; set; }
    /// <summary>The sound: an <see cref="AlarmSounds"/> id, "file" for <see cref="SoundFile"/>, "none" for silence; null = the default one.</summary>
    public string? SoundId { get; set; }
    /// <summary>The own .wav file, when SoundId is "file".</summary>
    public string? SoundFile { get; set; }
    /// <summary>How long it plays (<see cref="AlertChoices.SoundLengths"/>); null = the default.</summary>
    public int? SoundSeconds { get; set; }
    /// <summary>Its volume, 5..100 in steps of 5; null = the default.</summary>
    public int? Volume { get; set; }
    /// <summary>The card closes by itself after (<see cref="AlertChoices.CloseAfter"/>); null = the default.</summary>
    public int? CloseAfter { get; set; }
    /// <summary>The card takes the keyboard focus; null = the default.</summary>
    public bool? TakeFocus { get; set; }
    /// <summary>Only at these times (null: always).</summary>
    public AlertTimes? Times { get; set; }

    /// <summary>Whether anything differs from the defaults.</summary>
    public bool IsCustom => Popup == false || SoundId is not null || SoundSeconds is not null || Volume is not null
        || CloseAfter is not null || TakeFocus is not null || Times is not null;

    /// <summary>Back to Settings → Alerts for everything.</summary>
    public void ResetStyle()
    {
        Popup = null; SoundId = null; SoundFile = null; SoundSeconds = null; Volume = null; CloseAfter = null; TakeFocus = null; Times = null;
    }

    /// <summary>Puts what came from disk in order (unknown values back to the default).</summary>
    public void CleanStyle()
    {
        if (Popup == true) Popup = null;
        string? file = NotifierSettings.CleanSoundFile(SoundFile);
        SoundId = SoundId == AlarmSounds.FileId ? (file is null ? null : AlarmSounds.FileId)
            : SoundId == AlarmSounds.NoneId || AlarmSounds.IsKnown(SoundId) ? SoundId : null;
        SoundFile = SoundId == AlarmSounds.FileId ? file : null;
        if (SoundSeconds is { } ss) SoundSeconds = AlertChoices.Snap(ss, AlertChoices.SoundLengths, AlertChoices.Once);
        if (Volume is { } v) Volume = AlertChoices.SnapVolume(v);
        if (CloseAfter is { } c) CloseAfter = AlertChoices.Snap(c, AlertChoices.CloseAfter, 0);
        Times = AlertTimes.Clean(Times);
    }

    public void CopyStyle(AlertStyle o)
    {
        Popup = o.Popup; SoundId = o.SoundId; SoundFile = o.SoundFile; SoundSeconds = o.SoundSeconds; Volume = o.Volume;
        CloseAfter = o.CloseAfter; TakeFocus = o.TakeFocus; Times = o.Times is null ? null : AlertTimes.Clean(o.Times);
    }
}

/// <summary>
/// (1.5.0) The days and the hours a source alerts, in this computer's local time. From == To: the whole day. From
/// after To runs over midnight: "22:00-06:00 on Monday" is Monday night into Tuesday morning.
/// </summary>
public sealed class AlertTimes
{
    public const int AllDays = 0x7F;
    public const string OutsideIgnore = "ignore";
    public const string OutsideSilent = "silent";

    /// <summary>Bit 0 Monday ... bit 6 Sunday.</summary>
    public int Days { get; set; } = AllDays;
    /// <summary>Minutes after midnight, in steps of 15.</summary>
    public int From { get; set; } = 22 * 60;
    public int To { get; set; } = 6 * 60;
    /// <summary>Outside these times: "ignore" (nothing at all) or "silent" (the card without its sound).</summary>
    public string Outside { get; set; } = OutsideIgnore;

    public static int DayBit(DayOfWeek d) => 1 << (((int)d + 6) % 7);

    /// <summary>Whether this local time is inside.</summary>
    public bool Contains(DateTime local)
    {
        int m = local.Hour * 60 + local.Minute;
        bool today = (Days & DayBit(local.DayOfWeek)) != 0;
        bool yesterday = (Days & DayBit(local.AddDays(-1).DayOfWeek)) != 0;
        if (From == To) return today;
        if (From < To) return today && m >= From && m < To;
        return (today && m >= From) || (yesterday && m < To);
    }

    public static AlertTimes? Clean(AlertTimes? t)
    {
        if (t is null) return null;
        int days = t.Days & AllDays;
        return new AlertTimes
        {
            Days = days == 0 ? AllDays : days,
            From = Quarter(t.From), To = Quarter(t.To),
            Outside = t.Outside == OutsideSilent ? OutsideSilent : OutsideIgnore,
        };
    }

    private static int Quarter(int m) => m < 0 || m >= 1440 ? 0 : m / 15 * 15;

    public static string Clock(int minutes) =>
        (minutes / 60).ToString("00", CultureInfo.InvariantCulture) + ":" + (minutes % 60).ToString("00", CultureInfo.InvariantCulture);

    public static readonly string[] DayNames = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };

    /// <summary>"Mon-Fri 22:00-06:00", "every day all day", "Sat, Sun 08:00-12:00".</summary>
    public string Describe()
    {
        string days = Days == AllDays ? "every day" : Days == 0x1F ? "Mon–Fri" : Days == 0x60 ? "Sat, Sun"
            : string.Join(", ", Enumerable.Range(0, 7).Where(i => (Days & (1 << i)) != 0).Select(i => DayNames[i]));
        return days + (From == To ? ", all day" : " " + Clock(From) + "–" + Clock(To));
    }
}

/// <summary>(1.5.0) One kind of ZIGMon's standing alerts and how it behaves on this computer.</summary>
public sealed class AlertSourceRule : AlertStyle
{
    public string Id { get; set; } = "";
    /// <summary>Off: alerts of this kind make no card and no sound here (they still stand in the Alerts window).
    /// (1.9.1) null: as its kind comes (<see cref="AlertSource.DefaultOn"/> - off for every kind of ZIGMon's alerts).</summary>
    public bool? Enabled { get; set; }
}

/// <summary>A kind of ZIGMon's standing alerts, as the Watched sensors window lists them. (1.9.1) Group: the heading it
/// is listed under; Glyph: its icon (Segoe MDL2); DefaultOn: whether it pops up and sounds before anyone chose.</summary>
public sealed record AlertSource(string Id, string Name, string About, string[] Kinds, string Group = AlertSources.GroupOther,
    string Glyph = "\uEA18", bool DefaultOn = false);

/// <summary>(1.5.0) The kinds of ZIGMon's standing alerts (hello.overview keys get them; ZIGMon 5.63).</summary>
public static class AlertSources
{
    public const string WifiMine = "wifi_mine";
    public const string WifiTwin = "wifi_twin";
    public const string WifiAttack = "wifi_attack";
    public const string WifiJam = "wifi_jam";
    public const string WifiOther = "wifi_other";
    public const string Rules = "rules";
    public const string Other = "other";
    // (1.9.1) an ESP32 gateway's EFR32 radio (ZIGMon 5.76): its Zigbee monitor and its Interference guard
    public const string ZigbeeNew = "zigbee_new";
    public const string ZigbeeRejoin = "zigbee_rejoin";
    public const string ZigbeeOpen = "zigbee_open";
    public const string ZigbeePan = "zigbee_pan";
    public const string RadioInterference = "radio_interference";
    public const string RadioJam = "radio_jam";
    // (1.10.1) an ESP32 gateway's Bluetooth sniffer (ZIGMon 5.87, gateway 1.11.0)
    public const string BleTracker = "ble_tracker";
    public const string BleSpam = "ble_spam";
    public const string BleImpersonation = "ble_impersonation";
    public const string BleOther = "ble_other";

    public const string GroupWifi = "Wi-Fi sniffers";
    public const string GroupBle = "Bluetooth sniffers";
    public const string GroupRadio = "Zigbee & radio";
    public const string GroupOther = "Rules and other";
    /// <summary>The headings, in their order.</summary>
    public static readonly string[] Groups = { GroupWifi, GroupBle, GroupRadio, GroupOther };

    private const string WifiGlyph = "\uE701", BleGlyph = "\uE702", RadioGlyph = "\uE968", RuleGlyph = "\uE7BA";

    public static readonly IReadOnlyList<AlertSource> All = new[]
    {
        // (1.6.2) any Wi-Fi attack ZIGMon found aimed at one of YOUR devices or access points (ZIGMon 5.66, from UniFi)
        new AlertSource(WifiMine, "Wi-Fi: attacks on your devices", "An attack the gateways' Wi-Fi sniffers heard aimed at one of your own devices or access points (ZIGMon matches them against your UniFi network).",
            new[] { "mine" }, GroupWifi, WifiGlyph),
        new AlertSource(WifiTwin, "Wi-Fi: evil twins", "Your network's name on an access point that is not yours, or with weaker security.",
            new[] { "evil_twin", "weak_twin" }, GroupWifi, WifiGlyph),
        new AlertSource(WifiAttack, "Wi-Fi: attacks on your network", "Deauthentication and disassociation floods, frames spoofed in your access points' name.",
            new[] { "deauth", "deauth_flood", "disassoc_flood", "own_deauth", "spoofed_deauth" }, GroupWifi, WifiGlyph),
        new AlertSource(WifiJam, "Wi-Fi: jamming", "The 2.4 GHz band jammed as the Wi-Fi sniffers hear it, and when it is over.",
            new[] { "jamming", "jamming_over" }, GroupWifi, WifiGlyph),
        new AlertSource(WifiOther, "Wi-Fi: floods and other", "Beacon and probe floods, a new access point on a watched channel.",
            new[] { "beacon_flood", "probe_flood", "new_ap", "eapol" }, GroupWifi, WifiGlyph),
        // (1.10.1) the Bluetooth sniffers' (ZIGMon 5.87): off until switched on here, as every kind of ZIGMon's alerts
        new AlertSource(BleTracker, "Bluetooth: an unknown tracker following", "An AirTag, SmartTag, Tile or the like that is not yours, heard near a gateway for a long time.",
            new[] { "tracker_following" }, GroupBle, BleGlyph),
        new AlertSource(BleSpam, "Bluetooth: popup spam", "Many addresses at once asking phones to pair - a Flipper's \"BLE spam\" or the like.",
            new[] { "ble_spam" }, GroupBle, BleGlyph),
        new AlertSource(BleImpersonation, "Bluetooth: your device's name used", "Something advertising the name of one of your devices from another address.",
            new[] { "impersonation" }, GroupBle, BleGlyph),
        new AlertSource(BleOther, "Bluetooth: floods and other", "An advertising flood, any other critical alert of the Bluetooth sniffers.",
            new[] { "adv_flood", "new_tracker", "new_device" }, GroupBle, BleGlyph),
        // (1.9.1) the EFR32 radio's: before, they all fell into "Other security alerts" and could not be told apart
        new AlertSource(ZigbeeNew, "Zigbee: a device not seen before", "The Zigbee monitor heard a device in your network that it does not know (nor ZIGMon's Zigbee list).",
            new[] { "zigbee_new_device", "zigbee_join" }, GroupRadio, RadioGlyph),
        new AlertSource(ZigbeeRejoin, "Zigbee: a device rejoins again and again", "A weak link, a flat battery or a fault: the same device joins over and over.",
            new[] { "zigbee_storm", "zigbee_rejoin" }, GroupRadio, RadioGlyph),
        new AlertSource(ZigbeeOpen, "Zigbee: the network open for joining", "A router or the coordinator lets new devices join your network.",
            new[] { "zigbee_permit_join" }, GroupRadio, RadioGlyph),
        new AlertSource(ZigbeePan, "Zigbee: a PAN ID conflict", "Another network with your network's PAN ID.", new[] { "zigbee_pan_conflict" }, GroupRadio, RadioGlyph),
        new AlertSource(RadioInterference, "Radio: interference on the Zigbee channel", "The Interference guard: the channel noisy or busy enough that devices may miss messages.",
            new[] { "zigbee_interference", "interference" }, GroupRadio, RadioGlyph),
        new AlertSource(RadioJam, "Radio: 2.4 GHz jamming", "The Interference guard: the whole band raised at once.", new[] { "rf_jamming" }, GroupRadio, RadioGlyph),
        new AlertSource(Rules, "Critical messages of your rules", "A rule's message sent as critical in ZIGMon.", new[] { "alert" }, GroupOther, RuleGlyph),
        new AlertSource(Other, "Other security alerts", "Anything else ZIGMon raises as a standing alert.", Array.Empty<string>(), GroupOther),
    };

    /// <summary>(1.9.1) Whether this kind pops up and sounds here: as chosen, else as it comes (off).</summary>
    public static bool IsOn(NotifierSettings s, AlertSource src) => s.FindSource(src.Id)?.Enabled ?? src.DefaultOn;

    /// <summary>The source of an alert by its kind (anything unknown is "other"); one aimed at your own devices is
    /// <see cref="WifiMine"/> whatever its kind.</summary>
    public static AlertSource Of(string? kind, bool mine)
    {
        if (mine) return All[0];
        return Of(kind);
    }

    /// <summary>The source of an alert by its kind (anything unknown is "other").</summary>
    public static AlertSource Of(string? kind)
    {
        string k = (kind ?? "").Trim().ToLowerInvariant();
        return All.FirstOrDefault(s => s.Kinds.Contains(k))
            ?? (k.StartsWith("ble_", StringComparison.Ordinal) ? Find(BleOther)! : All[^1]);   // (1.10.1) a Bluetooth sniffer's kind to come
    }

    public static AlertSource? Find(string? id) => All.FirstOrDefault(s => s.Id == id);
}

/// <summary>(1.5.0) What one alert does: a card or not, its sound, how long, how loud, when the card closes, focus.</summary>
public sealed record AlertPlan(bool Card, string? SoundId, string? SoundFile, int SoundSeconds, int Volume, int CloseAfter, bool TakeFocus)
{
    public bool Sound => SoundId is not null;
}

/// <summary>(1.5.0) Turns an event that alerts (<see cref="AlertFilter"/>) into what it does, by its source's style.</summary>
public static class AlertPlanner
{
    /// <summary>The style behind an event: its watched sensor's, or its kind's for ZIGMon's alerts; null for a test.</summary>
    public static AlertStyle? StyleOf(NotifierSettings s, TriggerEvent e) =>
        e.Kind == SensorKinds.Test ? null
        : e.Kind == SensorKinds.Alert ? s.FindSource(AlertSources.Of(e.Alert?.Kind, e.Alert?.Mine == true).Id)
        : s.FindWatched(e.Device);

    /// <summary>The plan for an event the filter let through (local: this computer's time now). Null: nothing to do.</summary>
    public static AlertPlan? Plan(NotifierSettings s, TriggerEvent e, DateTime local) => Plan(s, StyleOf(s, e), e, local);

    public static AlertPlan? Plan(NotifierSettings s, AlertStyle? st, TriggerEvent? e, DateTime local)
    {
        bool card = st?.Popup != false;
        bool silent = st?.Times is { } t && !t.Contains(local) && t.Outside == AlertTimes.OutsideSilent;
        if (e is not null && st is WatchedSensor w && e.Kind != SensorKinds.Button && e.Active == false && w.ClearsSilent) silent = true;
        string? id = null, file = null;
        if (s.Sound && !silent)
        {
            if (st?.SoundId is { } own)
            {
                if (own != AlarmSounds.NoneId) { id = own; file = own == AlarmSounds.FileId ? st.SoundFile : null; }
            }
            else { id = s.SoundId; file = s.SoundId == AlarmSounds.FileId ? s.SoundFile : null; }
            if (id == AlarmSounds.FileId && file is null) id = null;
        }
        int seconds = st?.SoundSeconds ?? s.SoundSeconds;
        if (!card) seconds = AlertChoices.Once; // no card to dismiss it: once
        if (!card && id is null) return null;
        return new AlertPlan(card, id, file, seconds, st?.Volume ?? s.Volume, st?.CloseAfter ?? s.AutoCloseSeconds, st?.TakeFocus ?? s.BringToFront);
    }

    /// <summary>"Card · Chime · once · 80 %", for the line under a row.</summary>
    public static string Describe(NotifierSettings s, AlertStyle? st, bool forSensor)
    {
        var parts = new List<string>();
        parts.Add(st?.Popup == false ? "No card" : "Card");
        string sound = !s.Sound ? "sounds off"
            : st?.SoundId == AlarmSounds.NoneId ? "silent"
            : SoundName(st?.SoundId ?? s.SoundId, st?.SoundId is null ? s.SoundFile : st.SoundFile);
        parts.Add(sound);
        if (s.Sound && st?.SoundId != AlarmSounds.NoneId)
        {
            int sec = st?.Popup == false ? AlertChoices.Once : st?.SoundSeconds ?? s.SoundSeconds;
            parts.Add(AlertChoices.SoundLengthText(sec).ToLowerInvariant());
            parts.Add((st?.Volume ?? s.Volume).ToString(CultureInfo.InvariantCulture) + " %");
        }
        if (st?.Popup != false && (st?.CloseAfter ?? s.AutoCloseSeconds) is int c && c > 0) parts.Add("closes after " + AlertChoices.CloseAfterText(c));
        if (st?.Times is { } t) parts.Add(t.Describe() + (t.Outside == AlertTimes.OutsideSilent ? " (silent outside)" : " only"));
        if (forSensor && st is WatchedSensor w && w.AlsoWhenClears) parts.Add(w.ClearsSilent ? "clears silently" : "also when it clears");
        return string.Join(" · ", parts);
    }

    private static string SoundName(string id, string? file) =>
        id == AlarmSounds.FileId ? (file is null ? "own file" : System.IO.Path.GetFileName(file)) : AlarmSounds.Find(id).Name;
}
