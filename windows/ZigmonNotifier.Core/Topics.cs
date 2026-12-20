using System.IO;
using System.Threading;
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using System.Text.Json;

namespace ZigmonNotifier.Core;

// ---- (1.4.7) topic windows and the TV remote opened from a Stream Deck key ------------------------------
// The Stream Deck plugin on this computer asks the app to show (or hide) a window by launching a URI the app
// registered for this Windows user only (HKCU\Software\Classes\zigmon-notifier):
//
//     zigmon-notifier://toggle/<topic>            security | openings | batteries | zigbee | power | heating
//     zigmon-notifier://toggle/tv?id=<tv id>      tv:<12 hex> | remote:<12 hex>:<1-8 of a-z 0-9>
//
// Windows starts a second ZigmonNotifier.exe with the URI; it is parsed here, strictly, against these fixed
// names - nothing else of it is ever used (no URL, path, command or option is taken from it) - and the second
// copy only signals the running one through a named event of this Windows session (one per topic, one for
// "a TV", the TV's id handed over in a per-user file). No port is opened, nothing listens on the network.

/// <summary>The topics a window can be opened for, and how each is named.</summary>
public static class TopicNames
{
    public const string Security = "security", Openings = "openings", Batteries = "batteries", Zigbee = "zigbee",
        Power = "power", Heating = "heating",
        // the tray's at-a-glance rows open these two as well (ZIGMon's "controls" in hello says it has them)
        Offline = "offline", Alerts = "alerts",
        // (1.6.0) the ESP32 gateways' health (the Gateway health key's own window), and the Zigbee network as a map
        Gateways = "gateways", ZigbeeMap = "zigbeemap",
        // (1.7.0) what the house's energy costs: used, paid, heading, the prices
        Energy = "energy",
        // (1.10.0) the smoke, gas and carbon monoxide detectors: alarm first, their tests and batteries
        Smoke = "smoke";

    public static readonly IReadOnlyList<string> All = new[] { Security, Openings, Batteries, Zigbee, ZigbeeMap, Power, Energy, Heating, Offline, Alerts, Gateways, Smoke };

    /// <summary>The windows only the app opens (not a 5.63 ZIGMon's): asked only when hello.controls says ZIGMon has them.</summary>
    public static bool IsAppOnly(string topic) => topic is Offline or Alerts or Gateways or Energy or Smoke;

    /// <summary>(1.6.0) Asked of ZIGMon only when hello.controls.topics names it (ZIGMon 5.65): the Gateways window.</summary>
    public static bool NeedsListed(string topic) => topic is Gateways or Energy or Smoke;

    /// <summary>(1.6.0) The topic ZIGMon is asked for a window: the map draws the Zigbee network's own answer.</summary>
    public static string FetchName(string topic) => topic == ZigbeeMap ? Zigbee : topic;

    public static bool IsTopic(string? s) => s is not null && All.Contains(s, StringComparer.Ordinal);

    public static string Title(string topic) => topic switch
    {
        Security => "Network security",
        Openings => "Windows & doors",
        Batteries => "Batteries",
        Zigbee => "Zigbee network",
        Power => "House power",
        Heating => "Heating",
        Offline => "Offline devices",
        Alerts => "Alerts",
        Gateways => "Gateways",
        ZigbeeMap => "Zigbee map",
        Energy => "Energy & prices",
        Smoke => "Smoke detectors",
        _ => "ZIGMon",
    };

    /// <summary>Where the window's place is kept in settings.json ("windows"): letters and digits only.</summary>
    public static string PlacementKey(string topic) => "topic" + char.ToUpperInvariant(topic[0]) + topic[1..];

    /// <summary>The TV remote opened for one TV: its own place, by a short hash of its id.</summary>
    public static string TvPlacementKey(string tvId)
    {
        var h = System.Security.Cryptography.SHA256.HashData(Encoding.UTF8.GetBytes(tvId ?? ""));
        return "remoteTv" + Convert.ToHexString(h, 0, 6).ToLowerInvariant();
    }

    /// <summary>How often a window asks ZIGMon again while it is open (and only then).</summary>
    public static TimeSpan RefreshEvery(string topic) => topic switch
    {
        Power => TimeSpan.FromSeconds(5),
        Openings => TimeSpan.FromSeconds(6),
        Smoke => TimeSpan.FromSeconds(6),
        Security => TimeSpan.FromSeconds(15),
        Heating => TimeSpan.FromSeconds(15),
        Offline => TimeSpan.FromSeconds(15),
        Alerts => TimeSpan.FromSeconds(10),
        Gateways => TimeSpan.FromSeconds(10),
        _ => TimeSpan.FromSeconds(30),
    };
}

/// <summary>What a deck URI asks for: a topic window, or the remote of one TV.</summary>
public sealed record DeckRequest(string View, string? TvId)
{
    public const string Tv = "tv";
    public bool IsTv => View == Tv;
}

/// <summary>The deck's URI, read strictly: anything not exactly one of the shapes is null (and ignored).</summary>
public static class DeckUri
{
    public const string Scheme = "zigmon-notifier";
    public const string Prefix = Scheme + "://toggle/";
    public const int MaxLength = 120;

    public static string ForTopic(string topic) =>
        TopicNames.IsTopic(topic) ? Prefix + topic : throw new ArgumentOutOfRangeException(nameof(topic));

    public static string ForTv(string id) =>
        RemoteIds.IsValid(id) ? Prefix + "tv?id=" + id.Replace(":", "%3A", StringComparison.Ordinal) : throw new ArgumentOutOfRangeException(nameof(id));

    public static DeckRequest? Parse(string? raw)
    {
        if (raw is null || raw.Length == 0 || raw.Length > MaxLength) return null;
        // printable ASCII only: no spaces, quotes, control or other characters a shell or a path could use
        foreach (char c in raw)
            if (c <= ' ' || c > '~' || c is '"' or '\'' or '\\' or '`' or '<' or '>' or '|' or '^') return null;
        if (!raw.StartsWith(Prefix, StringComparison.OrdinalIgnoreCase)) return null;
        string rest = raw[Prefix.Length..];
        // a browser or the shell may add one slash at the end
        string? query = null;
        int q = rest.IndexOf('?');
        if (q >= 0)
        {
            query = rest[(q + 1)..];
            rest = rest[..q];
        }
        if (rest.EndsWith('/')) rest = rest[..^1];
        if (rest.Length is 0 or > 20 || !rest.All(c => c is >= 'a' and <= 'z')) return null;
        if (TopicNames.IsTopic(rest)) return query is null || query.Length == 0 ? new DeckRequest(rest, null) : null;
        if (rest != DeckRequest.Tv || query is null) return null;
        if (query.EndsWith('/')) query = query[..^1];
        if (!query.StartsWith("id=", StringComparison.Ordinal) || query.Contains('&') || query.Contains('#')) return null;
        string id = query[3..];
        // the one escape a shell may make of it: ':' as %3A; any other % is refused
        id = id.Replace("%3A", ":", StringComparison.OrdinalIgnoreCase);
        if (id.Contains('%')) return null;
        return RemoteIds.IsValid(id) ? new DeckRequest(DeckRequest.Tv, id) : null;
    }

    /// <summary>The URI among a second start's arguments (after --deck), or null.</summary>
    public static DeckRequest? FromArgs(IReadOnlyList<string> args)
    {
        for (int i = 0; i + 1 < args.Count; i++)
            if (string.Equals(args[i], "--deck", StringComparison.OrdinalIgnoreCase)) return Parse(args[i + 1]);
        return null;
    }
}

public enum ToggleAction { Open, Front, Close }

/// <summary>What a press of a deck key does to its window: open it, bring it to the front, or close it.</summary>
public static class DeckToggle
{
    /// <param name="open">The window exists (not closed with its X).</param>
    /// <param name="visible">It is shown (not hidden).</param>
    /// <param name="minimized">It is minimised.</param>
    /// <param name="foreground">It is the foreground window now.</param>
    public static ToggleAction Decide(bool open, bool visible, bool minimized, bool foreground)
    {
        if (!open || !visible) return ToggleAction.Open;
        if (minimized || !foreground) return ToggleAction.Front;
        return ToggleAction.Close;
    }
}

/// <summary>The TV a deck key names, checked against what ZIGMon lists for this key - or why it cannot be opened.</summary>
public static class DeckTv
{
    public static (RemoteDevice? Device, string? Why) Find(RemotePermissions perms, RemoteList list, string? id)
    {
        if (!RemoteIds.IsValid(id)) return (null, "The Stream Deck key names no TV this app knows.");
        if (perms.LockedReason() is { } why) return (null, why);
        var d = list.Devices.FirstOrDefault(x => x.Id == id);
        return d is null
            ? (null, "ZIGMon does not share this TV with this computer (Settings → Messages → Desktop app → this computer's key → TV remote).")
            : (d, null);
    }
}

/// <summary>
/// What the app tells the plugin, for its keys' small "open" mark: the topic windows and TV remotes open now,
/// in a file of this Windows user (%LOCALAPPDATA%\ZIGMon Notifier\deck-open.json). Only names and TV ids.
/// </summary>
public static class DeckOpenFile
{
    public const string FileName = "deck-open.json";

    /// <summary>
    /// (1.4.9) The file put in place: written beside it, then moved over it. A move refused for a moment (the plugin
    /// reading it, a virus scanner looking at it - IOException / UnauthorizedAccessException on Windows) is tried again a
    /// few times, a few milliseconds apart: a lost write left the plugin's key waiting, and it said "App not answering"
    /// although the window had opened or closed. False when every try failed.
    /// </summary>
    public static bool Save(string folder, string text, Action<string, string>? move = null, Action<int>? pause = null, int tries = 4)
    {
        move ??= (from, to) => File.Move(from, to, true);
        pause ??= Thread.Sleep;
        Directory.CreateDirectory(folder);
        string path = Path.Combine(folder, FileName), tmp = path + ".tmp";
        File.WriteAllText(tmp, text, new System.Text.UTF8Encoding(false));
        for (int i = 1; ; i++)
        {
            try
            {
                move(tmp, path);
                return true;
            }
            catch (Exception e) when ((e is IOException || e is UnauthorizedAccessException) && i < tries)
            {
                pause(15 * i);
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
                return false;
            }
        }
    }

    public static string Write(IEnumerable<string> topics, IEnumerable<string> tvIds, DeckSaid? said = null)
    {
        var t = topics.Where(TopicNames.IsTopic).Distinct(StringComparer.Ordinal).OrderBy(x => x, StringComparer.Ordinal).ToList();
        var v = tvIds.Where(RemoteIds.IsValid).Distinct(StringComparer.Ordinal).OrderBy(x => x, StringComparer.Ordinal).Take(32).ToList();
        var o = new Dictionary<string, object> { ["v"] = 1, ["topics"] = t, ["tvs"] = v };
        // (plugin 1.3.7) what came of the last press - so the key can say "Not allowed for this TV" instead of nothing
        if (said is { } s && (TopicNames.IsTopic(s.View) || s.View == DeckRequest.Tv))
        {
            var d = new Dictionary<string, object?>
            {
                ["at"] = s.At.ToUnixTimeMilliseconds(), ["view"] = s.View, ["id"] = RemoteIds.IsValid(s.TvId) ? s.TvId : null, ["ok"] = s.Ok,
            };
            if (!s.Ok && s.Why is { } w && DeckSaid.Whys.Contains(w)) d["why"] = w;
            o["said"] = d;
        }
        return JsonSerializer.Serialize(o);
    }
}

/// <summary>(plugin 1.3.7) What the app made of a deck key's press: opened or closed (ok), or why not - a word of <see cref="Whys"/>.</summary>
public sealed record DeckSaid(DateTimeOffset At, string View, string? TvId, bool Ok, string? Why = null)
{
    public const string NotAllowed = "notallowed", NoTv = "notv", NotConnected = "notconnected", Old = "old", Starting = "starting";
    public static readonly IReadOnlyList<string> Whys = new[] { NotAllowed, NoTv, NotConnected, Old, Starting };
}

/// <summary>
/// (plugin 1.3.7) The Stream Deck link - the URI the app registers for this Windows user - worked out without Windows:
/// whether it is wanted (a topic window OR the TV remote allowed: a key with the TV remote alone needs it too), the
/// exact command written (the full path of the single-file exe, quoted, then --deck "%1"), and what Settings says of it.
/// </summary>
public static class DeckLink
{
    public const string Description = "URL:ZIGMon Notifier";

    public static bool Wanted(TopicPermissions topics, RemotePermissions remote) => topics.View || remote.Control;

    /// <summary>shell\open\command's default value; null for a path that is not a full path to an .exe.</summary>
    public static string? Command(string? exe) =>
        exe is { Length: > 7 } p && (char.IsAsciiLetter(p[0]) && p[1] == ':' && p[2] == '\\' || p.StartsWith(@"\\", StringComparison.Ordinal))
            && p.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) && !p.Contains('"') && !p.Contains('%')
            ? "\"" + p + "\" --deck \"%1\"" : null;
}

/// <summary>The link as the app holds it: wanted, the exe registered (null: not registered) and the last request.</summary>
public sealed record DeckLinkState(bool Wanted, string? Exe, DeckLinkRequest? Last)
{
    public static readonly DeckLinkState None = new(false, null, null);
}

/// <summary>One request of a deck key, as Settings shows it: when, what (a window's title), and how it went.</summary>
public sealed record DeckLinkRequest(DateTimeOffset At, string What, bool Ok, string Result);

public static class DeckLinkStatus
{
    public static string Registration(bool wanted, string? exe) =>
        exe is not null ? "Registered for " + exe
        : wanted ? "Not registered - Windows did not let the app save it (see the log)."
        : "Not registered - ZIGMon allows this computer neither \"Topic windows\" nor \"TV remote\" (Settings → Messages → Desktop app → this computer's key).";

    public static string Last(DeckLinkRequest? r, DateTimeOffset now) =>
        r is null ? "No Stream Deck key has asked yet."
        : "Last request: " + r.At.ToLocalTime().ToString("HH:mm:ss", CultureInfo.InvariantCulture) + " (" + TimeText.Ago(r.At, now) + ") · "
          + r.What + " → " + r.Result;
}

/// <summary>What the key may do with the topic windows (hello.topics, ZIGMon 5.63); <see cref="None"/> from an older ZIGMon.</summary>
public sealed record TopicPermissions(bool View, bool Ack)
{
    public static readonly TopicPermissions None = new(false, false);
    public bool Offered { get; init; }

    public string? LockedReason()
    {
        if (!Offered) return "This ZIGMon is older than 5.63: the topic windows need 5.63 or newer.";
        if (!View)
            return "ZIGMon does not allow this computer to open the topic windows. In ZIGMon: Settings → Messages → Desktop app → "
                + "this computer's key → switch on \"Topic windows\".";
        return null;
    }
}

/// <summary>Numbers and times as the windows show them (invariant digits, so "1.84 kW" everywhere).</summary>
public static class TopicFormat
{
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    /// <summary>"40 s", "12 min", "2 h 14 min", "3 d 4 h".</summary>
    public static string Duration(TimeSpan d)
    {
        if (d < TimeSpan.Zero) d = TimeSpan.Zero;
        if (d < TimeSpan.FromMinutes(1)) return ((int)d.TotalSeconds).ToString(Inv) + " s";
        if (d < TimeSpan.FromHours(1)) return ((int)d.TotalMinutes).ToString(Inv) + " min";
        if (d < TimeSpan.FromDays(1))
            return ((int)d.TotalHours).ToString(Inv) + " h" + (d.Minutes > 0 ? " " + d.Minutes.ToString(Inv) + " min" : "");
        return ((int)d.TotalDays).ToString(Inv) + " d" + (d.Hours > 0 ? " " + d.Hours.ToString(Inv) + " h" : "");
    }

    /// <summary>"835 W", "1.84 kW", "—".</summary>
    public static string Watts(double? w)
    {
        if (w is not { } v || !double.IsFinite(v)) return "—";
        if (Math.Abs(v) >= 1000) return (v / 1000).ToString("0.00", Inv) + " kW";
        return Math.Round(v).ToString("0", Inv) + " W";
    }

    public static string Kwh(double? k) => k is { } v && double.IsFinite(v) ? v.ToString(v < 10 ? "0.00" : "0.0", Inv) + " kWh" : "—";

    public static string Temp(double? t) => t is { } v && double.IsFinite(v) ? v.ToString("0.0", Inv) + " °C" : "—";

    public static string Count(int n, string one, string many) => n.ToString(Inv) + " " + (n == 1 ? one : many);
}

/// <summary>The windows' small stroke icons (24 x 24): refresh, open in the browser, a tick, Wi-Fi, a bulb, a socket.</summary>
public static class TopicIconsX
{
    public const string Refresh = "M 19.5 12 A 7.5 7.5 0 1 1 17.3 6.7 M 19.5 4 V 8 H 15.5";
    public const string Open = "M 13.5 4.5 H 19.5 V 10.5 M 19.5 4.5 L 11.5 12.5 M 17.5 14 V 19.5 H 4.5 V 6.5 H 10";
    public const string Check = "M 5 12.5 L 10 17 L 19 7.5";
    public const string Wifi = "M 3.5 9.5 A 12 12 0 0 1 20.5 9.5 M 6.5 13 A 7.5 7.5 0 0 1 17.5 13 M 9.5 16.3 A 3.3 3.3 0 0 1 14.5 16.3 M 12 19.5 L 12.01 19.5";
    public const string Bulb = "M 9 17.5 H 15 M 10 20.5 H 14 M 12 3.5 A 6 6 0 0 1 15.5 14.3 V 17.5 H 8.5 V 14.3 A 6 6 0 0 1 12 3.5 Z";
    public const string Plug = "M 9 3.5 V 7.5 M 15 3.5 V 7.5 M 6.5 7.5 H 17.5 V 11 A 5.5 5.5 0 0 1 6.5 11 Z M 12 16.5 V 20.5";
    public const string Lock = "M 6 10.5 H 18 V 20 H 6 Z M 8.5 10.5 V 7.5 A 3.5 3.5 0 0 1 15.5 7.5 V 10.5";
    public const string Cloud = "M 7 18.5 H 17 A 4 4 0 0 0 17.5 10.5 A 5.5 5.5 0 0 0 7 9.5 A 4.5 4.5 0 0 0 7 18.5 Z M 12 12 V 14.5 M 12 16.5 L 12.01 16.5";
}

/// <summary>The stroke icons of the topics (24 x 24, drawn like the dashboard's).</summary>
public static class TopicIcons
{
    public const string Shield = "M 12 3 L 20 6 V 12 C 20 17 16.5 20 12 21 C 7.5 20 4 17 4 12 V 6 Z M 8.8 12 L 11 14.2 L 15.4 9.8";
    public const string Window = "M 5 3.5 H 19 V 20.5 H 5 Z M 12 3.5 V 20.5 M 5 12 H 19";
    public const string Door = "M 14 3 H 6 V 21 H 14 M 14 3 L 18 5 V 19 L 14 21 Z M 15.5 11.4 V 12.6";
    public const string Battery = "M 3 7.5 H 18 V 16.5 H 3 Z M 18 10 H 20.5 V 14 H 18 M 6 10.5 V 13.5 M 9 10.5 V 13.5";
    public const string Mesh = "M 12 4.5 A 1.8 1.8 0 1 1 12 4.49 M 5 18 A 1.8 1.8 0 1 1 5 17.99 M 19 18 A 1.8 1.8 0 1 1 19 17.99"
        + " M 12 12.5 A 1.8 1.8 0 1 1 12 12.49 M 12 6.3 V 10.7 M 6.4 16.9 L 10.6 13.6 M 17.6 16.9 L 13.4 13.6 M 6.8 18 H 17.2";
    public const string Bolt = "M 13 2.5 L 5 13.5 H 11.5 L 10.5 21.5 L 19 10 H 12.5 Z";
    public const string Flame = "M 12 3 C 13 6.5 17 8.5 17 13.5 A 5 5 0 0 1 7 13.5 C 7 11 8.5 9.5 9.5 8.5 C 9.8 10.3 10.7 11.3 12 11.5 C 12 8.5 11 6 12 3 Z";
    public const string Tv = "M 3.5 5.5 H 20.5 V 17 H 3.5 Z M 8.5 20.5 H 15.5 M 12 17 V 20.5";
    /// <summary>A link broken: offline devices.</summary>
    public const string Unplugged = "M 9.5 14.5 L 7 17 A 3.2 3.2 0 0 1 2.5 12.5 L 5 10 M 14.5 9.5 L 17 7 A 3.2 3.2 0 0 1 21.5 11.5 L 19 14 M 4 4 L 20 20";
    /// <summary>A bell: the alerts.</summary>
    public const string Bell = "M 6 16.5 V 11 A 6 6 0 0 1 18 11 V 16.5 L 19.5 18 H 4.5 Z M 10 20.5 A 2 2 0 0 0 14 20.5";
    /// <summary>A bell struck through: hushed.</summary>
    public const string BellOff = "M 6 16.5 V 11 A 6 6 0 0 1 16 6.6 M 18 10.5 V 16.5 L 19.5 18 H 8 M 10 20.5 A 2 2 0 0 0 14 20.5 M 4 4 L 20 20";
    public const string Search = "M 10.5 4 A 6.5 6.5 0 1 1 10.4 4 Z M 15.3 15.3 L 20 20";
    public const string Zigbee = Mesh;
    public const string Gateway = "M 4 13.5 H 20 V 19 H 4 Z M 7.5 16.25 L 7.51 16.25 M 12 13.5 V 9 M 8.5 7 A 5 5 0 0 1 15.5 7 M 6 4.5 A 8.5 8.5 0 0 1 18 4.5";
    public const string Bluetooth = "M 7 7.5 L 17 16.5 L 12 21 V 3 L 17 7.5 L 7 16.5";
    public const string Device = "M 6 3.5 H 18 V 20.5 H 6 Z M 10 17.5 H 14";
    /// <summary>(1.7.0) A coin with a bolt: energy and its price.</summary>
    /// <summary>(1.10.0) A smoke detector seen from below: its rim, its chamber, its vents.</summary>
    public const string Smoke = "M 12 3 A 9 9 0 1 1 11.99 3 Z M 12 7.7 A 4.3 4.3 0 1 1 11.99 7.7 Z M 12 11.2 L 12.01 11.2 M 12 3.9 V 5.5 M 12 18.5 V 20.1 M 3.9 12 H 5.5 M 18.5 12 H 20.1";
    public const string Coin = "M 12 3 A 9 9 0 1 1 11.99 3 Z M 13 7 L 9.5 12.5 H 12.5 L 11 17 L 14.5 11.5 H 11.5 Z";

    public static string For(string topic) => topic switch
    {
        TopicNames.Security => Shield,
        TopicNames.Openings => Window,
        TopicNames.Batteries => Battery,
        TopicNames.Zigbee => Mesh,
        TopicNames.Power => Bolt,
        TopicNames.Heating => Flame,
        TopicNames.Offline => Unplugged,
        TopicNames.Alerts => Bell,
        TopicNames.ZigbeeMap => Mesh,
        TopicNames.Gateways => Gateway,
        TopicNames.Energy => Coin,
        _ => Tv,
    };

    public static string Accent(string topic) => topic switch
    {
        TopicNames.Security => Palette.Crit,
        TopicNames.Openings => Palette.Batt,
        TopicNames.Batteries => Palette.Ok,
        TopicNames.Zigbee => Palette.Info,
        TopicNames.Power => Palette.Load,
        TopicNames.Heating => Palette.Warn,
        TopicNames.Offline => Palette.Crit,
        TopicNames.Alerts => Palette.Crit,
        TopicNames.ZigbeeMap => Palette.Info,
        TopicNames.Gateways => Palette.Ok,
        TopicNames.Energy => Palette.Warn,
        _ => Palette.Info,
    };
}
