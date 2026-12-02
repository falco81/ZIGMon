using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

/// <summary>
/// (1.8.0, ZIGMon 5.68) A row of a window that is a device: the id ZIGMon gave for it (a sensor's id, a socket's "p...",
/// a device's opaque "z...") and its name - what a click opens the details of, and what the right-click menu acts on.
/// </summary>
public interface IDeviceRef
{
    string? DeviceRef { get; }
    string Name { get; }
}

/// <summary>A device named by its id where no row carries it (a node of the map).</summary>
public sealed record DeviceRefOf(string? DeviceRef, string Name) : IDeviceRef;

public static class DeviceRefs
{
    /// <summary>An id the app may ask about: the letters, digits and : _ . - of an id ZIGMon gave, at most 120.</summary>
    public static bool IsValid(string? id) =>
        id is { Length: > 0 and <= 120 } && id.All(c => c is >= 'a' and <= 'z' or >= 'A' and <= 'Z' or >= '0' and <= '9' or ':' or '_' or '.' or '-');

    /// <summary>A name ZIGMon takes (as its dashboard does): letters, digits, space, dot, dash, underscore - at most 60. Empty: its own back.</summary>
    public static bool IsName(string? name) =>
        name is not null && name.Trim().Length <= 60 && name.Trim().All(c => char.IsLetterOrDigit(c) || c is ' ' or '.' or '-' or '_');
}

public sealed record DetailReading(string Label, string Value);
public sealed record DetailEvent(DateTimeOffset At, string Text, string Level);
public sealed record DetailPoint(DateTimeOffset At, double Value);
public sealed record DetailTrend(string Label, string Unit, IReadOnlyList<DetailPoint> Points);

/// <summary>One device as ZIGMon tells it (POST topic-detail): names only, never an address.</summary>
public sealed record DeviceDetail(string Id, string Name, string? Room, string Source, string? Kind, string? Model, string? Vendor,
    string? Description, bool Online, DateTimeOffset? LastSeen, DateTimeOffset? FirstSeen, int? Battery, int? LinkQuality, string? Via,
    string Level, IReadOnlyList<string> Reasons, string? Headline, IReadOnlyList<DetailReading> Readings, IReadOnlyList<DetailEvent> Events,
    DetailTrend? Trend, bool CanRename);

public static partial class ProtocolParser
{
    public static DeviceDetail? ParseDetail(JsonElement r, string askedId)
    {
        if (r.ValueKind != JsonValueKind.Object) return null;
        var readings = new List<DetailReading>();
        foreach (var x in Rows(r, "readings", 24))
            if (x.ValueKind == JsonValueKind.Object && Str(x, "label", 40) is { Length: > 0 } l && Str(x, "value", 60) is { Length: > 0 } v)
                readings.Add(new DetailReading(l, v));
        var events = new List<DetailEvent>();
        foreach (var x in Rows(r, "events", 20))
            if (x.ValueKind == JsonValueKind.Object && Time(x, "at") is { } at && Str(x, "text", 160) is { Length: > 0 } t)
                events.Add(new DetailEvent(at, t, OneOf(x, "level", "info", "info", "warn", "crit", "error", "ok")));
        DetailTrend? trend = null;
        if (r.TryGetProperty("trend", out var tr) && tr.ValueKind == JsonValueKind.Object
            && tr.TryGetProperty("points", out var pts) && pts.ValueKind == JsonValueKind.Array)
        {
            var list = new List<DetailPoint>();
            foreach (var p in pts.EnumerateArray().Take(200))
                if (p.ValueKind == JsonValueKind.Array && p.GetArrayLength() == 2 && p[0].ValueKind == JsonValueKind.Number && p[1].ValueKind == JsonValueKind.Number
                    && p[0].TryGetInt64(out long ts) && ts > 978307200 && ts < 7258118400 && p[1].TryGetDouble(out double val) && double.IsFinite(val))
                    list.Add(new DetailPoint(DateTimeOffset.FromUnixTimeSeconds(ts), val));
            if (list.Count >= 2) trend = new DetailTrend(Str(tr, "label", 40), Str(tr, "unit", 12), list.OrderBy(x => x.At).ToList());
        }
        var reasons = new List<string>();
        if (r.TryGetProperty("reasons", out var rs) && rs.ValueKind == JsonValueKind.Array)
            foreach (var x in rs.EnumerateArray().Take(6))
                if (x.ValueKind == JsonValueKind.String && SafeText.Clean(x.GetString() ?? "", 120) is { Length: > 0 } w) reasons.Add(w);
        int? battery = Int(r, "battery") is { } b ? Math.Clamp(b, 0, 100) : null;
        int? lqi = Int(r, "linkquality") is { } q ? Math.Clamp(q, 0, 255) : null;
        return new DeviceDetail(askedId, Str(r, "name", NameMax) is { Length: > 0 } n ? n : "Device", Opt(r, "room", RoomMax),
            Str(r, "source", 20), Opt(r, "kind", 30), Opt(r, "model", 60), Opt(r, "vendor", 60), Opt(r, "description", 160),
            Bool(r, "online") == true, Time(r, "last_seen"), Time(r, "first_seen"), battery, lqi, Opt(r, "via", NameMax),
            OneOf(r, "level", "ok", "ok", "warn", "crit"), reasons, Opt(r, "headline", 80), readings, events, trend, Bool(r, "can_rename") == true);
    }
}

/// <summary>What the details window shows, in words.</summary>
public sealed record DetailFact(string Label, string Value, string Tone = "");
public sealed record DetailEventRow(string Text, string When, string Clock, string Tone);
public sealed record DetailView(string Name, string Sub, string StateWord, string Tone, string Glyph, IReadOnlyList<DetailFact> Facts,
    IReadOnlyList<DetailFact> Readings, IReadOnlyList<DetailEventRow> Events, string TrendTitle, string TrendRange, IReadOnlyList<DetailPoint> Trend,
    IReadOnlyList<string> Notes, bool CanRename)
{
    public string TrendUnit { get; init; } = "";
    /// <summary>The name ZIGMon would give back for an empty one is not known here: the field starts with the name shown.</summary>
    public bool HasTrend => Trend.Count >= 2;
}

public static class DetailViews
{
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    public static string SourceWord(string source) => source switch
    {
        "zigbee" => "Zigbee",
        "esp" => "ESP32 gateway",
        "plug" => "Socket",
        "shelly" => "Shelly",
        "tv" => "TV",
        "unifi" => "Network",
        "wifi" => "Wi-Fi",
        "" => "",
        _ => char.ToUpperInvariant(source[0]) + source[1..],
    };

    public static string Glyph(DeviceDetail d) => d.Source switch
    {
        "zigbee" => "",      // a network of nodes
        "plug" or "shelly" => "",
        "esp" => "",
        "tv" => "",
        _ => "",
    };

    public static DetailView Build(DeviceDetail d, DateTimeOffset now)
    {
        string tone = !d.Online ? Tones.Crit : d.Level == "crit" ? Tones.Crit : d.Level == "warn" ? Tones.Warn : Tones.Ok;
        string state = !d.Online ? "Offline" : d.Level == "crit" ? "Needs attention" : d.Level == "warn" ? "Check it" : "Fine";
        var sub = new List<string>();
        if (d.Room is { } room) sub.Add(room);
        if (SourceWord(d.Source) is { Length: > 0 } sw) sub.Add(sw);
        if (d.Kind is { } k && k != "EndDevice") sub.Add(k == "Router" ? "router" : k == "Coordinator" ? "coordinator" : k);
        var facts = new List<DetailFact>();
        facts.Add(new DetailFact("Last heard", d.LastSeen is { } ls ? TimeText.Ago(ls, now) : "never", d.Online ? "" : Tones.Crit));
        if (d.Battery is { } b) facts.Add(new DetailFact("Battery", b + " %", b <= 15 ? Tones.Crit : b <= 30 ? Tones.Warn : Tones.Ok));
        if (d.LinkQuality is { } q) facts.Add(new DetailFact("Link", q + " LQI", q < 40 ? Tones.Crit : q < 90 ? Tones.Warn : Tones.Ok));
        if (d.Via is { } via) facts.Add(new DetailFact("Through", via));
        string model = string.Join(" ", new[] { d.Vendor, d.Model }.Where(x => !string.IsNullOrEmpty(x)));
        if (model.Length > 0) facts.Add(new DetailFact("Model", model));
        if (d.FirstSeen is { } fs) facts.Add(new DetailFact("Known since", fs.ToLocalTime().ToString("d MMM yyyy", Inv)));
        var events = d.Events.OrderByDescending(e => e.At).Take(12)
            .Select(e => new DetailEventRow(e.Text, TimeText.Ago(e.At, now), e.At.ToLocalTime().ToString(now - e.At < TimeSpan.FromDays(1) ? "HH:mm" : "d MMM HH:mm", Inv),
                e.Level is "crit" or "error" ? Tones.Crit : e.Level == "warn" ? Tones.Warn : e.Level == "ok" ? Tones.Ok : Tones.Info))
            .ToList();
        string trendTitle = "", trendRange = "";
        var pts = d.Trend?.Points ?? Array.Empty<DetailPoint>();
        if (d.Trend is { } t && pts.Count >= 2)
        {
            trendTitle = (t.Label.Length > 0 ? t.Label : "Reading") + " · the last 24 hours";
            double lo = pts.Min(p => p.Value), hi = pts.Max(p => p.Value);
            string u = t.Unit.Length > 0 ? " " + t.Unit : "";
            trendRange = Fmt(lo) + " – " + Fmt(hi) + u;
        }
        var notes = d.Reasons.ToList();
        if (d.Description is { } desc && !notes.Contains(desc)) notes.Insert(0, desc);
        return new DetailView(d.Name, string.Join(" · ", sub), state, tone, Glyph(d), facts,
            d.Readings.Select(r => new DetailFact(r.Label, r.Value)).ToList(), events, trendTitle, trendRange, pts, notes, d.CanRename)
        { TrendUnit = d.Trend?.Unit ?? "" };
    }

    private static string Fmt(double v) => Math.Abs(v) >= 100 ? v.ToString("0", Inv) : v.ToString("0.#", Inv);
}

public sealed partial class ZigmonClient
{
    /// <summary>POST topic-detail {"id"} (needs controls.details): one device's details, or ZIGMon's refusal in its words.</summary>
    public async Task<(DeviceDetail? Detail, string Message)> DetailAsync(string id, CancellationToken cancellationToken)
    {
        if (!DeviceRefs.IsValid(id)) return (null, "That one has no details here.");
        byte[] got;
        try
        {
            got = await FetchAsync(Address.Endpoint("topic-detail"), RequestTimeout, "application/json", 256 * 1024, cancellationToken,
                System.Net.Http.HttpMethod.Post, JsonSerializer.SerializeToUtf8Bytes(new Dictionary<string, object> { ["id"] = id }),
                refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return (null, r.Words);
        }
        try
        {
            using var doc = JsonDocument.Parse(got);
            return ProtocolParser.ParseDetail(doc.RootElement, id) is { } d ? (d, "") : (null, "ZIGMon's answer could not be read.");
        }
        catch (JsonException)
        {
            return (null, "ZIGMon's answer could not be read.");
        }
    }

    /// <summary>POST topic-rename {"id", "name"} (needs controls.configure): the device's name in ZIGMon; "" gives it its own back.</summary>
    public async Task<(bool Ok, string Message, string? Name)> RenameAsync(string id, string name, CancellationToken cancellationToken)
    {
        name = (name ?? "").Trim();
        if (!DeviceRefs.IsValid(id)) return (false, "That one cannot be renamed from here.", null);
        if (!DeviceRefs.IsName(name)) return (false, "A name of at most 60 letters, digits, spaces, dots, dashes and underscores.", null);
        byte[] got;
        try
        {
            got = await FetchAsync(Address.Endpoint("topic-rename"), RequestTimeout, "application/json", MaxErrorBytes, cancellationToken,
                System.Net.Http.HttpMethod.Post, JsonSerializer.SerializeToUtf8Bytes(new Dictionary<string, object> { ["id"] = id, ["name"] = name }),
                refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return (false, r.Words, null);
        }
        string? now = null;
        string said = "Renamed.";
        try
        {
            using var doc = JsonDocument.Parse(got);
            if (doc.RootElement.ValueKind == JsonValueKind.Object)
            {
                now = ProtocolParser.Str(doc.RootElement, "name", 60) is { Length: > 0 } n ? n : null;
                if (ProtocolParser.Str(doc.RootElement, "said", 120) is { Length: > 0 } s) said = char.ToUpperInvariant(s[0]) + s[1..] + ".";
            }
        }
        catch (JsonException)
        {
        }
        return (true, said, now);
    }
}
