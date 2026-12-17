using System;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>
/// (1.9.0, ZIGMon 5.76) An ESP32 gateway's EFR32 radio - its Zigbee monitor and Interference guard - on its card in the
/// Gateways window and as "Zigbee &amp; radio" in the tray's overview: the worst state first, bounded numbers, nothing
/// shown for a gateway that runs neither.
/// </summary>
public class RadioTests
{
    private static readonly DateTimeOffset Now = DateTimeOffset.FromUnixTimeSeconds(1_800_000_000);

    private static GatewayCard Card(string zradio)
    {
        using var doc = JsonDocument.Parse("{\"ok\":true,\"at\":1800000000,\"ok_n\":1,\"total\":1,\"gateways\":[" +
            "{\"id\":\"g00000000000a\",\"name\":\"Hall\",\"level\":\"ok\",\"online\":true,\"net\":\"eth\",\"radio\":\"running\"" +
            (zradio.Length > 0 ? ",\"zradio\":" + zradio : "") + "}]}");
        var d = (GatewaysData)ProtocolParser.Topic(TopicNames.Gateways, doc.RootElement).Data;
        return TopicViews.Gateways(d, Now).Cards[0];
    }

    [Fact]
    public void A_quiet_network_says_so_with_its_facts()
    {
        var c = Card("{\"devices\":23,\"unknown\":0,\"channel\":15,\"per_min\":214,\"airtime\":4,\"acked\":97,\"open\":false}");
        Assert.True(c.HasRadioPanel);
        var p = c.RadioPanel!;
        Assert.Equal(("Quiet", Tones.Ok), (p.State, p.Tone));
        Assert.Equal("Channel 15 · busy 4 % of the time", p.Line);
        Assert.Equal(new[] { "Zigbee devices", "Traffic", "Delivered" }, p.Chips.Select(x => x.Label).ToArray());
        Assert.Equal(("23", "214/min", "97 %"), (p.Chips[0].Value, p.Chips[1].Value, p.Chips[2].Value));
    }

    [Fact]
    public void Jamming_comes_first_then_interference_then_an_open_network()
    {
        var j = Card("{\"devices\":23,\"unknown\":2,\"open\":true,\"guard\":true,\"noise\":-60,\"baseline\":-95,\"guard_channel\":15," +
                     "\"interference\":true,\"jamming\":true,\"best\":25,\"gain\":20}").RadioPanel!;
        Assert.Equal(("Jamming", Tones.Crit), (j.State, j.Tone));
        Assert.Contains(j.Chips, x => x.Label == "Noise · ch 15" && x.Value == "-60 dBm (+35)" && x.Tone == Tones.Crit);
        Assert.Contains(j.Chips, x => x.Label == "Quieter" && x.Value == "channel 25 · 20 dB");
        var i = Card("{\"guard\":true,\"noise\":-74,\"baseline\":-95,\"guard_channel\":15,\"interference\":true}").RadioPanel!;
        Assert.Equal(("Interference", Tones.Warn), (i.State, i.Tone));
        var o = Card("{\"devices\":5,\"open\":true}").RadioPanel!;
        Assert.Equal("Open for joining", o.State);
        var u = Card("{\"devices\":5,\"unknown\":1}").RadioPanel!;
        Assert.Equal(("1 device not known", Tones.Warn), (u.State, u.Tone));
    }

    [Fact]
    public void Nothing_for_a_gateway_without_them_and_nonsense_is_dropped()
    {
        Assert.False(Card("").HasRadioPanel);
        Assert.False(Card("{}").HasRadioPanel);
        Assert.False(Card("[1,2]").HasRadioPanel);
        var c = Card("{\"devices\":-5,\"channel\":99,\"per_min\":12,\"noise\":500,\"acked\":300}").RadioPanel!;
        Assert.DoesNotContain(c.Chips, x => x.Label == "Zigbee devices" || x.Label.StartsWith("Noise") || x.Label == "Delivered");
        Assert.Equal("Listening.", c.Line);
    }

    [Fact]
    public void The_tray_shows_the_radios_worst_first_and_opens_the_gateways()
    {
        var h = ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.76\",\"house\":\"T\"," +
            "\"key\":{\"name\":\"PC\",\"devices\":3,\"hint\":\"ab\"},\"boot\":\"b\",\"seq\":1,\"overview\":{\"at\":1800000000," +
            "\"batteries\":{\"count\":0,\"below\":30,\"devices\":[]},\"offline\":{\"count\":0,\"devices\":[]},\"alerts\":{\"count\":0,\"items\":[]}," +
            "\"radio\":[{\"name\":\"Hall\",\"devices\":20,\"unknown\":0},{\"name\":\"Attic\",\"guard\":true,\"noise\":-60,\"jamming\":true}," +
            "{\"devices\":3},{\"name\":\"Cellar\",\"devices\":4},{\"name\":\"Fourth\",\"devices\":1}]}}").RootElement);
        var v = TrayOverviewModel.View(h.Overview, true, Now);
        var g = v.Groups.Single(x => x.Id == "radio");
        Assert.Equal(("Zigbee & radio", OverviewTone.Crit, TopicNames.Gateways), (g.Title, g.Tone, g.Topic));
        Assert.Equal(new[] { "Attic · -60 dBm", "Hall · 20 Zigbee devices", "Cellar · 4 Zigbee devices" }, g.Lines.Select(l => l.Text).ToArray());
        Assert.Equal("Jamming", g.Lines[0].Note);
        Assert.All(g.Lines, l => Assert.Equal(TopicNames.Gateways, l.Topic));
        // an older ZIGMon (no "radio"): no group
        var old = ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.75\",\"house\":\"T\"," +
            "\"key\":{\"name\":\"PC\",\"devices\":3,\"hint\":\"ab\"},\"boot\":\"b\",\"seq\":1,\"overview\":{\"at\":1800000000}}").RootElement);
        Assert.DoesNotContain(TrayOverviewModel.View(old.Overview, true, Now).Groups, x => x.Id == "radio");
    }
}
