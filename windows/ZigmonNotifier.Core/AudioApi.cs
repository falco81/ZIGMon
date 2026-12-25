using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

// ---- (ZIGMon 5.90) the gateways' audio: hello.audio, GET audio, POST audio-do, GET audio-live -----------------
// Play a sound of ZIGMon's library on the gateways chosen, stop, the siren on and off, and listen live to what a
// gateway hears. Each a permission of the key (play, siren, listen), off unless granted in ZIGMon; nothing at all while
// ZIGMon's Audio tab is off. The app is a client and nothing else: ZIGMon tells the gateways; no port is opened here.
// Listening plays the 16 kHz mono pieces as they come; nothing is recorded or kept on this computer.

/// <summary>What the key may do with the gateways' audio (hello.audio); <see cref="None"/> from an older ZIGMon.</summary>
public sealed record AudioPermissions(bool Play, bool Siren, bool Listen, bool On, bool Ready)
{
    public static readonly AudioPermissions None = new(false, false, false, false, false);

    /// <summary>ZIGMon knows the gateways' audio for the desktop app at all (hello carries "audio").</summary>
    public bool Offered { get; init; }

    public bool Any => Play || Siren || Listen;

    /// <summary>Why the Audio menu can't be used, in words that say what to switch on in ZIGMon - or null.</summary>
    public string? LockedReason()
    {
        if (!Offered) return "This ZIGMon is older than 5.90: the gateways' audio in the desktop app needs 5.90 or newer.";
        if (!On) return "ZIGMon's Audio tab is off. In ZIGMon: Settings → Diagnostics → switch on \"The Audio tab\".";
        if (!Any)
            return "ZIGMon does not allow this computer to use the gateways' audio. In ZIGMon: Settings → Messages → Desktop app → "
                + "this computer's key → Audio: play sounds, siren, listen live.";
        return null;
    }
}

public sealed record AudioSound(string Id, string Name, int LengthMs, bool Builtin);

public sealed record AudioGateway(string Id, string Name, bool Out, bool Online);

public sealed record AudioList(AudioPermissions Allowed, IReadOnlyList<AudioSound> Sounds, IReadOnlyList<AudioGateway> Gateways, bool Siren);

/// <summary>What one long poll of audio-live brought: the newest piece's number, the pieces (s16le mono), the level.</summary>
public sealed record AudioLiveBatch(bool Idle, long N, int Rate, IReadOnlyList<byte[]> Chunks, double? Level);

public sealed record AudioResult(bool Ok, string Message, bool Siren = false);

/// <summary>The ids ZIGMon gives: a sound b-… or u-…, a gateway 12 hex.</summary>
public static class AudioIds
{
    public static bool IsSound(string? id) =>
        id is { Length: >= 3 and <= 42 } && (id.StartsWith("b-", StringComparison.Ordinal) || id.StartsWith("u-", StringComparison.Ordinal))
        && id.Skip(2).All(ch => ch is >= 'a' and <= 'z' or >= '0' and <= '9' or '-');

    public static bool IsGateway(string? id) => id is { Length: 12 } && id.All(ch => ch is >= '0' and <= '9' or >= 'a' and <= 'f');
}

/// <summary>
/// What is heard live, waiting to be played: pieces in, blocks of PCM out. It keeps playing near live - when the pieces
/// pile up past <see cref="MostMs"/> (the computer was busy, the network bunched them) the oldest are dropped.
/// </summary>
public sealed class AudioLiveBuffer
{
    public const int Rate = 16000;
    public const int MostMs = 2000;
    private readonly Queue<byte[]> _q = new();
    private int _bytes;
    private int _headAt;
    private readonly object _lock = new();

    public int BufferedMs { get { lock (_lock) return _bytes * 1000 / (Rate * 2); } }

    public void Add(byte[] pcm)
    {
        if (pcm is null || pcm.Length < 2) return;
        if ((pcm.Length & 1) != 0) pcm = pcm[..^1];
        lock (_lock)
        {
            _q.Enqueue(pcm);
            _bytes += pcm.Length;
            while (_bytes > MostMs * Rate * 2 / 1000 && _q.Count > 1)
            {
                _bytes -= _q.Dequeue().Length - _headAt;
                _headAt = 0;
            }
        }
    }

    /// <summary>Up to <paramref name="bytes"/> bytes of what waits, oldest first; silence (zeros) where nothing does.</summary>
    public byte[] Take(int bytes)
    {
        var block = new byte[bytes];
        int at = 0;
        lock (_lock)
        {
            while (at < bytes && _q.Count > 0)
            {
                var head = _q.Peek();
                int n = Math.Min(head.Length - _headAt, bytes - at);
                Array.Copy(head, _headAt, block, at, n);
                at += n;
                _bytes -= n;
                _headAt += n;
                if (_headAt >= head.Length) { _q.Dequeue(); _headAt = 0; }
            }
        }
        return block;
    }

    /// <summary>A WAV file around s16le mono PCM (for a player that wants one).</summary>
    public static byte[] Wav(byte[] pcm, int rate = Rate)
    {
        var ms = new MemoryStream();
        using (var w = new BinaryWriter(ms, Encoding.ASCII, leaveOpen: true))
        {
            w.Write(Encoding.ASCII.GetBytes("RIFF")); w.Write(36 + pcm.Length); w.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
            w.Write(16); w.Write((short)1); w.Write((short)1); w.Write(rate); w.Write(rate * 2); w.Write((short)2); w.Write((short)16);
            w.Write(Encoding.ASCII.GetBytes("data")); w.Write(pcm.Length); w.Write(pcm);
        }
        return ms.ToArray();
    }
}

public static partial class ProtocolParser
{
    public const int MaxAudioSounds = 300;
    public const int MaxAudioGateways = 32;
    public const int MaxAudioChunks = 16;

    internal static AudioPermissions AudioPerms(JsonElement root)
    {
        if (!root.TryGetProperty("audio", out var o) || o.ValueKind != JsonValueKind.Object) return AudioPermissions.None;
        return new AudioPermissions(Bool(o, "play") == true, Bool(o, "siren") == true, Bool(o, "listen") == true,
            Bool(o, "on") == true, Bool(o, "ready") == true) { Offered = true };
    }

    /// <summary>GET audio: the sounds and the gateways, each field checked; one that makes no sense is left out.</summary>
    public static AudioList AudioList(JsonElement root)
    {
        AudioPermissions allowed = AudioPermissions.None with { Offered = true };
        if (root.TryGetProperty("allowed", out var al) && al.ValueKind == JsonValueKind.Object)
            allowed = new AudioPermissions(Bool(al, "play") == true, Bool(al, "siren") == true, Bool(al, "listen") == true, true, true) { Offered = true };
        var sounds = new List<AudioSound>();
        if (root.TryGetProperty("sounds", out var sa) && sa.ValueKind == JsonValueKind.Array)
            foreach (var e in sa.EnumerateArray())
            {
                if (sounds.Count >= MaxAudioSounds) break;
                if (e.ValueKind != JsonValueKind.Object) continue;
                string id = Str(e, "id", 42, clean: false);
                if (!AudioIds.IsSound(id)) continue;
                sounds.Add(new AudioSound(id, Str(e, "name", 60) is { Length: > 0 } n ? n : id, Math.Clamp(Int(e, "len_ms") ?? 0, 0, 86400000),
                    Bool(e, "builtin") == true));
            }
        var gws = new List<AudioGateway>();
        if (root.TryGetProperty("gateways", out var ga) && ga.ValueKind == JsonValueKind.Array)
            foreach (var e in ga.EnumerateArray())
            {
                if (gws.Count >= MaxAudioGateways) break;
                if (e.ValueKind != JsonValueKind.Object) continue;
                string id = Str(e, "id", 12, clean: false);
                if (!AudioIds.IsGateway(id)) continue;
                gws.Add(new AudioGateway(id, Str(e, "name", 60) is { Length: > 0 } n ? n : id, Bool(e, "out") != false, Bool(e, "online") == true));
            }
        return new AudioList(allowed, sounds, gws, Bool(root, "siren") == true);
    }

    /// <summary>GET audio-live: the pieces, each BASE64 of s16le mono checked; at most <see cref="MaxAudioChunks"/>.</summary>
    public static AudioLiveBatch AudioLive(JsonElement root)
    {
        var chunks = new List<byte[]>();
        if (root.TryGetProperty("chunks", out var ca) && ca.ValueKind == JsonValueKind.Array)
            foreach (var e in ca.EnumerateArray())
            {
                if (chunks.Count >= MaxAudioChunks) break;
                if (e.ValueKind != JsonValueKind.Object || !e.TryGetProperty("pcm", out var p) || p.ValueKind != JsonValueKind.String) continue;
                try
                {
                    var b = Convert.FromBase64String(p.GetString() ?? "");
                    if (b.Length is > 0 and <= 32768) chunks.Add(b);
                }
                catch (FormatException) { }
            }
        double? level = root.TryGetProperty("level", out var lv) && lv.ValueKind == JsonValueKind.Number && lv.TryGetDouble(out double d)
            && double.IsFinite(d) ? Math.Clamp(d, -120, 0) : null;
        return new AudioLiveBatch(Bool(root, "idle") == true, Math.Max(0, Long(root, "n") ?? 0), Int(root, "rate") ?? AudioLiveBuffer.Rate,
            chunks, level);
    }
}

public sealed partial class ZigmonClient
{
    /// <summary>A long poll of audio-live waits up to 8 s in ZIGMon; the relay gives up at 25 s.</summary>
    public static readonly TimeSpan AudioTimeout = TimeSpan.FromSeconds(30);

    /// <summary>GET audio: the sounds, the outputs and inputs (needs audio.play, siren or listen).</summary>
    public async Task<AudioList> GetAudioAsync(CancellationToken cancellationToken)
    {
        using var doc = await GetAsync(Address.Endpoint("audio"), RequestTimeout, cancellationToken).ConfigureAwait(false);
        return ProtocolParser.AudioList(doc.RootElement);
    }

    /// <summary>GET audio-live?gw=&amp;after=: what a gateway hears after piece <paramref name="after"/> (needs audio.listen).</summary>
    public async Task<AudioLiveBatch> GetAudioLiveAsync(string gateway, long after, CancellationToken cancellationToken)
    {
        if (!AudioIds.IsGateway(gateway)) throw new ArgumentException("not a gateway id", nameof(gateway));
        string q = "gw=" + gateway + "&after=" + FormatInvariant.I(Math.Max(0, after));
        using var doc = await GetAsync(Address.Endpoint("audio-live", q), AudioTimeout, cancellationToken).ConfigureAwait(false);
        return ProtocolParser.AudioLive(doc.RootElement);
    }

    public Task<AudioResult> PlaySoundAsync(string sound, IReadOnlyList<string>? gateways, CancellationToken cancellationToken) =>
        AudioDoAsync("play", w =>
        {
            w.WriteString("sound", sound);
            WriteGateways(w, gateways);
        }, AudioIds.IsSound(sound) ? null : "Choose a sound first.", cancellationToken);

    public Task<AudioResult> StopSoundAsync(CancellationToken cancellationToken) =>
        AudioDoAsync("stop", w => w.WriteString("gateways", "*"), null, cancellationToken);

    public Task<AudioResult> SirenAsync(bool on, CancellationToken cancellationToken) =>
        AudioDoAsync("siren", w => w.WriteBoolean("on", on), null, cancellationToken);

    public Task<AudioResult> StopListeningAsync(string gateway, CancellationToken cancellationToken) =>
        AudioDoAsync("listen_stop", w => w.WriteString("gw", gateway), AudioIds.IsGateway(gateway) ? null : "Choose a gateway first.",
            cancellationToken);

    private static void WriteGateways(Utf8JsonWriter w, IReadOnlyList<string>? gateways)
    {
        var ids = (gateways ?? Array.Empty<string>()).Where(AudioIds.IsGateway).Distinct().Take(16).ToList();
        if (ids.Count == 0) { w.WriteString("gateways", "*"); return; }
        w.WriteStartArray("gateways");
        foreach (var g in ids) w.WriteStringValue(g);
        w.WriteEndArray();
    }

    /// <summary>POST audio-do: ZIGMon's refusals come back as a result that is not Ok, in its words.</summary>
    private async Task<AudioResult> AudioDoAsync(string action, Action<Utf8JsonWriter> fill, string? invalid, CancellationToken cancellationToken)
    {
        if (invalid is not null) return new AudioResult(false, invalid);
        var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms))
        {
            w.WriteStartObject();
            w.WriteString("action", action);
            fill(w);
            w.WriteEndObject();
        }
        byte[] body;
        try
        {
            body = await FetchAsync(Address.Endpoint("audio-do"), RequestTimeout, "application/json", MaxErrorBytes, cancellationToken,
                HttpMethod.Post, ms.ToArray(), refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return new AudioResult(false, Sentence(r.Words));
        }
        if (body.Length == 0) return new AudioResult(false, "ZIGMon answered with nothing.");
        using var doc = ProtocolParser.ParseDocument(body);
        var root = doc.RootElement;
        bool siren = root.TryGetProperty("siren", out var s) && s.ValueKind == JsonValueKind.True;
        if (!ProtocolParser.IsOk(root)) return new AudioResult(false, Sentence(_key.Scrub(ProtocolParser.ErrorText(root) ?? "ZIGMon did not do it.")), siren);
        return new AudioResult(true, action switch { "play" => "Playing.", "stop" => "Stopped.", "siren" => siren ? "The siren sounds." : "The siren stopped.",
            _ => "Stopped listening." }, siren);
    }
}
