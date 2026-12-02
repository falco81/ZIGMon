using System;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>
/// (1.8.0, ZIGMon 5.68) A device's details on a click and its name changed from the app - both ZIGMon's to allow
/// (controls.details, controls.configure): read from hello, asked by POST with the device's id only, ZIGMon's refusal
/// said in its words; the rows of the windows carry the id a click asks about.
/// </summary>
public class DeviceDetailTests
{
    private static readonly DateTimeOffset Now = new(2026, 12, 2, 18, 0, 0, TimeSpan.Zero);
    private static long T(int minutesAgo) => Now.AddMinutes(-minutesAgo).ToUnixTimeSeconds();

    private static HelloInfo Hello(string controls) =>
        ProtocolParser.Hello(JsonDocument.Parse("{\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.68\",\"house\":\"h\","
            + "\"key\":{\"name\":\"k\",\"devices\":1},\"boot\":\"ab\",\"seq\":1,\"topics\":{\"view\":true,\"ack\":false},\"controls\":" + controls + "}").RootElement);

    [Fact]
    public void HelloSaysWhetherDetailsAndRenamingAreAllowed()
    {
        var off = Hello("{\"switch\":false,\"hush\":false,\"topics\":[]}").Controls;
        Assert.False(off.Details);
        Assert.False(off.Configure);
        var on = Hello("{\"switch\":false,\"hush\":false,\"details\":true,\"configure\":false,\"topics\":[]}").Controls;
        Assert.True(on.Details);
        Assert.False(on.Configure);
        var both = Hello("{\"details\":false,\"configure\":true,\"topics\":[]}").Controls;
        Assert.True(both.Configure);
        Assert.True(both.Details);                 // renaming opens the details
        Assert.NotEqual(off, on);                  // a change is a change: the windows follow it
        var junk = Hello("{\"details\":\"yes\",\"configure\":1,\"topics\":[]}").Controls;
        Assert.False(junk.Details || junk.Configure);
    }

    [Fact]
    public void TheIdsAndNamesTheAppSends()
    {
        Assert.True(DeviceRefs.IsValid("0x00158d0001a2b3c4"));
        Assert.True(DeviceRefs.IsValid("zab12cd34ef56"));
        Assert.True(DeviceRefs.IsValid("p0123456789ab"));
        Assert.False(DeviceRefs.IsValid(""));
        Assert.False(DeviceRefs.IsValid(null));
        Assert.False(DeviceRefs.IsValid("a b"));
        Assert.False(DeviceRefs.IsValid("../x?y=1"));
        Assert.False(DeviceRefs.IsValid(new string('a', 121)));
        Assert.True(DeviceRefs.IsName("Kuchyň okno"));
        Assert.True(DeviceRefs.IsName(""));        // its own name back
        Assert.False(DeviceRefs.IsName("a<b>"));
        Assert.False(DeviceRefs.IsName(new string('x', 61)));
    }

    private const string DetailJson = """
        {"ok":true,"id":"zab12cd34ef56","name":"PIR Chodba","room":"Hall","source":"zigbee","kind":"EndDevice",
         "model":"RTCGQ11LM","vendor":"Aqara","online":true,"last_seen":LS,"first_seen":FS,"battery":23,"linkquality":72,
         "via":"Router Obyvak","level":"warn","reasons":["battery low (23 %)"],"headline":"no motion",
         "readings":[{"label":"Occupancy","value":"no"},{"label":"Temperature","value":"21.5 °C"},{"label":"","value":"x"}],
         "events":[{"at":E1,"text":"motion","level":"info"},{"at":E2,"text":"battery low","level":"warn"},{"at":"bad","text":"x"}],
         "trend":{"label":"Temperature","unit":"°C","points":[[P1,21.0],[P2,22.5],[P3,"x"],[P4,20.5]]},
         "can_rename":true}
        """;

    private static string Detail() => DetailJson.Replace("LS", T(3).ToString()).Replace("FS", T(60 * 24 * 40).ToString())
        .Replace("E1", T(10).ToString()).Replace("E2", T(90).ToString())
        .Replace("P1", T(600).ToString()).Replace("P2", T(300).ToString()).Replace("P3", T(200).ToString()).Replace("P4", T(5).ToString());

    [Fact]
    public void ADetailIsReadStrictlyAndShownInWords()
    {
        using var doc = JsonDocument.Parse(Detail());
        var d = ProtocolParser.ParseDetail(doc.RootElement, "zab12cd34ef56")!;
        Assert.Equal("PIR Chodba", d.Name);
        Assert.Equal("Hall", d.Room);
        Assert.Equal(2, d.Readings.Count);         // the one without a label left out
        Assert.Equal(2, d.Events.Count);           // the one without a time left out
        Assert.Equal(3, d.Trend!.Points.Count);    // the one not a number left out
        Assert.True(d.CanRename);
        var v = DetailViews.Build(d, Now);
        Assert.Equal("Check it", v.StateWord);
        Assert.Equal(Tones.Warn, v.Tone);
        Assert.Equal("Hall · Zigbee", v.Sub);
        Assert.Contains(v.Facts, f => f.Label == "Battery" && f.Value == "23 %" && f.Tone == Tones.Warn);
        Assert.Contains(v.Facts, f => f.Label == "Link" && f.Value == "72 LQI" && f.Tone == Tones.Warn);
        Assert.Contains(v.Facts, f => f.Label == "Through" && f.Value == "Router Obyvak");
        Assert.Contains(v.Facts, f => f.Label == "Model" && f.Value == "Aqara RTCGQ11LM");
        Assert.Equal("battery low", v.Events[1].Text);
        Assert.Equal(Tones.Warn, v.Events[1].Tone);
        Assert.Equal("motion", v.Events[0].Text);  // the newest first
        Assert.True(v.HasTrend);
        Assert.Equal("20.5 – 22.5 °C", v.TrendRange);
        Assert.Equal("°C", v.TrendUnit);
        Assert.Contains("battery low (23 %)", v.Notes);

        using var off = JsonDocument.Parse("{\"ok\":true,\"name\":\"X\",\"online\":false,\"level\":\"ok\"}");
        var o = DetailViews.Build(ProtocolParser.ParseDetail(off.RootElement, "zab12cd34ef56")!, Now);
        Assert.Equal("Offline", o.StateWord);
        Assert.Equal(Tones.Crit, o.Tone);
        Assert.False(o.HasTrend);
        Assert.False(o.CanRename);
        Assert.Equal("never", o.Facts.Single(f => f.Label == "Last heard").Value);
    }

    [Fact]
    public async Task DetailsAreAskedByPostWithTheIdOnlyAndARefusalIsSaid()
    {
        var fake = new FakeZigmon
        {
            DeviceAnswer = (what, body) => what == "topic-detail" && body.GetProperty("id").GetString() == "zab12cd34ef56"
                ? (200, Detail())
                : (403, "{\"ok\":false,\"allowed\":false,\"error\":\"This desktop app may not show a device's details - an administrator allows it in ZIGMon.\"}"),
        };
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var (d, _) = await client.DetailAsync("zab12cd34ef56", CancellationToken.None);
        Assert.Equal("PIR Chodba", d!.Name);
        var (what, body) = fake.DeviceBodies.Single();
        Assert.Equal("topic-detail", what);
        Assert.Equal("{\"id\":\"zab12cd34ef56\"}", body);
        Assert.Equal("POST", fake.Methods.Last());
        var (none, said) = await client.DetailAsync("zffffffffffff", CancellationToken.None);
        Assert.Null(none);
        Assert.Contains("may not show a device's details", said);
        var (bad, why) = await client.DetailAsync("a b", CancellationToken.None);
        Assert.Null(bad);
        Assert.Equal(2, fake.DeviceBodies.Count);  // never asked with an id it would not send
        Assert.NotEmpty(why);
    }

    [Fact]
    public async Task ARenameIsSentAndItsAnswerSaid()
    {
        var fake = new FakeZigmon
        {
            DeviceAnswer = (what, body) => body.GetProperty("name").GetString() == "Chodba PIR"
                ? (200, "{\"ok\":true,\"id\":\"zab12cd34ef56\",\"name\":\"Chodba PIR\",\"said\":\"renamed to Chodba PIR\"}")
                : (403, "{\"ok\":false,\"allowed\":false,\"error\":\"This desktop app may not rename devices.\"}"),
        };
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var (ok, said, name) = await client.RenameAsync("zab12cd34ef56", "  Chodba PIR ", CancellationToken.None);
        Assert.True(ok);
        Assert.Equal("Renamed to Chodba PIR.", said);
        Assert.Equal("Chodba PIR", name);
        Assert.Equal("{\"id\":\"zab12cd34ef56\",\"name\":\"Chodba PIR\"}", fake.DeviceBodies.Single().Body);
        var (ok2, said2, _) = await client.RenameAsync("zab12cd34ef56", "Other", CancellationToken.None);
        Assert.False(ok2);
        Assert.Contains("may not rename", said2);
        var (ok3, _, _) = await client.RenameAsync("zab12cd34ef56", "<script>", CancellationToken.None);
        Assert.False(ok3);
        Assert.Equal(2, fake.DeviceBodies.Count);
    }

    [Fact]
    public void TheWindowsRowsCarryTheIdAClickAsksAbout()
    {
        using var b = JsonDocument.Parse("{\"ok\":true,\"topic\":\"batteries\",\"devices\":[{\"name\":\"PIR\",\"pct\":20,\"band\":\"warn\",\"ref\":\"zab12cd34ef56\"},"
            + "{\"name\":\"Old\",\"pct\":90,\"band\":\"ok\",\"ref\":\"192.168.1.2\"}],\"warn\":30,\"crit\":15}");
        var bv = TopicViews.Batteries((BatteriesData)ProtocolParser.Topic(TopicNames.Batteries, b.RootElement).Data, Now);
        Assert.Equal("zab12cd34ef56", ((IDeviceRef)bv.Rows.Single(r => r.Name == "PIR")).DeviceRef);
        Assert.Null(((IDeviceRef)bv.Rows.Single(r => r.Name == "Old")).DeviceRef);    // never anything but an opaque id
        using var o = JsonDocument.Parse("{\"ok\":true,\"topic\":\"offline\",\"devices\":[{\"name\":\"Lamp\",\"kind\":\"zigbee\",\"ref\":\"z0123456789ab\"}],\"count\":1,\"total\":5}");
        var ov = NativeViews.Offline((OfflineData)ProtocolParser.Topic(TopicNames.Offline, o.RootElement).Data, Now);
        Assert.Equal("z0123456789ab", ((IDeviceRef)ov.Rows.Single()).DeviceRef);
        using var z = JsonDocument.Parse("{\"ok\":true,\"topic\":\"zigbee\",\"devices\":[{\"name\":\"Plug\",\"online\":true,\"role\":\"router\",\"id\":\"zfedcba987654\"}]}");
        var zv = TopicViews.Zigbee((ZigbeeData)ProtocolParser.Topic(TopicNames.Zigbee, z.RootElement).Data, Now);
        Assert.Equal("zfedcba987654", ((IDeviceRef)zv.Rows.Single()).DeviceRef);
        using var op = JsonDocument.Parse("{\"ok\":true,\"topic\":\"openings\",\"sensors\":[{\"name\":\"Door\",\"open\":true,\"kind\":\"door\",\"ref\":\"z00000000000a\"}],\"recent\":[]}");
        var opv = TopicViews.Openings((OpeningsData)ProtocolParser.Topic(TopicNames.Openings, op.RootElement).Data, Now);
        Assert.Equal("z00000000000a", ((IDeviceRef)opv.Rooms.Single().Rows.Single()).DeviceRef);
    }
}
