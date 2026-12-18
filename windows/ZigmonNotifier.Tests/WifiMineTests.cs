using System;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.6.2 (ZIGMon 5.66): a Wi-Fi attack aimed at one of YOUR devices or access points - its own kind of alert
/// here (its own card and sound in Watched sensors → ZIGMon alerts), and the Network security window lists them.</summary>
public class WifiMineTests
{
    private static readonly DateTimeOffset Now = new(2026, 12, 1, 21, 0, 0, TimeSpan.Zero);

    private static TriggerEvent AlertEvent(string alertJson)
    {
        var w = ProtocolParser.Wait(JsonDocument.Parse("{\"ok\":true,\"boot\":\"b00t\",\"seq\":9,\"events\":[{\"seq\":9,\"at\":1796158800"
            + ",\"device\":\"zigmon-alert\",\"name\":\"Wi-Fi attack on your device\",\"room\":null,\"kind\":\"alert\",\"key\":\"deauth_flood\","
            + "\"active\":true,\"what\":\"x\",\"alert\":" + alertJson + "}]}").RootElement);
        return Assert.Single(w.Events);
    }

    private const string Mine = "{\"id\":\"ab12cd34\",\"level\":\"crit\",\"kind\":\"deauth_flood\",\"title\":\"Wi-Fi attack on your device\","
        + "\"text\":\"Wi-Fi (Attic): deauth flood from … - against your device Jana's phone (HomeNet)\",\"link\":\"#alerts/ab12cd34\",\"mine\":true}";

    [Fact]
    public void An_attack_on_your_device_is_its_own_kind_of_alert()
    {
        var e = AlertEvent(Mine);
        Assert.True(e.Alert!.Mine);
        Assert.Equal(AlertSources.WifiMine, AlertSources.Of(e.Alert.Kind, e.Alert.Mine).Id);
        Assert.False(AlertEvent(Mine.Replace("\"mine\":true", "\"mine\":\"yes\"")).Alert!.Mine);   // only true is true
        Assert.False(AlertEvent(Mine.Replace(",\"mine\":true", "")).Alert!.Mine);                  // an older ZIGMon
        Assert.Equal(AlertSources.WifiAttack, AlertSources.Of("deauth_flood", false).Id);         // the others as they were
        Assert.Equal(AlertSources.WifiMine, AlertSources.All[0].Id);
        var card = AlertCards.For(AlertEvent(Mine.Replace("\"level\":\"crit\"", "\"level\":\"warn\"")), ServerAddress.Parse("https://zigmon.example.net"))!;
        Assert.True(card.High);
        Assert.Equal("Wi-Fi attack on your device", card.Headline);
    }

    [Fact]
    public void Its_own_card_and_sound_and_its_own_switch()
    {
        var s = new NotifierSettings { SoundId = "chime", SoundSeconds = 15, Volume = 70 };
        s.Sanitize(Now);
        var mine = AlertEvent(Mine);
        var other = AlertEvent(Mine.Replace(",\"mine\":true", ""));
        var r = s.Source(AlertSources.WifiMine);
        r.SoundId = "siren";
        r.Volume = 100;
        var local = new DateTime(2026, 12, 1, 22, 0, 0);
        Assert.Equal(("siren", 100), (AlertPlanner.Plan(s, mine, local)!.SoundId, AlertPlanner.Plan(s, mine, local)!.Volume));
        Assert.Equal(("chime", 70), (AlertPlanner.Plan(s, other, local)!.SoundId, AlertPlanner.Plan(s, other, local)!.Volume));
        r.Enabled = false;
        s.Source(AlertSources.Of(other.Alert!.Kind).Id).Enabled = true;   // (1.9.1) every kind comes off: switched on here
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, mine, Now, local));
        Assert.NotEqual(AlertDecision.SourceOff, AlertFilter.Decide(s, other, Now, local));
    }

    [Fact]
    public void The_security_window_lists_the_attacks_on_yours()
    {
        string json = "{\"level\":\"crit\",\"alerts\":[],\"events\":[],\"hours\":[],\"sources\":{},\"mine\":["
            + "{\"at\":1796158700,\"kind\":\"deauth_flood\",\"what\":\"device\",\"name\":\"Jana's phone\",\"ssid\":\"HomeNet\",\"gateway\":\"Attic\",\"severity\":\"high\"},"
            + "{\"at\":1796158600,\"kind\":\"own_deauth\",\"what\":\"ap\",\"name\":\"Hall AP\",\"severity\":\"high\"},"
            + "{\"at\":1796158500,\"kind\":\"Bad Kind!\",\"what\":\"device\",\"name\":\"x\"},"
            + "{\"at\":1796158400,\"kind\":\"deauth_flood\",\"what\":\"device\",\"name\":\"\"},"
            + "{\"kind\":\"deauth_flood\",\"what\":\"device\",\"name\":\"no time\"}]}";
        var d = (SecurityData)ProtocolParser.Topic(TopicNames.Security, JsonDocument.Parse(json).RootElement).Data;
        Assert.Equal(new[] { "Jana's phone", "Hall AP" }, d.Mine.Select(m => m.Name));
        Assert.True(d.Mine[1].Ap);
        var v = TopicViews.Security(d, DateTimeOffset.FromUnixTimeSeconds(1796158800));
        Assert.Equal(2, v.Mine.Count);
        Assert.Equal("your device on HomeNet · Deauthentication flood · heard by Attic", v.Mine[0].Sub);
        Assert.Equal("your access point · Attack on your network", v.Mine[1].Sub);
        Assert.StartsWith("2 attacks on your devices", v.Summary);
        // an older ZIGMon: none, nothing said
        var old = (SecurityData)ProtocolParser.Topic(TopicNames.Security, JsonDocument.Parse("{\"level\":\"ok\",\"alerts\":[],\"events\":[]}").RootElement).Data;
        Assert.Empty(old.Mine);
        Assert.DoesNotContain("attack", TopicViews.Security(old, Now).Summary);
    }
}
