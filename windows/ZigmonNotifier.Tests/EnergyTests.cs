using System;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>(1.8.0, ZIGMon 5.68) The Energy and prices window: the topic read strictly, and its words and figures.</summary>
public class EnergyTests
{
    private static readonly DateTimeOffset Now = DateTimeOffset.FromUnixTimeSeconds(1796220000);

    private static string Sample(bool spot = true, bool price = true)
    {
        long t = Now.ToUnixTimeSeconds();
        var days = Enumerable.Range(0, 30).Select(i => new { ts = t - (29 - i) * 86400, kwh = i == 29 ? 4.2 : 9.0, cost = price ? (double?)(i == 29 ? 27.3 : 58.5) : null });
        var months = Enumerable.Range(0, 12).Select(i => new { ts = t - (11 - i) * 30 * 86400, kwh = 270.0, cost = price ? (double?)1755.0 : null });
        var o = new
        {
            ok = true, topic = "energy", at = t, currency = price ? "Kč" : null, price_per_kwh = price ? (double?)6.5 : null, standing = price ? (double?)150 : null,
            power_w = 1234.5,
            periods = new
            {
                today = new { kwh = 4.2, cost = price ? (double?)27.3 : null }, yesterday = new { kwh = 9.0, cost = price ? (double?)58.5 : null },
                month = new { kwh = 18.0, cost = price ? (double?)117.0 : null }, last_month = new { kwh = 270.0, cost = price ? (double?)1755.0 : null },
                year = new { kwh = 3000.0, cost = price ? (double?)19500.0 : null }, last_year = new { kwh = 3300.0, cost = price ? (double?)21450.0 : null },
            },
            forecast = new { a_day_kwh = 9.0, today_kwh = 8.0, today_cost = price ? (double?)52.0 : null, month_kwh = 279.0, month_cost = price ? (double?)1963.5 : null,
                year_kwh = 3300.0, year_cost = price ? (double?)23250.0 : null, vs_last_month = 3.3, days_in = 2.4, days_total = 31 },
            devices = new object[]
            {
                new { name = "Boiler", room = "Bathroom", kind = "socket", w = 1000.0, on = true, today_kwh = 3.0, yesterday_kwh = 8.0, month_kwh = 15.0,
                    last_month_kwh = 240.0, year_kwh = 2600.0, today_cost = 19.5, month_cost = 97.5, year_cost = 16900.0, share = 83.3 },
                new { name = "Desk lamp", room = (string?)null, kind = "light", w = 0.0, on = false, today_kwh = 0.05, yesterday_kwh = 0.05, month_kwh = 0.1,
                    last_month_kwh = 1.5, year_kwh = 20.0, today_cost = 0.3, month_cost = 0.7, year_cost = 130.0, share = 0.6 },
                new { name = "", kind = "socket", share = 5.0 },          // no name: left out
            },
            devices_total = 5,
            days, months,
            typical = Enumerable.Range(0, 24).Select(h => (double?)(h >= 22 || h < 6 ? 1040.0 : 40.0)).ToArray(),
            spot = spot ? new
            {
                unit = "CZK/kWh", now = 5.0, until = t + 600,
                today = Enumerable.Range(0, 48).Select(i => new object[] { t - 4 * 3600 + i * 900, t - 4 * 3600 + (i + 1) * 900, i == 30 ? 1.0 : 4.0 }).ToArray(),
                tomorrow = Array.Empty<object>(), low = 1.0, high = 5.0, avg = 3.9,
                cheapest = new object[] { new { hours = 1, start = t + 3600, end = t + 7200, price = 1.5 }, new { hours = 2, start = t + 3600, end = t + 10800, price = 2.0 } },
            } : null,
        };
        return JsonSerializer.Serialize(o);
    }

    private static EnergyData Parse(string json)
    {
        using var doc = JsonDocument.Parse(json);
        var snap = ProtocolParser.Topic(TopicNames.Energy, doc.RootElement);
        return Assert.IsType<EnergyData>(snap.Data);
    }

    [Fact]
    public void TheTopicIsReadStrictly()
    {
        var d = Parse(Sample());
        Assert.Equal("Kč", d.Currency);
        Assert.Equal(6.5, d.Price);
        Assert.Equal(1234.5, d.PowerW);
        Assert.Equal(9.0, d.Period("yesterday").Kwh);
        Assert.Equal(2, d.Devices.Count);                          // the nameless one left out
        Assert.Equal(5, d.DevicesTotal);
        Assert.Equal(30, d.Days.Count);
        Assert.Equal(12, d.Months.Count);
        Assert.Equal(24, d.Typical.Count);
        Assert.NotNull(d.Spot);
        Assert.Equal(48, d.Spot!.Today.Count);
        Assert.Equal(2, d.Spot.Cheapest.Count);
        Assert.Equal(31, d.Forecast.DaysTotal);
        Assert.True(TopicNames.IsTopic(TopicNames.Energy) && TopicNames.IsAppOnly(TopicNames.Energy) && TopicNames.NeedsListed(TopicNames.Energy));
        Assert.Equal("Energy & prices", TopicNames.Title(TopicNames.Energy));
        Assert.Contains(TrayWindows.Order, o => o.Topic == TopicNames.Energy);
    }

    [Fact]
    public void RubbishIsLeftOut()
    {
        string bad = "{\"ok\":true,\"topic\":\"energy\",\"periods\":{\"today\":{\"kwh\":-5},\"month\":{\"kwh\":\"x\"}},\"days\":[{\"ts\":12,\"kwh\":3},{\"kwh\":1}],"
            + "\"typical\":[1,2,3],\"spot\":{\"today\":[[1796220000,1796219000,4],[1796220000,1796220900,\"x\"]],\"cheapest\":[{\"hours\":99}]},"
            + "\"devices\":[{\"name\":\"\\u202eevil\",\"kind\":\"toaster\",\"share\":900}]}";
        var d = Parse(bad);
        Assert.Equal(0, d.Period("today").Kwh);
        Assert.Empty(d.Days);
        Assert.Empty(d.Typical);
        Assert.Empty(d.Spot!.Today);
        Assert.Empty(d.Spot.Cheapest);
        Assert.Single(d.Devices);
        Assert.Equal("socket", d.Devices[0].Kind);
        Assert.Equal(100, d.Devices[0].Share);
        Assert.DoesNotContain('\u202e', d.Devices[0].Name);
    }

    [Fact]
    public void TheWindowsWordsWithAPriceAndSpot()
    {
        var v = EnergyViews.Build(Parse(Sample()), Now);
        Assert.Equal(4, v.Tiles.Count);
        Assert.Equal("Today", v.Tiles[0].Label);
        Assert.Equal("27.30 Kč", v.Tiles[0].Value);
        Assert.Contains("4.20 kWh", v.Tiles[0].Sub);
        Assert.Equal("1964 Kč", v.Tiles[2].Value);
        Assert.Contains("vs. last month", v.Tiles[2].Delta);
        Assert.Equal("Price now", v.Tiles[3].Label);
        Assert.Equal("5.00 CZK/kWh", v.Tiles[3].Value);
        Assert.Equal(Tones.Crit, v.Tiles[3].Tone);                 // well above today's average
        Assert.True(v.HasCost && v.HasSpot);
        Assert.Equal(2, v.Devices.Count);
        Assert.Equal("Boiler", v.Devices[0].Name);
        Assert.Equal(1.0, v.Devices[0].Fraction);
        Assert.Equal("83 %", v.Devices[0].Share);
        Assert.Equal("0.6 %", v.Devices[1].Share);
        Assert.Equal("and 3 more", v.DevicesMore);
        Assert.Equal(30, v.DaysCost.Count);
        Assert.True(v.DaysCost[^1].Current && v.DaysCost[^1].Label == "today");
        Assert.Contains("a day on average 9.00 kWh", v.DaysAverage);
        Assert.Equal(24, v.Typical.Count);
        Assert.Contains("most between", v.TypicalPeak);
        Assert.Equal(3, v.Heading.Count);
        Assert.Equal(2, v.Cheapest.Count);
        Assert.Equal("1 hour", v.Cheapest[0].Hours);
        Assert.Contains("70 % less than now", v.Cheapest[0].Saving);
        Assert.Contains("27.30 Kč today", v.Summary);
    }

    [Fact]
    public void WithoutAPriceTheKilowattHoursAndAWordAboutIt()
    {
        var v = EnergyViews.Build(Parse(Sample(spot: false, price: false)), Now);
        Assert.False(v.HasCost);
        Assert.False(v.HasSpot);
        Assert.Equal("4.20 kWh", v.Tiles[0].Value);
        Assert.Equal("Your price", v.Tiles[3].Label);
        Assert.Equal("not set", v.Tiles[3].Value);
        Assert.Contains("No price is set", v.PriceNote);
        Assert.Empty(v.Cheapest);
        Assert.All(v.Devices, r => Assert.Equal("", r.Cost));
    }

    [Theory]
    [InlineData(110, 100, "↑ 10 %", Tones.Warn)]
    [InlineData(80, 100, "↓ 20 %", Tones.Ok)]
    [InlineData(101, 100, "≈ same as before", Tones.Muted)]
    [InlineData(5, 0, "", "")]
    public void ADeltaSaysWhetherItIsGoodNews(double now, double before, string text, string tone)
    {
        var (t, to) = EnergyViews.Delta(now, before);
        Assert.Equal(text, t);
        Assert.Equal(tone, to);
    }
}
