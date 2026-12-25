using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>
/// 1.4.4: every setting has one home. The tray menu is quick actions and status; Settings holds every
/// setting (the Alert settings window is its Alerts section); no window repeats another's switch.
/// </summary>
public class TrayMenuModelTests
{
    private static readonly UpdateStatus Idle = new(UpdateState.Idle, "");

    [Fact]
    public void ConnectedTheMenuIsQuickActionsOnly()
    {
        var rows = TrayMenuModel.Rows(hasConnection: true, connected: true, Idle);
        Assert.Equal(new[]
        {
            TrayMenuRow.Sensors, TrayMenuRow.Compose, TrayMenuRow.Messages, TrayMenuRow.Contacts, TrayMenuRow.Windows,
            TrayMenuRow.Pause, TrayMenuRow.TestAlert, TrayMenuRow.OpenZigmon, TrayMenuRow.CheckUpdates, TrayMenuRow.Settings, TrayMenuRow.Exit,
        }, rows);
        Assert.DoesNotContain(TrayMenuRow.Connection, rows); // connected: Settings → Connection
        Assert.DoesNotContain(TrayMenuRow.Update, rows);
    }

    [Fact]
    public void BeforeItIsSetUpOrConnectedConnectionIsThere()
    {
        var first = TrayMenuModel.Rows(hasConnection: false, connected: false, Idle);
        Assert.Equal(new[] { TrayMenuRow.Sensors, TrayMenuRow.Connection }, first.Take(2));
        Assert.DoesNotContain(TrayMenuRow.Compose, first);
        Assert.Contains(TrayMenuRow.Settings, first);
        var lost = TrayMenuModel.Rows(hasConnection: true, connected: false, Idle);
        Assert.Contains(TrayMenuRow.Connection, lost);
        Assert.Contains(TrayMenuRow.Messages, lost); // dimmed with the reason, as in 1.4.1
        Assert.True(TrayMenuModel.ShowsConnection(false, false));
        Assert.True(TrayMenuModel.ShowsConnection(true, false));
        Assert.False(TrayMenuModel.ShowsConnection(true, true));
    }

    [Fact]
    public void AnUpdateIsOneHighlightedRowAtTheTop()
    {
        var ready = new UpdateStatus(UpdateState.Available, "Version 1.4.5 is ready.", "1.4.5");
        var rows = TrayMenuModel.Rows(true, true, ready);
        Assert.Equal(TrayMenuRow.Update, rows[0]);
        Assert.Single(rows, r => r == TrayMenuRow.Update);
        var row = TrayMenuModel.UpdateRow(ready)!;
        Assert.Equal("Update to 1.4.5 ready", row.Text);
        Assert.Equal("Install", row.Action);
        Assert.True(row.Clickable);

        var busy = TrayMenuModel.UpdateRow(new UpdateStatus(UpdateState.Updating, "", "1.4.5"))!;
        Assert.Equal("Installing 1.4.5…", busy.Text);
        Assert.False(busy.Clickable);
        Assert.Equal("", busy.Action);
        Assert.False(TrayMenuModel.UpdateRow(new UpdateStatus(UpdateState.Restarting, "", "1.4.5"))!.Clickable);

        // nothing to install: no row (checking, the version, failures: Settings → Start and updates)
        foreach (var s in new[] { UpdateState.Idle, UpdateState.Checking, UpdateState.UpToDate, UpdateState.NotOffered, UpdateState.Failed })
        {
            Assert.Null(TrayMenuModel.UpdateRow(new UpdateStatus(s, "")));
            Assert.DoesNotContain(TrayMenuRow.Update, TrayMenuModel.Rows(true, true, new UpdateStatus(s, "")));
        }
    }

    /// <summary>(1.4.5) "Check for updates" is back in the tray menu, as before 1.4.4 (an action, not a setting).</summary>
    [Fact]
    public void CheckForUpdatesIsBackInTheMenu()
    {
        var rows = TrayMenuModel.Rows(true, true, Idle);
        Assert.Contains(TrayMenuRow.CheckUpdates, rows);
        Assert.True(rows.ToList().IndexOf(TrayMenuRow.CheckUpdates) < rows.ToList().IndexOf(TrayMenuRow.Settings));
        Assert.Contains(TrayMenuRow.CheckUpdates, TrayMenuModel.Rows(true, false, Idle)); // dimmed until connected
        Assert.DoesNotContain(TrayMenuRow.CheckUpdates, TrayMenuModel.Rows(false, false, Idle)); // not set up: nothing to ask
        // an update waiting or installing: the highlighted row at the top instead
        var ready = new UpdateStatus(UpdateState.Available, "", "1.4.6");
        Assert.DoesNotContain(TrayMenuRow.CheckUpdates, TrayMenuModel.Rows(true, true, ready));
        Assert.DoesNotContain(TrayMenuRow.CheckUpdates, TrayMenuModel.Rows(true, true, new UpdateStatus(UpdateState.Updating, "", "1.4.6")));
        foreach (var s in new[] { UpdateState.UpToDate, UpdateState.NotOffered, UpdateState.Failed })
            Assert.Contains(TrayMenuRow.CheckUpdates, TrayMenuModel.Rows(true, true, new UpdateStatus(s, "")));

        Assert.Equal(new TrayCheckRow("", true), TrayMenuModel.CheckRow(Idle, canCheck: true));
        Assert.False(TrayMenuModel.CheckRow(Idle, canCheck: false).Clickable);
        // (1.4.6) as before 1.4.4: turning while checking, then the result's colour and words
        Assert.Equal(new TrayCheckRow("checking…", false, CheckTone.Info, true, "Checking for updates…"),
            TrayMenuModel.CheckRow(new UpdateStatus(UpdateState.Checking, "Checking for updates…"), true));
        Assert.Equal(new TrayCheckRow("up to date", true, CheckTone.Ok, false, "Up to date – 1.4.6"),
            TrayMenuModel.CheckRow(new UpdateStatus(UpdateState.UpToDate, "Up to date – 1.4.6"), true));
        Assert.Equal(CheckTone.Ok, TrayMenuModel.CheckRow(new UpdateStatus(UpdateState.NotOffered, "x"), true).Tone);
        Assert.Equal(new TrayCheckRow("failed", true, CheckTone.Crit, false, "No answer"),
            TrayMenuModel.CheckRow(new UpdateStatus(UpdateState.Failed, "No answer"), true));
        Assert.False(TrayMenuModel.CheckRow(Idle, true).Spinning);

    }

    [Fact]
    public void TheModelHasNoSettingRows()
    {
        var names = Enum.GetNames<TrayMenuRow>();
        foreach (var setting in new[] { "Sound", "Front", "Focus", "Start", "AutoUpdate", "AlertSettings", "Version" })
            Assert.DoesNotContain(names, n => n.Contains(setting, StringComparison.OrdinalIgnoreCase));
        // (1.4.5) Check for updates is an action, back as before 1.4.4; the automatic-updates switch stays in Settings
        Assert.Contains(nameof(TrayMenuRow.Settings), names);
        Assert.Contains(nameof(TrayMenuRow.Pause), names); // a quick action
    }
}

public class TrayMenuXamlTests
{
    private static readonly XNamespace P = "http://schemas.microsoft.com/winfx/2006/xaml/presentation";
    private static readonly XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";

    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);
    private static XDocument Xaml(string rel) => XDocument.Load(App(rel));
    private static XElement Named(XDocument d, string name) => d.Descendants().Single(e => (string?)e.Attribute(X + "Name") == name);

    [Fact]
    public void TheTrayMenuHasNoSettingToggles()
    {
        var doc = Xaml("Views/TrayMenu.xaml");
        Assert.Empty(doc.Descendants(P + "ToggleButton"));
        Assert.Empty(doc.Descendants(P + "CheckBox"));
        Assert.DoesNotContain(doc.Descendants(), e => ((string?)e.Attribute("Style") ?? "").Contains("MenuToggle", StringComparison.Ordinal));
        var clicks = doc.Descendants().Select(e => (string?)e.Attribute("Click")).Where(c => c is not null).ToList();
        foreach (var gone in new[] { "OnSound", "OnFront", "OnStart", "OnAutoUpdate", "OnAlertSettings" })
            Assert.DoesNotContain(gone, clicks);
        foreach (var text in new[] { "Sound", "Bring to front and take focus", "Start with Windows", "Update automatically", "Alert settings…" })
            Assert.DoesNotContain(doc.Descendants(P + "TextBlock"), t => (string?)t.Attribute("Text") == text);

        string src = File.ReadAllText(App("Views/TrayMenu.xaml.cs"));
        foreach (var call in new[] { "SetSoundOn(", "SetBringToFront(", "SetAutostart(", "SetAutoUpdate(", "ShowAlertSettings", "Autostart.IsEnabled" })
            Assert.DoesNotContain(call, src);
        // which rows show is the model's
        Assert.Contains("TrayMenuModel.Rows(", src);
        Assert.Contains("TrayMenuModel.UpdateRow(", src);
        Assert.Equal("Collapsed", (string?)Named(doc, "ConnectionRow").Attribute("Visibility"));
        Assert.Equal("Collapsed", (string?)Named(doc, "UpdateSection").Attribute("Visibility"));
        Assert.Equal("{StaticResource InfoSoftBrush}", (string?)Named(doc, "UpdateRow").Attribute("Background"));
        // the version stays, subtly, on Exit
        Assert.Contains("VersionNote.Text = \"v\" + AppInfo.Version;", src);
    }

    /// <summary>(1.4.5) The "Check for updates" row is in the menu again, and asks ZIGMon when clicked.</summary>
    [Fact]
    public void TheCheckForUpdatesRowIsThere()
    {
        var doc = Xaml("Views/TrayMenu.xaml");
        Assert.Equal("OnCheckUpdates", (string?)Named(doc, "CheckRow").Attribute("Click"));
        Assert.Contains(doc.Descendants(P + "TextBlock"), t => (string?)t.Attribute("Text") == "Check for updates");
        string src = File.ReadAllText(App("Views/TrayMenu.xaml.cs"));
        Assert.Contains("_app.CheckForUpdatesNow", src);
        Assert.Contains("TrayMenuModel.CheckRow(", src);
    }

    [Fact]
    public void CheckForUpdatesKeepsTheMenuOpenAndShowsTheResult()
    {
        // (1.4.6) as before 1.4.4: the click does not close the menu; the glyph turns, a coloured dot and the words follow
        var doc = Xaml("Views/TrayMenu.xaml");
        Assert.NotNull(Named(doc, "CheckTurn"));
        Assert.NotNull(Named(doc, "CheckDot"));
        Assert.NotNull(Named(doc, "CheckDetail"));
        string src = File.ReadAllText(App("Views/TrayMenu.xaml.cs"));
        int a = src.IndexOf("private void OnCheckUpdates(", StringComparison.Ordinal);
        int b = src.IndexOf('}', a);
        string body = src[a..b];
        Assert.DoesNotContain("Then(", body);
        Assert.DoesNotContain("SafeClose", body);
        Assert.Contains("_app.CheckForUpdatesNow()", body);
        Assert.Contains("RepeatBehavior.Forever", src);
    }

    [Fact]
    public void TheRowsAreInTheModelsOrder()
    {
        var doc = Xaml("Views/TrayMenu.xaml");
        var handler = new Dictionary<TrayMenuRow, string>
        {
            [TrayMenuRow.Update] = "OnUpdateRow", [TrayMenuRow.Sensors] = "OnSensors", [TrayMenuRow.Connection] = "OnConnection",
            [TrayMenuRow.Compose] = "OnCompose", [TrayMenuRow.Messages] = "OnMessages", [TrayMenuRow.Contacts] = "OnContacts",
            [TrayMenuRow.Windows] = "OnWindowsRow", // (1.6.0)
            [TrayMenuRow.Remote] = "OnRemote", // (1.4.4)
            [TrayMenuRow.Audio] = "OnAudioRow", // (ZIGMon 5.90)
            [TrayMenuRow.Pause] = "OnPauseRow", [TrayMenuRow.TestAlert] = "OnTest", [TrayMenuRow.OpenZigmon] = "OnOpen",
            [TrayMenuRow.CheckUpdates] = "OnCheckUpdates", // (1.4.5)
            [TrayMenuRow.Settings] = "OnSettings", [TrayMenuRow.Exit] = "OnExit",
        };
        var inXaml = doc.Descendants(P + "Button").Select(b => (string?)b.Attribute("Click"))
            .Where(c => c is not null && handler.ContainsValue(c)).ToList();
        Assert.Equal(Enum.GetValues<TrayMenuRow>().Select(r => handler[r]), inXaml);
        // the pause submenu: Resume (while paused), 15 min, 1 h, until resumed
        var pause = Named(doc, "PausePanel").Elements(P + "Button").Select(b => (string?)b.Attribute("Click"));
        Assert.Equal(new[] { "OnResume", "OnPause15", "OnPause60", "OnPauseForever" }, pause);
    }
}

/// <summary>1.4.4: each setting is changed in exactly one window - found by reading the windows' code.</summary>
public class OneHomePerSettingTests
{
    private static string Views => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views");

    /// <summary>The window a file belongs to (a sensor row is part of Watched sensors).</summary>
    private static string WindowOf(string file)
    {
        string name = Path.GetFileName(file);
        if (name == "SensorRow.cs") return "SensorsWindow";
        return name.Split('.')[0];
    }

    private static Dictionary<string, string> Sources() => Directory.GetFiles(Views)
        .Where(f => f.EndsWith(".cs", StringComparison.Ordinal) || f.EndsWith(".xaml", StringComparison.Ordinal))
        .ToDictionary(f => f, File.ReadAllText);

    private static string Assign(string key) => @"(?<![\w.])(?:S|_app\.Settings|Settings)\." + key + @"\s*=(?!=)";

    /// <summary>Each setting key, how a window changes it, and the one window that may.</summary>
    private static readonly (string Key, string Pattern, string Home)[] Homes =
    {
        ("Sound", @"\.SetSoundOn\(|" + Assign("Sound"), "SettingsWindow"),
        ("BringToFront", @"\.SetBringToFront\(|" + Assign("BringToFront"), "SettingsWindow"),
        ("AutoUpdate", @"\.SetAutoUpdate\(|" + Assign("AutoUpdate"), "SettingsWindow"),
        ("TrayClicks", @"\.SetTrayAction\(|" + Assign("TrayClicks"), "SettingsWindow"),
        ("SoundId", Assign("SoundId"), "SettingsWindow"),
        ("SoundFile", Assign("SoundFile"), "SettingsWindow"),
        ("SoundSeconds", Assign("SoundSeconds"), "SettingsWindow"),
        ("Volume", Assign("Volume"), "SettingsWindow"),
        ("AutoCloseSeconds", Assign("AutoCloseSeconds"), "SettingsWindow"),
        ("Monitor", Assign("Monitor"), "SettingsWindow"),
        ("SmsPopups", Assign("SmsPopups"), "SettingsWindow"),
        ("SmsSound", Assign("SmsSound"), "SettingsWindow"),
        ("SmsSoundId", Assign("SmsSoundId"), "SettingsWindow"),
        ("DeckPopups", Assign("DeckPopups"), "SettingsWindow"),
        ("Windows", @"\.ResetWindowPlaces\(", "SettingsWindow"),
        // pausing is a quick action: the tray menu (Settings only shows it, with Resume, while paused)
        ("PausedUntil", @"_app\.Pause\(|" + Assign("PausedUntil") + "|" + Assign("PausedUntilResumed"), "TrayMenu"),
        ("ServerUrl", @"\.ApplyConnection\(|\.RemoveConnection\(|" + Assign("ServerUrl"), "ConnectionWindow"),
        ("Watched", @"\.SetWatched\(|\.SetAlsoWhenClears\(|\.SetSound\(", "SensorsWindow"),
        // (1.5.0) each sensor's and each kind of ZIGMon's alerts' own card, sound, volume, times: Watched sensors
        ("Sources", @"\.SetSourceOn\(|\.SaveAlertStyle\(", "SensorsWindow"),
        ("ContactsView", Assign("ContactsView"), "ContactsWindow"),
        // (1.8.1) how an SMS marks its codes, numbers and links: Settings → SMS pop-ups
        ("SmsHighlight", Assign("SmsHighlight"), "SettingsWindow"),
        ("SmsHidden", @"\.HideConversation\(|\.HideMessage\(|\.RestoreConversation\(|\.RestoreMessage\(", "MessagesWindow"),
        // (1.4.4) the TV remote's shortcut, wheel and typing: Settings. What the Remote window is like (the TV
        // chosen last, "send as you type", Enter, on top) is kept by the window itself, as ContactsView is
        ("Remote", @"\.SetRemoteOption\(", "SettingsWindow"),
        // (1.6.0) where each device was put on the Zigbee map, and its view: the map itself (a topic window)
        ("ZigbeeMap", @"\.SaveMapPlace\(|\.SaveMapView\(|\.ResetMapPlaces\(", "TopicWindow"),
    };

    /// <summary>Kept by the app itself, not set in a window (or set with another key above).</summary>
    private static readonly string[] NotSetInAWindow =
    {
        "Format", "ProtectedKey", "KeyHint", "ProtectedNextKey", "Pin", "House", "Mutes", "PausedUntilResumed", "AutoClose", "HasConnection",
    };

    [Fact]
    public void EachSettingIsChangedInExactlyOneWindow()
    {
        var src = Sources();
        foreach (var (key, pattern, home) in Homes)
        {
            var windows = src.Where(kv => Regex.IsMatch(kv.Value, pattern)).Select(kv => WindowOf(kv.Key)).Distinct().ToList();
            Assert.True(windows.Count == 1 && windows[0] == home,
                key + " is changed in " + (windows.Count == 0 ? "no window" : string.Join(", ", windows)) + "; its one home is " + home);
        }
        // Start with Windows lives in the registry, not settings.json: one window as well
        var start = src.Where(kv => kv.Value.Contains(".SetAutostart(", StringComparison.Ordinal)).Select(kv => WindowOf(kv.Key)).Distinct();
        Assert.Equal(new[] { "SettingsWindow" }, start);
    }

    [Fact]
    public void EveryKeyOfSettingsJsonHasAHome()
    {
        // a key added later must say where it is set
        var props = typeof(NotifierSettings).GetProperties().Select(p => p.Name);
        var known = Homes.Select(h => h.Key).Concat(NotSetInAWindow).ToHashSet();
        foreach (var p in props) Assert.True(known.Contains(p), "settings.json key " + p + " has no home in OneHomePerSettingTests");
    }

    [Fact]
    public void TheOtherWindowsDoNotRepeatAGlobalSwitch()
    {
        // Messages, Contacts, Watched sensors and Connection: no switch that is also in Settings
        foreach (var f in new[] { "MessagesWindow.xaml", "ContactsWindow.xaml", "SensorsWindow.xaml", "ConnectionWindow.xaml" })
        {
            string x = File.ReadAllText(Path.Combine(Views, f));
            foreach (var words in new[] { "Play a sound", "Bring to front", "Start with Windows", "Update automatically", "Pause alerts", "Show a pop-up" })
                Assert.DoesNotContain(words, x);
        }
    }
}

/// <summary>1.4.4: the Alert settings window is the Alerts section of Settings.</summary>
public class AlertSettingsInSettingsTests
{
    private static readonly XNamespace P = "http://schemas.microsoft.com/winfx/2006/xaml/presentation";
    private static readonly XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";

    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);
    private static XDocument Xaml(string rel) => XDocument.Load(App(rel));
    private static XElement Named(XDocument d, string name) => d.Descendants().Single(e => (string?)e.Attribute(X + "Name") == name);

    [Fact]
    public void OpeningAlertSettingsLandsOnSettingsAlerts()
    {
        Assert.Equal(SettingsSections.Alerts, SettingsSections.For(TrayAction.AlertSettings));
        foreach (var a in Enum.GetValues<TrayAction>().Where(a => a != TrayAction.AlertSettings)) Assert.Null(SettingsSections.For(a));

        string ctl = File.ReadAllText(App("AppController.cs"));
        Assert.Contains("public void ShowAlertSettings() => ShowSettings(SettingsSections.For(TrayAction.AlertSettings));", ctl);
        Assert.Contains("case TrayAction.AlertSettings: ShowAlertSettings(); break;", ctl);
        int at = ctl.IndexOf("public void ShowSettings(string? section = null)", StringComparison.Ordinal);
        Assert.True(at > 0);
        Assert.Contains("_settingsWindow.ShowSection(section)", ctl[at..ctl.IndexOf("\n    }\n", at, StringComparison.Ordinal)]);
        Assert.DoesNotContain("AlertSettingsWindow", ctl);

        // the window is gone, and nothing opens it
        Assert.False(File.Exists(App("Views/AlertSettingsWindow.xaml")));
        Assert.False(File.Exists(App("Views/AlertSettingsWindow.xaml.cs")));
        foreach (var f in Directory.GetFiles(App("Views")).Concat(Directory.GetFiles(App(""), "*.cs")))
            Assert.DoesNotContain("new AlertSettingsWindow", File.ReadAllText(f));

        // a click set to it in 1.4.3 says where it goes now
        Assert.Contains("Settings", TrayActions.Label(TrayAction.AlertSettings));
        Assert.Equal("alertSettings", TrayActions.Id(TrayAction.AlertSettings));
    }

    [Fact]
    public void SettingsHasTheAlertsSectionWithWhatAlertSettingsHad()
    {
        var doc = Xaml("Views/SettingsWindow.xaml");
        var alerts = Named(doc, "AlertsSection");
        foreach (var n in new[] { "SoundOn", "SoundList", "FileChoice", "LengthChoices", "VolumeSlider", "CloseChoices", "MonitorBox", "FrontOn",
                     "SmsPopupsOn", "SmsSoundOn", "SmsSoundChoices", "DeckOn", "PausedBar", "SoundSection", "PopupsSection", "SmsSection" })
            Assert.Contains(alerts.Descendants(), e => (string?)e.Attribute(X + "Name") == n);
        // no Pause buttons: only the status line with Resume, while paused
        var clicks = doc.Descendants().Select(e => (string?)e.Attribute("Click")).ToList();
        foreach (var gone in new[] { "OnPause15", "OnPause60", "OnPauseForever", "OnAlertSettings", "OnOpen" }) Assert.DoesNotContain(gone, clicks);
        Assert.Equal("Collapsed", (string?)Named(doc, "PausedBar").Attribute("Visibility"));
        string src = File.ReadAllText(App("Views/SettingsWindow.xaml.cs"));
        Assert.DoesNotContain("_app.Pause(", src);
        Assert.Contains("PausedBar.Visibility = paused ? Visibility.Visible : Visibility.Collapsed;", src);
    }

    [Fact]
    public void TheSectionListGoesToEverySection()
    {
        var doc = Xaml("Views/SettingsWindow.xaml");
        var nav = Named(doc, "Nav").Elements(P + "RadioButton").ToList();
        Assert.Equal(SettingsSections.All.Select(s => s.Id), nav.Select(r => (string?)r.Attribute("Tag")));
        Assert.All(nav, r => Assert.Equal("OnNav", (string?)r.Attribute("Click")));
        // sub-entries are indented: Sound, Pop-up window, SMS pop-ups under Alerts
        foreach (var (s, r) in SettingsSections.All.Zip(nav))
            Assert.Equal(s.Sub ? "{StaticResource NavSub}" : "{StaticResource NavItem}", (string?)r.Attribute("Style"));
        string src = File.ReadAllText(App("Views/SettingsWindow.xaml.cs"));
        foreach (var s in SettingsSections.All)
        {
            string target = char.ToUpperInvariant(s.Id[0]) + s.Id[1..] + "Section";
            Named(doc, target);
            Assert.Contains("] = " + target, src);
        }
        // the sections are in the page in the list's order
        var order = doc.Descendants().Select(e => (string?)e.Attribute(X + "Name")).Where(n => n is not null && n.EndsWith("Section", StringComparison.Ordinal)).ToList();
        Assert.Equal(SettingsSections.All.Select(s => char.ToUpperInvariant(s.Id[0]) + s.Id[1..] + "Section"), order);
        Assert.Contains("SettingsSections.Current(", src);
        Assert.Contains("internal void ShowSection(string id)", src);
        Assert.Contains("WindowPlacer.Attach(this, WindowPlacement.Settings, app)", src);
    }

    [Fact]
    public void TheListMarksTheSectionAtTheTop()
    {
        var tops = new double[] { 60, 300, 350, 900, 1300, 1900, 2300, 2500 };
        Assert.Equal(0, SettingsSections.Current(tops, 0, 700, 2800));
        Assert.Equal(1, SettingsSections.Current(tops, 280, 700, 2800));
        Assert.Equal(2, SettingsSections.Current(tops, 340, 700, 2800));
        Assert.Equal(3, SettingsSections.Current(tops, 1000, 700, 2800));
        Assert.Equal(7, SettingsSections.Current(tops, 2100, 700, 2800)); // the end: the last one
        Assert.Equal(0, SettingsSections.Current(tops, 0, 3000, 2800)); // all of it fits: the first
        Assert.Equal(-1, SettingsSections.Current(Array.Empty<double>(), 0, 100, 100));
        Assert.True(SettingsSections.IsKnown("alerts"));
        Assert.False(SettingsSections.IsKnown("nope"));
        Assert.False(SettingsSections.IsKnown(null));
    }
}

/// <summary>1.4.4 moved the settings between windows, not in settings.json: a 1.4.3 file loads as it was.</summary>
public class OldSettingsFileTests
{
    private const string File143 = """
    {
      "format": 1,
      "serverUrl": "https://zigmon.example.net",
      "protectedKey": "AAAA",
      "keyHint": "xQ",
      "house": "Home",
      "watched": [ { "id": "s1", "name": "Hall", "alsoWhenClears": true, "soundId": "bell" } ],
      "pausedUntilResumed": true,
      "sound": false,
      "bringToFront": true,
      "autoCloseSeconds": 300,
      "soundId": "doorbell",
      "soundSeconds": 15,
      "volume": 35,
      "monitor": "cursor",
      "autoUpdate": false,
      "smsPopups": false,
      "deckPopups": false,
      "smsSound": false,
      "smsSoundId": "chime",
      "windows": {
        "alertSettings": { "left": 100, "top": 80, "width": 580, "height": 760, "scale": 1 },
        "settings": { "left": 300, "top": 90, "width": 600, "height": 780, "scale": 1 }
      },
      "contactsView": "list",
      "trayClicks": { "click": "alertSettings", "doubleClick": "sensors", "middleClick": "pause", "ctrlClick": "nothing", "shiftClick": "nothing" }
    }
    """;

    private static string TempPath() => Path.Combine(Path.GetTempPath(), "zn-" + Guid.NewGuid().ToString("N"), "settings.json");

    [Fact]
    public void A143FileLoadsUnchanged()
    {
        string path = TempPath();
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, File143);
        var store = new SettingsStore(path);
        var s = store.Load(DateTimeOffset.UtcNow);

        Assert.False(s.Sound);
        Assert.True(s.BringToFront);
        Assert.Equal(300, s.AutoCloseSeconds);
        Assert.Equal("doorbell", s.SoundId);
        Assert.Equal(15, s.SoundSeconds);
        Assert.Equal(35, s.Volume);
        Assert.Equal("cursor", s.Monitor);
        Assert.False(s.AutoUpdate);
        Assert.False(s.SmsPopups);
        Assert.False(s.DeckPopups);
        Assert.False(s.SmsSound);
        Assert.Equal("chime", s.SmsSoundId);
        Assert.True(s.PausedUntilResumed);
        Assert.Equal("list", s.ContactsView);
        Assert.Equal("bell", s.Watched.Single().SoundId);
        // a click set to Alert settings: still that action - it opens Settings → Alerts now
        Assert.Equal(TrayAction.AlertSettings, s.TrayClicks.Get(TrayGesture.Click));
        Assert.Equal(SettingsSections.Alerts, SettingsSections.For(s.TrayClicks.Get(TrayGesture.Click)));
        Assert.Equal(TrayAction.PauseResume, s.TrayClicks.Get(TrayGesture.MiddleClick));
        // the old window's place is kept as it was (Reset forgets it with the rest)
        Assert.True(s.Windows.ContainsKey("alertSettings"));
        Assert.Equal(580, s.Windows["alertSettings"].Width);

        // saved again: every key of the old file is still there, with the same value
        store.Save(s);
        using var before = JsonDocument.Parse(File143);
        using var after = JsonDocument.Parse(File.ReadAllText(path));
        foreach (var p in before.RootElement.EnumerateObject())
        {
            Assert.True(after.RootElement.TryGetProperty(p.Name, out var v), p.Name + " was dropped");
            if (p.Name == "format") { Assert.Equal("2", v.GetRawText()); continue; }   // (1.9.1) format 2: ZIGMon's alerts' defaults
            if (p.Value.ValueKind is JsonValueKind.String or JsonValueKind.Number or JsonValueKind.True or JsonValueKind.False)
                Assert.Equal(p.Value.GetRawText(), v.GetRawText());
        }
        Assert.Equal("alertSettings", after.RootElement.GetProperty("trayClicks").GetProperty("click").GetString());
        // and a second load gives the same file
        var again = store.Load(DateTimeOffset.UtcNow);
        string first = File.ReadAllText(path);
        store.Save(again);
        Assert.Equal(first, File.ReadAllText(path));
    }
}

/// <summary>1.4.4: the StaticResource check covers every window, the changed ones among them.</summary>
public class AllXamlResourceTests
{
    private static readonly XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";
    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);

    [Fact]
    public void EveryWindowUsesOnlyDefinedResources()
    {
        var theme = XDocument.Load(App("Theme.xaml")).Descendants().Select(e => (string?)e.Attribute(X + "Key")).OfType<string>().ToHashSet();
        var files = Directory.GetFiles(App("Views"), "*.xaml");
        Assert.Contains(files, f => f.EndsWith("SettingsWindow.xaml", StringComparison.Ordinal));
        Assert.Contains(files, f => f.EndsWith("TrayMenu.xaml", StringComparison.Ordinal));
        foreach (var f in files)
        {
            var doc = XDocument.Load(f);
            // a local style is found only once defined: count those defined above each use
            var seen = new HashSet<string>(theme);
            foreach (var e in doc.Descendants())
            {
                foreach (var a in e.Attributes())
                    foreach (Match m in Regex.Matches(a.Value, @"\{StaticResource ([A-Za-z0-9_]+)\}"))
                        Assert.True(seen.Contains(m.Groups[1].Value), Path.GetFileName(f) + " uses " + m.Groups[1].Value + " before anyone defines it");
                if ((string?)e.Attribute(X + "Key") is { } key) seen.Add(key);
            }
        }
        // the 1.4.1 check lists them by name: the changed ones are in it
        string list = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier.Tests", "MessagesDeleteTests.cs"));
        foreach (var f in files) Assert.Contains("[InlineData(\"Views/" + Path.GetFileName(f) + "\")]", list);
    }
}
