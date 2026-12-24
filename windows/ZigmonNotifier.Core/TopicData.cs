using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

// ---- (1.4.7) what GET topic&name=<topic> answers (ZIGMon 5.63: /api/notifier/topic/<name>) ----------------
// Every field is checked and cleaned; a row that makes no sense is left out; lists are bounded.

public sealed record SecurityAlert(string Id, DateTimeOffset? At, string Text, string Source, string Link);
public sealed record SecurityEvent(DateTimeOffset At, string Text, string Level, string Source);
public sealed record EvilTwin(DateTimeOffset At, string? Gateway, string Text);
/// <summary>(1.6.2, ZIGMon 5.66) An attack a Wi-Fi sniffer heard on one of the house's own devices or access points
/// (ZIGMon matched it against the UniFi controller): names only.</summary>
public sealed record WifiHit(DateTimeOffset At, string Kind, bool Ap, string Name, string? Ssid, string? Gateway, string Severity);
public sealed record SecurityData(
    string Level, IReadOnlyList<SecurityAlert> Alerts, IReadOnlyList<SecurityEvent> Events, IReadOnlyList<(int Crit, int Warn)> Hours,
    DateTimeOffset HoursEnd, int Suricata, int Sniffer, int Zigmon, string? SuricataState, IReadOnlyList<EvilTwin> EvilTwins,
    int Blocked, int? Blocked24h, bool Guarding, bool CanAck)
{
    /// <summary>(1.6.2) The attacks on your own devices and access points (newest first; empty from an older ZIGMon).</summary>
    public IReadOnlyList<WifiHit> Mine { get; init; } = Array.Empty<WifiHit>();
    /// <summary>(1.10.1, ZIGMon 5.87) The Bluetooth sniffers' security events of the last 24 hours; null from an older ZIGMon.</summary>
    public int? Ble { get; init; }
}

public sealed record OpeningSensor(string Name, string? Room, bool Open, DateTimeOffset? Since, string Kind, bool Online, int? Battery, bool HeatingLoss)
{
    /// <summary>(1.8.0, ZIGMon 5.68) Its opaque id ("z" and 12 hex), for its details; null from an older ZIGMon.</summary>
    public string? Ref { get; init; }
}
public sealed record OpeningEvent(DateTimeOffset At, string Name, string? Room, bool Open);
public sealed record OpeningsData(IReadOnlyList<OpeningSensor> Sensors, IReadOnlyList<OpeningEvent> Recent, bool HeatingLoss);

/// <summary>(1.10.0, ZIGMon 5.79) One smoke, gas or carbon monoxide detector: state is clear, smoke, gas, co or unknown;
/// what it detects (smoke, gas, co); its density now; when its last self-test began. A name and an opaque id - never an address.</summary>
public sealed record SmokeDetector(string Name, string? Room, string State, bool Testing, IReadOnlyList<string> Detects, double? Density,
    string DensityUnit, int? Battery, bool Online, DateTimeOffset? LastSeen, DateTimeOffset? TestedAt, int? Outages, bool Muted)
{
    public string? Ref { get; init; }
    public bool Alarm => State is "smoke" or "gas" or "co";
}
/// <summary>(1.10.0) An alarm beginning (On) or ending: kind is smoke, gas or co.</summary>
public sealed record SmokeEvent(DateTimeOffset At, string Name, string? Room, string Kind, bool On);
public sealed record SmokeData(IReadOnlyList<SmokeDetector> Detectors, IReadOnlyList<SmokeEvent> Recent, int Alarm, int Offline, int Untested);

public sealed record BatteryDevice(string Name, string? Room, int Pct, string Band, DateTimeOffset? LastSeen, bool Online, int? ForecastDays)
{
    /// <summary>Its maker and model, when ZIGMon knows them (the native windows).</summary>
    public string? Model { get; init; }
    /// <summary>(1.8.0, ZIGMon 5.68) Its opaque id ("z" and 12 hex), for its details; null from an older ZIGMon.</summary>
    public string? Ref { get; init; }
}
public sealed record BatteriesData(IReadOnlyList<BatteryDevice> Devices, double Warn, double Crit);

public sealed record ZigbeeDevice(string Name, string? Room, bool Online, string Role, int? Lqi, DateTimeOffset? LastSeen,
    DateTimeOffset? OfflineAt, string? Parent, int? Battery, string Level)
{
    /// <summary>(1.6.0, ZIGMon 5.65) Its opaque id ("z" and 12 hex) - the map keeps where it was put by it; null from an older ZIGMon.</summary>
    public string? Id { get; init; }
    /// <summary>The device it talks through (its parent, or for a router its best neighbour): its id, its role, the link's quality.</summary>
    public string? ParentId { get; init; }
    public string? ParentRole { get; init; }
    public int? LinkLqi { get; init; }
    /// <summary>"parent" or "neighbour" (two routers).</summary>
    public string? Link { get; init; }
}

/// <summary>(1.6.0, ZIGMon 5.65) One ESP32 gateway's health, for the Gateways window. A name and an opaque id - never an address.</summary>
public sealed record GatewayInfo(string Id, string Name, string? Room, string Level, string? Why, bool Online, string? Fw, string? Board,
    string? Net, int? Rssi, long? UptimeS, DateTimeOffset? LastOk, int? HeapKb, string? Radio, IReadOnlyList<string> Modules, int Reconnects)
{
    /// <summary>(1.7.0, ZIGMon 5.67) Another radio mode running, in words ("Thread RCP (OpenThread) 2.5.3.0"); null in ZIGMon radio.</summary>
    public string? RadioMode { get; init; }
    /// <summary>(1.9.0, ZIGMon 5.76) Its EFR32 radio's Zigbee monitor and Interference guard; null when it runs neither.</summary>
    public GatewayRadio? ZRadio { get; init; }
}
public sealed record GatewaysData(IReadOnlyList<GatewayInfo> Gateways, int OkN, int Total);
public sealed record ZigbeeData(IReadOnlyList<ZigbeeDevice> Devices, bool Broker, string? Bridge);

public sealed record PowerPlug(string Name, string? Room, string Kind, double? W, bool On, bool Online, double? TodayKwh)
{
    /// <summary>Its opaque id ("p" and 12 hex), for switching it; null from a ZIGMon without the native windows.</summary>
    public string? Id { get; init; }
    /// <summary>ZIGMon switches it at all (not "measure only").</summary>
    public bool Switchable { get; init; }
    /// <summary>This key may switch it (Switch from the app, and it is on the key's list).</summary>
    public bool CanSwitch { get; init; }
    /// <summary>Taken over by hand from the rules: by whom (a name) and until when.</summary>
    public string? HeldBy { get; init; }
    public DateTimeOffset? HeldUntil { get; init; }
}

/// <summary>The spot price now (when spot prices are on in ZIGMon): the price, its unit, until when.</summary>
public sealed record SpotNow(double Price, string Unit, DateTimeOffset? Until);
public sealed record PowerPoint(DateTimeOffset At, double W);
public sealed record PowerData(double? Total, double? Sockets, double? Lights, int SocketsOn, int LightsOn, double? KwhToday,
    IReadOnlyList<PowerPlug> Plugs, IReadOnlyList<PowerPoint> Hour, IReadOnlyList<PowerPoint> Day)
{
    /// <summary>Today's cost by ZIGMon's price per kWh, the price and the currency (none while no price is set).</summary>
    public double? CostToday { get; init; }
    public double? PricePerKwh { get; init; }
    public string? Currency { get; init; }
    public SpotNow? Spot { get; init; }
    /// <summary>The key may switch sockets at all (Switch from the app).</summary>
    public bool CanSwitch { get; init; }
}

public sealed record HeatRoom(string Name, double? Temperature, double? Target, string Mode, bool Calling, bool Window, bool Hold, string? Why);
public sealed record HeatingData(bool Enabled, bool Away, bool AwaySwitch, IReadOnlyList<HeatRoom> Rooms);

/// <summary>One answer of any topic: when ZIGMon made it, and the topic's own data (one of the records above).</summary>
public sealed record TopicSnapshot(string Topic, DateTimeOffset At, object Data);

public static partial class ProtocolParser
{
    public const int MaxTopicRows = 300;
    private const int TextMax = 240;

    private static TopicPermissions TopicPerms(JsonElement root)
    {
        if (!root.TryGetProperty("topics", out var o) || o.ValueKind != JsonValueKind.Object) return TopicPermissions.None;
        bool ack = Bool(o, "ack") == true;
        return new TopicPermissions(Bool(o, "view") == true || ack, ack) { Offered = true };
    }

    /// <summary>hello.topics, read on its own (the hello parser keeps to what it always read).</summary>
    public static TopicPermissions TopicPermissionsOf(JsonElement root) => TopicPerms(root);

    private static IEnumerable<JsonElement> Rows(JsonElement o, string name, int most = MaxTopicRows)
    {
        if (!o.TryGetProperty(name, out var a) || a.ValueKind != JsonValueKind.Array) yield break;
        int n = 0;
        foreach (var e in a.EnumerateArray())
        {
            if (n >= most) yield break;
            if (e.ValueKind != JsonValueKind.Object && e.ValueKind != JsonValueKind.Array) continue;
            n++;
            yield return e;
        }
    }

    private static double? TopicNum(JsonElement o, string name)
    {
        if (!o.TryGetProperty(name, out var v) || v.ValueKind != JsonValueKind.Number) return null;
        return v.TryGetDouble(out double d) && double.IsFinite(d) && Math.Abs(d) < 1e9 ? d : null;
    }

    private static string? Opt(JsonElement o, string name, int max) => Str(o, name, max) is { Length: > 0 } s ? s : null;

    private static string OneOf(JsonElement o, string name, string fallback, params string[] allowed)
    {
        string s = Str(o, name, 20);
        return allowed.Contains(s, StringComparer.Ordinal) ? s : fallback;
    }

    /// <summary>A dashboard fragment ("#alerts/1a2b3c4d"): letters, digits, '/', '_', '-' only; else "#alerts".</summary>
    public static string SafeLink(string? link)
    {
        if (link is null || link.Length is < 2 or > 81 || link[0] != '#') return "#alerts";
        return link[1..].All(c => char.IsAsciiLetterOrDigit(c) || c is '/' or '_' or '-') ? link : "#alerts";
    }

    public static TopicSnapshot Topic(string topic, JsonElement root)
    {
        if (!TopicNames.IsTopic(topic)) throw new ArgumentOutOfRangeException(nameof(topic));
        var at = Time(root, "at") ?? DateTimeOffset.UtcNow;
        object data = topic switch
        {
            TopicNames.Security => SecurityOf(root),
            TopicNames.Openings => OpeningsOf(root),
            TopicNames.Smoke => SmokeOf(root),             // (1.10.0)
            TopicNames.Batteries => BatteriesOf(root),
            TopicNames.Zigbee => ZigbeeOf(root),
            TopicNames.ZigbeeMap => ZigbeeOf(root),     // (1.6.0) the map draws the Zigbee network's answer
            TopicNames.Gateways => GatewaysOf(root),
            TopicNames.Energy => EnergyOf(root),             // (1.7.0)
            TopicNames.Power => PowerOf(root),
            TopicNames.Offline => OfflineOf(root),
            TopicNames.Alerts => AlertsOf(root),
            _ => HeatingOf(root),
        };
        return new TopicSnapshot(topic, at, data);
    }

    private static SecurityData SecurityOf(JsonElement r)
    {
        var alerts = new List<SecurityAlert>();
        foreach (var a in Rows(r, "alerts", 60))
        {
            if (a.ValueKind != JsonValueKind.Object) continue;
            string id = Str(a, "id", 32, clean: false);
            if (id.Length is < 4 or > 32 || !id.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f')) continue;
            alerts.Add(new SecurityAlert(id, Time(a, "at"), Str(a, "text", TextMax), OneOf(a, "source", "zigmon", "suricata", "sniffer", "ble", "zigmon"),
                SafeLink(Str(a, "link", 81, clean: false))));
        }
        var events = new List<SecurityEvent>();
        foreach (var e in Rows(r, "events", 100))
        {
            if (e.ValueKind != JsonValueKind.Object || Time(e, "at") is not { } at) continue;
            events.Add(new SecurityEvent(at, Str(e, "text", TextMax), OneOf(e, "level", "warn", "crit", "warn"),
                OneOf(e, "source", "zigmon", "suricata", "sniffer", "ble", "zigmon")));
        }
        var hours = new List<(int, int)>();
        if (r.TryGetProperty("hours", out var hs) && hs.ValueKind == JsonValueKind.Array)
            foreach (var h in hs.EnumerateArray())
            {
                if (hours.Count >= 24) break;
                int c = 0, w = 0;
                if (h.ValueKind == JsonValueKind.Array && h.GetArrayLength() == 2)
                {
                    c = h[0].ValueKind == JsonValueKind.Number && h[0].TryGetInt32(out int x) ? Math.Clamp(x, 0, 100000) : 0;
                    w = h[1].ValueKind == JsonValueKind.Number && h[1].TryGetInt32(out int y) ? Math.Clamp(y, 0, 100000) : 0;
                }
                hours.Add((c, w));
            }
        while (hours.Count < 24) hours.Insert(0, (0, 0));
        int sur = 0, sni = 0, zig = 0;
        int? ble = null;
        if (r.TryGetProperty("sources", out var so) && so.ValueKind == JsonValueKind.Object)
        {
            sur = Math.Max(0, Int(so, "suricata") ?? 0);
            sni = Math.Max(0, Int(so, "sniffer") ?? 0);
            ble = Int(so, "ble") is { } b ? Math.Max(0, b) : null;     // (1.10.1, ZIGMon 5.87)
            zig = Math.Max(0, Int(so, "zigmon") ?? 0);
        }
        string? surState = r.TryGetProperty("suricata", out var su) && su.ValueKind == JsonValueKind.Object ? Opt(su, "state", 20) : null;
        var twins = new List<EvilTwin>();
        foreach (var t in Rows(r, "evil_twin", 10))
            if (t.ValueKind == JsonValueKind.Object && Time(t, "at") is { } tat)
                twins.Add(new EvilTwin(tat, Opt(t, "gateway", 60), Str(t, "text", TextMax)));
        var mine = new List<WifiHit>();
        foreach (var m in Rows(r, "mine", 20))
        {
            if (m.ValueKind != JsonValueKind.Object || Time(m, "at") is not { } mat) continue;
            string name = Str(m, "name", 40);
            string kind = Str(m, "kind", 24, clean: false);
            if (name.Length == 0 || !kind.All(c => c is >= 'a' and <= 'z' or '_')) continue;
            mine.Add(new WifiHit(mat, kind, OneOf(m, "what", "device", "device", "ap") == "ap", name, Opt(m, "ssid", 32), Opt(m, "gateway", 60),
                OneOf(m, "severity", "high", "low", "medium", "high")));
        }
        return new SecurityData(OneOf(r, "level", "ok", "ok", "warn", "crit"), alerts, events, hours,
            Time(r, "hours_end") ?? DateTimeOffset.UtcNow, sur, sni, zig, surState, twins, Math.Max(0, Int(r, "blocked") ?? 0),
            Int(r, "blocked_24h"), Bool(r, "guarding") == true, Bool(r, "can_ack") == true) { Mine = mine, Ble = ble };
    }

    private static OpeningsData OpeningsOf(JsonElement r)
    {
        var list = new List<OpeningSensor>();
        foreach (var s in Rows(r, "sensors"))
        {
            if (s.ValueKind != JsonValueKind.Object || Bool(s, "open") is not { } open) continue;
            list.Add(new OpeningSensor(Str(s, "name", NameMax) is { Length: > 0 } n ? n : "Sensor", Opt(s, "room", RoomMax), open, Time(s, "since"),
                OneOf(s, "kind", "contact", "window", "door", "contact"), Bool(s, "online") != false, BatteryOf(s), Bool(s, "heating_loss") == true)
            { Ref = MapId(s, "ref", 'z') });
        }
        var recent = new List<OpeningEvent>();
        foreach (var e in Rows(r, "recent", 60))
            if (e.ValueKind == JsonValueKind.Object && Time(e, "at") is { } at && Bool(e, "open") is { } o)
                recent.Add(new OpeningEvent(at, Str(e, "name", NameMax), Opt(e, "room", RoomMax), o));
        return new OpeningsData(list, recent, Bool(r, "heating_loss") == true);
    }

    private static SmokeData SmokeOf(JsonElement r)
    {
        var list = new List<SmokeDetector>();
        foreach (var s in Rows(r, "detectors"))
        {
            if (s.ValueKind != JsonValueKind.Object) continue;
            var det = new List<string>();
            if (s.TryGetProperty("detects", out var dd) && dd.ValueKind == JsonValueKind.Array)
                foreach (var x in dd.EnumerateArray())
                    if (x.ValueKind == JsonValueKind.String && x.GetString() is "smoke" or "gas" or "co" && det.Count < 3 && !det.Contains(x.GetString()!))
                        det.Add(x.GetString()!);
            list.Add(new SmokeDetector(Str(s, "name", NameMax) is { Length: > 0 } n ? n : "Detector", Opt(s, "room", RoomMax),
                OneOf(s, "state", "unknown", "clear", "smoke", "gas", "co", "unknown"), Bool(s, "testing") == true, det,
                TopicNum(s, "density") is { } dn ? Math.Clamp(dn, 0, 100000) : null,
                OneOf(s, "density_unit", "", "dB/m", "%LEL"), BatteryOf(s), Bool(s, "online") != false, Time(s, "last_seen"),
                Time(s, "tested_at"), Int(s, "outages") is { } o ? Math.Clamp(o, 0, 1000000) : null, Bool(s, "muted") == true)
            { Ref = MapId(s, "ref", 'z') });
        }
        var recent = new List<SmokeEvent>();
        foreach (var e in Rows(r, "recent", 60))
            if (e.ValueKind == JsonValueKind.Object && Time(e, "at") is { } at && Bool(e, "on") is { } on)
                recent.Add(new SmokeEvent(at, Str(e, "name", NameMax), Opt(e, "room", RoomMax), OneOf(e, "kind", "smoke", "smoke", "gas", "co"), on));
        return new SmokeData(list, recent, Math.Max(0, Int(r, "alarm") ?? list.Count(x => x.Alarm)),
            Math.Max(0, Int(r, "offline") ?? list.Count(x => !x.Online)), Math.Max(0, Int(r, "untested") ?? 0));
    }

    private static int? BatteryOf(JsonElement o) => Int(o, "battery") is { } b ? Math.Clamp(b, 0, 100) : null;

    private static BatteriesData BatteriesOf(JsonElement r)
    {
        var list = new List<BatteryDevice>();
        foreach (var d in Rows(r, "devices"))
        {
            if (d.ValueKind != JsonValueKind.Object || Int(d, "pct") is not { } pct) continue;
            int? fc = Int(d, "forecast_days") is { } f && f >= 0 && f < 100000 ? f : null;
            list.Add(new BatteryDevice(Str(d, "name", NameMax) is { Length: > 0 } n ? n : "Device", Opt(d, "room", RoomMax), Math.Clamp(pct, 0, 100),
                OneOf(d, "band", "ok", "ok", "warn", "crit"), Time(d, "last_seen"), Bool(d, "online") != false, fc) { Model = Opt(d, "model", 60), Ref = MapId(d, "ref", 'z') });
        }
        return new BatteriesData(list, Math.Clamp(TopicNum(r, "warn") ?? 30, 0, 100), Math.Clamp(TopicNum(r, "crit") ?? 15, 0, 100));
    }

    private static ZigbeeData ZigbeeOf(JsonElement r)
    {
        var list = new List<ZigbeeDevice>();
        foreach (var d in Rows(r, "devices"))
        {
            if (d.ValueKind != JsonValueKind.Object) continue;
            int? lqi = Int(d, "lqi") is { } l ? Math.Clamp(l, 0, 255) : null;
            string? id = MapId(d, "id", 'z'), pid = MapId(d, "parent_id", 'z');
            list.Add(new ZigbeeDevice(Str(d, "name", NameMax) is { Length: > 0 } n ? n : "Device", Opt(d, "room", RoomMax), Bool(d, "online") == true,
                OneOf(d, "role", "end", "end", "router", "coordinator"), lqi, Time(d, "last_seen"), Time(d, "offline_at"), Opt(d, "parent", NameMax),
                BatteryOf(d), OneOf(d, "level", "ok", "ok", "warn", "crit"))
            {
                Id = id,
                ParentId = pid is not null && pid != id ? pid : null,
                ParentRole = pid is null ? null : OneOf(d, "parent_role", "end", "end", "router", "coordinator"),
                LinkLqi = pid is not null && Int(d, "link_lqi") is { } ll ? Math.Clamp(ll, 0, 255) : null,
                Link = pid is null ? null : OneOf(d, "link", "parent", "parent", "neighbour"),
            });
        }
        bool broker = false;
        string? bridge = null;
        if (r.TryGetProperty("gateway", out var g) && g.ValueKind == JsonValueKind.Object)
        {
            broker = Bool(g, "broker") == true;
            bridge = Opt(g, "bridge", 20);
        }
        return new ZigbeeData(list, broker, bridge);
    }

    /// <summary>(1.6.0) An opaque id: the letter and 12 lowercase hex, else null.</summary>
    internal static string? MapId(JsonElement d, string name, char letter)
    {
        string? s = d.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() : null;
        return s is { Length: 13 } && s[0] == letter && s[1..].All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f') ? s : null;
    }

    private static GatewaysData GatewaysOf(JsonElement r)
    {
        var list = new List<GatewayInfo>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var g in Rows(r, "gateways"))
        {
            if (g.ValueKind != JsonValueKind.Object || MapId(g, "id", 'g') is not { } id || !seen.Add(id)) continue;
            var mods = new List<string>();
            if (g.TryGetProperty("modules", out var ms) && ms.ValueKind == JsonValueKind.Array)
                foreach (var m in ms.EnumerateArray())
                    if (mods.Count < 24 && m.ValueKind == JsonValueKind.String && SafeText.Clean(m.GetString(), 40) is { Length: > 0 } mm) mods.Add(mm);
            long? up = g.TryGetProperty("uptime_s", out var u) && u.ValueKind == JsonValueKind.Number && u.TryGetInt64(out long ul) && ul >= 0 && ul < 100L * 365 * 86400 ? ul : null;
            list.Add(new GatewayInfo(id, Str(g, "name", NameMax) is { Length: > 0 } n ? n : "Gateway", Opt(g, "room", RoomMax),
                OneOf(g, "level", "warn", "ok", "warn", "crit"), Opt(g, "why", 60), Bool(g, "online") == true, Opt(g, "fw", 20), Opt(g, "board", 30),
                OneOf(g, "net", "", "", "eth", "wifi") is { Length: > 0 } net ? net : null,
                Int(g, "rssi") is { } rs && rs is > -127 and < 20 ? rs : null, up, Time(g, "last_ok"),
                Int(g, "heap_kb") is { } hk && hk is >= 0 and < 1_000_000 ? hk : null, Opt(g, "radio", 24), mods,
                Int(g, "reconnects_1h") is { } rc ? Math.Clamp(rc, 0, 10_000) : 0) { RadioMode = Opt(g, "radio_mode", 60), ZRadio = g.TryGetProperty("zradio", out var zr) ? RadioOf(zr) : null });
            if (list.Count >= 300) break;
        }
        int total = Int(r, "total") is { } t && t >= list.Count && t < 10_000 ? t : list.Count;
        return new GatewaysData(list, Math.Clamp(Int(r, "ok_n") ?? list.Count(x => x.Level == "ok"), 0, total), total);
    }

    private static IReadOnlyList<PowerPoint> Points(JsonElement r, string name, int most)
    {
        var pts = new List<PowerPoint>();
        foreach (var p in Rows(r, name, most))
        {
            if (p.ValueKind != JsonValueKind.Array || p.GetArrayLength() != 2) continue;
            if (p[0].ValueKind != JsonValueKind.Number || p[1].ValueKind != JsonValueKind.Number) continue;
            if (!p[0].TryGetDouble(out double t) || !p[1].TryGetDouble(out double w) || !double.IsFinite(w)) continue;
            if (t < 978307200 || t > 7258118400 || w < -1e7 || w > 1e7) continue;
            pts.Add(new PowerPoint(DateTimeOffset.FromUnixTimeSeconds((long)t), w));
        }
        return pts.OrderBy(p => p.At).ToList();
    }

    private static PowerData PowerOf(JsonElement r)
    {
        var plugs = new List<PowerPlug>();
        foreach (var p in Rows(r, "plugs"))
            if (p.ValueKind == JsonValueKind.Object)
            {
                string pid = Str(p, "id", 13, clean: false);
                string? id = PlugIds.IsValid(pid) ? pid : null;
                bool isHeld = p.TryGetProperty("held", out var held) && held.ValueKind == JsonValueKind.Object;
                plugs.Add(new PowerPlug(Str(p, "name", NameMax) is { Length: > 0 } n ? n : "Socket", Opt(p, "room", RoomMax),
                    OneOf(p, "kind", "socket", "socket", "light"), TopicNum(p, "w"), Bool(p, "on") == true, Bool(p, "online") != false, TopicNum(p, "today_kwh"))
                {
                    Id = id, Switchable = id is not null && Bool(p, "switchable") == true, CanSwitch = id is not null && Bool(p, "can_switch") == true,
                    HeldBy = isHeld ? Opt(held, "by", 60) ?? "a hand" : null, HeldUntil = isHeld ? Time(held, "until") : null,
                });
            }
        SpotNow? spot = null;
        if (r.TryGetProperty("spot", out var sp) && sp.ValueKind == JsonValueKind.Object && TopicNum(sp, "price") is { } price)
            spot = new SpotNow(price, Opt(sp, "unit", 12) ?? "", Time(sp, "until"));
        return new PowerData(TopicNum(r, "total"), TopicNum(r, "sockets"), TopicNum(r, "lights"), Math.Max(0, Int(r, "sockets_on") ?? 0),
            Math.Max(0, Int(r, "lights_on") ?? 0), TopicNum(r, "kwh_today"), plugs, Points(r, "hour", 120), Points(r, "day", 200))
        {
            CostToday = TopicNum(r, "cost_today") is { } c && c >= 0 ? c : null,
            PricePerKwh = TopicNum(r, "price_per_kwh") is { } pk && pk > 0 ? pk : null,
            Currency = Opt(r, "currency", 8), Spot = spot, CanSwitch = Bool(r, "can_switch") == true,
        };
    }

    private static HeatingData HeatingOf(JsonElement r)
    {
        var rooms = new List<HeatRoom>();
        foreach (var x in Rows(r, "rooms"))
            if (x.ValueKind == JsonValueKind.Object)
                rooms.Add(new HeatRoom(Str(x, "name", RoomMax) is { Length: > 0 } n ? n : "Room", TopicNum(x, "temperature"), TopicNum(x, "target"),
                    SafeText.Identifier(Str(x, "mode", 12), 12) is { Length: > 0 } m ? m : "plan", Bool(x, "calling") == true,
                    Bool(x, "window") == true, Bool(x, "hold") == true, Opt(x, "why", 80)));
        return new HeatingData(Bool(r, "enabled") == true, Bool(r, "away") == true, Bool(r, "away_switch") == true, rooms);
    }
}

public sealed partial class ZigmonClient
{
    /// <summary>GET topic&amp;name=… (needs topics.view): one topic window's overview.</summary>
    public async Task<TopicSnapshot> GetTopicAsync(string topic, CancellationToken cancellationToken)
    {
        if (!TopicNames.IsTopic(topic)) throw new ArgumentOutOfRangeException(nameof(topic));
        using var doc = await GetAsync(Address.Endpoint("topic", "name=" + TopicNames.FetchName(topic)), RequestTimeout, cancellationToken).ConfigureAwait(false);
        return ProtocolParser.Topic(topic, doc.RootElement);
    }

    /// <summary>The hello's topic permissions (ZIGMon 5.63), asked on their own.</summary>
    public async Task<TopicPermissions> TopicPermissionsAsync(CancellationToken cancellationToken)
    {
        using var doc = await GetAsync(Address.Endpoint("hello"), RequestTimeout, cancellationToken).ConfigureAwait(false);
        return ProtocolParser.TopicPermissionsOf(doc.RootElement);
    }

    /// <summary>POST topic-ack {"id"} (needs topics.ack): one standing alert seen. ZIGMon's refusal comes back in its words.</summary>
    public async Task<(bool Ok, string Message)> AckAlertAsync(string id, CancellationToken cancellationToken)
    {
        if (id is not { Length: >= 4 and <= 32 } || !id.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f'))
            return (false, "That alert cannot be acknowledged.");
        byte[] body = JsonSerializer.SerializeToUtf8Bytes(new Dictionary<string, string> { ["id"] = id });
        byte[] got;
        try
        {
            got = await FetchAsync(Address.Endpoint("topic-ack"), RequestTimeout, "application/json", MaxErrorBytes, cancellationToken,
                System.Net.Http.HttpMethod.Post, body, refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return (false, r.Words);
        }
        return (true, "Acknowledged.");
    }
}
