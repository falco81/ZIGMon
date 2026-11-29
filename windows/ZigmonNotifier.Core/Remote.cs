using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

// ---- (1.4.4) the TV remote: ZIGMon 5.62, hello.tv, GET tv, POST tv-do --------------------------------
// The app is a client and nothing else: it asks ZIGMon, which sends the key to the TV (over the network,
// or the gateway's Bluetooth remote). No port is opened on this computer. What is typed may be a password:
// it is never logged, never put in an exception, never kept.

/// <summary>What the key may do with the TVs (hello.tv, ZIGMon 5.62); <see cref="None"/> from an older ZIGMon.</summary>
public sealed record RemotePermissions(bool Control, bool Text, bool Ready)
{
    public static readonly RemotePermissions None = new(false, false, false);

    /// <summary>ZIGMon knows the TV remote for the desktop app at all (hello carries "tv").</summary>
    public bool Offered { get; init; }

    /// <summary>Why the Remote window can't be opened, in words that say what to switch on in ZIGMon - or null.</summary>
    public string? LockedReason()
    {
        if (!Offered) return "This ZIGMon is older than 5.62: the TV remote in the desktop app needs 5.62 or newer.";
        if (!Control)
            return "ZIGMon does not allow this computer to use the TVs. In ZIGMon: Settings → Messages → Desktop app → "
                + "this computer's key → switch on \"TV remote\".";
        return null;
    }

    /// <summary>Why typing is not possible, or null.</summary>
    public string? TextLockedReason() => LockedReason() ?? (Text ? null
        : "ZIGMon does not allow this computer to type on the TVs. In ZIGMon: Settings → Messages → Desktop app → "
          + "this computer's key → switch on \"TV remote: type text\".");
}

/// <summary>What one TV or remote can do (GET tv: "caps").</summary>
public sealed record RemoteCaps(
    IReadOnlyList<string> Keys, bool Numbers, bool Colours, bool Channels, bool Mute, bool Volume, bool VolumeLevel,
    bool PlayPause, bool Power, string Wake, bool CanWake, bool Apps, bool Text, bool TextAscii, bool TextLive,
    bool Backspace, string BackWord, string OkWord)
{
    public static readonly RemoteCaps Nothing = new(Array.Empty<string>(), false, false, false, false, false, false, false,
        false, "none", false, false, false, false, false, false, "Back", "OK");

    public bool Has(string key) => Keys.Contains(key, StringComparer.Ordinal);
}

public sealed record RemoteApp(string Id, string Name, bool Favourite);

/// <summary>The Bluetooth remote a TV is linked to (or the remote itself): its name and whether it holds the link.</summary>
public sealed record RemoteLink(string Name, bool Connected, bool Present, string ViaWords);

/// <summary>One TV ("tv") or one gateway's Bluetooth host that is no TV's ("remote").</summary>
public sealed record RemoteDevice(
    string Id, string Name, string Kind, string Brand, string BrandWord, string Model, string Power, bool? On,
    string App, bool Connected, string Route, RemoteLink? Bluetooth, RemoteCaps Caps, IReadOnlyList<RemoteApp> Apps,
    string Note)
{
    public bool IsRemote => Kind == "remote";

    /// <summary>"On · Netflix", "Standby", "Bluetooth: connected" - the line under the name.</summary>
    public string StateText
    {
        get
        {
            if (IsRemote)
                return Connected ? "Bluetooth remote · connected" : "Bluetooth remote · " + (Note.Length > 0 ? Note : "not connected");
            string p = Power switch
            {
                "on" => "On", "standby" => "Standby", "off" => "Off", "disabled" => "Switched off in ZIGMon", _ => "State not known yet",
            };
            if (Power == "on" && App.Length > 0) p += " · " + App;
            if (Bluetooth is { } b && Route != "network")
                p += " · " + (b.Present ? (b.Connected ? "Bluetooth ready" : "Bluetooth not connected") : "Bluetooth remote gone");
            return p;
        }
    }

    /// <summary>The dot: on (green), standby/off (grey), not known (dim), a remote: connected or not.</summary>
    public RemoteDot Dot => IsRemote ? (Connected ? RemoteDot.On : RemoteDot.Idle)
        : Power == "on" ? RemoteDot.On : Power is "standby" or "off" ? RemoteDot.Idle : RemoteDot.Unknown;

    /// <summary>How its keys go, in words: "over the network", "over the gateway's Bluetooth remote", ...</summary>
    public string RouteWords => IsRemote ? "over the gateway's Bluetooth"
        : Bluetooth is { } b && Route != "network" ? b.ViaWords : "over the network";
}

public enum RemoteDot { On, Idle, Unknown }

/// <summary>GET tv: whether this key may type, and the TVs and remotes it may use.</summary>
public sealed record RemoteList(bool Text, IReadOnlyList<RemoteDevice> Devices)
{
    public static readonly RemoteList Empty = new(false, Array.Empty<RemoteDevice>());
}

/// <summary>What ZIGMon answered to a press or a text: done, or not with its words (never what was typed).</summary>
public sealed record RemoteResult(bool Ok, string Message, int Status = 200, string? Power = null)
{
    /// <summary>ZIGMon took the permission away meanwhile (403): the app asks hello again.</summary>
    public bool NotAllowed => Status == 403;
    public bool RateLimited => Status == 429;
}

/// <summary>One thing to send: an action of POST tv-do (key, power, volume, channel, app, text) and its value.</summary>
public sealed record RemoteCommand(string Action, string Value, bool Enter = false)
{
    public static RemoteCommand Key(string code) => new(RemoteActions.Key, code);
    public static RemoteCommand Volume(string v) => new(RemoteActions.Volume, v);
    public static RemoteCommand Channel(string v) => new(RemoteActions.Channel, v);
    public static RemoteCommand Power(string v) => new(RemoteActions.Power, v);
    public static RemoteCommand App(string id) => new(RemoteActions.App, id);
    public static RemoteCommand Type(string text, bool enter = false) => new(RemoteActions.Text, text, enter);

    public bool IsText => Action == RemoteActions.Text;

    /// <summary>What a held button repeats: the arrows, the volume, the channel, backspace, page up/down, rewind/ff.</summary>
    public bool Repeats => Action == RemoteActions.Volume && Value != "mute" || Action == RemoteActions.Channel
        || Action == RemoteActions.Key && RemoteKeys.Repeating.Contains(Value);

    /// <summary>For the log: the action and (not for text) its value. Never what is typed.</summary>
    public override string ToString() => IsText ? "text(" + Value.Length + " characters)" : Action + ":" + Value;
}

public static class RemoteActions
{
    public const string Key = "key", Power = "power", Volume = "volume", Channel = "channel", App = "app", Text = "text";
}

/// <summary>The key codes the remote sends (ZIGMon's KEY_ names).</summary>
public static class RemoteKeys
{
    public const string Up = "KEY_UP", Down = "KEY_DOWN", Left = "KEY_LEFT", Right = "KEY_RIGHT", Ok = "KEY_ENTER",
        Back = "KEY_RETURN", Exit = "KEY_EXIT", Home = "KEY_HOME", Menu = "KEY_MENU", Info = "KEY_INFO", Guide = "KEY_GUIDE",
        Source = "KEY_SOURCE", Tools = "KEY_TOOLS", PlayPause = "KEY_PLAYPAUSE", Play = "KEY_PLAY", Pause = "KEY_PAUSE",
        Stop = "KEY_STOP", Next = "KEY_NEXT", Prev = "KEY_PREV", Ff = "KEY_FF", Rewind = "KEY_REWIND", Power = "KEY_POWER",
        Mute = "KEY_MUTE", VolUp = "KEY_VOLUP", VolDown = "KEY_VOLDOWN", ChUp = "KEY_CHUP", ChDown = "KEY_CHDOWN",
        PageUp = "KEY_PAGEUP", PageDown = "KEY_PAGEDOWN", Backspace = "KEY_BACKSPACE", Space = "KEY_SPACE", Tab = "KEY_TAB",
        Delete = "KEY_DELETE", Search = "KEY_SEARCH", Red = "KEY_RED", Green = "KEY_GREEN", Yellow = "KEY_YELLOW", Blue = "KEY_CYAN";

    public static string Digit(int n) => "KEY_" + Math.Clamp(n, 0, 9);

    public static readonly IReadOnlySet<string> Repeating = new HashSet<string>(StringComparer.Ordinal)
    {
        Up, Down, Left, Right, VolUp, VolDown, ChUp, ChDown, PageUp, PageDown, Backspace, Delete, Ff, Rewind,
    };

    /// <summary>The play/pause button: one key where the TV has it, else Play (a Samsung's remote has them apart).</summary>
    public static string PlayPauseFor(RemoteCaps c) => c.PlayPause || c.Has(PlayPause) ? PlayPause : Play;

    /// <summary>Next / previous: the track keys where there are, else fast forward / rewind.</summary>
    public static string NextFor(RemoteCaps c) => c.Has(Next) ? Next : Ff;
    public static string PrevFor(RemoteCaps c) => c.Has(Prev) ? Prev : Rewind;
}

/// <summary>ZIGMon's limits on what is typed (the server checks them again).</summary>
public static class RemoteText
{
    public const int Most = 200;

    /// <summary>Only what a US keyboard types (a Bluetooth remote): printable ASCII.</summary>
    public static bool IsAscii(string s) => s.All(c => c is >= ' ' and <= '~');

    /// <summary>The text as it is sent: control characters out, line breaks and tabs as spaces.</summary>
    public static string Clean(string? s)
    {
        var sb = new System.Text.StringBuilder();
        foreach (char c in s ?? "")
        {
            if (c is '\r') continue;
            if (c is '\n' or '\t') sb.Append(' ');
            else if (!char.IsControl(c) && c is not ('\u2028' or '\u2029')) sb.Append(c);
        }
        return sb.ToString();
    }

    /// <summary>A long text in pieces ZIGMon takes (at most <see cref="Most"/> characters each).</summary>
    public static IReadOnlyList<string> Pieces(string text)
    {
        var out_ = new List<string>();
        for (int i = 0; i < text.Length; i += Most) out_.Add(text.Substring(i, Math.Min(Most, text.Length - i)));
        return out_;
    }
}

public static partial class ProtocolParser
{
    public const int MaxRemoteDevices = 200;
    public const int MaxRemoteApps = 120;
    public const int MaxRemoteKeys = 200;

    private static RemotePermissions RemotePerms(JsonElement root)
    {
        if (!root.TryGetProperty("tv", out var o) || o.ValueKind != JsonValueKind.Object) return RemotePermissions.None;
        bool text = Bool(o, "text") == true;
        return new RemotePermissions(Bool(o, "control") == true || text, text, Bool(o, "ready") == true) { Offered = true };
    }

    /// <summary>GET tv: every device, each field checked; one that makes no sense is left out.</summary>
    public static RemoteList RemoteList(JsonElement root)
    {
        bool text = root.TryGetProperty("allowed", out var al) && al.ValueKind == JsonValueKind.Object && Bool(al, "text") == true;
        var list = new List<RemoteDevice>();
        if (root.TryGetProperty("devices", out var arr) && arr.ValueKind == JsonValueKind.Array)
        {
            foreach (var e in arr.EnumerateArray())
            {
                if (list.Count >= MaxRemoteDevices) break;
                if (e.ValueKind != JsonValueKind.Object) continue;
                string id = Str(e, "id", 80, clean: false);
                if (!RemoteIds.IsValid(id) || list.Any(x => x.Id == id)) continue;
                string kind = Str(e, "kind", 10) == "remote" ? "remote" : "tv";
                RemoteLink? link = null;
                if (e.TryGetProperty("bluetooth", out var b) && b.ValueKind == JsonValueKind.Object)
                    link = new RemoteLink(Str(b, "name", NameMax), Bool(b, "connected") == true, Bool(b, "present") == true, Str(b, "via_word", 80));
                var apps = new List<RemoteApp>();
                if (e.TryGetProperty("apps", out var ap) && ap.ValueKind == JsonValueKind.Array)
                    foreach (var a in ap.EnumerateArray())
                    {
                        if (apps.Count >= MaxRemoteApps) break;
                        if (a.ValueKind != JsonValueKind.Object) continue;
                        string aid = Str(a, "id", 64, clean: false);
                        if (aid.Length == 0 || !aid.All(c => char.IsAsciiLetterOrDigit(c) || c is '.' or '_' or '-')) continue;
                        apps.Add(new RemoteApp(aid, Str(a, "name", 40) is { Length: > 0 } n ? n : aid, Bool(a, "fav") == true));
                    }
                list.Add(new RemoteDevice(id, Str(e, "name", NameMax) is { Length: > 0 } nm ? nm : "TV", kind,
                    SafeText.Identifier(Str(e, "brand", 12), 12), Str(e, "brand_word", 60), Str(e, "model", 80),
                    SafeText.Identifier(Str(e, "power", 12), 12) is { Length: > 0 } p ? p : "unknown", Bool(e, "on"),
                    Str(e, "app", 60), Bool(e, "connected") == true, SafeText.Identifier(Str(e, "route", 12), 12), link,
                    Caps(e), apps, Str(e, "note", 160)));
            }
        }
        return new RemoteList(text, list);
    }

    private static RemoteCaps Caps(JsonElement e)
    {
        if (!e.TryGetProperty("caps", out var c) || c.ValueKind != JsonValueKind.Object) return RemoteCaps.Nothing;
        var keys = new List<string>();
        if (c.TryGetProperty("keys", out var ks) && ks.ValueKind == JsonValueKind.Array)
            foreach (var k in ks.EnumerateArray())
            {
                if (keys.Count >= MaxRemoteKeys) break;
                if (k.ValueKind != JsonValueKind.String) continue;
                string s = k.GetString() ?? "";
                if (RemoteIds.IsKeyCode(s) && !keys.Contains(s)) keys.Add(s);
            }
        bool B(string n) => Bool(c, n) == true;
        string wake = Str(c, "wake", 12);
        return new RemoteCaps(keys, B("numbers"), B("colours"), B("channels"), B("mute"), B("volume"), B("volume_level"),
            B("playpause"), B("power"), wake.Length > 0 ? wake : "none", B("can_wake"), B("apps"), B("text"), B("text_ascii"),
            B("text_live"), B("backspace"), Str(c, "back_word", 12) is { Length: > 0 } bw ? bw : "Back",
            Str(c, "ok_word", 12) is { Length: > 0 } ow ? ow : "OK");
    }
}

/// <summary>The ids ZIGMon gives: tv:&lt;12 hex&gt; and remote:&lt;12 hex&gt;:&lt;host&gt;; key codes KEY_X.</summary>
public static class RemoteIds
{
    public static bool IsValid(string? id)
    {
        if (string.IsNullOrEmpty(id) || id.Length > 40) return false;
        if (id.StartsWith("tv:", StringComparison.Ordinal)) return Hex12(id[3..]);
        if (!id.StartsWith("remote:", StringComparison.Ordinal)) return false;
        var parts = id.Split(':');
        return parts.Length == 3 && Hex12(parts[1]) && parts[2].Length is >= 1 and <= 8
            && parts[2].All(ch => ch is >= 'a' and <= 'z' or >= '0' and <= '9');
    }

    public static bool IsKeyCode(string? k) =>
        k is { Length: > 4 and <= 34 } && k.StartsWith("KEY_", StringComparison.Ordinal)
        && k[4..].All(ch => ch is >= 'A' and <= 'Z' or >= '0' and <= '9' or '_');

    private static bool Hex12(string s) => s.Length == 12 && s.All(ch => ch is >= '0' and <= '9' or >= 'a' and <= 'f');
}

public sealed partial class ZigmonClient
{
    /// <summary>Waking a TV, or a key over Bluetooth, takes ZIGMon a while; the relay gives up at 45 s.</summary>
    public static readonly TimeSpan RemoteTimeout = TimeSpan.FromSeconds(50);

    private static readonly JsonWriterOptions RemoteBodyOptions = new() { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };

    /// <summary>GET tv: the TVs and remotes this key may use (needs tv.control).</summary>
    public async Task<RemoteList> GetRemotesAsync(CancellationToken cancellationToken)
    {
        using var doc = await GetAsync(Address.Endpoint("tv"), RequestTimeout, cancellationToken).ConfigureAwait(false);
        return ProtocolParser.RemoteList(doc.RootElement);
    }

    /// <summary>
    /// POST tv-do {"id","action","value","enter"}: one press or one text. ZIGMon's refusals (not allowed, a TV that
    /// is off, the Bluetooth host not connected, too many at once) come back as a result that is not Ok, in its
    /// words; only a broken connection or a wrong key throws. What is typed is never logged or put in an exception.
    /// </summary>
    public async Task<RemoteResult> SendRemoteAsync(string deviceId, RemoteCommand command, CancellationToken cancellationToken)
    {
        if (!RemoteIds.IsValid(deviceId)) return new RemoteResult(false, "Choose a TV or a remote first.", 400);
        if (command is null) return new RemoteResult(false, "Nothing to send.", 400);
        string value = command.Value ?? "";
        if (command.IsText)
        {
            value = RemoteText.Clean(value);
            if (value.Length == 0) return new RemoteResult(false, "Type something first.", 400);
            if (value.Length > RemoteText.Most) return new RemoteResult(false, "At most " + RemoteText.Most + " characters at once.", 400);
        }
        else if (command.Action is not (RemoteActions.Key or RemoteActions.Power or RemoteActions.Volume or RemoteActions.Channel or RemoteActions.App)
                 || value.Length is 0 or > 64)
            return new RemoteResult(false, "That is not something the remote sends.", 400);

        var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms, RemoteBodyOptions))
        {
            w.WriteStartObject();
            w.WriteString("id", deviceId);
            w.WriteString("action", command.Action);
            w.WriteString("value", value);
            if (command.IsText && command.Enter) w.WriteBoolean("enter", true);
            w.WriteEndObject();
        }
        byte[] payload = ms.ToArray();
        Array.Clear(ms.GetBuffer(), 0, (int)ms.Length);
        byte[] body;
        try
        {
            body = await FetchAsync(Address.Endpoint("tv-do"), RemoteTimeout, "application/json", MaxErrorBytes, cancellationToken,
                HttpMethod.Post, payload, refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return new RemoteResult(false, Sentence(Unechoed(r.Words, value, command.IsText)), r.Status);
        }
        finally
        {
            // the bytes that carried what was typed are not left lying about once sent
            Array.Clear(payload);
        }
        if (body.Length == 0) return new RemoteResult(false, "ZIGMon answered with nothing.", 502);
        using var doc = ProtocolParser.ParseDocument(body);
        var root = doc.RootElement;
        string? power = root.TryGetProperty("state", out var st) && st.ValueKind == JsonValueKind.Object
            ? SafeText.Identifier(ProtocolParser.Str(st, "power", 12), 12) : null;
        if (!ProtocolParser.IsOk(root))
            return new RemoteResult(false, Sentence(Unechoed(_key.Scrub(ProtocolParser.ErrorText(root) ?? "ZIGMon did not send it."), value, command.IsText)), 200, power);
        return new RemoteResult(true, Unechoed(_key.Scrub(ProtocolParser.Str(root, "said", 200)), value, command.IsText), 200, power);
    }

    /// <summary>ZIGMon never says what was typed back; should a relay ever echo it, it is taken out here too.</summary>
    internal static string Unechoed(string words, string typed, bool isText)
    {
        if (!isText || string.IsNullOrEmpty(words)) return words ?? "";
        // the whole text, and each word of it long enough to say something
        foreach (string part in new[] { typed }.Concat(typed.Split(' ', StringSplitOptions.RemoveEmptyEntries))
                     .Where(p => p.Length >= 4).Distinct().OrderByDescending(p => p.Length))
            words = words.Replace(part, "…", StringComparison.Ordinal);
        return words;
    }
}
