using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;

namespace ZigmonNotifier.Core;

// ---- (1.4.7) what each topic window shows, worked out without WPF (and tested): rows, figures, tones -----
// A tone is one of Tones.*; the window turns it into the dashboard's colours.

public static class Tones
{
    public const string Ok = "ok", Warn = "warn", Crit = "crit", Info = "info", Muted = "muted", Accent = "accent";
}

/// <summary>One figure at the top of a window: "2" "Open now", in a tone, with a line under it.</summary>
public sealed record TopicStat(string Label, string Value, string Tone, string Hint = "");

/// <summary>One bar of a chart: its height (0..1 of the tallest), its tone, and what hovering it says.</summary>
public sealed record ChartBar(double Crit, double Warn, string Label, string Tip);

public sealed record SecurityRow(string Id, string Text, string SourceWord, string When, string Link, string Tone, bool CanAck);
public sealed record EventRow(string Text, string SourceWord, string When, string Tone);
public sealed record SourceChip(string Word, int Count, string Tone)
{
    /// <summary>Its share of the three, for its bar.</summary>
    public double Fraction { get; init; }
}

public sealed record SecurityView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<SecurityRow> Alerts, IReadOnlyList<ChartBar> Hours,
    IReadOnlyList<SourceChip> Sources, IReadOnlyList<EventRow> Events, IReadOnlyList<EventRow> EvilTwins, bool CanAck, string Summary)
{
    /// <summary>(1.6.2) The attacks on your own devices and access points, a row each.</summary>
    public IReadOnlyList<WifiHitRow> Mine { get; init; } = Array.Empty<WifiHitRow>();
}

/// <summary>(1.6.2) "Pixel 8" · "your device on FSIO · Deauthentication flood · heard by SLZB-GW" · "4 min ago".</summary>
public sealed record WifiHitRow(string Name, string Sub, string When, bool Ap, string Tone);

public sealed record OpeningRow(string Name, string Kind, string StateWord, string Duration, string Tone, string Hint) : IDeviceRef
{
    public string? Ref { get; init; }
    string? IDeviceRef.DeviceRef => Ref;
}
public sealed record RoomGroup(string Room, int Open, IReadOnlyList<OpeningRow> Rows);
public sealed record ActivityRow(string Name, string Room, bool Open, string When);
public sealed record OpeningsView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<RoomGroup> Rooms, IReadOnlyList<ActivityRow> Recent, string Summary);

/// <summary>(1.10.0) One detector's row: its state in a word and a tone, the room and what it detects under its name, its
/// battery, when it last tested itself.</summary>
public sealed record SmokeRow(string Name, string Sub, string StateWord, string Tone, string Battery, string BatteryTone, string Tested,
    string TestedTone, string Hint) : IDeviceRef
{
    public string? Ref { get; init; }
    string? IDeviceRef.DeviceRef => Ref;
}
/// <summary>(1.10.0) "Smoke-Kuchyne" "smoke · Kuchyně" "4 min ago", red while it began an alarm, green when it ended.</summary>
public sealed record SmokeEventRow(string Name, string Sub, string When, string Tone);
public sealed record SmokeView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<SmokeRow> Rows, IReadOnlyList<SmokeEventRow> Recent, string Summary);

public sealed record BatteryRow(string Name, string Room, int Pct, double Fraction, string Tone, string Forecast, string Seen) : IDeviceRef
{
    public string? Ref { get; init; }
    string? IDeviceRef.DeviceRef => Ref;
    /// <summary>Its maker and model ("" when not known), and the line under its name: room · model.</summary>
    public string Model { get; init; } = "";
    public string Sub => string.Join(" · ", new[] { Room, Model }.Where(x => x.Length > 0));
    /// <summary>The band in a word: Replace now / Low soon / Fine.</summary>
    public string BandWord => Tone == Tones.Crit ? "Replace now" : Tone == Tones.Warn ? "Low" : "Fine";
}
public sealed record BatteriesView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<BatteryRow> Rows, string Summary);

public sealed record ZigbeeRow(string Name, string Sub, string Role, bool Online, int? Lqi, double Fraction, int Bars, string Tone, string State) : IDeviceRef
{
    public string? Ref { get; init; }
    string? IDeviceRef.DeviceRef => Ref;
}
public sealed record ZigbeeView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<ZigbeeRow> Rows, string Summary);

/// <summary>(1.6.0) One gateway's card: its name and the line under it, its state in a word and why, and its facts.</summary>
public sealed record GatewayCard(string Id, string Name, string Sub, string Tone, string StateWord, string Why, string Link, int Bars,
    string Uptime, string Seen, string Memory, string Radio, string RadioTone, string Modules, string Reconnects)
{
    public bool HasWhy => Why.Length > 0;
    /// <summary>(1.9.0) Its EFR32 radio's Zigbee monitor and Interference guard; null when it runs neither.</summary>
    public RadioPanelView? RadioPanel { get; init; }
    public bool HasRadioPanel => RadioPanel is not null;
}
public sealed record GatewaysView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<GatewayCard> Cards, string Summary);

public sealed record PlugRow(string Name, string Room, string Kind, string Watts, double Fraction, string Share, bool On, string Tone) : IDeviceRef
{
    string? IDeviceRef.DeviceRef => Id;
    /// <summary>Its id for switching (null: ZIGMon gave none), whether this computer may switch it, and why not.</summary>
    public string? Id { get; init; }
    public bool CanSwitch { get; init; }
    public string SwitchTip { get; init; } = "";
    /// <summary>"taken over by hand · until 18:30" while a hand holds it from the rules; "" otherwise.</summary>
    public string Held { get; init; } = "";
    /// <summary>"0.42 kWh today" (or "").</summary>
    public string Today { get; init; } = "";
    public bool Online { get; init; } = true;
    /// <summary>This computer may switch sockets, but not this one (not listed, measured only, not answering): a lock where the
    /// switch would be (why: <see cref="SwitchTip"/>). Without the permission at all there are no locks - one note says it.</summary>
    public bool Locked { get; init; }
    /// <summary>The line under its name: room · today · held.</summary>
    public string Sub => string.Join(" · ", new[] { Room, Today }.Where(x => x.Length > 0));
}
public sealed record PowerView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<PlugRow> Plugs, IReadOnlyList<PowerPoint> Hour,
    IReadOnlyList<PowerPoint> Day, string Summary)
{
    /// <summary>"Spot 3.21 CZK/kWh until 18:15" when spot prices are on, else "6.50 Kč/kWh" when a price is set, else "".</summary>
    public string PriceLine { get; init; } = "";
    /// <summary>Whether a switch shows on the rows at all, and the line said when they cannot be switched.</summary>
    public bool CanSwitch { get; init; }
    public string SwitchNote { get; init; } = "";
}

public sealed record HeatRow(string Name, string Temp, string Target, string ModeWord, double Fraction, string Tone, string State, bool Calling, bool Window)
{
    /// <summary>Where the target sits on the same 15-25 °C bar (NaN: none).</summary>
    public double Tick { get; init; } = double.NaN;
}
public sealed record HeatingView(IReadOnlyList<TopicStat> Stats, IReadOnlyList<HeatRow> Rooms, string Summary);

public static class TopicViews
{
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    private static string Ago(DateTimeOffset? at, DateTimeOffset now) => at is { } a ? TimeText.Ago(a, now) : "";

    public static string SourceWord(string source) => source switch
    {
        "suricata" => "Suricata",
        "sniffer" => "Wi-Fi sniffer",
        "ble" => "Bluetooth sniffer",          // (1.10.1, ZIGMon 5.87)
        _ => "ZIGMon",
    };

    // ---- security --------------------------------------------------------------------------------------

    public static SecurityView Security(SecurityData d, DateTimeOffset now)
    {
        int crit24 = d.Hours.Sum(h => h.Crit), warn24 = d.Hours.Sum(h => h.Warn);
        var stats = new List<TopicStat>
        {
            new("Standing alerts", d.Alerts.Count.ToString(Inv), d.Alerts.Count > 0 ? Tones.Crit : Tones.Ok,
                d.Alerts.Count > 0 ? "until acknowledged" : "all quiet"),
            new("Last 24 hours", (crit24 + warn24).ToString(Inv), crit24 > 0 ? Tones.Crit : warn24 > 0 ? Tones.Warn : Tones.Ok,
                crit24 + " critical · " + warn24 + " warnings"),
            new("Kept out", d.Blocked.ToString(Inv), Tones.Info, d.Blocked24h is { } b ? "+" + b + " in 24 h" : "addresses blocked"),
            new("Guard", d.Guarding ? "On" : "Off", d.Guarding ? Tones.Ok : Tones.Muted, d.SuricataState is { } s ? "Suricata " + s : "blocking bad addresses"),
        };
        var alerts = d.Alerts.Select(a => new SecurityRow(a.Id, a.Text, SourceWord(a.Source), Ago(a.At, now), a.Link, Tones.Crit, d.CanAck)).ToList();
        int most = Math.Max(1, d.Hours.Max(h => h.Crit + h.Warn));
        var end = d.HoursEnd.ToLocalTime();
        var bars = new List<ChartBar>();
        for (int i = 0; i < d.Hours.Count; i++)
        {
            var (c, w) = d.Hours[i];
            var from = end.AddHours(i - d.Hours.Count);
            string label = i % 6 == 0 || i == d.Hours.Count - 1 ? from.ToString("HH", Inv) : "";
            string tip = from.ToString("HH:mm", Inv) + "–" + from.AddHours(1).ToString("HH:mm", Inv) + "\n"
                + (c + w == 0 ? "nothing" : (c > 0 ? c + " critical" : "") + (c > 0 && w > 0 ? ", " : "") + (w > 0 ? w + (w == 1 ? " warning" : " warnings") : ""));
            bars.Add(new ChartBar((double)c / most, (double)w / most, label, tip));
        }
        var sources = new List<SourceChip>
        {
            new("Suricata", d.Suricata, d.Suricata > 0 ? Tones.Crit : Tones.Muted),
            new("Wi-Fi sniffer", d.Sniffer, d.Sniffer > 0 ? Tones.Warn : Tones.Muted),
            new("ZIGMon", d.Zigmon, d.Zigmon > 0 ? Tones.Info : Tones.Muted),
        };
        // (1.10.1, ZIGMon 5.87) the Bluetooth sniffers' beside the Wi-Fi sniffers' - once a ZIGMon counts them
        if (d.Ble is { } ble) sources.Insert(2, new("Bluetooth sniffer", ble, ble > 0 ? Tones.Warn : Tones.Muted));
        int allSources = Math.Max(1, d.Suricata + d.Sniffer + (d.Ble ?? 0) + d.Zigmon);
        sources = sources.Select(s => s with { Fraction = (double)s.Count / allSources }).ToList();
        var events = d.Events.Select(e => new EventRow(e.Text, SourceWord(e.Source), Ago(e.At, now), e.Level == "crit" ? Tones.Crit : Tones.Warn)).ToList();
        var twins = d.EvilTwins.Select(t => new EventRow(t.Text, t.Gateway is { } g ? "seen by " + g : "Wi-Fi sniffer", Ago(t.At, now), Tones.Warn)).ToList();
        string summary = d.Alerts.Count > 0 ? TopicFormat.Count(d.Alerts.Count, "standing alert", "standing alerts")
            : crit24 + warn24 > 0 ? "No standing alerts · " + TopicFormat.Count(crit24 + warn24, "event", "events") + " in 24 h" : "All quiet";
        var mine = d.Mine.Select(m => new WifiHitRow(m.Name,
            string.Join(" · ", new[] { (m.Ap ? "your access point" : "your device") + (m.Ssid is { } ss ? " on " + ss : ""), WifiKindWord(m.Kind),
                m.Gateway is { } gw ? "heard by " + gw : "" }.Where(x => x.Length > 0)),
            Ago(m.At, now), m.Ap, m.Severity == "high" ? Tones.Crit : Tones.Warn)).ToList();
        if (mine.Count > 0)
            summary = TopicFormat.Count(mine.Count, "attack on your devices", "attacks on your devices") + " · " + summary;
        return new SecurityView(stats, alerts, bars, sources, events, twins, d.CanAck, summary) { Mine = mine };
    }

    /// <summary>(1.6.2) A Wi-Fi sniffer's kind of alert in words.</summary>
    public static string WifiKindWord(string kind) => kind switch
    {
        "deauth_flood" => "Deauthentication flood",
        "disassoc_flood" => "Disassociation flood",
        "beacon_flood" => "Beacon flood",
        "evil_twin" => "Evil twin",
        "weak_twin" => "Twin with weaker security",
        "probe_flood" => "Probe flood",
        "own_deauth" => "Attack on your network",
        "spoofed_deauth" => "Spoofed deauthentication",
        "jamming" => "Possible jamming",
        "jamming_over" => "Jamming over",
        _ => kind.Length == 0 ? "Wi-Fi attack" : char.ToUpperInvariant(kind[0]) + kind[1..].Replace('_', ' '),
    };

    /// <summary>(1.10.1) A Bluetooth sniffer's kind of alert in words (ZIGMon 5.87, gateway 1.11.0).</summary>
    public static string BleKindWord(string kind) => kind switch
    {
        "tracker_following" => "Unknown tracker following",
        "ble_spam" => "Bluetooth popup spam",
        "impersonation" => "Your device's name used",
        "adv_flood" => "Advertising flood",
        "new_tracker" => "New tracker",
        "new_device" => "New Bluetooth device",
        _ => kind.Length == 0 ? "Bluetooth alert" : char.ToUpperInvariant(kind[0]) + kind[1..].Replace('_', ' '),
    };

    // ---- windows & doors -------------------------------------------------------------------------------

    public static readonly TimeSpan LongOpen = TimeSpan.FromMinutes(30);

    public static OpeningRow OpeningRowOf(OpeningSensor s, DateTimeOffset now)
    {
        string dur = s.Since is { } since ? TopicFormat.Duration(now - since) : "";
        string tone = !s.Online ? Tones.Muted
            : s.Open && (s.HeatingLoss || s.Since is { } t && now - t >= LongOpen) ? Tones.Crit
            : s.Open ? Tones.Warn : Tones.Ok;
        string word = !s.Online ? "Offline" : s.Open ? "Open" : "Closed";
        string hint = s.Open && s.HeatingLoss ? (dur.Length > 0 ? "open " + dur + " · heating on" : "open · heating on")
            : s.Open ? (dur.Length > 0 ? "open for " + dur : "open")
            : dur.Length > 0 ? "closed " + dur + " ago" : "closed";
        return new OpeningRow(s.Name, s.Kind, word, s.Open ? dur : "", tone, hint) { Ref = s.Ref };
    }

    public static OpeningsView Openings(OpeningsData d, DateTimeOffset now)
    {
        var open = d.Sensors.Where(s => s.Open).ToList();
        var longest = open.Where(s => s.Since is not null).OrderBy(s => s.Since).FirstOrDefault();
        var stats = new List<TopicStat>
        {
            new("Open now", open.Count.ToString(Inv), open.Count == 0 ? Tones.Ok : d.HeatingLoss ? Tones.Crit : Tones.Warn,
                open.Count == 0 ? "everything is shut" : string.Join(", ", open.Take(2).Select(s => s.Name)) + (open.Count > 2 ? " …" : "")),
            new("Sensors", d.Sensors.Count.ToString(Inv), Tones.Info, d.Sensors.Count(s => !s.Online) is var off and > 0 ? off + " offline" : "all reporting"),
            new("Longest open", longest?.Since is { } ls ? TopicFormat.Duration(now - ls) : "—",
                longest?.Since is { } l2 && now - l2 >= LongOpen ? Tones.Crit : Tones.Muted, longest?.Name ?? "nothing open"),
            new("Heating", d.HeatingLoss ? "Losing heat" : "Fine", d.HeatingLoss ? Tones.Crit : Tones.Ok,
                d.HeatingLoss ? "heat going out a window" : "no heat going out"),
        };
        var rooms = d.Sensors
            .GroupBy(s => s.Room ?? "", StringComparer.Ordinal)
            .Select(g => new RoomGroup(g.Key.Length > 0 ? g.Key : "Elsewhere", g.Count(s => s.Open),
                g.OrderBy(s => !s.Open).ThenBy(s => s.Name, StringComparer.CurrentCultureIgnoreCase).Select(s => OpeningRowOf(s, now)).ToList()))
            .OrderByDescending(g => g.Open > 0)
            .ThenBy(g => g.Room == "Elsewhere")
            .ThenBy(g => g.Room, StringComparer.CurrentCultureIgnoreCase)
            .ToList();
        var recent = d.Recent.OrderByDescending(e => e.At).Take(30)
            .Select(e => new ActivityRow(e.Name, e.Room ?? "", e.Open, Ago(e.At, now))).ToList();
        string summary = open.Count == 0 ? "Everything is shut" : TopicFormat.Count(open.Count, "open", "open") + " of " + d.Sensors.Count;
        return new OpeningsView(stats, rooms, recent, summary);
    }

    // ---- (1.10.0) smoke detectors ----------------------------------------------------------------------------

    /// <summary>A month: a detector not tested for longer is worth a test.</summary>
    public static readonly TimeSpan TestDue = TimeSpan.FromDays(31);

    private static string AlarmWord(string kind) => kind switch { "gas" => "GAS", "co" => "CARBON MONOXIDE", _ => "SMOKE" };

    public static SmokeRow SmokeRowOf(SmokeDetector s, DateTimeOffset now)
    {
        string tone = s.Alarm ? Tones.Crit : !s.Online ? Tones.Warn : s.Testing ? Tones.Info : s.State == "unknown" ? Tones.Muted : Tones.Ok;
        string word = s.Alarm ? AlarmWord(s.State) : !s.Online ? "Offline" : s.Testing ? "Self-test" : s.State == "unknown" ? "Not heard yet" : "Clear";
        string what = s.Detects.Count == 0 ? "smoke" : string.Join(" & ", s.Detects.Select(d => d == "co" ? "CO" : d));
        string sub = string.Join(" · ", new[] { s.Room ?? "", what }.Where(x => x.Length > 0));
        bool due = s.TestedAt is not { } t || now - t > TestDue;
        string tested = s.TestedAt is { } ta ? "tested " + Ago(ta, now) : "never tested";
        string hint = s.Alarm ? (s.Muted ? "siren muted for now" : "the detector is sounding")
            + (s.Density is { } dn ? " · " + dn.ToString(s.DensityUnit == "dB/m" ? "0.##" : "0", Inv) + " " + s.DensityUnit : "")
            : !s.Online ? (s.LastSeen is { } ls ? "not heard from " + Ago(ls, now) : "not heard from")
            : s.Outages is { } o ? TopicFormat.Count(o, "power outage", "power outages") : "";
        return new SmokeRow(s.Name, sub, word, tone, s.Battery is { } b ? b.ToString(Inv) + " %" : "—",
            s.Battery is { } b2 ? (b2 <= 10 ? Tones.Crit : b2 <= 20 ? Tones.Warn : Tones.Ok) : Tones.Muted,
            tested, due ? Tones.Warn : Tones.Muted, hint) { Ref = s.Ref };
    }

    public static SmokeView Smoke(SmokeData d, DateTimeOffset now)
    {
        var alarm = d.Detectors.Where(s => s.Alarm).ToList();
        int off = d.Detectors.Count(s => !s.Online);
        int due = d.Detectors.Count(s => s.TestedAt is not { } t || now - t > TestDue);
        var low = d.Detectors.Where(s => s.Battery is { } b && b <= 20).OrderBy(s => s.Battery).ToList();
        var stats = new List<TopicStat>
        {
            new("Alarm", alarm.Count == 0 ? "None" : alarm.Count.ToString(Inv), alarm.Count == 0 ? Tones.Ok : Tones.Crit,
                alarm.Count == 0 ? "no smoke, gas or CO" : string.Join(", ", alarm.Take(2).Select(s => s.Name)) + (alarm.Count > 2 ? " …" : "")),
            new("Detectors", d.Detectors.Count.ToString(Inv), off > 0 ? Tones.Warn : Tones.Info, off > 0 ? off + " offline" : "all reporting"),
            new("Tested this month", (d.Detectors.Count - due).ToString(Inv) + " of " + d.Detectors.Count.ToString(Inv),
                due > 0 ? Tones.Warn : Tones.Ok, due > 0 ? TopicFormat.Count(due, "is due a test", "are due a test") : "all tested"),
            new("Lowest battery", low.Count > 0 ? low[0].Battery + " %" : d.Detectors.Where(s => s.Battery is not null).Select(s => s.Battery!.Value)
                    .DefaultIfEmpty(-1).Min() is var m and >= 0 ? m + " %" : "—",
                low.Any(s => s.Battery <= 10) ? Tones.Crit : low.Count > 0 ? Tones.Warn : Tones.Ok, low.Count > 0 ? low[0].Name : "all fine"),
        };
        var rows = d.Detectors
            .OrderBy(s => s.Alarm ? 0 : !s.Online ? 1 : s.Testing ? 2 : 3)
            .ThenBy(s => s.Room ?? "\uffff", StringComparer.CurrentCultureIgnoreCase)
            .ThenBy(s => s.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(s => SmokeRowOf(s, now)).ToList();
        var recent = d.Recent.OrderByDescending(e => e.At).Take(30)
            .Select(e => new SmokeEventRow(e.Name, string.Join(" · ", new[] { e.On ? AlarmWord(e.Kind).ToLowerInvariant() : "clear again", e.Room ?? "" }
                .Where(x => x.Length > 0)), Ago(e.At, now), e.On ? Tones.Crit : Tones.Ok)).ToList();
        string summary = d.Detectors.Count == 0 ? "No detector yet"
            : alarm.Count > 0 ? "ALARM: " + string.Join(", ", alarm.Select(s => s.Name))
            : (d.Detectors.Count == 1 ? "The detector is clear" : "All " + d.Detectors.Count + " clear") + (off > 0 ? " · " + off + " offline" : "");
        return new SmokeView(stats, rows, recent, summary);
    }

    // ---- batteries -------------------------------------------------------------------------------------

    public static string BandTone(int pct, double warn, double crit) => pct <= crit ? Tones.Crit : pct <= warn ? Tones.Warn : Tones.Ok;

    public static string ForecastWords(int? days) => days switch
    {
        null => "",
        0 => "empty any day now",
        1 => "about a day left",
        < 60 => "about " + days.Value.ToString(Inv) + " days left",
        < 730 => "about " + (days.Value / 30).ToString(Inv) + " months left",
        _ => "years left",
    };

    public static BatteriesView Batteries(BatteriesData d, DateTimeOffset now)
    {
        var rows = d.Devices
            .OrderBy(x => x.Pct).ThenBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(x => new BatteryRow(x.Name, x.Room ?? "", x.Pct, x.Pct / 100.0, BandTone(x.Pct, d.Warn, d.Crit), ForecastWords(x.ForecastDays),
                !x.Online ? "offline" : x.LastSeen is { } s ? "seen " + TimeText.Ago(s, now) : "") { Model = x.Model ?? "", Ref = x.Ref })
            .ToList();
        int low = rows.Count(r => r.Tone != Tones.Ok);
        var lowest = rows.FirstOrDefault();
        var soonest = d.Devices.Where(x => x.ForecastDays is not null).OrderBy(x => x.ForecastDays).FirstOrDefault();
        var stats = new List<TopicStat>
        {
            new("Lowest", lowest is null ? "—" : lowest.Pct + " %", lowest?.Tone ?? Tones.Muted, lowest?.Name ?? "no battery reports"),
            new("Need a new battery", low.ToString(Inv), low > 0 ? Tones.Warn : Tones.Ok,
                "at or below " + d.Warn.ToString("0", Inv) + " %"),
            new("Devices", rows.Count.ToString(Inv), Tones.Info,
                rows.Count > 0 ? "average " + Math.Round(rows.Average(r => r.Pct)).ToString(Inv) + " %" : ""),
            new("Next to run out", soonest is null ? "—" : TopicFormat.Duration(TimeSpan.FromDays(soonest.ForecastDays!.Value)),
                soonest is { ForecastDays: < 14 } ? Tones.Warn : Tones.Muted, soonest?.Name ?? "no trend yet"),
        };
        string summary = rows.Count == 0 ? "No device reports a battery" : low == 0 ? "All batteries fine"
            : TopicFormat.Count(low, "battery wants changing", "batteries want changing");
        return new BatteriesView(stats, rows, summary);
    }

    // ---- zigbee ----------------------------------------------------------------------------------------

    /// <summary>Signal bars 1..4 for a link quality 0..255 (none known: 0).</summary>
    public static int SignalBars(int? lqi) => lqi switch { null => 0, < 40 => 1, < 90 => 2, < 160 => 3, _ => 4 };

    public static string LqiTone(int? lqi) => lqi switch { null => Tones.Muted, < 40 => Tones.Crit, < 90 => Tones.Warn, _ => Tones.Ok };

    public static ZigbeeView Zigbee(ZigbeeData d, DateTimeOffset now)
    {
        var rows = d.Devices
            .OrderBy(x => x.Online).ThenBy(x => x.Role != "coordinator").ThenBy(x => x.Lqi ?? 999)
            .ThenBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(x =>
            {
                string role = x.Role switch { "coordinator" => "Coordinator", "router" => "Router", _ => "End device" };
                var sub = new List<string>();
                if (x.Room is { } r) sub.Add(r);
                if (x.Parent is { } p) sub.Add("via " + p);
                string state = x.Online ? (x.LastSeen is { } s ? TimeText.Ago(s, now) : "online")
                    : "offline" + (x.OfflineAt is { } o ? " for " + TopicFormat.Duration(now - o) : x.LastSeen is { } s2 ? " · last " + TimeText.Ago(s2, now) : "");
                return new ZigbeeRow(x.Name, string.Join(" · ", sub), role, x.Online, x.Lqi, (x.Lqi ?? 0) / 255.0, SignalBars(x.Lqi),
                    x.Online ? LqiTone(x.Lqi) : Tones.Crit, state) { Ref = x.Id };
            })
            .ToList();
        int on = d.Devices.Count(x => x.Online), off = d.Devices.Count - on;
        var weakest = d.Devices.Where(x => x.Online && x.Lqi is not null).OrderBy(x => x.Lqi).FirstOrDefault();
        var stats = new List<TopicStat>
        {
            new("Online", on.ToString(Inv), Tones.Ok, d.Bridge is { } b ? "Zigbee2MQTT " + b : d.Broker ? "broker connected" : "broker not connected"),
            new("Offline", off.ToString(Inv), off > 0 ? Tones.Crit : Tones.Ok, off > 0 ? rows.First().Name : "nobody missing"),
            new("Weakest signal", weakest?.Lqi?.ToString(Inv) ?? "—", LqiTone(weakest?.Lqi), weakest?.Name ?? "no link quality known"),
            new("Routers", d.Devices.Count(x => x.Role == "router").ToString(Inv), Tones.Info, "carry the mesh"),
        };
        string summary = off > 0 ? TopicFormat.Count(off, "device offline", "devices offline") + " · " + on + " online" : on + " devices, all online";
        return new ZigbeeView(stats, rows, summary);
    }

    // ---- (1.6.0) the ESP32 gateways ----------------------------------------------------------------------

    /// <summary>Wi-Fi bars (0..4) of a signal in dBm.</summary>
    public static int RssiBars(int? rssi) => rssi switch { null => 0, >= -55 => 4, >= -67 => 3, >= -75 => 2, >= -85 => 1, _ => 0 };

    public static GatewaysView Gateways(GatewaysData d, DateTimeOffset now)
    {
        static int Rank(string level) => level switch { "crit" => 0, "warn" => 1, _ => 2 };
        var cards = d.Gateways
            .OrderBy(g => Rank(g.Level)).ThenBy(g => g.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(g =>
            {
                string tone = g.Level == "crit" ? Tones.Crit : g.Level == "warn" ? Tones.Warn : Tones.Ok;
                string word = g.Level == "crit" ? "Needs attention" : g.Level == "warn" ? "Check" : "All fine";
                var sub = new List<string>();
                if (g.Room is { } r) sub.Add(r);
                if (g.Board is { } b) sub.Add(b);
                if (g.Fw is { } f) sub.Add("firmware " + f);
                string link = g.Net == "eth" ? "Ethernet" : g.Net == "wifi" ? "Wi-Fi" + (g.Rssi is { } rs ? " " + rs.ToString(Inv) + " dBm" : "") : "—";
                string radio = g.RadioMode is { } rm
                    ? rm + (g.Radio == "running" ? " · runs" : g.Radio is { } rs0 ? " · " + rs0.Replace('_', ' ') : "")
                    : g.Radio switch
                {
                    null => "—",
                    "running" => "running",
                    "no_answer" => "not answering",
                    "bootloader" => "in its bootloader",
                    { } x => x.Replace('_', ' '),
                };
                string radioTone = g.Radio switch { null => Tones.Muted, "running" => Tones.Ok, "no_answer" or "bootloader" => Tones.Crit, _ => Tones.Warn };
                return new GatewayCard(g.Id, g.Name, string.Join(" · ", sub), g.Online ? tone : Tones.Crit, g.Online ? word : "Offline",
                    g.Why ?? "", link, g.Net == "eth" ? 4 : RssiBars(g.Rssi),
                    g.UptimeS is { } u ? "up " + TopicFormat.Duration(TimeSpan.FromSeconds(u)) : "—",
                    g.LastOk is { } lo ? TimeText.Ago(lo, now) : "not reached yet",
                    g.HeapKb is { } hk ? hk.ToString(Inv) + " KB free" : "—", radio, radioTone,
                    g.Modules.Count > 0 ? string.Join(" · ", g.Modules) : "no modules",
                    g.Reconnects > 0 ? TopicFormat.Count(g.Reconnects, "reconnect", "reconnects") + " in the last hour" : "")
                { RadioPanel = g.ZRadio is { } zr ? RadioViews.Panel(zr) : null };
            })
            .ToList();
        int off = d.Gateways.Count(g => !g.Online), bad = d.Gateways.Count(g => g.Level != "ok");
        var weakest = d.Gateways.Where(g => g.Online && g.Net == "wifi" && g.Rssi is not null).OrderBy(g => g.Rssi).FirstOrDefault();
        var stats = new List<TopicStat>
        {
            new("All fine", d.OkN.ToString(Inv) + " / " + d.Total.ToString(Inv), d.OkN == d.Total ? Tones.Ok : Tones.Warn, d.Total == 0 ? "no gateway yet" : "gateways"),
            new("Offline", off.ToString(Inv), off > 0 ? Tones.Crit : Tones.Ok, off > 0 ? d.Gateways.First(g => !g.Online).Name : "every gateway answers"),
            new("To check", bad.ToString(Inv), bad > 0 ? Tones.Warn : Tones.Ok,
                bad > 0 && cards.FirstOrDefault(c => c.HasWhy) is { } w ? w.Name + " · " + w.Why : "nothing to look at"),
            new("Weakest Wi-Fi", weakest?.Rssi is { } wr ? wr.ToString(Inv) + " dBm" : "—",
                weakest is null ? Tones.Muted : RssiBars(weakest.Rssi) <= 1 ? Tones.Warn : Tones.Ok, weakest?.Name ?? "none on Wi-Fi"),
        };
        string summary = d.Total == 0 ? "No ESP32 gateway in ZIGMon"
            : bad == 0 ? TopicFormat.Count(d.Total, "gateway", "gateways") + ", all fine"
            : TopicFormat.Count(bad, "gateway to check", "gateways to check") + " of " + d.Total;
        return new GatewaysView(stats, cards, summary);
    }

    // ---- power -----------------------------------------------------------------------------------------

    public static PowerView Power(PowerData d, DateTimeOffset now)
    {
        double most = Math.Max(1, d.Plugs.Max(p => p.W ?? 0));
        double total = d.Total is > 0 ? d.Total.Value : d.Plugs.Sum(p => Math.Max(0, p.W ?? 0));
        var plugs = d.Plugs
            .OrderByDescending(p => p.W ?? 0).ThenBy(p => p.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(p => new PlugRow(p.Name, p.Room ?? "", p.Kind, p.Online ? TopicFormat.Watts(p.W) : "offline", Math.Clamp((p.W ?? 0) / most, 0, 1),
                total > 0 && p.W is > 0 ? Math.Round(100 * p.W.Value / total).ToString(Inv) + " %" : "",
                p.On, !p.Online ? Tones.Muted : p.Kind == "light" ? Tones.Warn : Tones.Accent)
            {
                Id = p.Id, Online = p.Online,
                CanSwitch = p.CanSwitch && p.Online,
                Locked = p.Id is not null && d.CanSwitch && !(p.CanSwitch && p.Online),
                SwitchTip = NativeViews.SwitchTip(p, d.CanSwitch),
                Held = p.HeldBy is { } by ? "taken over by " + by + (p.HeldUntil is { } u ? " · until " + u.ToLocalTime().ToString("HH:mm", Inv) : "") : "",
                Today = p.TodayKwh is { } k ? TopicFormat.Kwh(k) + " today" : "",
            })
            .ToList();
        double? peak = d.Hour.Count > 0 ? d.Hour.Max(p => p.W) : null;
        var stats = new List<TopicStat>
        {
            new("Now", TopicFormat.Watts(d.Total), Tones.Accent, peak is { } pk ? "peak this hour " + TopicFormat.Watts(pk) : "the whole house"),
            new("Today", TopicFormat.Kwh(d.KwhToday), Tones.Info, NativeViews.CostWords(d) is { Length: > 0 } cost ? cost : "since midnight"),
            new("Sockets", TopicFormat.Watts(d.Sockets), Tones.Accent, TopicFormat.Count(d.SocketsOn, "on", "on")),
            new("Lights", TopicFormat.Watts(d.Lights), Tones.Warn, TopicFormat.Count(d.LightsOn, "on", "on")),
        };
        return new PowerView(stats, plugs, d.Hour, d.Day, TopicFormat.Watts(d.Total) + " now" + (d.KwhToday is { } k ? " · " + TopicFormat.Kwh(k) + " today" : ""))
        {
            PriceLine = NativeViews.PriceLine(d, now), CanSwitch = d.CanSwitch && plugs.Any(x => x.CanSwitch),
            SwitchNote = d.Plugs.Any(x => x.Id is not null) && !d.CanSwitch ? NativeViews.ActionLock(NativeViews.SwitchPermission) : "",
        };
    }

    // ---- heating ---------------------------------------------------------------------------------------

    public static readonly IReadOnlyDictionary<string, string> ModeWords = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["plan"] = "Plan", ["comfort"] = "Comfort", ["eco"] = "Eco", ["night"] = "Night", ["max"] = "Max", ["off"] = "Off", ["manual"] = "By hand",
    };

    public static HeatingView Heating(HeatingData d, DateTimeOffset now)
    {
        var rooms = d.Rooms.Select(r =>
        {
            string mode = ModeWords.TryGetValue(r.Mode, out var w) ? w : r.Mode;
            if (r.Hold) mode += " · held";
            string tone = r.Window ? Tones.Info : r.Calling ? Tones.Warn : r.Mode == "off" ? Tones.Muted : Tones.Ok;
            string state = r.Window ? "window open - paused" : r.Calling ? "heating" + (r.Target is { } t && r.Temperature is { } c ? " · " + (t - c).ToString("0.0", Inv) + " °C to go" : "")
                : r.Mode == "off" ? "off" : "at temperature";
            // the bar: where the room is between 15 °C and 25 °C (the target a tick on it)
            double frac = r.Temperature is { } tc ? Math.Clamp((tc - 15) / 10, 0, 1) : 0;
            return new HeatRow(r.Name, TopicFormat.Temp(r.Temperature), r.Target is { } tg ? "→ " + TopicFormat.Temp(tg) : "", mode, frac, tone, state, r.Calling, r.Window)
            {
                Tick = r.Target is { } tt ? Math.Clamp((tt - 15) / 10, 0, 1) : double.NaN,
            };
        }).ToList();
        int calling = d.Rooms.Count(r => r.Calling);
        var coldest = d.Rooms.Where(r => r.Temperature is not null).OrderBy(r => r.Temperature).FirstOrDefault();
        var stats = new List<TopicStat>
        {
            new("Heating", d.Enabled ? "On" : "Off", d.Enabled ? Tones.Ok : Tones.Muted, d.Enabled ? "ZIGMon drives the valves" : "switched off in ZIGMon"),
            new("Calling for heat", calling + " of " + d.Rooms.Count, calling > 0 ? Tones.Warn : Tones.Ok, calling > 0 ? "rooms below their target" : "every room warm"),
            new("Away", d.Away ? "Away" : "Home", d.Away ? Tones.Info : Tones.Muted, d.AwaySwitch ? "away switch on" : "the house is lived in"),
            new("Coldest", coldest is null ? "—" : TopicFormat.Temp(coldest.Temperature), Tones.Info, coldest?.Name ?? ""),
        };
        string summary = !d.Enabled ? "Heating is off" : calling > 0 ? TopicFormat.Count(calling, "room heating", "rooms heating") : "Every room at temperature";
        return new HeatingView(stats, rooms, summary);
    }
}

/// <summary>A TV app's chip: its initial on a tile coloured by its name (ZIGMon has no app icons to show).</summary>
public static class AppTile
{
    private static readonly string[] Colours = { Palette.Info, Palette.Ok, Palette.Batt, Palette.Load, Palette.Water, Palette.Rule, Palette.Crit, Palette.Warn };

    public static string Initial(string? name)
    {
        var s = (name ?? "").Trim();
        if (s.Length == 0) return "?";
        var e = System.Globalization.StringInfo.GetTextElementEnumerator(s);
        e.MoveNext();
        return e.GetTextElement().ToUpperInvariant();
    }

    public static string ColourOf(string? name)
    {
        uint h = 2166136261;
        foreach (char c in name ?? "") h = (h ^ c) * 16777619;
        return Colours[h % (uint)Colours.Length];
    }
}
