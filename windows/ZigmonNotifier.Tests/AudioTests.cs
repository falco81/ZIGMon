using System;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>(ZIGMon 5.90) The gateways' audio: hello.audio, GET audio, POST audio-do, GET audio-live, and the live buffer.
/// test/review590_audio.py checks the server's side.</summary>
public class AudioApiTests
{
    internal const string ListJson = """
    {"ok": true, "allowed": {"play": true, "siren": true, "listen": false}, "siren": false,
     "sounds": [{"id": "b-siren-wail", "name": "Siren wail", "len_ms": 8000, "builtin": true},
                {"id": "u-1a2b3c4d", "name": "Dog bark", "len_ms": 3000, "builtin": false},
                {"id": "../etc/passwd", "name": "Bad"}, {"id": "b-ping"}],
     "gateways": [{"id": "a1b2c3d4e5f1", "name": "Hall gateway", "out": true, "online": true},
                  {"id": "a1b2c3d4e5f2", "name": "Lounge gateway", "out": false, "online": true},
                  {"id": "not-a-gateway", "name": "x"}]}
    """;

    private static (ZigmonClient Client, AudioFake Fake) Client()
    {
        var fake = new AudioFake();
        return (new ZigmonClient(K.Address, K.Good, fake), fake);
    }

    [Fact]
    public void HelloSaysWhatTheKeyMayDoWithTheAudio()
    {
        HelloInfo Hello(string au) =>
            ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.90.0\",\"house\":\"h\","
                + "\"boot\":\"ab\",\"seq\":1" + au + "}").RootElement);
        var old = Hello("");
        Assert.False(old.Audio.Offered);
        Assert.Contains("5.90", old.Audio.LockedReason());
        var off = Hello(",\"audio\":{\"play\":true,\"siren\":false,\"listen\":false,\"on\":false,\"ready\":false}");
        Assert.True(off.Audio.Offered && off.Audio.Play && !off.Audio.On);
        Assert.Contains("Audio tab is off", off.Audio.LockedReason());
        var none = Hello(",\"audio\":{\"play\":false,\"siren\":false,\"listen\":false,\"on\":true,\"ready\":false}");
        Assert.Contains("does not allow", none.Audio.LockedReason());
        var all = Hello(",\"audio\":{\"play\":true,\"siren\":true,\"listen\":true,\"on\":true,\"ready\":true}");
        Assert.Null(all.Audio.LockedReason());
        Assert.True(all.Audio.Ready);
        Assert.Contains(TrayMenuRow.Audio, TrayMenuModel.Rows(true, true, new UpdateStatus(UpdateState.UpToDate, ""), audioOffered: true));
        Assert.DoesNotContain(TrayMenuRow.Audio, TrayMenuModel.Rows(true, true, new UpdateStatus(UpdateState.UpToDate, "")));
    }

    [Fact]
    public void TheListIsReadAndWhatMakesNoSenseIsLeftOut()
    {
        var l = ProtocolParser.AudioList(JsonDocument.Parse(ListJson).RootElement);
        Assert.Equal(new[] { "b-siren-wail", "u-1a2b3c4d", "b-ping" }, l.Sounds.Select(s => s.Id));
        Assert.Equal("b-ping", l.Sounds[2].Name);              // no name: its id
        Assert.Equal(new[] { "a1b2c3d4e5f1", "a1b2c3d4e5f2" }, l.Gateways.Select(g => g.Id));
        Assert.False(l.Gateways[1].Out);
        Assert.True(l.Allowed.Play && l.Allowed.Siren && !l.Allowed.Listen);
    }

    [Theory]
    [InlineData("b-siren-wail", true)]
    [InlineData("u-1a2b3c4d", true)]
    [InlineData("x-1", false)]
    [InlineData("b-../x", false)]
    [InlineData(null, false)]
    public void SoundIdsAreChecked(string? id, bool ok) => Assert.Equal(ok, AudioIds.IsSound(id));

    [Fact]
    public async Task PlayStopAndTheSirenGoToTheirRoadWithTheKeyInItsHeader()
    {
        var (c, fake) = Client();
        using var owned = c;
        var list = await c.GetAudioAsync(CancellationToken.None);
        Assert.Equal(3, list.Sounds.Count);
        var r = await c.PlaySoundAsync("u-1a2b3c4d", new[] { "a1b2c3d4e5f1", "bogus" }, CancellationToken.None);
        Assert.True(r.Ok);
        var s = await c.SirenAsync(true, CancellationToken.None);
        Assert.True(s.Ok && s.Siren);
        Assert.True((await c.StopSoundAsync(CancellationToken.None)).Ok);
        Assert.Equal(new[] { "GET do=audio", "POST do=audio-do", "POST do=audio-do", "POST do=audio-do" }, fake.Seen.Select(x => x.Method + " " + x.Do));
        Assert.All(fake.Seen, x => Assert.Equal(FakeZigmon.GoodKey, x.Key));
        Assert.All(fake.Seen, x => Assert.DoesNotContain("zmn_", x.Uri));
        using var b1 = JsonDocument.Parse(fake.Seen[1].Body);
        Assert.Equal("play", b1.RootElement.GetProperty("action").GetString());
        Assert.Equal("u-1a2b3c4d", b1.RootElement.GetProperty("sound").GetString());
        Assert.Equal(new[] { "a1b2c3d4e5f1" }, b1.RootElement.GetProperty("gateways").EnumerateArray().Select(x => x.GetString()));
        using var b2 = JsonDocument.Parse(fake.Seen[2].Body);
        Assert.True(b2.RootElement.GetProperty("on").GetBoolean());
        // refused by ZIGMon: a result in its words; refused here: nothing sent
        fake.Answer = (_, _) => (403, "{\"ok\":false,\"allowed\":false,\"error\":\"This desktop app may not sound the siren\"}");
        var no = await c.SirenAsync(true, CancellationToken.None);
        Assert.False(no.Ok);
        Assert.Contains("may not sound the siren", no.Message);
        int n = fake.Seen.Count;
        Assert.False((await c.PlaySoundAsync("../x", null, CancellationToken.None)).Ok);
        Assert.Equal(n, fake.Seen.Count);
    }

    [Fact]
    public async Task LiveListeningReadsThePieces()
    {
        var (c, fake) = Client();
        using var owned = c;
        var pcm = Enumerable.Range(0, 4000).SelectMany(i => BitConverter.GetBytes((short)(i * 7))).ToArray();
        fake.Answer = (what, _) => (200, "{\"ok\":true,\"idle\":false,\"rate\":16000,\"n\":7,\"level\":-21.5,\"chunks\":[{\"n\":7,\"pcm\":\""
            + Convert.ToBase64String(pcm) + "\"},{\"n\":8,\"pcm\":\"!!not base64\"}]}");
        var b = await c.GetAudioLiveAsync("a1b2c3d4e5f2", 6, CancellationToken.None);
        Assert.False(b.Idle);
        Assert.Equal(7, b.N);
        Assert.Single(b.Chunks);
        Assert.Equal(pcm, b.Chunks[0]);
        Assert.Equal(-21.5, b.Level);
        Assert.Contains("gw=a1b2c3d4e5f2&after=6", fake.Seen[0].Uri);
        await Assert.ThrowsAsync<ArgumentException>(() => c.GetAudioLiveAsync("../x", 0, CancellationToken.None));
    }

    [Fact]
    public void TheLiveBufferStaysNearLive()
    {
        var buf = new AudioLiveBuffer();
        var one = new byte[3200];                              // 100 ms
        for (int i = 0; i < one.Length; i++) one[i] = (byte)(i % 251);
        buf.Add(one);
        Assert.Equal(100, buf.BufferedMs);
        var half = buf.Take(1600);
        Assert.Equal(one[..1600], half);
        Assert.Equal(one[1600..], buf.Take(1600));
        Assert.All(buf.Take(100), x => Assert.Equal(0, x));     // nothing waits: silence
        for (int i = 0; i < 40; i++) buf.Add(new byte[3200]);  // 4 s piled up
        Assert.True(buf.BufferedMs <= AudioLiveBuffer.MostMs);
        var wav = AudioLiveBuffer.Wav(new byte[] { 1, 0, 2, 0 });
        Assert.Equal("RIFF", System.Text.Encoding.ASCII.GetString(wav, 0, 4));
        Assert.Equal(16000, BitConverter.ToInt32(wav, 24));
        Assert.Equal(48, wav.Length);
    }
}

internal sealed class AudioFake : HttpMessageHandler
{
    public sealed record Seen1(string Method, string Do, string Uri, string Key, string Body);
    public List<Seen1> Seen { get; } = new();
    public Func<string, string, (int Status, string Body)>? Answer { get; set; }

    protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
    {
        string body = request.Content is null ? "" : await request.Content.ReadAsStringAsync(ct);
        string query = request.RequestUri!.Query;
        string what = query.Contains("do=audio-do", StringComparison.Ordinal) ? "do=audio-do"
            : query.Contains("do=audio-live", StringComparison.Ordinal) ? "do=audio-live" : query.Contains("do=audio", StringComparison.Ordinal) ? "do=audio" : query;
        string key = request.Headers.TryGetValues(AppInfo.KeyHeader, out var v) ? v.First() : "";
        lock (Seen) Seen.Add(new Seen1(request.Method.Method, what, request.RequestUri.ToString(), key, body));
        var (status, json) = Answer?.Invoke(what, body) ?? (what == "do=audio" ? (200, AudioApiTests.ListJson)
            : (200, "{\"ok\":true,\"siren\":" + (body.Contains("\"on\":true") ? "true" : "false") + "}"));
        return FakeZigmon.Json(status, json);
    }
}
