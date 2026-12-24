using System;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.10.1 (ZIGMon 5.87, gateway 1.11.0): an ESP32 gateway's Bluetooth sniffer - its alerts (an unknown tracker
/// following, popup spam, a device using your device's name, an advertising flood) are kinds of their own under a
/// "Bluetooth sniffers" heading, each with its own switch and sound (off until switched on, as every kind of ZIGMon's
/// alerts); the Security and Alerts windows say "Bluetooth sniffer" for them. Every name here is made up.</summary>
public class BluetoothSnifferTests
{
    private static readonly DateTimeOffset Now = new(2026, 12, 1, 12, 0, 0, TimeSpan.Zero);
    private static readonly DateTime MonNoon = new(2026, 11, 30, 12, 0, 0);
    private static long T(int minutesAgo) => Now.AddMinutes(-minutesAgo).ToUnixTimeSeconds();

    private static TopicSnapshot Read(string topic, string json)
    {
        using var doc = JsonDocument.Parse(json);
        return ProtocolParser.Topic(topic, doc.RootElement);
    }

    private static TriggerEvent Ble(string kind) =>
        new(2, Now, "zigmon-alert", "ZIGMon", null, SensorKinds.Alert, kind, true, "Bluetooth")
        { Alert = new AlertInfo("b1", "crit", kind, "Unknown tracker near you", "Bluetooth (Hall): Unknown AirTag ...", "#alerts/b1") };

    private static NotifierSettings Settings()
    {
        var s = new NotifierSettings { SoundId = "chime", SoundSeconds = 15, Volume = 70, AutoCloseSeconds = 60, BringToFront = false };
        s.Sanitize(Now);
        return s;
    }

    [Fact]
    public void Bluetooth_alerts_have_kinds_of_their_own_under_their_heading()
    {
        Assert.Equal(AlertSources.BleTracker, AlertSources.Of("tracker_following").Id);
        Assert.Equal(AlertSources.BleSpam, AlertSources.Of("ble_spam").Id);
        Assert.Equal(AlertSources.BleImpersonation, AlertSources.Of("impersonation").Id);
        Assert.Equal(AlertSources.BleOther, AlertSources.Of("adv_flood").Id);
        Assert.Equal(AlertSources.BleOther, AlertSources.Of("ble_something_new").Id);     // a Bluetooth kind to come
        Assert.Equal(AlertSources.Other, AlertSources.Of("something_new").Id);            // anything else stays "other"
        Assert.Equal(AlertSources.WifiJam, AlertSources.Of("jamming").Id);                // the Wi-Fi sniffers' stay theirs
        var ble = AlertSources.All.Where(a => a.Group == AlertSources.GroupBle).Select(a => a.Id).ToArray();
        Assert.Equal(new[] { AlertSources.BleTracker, AlertSources.BleSpam, AlertSources.BleImpersonation, AlertSources.BleOther }, ble);
        Assert.Equal("Bluetooth sniffers", AlertSources.GroupBle);
        // the heading right after the Wi-Fi sniffers', and its rows listed together after the Wi-Fi ones
        Assert.Equal(1, Array.IndexOf(AlertSources.Groups, AlertSources.GroupBle));
        int lastWifi = AlertSources.All.ToList().FindLastIndex(a => a.Group == AlertSources.GroupWifi);
        Assert.Equal(lastWifi + 1, AlertSources.All.ToList().FindIndex(a => a.Group == AlertSources.GroupBle));
        Assert.All(AlertSources.All.Where(a => a.Group == AlertSources.GroupBle), a => Assert.Equal("\uE702", a.Glyph));
        Assert.All(AlertSources.All, a => Assert.Contains(a.Group, AlertSources.Groups));
        Assert.Empty(AlertSources.All.SelectMany(a => a.Kinds).GroupBy(k => k).Where(g => g.Count() > 1));
    }

    [Fact]
    public void Each_is_switched_and_sounds_on_its_own()
    {
        var s = Settings();
        // as every kind of ZIGMon's alerts: nothing pops up or sounds before it is switched on here
        foreach (string k in new[] { "tracker_following", "ble_spam", "impersonation", "adv_flood" })
            Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Ble(k), Now, MonNoon));
        s.Source(AlertSources.BleTracker).Enabled = true;
        s.Source(AlertSources.BleTracker).SoundId = "klaxon";
        s.Source(AlertSources.BleSpam).Enabled = true;
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Ble("tracker_following"), Now, MonNoon));
        Assert.Equal("klaxon", AlertPlanner.Plan(s, Ble("tracker_following"), MonNoon)!.SoundId);
        Assert.Equal("chime", AlertPlanner.Plan(s, Ble("ble_spam"), MonNoon)!.SoundId);
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Ble("impersonation"), Now, MonNoon));
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Ble("adv_flood"), Now, MonNoon));
    }

    [Fact]
    public void The_security_window_counts_the_Bluetooth_sniffers()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "level": "crit", "can_ack": false, "blocked": 0, "guarding": false,
         "alerts": [{"id": "b1b2c3d4", "at": {{T(4)}}, "text": "Bluetooth (Hall): Unknown AirTag near the gateway for 23 min", "source": "ble", "link": "#alerts/b1b2c3d4"}],
         "hours": [], "hours_end": {{Now.AddMinutes(60).ToUnixTimeSeconds()}},
         "sources": {"suricata": 0, "sniffer": 1, "ble": 2, "zigmon": 0},
         "events": [{"at": {{T(3)}}, "text": "ESP32 gateway Hall, Bluetooth: popup spam", "level": "crit", "source": "ble"}]}
        """;
        var d = (SecurityData)Read("security", json).Data;
        Assert.Equal(2, d.Ble);
        Assert.Equal("ble", d.Alerts[0].Source);
        Assert.Equal("ble", d.Events[0].Source);
        var v = TopicViews.Security(d, Now);
        Assert.Equal("Bluetooth sniffer", v.Alerts[0].SourceWord);
        Assert.Equal("Bluetooth sniffer", v.Events[0].SourceWord);
        Assert.Equal(new[] { "Suricata", "Wi-Fi sniffer", "Bluetooth sniffer", "ZIGMon" }, v.Sources.Select(c => c.Word));
        Assert.Equal(new[] { 0, 1, 2, 0 }, v.Sources.Select(c => c.Count));
        Assert.Equal(Tones.Warn, v.Sources[2].Tone);
        Assert.Equal("Unknown tracker following", TopicViews.BleKindWord("tracker_following"));
        // an older ZIGMon (no "ble"): no Bluetooth chip, and an unknown source is ZIGMon's as before
        var old = (SecurityData)Read("security", json.Replace("\"ble\": 2, ", "").Replace("\"source\": \"ble\"", "\"source\": \"x\"")).Data;
        Assert.Null(old.Ble);
        Assert.Equal(3, TopicViews.Security(old, Now).Sources.Count);
        Assert.Equal("zigmon", old.Alerts[0].Source);
    }

    [Fact]
    public void The_alerts_window_says_Bluetooth()
    {
        string json = $$"""
        {"ok": true, "at": {{T(0)}}, "can_ack": true, "can_hush": true, "muted_until": null,
         "standing": [{"id": "b1b2c3d4", "at": {{T(5)}}, "text": "Bluetooth (Hall): Unknown AirTag near the gateway for 23 min", "kind": "tracker_following",
                       "source": "ble", "gateway": "Hall", "link": "#alerts/b1b2c3d4"}],
         "security": [{"id": "11223344", "at": {{T(2)}}, "source": "ble", "kind": "ble_spam", "severity": "high", "text": "Bluetooth popup spam: 37 addresses in 10 s", "gateway": "Hall"},
                      {"id": "55667788", "at": {{T(30)}}, "source": "ble", "severity": "medium", "text": "an advertising flood"}],
         "ids": {"count": 0}, "timeline": [{"at": {{T(3)}}, "text": "ESP32 gateway Hall, Bluetooth: popup spam", "level": "crit", "source": "ble"}]}
        """;
        var v = NativeViews.Alerts((AlertsData)Read("alerts", json).Data, Now);
        Assert.Equal("Unknown tracker following", v.Rows[0].Title);
        Assert.Equal("Gateway Hall", v.Rows[0].Details);
        Assert.Equal("Bluetooth popup spam", v.Rows[1].Title);
        Assert.Equal("Bluetooth sniffer", v.Rows[1].SourceWord);
        Assert.StartsWith("Bluetooth sniffer · ", v.Rows[1].Meta);
        Assert.Equal("Bluetooth alert", v.Rows[2].Title);                  // no kind: said as Bluetooth's, not Wi-Fi's
        Assert.Equal("1 high · Bluetooth sniffers", v.Stats[1].Hint);
        Assert.Equal("Bluetooth sniffer", v.Timeline[0].SourceWord);
    }
}
