using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core;

// (1.4.7) The house at a glance in the tray menu (ZIGMon 5.63, hello.overview - only for a key granted
// "Overview in the tray"), and a standing alert as a card with a Show button (wait events of kind "alert").

/// <summary>A device in the overview: its name, and its battery (%) or when it was last heard.</summary>
public sealed record OverviewDevice(string Name, int? Pct, DateTimeOffset? At);

/// <summary>A standing alert in the overview: its words, level (crit / warn / info), age and where it is on the dashboard.</summary>
public sealed record OverviewAlert(string Text, string Level, DateTimeOffset? At, string Link);

/// <summary>The power the metered sockets and lights draw now, with the last hour minute by minute.</summary>
public sealed record OverviewPower(double Watts, int On, int Metered, IReadOnlyList<(DateTimeOffset At, double Watts)> History);

/// <summary>hello.overview as ZIGMon sends it; null in <see cref="HelloInfo.Overview"/> when not granted (or an older ZIGMon).</summary>
public sealed record TrayOverview(
    DateTimeOffset At,
    OverviewPower? Power,
    int LowCount, int BatteryLine, IReadOnlyList<OverviewDevice> LowBatteries,
    int OfflineCount, IReadOnlyList<OverviewDevice> Offline,
    int AlertCount, IReadOnlyList<OverviewAlert> Alerts)
{
    /// <summary>(1.9.0, ZIGMon 5.76) The ESP32 gateways' EFR32 radios (their Zigbee monitor and Interference guard), at most 3.</summary>
    public IReadOnlyList<GatewayRadio> Radio { get; init; } = Array.Empty<GatewayRadio>();
}

/// <summary>A standing alert pushed to this app (wait event of kind "alert").</summary>
public sealed record AlertInfo(string Id, string Level, string Kind, string Title, string Text, string Link)
{
    /// <summary>(1.6.2, ZIGMon 5.66) Aimed at one of the house's own devices or access points (a Wi-Fi sniffer's alert
    /// ZIGMon matched against the UniFi controller): its own kind of alert here, with its own card and sound.</summary>
    public bool Mine { get; init; }
}

public static partial class ProtocolParser
{
    public const int OverviewMost = 5;
    public const int OverviewHistoryMost = 120;

    /// <summary>hello.overview: absent or not an object - null (the section is not shown). Every field checked and bounded.</summary>
    internal static TrayOverview? Overview(JsonElement root)
    {
        if (!root.TryGetProperty("overview", out var o) || o.ValueKind != JsonValueKind.Object) return null;
        OverviewPower? power = null;
        if (o.TryGetProperty("power", out var p) && p.ValueKind == JsonValueKind.Object && Num(p, "w") is { } w && w >= 0 && w < 1e7)
        {
            var hist = new List<(DateTimeOffset, double)>();
            if (p.TryGetProperty("history", out var h) && h.ValueKind == JsonValueKind.Array)
                foreach (var pt in h.EnumerateArray())
                {
                    if (hist.Count >= OverviewHistoryMost) break;
                    if (pt.ValueKind != JsonValueKind.Array || pt.GetArrayLength() != 2) continue;
                    var t = pt[0]; var v = pt[1];
                    if (t.ValueKind != JsonValueKind.Number || v.ValueKind != JsonValueKind.Number) continue;
                    if (!t.TryGetDouble(out double ts) || !v.TryGetDouble(out double watts)) continue;
                    if (ts < 978307200 || ts > 7258118400 || !double.IsFinite(watts) || watts < 0 || watts >= 1e7) continue;
                    hist.Add((DateTimeOffset.FromUnixTimeSeconds((long)ts), watts));
                }
            hist.Sort((a, b) => a.Item1.CompareTo(b.Item1));
            power = new OverviewPower(w, Math.Clamp(Int(p, "on") ?? 0, 0, 100000), Math.Clamp(Int(p, "metered") ?? 0, 0, 100000), hist);
        }
        int lowCount = 0, line = 30, offCount = 0, alertCount = 0;
        var low = new List<OverviewDevice>();
        if (o.TryGetProperty("batteries", out var b) && b.ValueKind == JsonValueKind.Object)
        {
            lowCount = Math.Clamp(Int(b, "count") ?? 0, 0, 100000);
            line = Math.Clamp(Int(b, "below") ?? 30, 0, 100);
            foreach (var x in Items(b, "devices"))
            {
                string name = Str(x, "name", NameMax);
                int? pct = Int(x, "pct");
                if (name.Length == 0 || pct is not (>= 0 and <= 100)) continue;
                low.Add(new OverviewDevice(name, pct, null));
            }
            lowCount = Math.Max(lowCount, low.Count);
        }
        var off = new List<OverviewDevice>();
        if (o.TryGetProperty("offline", out var f) && f.ValueKind == JsonValueKind.Object)
        {
            offCount = Math.Clamp(Int(f, "count") ?? 0, 0, 100000);
            foreach (var x in Items(f, "devices"))
            {
                string name = Str(x, "name", NameMax);
                if (name.Length > 0) off.Add(new OverviewDevice(name, null, Time(x, "at")));
            }
            offCount = Math.Max(offCount, off.Count);
        }
        var alerts = new List<OverviewAlert>();
        if (o.TryGetProperty("alerts", out var a) && a.ValueKind == JsonValueKind.Object)
        {
            alertCount = Math.Clamp(Int(a, "count") ?? 0, 0, 100000);
            foreach (var x in Items(a, "items"))
            {
                string text = Str(x, "text", 160);
                if (text.Length == 0) continue;
                alerts.Add(new OverviewAlert(text, Level(Str(x, "level", 8)), Time(x, "at"), AlertLinks.Clean(Str(x, "link", 200, clean: false))));
            }
            alertCount = Math.Max(alertCount, alerts.Count);
        }
        return new TrayOverview(Time(o, "at") ?? DateTimeOffset.UtcNow, power, lowCount, line, low, offCount, off, alertCount, alerts)
        { Radio = RadiosOf(o) };
    }

    /// <summary>A wait event's "alert" object; null when it is not whole (the event is then dropped).</summary>
    internal static AlertInfo? Alert(JsonElement e)
    {
        if (!e.TryGetProperty("alert", out var a) || a.ValueKind != JsonValueKind.Object) return null;
        string text = Str(a, "text", 200);
        if (text.Length == 0) return null;
        string kind = SafeText.Identifier(Str(a, "kind", 24, clean: false), 24);
        string title = Str(a, "title", 60);
        return new AlertInfo(SafeText.Identifier(Str(a, "id", 32, clean: false), 32), Level(Str(a, "level", 8)),
            kind.Length > 0 ? kind : "alert", title.Length > 0 ? title : "Security alert", text,
            AlertLinks.Clean(Str(a, "link", 200, clean: false)))
        { Mine = a.TryGetProperty("mine", out var m) && m.ValueKind == JsonValueKind.True };
    }

    private static string Level(string s) => s.ToLowerInvariant() switch { "crit" => "crit", "warn" => "warn", "info" => "info", _ => "crit" };

    private static IEnumerable<JsonElement> Items(JsonElement o, string name)
    {
        if (!o.TryGetProperty(name, out var arr) || arr.ValueKind != JsonValueKind.Array) yield break;
        int n = 0;
        foreach (var x in arr.EnumerateArray())
        {
            if (n >= OverviewMost) yield break;
            if (x.ValueKind != JsonValueKind.Object) continue;
            n++;
            yield return x;
        }
    }

    private static double? Num(JsonElement o, string name)
    {
        if (!o.TryGetProperty(name, out var v) || v.ValueKind != JsonValueKind.Number) return null;
        return v.TryGetDouble(out double d) && double.IsFinite(d) ? d : null;
    }
}

/// <summary>
/// Where a link from ZIGMon may take the browser: only a place on the configured dashboard. ZIGMon sends a
/// fragment ("#alerts/ab12") or a path ("/..."); anything else - a whole address, "//host", a scheme, "..",
/// a backslash - is refused, so a payload can never send the browser anywhere else.
/// </summary>
public static class AlertLinks
{
    public const int Most = 200;
    private static readonly Regex Safe = new(@"^[#/][A-Za-z0-9/_\-.=&%#]*$", RegexOptions.CultureInvariant);

    /// <summary>The link as sent when it is safe, else "" (the dashboard itself).</summary>
    public static string Clean(string? link)
    {
        string s = link ?? "";
        if (s.Length == 0 || s.Length > Most || !Safe.IsMatch(s)) return "";
        if (s.Contains("..", StringComparison.Ordinal) || s.Contains("//", StringComparison.Ordinal)) return "";
        return s;
    }

    /// <summary>The address to open: the configured dashboard with the link put on it - never anything but that dashboard.</summary>
    public static Uri? Resolve(ServerAddress? server, string? link)
    {
        if (server is null) return null;
        string s = Clean(link);
        string full = s.Length == 0 ? server.Base + "/"
            : s[0] == '#' ? server.Base + "/" + s
            : server.Base + s;
        if (!Uri.TryCreate(full, UriKind.Absolute, out var uri)) return null;
        // the same scheme, host and port as the dashboard, whatever the link said
        var home = server.DashboardUri;
        if (uri.Scheme != home.Scheme || !string.Equals(uri.Host, home.Host, StringComparison.OrdinalIgnoreCase) || uri.Port != home.Port)
            return null;
        if (!uri.AbsolutePath.StartsWith(home.AbsolutePath, StringComparison.Ordinal)) return null;
        return uri;
    }
}

/// <summary>The tone of a row: its dot's colour.</summary>
public enum OverviewTone { None, Ok, Info, Warn, Crit, Batt }

/// <summary>One clickable line of the tray's overview: its words, a note at its right end, its colour and where it leads.</summary>
public sealed record OverviewLine(string Text, string Note, OverviewTone Tone, string Link)
{
    /// <summary>The window of the app a click opens (never the browser), and what in it to show first (an alert's id).</summary>
    public string Topic { get; init; } = "";
    public string? Focus { get; init; }
}

/// <summary>A group of the overview: its heading, the count or figure on its right, its lines, and what it says when empty.</summary>
public sealed record OverviewGroup(string Id, string Title, string Figure, OverviewTone Tone, string Link,
    IReadOnlyList<OverviewLine> Lines, string Empty, int More)
{
    /// <summary>The window of the app the row opens: House power, Batteries, Offline devices, Alerts.</summary>
    public string Topic => Id switch
    {
        "power" => TopicNames.Power,
        "batteries" => TopicNames.Batteries,
        "offline" => TopicNames.Offline,
        "radio" => TopicNames.Gateways,   // (1.9.0) the gateways' radios: their cards say it all
        _ => TopicNames.Alerts,
    };
}

/// <summary>What the tray's overview section shows; <see cref="Visible"/> false: no section at all (no empty box).</summary>
public sealed record OverviewView(bool Visible, IReadOnlyList<OverviewGroup> Groups, IReadOnlyList<double> Spark, string Updated)
{
    public static readonly OverviewView Hidden = new(false, Array.Empty<OverviewGroup>(), Array.Empty<double>(), "");
}

/// <summary>
/// (1.4.7) The tray's overview, worked out from hello.overview: the power now (with a sparkline of the last hour),
/// the low batteries, the devices offline and the standing alerts - at most five each, each line leading to its page.
/// Pure, so the menu draws it at once from what the app holds; the menu never waits for the network.
/// </summary>
public static class TrayOverviewModel
{
    public const int Most = 5;
    public const string PowerLink = "#plugs", DevicesLink = "#devices", AlertsLink = "#overview";
    public const int SparkPoints = 30;

    public static OverviewView View(TrayOverview? o, bool connected, DateTimeOffset now)
    {
        if (o is null || !connected) return OverviewView.Hidden;
        var groups = new List<OverviewGroup>();
        if (o.Power is { } p)
            groups.Add(new OverviewGroup("power", "Power now", Watts(p.Watts), OverviewTone.Info, PowerLink,
                Array.Empty<OverviewLine>(), p.Metered > 0 ? OnText(p.On, p.Metered) : "", 0));

        var bl = o.LowBatteries.Take(Most).Select(d => new OverviewLine(d.Name, (d.Pct ?? 0).ToString(CultureInfo.InvariantCulture) + " %",
            d.Pct <= 15 ? OverviewTone.Crit : OverviewTone.Warn, DevicesLink) { Topic = TopicNames.Batteries }).ToList();
        groups.Add(new OverviewGroup("batteries", "Low batteries", o.LowCount.ToString(CultureInfo.InvariantCulture),
            o.LowCount > 0 ? OverviewTone.Warn : OverviewTone.Ok, DevicesLink, bl,
            "All above " + o.BatteryLine.ToString(CultureInfo.InvariantCulture) + " %", Math.Max(0, o.LowCount - bl.Count)));

        var ol = o.Offline.Take(Most).Select(d => new OverviewLine(d.Name, d.At is { } at ? "seen " + TimeText.Ago(at, now, CultureInfo.InvariantCulture) : "never heard",
            OverviewTone.Crit, DevicesLink) { Topic = TopicNames.Offline }).ToList();
        groups.Add(new OverviewGroup("offline", "Offline", o.OfflineCount.ToString(CultureInfo.InvariantCulture),
            o.OfflineCount > 0 ? OverviewTone.Crit : OverviewTone.Ok, DevicesLink, ol, "All online", Math.Max(0, o.OfflineCount - ol.Count)));

        var al = o.Alerts.Take(Most).Select(a => new OverviewLine(a.Text, a.At is { } at ? TimeText.Ago(at, now, CultureInfo.InvariantCulture) : "",
            ToneOf(a.Level), a.Link.Length > 0 ? a.Link : AlertsLink) { Topic = TopicNames.Alerts, Focus = NativeViews.AlertIdOf(a.Link) }).ToList();
        groups.Add(new OverviewGroup("alerts", "Alerts", o.AlertCount.ToString(CultureInfo.InvariantCulture),
            o.AlertCount > 0 ? Worst(o.Alerts) : OverviewTone.Ok, AlertsLink, al, "None standing", Math.Max(0, o.AlertCount - al.Count)));
        if (RadioViews.Group(o.Radio) is { } radio) groups.Add(radio);   // (1.9.0) only when a gateway runs its Zigbee monitor or guard

        return new OverviewView(true, groups, Spark(o.Power, now), "Updated " + TimeText.Ago(o.At, now, CultureInfo.InvariantCulture));
    }

    /// <summary>"0 W", "845 W", "1.25 kW", "12.4 kW".</summary>
    public static string Watts(double w)
    {
        if (!double.IsFinite(w) || w < 0) w = 0;
        if (w < 1000) return Math.Round(w).ToString("0", CultureInfo.InvariantCulture) + " W";
        double kw = w / 1000;
        return (kw < 10 ? kw.ToString("0.00", CultureInfo.InvariantCulture) : kw.ToString("0.0", CultureInfo.InvariantCulture)) + " kW";
    }

    private static string OnText(int on, int metered) =>
        on.ToString(CultureInfo.InvariantCulture) + " of " + metered.ToString(CultureInfo.InvariantCulture) + " on";

    public static OverviewTone ToneOf(string level) => level switch
    {
        "warn" => OverviewTone.Warn,
        "info" => OverviewTone.Info,
        _ => OverviewTone.Crit,
    };

    private static OverviewTone Worst(IEnumerable<OverviewAlert> alerts)
    {
        var t = OverviewTone.Info;
        foreach (var a in alerts)
        {
            var x = ToneOf(a.Level);
            if (x == OverviewTone.Crit) return x;
            if (x == OverviewTone.Warn) t = x;
        }
        return t;
    }

    /// <summary>
    /// The last hour as up to <see cref="SparkPoints"/> heights from 0 to 1 (the highest minute is 1), oldest first;
    /// fewer than two readings in the hour: none (no line is drawn).
    /// </summary>
    public static IReadOnlyList<double> Spark(OverviewPower? p, DateTimeOffset now)
    {
        if (p is null) return Array.Empty<double>();
        var pts = p.History.Where(x => x.At >= now.AddHours(-1) && x.At <= now.AddMinutes(5)).Select(x => x.Watts).ToList();
        if (pts.Count < 2) return Array.Empty<double>();
        if (pts.Count > SparkPoints)
        {
            // the most of each stretch, so a kettle's minute is not averaged away
            var thin = new List<double>();
            for (int i = 0; i < SparkPoints; i++)
            {
                int a = i * pts.Count / SparkPoints, b = Math.Max(a + 1, (i + 1) * pts.Count / SparkPoints);
                thin.Add(pts.Skip(a).Take(b - a).Max());
            }
            pts = thin;
        }
        double top = pts.Max();
        return top <= 0 ? pts.Select(_ => 0.0).ToList() : pts.Select(x => Math.Round(x / top, 4)).ToList();
    }
}

/// <summary>What an alert card shows for a standing alert: its headline, words, colour and the Show button's address.</summary>
public sealed record AlertCardView(string Headline, string Label, string Text, string Accent, Uri? ShowUri, bool High)
{
    /// <summary>The alert's id: Show opens the app's Alerts window on it (never the browser).</summary>
    public string? AlertId { get; init; }
}

public static class AlertCards
{
    /// <summary>A wait event of kind "alert" as a card (null for any other event). An evil twin is always high severity.</summary>
    public static AlertCardView? For(TriggerEvent e, ServerAddress? server)
    {
        if (e.Kind != SensorKinds.Alert || e.Alert is not { } a) return null;
        bool high = a.Level == "crit" || a.Mine || a.Kind.Contains("evil_twin", StringComparison.Ordinal);
        string accent = high ? Palette.Crit : a.Level == "warn" ? Palette.Warn : Palette.Info;
        string label = high ? "Critical" : a.Level == "warn" ? "Warning" : "Notice";
        string? id = a.Id.Length is >= 4 and <= 32 && a.Id.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f') ? a.Id
            : NativeViews.AlertIdOf(a.Link);
        return new AlertCardView(a.Title, label, a.Text, accent, AlertLinks.Resolve(server, a.Link.Length > 0 ? a.Link : "#alerts"), high) { AlertId = id };
    }
}
