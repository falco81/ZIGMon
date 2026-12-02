using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.6.0: the Gateways window (the Gateway health key's own) and the Zigbee map (moved devices kept).</summary>
public class MapAndGatewaysTests
{
    private static readonly DateTimeOffset Now = new(2026, 12, 1, 18, 0, 0, TimeSpan.Zero);
    const string Coord = "z000000000c00", R1 = "z0000000000a1", R2 = "z0000000000a2", T1 = "z0000000000b1", T2 = "z0000000000b2", T3 = "z0000000000b3";

    private static ZigbeeData Mesh(bool coordRow = false)
    {
        var list = new List<ZigbeeDevice>();
        if (coordRow) list.Add(new ZigbeeDevice("Coordinator", null, true, "coordinator", null, Now, null, null, null, "ok") { Id = Coord });
        list.Add(new ZigbeeDevice("Router hall", "Hall", true, "router", 200, Now, null, "Coordinator", null, "ok")
            { Id = R1, ParentId = Coord, ParentRole = "coordinator", LinkLqi = 210, Link = "neighbour" });
        list.Add(new ZigbeeDevice("Router garage", "Garage", true, "router", 150, Now, null, "Router hall", null, "ok")
            { Id = R2, ParentId = R1, ParentRole = "router", LinkLqi = 140, Link = "neighbour" });
        list.Add(new ZigbeeDevice("Temp hall", "Hall", true, "end", 120, Now, null, "Router hall", 80, "ok")
            { Id = T1, ParentId = R1, ParentRole = "router", LinkLqi = 120, Link = "parent" });
        list.Add(new ZigbeeDevice("PIR garage", "Garage", true, "end", 60, Now, null, "Router garage", 40, "warn")
            { Id = T2, ParentId = R2, ParentRole = "router", LinkLqi = 60, Link = "parent" });
        list.Add(new ZigbeeDevice("Door", "Hall", false, "end", null, Now, Now, null, 90, "crit") { Id = T3 });
        return new ZigbeeData(list, true, "online");
    }

    [Fact]
    public void The_map_draws_a_coordinator_ZIGMon_named_but_did_not_list()
    {
        var (nodes, links) = ZigbeeMapModel.Build(Mesh());
        Assert.Equal(6, nodes.Count);
        var c = Assert.Single(nodes, n => n.Role == "coordinator");
        Assert.True(c.Placeholder);
        Assert.Equal(Coord, c.Id);
        Assert.Contains(links, l => l.From == R1 && l.To == Coord && l.Neighbour && l.Lqi == 210);
        Assert.Contains(links, l => l.From == T2 && l.To == R2 && !l.Neighbour && l.Lqi == 60);
        Assert.DoesNotContain(links, l => l.From == T3); // no scan, no link
        // listed: not drawn twice
        var (n2, _) = ZigbeeMapModel.Build(Mesh(coordRow: true));
        Assert.Single(n2, n => n.Role == "coordinator" && !n.Placeholder);
        Assert.Equal(new[] { T2, R2, R1, Coord }, ZigbeeMapModel.PathUp(T2, links));
    }

    [Fact]
    public void The_layout_is_the_same_every_time_and_keeps_its_shape()
    {
        var (a, la) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(a, la, null);
        var (b, lb) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(b, lb, null);
        Assert.Equal(a.Select(n => (n.Id, n.X, n.Y)), b.Select(n => (n.Id, n.X, n.Y)));
        var at = a.ToDictionary(n => n.Id);
        Assert.Equal((0.0, 0.0), (at[Coord].X, at[Coord].Y));
        double D(string x, string y) => Math.Sqrt(Math.Pow(at[x].X - at[y].X, 2) + Math.Pow(at[x].Y - at[y].Y, 2));
        Assert.True(D(R1, Coord) >= 300 && D(R2, Coord) >= 300, "the routers on a ring round the coordinator");
        Assert.True(D(T1, R1) < 200 && D(T2, R2) < 200, "an end device beside its router");
        Assert.True(at[T3].Y > at.Values.Where(n => n.Id != T3).Max(n => n.Y), "an unlinked device below the network");
        // nothing on top of anything
        foreach (var x in a) foreach (var y in a) if (x != y) Assert.True(D(x.Id, y.Id) > 20, x.Name + " on " + y.Name);
    }

    [Fact]
    public void A_moved_device_stays_where_it_was_put_and_its_children_follow()
    {
        var (a, la) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(a, la, null);
        var before = a.ToDictionary(n => n.Id, n => (n.X, n.Y));
        var places = new Dictionary<string, MapPlace> { [R2] = new MapPlace { X = 900, Y = -400 } };
        var (b, lb) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(b, lb, places);
        var at = b.ToDictionary(n => n.Id);
        Assert.Equal((900.0, -400.0), (at[R2].X, at[R2].Y));
        Assert.True(at[R2].Pinned);
        // the PIR (the garage router's) moved with it, by as much; the hall's did not
        Assert.Equal(before[T2].X + 900 - before[R2].X, at[T2].X, 1);
        Assert.Equal(before[T2].Y - 400 - before[R2].Y, at[T2].Y, 1);
        Assert.Equal(before[T1], (at[T1].X, at[T1].Y));
        Assert.False(at[T1].Pinned);
    }

    [Fact]
    public void Fit_shows_everything_and_link_tones()
    {
        var (a, la) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(a, la, null);
        var (z, cx, cy) = ZigbeeMapModel.Fit(a, 1000, 700);
        foreach (var n in a)
        {
            double sx = (n.X - cx) * z + 500, sy = (n.Y - cy) * z + 350;
            Assert.InRange(sx, 0, 1000);
            Assert.InRange(sy, 0, 700);
        }
        Assert.Equal(("ok", "warn", "crit", "none"), (ZigbeeMapModel.LinkTone(200), ZigbeeMapModel.LinkTone(100), ZigbeeMapModel.LinkTone(40), ZigbeeMapModel.LinkTone(null)));
    }

    [Fact]
    public void The_map_settings_are_kept_and_cleaned()
    {
        var dir = Path.Combine(Path.GetTempPath(), "zn-" + Guid.NewGuid().ToString("N"));
        var store = new SettingsStore(Path.Combine(dir, "settings.json"));
        try
        {
            var s = new NotifierSettings();
            s.ZigbeeMap.Places[R1] = new MapPlace { X = 12.34, Y = -56.78 };
            s.ZigbeeMap.Places["n:Old bulb"] = new MapPlace { X = 1, Y = 2 };
            s.ZigbeeMap.Zoom = 1.7;
            s.ZigbeeMap.ViewSet = true;
            store.Save(s);
            var b = store.Load(Now);
            Assert.Equal((12.3, -56.8), (b.ZigbeeMap.Places[R1].X, b.ZigbeeMap.Places[R1].Y));
            Assert.True(b.ZigbeeMap.Places.ContainsKey("n:Old bulb"));
            Assert.Equal((1.7, true), (b.ZigbeeMap.Zoom, b.ZigbeeMap.ViewSet));
            File.WriteAllText(store.Path, "{\"format\":1,\"zigbeeMap\":{\"places\":{\"bad\":{\"x\":1,\"y\":1},\"" + R2 + "\":{\"x\":1e9,\"y\":0},\""
                + T1 + "\":{\"x\":5,\"y\":6}},\"zoom\":99,\"centerX\":1e300}}");
            var c = store.Load(Now);
            Assert.Equal(new[] { T1 }, c.ZigbeeMap.Places.Keys.ToArray());
            Assert.Equal((ZigbeeMapModel.MaxZoom, 0.0), (c.ZigbeeMap.Zoom, c.ZigbeeMap.CenterX));
        }
        finally
        {
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
        }
    }

    [Fact]
    public void The_zigbee_answer_carries_the_map_ids()
    {
        using var doc = JsonDocument.Parse("{\"ok\":true,\"at\":1796000000,\"devices\":[" +
            "{\"name\":\"Temp hall\",\"online\":true,\"role\":\"end\",\"lqi\":120,\"id\":\"" + T1 + "\",\"parent_id\":\"" + R1 + "\",\"parent_role\":\"router\",\"link_lqi\":999,\"link\":\"parent\"}," +
            "{\"name\":\"Odd\",\"online\":true,\"role\":\"end\",\"id\":\"zZZ\",\"parent_id\":\"0x00158d00\"}]}");
        var map = (ZigbeeData)ProtocolParser.Topic(TopicNames.ZigbeeMap, doc.RootElement).Data;
        var t = map.Devices[0];
        Assert.Equal((T1, R1, "router", (int?)255, "parent"), (t.Id, t.ParentId, t.ParentRole, t.LinkLqi, t.Link));
        Assert.Equal((null, null, null), (map.Devices[1].Id, map.Devices[1].ParentId, map.Devices[1].LinkLqi)); // no address ever taken as an id
        Assert.Equal("zigbee", TopicNames.FetchName(TopicNames.ZigbeeMap));
        Assert.Equal("gateways", TopicNames.FetchName(TopicNames.Gateways));
    }

    [Fact]
    public void The_gateways_answer_and_its_cards()
    {
        using var doc = JsonDocument.Parse("{\"ok\":true,\"at\":1796000000,\"ok_n\":1,\"total\":2,\"gateways\":[" +
            "{\"id\":\"g00000000000a\",\"name\":\"Hall\",\"room\":\"Hall\",\"level\":\"ok\",\"online\":true,\"fw\":\"1.3.4\",\"board\":\"slzb-06mg26u\",\"net\":\"eth\"," +
            "\"uptime_s\":93600,\"last_ok\":1796000000,\"heap_kb\":180,\"radio\":\"running\",\"modules\":[\"EFR32 radio\",\"BLE sensors\"],\"reconnects_1h\":0}," +
            "{\"id\":\"g00000000000b\",\"name\":\"Garage\",\"level\":\"warn\",\"why\":\"weak Wi-Fi\",\"online\":true,\"net\":\"wifi\",\"rssi\":-86,\"radio\":\"no_answer\",\"reconnects_1h\":3}," +
            "{\"id\":\"192.168.1.5\",\"name\":\"Bad\"},{\"id\":\"g00000000000a\",\"name\":\"Twice\"}]}");
        var d = (GatewaysData)ProtocolParser.Topic(TopicNames.Gateways, doc.RootElement).Data;
        Assert.Equal(new[] { "Hall", "Garage" }, d.Gateways.Select(g => g.Name));
        var v = TopicViews.Gateways(d, DateTimeOffset.FromUnixTimeSeconds(1796000060));
        Assert.Equal("Garage", v.Cards[0].Name); // the one to check first
        Assert.Equal(("Check", "weak Wi-Fi", "Wi-Fi -86 dBm", 0, "not answering", Tones.Crit), (v.Cards[0].StateWord, v.Cards[0].Why, v.Cards[0].Link, v.Cards[0].Bars, v.Cards[0].Radio, v.Cards[0].RadioTone));
        Assert.Equal("3 reconnects in the last hour", v.Cards[0].Reconnects);
        var hall = v.Cards[1];
        Assert.Equal(("All fine", "Ethernet", 4, "180 KB free", "EFR32 radio · BLE sensors", "Hall · slzb-06mg26u · firmware 1.3.4"),
            (hall.StateWord, hall.Link, hall.Bars, hall.Memory, hall.Modules, hall.Sub));
        Assert.StartsWith("up 1 d", hall.Uptime);
        Assert.Equal("1 gateway to check of 2", v.Summary);
        Assert.Equal("-86 dBm", v.Stats[3].Value);
    }

    [Fact]
    public void Another_radio_mode_is_said_by_what_runs()
    {
        // (1.7.0) a Zigbee router or the Thread RCP runs: no ZIGMon radio status, ZIGMon 5.67 sends the mode in words
        using var doc = JsonDocument.Parse("{\"ok\":true,\"at\":1796000000,\"ok_n\":1,\"total\":1,\"gateways\":[" +
            "{\"id\":\"g00000000000c\",\"name\":\"Stick\",\"level\":\"ok\",\"online\":true,\"net\":\"eth\",\"radio\":\"running\"," +
            "\"radio_mode\":\"Thread RCP (OpenThread) 2.5.3.0\"}]}");
        var d = (GatewaysData)ProtocolParser.Topic(TopicNames.Gateways, doc.RootElement).Data;
        var c = TopicViews.Gateways(d, DateTimeOffset.FromUnixTimeSeconds(1796000060)).Cards[0];
        Assert.Equal(("Thread RCP (OpenThread) 2.5.3.0 · runs", Tones.Ok), (c.Radio, c.RadioTone));
    }

    [Fact]
    public void The_gateways_window_needs_a_ZIGMon_that_has_it()
    {
        var topics = new TopicPermissions(true, false) { Offered = true };
        using var h564 = JsonDocument.Parse("{\"controls\":{\"switch\":false,\"hush\":false,\"topics\":[\"offline\",\"alerts\"]}}");
        using var h565 = JsonDocument.Parse("{\"controls\":{\"switch\":false,\"hush\":false,\"topics\":[\"offline\",\"alerts\",\"gateways\",\"nonsense\"]}}");
        var c564 = ProtocolParser.ControlPermissionsOf(h564.RootElement);
        var c565 = ProtocolParser.ControlPermissionsOf(h565.RootElement);
        Assert.Equal(new[] { "offline", "alerts", "gateways" }, c565.Topics);
        Assert.NotNull(NativeViews.Lock(TopicNames.Gateways, topics, c564));
        Assert.Contains("no Gateways window yet", NativeViews.Lock(TopicNames.Gateways, topics, c564)!.Title);
        Assert.Null(NativeViews.Lock(TopicNames.Gateways, topics, c565));
        Assert.Null(NativeViews.Lock(TopicNames.Offline, topics, c564));
        Assert.Null(NativeViews.Lock(TopicNames.ZigbeeMap, topics, c564)); // the map is the Zigbee window's data
        // the deck's URIs for both
        Assert.Equal(TopicNames.Gateways, DeckUri.Parse(DeckUri.ForTopic(TopicNames.Gateways))!.View);
        Assert.Equal(TopicNames.ZigbeeMap, DeckUri.Parse("zigmon-notifier://toggle/zigbeemap/")!.View);
    }
    [Fact]
    public void The_tray_lists_every_window_beside_the_menu()
    {
        var topics = new TopicPermissions(true, false) { Offered = true };
        using var h = JsonDocument.Parse("{\"controls\":{\"switch\":false,\"hush\":false,\"topics\":[\"offline\",\"alerts\"]}}");
        var list = TrayWindows.List(topics, ProtocolParser.ControlPermissionsOf(h.RootElement));
        Assert.Equal(TopicNames.All.OrderBy(x => x), list.Select(w => w.Topic).OrderBy(x => x)); // every window, once
        Assert.Equal(new[] { "Network security", "Alerts" }, list.Take(2).Select(w => w.Title));
        Assert.Contains("Zigbee map", list.Select(w => w.Title));
        Assert.All(list.Where(w => !TopicNames.NeedsListed(w.Topic)), w => Assert.Null(w.Locked));
        Assert.NotNull(list.Single(w => w.Topic == TopicNames.Gateways).Locked); // a ZIGMon without it says so
        Assert.NotNull(list.Single(w => w.Topic == TopicNames.Energy).Locked);   // (1.7.0) the same for Energy & prices
        var none = TrayWindows.List(new TopicPermissions(false, false) { Offered = true }, ControlPermissions.None with { Offered = true });
        Assert.All(none, w => Assert.NotNull(w.Locked));
        Assert.Contains("Topic windows", none.First().Locked);
        Assert.Contains(TrayMenuRow.Windows, TrayMenuModel.Rows(true, false, new UpdateStatus(UpdateState.Idle, "")));
        Assert.DoesNotContain(TrayMenuRow.Windows, TrayMenuModel.Rows(false, false, new UpdateStatus(UpdateState.Idle, "")));
        // the panel opens beside the menu (a popup of the menu: it does not take the focus from it)
        var x = System.Xml.Linq.XDocument.Load(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TrayMenu.xaml"));
        var pop = x.Descendants().Single(e => (string?)e.Attribute(System.Xml.Linq.XName.Get("Name", "http://schemas.microsoft.com/winfx/2006/xaml")) == "WindowsPopup");
        Assert.Equal(("Popup", "Left", "False"), (pop.Name.LocalName, (string?)pop.Attribute("Placement"), (string?)pop.Attribute("StaysOpen")));
    }

    // ---- 1.6.1: a moved device kept for real; several picked and moved together ----

    [Fact]
    public void A_device_dropped_is_settled_before_the_mouse_is_let_go()
    {
        // 1.6.0 let the mouse go first: WPF raises LostMouseCapture at once, which forgot the device held, so a
        // move was never written - the map opened as it was laid out every time
        string src = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "ZigbeeMapCanvas.cs"));
        int up = src.IndexOf("protected override void OnMouseLeftButtonUp", StringComparison.Ordinal);
        Assert.True(up > 0);
        string body = src[up..src.IndexOf("private void Finish(", up, StringComparison.Ordinal)];
        int fin = body.IndexOf("Finish(true);", StringComparison.Ordinal), rel = body.IndexOf("ReleaseMouseCapture();", StringComparison.Ordinal);
        Assert.True(fin > 0 && rel > fin, "the drop is settled before the capture is let go");
        Assert.Contains("NodesMoved?.Invoke(put)", src);
        Assert.Contains("_app.SaveMapPlaces(moved)", File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TopicWindow.Map.cs")));
    }

    [Fact]
    public void Places_kept_are_what_the_map_opens_with()
    {
        var m = new ZigbeeMapSettings();
        Assert.True(m.Keep(R1, 1234.56, -77.04));
        Assert.True(m.Keep(T1, 5, 6));
        Assert.False(m.Keep("not an id", 1, 1));
        Assert.False(m.Keep(T2, double.NaN, 1));
        Assert.Equal((1234.6, -77.0), (m.Places[R1].X, m.Places[R1].Y));
        // through settings.json and back
        var back = ZigbeeMapSettings.Sanitize(JsonSerializer.Deserialize<ZigbeeMapSettings>(JsonSerializer.Serialize(m)));
        var (nodes, links) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(nodes, links, back.Places);
        var r1 = nodes.Single(n => n.Id == R1);
        Assert.Equal((1234.6, -77.0, true), (r1.X, r1.Y, r1.Pinned));
        Assert.Equal((5.0, 6.0), (nodes.Single(n => n.Id == T1).X, nodes.Single(n => n.Id == T1).Y));
    }

    [Fact]
    public void A_box_picks_the_devices_in_it()
    {
        var (nodes, links) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(nodes, links, null);
        var r1 = nodes.Single(n => n.Id == R1);
        var inBox = ZigbeeMapModel.Inside(nodes, r1.X + 1, r1.Y + 1, r1.X - 1, r1.Y - 1);   // corners either way round
        Assert.Equal(new[] { R1 }, inBox.Select(n => n.Id));
        Assert.Equal(nodes.Count, ZigbeeMapModel.Inside(nodes, -1e5, -1e5, 1e5, 1e5).Count);
    }

    [Fact]
    public void Devices_below_go_along_and_land_where_the_layout_puts_them()
    {
        var (nodes, links) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(nodes, links, null);
        var r1 = nodes.Single(n => n.Id == R1);
        // R1 carries T1 and R2, and R2 carries T2
        var along = ZigbeeMapModel.Followers(new[] { r1 }, nodes, links).Select(n => n.Id).OrderBy(x => x).ToList();
        Assert.Equal(new[] { R2, T1, T2 }.OrderBy(x => x), along);
        // a device put by hand stays, and so do the ones below it
        nodes.Single(n => n.Id == R2).Pinned = true;
        Assert.Equal(new[] { T1 }, ZigbeeMapModel.Followers(new[] { r1 }, nodes, links).Select(n => n.Id));
        nodes.Single(n => n.Id == R2).Pinned = false;

        // drag R1 by (+300, -40) with what goes along; keep only R1, as the canvas does; the layout puts the rest
        // exactly where the drag left them - nothing jumps when it is dropped
        var before = nodes.ToDictionary(n => n.Id, n => (n.X, n.Y));
        foreach (var n in ZigbeeMapModel.Followers(new[] { r1 }, nodes, links).Append(r1)) { n.X += 300; n.Y -= 40; }
        var dragged = nodes.ToDictionary(n => n.Id, n => (n.X, n.Y));
        var m = new ZigbeeMapSettings();
        m.Keep(R1, r1.X, r1.Y);
        var (again, links2) = ZigbeeMapModel.Build(Mesh());
        ZigbeeMapModel.Layout(again, links2, m.Places);
        foreach (var n in again)
        {
            Assert.Equal(dragged[n.Id].X, n.X, 1);
            Assert.Equal(dragged[n.Id].Y, n.Y, 1);
        }
        Assert.Equal(before[T3], dragged[T3]);   // a device not below it did not move
    }

    [Fact]
    public void Several_picked_are_kept_in_one_write()
    {
        string ctl = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "AppController.Deck.cs"));
        int at = ctl.IndexOf("public void SaveMapPlaces(", StringComparison.Ordinal);
        Assert.True(at > 0);
        string body = ctl[at..ctl.IndexOf("public void SaveMapView", at, StringComparison.Ordinal)];
        Assert.Equal(1, body.Split("Save();").Length - 1);
        Assert.Contains("ZigbeeMap.Keep(", body);
    }
}
