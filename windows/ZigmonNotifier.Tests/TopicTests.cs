using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>(1.4.7) The deck's URI, the toggle, the topic windows' data and what they show, and a TV's own remote.</summary>
public class TopicTests
{
    private static readonly DateTimeOffset Now = new(2026, 11, 30, 18, 0, 0, TimeSpan.Zero);

    // ---- the URI: only the fixed names, nothing else of it is used --------------------------------------

    [Theory]
    [InlineData("zigmon-notifier://toggle/security", "security")]
    [InlineData("zigmon-notifier://toggle/openings/", "openings")]
    [InlineData("ZIGMON-NOTIFIER://toggle/batteries", "batteries")]
    [InlineData("zigmon-notifier://toggle/zigbee", "zigbee")]
    [InlineData("zigmon-notifier://toggle/power", "power")]
    [InlineData("zigmon-notifier://toggle/heating", "heating")]
    public void ParsesEachTopic(string uri, string topic)
    {
        var r = DeckUri.Parse(uri);
        Assert.NotNull(r);
        Assert.Equal(topic, r!.View);
        Assert.Null(r.TvId);
        Assert.False(r.IsTv);
    }

    [Theory]
    [InlineData("zigmon-notifier://toggle/tv?id=tv:0a1b2c3d4e5f", "tv:0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f", "tv:0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv/?id=remote%3ac0ffee654321%3Ac3d901/", "remote:c0ffee654321:c3d901")]
    public void ParsesATv(string uri, string id)
    {
        var r = DeckUri.Parse(uri);
        Assert.NotNull(r);
        Assert.True(r!.IsTv);
        Assert.Equal(id, r.TvId);
    }

    [Theory]
    [InlineData(null)]
    [InlineData("")]
    [InlineData("zigmon-notifier://toggle/")]
    [InlineData("zigmon-notifier://toggle/settings")]
    [InlineData("zigmon-notifier://toggle/Security")]
    [InlineData("zigmon-notifier://toggle/security?x=1")]
    [InlineData("zigmon-notifier://toggle/security/../power")]
    [InlineData("zigmon-notifier://toggle/security#x")]
    [InlineData("zigmon-notifier://open/security")]
    [InlineData("zigmon-notifier:toggle/security")]
    [InlineData("https://toggle/security")]
    [InlineData("zigmon-notifier://toggle/security%20")]
    [InlineData("zigmon-notifier://toggle/ security")]
    [InlineData("zigmon-notifier://toggle/security\"&calc")]
    [InlineData("zigmon-notifier://toggle/tv")]
    [InlineData("zigmon-notifier://toggle/tv?id=")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv:NOT-AN-ID")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv:0a1b2c3d4e5f&x=1")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv:0a1b2c3d4e5f0")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv%2F0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv?id=..%5C..%5Cwindows")]
    [InlineData("zigmon-notifier://toggle/tv?ID=tv:0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv?id=C:\\Windows\\calc.exe")]
    [InlineData("zigmon-notifier://toggle/security\nzigmon-notifier://toggle/power")]
    [InlineData("zigmon-notifier://toggle/securityé")]
    public void RefusesAnythingElse(string? uri) => Assert.Null(DeckUri.Parse(uri));

    [Fact]
    public void RefusesTooLong() =>
        Assert.Null(DeckUri.Parse("zigmon-notifier://toggle/security" + new string('/', 200)));

    [Fact]
    public void BuildsWhatItParses()
    {
        foreach (var t in TopicNames.All) Assert.Equal(t, DeckUri.Parse(DeckUri.ForTopic(t))!.View);
        Assert.Equal("zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f", DeckUri.ForTv("tv:0a1b2c3d4e5f"));
        Assert.Equal("tv:0a1b2c3d4e5f", DeckUri.Parse(DeckUri.ForTv("tv:0a1b2c3d4e5f"))!.TvId);
        Assert.Throws<ArgumentOutOfRangeException>(() => DeckUri.ForTopic("settings"));
        Assert.Throws<ArgumentOutOfRangeException>(() => DeckUri.ForTv("tv:x"));
    }

    [Fact]
    public void ReadsTheUriFromASecondStart()
    {
        Assert.Equal("power", DeckUri.FromArgs(new[] { "--deck", "zigmon-notifier://toggle/power" })!.View);
        Assert.Null(DeckUri.FromArgs(new[] { "--deck" }));
        Assert.Null(DeckUri.FromArgs(new[] { "zigmon-notifier://toggle/power" }));
        Assert.Null(DeckUri.FromArgs(new[] { "--deck", "--updated" }));
    }

    // ---- the toggle ----------------------------------------------------------------------------------------

    [Fact]
    public void TogglesOpenFrontClose()
    {
        Assert.Equal(ToggleAction.Open, DeckToggle.Decide(open: false, visible: false, minimized: false, foreground: false));
        Assert.Equal(ToggleAction.Open, DeckToggle.Decide(open: true, visible: false, minimized: false, foreground: false));
        Assert.Equal(ToggleAction.Front, DeckToggle.Decide(open: true, visible: true, minimized: false, foreground: false));
        Assert.Equal(ToggleAction.Front, DeckToggle.Decide(open: true, visible: true, minimized: true, foreground: true));
        Assert.Equal(ToggleAction.Close, DeckToggle.Decide(open: true, visible: true, minimized: false, foreground: true));
    }

    [Fact]
    public void ATvsRemoteIsItsOwnWindow()
    {
        string a = TopicNames.TvPlacementKey("tv:0a1b2c3d4e5f"), b = TopicNames.TvPlacementKey("tv:0a1b2c3d4e60");
        Assert.NotEqual(a, b);
        Assert.Equal(a, TopicNames.TvPlacementKey("tv:0a1b2c3d4e5f"));
        Assert.All(new[] { a, b }.Concat(TopicNames.All.Select(TopicNames.PlacementKey)), k =>
        {
            Assert.True(k.All(char.IsAsciiLetterOrDigit) && k.Length <= 40, k);
        });
        // their places are kept (the settings keep only names of letters and digits)
        var kept = WindowPlacement.Sanitize(new Dictionary<string, WindowPlace>
        {
            [a] = new() { Width = 300, Height = 600 }, [TopicNames.PlacementKey("security")] = new() { Width = 700, Height = 500 },
        });
        Assert.Equal(2, kept.Count);
    }

    [Fact]
    public void FindsTheDecksTvOnlyAmongZigmonsList()
    {
        using var doc = JsonDocument.Parse(RemoteApiTests.ListJson);
        var list = ProtocolParser.RemoteList(doc.RootElement);
        var allowed = new RemotePermissions(true, false, true) { Offered = true };
        var (d, why) = DeckTv.Find(allowed, list, "tv:0a1b2c3d4e5f");
        Assert.Equal("Living room TV", d!.Name);
        Assert.Null(why);
        (d, why) = DeckTv.Find(allowed, list, "tv:ffffffffffff");
        Assert.Null(d);
        Assert.Contains("does not share", why);
        (d, why) = DeckTv.Find(allowed, list, "tv:../../x");
        Assert.Null(d);
        (d, why) = DeckTv.Find(new RemotePermissions(false, false, false) { Offered = true }, list, "tv:0a1b2c3d4e5f");
        Assert.Null(d);
        Assert.Contains("TV remote", why);
    }

    // ---- the file the plugin reads, for its keys' "open" mark --------------------------------------------

    [Fact]
    public void TellsThePluginOnlyNamesAndIds()
    {
        string json = DeckOpenFile.Write(new[] { "power", "security", "power", "../x", "Power" },
            new[] { "tv:0a1b2c3d4e5f", "tv:bad", "remote:c0ffee654321:c3d901" });
        Assert.Equal("{\"v\":1,\"topics\":[\"power\",\"security\"],\"tvs\":[\"remote:c0ffee654321:c3d901\",\"tv:0a1b2c3d4e5f\"]}", json);
        Assert.Equal("{\"v\":1,\"topics\":[],\"tvs\":[]}", DeckOpenFile.Write(Array.Empty<string>(), Array.Empty<string>()));
    }

    // ---- permissions and hello -----------------------------------------------------------------------------

    [Fact]
    public void ReadsHelloTopics()
    {
        const string hello = """{"ok": true, "api": 1, "server": "zigmon", "version": "5.63", "house": "h", "key": {"name": "k", "devices": 1}, "boot": "ab", "seq": 1, "topics": {"view": false, "ack": true, "list": ["security"]}}""";
        using var doc = JsonDocument.Parse(hello);
        var h = ProtocolParser.Hello(doc.RootElement);
        Assert.True(h.Topics.Offered);
        Assert.True(h.Topics.View);         // ack implies view
        Assert.True(h.Topics.Ack);
        Assert.Null(h.Topics.LockedReason());
        using var old = JsonDocument.Parse("""{"ok": true, "api": 1, "server": "zigmon", "version": "5.62", "house": "h", "key": {"name": "k"}, "boot": "ab", "seq": 1}""");
        var o = ProtocolParser.Hello(old.RootElement);
        Assert.False(o.Topics.Offered);
        Assert.Contains("5.63", o.Topics.LockedReason());
        Assert.Contains("Topic windows", new TopicPermissions(false, false) { Offered = true }.LockedReason());
    }

    [Fact]
    public void BuildsTheTopicEndpoints()
    {
        Assert.True(ServerAddress.TryParse("https://zigmon.example.net", out var a, out _));
        Assert.Equal("https://zigmon.example.net/index.php?api=notifier&do=topic&name=power", a!.Endpoint("topic", "name=power").AbsoluteUri);
        Assert.Contains("do=topic-ack", a.Endpoint("topic-ack").Query);
    }

    // ---- formatting ----------------------------------------------------------------------------------------

    [Fact]
    public void FormatsDurationsAndValues()
    {
        Assert.Equal("40 s", TopicFormat.Duration(TimeSpan.FromSeconds(40)));
        Assert.Equal("12 min", TopicFormat.Duration(TimeSpan.FromMinutes(12.7)));
        Assert.Equal("2 h 14 min", TopicFormat.Duration(new TimeSpan(2, 14, 30)));
        Assert.Equal("3 h", TopicFormat.Duration(TimeSpan.FromHours(3)));
        Assert.Equal("3 d 4 h", TopicFormat.Duration(new TimeSpan(3, 4, 10, 0)));
        Assert.Equal("0 s", TopicFormat.Duration(TimeSpan.FromSeconds(-5)));
        Assert.Equal("835 W", TopicFormat.Watts(835.4));
        Assert.Equal("1.84 kW", TopicFormat.Watts(1835.5));
        Assert.Equal("—", TopicFormat.Watts(null));
        Assert.Equal("—", TopicFormat.Watts(double.NaN));
        Assert.Equal("4.25 kWh", TopicFormat.Kwh(4.25));
        Assert.Equal("21.5 °C", TopicFormat.Temp(21.46));
        Assert.Equal("about 12 days left", TopicViews.ForecastWords(12));
        Assert.Equal("about 3 months left", TopicViews.ForecastWords(95));
        Assert.Equal("", TopicViews.ForecastWords(null));
    }

    // ---- each topic: read and shown ----------------------------------------------------------------------

    private static TopicSnapshot Read(string topic, string json)
    {
        using var doc = JsonDocument.Parse(json);
        return ProtocolParser.Topic(topic, doc.RootElement);
    }

    private static long T(double minutesAgo) => Now.AddMinutes(-minutesAgo).ToUnixTimeSeconds();

    [Fact]
    public void Security()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "level": "crit", "can_ack": true, "blocked": 41, "blocked_24h": 3, "guarding": true,
         "alerts": [{"id": "1a2b3c4d", "at": {{T(5)}}, "text": "Suricata: a port scan from …", "severity": "crit", "source": "suricata", "link": "#alerts/1a2b3c4d"},
                    {"id": "NOTHEX!!", "text": "a bad id"},
                    {"id": "0f0f0f0f", "at": {{T(90)}}, "text": "Water leak", "source": "x", "link": "javascript:alert(1)"}],
         "hours": [["x", null], {{string.Join(",", Enumerable.Range(1, 22).Select(i => i == 20 ? "[0,2]" : "[0,0]"))}}, [1, 1]],
         "hours_end": {{Now.AddMinutes(60).ToUnixTimeSeconds()}},
         "sources": {"suricata": 2, "sniffer": 1, "zigmon": 1}, "suricata": {"state": "online"},
         "events": [{"at": {{T(3)}}, "text": "evil twin", "level": "crit", "source": "sniffer"}, {"at": "x"}],
         "evil_twin": [{"at": {{T(3)}}, "gateway": "Hall", "text": "evil twin of \"Domov\" from …"}]}
        """;
        var d = (SecurityData)Read("security", json).Data;
        Assert.Equal(2, d.Alerts.Count);
        Assert.Equal("#alerts", d.Alerts[1].Link);          // not a dashboard fragment: the plain one
        Assert.Equal("zigmon", d.Alerts[1].Source);
        Assert.Equal(24, d.Hours.Count);
        var v = TopicViews.Security(d, Now);
        Assert.True(v.CanAck);
        Assert.Equal("2", v.Stats[0].Value);
        Assert.Equal(Tones.Crit, v.Stats[0].Tone);
        Assert.Equal("4", v.Stats[1].Value);
        Assert.Equal("1 critical · 3 warnings", v.Stats[1].Hint);
        Assert.Equal(1.0, v.Hours[20].Warn);              // the tallest
        Assert.Equal(0.5, v.Hours[23].Crit);
        Assert.Contains("1 critical, 1 warning", v.Hours[23].Tip);
        Assert.Equal("Suricata", v.Alerts[0].SourceWord);
        Assert.True(v.Alerts[0].CanAck);
        Assert.Equal("5 min ago", v.Alerts[0].When);
        Assert.Equal(new[] { 2, 1, 1 }, v.Sources.Select(s => s.Count));
        Assert.Single(v.EvilTwins);
        Assert.Equal("seen by Hall", v.EvilTwins[0].SourceWord);
        Assert.Equal("2 standing alerts", v.Summary);
    }

    [Fact]
    public void ReadsOnlySafeLinks()
    {
        Assert.Equal("#alerts/1a2b", ProtocolParser.SafeLink("#alerts/1a2b"));
        Assert.Equal("#alerts", ProtocolParser.SafeLink("https://evil.example/x"));
        Assert.Equal("#alerts", ProtocolParser.SafeLink("#alerts/<script>"));
        Assert.Equal("#alerts", ProtocolParser.SafeLink("#a?b"));
        Assert.Equal("#alerts", ProtocolParser.SafeLink(null));
    }

    [Fact]
    public void Openings()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "heating_loss": true,
         "sensors": [{"name": "Okno loznice", "room": "Ložnice", "open": true, "since": {{T(134.5)}}, "kind": "window", "online": true, "heating_loss": true},
                     {"name": "Vchodove dvere", "room": "Hala", "open": false, "since": {{T(200)}}, "kind": "door", "online": true},
                     {"name": "Balkon", "room": "Hala", "open": true, "since": {{T(4)}}, "kind": "door", "online": true},
                     {"name": "Garaz", "open": false, "kind": "gate?", "online": false},
                     {"name": "No state"}],
         "recent": [{"at": {{T(4)}}, "name": "Balkon", "room": "Hala", "open": true}, {"at": {{T(30)}}, "name": "Okno", "open": false}]}
        """;
        var d = (OpeningsData)Read("openings", json).Data;
        Assert.Equal(4, d.Sensors.Count);
        Assert.Equal("contact", d.Sensors[3].Kind);
        var v = TopicViews.Openings(d, Now);
        Assert.Equal("2", v.Stats[0].Value);
        Assert.Equal(Tones.Crit, v.Stats[0].Tone);
        Assert.Equal("2 h 14 min", v.Stats[2].Value);
        Assert.Equal("Okno loznice", v.Stats[2].Hint);
        // rooms with something open first, then by name; "Elsewhere" last
        Assert.Equal(new[] { "Hala", "Ložnice", "Elsewhere" }, v.Rooms.Select(r => r.Room));
        Assert.Equal(new[] { "Balkon", "Vchodove dvere" }, v.Rooms[0].Rows.Select(r => r.Name));
        Assert.Equal(Tones.Warn, v.Rooms[0].Rows[0].Tone);           // open 4 min
        Assert.Equal("4 min", v.Rooms[0].Rows[0].Duration);
        Assert.Equal(Tones.Ok, v.Rooms[0].Rows[1].Tone);
        Assert.Equal("closed 3 h 20 min ago", v.Rooms[0].Rows[1].Hint);
        Assert.Equal(Tones.Crit, v.Rooms[1].Rows[0].Tone);           // the heating is on in there
        Assert.Equal("Offline", v.Rooms[2].Rows[0].StateWord);
        Assert.Equal("Balkon", v.Recent[0].Name);
        Assert.True(v.Recent[0].Open);
        Assert.Equal("2 open of 4", v.Summary);
    }

    [Fact]
    public void Smoke()
    {
        // (1.10.0, ZIGMon 5.79) the detectors: alarm first, then offline, then by room; a month without a test is due
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "alarm": 1, "offline": 1, "untested": 2,
         "detectors": [{"name": "Smoke-Satna", "room": "Šatna", "state": "clear", "detects": ["smoke"], "density": 0, "density_unit": "dB/m",
                        "battery": 100, "online": true, "tested_at": {{T(60 * 24 * 3)}}, "outages": 10, "ref": "z0123456789ab"},
                       {"name": "Smoke-Kuchyne", "room": "Kuchyně", "state": "smoke", "detects": ["smoke"], "density": 0.31, "density_unit": "dB/m",
                        "battery": 64, "online": true, "tested_at": {{T(60 * 24 * 40)}}, "muted": false},
                       {"name": "Plyn-Kotel", "state": "clear", "detects": ["gas", "nonsense"], "online": false, "last_seen": {{T(300)}}, "battery": 8},
                       {"name": "Bad", "state": "<script>", "detects": "smoke", "density": "x"}],
         "recent": [{"at": {{T(2)}}, "name": "Smoke-Kuchyne", "room": "Kuchyně", "kind": "smoke", "on": true},
                    {"at": {{T(90)}}, "name": "Smoke-Satna", "kind": "smoke", "on": false}, {"at": {{T(5)}}, "name": "no on"}]}
        """;
        Assert.True(TopicNames.IsTopic(TopicNames.Smoke) && TopicNames.IsAppOnly(TopicNames.Smoke) && TopicNames.NeedsListed(TopicNames.Smoke));
        Assert.Equal("Smoke detectors", TopicNames.Title(TopicNames.Smoke));
        Assert.Equal(TopicNames.Smoke, DeckUri.Parse("zigmon-notifier://toggle/smoke")!.View);
        var d = (SmokeData)Read("smoke", json).Data;
        Assert.Equal(4, d.Detectors.Count);
        Assert.Equal("unknown", d.Detectors[3].State);                  // a state it does not know is not trusted
        Assert.Empty(d.Detectors[3].Detects);
        Assert.Null(d.Detectors[3].Density);
        Assert.Equal(new[] { "gas" }, d.Detectors[2].Detects);
        Assert.Equal(2, d.Recent.Count);
        var v = TopicViews.Smoke(d, Now);
        Assert.Equal("1", v.Stats[0].Value);
        Assert.Equal(Tones.Crit, v.Stats[0].Tone);
        Assert.Equal("Smoke-Kuchyne", v.Stats[0].Hint);
        Assert.Equal("1 offline", v.Stats[1].Hint);
        Assert.Equal("1 of 4", v.Stats[2].Value);                       // only Šatna was tested this month
        Assert.Equal("8 %", v.Stats[3].Value);
        Assert.Equal(Tones.Crit, v.Stats[3].Tone);
        Assert.Equal(new[] { "Smoke-Kuchyne", "Plyn-Kotel", "Smoke-Satna", "Bad" }, v.Rows.Select(r => r.Name));
        Assert.Equal("SMOKE", v.Rows[0].StateWord);
        Assert.Equal(Tones.Crit, v.Rows[0].Tone);
        Assert.Equal("the detector is sounding · 0.31 dB/m", v.Rows[0].Hint);
        Assert.Equal(Tones.Warn, v.Rows[0].TestedTone);                 // 40 days
        Assert.Equal("Offline", v.Rows[1].StateWord);
        Assert.Equal("gas", v.Rows[1].Sub);
        Assert.Equal(Tones.Crit, v.Rows[1].BatteryTone);
        Assert.Equal("Clear", v.Rows[2].StateWord);
        Assert.Equal("Šatna · smoke", v.Rows[2].Sub);
        Assert.Equal("10 power outages", v.Rows[2].Hint);
        Assert.Equal(Tones.Muted, v.Rows[2].TestedTone);
        Assert.StartsWith("tested ", v.Rows[2].Tested);
        Assert.Equal("z0123456789ab", v.Rows[2].Ref);
        Assert.Equal("never tested", v.Rows[3].Tested);
        Assert.Equal("smoke · Kuchyně", v.Recent[0].Sub);
        Assert.Equal(Tones.Crit, v.Recent[0].Tone);
        Assert.Equal("clear again", v.Recent[1].Sub);
        Assert.Equal("ALARM: Smoke-Kuchyne", v.Summary);
        var calm = TopicViews.Smoke(new SmokeData(new[] { d.Detectors[2] with { Online = true }, d.Detectors[0] }, Array.Empty<SmokeEvent>(), 0, 0, 0), Now);
        Assert.Equal("None", calm.Stats[0].Value);
        Assert.Equal("All 2 clear", calm.Summary);
    }

    [Fact]
    public void Batteries()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "warn": 30, "crit": 15,
         "devices": [{"name": "Teplomer", "room": "Ložnice", "pct": 55, "band": "ok", "last_seen": {{T(3)}}, "online": true},
                     {"name": "Dvere", "pct": 12, "band": "crit", "online": true, "forecast_days": 9},
                     {"name": "Ovladac", "pct": 30, "band": "warn", "online": false, "forecast_days": 120},
                     {"name": "Alpha", "pct": 55, "online": true},
                     {"name": "Over", "pct": 140, "online": true},
                     {"name": "None"}]}
        """;
        var d = (BatteriesData)Read("batteries", json).Data;
        Assert.Equal(5, d.Devices.Count);
        Assert.Equal(100, d.Devices.Single(x => x.Name == "Over").Pct);
        var v = TopicViews.Batteries(d, Now);
        Assert.Equal(new[] { "Dvere", "Ovladac", "Alpha", "Teplomer", "Over" }, v.Rows.Select(r => r.Name));
        Assert.Equal(new[] { Tones.Crit, Tones.Warn, Tones.Ok, Tones.Ok, Tones.Ok }, v.Rows.Select(r => r.Tone));
        Assert.Equal(0.12, v.Rows[0].Fraction, 3);
        Assert.Equal("about 9 days left", v.Rows[0].Forecast);
        Assert.Equal("about 4 months left", v.Rows[1].Forecast);
        Assert.Equal("offline", v.Rows[1].Seen);
        Assert.Equal("seen 3 min ago", v.Rows[3].Seen);
        Assert.Equal("12 %", v.Stats[0].Value);
        Assert.Equal("2", v.Stats[1].Value);
        Assert.Equal("9 d", v.Stats[3].Value);
        Assert.Equal(Tones.Warn, v.Stats[3].Tone);
        Assert.Equal("2 batteries want changing", v.Summary);
    }

    [Fact]
    public void Zigbee()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "gateway": {"broker": true, "bridge": "online"},
         "devices": [{"name": "Strong", "online": true, "role": "end", "lqi": 200, "last_seen": {{T(1)}}},
                     {"name": "Weak", "room": "Sklep", "online": true, "role": "end", "lqi": 30, "parent": "Zasuvka", "last_seen": {{T(2)}}},
                     {"name": "Gone", "online": false, "role": "router", "lqi": 120, "offline_at": {{T(75)}}},
                     {"name": "Coordinator", "online": true, "role": "coordinator", "lqi": 999},
                     {"name": "Odd", "online": true, "role": "wizard"}]}
        """;
        var d = (ZigbeeData)Read("zigbee", json).Data;
        Assert.Equal(255, d.Devices.Single(x => x.Name == "Coordinator").Lqi);
        Assert.Equal("end", d.Devices.Single(x => x.Name == "Odd").Role);
        var v = TopicViews.Zigbee(d, Now);
        Assert.Equal(new[] { "Gone", "Coordinator", "Weak", "Strong", "Odd" }, v.Rows.Select(r => r.Name));
        Assert.Equal("offline for 1 h 15 min", v.Rows[0].State);
        Assert.Equal(Tones.Crit, v.Rows[0].Tone);
        Assert.Equal("Sklep · via Zasuvka", v.Rows[2].Sub);
        Assert.Equal(1, v.Rows[2].Bars);
        Assert.Equal(4, v.Rows[3].Bars);
        Assert.Equal(0, v.Rows[4].Bars);
        Assert.Equal("4", v.Stats[0].Value);
        Assert.Equal("1", v.Stats[1].Value);
        Assert.Equal("30", v.Stats[2].Value);
        Assert.Equal("1 device offline · 4 online", v.Summary);
    }

    [Fact]
    public void Power()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "total": 1845.5, "sockets": 1835.5, "lights": 10, "sockets_on": 1, "lights_on": 1, "kwh_today": 4.25,
         "plugs": [{"name": "Lampa", "kind": "light", "w": 10, "on": true, "online": true},
                   {"name": "Pracka", "room": "Koupelna", "kind": "socket", "w": 1835.5, "on": true, "online": true, "today_kwh": 1.2},
                   {"name": "Off", "kind": "socket", "w": null, "on": false, "online": false}],
         "hour": [[{{T(1)}}, 1500], [{{T(2)}}, 1200], ["x", 5], [{{T(0)}}, 1845.5]],
         "day": [[{{T(120)}}, 400.5]]}
        """;
        var d = (PowerData)Read("power", json).Data;
        Assert.Equal(3, d.Hour.Count);
        Assert.True(d.Hour[0].At < d.Hour[2].At);              // in time order
        var v = TopicViews.Power(d, Now);
        Assert.Equal(new[] { "Pracka", "Lampa", "Off" }, v.Plugs.Select(p => p.Name));
        Assert.Equal("1.84 kW", v.Plugs[0].Watts);
        Assert.Equal(1.0, v.Plugs[0].Fraction);
        Assert.Equal("99 %", v.Plugs[0].Share);
        Assert.Equal("offline", v.Plugs[2].Watts);
        Assert.Equal(Tones.Muted, v.Plugs[2].Tone);
        Assert.Equal("1.85 kW", v.Stats[0].Value);
        Assert.Equal("peak this hour 1.85 kW", v.Stats[0].Hint);
        Assert.Equal("4.25 kWh", v.Stats[1].Value);
        Assert.Equal("1.85 kW now · 4.25 kWh today", v.Summary);
    }

    [Fact]
    public void Heating()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "enabled": true, "away": false, "away_switch": false,
         "rooms": [{"name": "Ložnice", "temperature": 18.5, "target": 21, "mode": "comfort", "calling": true},
                   {"name": "Obývák", "temperature": 21.2, "target": 21, "mode": "eco", "calling": false, "window": true},
                   {"name": "Sklep", "temperature": null, "mode": "off;rm"}]}
        """;
        var d = (HeatingData)Read("heating", json).Data;
        var v = TopicViews.Heating(d, Now);
        Assert.Equal("heating · 2.5 °C to go", v.Rooms[0].State);
        Assert.Equal(Tones.Warn, v.Rooms[0].Tone);
        Assert.Equal("→ 21.0 °C", v.Rooms[0].Target);
        Assert.Equal("Comfort", v.Rooms[0].ModeWord);
        Assert.Equal(0.35, v.Rooms[0].Fraction, 3);
        Assert.Equal(0.6, v.Rooms[0].Tick, 3);
        Assert.True(double.IsNaN(v.Rooms[2].Tick));
        Assert.Equal(Tones.Info, v.Rooms[1].Tone);
        Assert.Equal("—", v.Rooms[2].Temp);
        Assert.Equal("1 of 3", v.Stats[1].Value);
        Assert.Equal("18.5 °C", v.Stats[3].Value);
        Assert.Equal("1 room heating", v.Summary);
    }

    [Fact]
    public void AppChipsHaveATile()
    {
        Assert.Equal("N", AppTile.Initial("netflix"));
        Assert.Equal("\u010C", AppTile.Initial(" \u010Dt iVys\u00EDl\u00E1n\u00ED"));
        Assert.Equal("?", AppTile.Initial(""));
        Assert.Equal(AppTile.ColourOf("YouTube"), AppTile.ColourOf("YouTube"));
        Assert.StartsWith("#", AppTile.ColourOf(null));
    }

    [Fact]
    public void RefusesAnUnknownTopic()
    {
        using var doc = JsonDocument.Parse("{}");
        Assert.Throws<ArgumentOutOfRangeException>(() => ProtocolParser.Topic("settings", doc.RootElement));
    }

    // ---- the calls ----------------------------------------------------------------------------------------

    [Fact]
    public async Task AsksForATopicAndAcknowledges()
    {
        var fake = new TopicFake();
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        fake.Answer = _ => (200, """{"ok": true, "at": 1796073600, "enabled": true, "rooms": []}""");
        var snap = await c.GetTopicAsync("heating", CancellationToken.None);
        Assert.Equal("heating", snap.Topic);
        Assert.Contains("do=topic&name=heating", fake.Seen.Last().Uri);
        Assert.Equal(FakeZigmon.GoodKey, fake.Seen.Last().Key);
        await Assert.ThrowsAsync<ArgumentOutOfRangeException>(() => c.GetTopicAsync("../x", CancellationToken.None));

        fake.Answer = _ => (403, """{"ok": false, "allowed": false, "error": "This desktop app may not acknowledge alerts"}""");
        var (ok, msg) = await c.AckAlertAsync("1a2b3c4d", CancellationToken.None);
        Assert.False(ok);
        Assert.Contains("may not acknowledge", msg);
        Assert.Equal("POST", fake.Seen.Last().Method);
        Assert.Contains("do=topic-ack", fake.Seen.Last().Uri);
        Assert.Equal("{\"id\":\"1a2b3c4d\"}", fake.Seen.Last().Body);
        fake.Answer = _ => (200, """{"ok": true, "message": "acknowledged"}""");
        Assert.True((await c.AckAlertAsync("1a2b3c4d", CancellationToken.None)).Ok);
        int before = fake.Seen.Count;
        Assert.False((await c.AckAlertAsync("all", CancellationToken.None)).Ok);
        Assert.Equal(before, fake.Seen.Count);               // a bad id is never sent
    }
}

internal sealed class TopicFake : System.Net.Http.HttpMessageHandler
{
    public sealed record Seen1(string Method, string Uri, string Key, string Body);
    public List<Seen1> Seen { get; } = new();
    public Func<string, (int Status, string Body)>? Answer { get; set; }

    protected override async Task<System.Net.Http.HttpResponseMessage> SendAsync(System.Net.Http.HttpRequestMessage request, CancellationToken ct)
    {
        string body = request.Content is null ? "" : await request.Content.ReadAsStringAsync(ct);
        string key = request.Headers.TryGetValues(AppInfo.KeyHeader, out var v) ? v.First() : "";
        lock (Seen) Seen.Add(new Seen1(request.Method.Method, request.RequestUri!.ToString(), key, body));
        var (status, json) = Answer?.Invoke(request.RequestUri.Query) ?? (404, "{}");
        return FakeZigmon.Json(status, json);
    }
}
