using System;
using System.IO;
using System.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.5.0: each watched sensor and each kind of ZIGMon's alerts with its own card, sound, length, volume,
/// closing, focus and times - and everything left alone behaving exactly as 1.4.9.</summary>
public class AlertRulesTests
{
    private static readonly DateTimeOffset Now = new(2026, 12, 1, 12, 0, 0, TimeSpan.Zero);
    // a Monday
    private static readonly DateTime MonNoon = new(2026, 11, 30, 12, 0, 0);
    private static string Wav() => OperatingSystem.IsWindows() ? @"C:\Sounds\door.wav" : "/home/me/door.wav";

    private static TriggerEvent Door(bool? active = true, string device = "0xd1") =>
        new(1, Now, device, "Door", "Hall", SensorKinds.Contact, "contact", active, "Opened");

    private static TriggerEvent Wifi(string kind) =>
        new(2, Now, "zigmon-alert", "ZIGMon", null, SensorKinds.Alert, kind, true, "Wi-Fi")
        { Alert = new AlertInfo("a1", "crit", kind, "Evil twin", "Wi-Fi (Hall): ...", "#alerts/a1") };

    private static NotifierSettings Settings()
    {
        var s = new NotifierSettings { SoundId = "chime", SoundSeconds = 15, Volume = 70, AutoCloseSeconds = 60, BringToFront = false };
        s.Watched.Add(new WatchedSensor { Id = "0xd1", Name = "Door" });
        s.Sanitize(Now);
        return s;
    }

    [Fact]
    public void Untouched_sources_behave_as_before()
    {
        var s = Settings();
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Door(), Now, MonNoon));
        Assert.Equal(new AlertPlan(true, "chime", null, 15, 70, 60, false), AlertPlanner.Plan(s, Door(), MonNoon));
        // (1.9.1) a kind of ZIGMon's alerts nobody touched: off (no card, no sound); switched on, as before
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Wifi("evil_twin"), Now, MonNoon));
        s.Source(AlertSources.WifiTwin).Enabled = true;
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Wifi("evil_twin"), Now, MonNoon));
        Assert.Equal(new AlertPlan(true, "chime", null, 15, 70, 60, false), AlertPlanner.Plan(s, Wifi("evil_twin"), MonNoon));
        s.Sound = false;
        Assert.Equal(new AlertPlan(true, null, null, 15, 70, 60, false), AlertPlanner.Plan(s, Door(), MonNoon));
    }

    [Fact]
    public void A_sensor_with_its_own_sound_length_volume_closing_and_focus()
    {
        var s = Settings();
        var w = s.FindWatched("0xd1")!;
        w.SoundId = "siren"; w.SoundSeconds = AlertChoices.UntilDismissed; w.Volume = 100; w.CloseAfter = 0; w.TakeFocus = true;
        Assert.Equal(new AlertPlan(true, "siren", null, AlertChoices.UntilDismissed, 100, 0, true), AlertPlanner.Plan(s, Door(), MonNoon));
        w.SoundId = AlarmSounds.FileId; w.SoundFile = Wav();
        Assert.Equal(Wav(), AlertPlanner.Plan(s, Door(), MonNoon)!.SoundFile);
    }

    [Fact]
    public void Silent_and_no_card()
    {
        var s = Settings();
        var w = s.FindWatched("0xd1")!;
        w.SoundId = AlarmSounds.NoneId;
        var p = AlertPlanner.Plan(s, Door(), MonNoon)!;
        Assert.True(p.Card);
        Assert.False(p.Sound);
        // no card: the sound alone, once (nothing to dismiss it with)
        w.SoundId = "bell"; w.Popup = false; w.SoundSeconds = AlertChoices.UntilDismissed;
        p = AlertPlanner.Plan(s, Door(), MonNoon)!;
        Assert.False(p.Card);
        Assert.Equal(("bell", AlertChoices.Once), (p.SoundId, p.SoundSeconds));
        // neither: nothing to do
        w.SoundId = AlarmSounds.NoneId;
        Assert.Null(AlertPlanner.Plan(s, Door(), MonNoon));
    }

    [Fact]
    public void A_sensor_clearing_silently()
    {
        var s = Settings();
        var w = s.FindWatched("0xd1")!;
        Assert.Equal(AlertDecision.ClearingNotWanted, AlertFilter.Decide(s, Door(false), Now, MonNoon));
        w.AlsoWhenClears = true;
        Assert.True(AlertPlanner.Plan(s, Door(false), MonNoon)!.Sound);
        w.ClearsSilent = true;
        var p = AlertPlanner.Plan(s, Door(false), MonNoon)!;
        Assert.True(p.Card);
        Assert.False(p.Sound);
        Assert.True(AlertPlanner.Plan(s, Door(true), MonNoon)!.Sound); // opening still rings
    }

    [Fact]
    public void Times_in_local_time_over_midnight()
    {
        var t = new AlertTimes { Days = 1, From = 22 * 60, To = 6 * 60 }; // Monday night into Tuesday morning
        Assert.True(t.Contains(new DateTime(2026, 11, 30, 23, 0, 0)));   // Mon 23:00
        Assert.True(t.Contains(new DateTime(2026, 12, 1, 5, 45, 0)));    // Tue 05:45
        Assert.False(t.Contains(new DateTime(2026, 12, 1, 6, 0, 0)));    // Tue 06:00
        Assert.False(t.Contains(new DateTime(2026, 11, 30, 5, 0, 0)));   // Mon 05:00 is Sunday night's
        Assert.False(t.Contains(new DateTime(2026, 12, 1, 23, 0, 0)));   // Tue night
        var day = new AlertTimes { Days = 0x60, From = 8 * 60, To = 12 * 60 };
        Assert.True(day.Contains(new DateTime(2026, 12, 5, 8, 0, 0)));   // Sat 08:00
        Assert.False(day.Contains(new DateTime(2026, 12, 5, 12, 0, 0)));
        Assert.False(day.Contains(new DateTime(2026, 12, 4, 9, 0, 0)));  // Fri
        Assert.True(new AlertTimes { Days = AlertTimes.AllDays, From = 0, To = 0 }.Contains(MonNoon));
        Assert.Equal("Sat, Sun 08:00–12:00", day.Describe());
        Assert.Equal("Mon–Fri, all day", new AlertTimes { Days = 0x1F, From = 300, To = 300 }.Describe());
    }

    [Fact]
    public void Outside_its_times_nothing_or_the_card_alone()
    {
        var s = Settings();
        var w = s.FindWatched("0xd1")!;
        w.Times = new AlertTimes { Days = AlertTimes.AllDays, From = 22 * 60, To = 6 * 60, Outside = AlertTimes.OutsideIgnore };
        var night = new DateTime(2026, 11, 30, 23, 30, 0);
        Assert.Equal(AlertDecision.OutsideTimes, AlertFilter.Decide(s, Door(), Now, MonNoon));
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Door(), Now, night));
        w.Times.Outside = AlertTimes.OutsideSilent;
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Door(), Now, MonNoon));
        var p = AlertPlanner.Plan(s, Door(), MonNoon)!;
        Assert.True(p.Card);
        Assert.False(p.Sound);
        Assert.True(AlertPlanner.Plan(s, Door(), night)!.Sound);
    }

    [Fact]
    public void ZIGMon_alerts_by_their_kind()
    {
        Assert.Equal(AlertSources.WifiTwin, AlertSources.Of("evil_twin").Id);
        Assert.Equal(AlertSources.WifiTwin, AlertSources.Of("weak_twin").Id);
        Assert.Equal(AlertSources.WifiAttack, AlertSources.Of("own_deauth").Id);
        Assert.Equal(AlertSources.WifiJam, AlertSources.Of("jamming").Id);
        Assert.Equal(AlertSources.WifiOther, AlertSources.Of("beacon_flood").Id);
        Assert.Equal(AlertSources.Rules, AlertSources.Of("alert").Id);
        Assert.Equal(AlertSources.Other, AlertSources.Of("something_new").Id);
        Assert.Equal(AlertSources.Other, AlertSources.Of(null).Id);

        var s = Settings();
        s.Source(AlertSources.WifiTwin).SoundId = "klaxon";
        s.Source(AlertSources.WifiJam).Enabled = false;
        Assert.Equal("klaxon", AlertPlanner.Plan(s, Wifi("evil_twin"), MonNoon)!.SoundId);
        Assert.Equal("chime", AlertPlanner.Plan(s, Wifi("deauth_flood"), MonNoon)!.SoundId);
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Wifi("jamming"), Now, MonNoon));
        // (1.9.1) every kind of ZIGMon's alerts comes off: nothing pops up or sounds until switched on here
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Wifi("own_deauth"), Now, MonNoon));
        s.Source(AlertSources.WifiAttack).Enabled = true;
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Wifi("own_deauth"), Now, MonNoon));
        s.Source(AlertSources.WifiTwin).Enabled = true;
        // paused wins; a test from the dashboard is always shown, with the defaults
        s.PausedUntilResumed = true;
        Assert.Equal(AlertDecision.Paused, AlertFilter.Decide(s, Wifi("evil_twin"), Now, MonNoon));
        var test = new TriggerEvent(3, Now, "zigmon-test", "Test", null, SensorKinds.Test, "test", true, "");
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, test, Now, MonNoon));
        Assert.Equal("chime", AlertPlanner.Plan(s, test, MonNoon)!.SoundId);
    }

    [Fact]
    public void Radio_alerts_have_their_own_kinds_and_everything_comes_off()
    {
        // (1.9.1) the EFR32 radio's alerts: each its own kind, under its own heading - not "other"
        Assert.Equal(AlertSources.ZigbeeNew, AlertSources.Of("zigbee_new_device").Id);
        Assert.Equal(AlertSources.ZigbeeRejoin, AlertSources.Of("zigbee_storm").Id);
        Assert.Equal(AlertSources.ZigbeeOpen, AlertSources.Of("zigbee_permit_join").Id);
        Assert.Equal(AlertSources.ZigbeePan, AlertSources.Of("zigbee_pan_conflict").Id);
        Assert.Equal(AlertSources.RadioInterference, AlertSources.Of("zigbee_interference").Id);
        Assert.Equal(AlertSources.RadioInterference, AlertSources.Of("interference").Id);   // ZIGMon 5.76's name for it
        Assert.Equal(AlertSources.RadioJam, AlertSources.Of("rf_jamming").Id);
        Assert.Equal(AlertSources.WifiJam, AlertSources.Of("jamming").Id);                  // the Wi-Fi sniffers' stays theirs
        Assert.All(AlertSources.All, a => Assert.Contains(a.Group, AlertSources.Groups));
        Assert.Equal(AlertSources.All.Count, AlertSources.All.Select(a => a.Id).Distinct().Count());
        Assert.Empty(AlertSources.All.SelectMany(a => a.Kinds).GroupBy(k => k).Where(g => g.Count() > 1));
        // nothing pops up or sounds before it is switched on; a sensor watched does
        var s = Settings();
        Assert.All(AlertSources.All, a => Assert.False(AlertSources.IsOn(s, a)));
        foreach (string k in new[] { "zigbee_new_device", "zigbee_storm", "zigbee_permit_join", "rf_jamming", "evil_twin", "alert", "new" })
            Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Wifi(k), Now, MonNoon));
        s.Source(AlertSources.ZigbeeNew).Enabled = true;
        Assert.Equal(AlertDecision.Alert, AlertFilter.Decide(s, Wifi("zigbee_new_device"), Now, MonNoon));
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Wifi("zigbee_storm"), Now, MonNoon));
        // its options changed (a sound) without switching it on: still off
        s.Source(AlertSources.ZigbeeOpen).SoundId = "bell";
        Assert.Equal(AlertDecision.SourceOff, AlertFilter.Decide(s, Wifi("zigbee_permit_join"), Now, MonNoon));
    }

    [Fact]
    public void Everything_is_remembered_and_rubbish_cleaned()
    {
        var dir = Path.Combine(Path.GetTempPath(), "zn-" + Guid.NewGuid().ToString("N"));
        var store = new SettingsStore(Path.Combine(dir, "settings.json"));
        try
        {
            var s = Settings();
            var w = s.FindWatched("0xd1")!;
            w.Popup = false; w.SoundId = "bell"; w.SoundSeconds = 30; w.Volume = 45; w.CloseAfter = 300; w.TakeFocus = true;
            w.AlsoWhenClears = true; w.ClearsSilent = true;
            w.Times = new AlertTimes { Days = 0x1F, From = 7 * 60 + 30, To = 17 * 60, Outside = AlertTimes.OutsideSilent };
            var r = s.Source(AlertSources.WifiAttack);
            r.Enabled = false; r.SoundId = AlarmSounds.NoneId; r.Volume = 20;
            store.Save(s);
            var b = store.Load(Now);
            var bw = b.FindWatched("0xd1")!;
            Assert.Equal((false, "bell", 30, 45, 300, true, true, true), (bw.Popup, bw.SoundId, bw.SoundSeconds, bw.Volume, bw.CloseAfter, bw.TakeFocus, bw.AlsoWhenClears, bw.ClearsSilent));
            Assert.Equal((0x1F, 450, 1020, "silent"), (bw.Times!.Days, bw.Times.From, bw.Times.To, bw.Times.Outside));
            var br = b.FindSource(AlertSources.WifiAttack)!;
            Assert.Equal((false, "none", 20), (br.Enabled, br.SoundId, br.Volume));

            // 1.4.9's settings.json: read as it was, nothing custom
            File.WriteAllText(store.Path, "{\"format\":1,\"watched\":[{\"id\":\"0xd1\",\"name\":\"Door\",\"alsoWhenClears\":true,\"soundId\":\"siren\"}]}");
            var old = store.Load(Now).FindWatched("0xd1")!;
            Assert.Equal(("siren", true, false), (old.SoundId, old.AlsoWhenClears, old.ClearsSilent));
            Assert.Null(old.Popup); Assert.Null(old.Times); Assert.Null(old.Volume);

            // rubbish: snapped or dropped
            File.WriteAllText(store.Path, "{\"format\":1,\"watched\":[{\"id\":\"0xd1\",\"soundId\":\"zzz\",\"soundSeconds\":7,\"volume\":250," +
                "\"closeAfter\":-5,\"popup\":true,\"times\":{\"days\":0,\"from\":5000,\"to\":61,\"outside\":\"loud\"}}]," +
                "\"sources\":[{\"id\":\"nope\"},{\"id\":\"wifi_twin\",\"soundId\":\"file\"},{\"id\":\"wifi_twin\",\"enabled\":false}]}");
            var bad = store.Load(Now);
            var x = bad.FindWatched("0xd1")!;
            Assert.Equal((null, (int?)15, (int?)100, (int?)0, (bool?)null), (x.SoundId, x.SoundSeconds, x.Volume, x.CloseAfter, x.Popup));
            Assert.Equal((AlertTimes.AllDays, 0, 60, "ignore"), (x.Times!.Days, x.Times.From, x.Times.To, x.Times.Outside));
            Assert.Single(bad.Sources);
            Assert.Null(bad.Sources[0].Enabled);   // (1.9.1) format 1's "on" was only the default: the kind's default now
            Assert.Null(bad.Sources[0].SoundId); // "file" without a file
        }
        finally
        {
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
        }
    }

    [Fact]
    public void The_line_under_a_row()
    {
        var s = Settings();
        Assert.Equal("Card · Chime · 15 s · 70 % · closes after 1 min", AlertPlanner.Describe(s, s.FindWatched("0xd1"), true));
        var w = s.FindWatched("0xd1")!;
        w.Popup = false; w.SoundId = "doorbell";
        w.Times = new AlertTimes { Days = AlertTimes.AllDays, From = 22 * 60, To = 6 * 60 };
        Assert.Equal("No card · Doorbell · once · 70 % · every day 22:00–06:00 only", AlertPlanner.Describe(s, w, true));
        w.SoundId = AlarmSounds.NoneId; w.Popup = null; w.AlsoWhenClears = true; w.Times = null;
        Assert.Equal("Card · silent · closes after 1 min · also when it clears", AlertPlanner.Describe(s, w, true));
        Assert.True(w.IsCustom);
        w.ResetStyle();
        Assert.False(w.IsCustom);
    }
}
