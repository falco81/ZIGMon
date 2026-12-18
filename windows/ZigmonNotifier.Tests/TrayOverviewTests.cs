using System;
using System.Globalization;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>
/// (1.4.7) The overview in the tray menu (hello.overview, ZIGMon 5.63) and a standing alert as a card with a
/// Show button that opens it on the dashboard - and nothing but the dashboard.
/// </summary>
public class TrayOverviewTests
{
    private static readonly DateTimeOffset Now = DateTimeOffset.FromUnixTimeSeconds(1_800_000_000);
    private static long T(int secondsAgo) => Now.ToUnixTimeSeconds() - secondsAgo;

    private static HelloInfo Hello(string overview) =>
        ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.63\",\"house\":\"Test House\","
            + "\"key\":{\"name\":\"Office PC\",\"devices\":3,\"hint\":\"ab\"},\"boot\":\"b00t\",\"seq\":7" + overview + "}").RootElement);

    private static string Full() =>
        ",\"overview\":{\"at\":" + T(0) + ",\"power\":{\"w\":1234.5,\"on\":2,\"metered\":3,\"history\":["
        + string.Join(",", Enumerable.Range(0, 60).Select(i => "[" + T(3600 - i * 60) + "," + (100 + i) + "]")) + "]},"
        + "\"batteries\":{\"count\":7,\"below\":30,\"devices\":[{\"name\":\"Window Kids\",\"pct\":5},{\"name\":\"Smoke Kitchen\",\"pct\":8},"
        + "{\"name\":\"Door Front\",\"pct\":12},{\"name\":\"Thermo Cellar\",\"pct\":20},{\"name\":\"Motion Hall\",\"pct\":25},"
        + "{\"name\":\"Sixth One\",\"pct\":26},{\"name\":\"Bad Pct\",\"pct\":140}]},"
        + "\"offline\":{\"count\":2,\"devices\":[{\"name\":\"Never Heard\",\"at\":null},{\"name\":\"Thermo Garage\",\"at\":" + T(7200) + "}]},"
        + "\"alerts\":{\"count\":2,\"items\":[{\"text\":\"Wi-Fi (Sniffer): evil twin of HomeNet\",\"level\":\"crit\",\"at\":" + T(300)
        + ",\"link\":\"#alerts/ab12cd34\"},{\"text\":\"Water at Leak Bath\",\"level\":\"warn\",\"at\":" + T(7000) + ",\"link\":\"https://evil.example/x\"}]}}";

    [Fact]
    public void WithoutTheGrantThereIsNoSection()
    {
        var h = Hello("");
        Assert.Null(h.Overview);
        var v = TrayOverviewModel.View(h.Overview, connected: true, Now);
        Assert.False(v.Visible);
        Assert.Empty(v.Groups); // no empty box
        Assert.Null(Hello(",\"overview\":null").Overview);
        Assert.Null(Hello(",\"overview\":[1,2]").Overview);
    }

    [Fact]
    public void NotConnectedTheSectionIsHiddenToo()
    {
        var h = Hello(Full());
        Assert.NotNull(h.Overview);
        Assert.False(TrayOverviewModel.View(h.Overview, connected: false, Now).Visible);
    }

    [Fact]
    public void TheFourGroupsInOrderWithTheirFiguresAndLinks()
    {
        var v = TrayOverviewModel.View(Hello(Full()).Overview, true, Now);
        Assert.True(v.Visible);
        Assert.Equal(new[] { "power", "batteries", "offline", "alerts" }, v.Groups.Select(g => g.Id));
        var p = v.Groups[0];
        Assert.Equal("1.23 kW", p.Figure);
        Assert.Equal("2 of 3 on", p.Empty);
        Assert.Equal("#plugs", p.Link);

        var b = v.Groups[1];
        Assert.Equal("7", b.Figure);
        Assert.Equal(OverviewTone.Warn, b.Tone);
        Assert.Equal(5, b.Lines.Count); // at most five, whatever is sent
        Assert.Equal(new[] { "Window Kids", "Smoke Kitchen", "Door Front", "Thermo Cellar", "Motion Hall" }, b.Lines.Select(l => l.Text));
        Assert.Equal("5 %", b.Lines[0].Note);
        Assert.Equal(OverviewTone.Crit, b.Lines[0].Tone);   // at or below 15 %: red
        Assert.Equal(OverviewTone.Warn, b.Lines[4].Tone);
        Assert.Equal(2, b.More);                            // "and 2 more"
        Assert.All(b.Lines, l => Assert.Equal("#devices", l.Link));

        var o = v.Groups[2];
        Assert.Equal("2", o.Figure);
        Assert.Equal(OverviewTone.Crit, o.Tone);
        Assert.Equal("never heard", o.Lines[0].Note);
        Assert.Equal("seen 2 h ago", o.Lines[1].Note);

        var a = v.Groups[3];
        Assert.Equal(OverviewTone.Crit, a.Tone);
        Assert.Equal("5 min ago", a.Lines[0].Note);
        Assert.Equal(OverviewTone.Crit, a.Lines[0].Tone);
        Assert.Equal(OverviewTone.Warn, a.Lines[1].Tone);
        Assert.Equal("#alerts/ab12cd34", a.Lines[0].Link);
        Assert.Equal("#overview", a.Lines[1].Link);        // a whole address from the payload is never kept
        Assert.Equal("Updated just now", v.Updated);
    }

    [Fact]
    public void EmptyGroupsSayAllIsWell()
    {
        var h = Hello(",\"overview\":{\"at\":" + T(90) + ",\"power\":null,\"batteries\":{\"count\":0,\"below\":25,\"devices\":[]},"
            + "\"offline\":{\"count\":0,\"devices\":[]},\"alerts\":{\"count\":0,\"items\":[]}}");
        var v = TrayOverviewModel.View(h.Overview, true, Now);
        Assert.True(v.Visible);
        Assert.Equal(new[] { "batteries", "offline", "alerts" }, v.Groups.Select(g => g.Id)); // no metered socket: no power row
        Assert.Equal("All above 25 %", v.Groups[0].Empty);
        Assert.Equal("All online", v.Groups[1].Empty);
        Assert.Equal("None standing", v.Groups[2].Empty);
        Assert.All(v.Groups, g => Assert.Equal(OverviewTone.Ok, g.Tone));
        Assert.Empty(v.Spark);
        Assert.Equal("Updated 1 min ago", v.Updated);
    }

    [Theory]
    [InlineData(0, "0 W")]
    [InlineData(845.4, "845 W")]
    [InlineData(999.4, "999 W")]
    [InlineData(1250, "1.25 kW")]
    [InlineData(12400, "12.4 kW")]
    [InlineData(-3, "0 W")]
    [InlineData(double.NaN, "0 W")]
    public void WattsAreShort(double w, string text) => Assert.Equal(text, TrayOverviewModel.Watts(w));

    [Fact]
    public void TheSparklineIsTheLastHourThinnedToItsPeaks()
    {
        var o = Hello(Full()).Overview!;
        var s = TrayOverviewModel.Spark(o.Power, Now);
        Assert.Equal(TrayOverviewModel.SparkPoints, s.Count);
        Assert.Equal(1.0, s[^1]);                          // the highest minute is the top
        Assert.True(s.Zip(s.Skip(1)).All(x => x.First <= x.Second)); // it rose all hour
        Assert.All(s, x => Assert.InRange(x, 0.0, 1.0));
        var one = o.Power! with { History = new[] { (Now, 5.0) } };
        Assert.Empty(TrayOverviewModel.Spark(one, Now));     // one reading: no line
        var old = o.Power! with { History = o.Power!.History.Select(x => (x.At.AddHours(-3), x.Watts)).ToList() };
        Assert.Empty(TrayOverviewModel.Spark(old, Now));     // nothing from the last hour
    }

    // ---- the Show button: only ever the configured dashboard ------------------------------

    [Theory]
    [InlineData("#alerts/ab12cd34", "#alerts/ab12cd34")]
    [InlineData("#devices", "#devices")]
    [InlineData("/index.php", "/index.php")]
    [InlineData("https://evil.example/#alerts/1", "")]
    [InlineData("//evil.example/x", "")]
    [InlineData("javascript:alert(1)", "")]
    [InlineData("#alerts/../../x", "")]
    [InlineData("/a\\b", "")]
    [InlineData("alerts/1", "")]
    [InlineData("#a b", "")]
    [InlineData("", "")]
    public void OnlyAFragmentOrAPathIsKept(string link, string kept) => Assert.Equal(kept, AlertLinks.Clean(link));

    [Fact]
    public void TheAddressIsTheDashboardsOwn()
    {
        var home = ServerAddress.Parse("https://zigmon.example.net/house/");
        Assert.Equal("https://zigmon.example.net/house/#alerts/ab12cd34", AlertLinks.Resolve(home, "#alerts/ab12cd34")!.AbsoluteUri);
        Assert.Equal("https://zigmon.example.net/house/index.php", AlertLinks.Resolve(home, "/index.php")!.AbsoluteUri);
        Assert.Equal("https://zigmon.example.net/house/", AlertLinks.Resolve(home, "https://evil.example/")!.AbsoluteUri);
        Assert.Equal("https://zigmon.example.net/house/", AlertLinks.Resolve(home, "//evil.example/")!.AbsoluteUri);
        Assert.Null(AlertLinks.Resolve(null, "#alerts/x"));
    }

    private static TriggerEvent AlertEvent(string alertJson)
    {
        var w = ProtocolParser.Wait(JsonDocument.Parse("{\"ok\":true,\"boot\":\"b00t\",\"seq\":9,\"events\":[{\"seq\":9,\"at\":" + T(2)
            + ",\"device\":\"zigmon-alert\",\"name\":\"Evil twin of your Wi-Fi\",\"room\":null,\"kind\":\"alert\",\"key\":\"evil_twin\","
            + "\"active\":true,\"what\":\"x\"" + alertJson + "}]}").RootElement);
        return Assert.Single(w.Events);
    }

    [Fact]
    public void AnEvilTwinIsACriticalCardWithShow()
    {
        var e = AlertEvent(",\"alert\":{\"id\":\"ab12cd34\",\"level\":\"warn\",\"kind\":\"evil_twin\",\"title\":\"Evil twin of your Wi-Fi\","
            + "\"text\":\"Wi-Fi (Sniffer Attic): evil twin of HomeNet from … on channel 6\",\"link\":\"#alerts/ab12cd34\"}");
        Assert.Equal(SensorKinds.Alert, e.Kind);
        Assert.NotNull(e.Alert);
        var card = AlertCards.For(e, ServerAddress.Parse("https://zigmon.example.net"))!;
        Assert.True(card.High);                              // an evil twin is high severity whatever level it came with
        Assert.Equal(Palette.Crit, card.Accent);
        Assert.Equal("Critical", card.Label);
        Assert.Equal("Evil twin of your Wi-Fi", card.Headline);
        Assert.Equal("https://zigmon.example.net/#alerts/ab12cd34", card.ShowUri!.AbsoluteUri);
    }

    [Fact]
    public void AShowLinkFromThePayloadNeverLeavesTheDashboard()
    {
        var e = AlertEvent(",\"alert\":{\"id\":\"x1\",\"level\":\"crit\",\"kind\":\"alert\",\"title\":\"Security alert\","
            + "\"text\":\"Something\",\"link\":\"https://evil.example/phish\"}");
        var card = AlertCards.For(e, ServerAddress.Parse("https://zigmon.example.net"))!;
        Assert.Equal("https://zigmon.example.net/#alerts", card.ShowUri!.AbsoluteUri);
    }

    [Fact]
    public void AnAlertWithoutItsPayloadIsDroppedAndAnOlderKindIsUntouched()
    {
        var w = ProtocolParser.Wait(JsonDocument.Parse("{\"ok\":true,\"boot\":\"b\",\"seq\":3,\"events\":["
            + "{\"seq\":1,\"device\":\"zigmon-alert\",\"kind\":\"alert\",\"key\":\"x\",\"active\":true,\"what\":\"x\"},"
            + "{\"seq\":2,\"device\":\"0x1\",\"name\":\"Door\",\"kind\":\"contact\",\"key\":\"contact\",\"active\":true,\"what\":\"opened\"}]}").RootElement);
        var only = Assert.Single(w.Events);
        Assert.Equal(SensorKinds.Contact, only.Kind);
        Assert.Null(AlertCards.For(only, null));
    }

    [Fact]
    public void AnAlertShowsWhateverIsWatchedButWaitsWhilePaused()
    {
        var e = AlertEvent(",\"alert\":{\"id\":\"ab\",\"level\":\"crit\",\"kind\":\"evil_twin\",\"title\":\"t\",\"text\":\"x\",\"link\":\"#alerts/ab\"}");
        var s = new NotifierSettings();
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, e, Now));   // (1.9.1) its kind comes off
        s.Source(AlertSources.WifiTwin).Enabled = true;
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, e, Now));      // no sensor to watch
        s.PausedUntil = Now.AddMinutes(15);
        Assert.Equal(AlertDecision.Paused, AlertFilter.Decide(s, e, Now));
    }
}
