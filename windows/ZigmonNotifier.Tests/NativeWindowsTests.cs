using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Xml.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>
/// The tray's at-a-glance rows open native windows of the app - House power (switch a socket), Batteries (All / Low, search),
/// Offline devices (kinds, search, back online) and Alerts (acknowledge, hush) - never the browser; the alert card's Show opens
/// Alerts on that alert; a window this key may not open says which permission to ask the administrator for.
/// </summary>
public class NativeWindowsTests
{
    private static readonly DateTimeOffset Now = new(2026, 11, 30, 18, 0, 0, TimeSpan.Zero);
    private static long T(int minutesAgo) => Now.AddMinutes(-minutesAgo).ToUnixTimeSeconds();

    private static TopicSnapshot Read(string topic, string json)
    {
        using var doc = JsonDocument.Parse(json);
        return ProtocolParser.Topic(topic, doc.RootElement);
    }

    private static HelloInfo Hello(string extra) =>
        ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.63\",\"house\":\"h\","
            + "\"key\":{\"name\":\"k\",\"devices\":1},\"boot\":\"ab\",\"seq\":1,\"topics\":{\"view\":true,\"ack\":false}" + extra + "}").RootElement);

    // ---- hello and the locks ----------------------------------------------------------------------------------

    [Fact]
    public void ReadsTheControlsAndSaysWhatIsLocked()
    {
        var h = Hello(",\"controls\":{\"switch\":true,\"hush\":false,\"topics\":[\"offline\",\"alerts\"]}");
        Assert.True(h.Controls.Offered);
        Assert.True(h.Controls.Switch);
        Assert.False(h.Controls.Hush);
        var old = Hello("");
        Assert.False(old.Controls.Offered);
        Assert.Null(NativeViews.Lock(TopicNames.Power, h.Topics, h.Controls));
        Assert.Null(NativeViews.Lock(TopicNames.Offline, h.Topics, h.Controls));
        // a 5.63 ZIGMon: House power and Batteries open, the app's own two say ZIGMon must be updated (no browser)
        Assert.Null(NativeViews.Lock(TopicNames.Power, old.Topics, old.Controls));
        Assert.Contains("update ZIGMon", NativeViews.Lock(TopicNames.Alerts, old.Topics, old.Controls)!.Body);
        // not permitted: the window opens and names the exact permission, and where the administrator grants it
        var none = new TopicPermissions(false, false) { Offered = true };
        foreach (var t in new[] { TopicNames.Power, TopicNames.Batteries, TopicNames.Offline, TopicNames.Alerts })
        {
            var l = NativeViews.Lock(t, none, h.Controls)!;
            Assert.Equal("Topic windows", l.Permission);
            Assert.Contains("\u201CTopic windows\u201D", l.Title);
            Assert.Equal("ZIGMon → Settings → Messages → Desktop app → this computer's key → Topic windows", l.Where);
            Assert.Contains(TopicNames.Title(t), l.Body);
            Assert.DoesNotContain("browser", l.Body, StringComparison.OrdinalIgnoreCase);
        }
        Assert.Contains("\u201CSwitch from the app\u201D", NativeViews.ActionLock(NativeViews.SwitchPermission));
        Assert.Contains("\u201CHush alerts\u201D", NativeViews.ActionLock(NativeViews.HushPermission));
        Assert.Contains("\u201CTopic windows: acknowledge\u201D", NativeViews.ActionLock(NativeViews.AckPermission));
    }

    [Fact]
    public void TheNewWindowsAreTopicsOfTheirOwn()
    {
        Assert.True(TopicNames.IsTopic("offline") && TopicNames.IsTopic("alerts"));
        Assert.True(TopicNames.IsAppOnly("offline") && !TopicNames.IsAppOnly("power"));
        Assert.Equal("Offline devices", TopicNames.Title("offline"));
        Assert.Equal("Alerts", TopicNames.Title("alerts"));
        Assert.Equal("topicOffline", TopicNames.PlacementKey("offline"));     // its own size and place
        Assert.NotEqual(TopicIcons.Tv, TopicIcons.For("offline"));
        Assert.Equal("offline", DeckUri.Parse("zigmon-notifier://toggle/offline")!.View);
    }

    // ---- the tray: each row opens its window, never the browser; toggles -----------------------------------------

    private static TrayOverview Overview() => new(Now, new OverviewPower(206, 2, 23, Array.Empty<(DateTimeOffset, double)>()),
        2, 30, new[] { new OverviewDevice("Teploměr", 12, null), new OverviewDevice("Okno", 25, null) },
        1, new[] { new OverviewDevice("Žárovka", null, Now.AddHours(-3)) },
        1, new[] { new OverviewAlert("Evil twin of Domov", "crit", Now.AddMinutes(-5), "#alerts/1a2b3c4d") });

    [Fact]
    public void EveryRowOfTheTrayOpensItsWindow()
    {
        var v = TrayOverviewModel.View(Overview(), true, Now);
        Assert.Equal(new[] { TopicNames.Power, TopicNames.Batteries, TopicNames.Offline, TopicNames.Alerts }, v.Groups.Select(g => g.Topic));
        var alert = v.Groups.Single(g => g.Id == "alerts").Lines.Single();
        Assert.Equal(TopicNames.Alerts, alert.Topic);
        Assert.Equal("1a2b3c4d", alert.Focus);                      // the window opens on that alert
        Assert.All(v.Groups.Single(g => g.Id == "batteries").Lines, l => Assert.Equal(TopicNames.Batteries, l.Topic));
        Assert.All(v.Groups.Single(g => g.Id == "offline").Lines, l => Assert.Equal(TopicNames.Offline, l.Topic));
        // the menu's code opens windows - nothing of it opens the dashboard any more
        string src = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TrayMenu.xaml.cs"));
        Assert.DoesNotContain("OpenOnDashboard", src);
        Assert.Contains("ToggleFromTray", src);
        string views = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "OverviewViews.cs"));
        Assert.DoesNotContain("open in ZIGMon", views, StringComparison.OrdinalIgnoreCase);
    }

    [Theory]
    // open, visible, minimised, was in front → what a click does
    [InlineData(false, false, false, false, ToggleAction.Open)]
    [InlineData(true, false, false, false, ToggleAction.Open)]
    [InlineData(true, true, true, true, ToggleAction.Front)]
    [InlineData(true, true, false, false, ToggleAction.Front)]
    [InlineData(true, true, false, true, ToggleAction.Close)]
    public void ARowTogglesItsWindow(bool open, bool visible, bool minimized, bool front, ToggleAction want) =>
        Assert.Equal(want, TrayToggle.Decide(open, visible, minimized, front));

    [Fact]
    public void InFrontMeansItWasTheForegroundWhenTheMenuOpened()
    {
        // the click on the tray icon takes the focus from the window a moment before the menu opens
        Assert.True(TrayToggle.WasInFront(false, Now.AddMilliseconds(-300), Now));
        Assert.True(TrayToggle.WasInFront(true, null, Now));
        Assert.False(TrayToggle.WasInFront(false, Now.AddMinutes(-2), Now));   // behind another window for a while
        Assert.False(TrayToggle.WasInFront(false, null, Now));
    }

    [Fact]
    public void ShowOnTheAlertCardOpensTheAlertsWindowOnThatAlert()
    {
        var e = new TriggerEvent(1, Now, "alert", "", "", SensorKinds.Alert, "alert", true, "")
        {
            Alert = new AlertInfo("ab12cd34", "crit", "evil_twin", "Evil twin", "Evil twin of \"Domov\"", "#alerts/ab12cd34"),
        };
        var card = AlertCards.For(e, K.Address)!;
        Assert.Equal("ab12cd34", card.AlertId);
        string src = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "AlertWindow.xaml.cs"));
        Assert.Contains("ShowAlertsWindow(a.AlertId)", src);
        Assert.DoesNotContain("_app.OpenShow(", src);
        // the Alerts window marks it and scrolls to it
        var d = (AlertsData)Read("alerts", AlertsJson).Data;
        var v = NativeViews.Alerts(d, Now, "ab12cd34");
        Assert.Equal(0, v.FocusIndex);
        Assert.True(v.Rows[0].Focused);
        Assert.False(v.Rows[1].Focused);
        Assert.Equal(-1, NativeViews.Alerts(d, Now, "ffffffff").FocusIndex);
    }

    // ---- house power ------------------------------------------------------------------------------------------

    private const string PowerJson = """
        {"ok": true, "at": 1796061600, "total": 1846, "sockets": 1836, "lights": 10, "sockets_on": 1, "lights_on": 1, "kwh_today": 4.25,
         "cost_today": 27.63, "price_per_kwh": 6.5, "currency": "Kč", "can_switch": true,
         "spot": {"price": 3.214, "unit": "CZK/kWh", "until": 1796062500},
         "plugs": [{"id": "p0a1b2c3d4e5f", "name": "Lampa", "kind": "light", "w": 10, "on": true, "online": true, "switchable": true, "can_switch": true,
                    "held": {"by": "desktop app 'Office PC'", "until": 1796076000}},
                   {"id": "p111111111111", "name": "Pračka", "room": "Koupelna", "kind": "socket", "w": 1836, "on": true, "online": true,
                    "switchable": true, "can_switch": false, "today_kwh": 1.2},
                   {"id": "p222222222222", "name": "Elektroměr", "kind": "socket", "w": 0, "on": true, "online": true, "switchable": false, "can_switch": true},
                   {"id": "../etc", "name": "Bad", "kind": "socket", "w": 0, "on": false, "online": false, "switchable": true, "can_switch": true}]}
        """;

    [Fact]
    public void PowerSaysWhichSocketsCanBeSwitchedAndWhatItCosts()
    {
        var d = (PowerData)Read("power", PowerJson).Data;
        Assert.True(d.CanSwitch);
        Assert.Equal(27.63, d.CostToday);
        Assert.Equal("Kč", d.Currency);
        Assert.Null(d.Plugs[3].Id);                                     // a malformed id is dropped (never sent)
        Assert.False(d.Plugs[3].CanSwitch);
        var v = TopicViews.Power(d, Now);
        Assert.Equal(new[] { "Pračka", "Lampa", "Bad", "Elektroměr" }, v.Plugs.Select(p => p.Name));   // sorted by draw, then by name
        var lampa = v.Plugs.Single(p => p.Name == "Lampa");
        Assert.True(lampa.CanSwitch);
        Assert.Equal("Switch off", lampa.SwitchTip);
        Assert.StartsWith("taken over by desktop app 'Office PC' · until ", lampa.Held);
        var pracka = v.Plugs.Single(p => p.Name == "Pračka");
        Assert.False(pracka.CanSwitch);
        Assert.True(pracka.Locked);                                     // a lock where its switch would be
        Assert.False(lampa.Locked);
        Assert.Contains("Not on this computer's list", pracka.SwitchTip);
        Assert.Equal("Koupelna · 1.20 kWh today", pracka.Sub);
        Assert.Equal("Only measured - ZIGMon does not switch it", v.Plugs.Single(p => p.Name == "Elektroměr").SwitchTip);
        Assert.Equal("\u2248 27.63 Kč so far", v.Stats[1].Hint);
        Assert.StartsWith("Spot 3.21 CZK/kWh until ", v.PriceLine);
        Assert.True(v.CanSwitch);
        Assert.Equal("", v.SwitchNote);
        // no Switch from the app: the switches are off, the note names the permission
        var locked = TopicViews.Power(d with { CanSwitch = false }, Now);
        Assert.False(locked.CanSwitch);
        Assert.All(locked.Plugs, p => Assert.False(p.Locked));         // no lock on every row: the one note says it
        Assert.Contains("\u201CSwitch from the app\u201D", locked.SwitchNote);
        Assert.Contains("Switch from the app", locked.Plugs.Single(p => p.Name == "Lampa").SwitchTip);
        // a price without spot prices; neither
        Assert.Equal("6.50 Kč/kWh", NativeViews.PriceLine(d with { Spot = null }, Now));
        Assert.Equal("", NativeViews.PriceLine(d with { Spot = null, PricePerKwh = null }, Now));
    }

    [Fact]
    public void AnOldPowerAnswerHasNoSwitches()
    {
        var d = (PowerData)Read("power", """{"ok": true, "at": 1796061600, "total": 10, "plugs": [{"name": "Lampa", "kind": "light", "w": 10, "on": true}]}""").Data;
        var v = TopicViews.Power(d, Now);
        Assert.Null(v.Plugs[0].Id);
        Assert.False(v.Plugs[0].CanSwitch);
        Assert.Equal("", v.SwitchNote);       // nothing to switch: nothing said
        Assert.Equal("since midnight", v.Stats[1].Hint);
    }

    // ---- batteries ----------------------------------------------------------------------------------------------

    [Fact]
    public void BatteriesFilterLowAndSearch()
    {
        var d = (BatteriesData)Read("batteries", """
            {"ok": true, "at": 1796061600, "warn": 30, "crit": 15, "devices": [
              {"name": "Teploměr ložnice", "room": "Ložnice", "pct": 12, "band": "crit", "model": "Aqara WSDCGQ11LM"},
              {"name": "Okno kuchyň", "room": "Kuchyně", "pct": 28, "band": "warn"},
              {"name": "Dveře", "room": "Chodba", "pct": 90, "band": "ok", "model": "IKEA Parasoll"}]}
            """).Data;
        Assert.Equal("Aqara WSDCGQ11LM", d.Devices[0].Model);
        var v = TopicViews.Batteries(d, Now);
        Assert.Equal(new[] { 12, 28, 90 }, v.Rows.Select(r => r.Pct));                    // the lowest first
        Assert.Equal("Ložnice · Aqara WSDCGQ11LM", v.Rows[0].Sub);
        Assert.Equal("Replace now", v.Rows[0].BandWord);
        Assert.Equal("Low", v.Rows[1].BandWord);
        Assert.Equal(2, NativeViews.FilterBatteries(v.Rows, true, null).Count);
        Assert.Equal(3, NativeViews.FilterBatteries(v.Rows, false, "  ").Count);
        Assert.Equal("Dveře", NativeViews.FilterBatteries(v.Rows, false, "parasol").Single().Name);   // the model
        Assert.Equal("Teploměr ložnice", NativeViews.FilterBatteries(v.Rows, false, "teplomer LOZ").Single().Name); // accents, case, words
        Assert.Empty(NativeViews.FilterBatteries(v.Rows, true, "dvere"));
    }

    [Theory]
    [InlineData("zarovka", true)]
    [InlineData("ŽÁROVKA obývák", true)]
    [InlineData("zar obyv", true)]
    [InlineData("zarovka kuchyn", false)]
    [InlineData("", true)]
    public void SearchIgnoresCaseAndAccents(string q, bool hit) => Assert.Equal(hit, Search.Matches(q, "Žárovka", "Obývák", null));

    // ---- offline devices ---------------------------------------------------------------------------------------

    private static string OfflineJson => $$"""
        {"ok": true, "at": {{T(0)}}, "count": 4, "total": 40, "devices": [
          {"name": "Žárovka", "room": "Obývák", "kind": "zigbee", "last_seen": {{T(190)}}, "offline_at": {{T(180)}}, "via": "Zásuvka chodba", "model": "IKEA TRADFRI"},
          {"name": "Teploměr sklep", "kind": "bluetooth", "last_seen": {{T(3 * 24 * 60)}}, "via": "Garáž"},
          {"name": "Nikdy", "kind": "zigbee"},
          {"name": "Zásuvka", "room": "Kuchyně", "kind": "socket", "last_seen": {{T(20)}}},
          {"name": "Divný", "kind": "../x"}]}
        """;

    [Fact]
    public void OfflineDevicesLongestGoneFirstWithKindsAndSearch()
    {
        var d = (OfflineData)Read("offline", OfflineJson).Data;
        Assert.Equal(5, d.Count);
        Assert.Equal("other", d.Devices[4].Kind);                              // an unknown kind is "other"
        var v = NativeViews.Offline(d, Now);
        // one never heard from first, then the longest gone
        Assert.Equal(new[] { "Divný", "Nikdy" }.ToHashSet(), v.Rows.Take(2).Select(r => r.Name).ToHashSet());
        Assert.Equal(new[] { "Teploměr sklep", "Žárovka", "Zásuvka" }, v.Rows.Skip(2).Select(r => r.Name));
        Assert.All(v.Rows.Take(2), r => Assert.Equal("never heard", r.Gone));
        var bulb = v.Rows.Single(r => r.Name == "Žárovka");
        Assert.Equal("3 h", bulb.Gone);                                        // gone since it went offline, not since last heard
        Assert.Contains("· 3 h ago", bulb.Seen);
        Assert.Equal("Obývák · via Zásuvka chodba · IKEA TRADFRI", bulb.Sub);
        Assert.Equal(Tones.Warn, bulb.Tone);
        Assert.Equal(Tones.Crit, v.Rows.Single(r => r.Name == "Teploměr sklep").Tone);   // a day and more
        Assert.Equal("Zigbee", bulb.KindWord);
        Assert.Equal(new[] { "all", "zigbee" }, v.Kinds.Take(2).Select(k => k.Kind));
        Assert.Equal(5, v.Kinds[0].Count);
        Assert.Equal(2, v.Kinds.Single(k => k.Kind == "zigbee").Count);
        Assert.Equal(new[] { "Nikdy", "Žárovka" }, NativeViews.Offline(d, Now, "zigbee").Rows.Select(r => r.Name));
        Assert.Equal("Teploměr sklep", NativeViews.Offline(d, Now, "all", "garaz").Rows.Single().Name);       // via the gateway
        Assert.Equal("Žárovka", NativeViews.Offline(d, Now, "zigbee", "obyvak").Rows.Single().Name);
        Assert.Equal("5", v.Stats[0].Value);
        Assert.Equal("35 of 40", v.Stats[2].Value);
        Assert.Equal("5 devices offline of 40", v.Summary);
    }

    [Fact]
    public void OfflineSaysBackOnlineForAWhile()
    {
        var t = new BackOnlineTracker();
        var keep = TimeSpan.FromSeconds(90);
        var a = new OfflineDevice("A", "Obývák", "zigbee", null, null, null, null, null);
        var b = new OfflineDevice("B", null, "socket", null, null, null, null, null);
        Assert.Empty(t.Update(new[] { a, b }, Now, keep));                         // the first answer names none
        var back = t.Update(new[] { b }, Now.AddSeconds(15), keep);
        Assert.Equal("A", back.Single().Device.Name);
        var d = new OfflineData(new[] { b }, 1, 10);
        var v = NativeViews.Offline(d, Now.AddSeconds(20), "all", null, t.Now(Now.AddSeconds(20), keep));
        Assert.True(v.Rows[0].BackOnline);
        Assert.Equal("A", v.Rows[0].Name);
        Assert.Equal(Tones.Ok, v.Rows[0].Tone);
        Assert.Equal("1", v.Stats[3].Value);
        Assert.Equal(1, v.Shown);                                                  // the back-online row is not counted as offline
        Assert.Empty(t.Update(new[] { b }, Now.AddSeconds(200), keep));            // gone after a while
        Assert.Empty(t.Update(new[] { a, b }, Now.AddSeconds(210), keep));         // and offline again: not back
        Assert.True(NativeViews.Offline(new OfflineData(Array.Empty<OfflineDevice>(), 0, 12), Now).Stats[0].Tone == Tones.Ok);
    }

    // ---- alerts -------------------------------------------------------------------------------------------------

    private static string AlertsJson => $$"""
        {"ok": true, "at": {{T(0)}}, "can_ack": true, "can_hush": false, "muted_until": null,
         "standing": [{"id": "ab12cd34", "at": {{T(5)}}, "text": "Wi-Fi (Hall): evil twin of \"Domov\" from … on channel 6", "kind": "evil_twin",
                       "source": "sniffer", "gateway": "Hall", "ssid": "Domov", "channel": 6, "link": "#alerts/ab12cd34"},
                      {"id": "99887766", "at": {{T(60)}}, "text": "Water leak in the bathroom", "source": "zigmon", "link": "javascript:x"}],
         "security": [{"id": "11223344", "at": {{T(2)}}, "source": "sniffer", "kind": "deauth_flood", "severity": "medium", "text": "deauth flood", "gateway": "Garáž", "channel": 11},
                      {"id": "55667788", "at": {{T(30)}}, "source": "sniffer", "kind": "evil_twin", "severity": "high", "text": "evil twin", "ssid": "Domov"},
                      {"id": "NOTHEX!", "at": {{T(1)}}, "text": "bad id"}],
         "ids": {"count": 3, "severity": "medium"},
         "timeline": [{"at": {{T(3)}}, "text": "Suricata IDS: 12 alerts", "level": "warn", "source": "suricata"}, {"text": "no time"}]}
        """;

    [Fact]
    public void AlertsStandingFirstThenTheSecurityAlertsWithTheirDetails()
    {
        var d = (AlertsData)Read("alerts", AlertsJson).Data;
        Assert.Equal(2, d.Standing.Count);
        Assert.Equal(2, d.Security.Count);                                       // a malformed id is left out
        Assert.Equal("#alerts", d.Standing[1].Link);                             // only a safe link is kept
        Assert.Single(d.Timeline);
        var v = NativeViews.Alerts(d, Now);
        Assert.Equal(new[] { "ab12cd34", "99887766", "11223344", "55667788", "ids" }, v.Rows.Select(r => r.Id));
        var twin = v.Rows[0];
        Assert.Equal("Evil twin of \u201CDomov\u201D", twin.Title);
        Assert.Equal("Critical", twin.SeverityWord);
        Assert.Equal(Tones.Crit, twin.Tone);
        Assert.Equal("Gateway Hall · SSID \u201CDomov\u201D · channel 6", twin.Details);
        Assert.True(twin.EvilTwin);
        Assert.True(twin.CanAck);
        Assert.Equal("Deauthentication flood", v.Rows[2].Title);
        Assert.Equal("Medium", v.Rows[2].SeverityWord);
        Assert.Equal(Tones.Warn, v.Rows[2].Tone);
        Assert.False(v.Rows[2].CanAck);                                          // a security alert expires; only standing ones are seen
        Assert.Equal("High", v.Rows[3].SeverityWord);
        Assert.Equal("Suricata: 3 alerts", v.Rows[4].Title);
        Assert.Equal(new[] { "2", "2", "3", "On" }, v.Stats.Select(s => s.Value));
        Assert.Equal("1 high · Wi-Fi sniffers", v.Stats[1].Hint);
        Assert.False(v.CanHush);
        Assert.Contains("\u201CHush alerts\u201D", v.HushNote);
        Assert.Equal("", v.AckNote);
        Assert.Equal("2 standing · 2 security alerts in 24 h", v.Summary);
    }

    [Fact]
    public void AlertsHushedSaysUntilWhenAndOffersToHearThemAgain()
    {
        var d = (AlertsData)Read("alerts", AlertsJson).Data with { MutedUntil = Now.AddHours(1), CanHush = true, CanAck = false };
        var v = NativeViews.Alerts(d, Now);
        Assert.True(v.Muted);
        Assert.StartsWith("Hushed until ", v.MuteWord);
        Assert.Equal("Hushed", v.Stats[3].Value);
        Assert.Equal("", v.HushNote);
        Assert.Contains("\u201CTopic windows: acknowledge\u201D", v.AckNote);
        Assert.All(v.Rows, r => Assert.False(r.CanAck));
        var choices = NativeViews.HushChoices(Now, muted: true);
        Assert.Equal(60, choices[0].Minutes);
        Assert.Equal(240, choices[1].Minutes);
        Assert.Equal(7, choices[2].Until!.Value.ToLocalTime().Hour);
        Assert.True(choices[2].Until > Now && choices[2].Until - Now <= TimeSpan.FromHours(24));
        Assert.True(choices.Last().Off);
        Assert.DoesNotContain(NativeViews.HushChoices(Now, muted: false), c => c.Off);
        Assert.Equal("All quiet", NativeViews.Alerts(new AlertsData(Array.Empty<AlertItem>(), Array.Empty<AlertItem>(), 0, null,
            Array.Empty<SecurityEvent>(), false, false, null), Now).Summary);
    }

    [Theory]
    [InlineData("#alerts/ab12cd34", "ab12cd34")]
    [InlineData("#alerts", null)]
    [InlineData("#alerts/../x", null)]
    [InlineData(null, null)]
    public void TheAlertAnOverviewLineNames(string? link, string? id) => Assert.Equal(id, NativeViews.AlertIdOf(link));

    // ---- the calls ------------------------------------------------------------------------------------------------

    [Fact]
    public async Task SwitchesASocketAndHushes()
    {
        var fake = new TopicFake();
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        fake.Answer = _ => (200, """{"ok": true, "id": "p0a1b2c3d4e5f", "on": true, "said": "Lampa switched on"}""");
        var r = await c.SwitchPlugAsync("p0a1b2c3d4e5f", true, false, CancellationToken.None);
        Assert.True(r.Ok);
        Assert.True(r.On);
        Assert.Equal("Lampa switched on.", r.Message);
        Assert.Equal("POST", fake.Seen.Last().Method);
        Assert.Contains("do=topic-switch", fake.Seen.Last().Uri);
        Assert.Equal("{\"id\":\"p0a1b2c3d4e5f\",\"on\":true,\"by_hand\":false}", fake.Seen.Last().Body);
        Assert.Equal(FakeZigmon.GoodKey, fake.Seen.Last().Key);
        fake.Answer = _ => (403, """{"ok": false, "allowed": false, "error": "This desktop app may not switch sockets (Switch from the app)."}""");
        r = await c.SwitchPlugAsync("p0a1b2c3d4e5f", false, true, CancellationToken.None);
        Assert.False(r.Ok);
        Assert.Contains("Switch from the app", r.Message);
        int before = fake.Seen.Count;
        Assert.False((await c.SwitchPlugAsync("../plug", true, false, CancellationToken.None)).Ok);
        Assert.Equal(before, fake.Seen.Count);                                    // a bad id is never sent

        fake.Answer = _ => (200, """{"ok": true, "muted_until": 1796065200}""");
        var h = await c.HushAsync(new HushChoice("For 1 hour", 60, null, false), CancellationToken.None);
        Assert.True(h.Ok);
        Assert.Equal(DateTimeOffset.FromUnixTimeSeconds(1796065200), h.Until);
        Assert.Contains("do=topic-hush", fake.Seen.Last().Uri);
        Assert.Equal("{\"minutes\":60}", fake.Seen.Last().Body);
        await c.HushAsync(new HushChoice("Until 07:00", null, DateTimeOffset.FromUnixTimeSeconds(1796100000), false), CancellationToken.None);
        Assert.Equal("{\"until\":1796100000}", fake.Seen.Last().Body);
        fake.Answer = _ => (200, """{"ok": true, "muted_until": null}""");
        h = await c.HushAsync(new HushChoice("Hear them again", null, null, true), CancellationToken.None);
        Assert.Null(h.Until);
        Assert.Equal("{\"off\":true}", fake.Seen.Last().Body);
        before = fake.Seen.Count;
        Assert.False((await c.HushAsync(new HushChoice("x", 5000, null, false), CancellationToken.None)).Ok);
        Assert.Equal(before, fake.Seen.Count);
    }

    [Theory]
    [InlineData("p0a1b2c3d4e5f", true)]
    [InlineData("p0A1B2C3D4E5F", false)]
    [InlineData("p0a1b2c3d4e5", false)]
    [InlineData("x0a1b2c3d4e5f", false)]
    [InlineData(null, false)]
    public void ASocketsIdIsOpaqueAndStrict(string? id, bool ok) => Assert.Equal(ok, PlugIds.IsValid(id));

    // ---- the XAML: what cannot be seen on Linux -------------------------------------------------------------------

    [Fact]
    public void TheWindowHasEverythingItNeedsAndNoBrowserButtonInItsStates()
    {
        XNamespace x = "http://schemas.microsoft.com/winfx/2006/xaml";
        var doc = XDocument.Load(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TopicWindow.xaml"));
        var names = doc.Descendants().Select(e => (string?)e.Attribute(x + "Name")).OfType<string>().ToHashSet();
        foreach (var n in new[] { "OfflineView", "AlertsView", "OfflineList", "AlertsList", "TimelineList", "KindChips", "OfflineSearch", "BattSearch",
                     "BattAll", "BattLow", "HushButton", "HushBanner", "PermChip", "PermName", "PermWhere", "PricePill", "SwitchNote", "AllOnline", "AllQuiet" })
            Assert.Contains(n, names);
        Assert.DoesNotContain("StatePrimary", names);                    // the not-permitted state never offers the browser
        Assert.Contains(doc.Descendants(), e => e.Name.LocalName == "CheckBox" && (string?)e.Attribute("Click") == "OnPlugSwitch");
        string src = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TopicWindow.xaml.cs"));
        Assert.Contains("Key.F && Keyboard.Modifiers == ModifierKeys.Control", src);   // Ctrl+F: the search
    }
}

/// <summary>The Stream Deck link, as it must be on a real Windows (plugin 1.3.7).</summary>
public class DeckLinkTests
{
    [Fact]
    public void RegisteredForTheTvRemoteAloneToo()
    {
        var tvOnly = new RemotePermissions(true, false, true) { Offered = true };
        var noTv = RemotePermissions.None;
        var topicsOff = new TopicPermissions(false, false) { Offered = true };
        var topicsOn = new TopicPermissions(true, false) { Offered = true };
        Assert.True(DeckLink.Wanted(topicsOff, tvOnly));
        Assert.True(DeckLink.Wanted(topicsOn, noTv));
        Assert.False(DeckLink.Wanted(topicsOff, noTv));
        // the app asks for it on every change of either (not only of the topic windows)
        string src = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "AppController.cs"));
        Assert.Contains("if (changed) UpdateDeckLink();", src);
    }

    [Fact]
    public void TheCommandIsTheFullExeQuotedThenDeckAndTheUri()
    {
        Assert.Equal("\"C:\\Users\\jana\\AppData\\Local\\Programs\\ZIGMon Notifier\\ZigmonNotifier.exe\" --deck \"%1\"",
            DeckLink.Command(@"C:\Users\jana\AppData\Local\Programs\ZIGMon Notifier\ZigmonNotifier.exe"));
        Assert.Null(DeckLink.Command(null));
        Assert.Null(DeckLink.Command("ZigmonNotifier.exe"));                   // not a full path
        Assert.Null(DeckLink.Command(@"C:\x\ZigmonNotifier.dll"));             // an assembly's location, not the exe
        Assert.Null(DeckLink.Command("C:\\x\\a\".exe"));
        Assert.Equal("URL:ZIGMon Notifier", DeckLink.Description);
        string bridge = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "DeckBridge.cs"));
        Assert.Contains("k.SetValue(\"URL Protocol\", \"\", RegistryValueKind.String)", bridge);
        Assert.Contains("DeckLink.Command(exe)", bridge);
    }

    [Theory]
    // what Windows may hand the exe for the TV key the plugin launches
    [InlineData("zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv%3a0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv:0a1b2c3d4e5f")]
    [InlineData("zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f/")]
    [InlineData("zigmon-notifier://toggle/tv/?id=tv%3A0a1b2c3d4e5f")]
    [InlineData("ZIGMON-NOTIFIER://toggle/tv?id=tv%3A0a1b2c3d4e5f")]
    public void TheTvUriInEveryEncodingWindowsUses(string uri)
    {
        var r = DeckUri.Parse(uri);
        Assert.NotNull(r);
        Assert.Equal("tv:0a1b2c3d4e5f", r!.TvId);
        Assert.Equal(r, DeckUri.FromArgs(new[] { "--deck", uri }));
    }

    [Theory]
    [InlineData("zigmon-notifier://toggle/tv?id=tv%253A0a1b2c3d4e5f")]   // escaped twice
    [InlineData("zigmon-notifier://toggle/tv?id=tv%3A0A1B2C3D4E5F")]     // not ZIGMon's id
    [InlineData("zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f%2F")]
    public void NothingElse(string uri) => Assert.Null(DeckUri.Parse(uri));

    [Fact]
    public void TheOpenFileSaysWhatCameOfThePress()
    {
        var at = DateTimeOffset.FromUnixTimeMilliseconds(1796061600123);
        Assert.Equal("{\"v\":1,\"topics\":[],\"tvs\":[],\"said\":{\"at\":1796061600123,\"view\":\"tv\",\"id\":\"tv:0a1b2c3d4e5f\",\"ok\":false,\"why\":\"notv\"}}",
            DeckOpenFile.Write(Array.Empty<string>(), Array.Empty<string>(), new DeckSaid(at, "tv", "tv:0a1b2c3d4e5f", false, DeckSaid.NoTv)));
        Assert.Equal("{\"v\":1,\"topics\":[\"power\"],\"tvs\":[],\"said\":{\"at\":1796061600123,\"view\":\"power\",\"id\":null,\"ok\":true}}",
            DeckOpenFile.Write(new[] { "power" }, Array.Empty<string>(), new DeckSaid(at, "power", null, true)));
        // a word that is none of the list is not written
        Assert.DoesNotContain("why", DeckOpenFile.Write(Array.Empty<string>(), Array.Empty<string>(), new DeckSaid(at, "tv", null, false, "<b>")));
        Assert.Equal("{\"v\":1,\"topics\":[],\"tvs\":[]}", DeckOpenFile.Write(Array.Empty<string>(), Array.Empty<string>()));
    }

    [Fact]
    public void SettingsSaysWhereTheLinkStands()
    {
        Assert.Equal(@"Registered for C:\Apps\ZigmonNotifier.exe", DeckLinkStatus.Registration(true, @"C:\Apps\ZigmonNotifier.exe"));
        Assert.Contains("neither \"Topic windows\" nor \"TV remote\"", DeckLinkStatus.Registration(false, null));
        Assert.Equal("No Stream Deck key has asked yet.", DeckLinkStatus.Last(null, DateTimeOffset.UtcNow));
        var now = DateTimeOffset.UtcNow;
        string last = DeckLinkStatus.Last(new DeckLinkRequest(now.AddSeconds(-30), "TV remote (SamsungTV)", false, "ZIGMon does not share this TV"), now);
        Assert.StartsWith("Last request: ", last);
        Assert.EndsWith("TV remote (SamsungTV) → ZIGMon does not share this TV", last);
        var xaml = XDocument.Load(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "SettingsWindow.xaml"));
        XNamespace x = "http://schemas.microsoft.com/winfx/2006/xaml";
        Assert.Contains(xaml.Descendants(), e => (string?)e.Attribute(x + "Name") == "DeckLinkText");
        Assert.Contains(xaml.Descendants(), e => (string?)e.Attribute(x + "Name") == "DeckLastText");
    }
}
