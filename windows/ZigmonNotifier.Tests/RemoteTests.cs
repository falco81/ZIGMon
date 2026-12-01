using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>(1.4.4) The TV remote: ZIGMon's answers read, the presses and texts sent, and the input logic.</summary>
public class RemoteApiTests
{
    // a GET tv answer as ZIGMon 5.62 gives it (test/review562_tvremote_app.py checks the server's side)
    internal const string ListJson = """
    {"ok": true, "allowed": {"control": true, "text": true}, "devices": [
      {"id": "tv:0a1b2c3d4e5f", "name": "Living room TV", "kind": "tv", "brand": "samsung", "brand_word": "Samsung TV",
       "model": "QE55", "power": "on", "on": true, "app": "Netflix", "connected": true, "route": "fallback",
       "bluetooth": {"name": "Living room TV", "connected": true, "present": true, "via_word": "over the network, Bluetooth as the fallback"},
       "caps": {"keys": ["KEY_POWER", "KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_ENTER", "KEY_RETURN", "KEY_HOME", "KEY_PLAY",
                         "KEY_PAUSE", "KEY_FF", "KEY_REWIND", "KEY_BACKSPACE", "KEY_1", "rm -rf", 7, "KEY_lower"],
                "numbers": true, "colours": true, "channels": true, "mute": true, "volume": true, "volume_level": false,
                "playpause": false, "power": true, "wake": "wol", "can_wake": true, "apps": true, "text": true,
                "text_ascii": false, "text_live": false, "backspace": true, "back_word": "Back", "ok_word": "OK"},
       "apps": [{"id": "3201907018807", "name": "Netflix", "fav": true}, {"id": "bad id", "name": "x"}, {"id": "111299001912", "name": "YouTube", "fav": false}],
       "note": ""},
      {"id": "remote:c0ffee654321:c3d901", "name": "Office PC", "kind": "remote", "brand": "remote", "brand_word": "Bluetooth remote",
       "model": "on Hall", "power": "unknown", "on": null, "app": "", "connected": false, "state": "idle", "route": "bluetooth",
       "bluetooth": {"name": "Office PC", "connected": false, "present": true, "via_word": "over the gateway’s Bluetooth remote"},
       "caps": {"keys": ["KEY_UP", "KEY_PLAYPAUSE", "KEY_NEXT", "KEY_PREV", "KEY_BACKSPACE", "KEY_TAB"], "numbers": true, "colours": false,
                "channels": true, "mute": true, "volume": true, "playpause": true, "power": true, "wake": "none", "apps": false,
                "text": true, "text_ascii": true, "text_live": true, "backspace": true},
       "apps": [], "note": "another host holds the gateway’s Bluetooth link"},
      {"id": "tv:NOT-AN-ID", "name": "Bad"},
      {"id": "tv:0a1b2c3d4e5f", "name": "Twice"},
      "not an object"
    ]}
    """;

    private static (ZigmonClient Client, RemoteFake Fake) Client()
    {
        var fake = new RemoteFake();
        return (new ZigmonClient(K.Address, K.Good, fake), fake);
    }

    [Fact]
    public void HelloSaysWhatTheKeyMayDoWithTheTvs()
    {
        HelloInfo Hello(string tv) =>
            ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.62.0\",\"house\":\"h\","
                + "\"boot\":\"ab\",\"seq\":1" + tv + "}").RootElement);
        var old = Hello("");
        Assert.Same(RemotePermissions.None, old.Remote);
        Assert.False(old.Remote.Offered);
        Assert.Contains("older than 5.62", old.Remote.LockedReason());

        var off = Hello(",\"tv\":{\"control\":false,\"text\":false,\"ready\":false}");
        Assert.True(off.Remote.Offered);
        Assert.False(off.Remote.Control);
        Assert.Contains("switch on \"TV remote\"", off.Remote.LockedReason());

        var keys = Hello(",\"tv\":{\"control\":true,\"text\":false,\"ready\":true}");
        Assert.Null(keys.Remote.LockedReason());
        Assert.Contains("type text", keys.Remote.TextLockedReason());

        // typing implies the remote, as ZIGMon says
        var text = Hello(",\"tv\":{\"control\":false,\"text\":true,\"ready\":true}");
        Assert.True(text.Remote.Control && text.Remote.Text);
        Assert.Null(text.Remote.TextLockedReason());
        Assert.False(Hello(",\"tv\":{\"control\":\"yes\"}").Remote.Control);
    }

    [Fact]
    public void TheListIsReadFieldByField()
    {
        var list = ProtocolParser.RemoteList(JsonDocument.Parse(ListJson).RootElement);
        Assert.True(list.Text);
        Assert.Equal(new[] { "tv:0a1b2c3d4e5f", "remote:c0ffee654321:c3d901" }, list.Devices.Select(d => d.Id));
        var tv = list.Devices[0];
        Assert.False(tv.IsRemote);
        Assert.Equal("On · Netflix · Bluetooth ready", tv.StateText);
        Assert.Equal(RemoteDot.On, tv.Dot);
        Assert.Equal("over the network, Bluetooth as the fallback", tv.RouteWords);
        Assert.DoesNotContain("rm -rf", tv.Caps.Keys);
        Assert.DoesNotContain("KEY_lower", tv.Caps.Keys);
        Assert.True(tv.Caps.Has(RemoteKeys.Backspace));
        Assert.Equal(new[] { "3201907018807", "111299001912" }, tv.Apps.Select(a => a.Id));
        Assert.True(tv.Apps[0].Favourite);
        Assert.False(tv.Caps.TextLive);
        var pc = list.Devices[1];
        Assert.True(pc.IsRemote);
        Assert.Equal(RemoteDot.Idle, pc.Dot);
        Assert.StartsWith("Bluetooth remote · another host", pc.StateText);
        Assert.True(pc.Caps.TextLive && pc.Caps.TextAscii && !pc.Caps.Apps);
        Assert.Equal("Back", pc.Caps.BackWord); // missing: the default

        Assert.Empty(ProtocolParser.RemoteList(JsonDocument.Parse("{\"ok\":true}").RootElement).Devices);
    }

    [Theory]
    [InlineData("tv:0a1b2c3d4e5f", true)]
    [InlineData("remote:c0ffee654321:c3d901", true)]
    [InlineData("remote:c0ffee654321:C3D901", false)]
    [InlineData("remote:c0ffee654321", false)]
    [InlineData("tv:0a1b2c3d4e5", false)]
    [InlineData("tv:0a1b2c3d4e5f/../x", false)]
    [InlineData("esp:c0ffee654321:blehid.c3d901", false)]
    [InlineData("", false)]
    [InlineData(null, false)]
    public void IdsAreChecked(string? id, bool ok) => Assert.Equal(ok, RemoteIds.IsValid(id));

    [Fact]
    public async Task TheListAndAPressGoToTheirRoadsWithTheKeyInItsHeader()
    {
        var (c, fake) = Client();
        using var owned = c;
        var list = await c.GetRemotesAsync(CancellationToken.None);
        Assert.Equal(2, list.Devices.Count);
        var r = await c.SendRemoteAsync("tv:0a1b2c3d4e5f", RemoteCommand.Key(RemoteKeys.VolUp), CancellationToken.None);
        Assert.True(r.Ok);
        Assert.Equal("Living room TV: Volume up", r.Message);
        Assert.Equal("on", r.Power);
        Assert.Equal(new[] { "GET do=tv", "POST do=tv-do" }, fake.Seen.Select(s => s.Method + " " + s.Do));
        Assert.All(fake.Seen, s => Assert.Equal(FakeZigmon.GoodKey, s.Key));
        Assert.All(fake.Seen, s => Assert.DoesNotContain("zmn_", s.Uri)); // never in the address
        using var body = JsonDocument.Parse(fake.Seen[1].Body);
        Assert.Equal("tv:0a1b2c3d4e5f", body.RootElement.GetProperty("id").GetString());
        Assert.Equal("key", body.RootElement.GetProperty("action").GetString());
        Assert.Equal("KEY_VOLUP", body.RootElement.GetProperty("value").GetString());
        Assert.False(body.RootElement.TryGetProperty("enter", out _));
    }

    [Fact]
    public async Task ATextIsSentCleanedAndNeverComesBackInWords()
    {
        var (c, fake) = Client();
        using var owned = c;
        const string secret = "Hunter2-pass!word";
        fake.Answer = (_, _) => (409, "{\"ok\":false,\"error\":\"Living room TV is not reachable (" + secret + ")\"}"); // a relay that echoes
        var r = await c.SendRemoteAsync("tv:0a1b2c3d4e5f", RemoteCommand.Type(secret + "\r\n\tx\u0007", enter: true), CancellationToken.None);
        Assert.False(r.Ok);
        Assert.Equal(409, r.Status);
        Assert.DoesNotContain(secret, r.Message);
        Assert.DoesNotContain(secret, RemoteCommand.Type(secret).ToString());
        Assert.Equal("text(17 characters)", RemoteCommand.Type(secret).ToString());
        using var body = JsonDocument.Parse(fake.Seen[0].Body);
        Assert.Equal(secret + "  x", body.RootElement.GetProperty("value").GetString());
        Assert.True(body.RootElement.GetProperty("enter").GetBoolean());

        // what ZIGMon refuses before anything is sent
        int before = fake.Seen.Count;
        Assert.Equal(400, (await c.SendRemoteAsync("tv:0a1b2c3d4e5f", RemoteCommand.Type(new string('x', 201)), CancellationToken.None)).Status);
        Assert.Equal(400, (await c.SendRemoteAsync("tv:0a1b2c3d4e5f", RemoteCommand.Type("\u0001\r"), CancellationToken.None)).Status);
        Assert.Equal(400, (await c.SendRemoteAsync("tv:../../etc", RemoteCommand.Key(RemoteKeys.Up), CancellationToken.None)).Status);
        Assert.Equal(400, (await c.SendRemoteAsync("tv:0a1b2c3d4e5f", new RemoteCommand("dance", "x"), CancellationToken.None)).Status);
        Assert.Equal(before, fake.Seen.Count);
    }

    [Theory]
    [InlineData(403, true, false)]
    [InlineData(429, false, true)]
    [InlineData(404, false, false)]
    [InlineData(400, false, false)]
    public async Task RefusalsAreAnswersInZigmonsWords(int status, bool notAllowed, bool limited)
    {
        var (c, fake) = Client();
        using var owned = c;
        fake.Answer = (_, _) => (status, "{\"ok\":false,\"error\":\"no, because " + status + "\"}");
        var r = await c.SendRemoteAsync("tv:0a1b2c3d4e5f", RemoteCommand.Key(RemoteKeys.Up), CancellationToken.None);
        Assert.False(r.Ok);
        Assert.Equal(status, r.Status);
        Assert.Equal(notAllowed, r.NotAllowed);
        Assert.Equal(limited, r.RateLimited);
        Assert.Equal("No, because " + status + ".", r.Message);
    }

    [Fact]
    public async Task AWrongKeyStillThrows()
    {
        var (c, fake) = Client();
        using var owned = c;
        fake.Answer = (_, _) => (401, "{\"ok\":false,\"error\":\"not known\"}");
        var e = await Assert.ThrowsAsync<ZigmonException>(() => c.SendRemoteAsync("tv:0a1b2c3d4e5f", RemoteCommand.Key(RemoteKeys.Up), CancellationToken.None));
        Assert.Equal(ZigmonErrorKind.Unauthorized, e.Kind);
        fake.Answer = (_, _) => (403, "{\"ok\":false,\"error\":\"This desktop app may not use the TVs\"}");
        var g = await Assert.ThrowsAsync<ZigmonException>(() => c.GetRemotesAsync(CancellationToken.None));
        Assert.Equal(403, g.Status);
    }

    [Fact]
    public void TheEndpointsAreTheRelaysRoads()
    {
        Assert.Equal("https://zigmon.example.net/index.php?api=notifier&do=tv", K.Address.Endpoint("tv").ToString());
        Assert.Equal("https://zigmon.example.net/index.php?api=notifier&do=tv-do", K.Address.Endpoint("tv-do").ToString());
    }

    [Fact]
    public void ALongTextGoesInPieces()
    {
        var pieces = RemoteText.Pieces(new string('a', 450));
        Assert.Equal(new[] { 200, 200, 50 }, pieces.Select(p => p.Length));
        Assert.True(RemoteText.IsAscii("Hello, world! ~"));
        Assert.False(RemoteText.IsAscii("Příliš"));
    }
}

/// <summary>An in-memory relay for the remote's two roads.</summary>
internal sealed class RemoteFake : HttpMessageHandler
{
    public sealed record Seen1(string Method, string Do, string Uri, string Key, string Body);
    public List<Seen1> Seen { get; } = new();
    public Func<string, string, (int Status, string Body)>? Answer { get; set; }

    protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
    {
        string body = request.Content is null ? "" : await request.Content.ReadAsStringAsync(ct);
        string query = request.RequestUri!.Query;
        string what = query.Contains("do=tv-do", StringComparison.Ordinal) ? "do=tv-do" : query.Contains("do=tv", StringComparison.Ordinal) ? "do=tv" : query;
        string key = request.Headers.TryGetValues(AppInfo.KeyHeader, out var v) ? v.First() : "";
        lock (Seen) Seen.Add(new Seen1(request.Method.Method, what, request.RequestUri.ToString(), key, body));
        var (status, json) = Answer?.Invoke(what, body) ?? (what == "do=tv" ? (200, RemoteApiTests.ListJson)
            : (200, "{\"ok\":true,\"said\":\"Living room TV: Volume up\",\"state\":{\"power\":\"on\",\"app\":\"\"}}"));
        return FakeZigmon.Json(status, json);
    }
}

public class RemoteKeyMapTests
{
    private static readonly RemoteCaps Samsung = new(new[] { "KEY_UP", "KEY_PLAY", "KEY_PAUSE", "KEY_EXIT", "KEY_INFO", "KEY_GUIDE" },
        Numbers: true, Colours: true, Channels: true, Mute: true, Volume: true, VolumeLevel: false, PlayPause: false, Power: true,
        Wake: "wol", CanWake: true, Apps: true, Text: true, TextAscii: false, TextLive: false, Backspace: false, BackWord: "Back", OkWord: "OK");

    private static readonly RemoteCaps Ble = Samsung with
    {
        Keys = new[] { "KEY_UP", "KEY_PLAYPAUSE", "KEY_NEXT", "KEY_PREV", "KEY_BACKSPACE", "KEY_TAB", "KEY_DELETE", "KEY_SEARCH" },
        PlayPause = true, Backspace = true, TextLive = true, TextAscii = true, Channels = false,
    };

    private static string? M(PcKey k, RemoteCaps c, bool typing = false, PcMods mods = PcMods.None) =>
        PcKeyMap.Map(k, mods, c, typing)?.ToString();

    [Fact]
    public void TheArrowsEnterAndEscAreTheRemotesOwn()
    {
        Assert.Equal("key:KEY_UP", M(PcKey.Up, Samsung));
        Assert.Equal("key:KEY_DOWN", M(PcKey.Down, Samsung));
        Assert.Equal("key:KEY_LEFT", M(PcKey.Left, Samsung));
        Assert.Equal("key:KEY_RIGHT", M(PcKey.Right, Samsung));
        Assert.Equal("key:KEY_ENTER", M(PcKey.Enter, Samsung));
        Assert.Equal("key:KEY_RETURN", M(PcKey.Escape, Samsung));
        Assert.Equal("key:KEY_RETURN", M(PcKey.BrowserBack, Samsung));
        Assert.Equal("key:KEY_HOME", M(PcKey.Home, Samsung));
        Assert.Equal("key:KEY_EXIT", M(PcKey.End, Samsung));
        Assert.Equal("key:KEY_RETURN", M(PcKey.End, Ble)); // no Exit key: Back
        Assert.Equal("key:KEY_MENU", M(PcKey.Apps, Samsung));
        Assert.Equal("key:KEY_INFO", M(PcKey.F1, Samsung));
        Assert.Null(M(PcKey.F1, Ble));
    }

    [Fact]
    public void BackspaceDeletesOnlyWhileTypingOverBluetooth()
    {
        Assert.Equal("key:KEY_RETURN", M(PcKey.Backspace, Samsung, typing: true)); // no backspace: Back
        Assert.Equal("key:KEY_RETURN", M(PcKey.Backspace, Ble, typing: false));
        Assert.Equal("key:KEY_BACKSPACE", M(PcKey.Backspace, Ble, typing: true));
        Assert.Equal("key:KEY_DELETE", M(PcKey.Delete, Ble));
        Assert.Null(M(PcKey.Delete, Samsung));
        Assert.Equal("key:KEY_TAB", M(PcKey.Tab, Ble));
        Assert.Null(M(PcKey.Tab, Samsung)); // Tab stays the PC's
    }

    [Fact]
    public void VolumeChannelsAndMedia()
    {
        foreach (var k in new[] { PcKey.VolumeUp, PcKey.Add })
            Assert.Equal("volume:up", M(k, Samsung));
        Assert.Equal("volume:down", M(PcKey.VolumeDown, Samsung));
        Assert.Equal("volume:down", M(PcKey.Subtract, Samsung));
        Assert.Null(M(PcKey.Add, Ble, typing: true)); // a letter while typing
        Assert.Equal("volume:up", M(PcKey.Up, Samsung, mods: PcMods.Ctrl));
        Assert.Equal("volume:mute", M(PcKey.VolumeMute, Samsung));
        Assert.Null(M(PcKey.VolumeMute, Samsung with { Mute = false })); // an Apple TV has no mute
        Assert.Equal("channel:up", M(PcKey.PageUp, Samsung));
        Assert.Equal("channel:down", M(PcKey.PageDown, Samsung));
        Assert.Null(M(PcKey.PageUp, Ble)); // no channels, no page key
        Assert.Equal("key:KEY_PAGEUP", M(PcKey.PageUp, Ble with { Keys = Ble.Keys.Append("KEY_PAGEUP").ToList() }));
        // a Samsung's remote has play and pause apart; a keyboard has play/pause
        Assert.Equal("key:KEY_PLAY", M(PcKey.MediaPlayPause, Samsung));
        Assert.Equal("key:KEY_PLAYPAUSE", M(PcKey.MediaPlayPause, Ble));
        Assert.Equal("key:KEY_FF", M(PcKey.MediaNext, Samsung));
        Assert.Equal("key:KEY_NEXT", M(PcKey.MediaNext, Ble));
        Assert.Equal("key:KEY_REWIND", M(PcKey.MediaPrev, Samsung));
        Assert.Equal("key:KEY_PREV", M(PcKey.MediaPrev, Ble));
        Assert.Equal("key:KEY_NEXT", M(PcKey.Right, Ble, mods: PcMods.Ctrl));
        Assert.Equal("key:KEY_STOP", M(PcKey.MediaStop, Ble));
    }

    [Fact]
    public void DigitsAndSpaceTypeWhileTypingElseTheyAreKeys()
    {
        Assert.Equal("key:KEY_7", M(PcKey.D7, Samsung));
        Assert.Equal("key:KEY_0", M(PcKey.NumPad0, Samsung));
        Assert.Null(M(PcKey.D7, Samsung, typing: true)); // the text input types it
        Assert.Null(M(PcKey.D7, Samsung with { Numbers = false }));
        Assert.Equal("key:KEY_PLAY", M(PcKey.Space, Samsung));
        Assert.Null(M(PcKey.Space, Ble, typing: true));
        Assert.Null(M(PcKey.Letter, Ble));
    }

    [Fact]
    public void AltAndWindowsCombinationsAreNeverTaken()
    {
        foreach (var k in Enum.GetValues<PcKey>())
        {
            Assert.Null(PcKeyMap.Map(k, PcMods.Alt, Ble, false));
            Assert.Null(PcKeyMap.Map(k, PcMods.Win, Ble, true));
        }
    }

    [Fact]
    public void WhatRepeatsWhenHeld()
    {
        Assert.True(RemoteCommand.Key(RemoteKeys.Up).Repeats);
        Assert.True(RemoteCommand.Volume("up").Repeats);
        Assert.True(RemoteCommand.Channel("down").Repeats);
        Assert.True(RemoteCommand.Key(RemoteKeys.Backspace).Repeats);
        Assert.False(RemoteCommand.Key(RemoteKeys.Ok).Repeats);
        Assert.False(RemoteCommand.Key(RemoteKeys.Power).Repeats);
        Assert.False(RemoteCommand.Power("toggle").Repeats);
        Assert.False(RemoteCommand.App("netflix").Repeats);
        Assert.False(RemoteCommand.Type("abc").Repeats);
        Assert.False(RemoteCommand.Volume("mute").Repeats);
    }
}

public class KeyCaptureTests
{
    private static readonly DateTimeOffset T0 = new(2026, 11, 29, 20, 0, 0, TimeSpan.Zero);
    private static readonly RemoteCaps Caps = RemoteCaps.Nothing with { Keys = new[] { "KEY_UP" }, Channels = true, Mute = true };

    private static CaptureStep Down(KeyCapture c, PcKey k, double ms = 0, PcMods mods = PcMods.None, bool repeat = false, bool typing = false) =>
        c.KeyDown(k, mods, repeat, T0.AddMilliseconds(ms), Caps, typing);

    [Fact]
    public void OffNothingIsTakenAndCtrlShiftKTurnsItOn()
    {
        var c = new KeyCapture();
        var seen = new List<bool>();
        c.Changed += seen.Add;
        Assert.Equal(CaptureStepKind.None, Down(c, PcKey.Up).Kind);
        Assert.Equal(CaptureStepKind.None, c.KeyUp(PcKey.Up, T0).Kind);
        Assert.Equal(CaptureStepKind.Started, Down(c, PcKey.K, mods: PcMods.Ctrl | PcMods.Shift).Kind);
        Assert.True(c.On);
        Assert.Equal(CaptureStepKind.Stopped, Down(c, PcKey.K, mods: PcMods.Ctrl | PcMods.Shift).Kind);
        Assert.False(c.On);
        Assert.Equal(new[] { true, false }, seen);
    }

    [Fact]
    public void ArrowsHoldAndReleaseWindowsRepeatsAreSwallowed()
    {
        var c = new KeyCapture();
        c.Set(true);
        var s = Down(c, PcKey.Up);
        Assert.Equal(CaptureStepKind.Hold, s.Kind);
        Assert.Equal("key:KEY_UP", s.Command!.ToString());
        Assert.Equal(CaptureStepKind.Swallow, Down(c, PcKey.Up, 500, repeat: true).Kind);
        Assert.Equal(CaptureStepKind.Release, c.KeyUp(PcKey.Up, T0.AddMilliseconds(900)).Kind);
        var ok = Down(c, PcKey.Enter);
        Assert.Equal(CaptureStepKind.Send, ok.Kind);
        Assert.Equal("key:KEY_ENTER", ok.Command!.ToString());
        Assert.Equal(CaptureStepKind.Swallow, c.KeyUp(PcKey.Enter, T0).Kind);
        Assert.Equal(CaptureStepKind.Swallow, Down(c, PcKey.F12).Kind); // not the remote's, but kept in the window
    }

    [Fact]
    public void EscBrieflyIsBackHeldItGivesTheKeyboardBack()
    {
        var c = new KeyCapture();
        c.Set(true);
        Assert.Equal(CaptureStepKind.Swallow, Down(c, PcKey.Escape).Kind);
        var up = c.KeyUp(PcKey.Escape, T0.AddMilliseconds(200));
        Assert.Equal(CaptureStepKind.Send, up.Kind);
        Assert.Equal("key:KEY_RETURN", up.Command!.ToString());
        Assert.True(c.On);

        // held: Windows' repeats bring it to an end...
        Down(c, PcKey.Escape, 1000);
        Assert.Equal(CaptureStepKind.Swallow, Down(c, PcKey.Escape, 1500, repeat: true).Kind);
        Assert.Equal(CaptureStepKind.Stopped, Down(c, PcKey.Escape, 1000 + KeyCapture.EscHold.TotalMilliseconds, repeat: true).Kind);
        Assert.False(c.On);
        Assert.Equal(CaptureStepKind.None, c.KeyUp(PcKey.Escape, T0.AddSeconds(3)).Kind); // and the let-go is not a Back

        // ...and so does the window's timer, without them
        c.Set(true);
        Down(c, PcKey.Escape, 0);
        Assert.Equal(CaptureStepKind.Swallow, c.Tick(T0.AddMilliseconds(400)).Kind);
        Assert.Equal(TimeSpan.FromMilliseconds(400), c.EscHeldFor(T0.AddMilliseconds(400)));
        Assert.Equal(CaptureStepKind.Stopped, c.Tick(T0.AddMilliseconds(950)).Kind);
        Assert.False(c.On);
        Assert.Null(c.EscHeldFor(T0.AddSeconds(2)));
    }

    [Fact]
    public void AltCombinationsPassCtrlVPastes()
    {
        var c = new KeyCapture();
        c.Set(true);
        Assert.Equal(CaptureStepKind.None, Down(c, PcKey.F4, mods: PcMods.Alt).Kind); // Alt + F4 closes the window
        Assert.Equal(CaptureStepKind.None, Down(c, PcKey.Tab, mods: PcMods.Alt).Kind);
        Assert.Equal(CaptureStepKind.Paste, Down(c, PcKey.V, mods: PcMods.Ctrl).Kind);
        Assert.Equal(CaptureStepKind.Swallow, Down(c, PcKey.V, mods: PcMods.Ctrl, repeat: true).Kind);
        // typing: a letter's key is left to Windows, which makes it the layout's own letter (the text input sends it)
        foreach (var k in new[] { PcKey.D5, PcKey.Letter, PcKey.Space, PcKey.Other, PcKey.Add, PcKey.V, PcKey.NumPad3 })
            Assert.Equal(CaptureStepKind.None, Down(c, k, typing: true).Kind);
        Assert.Equal(CaptureStepKind.Swallow, Down(c, PcKey.Letter).Kind); // not typing: kept from the window
        Assert.Equal(CaptureStepKind.Send, Down(c, PcKey.Space).Kind);    // play / pause
        Assert.Equal(CaptureStepKind.Hold, Down(c, PcKey.Add).Kind);      // the volume
    }

    [Fact]
    public void LosingTheFocusLetsGoOfWhatIsHeld()
    {
        var c = new KeyCapture();
        c.Set(true);
        Down(c, PcKey.PageUp);
        Assert.True(c.LostFocus());
        Assert.False(c.LostFocus());
        Assert.Equal(CaptureStepKind.Swallow, c.KeyUp(PcKey.PageUp, T0).Kind);
        Assert.True(c.On); // the keyboard goes to the TV again once the window has the focus
    }
}

public class HoldRepeaterTests
{
    private sealed class FakeTimer : IRepeatTimer
    {
        public Action? Tick;
        public TimeSpan First, Every;
        public int Starts, Stops;
        public void Start(TimeSpan first, TimeSpan every, Action tick) { First = first; Every = every; Tick = tick; Starts++; }
        public void Stop() { Tick = null; Stops++; }
    }

    private DateTimeOffset _now = new(2026, 11, 29, 20, 0, 0, TimeSpan.Zero);
    private readonly List<string> _sent = new();
    private TaskCompletionSource<bool>? _slow;
    private bool _answer = true;

    private HoldRepeater Make(FakeTimer t) => new(cmd =>
    {
        _sent.Add(cmd.ToString());
        return _slow?.Task ?? Task.FromResult(_answer);
    }, t, () => _now);

    [Fact]
    public void OnceForWhatDoesNotRepeat()
    {
        var t = new FakeTimer();
        var r = Make(t);
        r.Press(RemoteCommand.Key(RemoteKeys.Ok));
        Assert.Equal(new[] { "key:KEY_ENTER" }, _sent);
        Assert.Equal(0, t.Starts);
        Assert.Null(r.Held);
    }

    [Fact]
    public void HeldItRepeatsAtItsPaceUntilLetGo()
    {
        var t = new FakeTimer();
        var r = Make(t);
        r.Press(RemoteCommand.Volume("up"));
        Assert.Equal(new[] { "volume:up" }, _sent);
        Assert.Equal(HoldRepeater.FirstDelay, t.First);
        Assert.Equal(HoldRepeater.Every, t.Every);
        Assert.True(HoldRepeater.FirstDelay >= TimeSpan.FromMilliseconds(300) && HoldRepeater.Every >= TimeSpan.FromMilliseconds(1000.0 / 10));
        for (int i = 0; i < 5; i++) { _now += HoldRepeater.Every; t.Tick!(); }
        Assert.Equal(6, _sent.Count);
        Assert.Equal(5, r.Repeats);
        r.Release();
        Assert.Null(t.Tick);
        Assert.Null(r.Held);
        Assert.Equal(1, t.Stops);
    }

    [Fact]
    public void ATickWaitsForTheLastPressStillOnItsWay()
    {
        var t = new FakeTimer();
        var r = Make(t);
        _slow = new TaskCompletionSource<bool>();
        r.Press(RemoteCommand.Key(RemoteKeys.Down));
        var tick = t.Tick!;
        tick();
        tick();
        Assert.Single(_sent); // ZIGMon has not answered: no queue of presses
        _slow.SetResult(true);
        _slow = null;
        tick();
        Assert.Equal(2, _sent.Count);
    }

    [Fact]
    public void ARefusalOrALostLetGoEndsTheHold()
    {
        var t = new FakeTimer();
        var r = Make(t);
        r.Press(RemoteCommand.Key(RemoteKeys.Up));
        _now += HoldRepeater.Longest + TimeSpan.FromSeconds(1);
        t.Tick!();
        Assert.Null(r.Held);
        Assert.Single(_sent);

        _answer = false;
        r.Press(RemoteCommand.Key(RemoteKeys.Left));
        Assert.Null(r.Held); // refused at once: nothing more is sent
    }

    [Fact]
    public void ANewPressLetsGoOfTheOldOne()
    {
        var t = new FakeTimer();
        var r = Make(t);
        r.Press(RemoteCommand.Key(RemoteKeys.Up));
        var old = t.Tick!;
        r.Press(RemoteCommand.Key(RemoteKeys.Down));
        old(); // the old hold's tick, late: nothing
        Assert.Equal(new[] { "key:KEY_UP", "key:KEY_DOWN" }, _sent);
        Assert.Equal("key:KEY_DOWN", r.Held!.ToString());
    }
}

public class LiveTypingTests
{
    [Fact]
    public void WhatIsAddedIsTyped()
    {
        var s = LiveTyping.Next("", "net", backspace: true, spacesAtEnd: true);
        Assert.Equal((0, "net", "net"), (s.Deletes, s.Insert, s.Sent));
        s = LiveTyping.Next("net", "netflix", true, true);
        Assert.Equal((0, "flix", "netflix"), (s.Deletes, s.Insert, s.Sent));
        Assert.True(LiveTyping.Next("netflix", "netflix", true, true).Nothing);
    }

    [Fact]
    public void WhatIsTakenAwayIsDeletedWhereTheTvCan()
    {
        var s = LiveTyping.Next("netflix", "netf", backspace: true, spacesAtEnd: true);
        Assert.Equal((3, "", "netf"), (s.Deletes, s.Insert, s.Sent));
        s = LiveTyping.Next("cat", "cut", true, true);
        Assert.Equal((2, "ut", "cut"), (s.Deletes, s.Insert, s.Sent));
        var lg = LiveTyping.Next("netflix", "netf", backspace: false, spacesAtEnd: false);
        Assert.True(lg.OutOfStep);
        Assert.Equal("netflix", lg.Sent);
        // a lot to delete: a step at a time
        var many = LiveTyping.Next(new string('a', 100), "", true, true);
        Assert.Equal(LiveTyping.MostDeletes, many.Deletes);
        Assert.Equal(new string('a', 40), many.Sent);
    }

    [Fact]
    public void SpacesAtTheEndWaitWhereZigmonTrimsThem()
    {
        var s = LiveTyping.Next("star", "star wars ", backspace: false, spacesAtEnd: false);
        Assert.Equal(" wars", s.Insert);
        Assert.Equal("star wars", s.Sent);
        s = LiveTyping.Next("star", "star ", false, false);
        Assert.True(s.Nothing);
        s = LiveTyping.Next("star", "star ", true, true); // a keyboard types the space
        Assert.Equal(" ", s.Insert);
    }

    [Fact]
    public void AStepIsAtMostWhatZigmonTakes()
    {
        var s = LiveTyping.Next("", new string('b', 450) + "\n", true, true);
        Assert.Equal(RemoteText.Most, s.Insert.Length);
        Assert.Equal(RemoteText.Most, s.Sent.Length);
    }

    [Fact]
    public void TheTypingBufferGathersAndHoldsBackSpaces()
    {
        var b = new TypingBuffer();
        b.Add("hel");
        b.Add("lo ");
        Assert.Equal("hello", b.Take(spacesAtEnd: false));
        Assert.Equal(1, b.Length); // the space waits for the next letter
        b.Add("x");
        Assert.Equal(" x", b.Take(false));
        b.Add("ab");
        Assert.True(b.Backspace());
        Assert.True(b.Backspace());
        Assert.False(b.Backspace()); // nothing left here: the TV's own letter goes
        b.Add("y  ");
        Assert.Equal("y  ", b.Take(spacesAtEnd: true));
        b.Add("  ");
        Assert.Equal("", b.Take(false, final: true));
        Assert.Equal(0, b.Length);
        b.Add(new string('z', 250));
        Assert.Equal(RemoteText.Most, b.Take(true).Length);
        Assert.Equal(50, b.Take(true).Length);
    }
}

public class RemoteSettingsTests
{
    [Fact]
    public void TheWheelTurnsInNotches()
    {
        var w = new WheelAccumulator();
        Assert.Equal(1, w.Add(120));
        Assert.Equal(-2, w.Add(-240));
        Assert.Equal(0, w.Add(40));
        Assert.Equal(0, w.Add(40));
        Assert.Equal(1, w.Add(40)); // a touchpad's bits add up
        Assert.Equal(0, w.Add(-60)); // the other way: from nothing again
        Assert.Equal(-1, w.Add(-60));
        Assert.Equal(WheelAccumulator.MostAtOnce, w.Add(120 * 50));
        var caps = RemoteCaps.Nothing with { Channels = true };
        Assert.Equal("volume:up", RemoteWheel.For(WheelMode.Volume, true, caps)!.ToString());
        Assert.Equal("channel:down", RemoteWheel.For(WheelMode.Channel, false, caps)!.ToString());
        Assert.Null(RemoteWheel.For(WheelMode.Channel, false, RemoteCaps.Nothing));
        Assert.Equal("key:KEY_UP", RemoteWheel.For(WheelMode.Arrows, true, caps)!.ToString());
        Assert.Null(RemoteWheel.For(WheelMode.Nothing, true, caps));
    }

    [Fact]
    public void DefaultsAreOffAndRubbishIsSanitized()
    {
        var s = new NotifierSettings();
        Assert.False(s.Remote.Hotkey);           // the global shortcut is off until switched on
        Assert.Equal(WheelMode.Volume, s.Remote.WheelMode);
        Assert.True(s.Remote.TypeLetters);
        Assert.False(s.Remote.Live);
        Assert.Null(s.Remote.LastDevice);
        var bad = RemoteSettings.Sanitize(new RemoteSettings { LastDevice = "tv:../x", HotkeyId = "alt+f4", Wheel = "explode", Hotkey = true });
        Assert.Null(bad.LastDevice);
        Assert.Equal(RemoteHotkeys.DefaultId, bad.HotkeyId);
        Assert.Equal("volume", bad.Wheel);
        Assert.True(bad.Hotkey);
        Assert.Equal("Ctrl + Alt + R", RemoteHotkeys.For("ctrl+alt+r").Label);
        Assert.All(RemoteHotkeys.All, h => Assert.True((h.Modifiers & (RemoteHotkeys.ModCtrl)) != 0)); // never a bare key
        Assert.Equal(RemoteHotkeys.All.Count, RemoteHotkeys.All.Select(h => h.Id).Distinct().Count());
    }

    [Fact]
    public void TheRemoteIsKeptInSettingsJson()
    {
        string dir = Path.Combine(Path.GetTempPath(), "zigmon-remote-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        try
        {
            string path = Path.Combine(dir, "settings.json");
            var store = new SettingsStore(path);
            var s = store.Load(DateTimeOffset.UtcNow);
            s.Remote.LastDevice = "remote:c0ffee654321:c3d901";
            s.Remote.Hotkey = true;
            s.Remote.HotkeyId = "ctrl+alt+t";
            s.Remote.Wheel = "channel";
            s.Remote.Live = true;
            store.Save(s);
            string json = File.ReadAllText(path);
            Assert.Contains("\"remote\"", json);
            var back = new SettingsStore(path).Load(DateTimeOffset.UtcNow);
            Assert.Equal("remote:c0ffee654321:c3d901", back.Remote.LastDevice);
            Assert.True(back.Remote.Hotkey);
            Assert.Equal("ctrl+alt+t", back.Remote.HotkeyId);
            Assert.Equal(WheelMode.Channel, back.Remote.WheelMode);
            Assert.True(back.Remote.Live);
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }

    [Fact]
    public void TheDeviceUsedLastIsChosenAgain()
    {
        var list = ProtocolParser.RemoteList(JsonDocument.Parse(RemoteApiTests.ListJson).RootElement).Devices;
        Assert.Equal("remote:c0ffee654321:c3d901", RemotePick.Choose(list, "remote:c0ffee654321:c3d901")!.Id);
        Assert.Equal("tv:0a1b2c3d4e5f", RemotePick.Choose(list, "tv:999999999999")!.Id); // gone: the first one on
        Assert.Null(RemotePick.Choose(Array.Empty<RemoteDevice>(), null));
    }

    [Fact]
    public void TheTrayOffersTheRemoteAndSaysWhenItIsLocked()
    {
        Assert.Equal(TrayAction.Remote, TrayActions.FromId("remote"));
        Assert.Equal("TV remote", TrayActions.Label(TrayAction.Remote));
        Assert.Equal(TrayAction.Nothing, new TrayClickSettings().Get(TrayGesture.MiddleClick)); // nothing chosen by itself
        var granted = new RemotePermissions(true, false, true) { Offered = true };
        var off = new RemotePermissions(false, false, false) { Offered = true };
        Assert.Equal(TrayGateKind.Connect, TrayActionGate.Decide(TrayAction.Remote, false, false, false, SmsPermissions.None, granted).Kind);
        Assert.Equal(TrayGateKind.Run, TrayActionGate.Decide(TrayAction.Remote, true, true, true, SmsPermissions.None, granted).Kind);
        var locked = TrayActionGate.Decide(TrayAction.Remote, true, true, true, SmsPermissions.None, off);
        Assert.Equal(TrayGateKind.Locked, locked.Kind);
        Assert.Contains("TV remote", locked.Why);
        Assert.Equal(TrayActionGate.NotConnected, TrayActionGate.Decide(TrayAction.Remote, true, false, true, SmsPermissions.None, off).Why);
        Assert.Equal(TrayGateKind.Locked, TrayActionGate.Decide(TrayAction.Remote, true, true, true, SmsPermissions.None).Kind); // an older ZIGMon

        var idle = new UpdateStatus(UpdateState.Idle, "");
        Assert.DoesNotContain(TrayMenuRow.Remote, TrayMenuModel.Rows(true, true, idle));
        var rows = TrayMenuModel.Rows(true, true, idle, remoteOffered: true);
        Assert.Equal(rows.ToList().IndexOf(TrayMenuRow.Contacts) + 2, rows.ToList().IndexOf(TrayMenuRow.Remote)); // (1.6.0) Windows › between them
        Assert.DoesNotContain(TrayMenuRow.Remote, TrayMenuModel.Rows(false, false, idle, remoteOffered: true));
        Assert.True(SettingsSections.IsKnown(SettingsSections.Remote));
    }
}

public class RemoteWindowTests
{
    private static readonly System.Xml.Linq.XNamespace P = "http://schemas.microsoft.com/winfx/2006/xaml/presentation";
    private static readonly System.Xml.Linq.XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";
    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);

    private static readonly RemoteCaps All = new(
        new[] { "KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_ENTER", "KEY_RETURN", "KEY_HOME", "KEY_MENU", "KEY_INFO", "KEY_SOURCE",
                "KEY_EXIT", "KEY_PLAYPAUSE", "KEY_PAUSE", "KEY_STOP", "KEY_NEXT", "KEY_PREV", "KEY_RED", "KEY_GREEN", "KEY_YELLOW", "KEY_CYAN" },
        true, true, true, true, true, false, true, true, "wol", true, true, true, false, true, true, "Back", "OK");

    [Fact]
    public void EveryButtonOfTheRemoteSendsSomething()
    {
        var doc = System.Xml.Linq.XDocument.Load(App("Views/RemoteWindow.xaml"));
        var specs = doc.Descendants(P + "Button").Select(b => (string?)b.Attribute("Tag")).OfType<string>().ToList();
        Assert.True(specs.Count >= 25, "the remote has " + specs.Count + " keys");
        foreach (var s in specs)
        {
            var (cmd, enabled) = RemoteButtons.Resolve(s, All);
            Assert.True(cmd is not null && enabled, s + " sends nothing");
        }
        foreach (var must in new[] { "key:KEY_UP", "key:KEY_DOWN", "key:KEY_LEFT", "key:KEY_RIGHT", "key:KEY_ENTER", "key:KEY_RETURN", "key:KEY_HOME",
                     "key:KEY_MENU", "volume:up", "volume:down", "volume:mute", "channel:up", "channel:down", "media:playpause", "media:next",
                     "media:prev", "power:toggle" })
            Assert.Contains(must, specs);
        // every key has a name a screen reader says
        foreach (var b in doc.Descendants(P + "Button").Where(b => b.Attribute("Tag") is not null))
            Assert.False(string.IsNullOrEmpty((string?)b.Attribute("AutomationProperties.Name")), (string?)b.Attribute("Tag") + " has no name");
        var named = doc.Descendants().Select(e => (string?)e.Attribute(X + "Name")).OfType<string>().ToHashSet();
        foreach (var n in new[] { "DeviceBox", "TypeBox", "SecretBox", "SendButton", "PasteButton", "EnterAfter", "LiveBox", "CaptureToggle",
                     "CaptureBanner", "CaptureEdge", "ProblemBar", "LockedBar", "AppsPanel", "NumberGrid" })
            Assert.Contains(n, named);
    }

    [Fact]
    public void TheTextToTypeHasRoom()
    {
        // (1.4.4) the user: "the Type on TV field a bit bigger" - the whole card's width, a few lines, a larger font
        var doc = System.Xml.Linq.XDocument.Load(App("Views/RemoteWindow.xaml"));
        var box = doc.Descendants(P + "TextBox").Single(e => (string?)e.Attribute(X + "Name") == "TypeBox");
        Assert.Equal("4", (string?)box.Attribute("Grid.ColumnSpan"));
        Assert.True(double.Parse((string?)box.Attribute("MinHeight") ?? "0", System.Globalization.CultureInfo.InvariantCulture) >= 64, "TypeBox is low");
        Assert.True(double.Parse((string?)box.Attribute("FontSize") ?? "0", System.Globalization.CultureInfo.InvariantCulture) >= 16, "TypeBox's font is small");
        Assert.Equal("Wrap", (string?)box.Attribute("TextWrapping"));
        Assert.Equal("False", (string?)box.Attribute("AcceptsReturn"));   // Enter still sends
        var secret = doc.Descendants(P + "PasswordBox").Single(e => (string?)e.Attribute(X + "Name") == "SecretBox");
        Assert.Equal("4", (string?)secret.Attribute("Grid.ColumnSpan"));
        foreach (var n in new[] { "HideToggle", "PasteButton", "SendButton" })
        {
            var e = doc.Descendants().Single(x => (string?)x.Attribute(X + "Name") == n);
            Assert.Equal("1", (string?)e.Attribute("Grid.Row"));   // below the text, not beside it
        }
    }

    [Fact]
    public void ButtonsTheTvHasNotAreDimmed()
    {
        var samsung = All with { Keys = new[] { "KEY_UP", "KEY_PLAY", "KEY_FF", "KEY_REWIND" }, PlayPause = false, Mute = false, Channels = false };
        Assert.Equal("key:KEY_PLAY", RemoteButtons.Resolve("media:playpause", samsung).Command!.ToString());
        Assert.True(RemoteButtons.Resolve("media:playpause", samsung).Enabled);
        Assert.Equal("key:KEY_FF", RemoteButtons.Resolve("media:next", samsung).Command!.ToString());
        Assert.False(RemoteButtons.Resolve("key:KEY_SOURCE", samsung).Enabled);
        Assert.False(RemoteButtons.Resolve("volume:mute", samsung).Enabled);
        Assert.False(RemoteButtons.Resolve("channel:up", samsung).Enabled);
        Assert.True(RemoteButtons.Resolve("volume:up", samsung).Enabled);
        Assert.False(RemoteButtons.Resolve("key:KEY_UP", null).Enabled);
        foreach (var bad in new[] { "", "key:", "key:rm -rf", "volume:loud", "app:netflix", "power:sideways", "nonsense" })
            Assert.Null(RemoteButtons.Resolve(bad, All).Command);
        var pad = RemoteButtons.NumberPad(All);
        Assert.Equal(12, pad.Count);
        Assert.Equal(("0", "key:KEY_0"), pad[10]);
        Assert.Equal(("", ""), pad[9]);
        Assert.Equal(("Prev", "key:KEY_PRECH"), RemoteButtons.NumberPad(All with { Keys = new[] { "KEY_PRECH" } })[9]);
    }

    [Fact]
    public void WhatIsTypedIsNeverLogged()
    {
        string win = File.ReadAllText(App("Views/RemoteWindow.xaml.cs"));
        Assert.DoesNotContain("Log(", win);
        Assert.DoesNotContain("Debug.", win);
        string ctl = File.ReadAllText(App("AppController.cs"));
        int from = ctl.IndexOf("the TV remote: ZIGMon 5.62", StringComparison.Ordinal);
        Assert.True(from > 0);
        string part = ctl[from..ctl.IndexOf("// ---- the tray ----", from, StringComparison.Ordinal)];
        var logs = System.Text.RegularExpressions.Regex.Matches(part, @"Log\(([^;]*)\);");
        Assert.True(logs.Count >= 3);
        foreach (System.Text.RegularExpressions.Match m in logs)
        {
            string arg = m.Groups[1].Value;
            Assert.DoesNotContain(".Value", arg);
            Assert.DoesNotContain("command)", arg);
            Assert.DoesNotContain("Message", arg);
            Assert.DoesNotContain("deviceId", arg);
        }
    }

    [Fact]
    public void TheAppStaysAClientAndTheShortcutIsOffUntilChosen()
    {
        // no port is opened on this computer: the remote asks ZIGMon, as everything else does
        foreach (var dir in new[] { "ZigmonNotifier", "ZigmonNotifier.Core" })
            foreach (var f in Directory.GetFiles(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", dir), "*.cs", SearchOption.AllDirectories)
                         .Where(f => !f.Contains(Path.DirectorySeparatorChar + "obj" + Path.DirectorySeparatorChar, StringComparison.Ordinal)
                                     && !f.Contains(Path.DirectorySeparatorChar + "bin" + Path.DirectorySeparatorChar, StringComparison.Ordinal)))
            {
                string src = File.ReadAllText(f);
                foreach (var listener in new[] { "HttpListener", "TcpListener", "UdpClient", ".Bind(", ".Listen(", "WebSocketServer" })
                    Assert.False(src.Contains(listener, StringComparison.Ordinal), Path.GetFileName(f) + " has " + listener);
            }
        string ctl = File.ReadAllText(App("AppController.cs"));
        Assert.Contains("if (Settings.Remote.Hotkey) _hotkey ??= new GlobalHotkey(OnHotkey);", ctl);
        Assert.Contains("case TrayAction.Remote: ShowRemote(); break;", ctl);
        Assert.Contains("_remoteWindow?.Close();", ctl);
        Assert.Contains("_hotkey?.Dispose();", ctl);
        string hk = File.ReadAllText(App("GlobalHotkey.cs"));
        Assert.Contains("HWND_MESSAGE", hk); // a message-only window: nothing on screen, nothing on the network
        Assert.Contains("RegisterHotKey(", hk);
        Assert.DoesNotContain("SetWindowsHookEx", hk); // never a keyboard hook that sees every key
        string menu = File.ReadAllText(App("Views/TrayMenu.xaml.cs"));
        Assert.Contains("_app.RunTrayAction(TrayAction.Remote)", menu);
        Assert.Contains("remoteOffered: _app.Remote.Offered", menu);
    }
}
