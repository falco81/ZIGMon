using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.4.3: Settings - what the tray icon's clicks do, kept in settings.json, with 1.4.2's behaviour by default.</summary>
public class TrayClickSettingsTests
{
    private static readonly DateTimeOffset Now = new(2026, 11, 29, 12, 0, 0, TimeSpan.Zero);

    private static string TempPath() => Path.Combine(Path.GetTempPath(), "zn-" + Guid.NewGuid().ToString("N"), "settings.json");

    [Fact]
    public void TheDefaultsAreWhatTheTrayIconDidIn142()
    {
        // 1.4.2: a double-click opened Watched sensors (Connection before set-up); a single or middle click did nothing
        var t = new NotifierSettings().TrayClicks;
        Assert.Equal(TrayAction.Nothing, t.Get(TrayGesture.Click));
        Assert.Equal(TrayAction.Sensors, t.Get(TrayGesture.DoubleClick));
        Assert.Equal(TrayAction.Nothing, t.Get(TrayGesture.MiddleClick));
        Assert.Equal(TrayAction.Nothing, t.Get(TrayGesture.CtrlClick));
        Assert.Equal(TrayAction.Nothing, t.Get(TrayGesture.ShiftClick));
        Assert.True(t.IsDefault);
    }

    [Fact]
    public void A142SettingsFileGetsTheDefaults()
    {
        var path = TempPath();
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        try
        {
            File.WriteAllText(path, "{\"format\":1,\"sound\":false,\"bringToFront\":true,\"contactsView\":\"list\"}");
            var s = new SettingsStore(path).Load(Now);
            Assert.True(s.TrayClicks.IsDefault);
            Assert.Equal(TrayAction.Sensors, s.TrayClicks.Get(TrayGesture.DoubleClick));
            Assert.False(s.Sound);
            Assert.True(s.BringToFront);
        }
        finally
        {
            Directory.Delete(Path.GetDirectoryName(path)!, true);
        }
    }

    [Fact]
    public void TheChoicesRoundTrip()
    {
        var path = TempPath();
        try
        {
            var store = new SettingsStore(path);
            var s = store.Load(Now);
            Assert.True(s.TrayClicks.IsDefault);
            s.TrayClicks.Set(TrayGesture.Click, TrayAction.Menu);
            s.TrayClicks.Set(TrayGesture.DoubleClick, TrayAction.Messages);
            s.TrayClicks.Set(TrayGesture.MiddleClick, TrayAction.PauseResume);
            s.TrayClicks.Set(TrayGesture.CtrlClick, TrayAction.Compose);
            s.TrayClicks.Set(TrayGesture.ShiftClick, TrayAction.OpenZigmon);
            store.Save(s);

            string json = File.ReadAllText(path);
            Assert.Contains("\"trayClicks\"", json);
            Assert.Contains("\"click\": \"menu\"", json);
            Assert.Contains("\"doubleClick\": \"messages\"", json);

            var back = new SettingsStore(path).Load(Now).TrayClicks;
            Assert.Equal(TrayAction.Menu, back.Get(TrayGesture.Click));
            Assert.Equal(TrayAction.Messages, back.Get(TrayGesture.DoubleClick));
            Assert.Equal(TrayAction.PauseResume, back.Get(TrayGesture.MiddleClick));
            Assert.Equal(TrayAction.Compose, back.Get(TrayGesture.CtrlClick));
            Assert.Equal(TrayAction.OpenZigmon, back.Get(TrayGesture.ShiftClick));
            Assert.False(back.IsDefault);
        }
        finally
        {
            Directory.Delete(Path.GetDirectoryName(path)!, true);
        }
    }

    [Fact]
    public void AnUnknownChoiceIsTheDefault()
    {
        var path = TempPath();
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        try
        {
            File.WriteAllText(path, "{\"trayClicks\":{\"click\":\"format-disk\",\"doubleClick\":null,\"middleClick\":\"test\"}}");
            var t = new SettingsStore(path).Load(Now).TrayClicks;
            Assert.Equal("nothing", t.Click);
            Assert.Equal("sensors", t.DoubleClick);
            Assert.Equal(TrayAction.TestAlert, t.Get(TrayGesture.MiddleClick));
        }
        finally
        {
            Directory.Delete(Path.GetDirectoryName(path)!, true);
        }
    }

    [Fact]
    public void EveryActionTheTaskNamesCanBeChosen()
    {
        Assert.Equal(new[]
        {
            "Show the tray menu", "Messages", "Write an SMS", "Contacts", "Watched sensors", "Open ZIGMon (browser)",
            "Alert settings", "Pause / resume alerts", "Test alert", "Connection", "Nothing",
        }, TrayActions.All.Select(a => a.Label));
        Assert.Equal(Enum.GetValues<TrayAction>().Length, TrayActions.All.Count);
        Assert.Equal(TrayActions.All.Count, TrayActions.All.Select(a => a.Id).Distinct().Count());
        foreach (var a in TrayActions.All) Assert.Equal(a.Action, TrayActions.FromId(a.Id));
        Assert.Null(TrayActions.FromId("rm -rf"));
    }

    [Fact]
    public void ClicksAreToldApart()
    {
        Assert.Equal(TrayGesture.Click, TrayActions.ForClick(left: true, middle: false, ctrl: false, shift: false));
        Assert.Equal(TrayGesture.CtrlClick, TrayActions.ForClick(true, false, true, false));
        Assert.Equal(TrayGesture.ShiftClick, TrayActions.ForClick(true, false, false, true));
        Assert.Equal(TrayGesture.CtrlClick, TrayActions.ForClick(true, false, true, true));
        Assert.Equal(TrayGesture.MiddleClick, TrayActions.ForClick(false, true, false, false));
        Assert.Null(TrayActions.ForClick(false, false, false, false)); // the right button: always the menu, elsewhere
    }

    [Fact]
    public void TheWaitIsWindowsDoubleClickTime()
    {
        Assert.Equal(TimeSpan.FromMilliseconds(500), TrayActions.DoubleClickDelay(500));
        Assert.Equal(TimeSpan.FromMilliseconds(900), TrayActions.DoubleClickDelay(900));
        Assert.Equal(TimeSpan.FromMilliseconds(500), TrayActions.DoubleClickDelay(0));
        Assert.Equal(TimeSpan.FromMilliseconds(500), TrayActions.DoubleClickDelay(-1));
        Assert.Equal(TimeSpan.FromMilliseconds(500), TrayActions.DoubleClickDelay(60_000));
    }

    [Fact]
    public void ResetForgetsEveryWindowPlace()
    {
        var places = new Dictionary<string, WindowPlace>(StringComparer.Ordinal)
        {
            [WindowPlacement.Messages] = new() { Width = 800, Height = 600 },
            [WindowPlacement.Settings] = new() { Width = 600, Height = 700 },
        };
        Assert.Equal(2, WindowPlacement.Sanitize(places).Count); // "settings" is a name that is kept
        Assert.Equal(2, WindowPlacement.Forget(places));
        Assert.Empty(places);
        Assert.Equal(0, WindowPlacement.Forget(places));
    }
}

/// <summary>1.4.3: the tray icon's clicks, and the single click that waits for a possible double-click.</summary>
public class TrayClickDispatcherTests
{
    private sealed class FakeTimer : IDelayTimer
    {
        public TimeSpan? Waiting { get; private set; }
        private Action? _then;
        public int Starts { get; private set; }

        public void Start(TimeSpan after, Action then)
        {
            Starts++;
            Waiting = after;
            _then = then;
        }

        public void Cancel()
        {
            Waiting = null;
            _then = null;
        }

        /// <summary>The double-click time went by.</summary>
        public void Elapse()
        {
            var t = _then;
            Waiting = null;
            _then = null;
            t?.Invoke();
        }
    }

    private static readonly TimeSpan DoubleTime = TimeSpan.FromMilliseconds(430);

    private static (TrayClickDispatcher D, FakeTimer T, List<TrayAction> Ran) Make(TrayClickSettings s)
    {
        var timer = new FakeTimer();
        var ran = new List<TrayAction>();
        return (new TrayClickDispatcher(s.Get, () => DoubleTime, timer, ran.Add), timer, ran);
    }

    [Fact]
    public void TheDefaultsDoWhat142Did()
    {
        var (d, t, ran) = Make(new TrayClickSettings());
        d.OnClick(TrayGesture.Click);
        Assert.Empty(ran);
        Assert.Equal(0, t.Starts); // nothing to wait for
        d.OnDoubleClick();
        Assert.Equal(new[] { TrayAction.Sensors }, ran);
        d.OnClick(TrayGesture.MiddleClick);
        Assert.Equal(new[] { TrayAction.Sensors }, ran);
    }

    [Fact]
    public void WithADoubleClickActionTheClickWaitsTheDoubleClickTime()
    {
        var s = new TrayClickSettings();
        s.Set(TrayGesture.Click, TrayAction.Menu);
        var (d, t, ran) = Make(s);
        d.OnClick(TrayGesture.Click);
        Assert.Empty(ran);
        Assert.Equal(DoubleTime, t.Waiting);
        Assert.Equal(TrayAction.Menu, d.Pending);
        t.Elapse();
        Assert.Equal(new[] { TrayAction.Menu }, ran);
        Assert.Null(d.Pending);
    }

    [Fact]
    public void ADoubleClickDoesNotAlsoDoTheClick()
    {
        var s = new TrayClickSettings();
        s.Set(TrayGesture.Click, TrayAction.Menu);
        var (d, t, ran) = Make(s);
        // WinForms: MouseClick after the first click, MouseDoubleClick on the second (no MouseClick for it)
        d.OnClick(TrayGesture.Click);
        d.OnDoubleClick();
        Assert.Equal(new[] { TrayAction.Sensors }, ran);
        Assert.Null(t.Waiting);
        t.Elapse(); // a timer that ticks late anyway does nothing
        Assert.Equal(new[] { TrayAction.Sensors }, ran);
    }

    [Fact]
    public void WithoutADoubleClickActionTheClickActsAtOnce()
    {
        var s = new TrayClickSettings();
        s.Set(TrayGesture.Click, TrayAction.Messages);
        s.Set(TrayGesture.DoubleClick, TrayAction.Nothing);
        var (d, t, ran) = Make(s);
        d.OnClick(TrayGesture.Click);
        Assert.Equal(new[] { TrayAction.Messages }, ran);
        Assert.Equal(0, t.Starts);
        d.OnDoubleClick();
        Assert.Equal(new[] { TrayAction.Messages }, ran);
    }

    [Fact]
    public void CtrlAndShiftClicksWaitToo_MiddleNever()
    {
        var s = new TrayClickSettings();
        s.Set(TrayGesture.CtrlClick, TrayAction.Compose);
        s.Set(TrayGesture.ShiftClick, TrayAction.Contacts);
        s.Set(TrayGesture.MiddleClick, TrayAction.PauseResume);
        var (d, t, ran) = Make(s);
        d.OnClick(TrayGesture.MiddleClick);
        Assert.Equal(new[] { TrayAction.PauseResume }, ran);
        Assert.Equal(0, t.Starts);
        d.OnClick(TrayGesture.CtrlClick);
        Assert.Equal(TrayAction.Compose, d.Pending);
        t.Elapse();
        d.OnClick(TrayGesture.ShiftClick);
        d.OnDoubleClick();
        Assert.Equal(new[] { TrayAction.PauseResume, TrayAction.Compose, TrayAction.Sensors }, ran);
    }

    [Fact]
    public void AClickStillWaitingWhenAnotherComesWasAClickOfItsOwn()
    {
        var s = new TrayClickSettings();
        s.Set(TrayGesture.Click, TrayAction.TestAlert);
        s.Set(TrayGesture.ShiftClick, TrayAction.Connection);
        var (d, t, ran) = Make(s);
        d.OnClick(TrayGesture.Click);
        d.OnClick(TrayGesture.ShiftClick);
        Assert.Equal(new[] { TrayAction.TestAlert }, ran);
        Assert.Equal(TrayAction.Connection, d.Pending);
        t.Elapse();
        Assert.Equal(new[] { TrayAction.TestAlert, TrayAction.Connection }, ran);
    }

    [Fact]
    public void TheChoiceIsReadAtTheClick()
    {
        var s = new TrayClickSettings();
        var (d, _, ran) = Make(s);
        d.OnDoubleClick();
        s.Set(TrayGesture.DoubleClick, TrayAction.AlertSettings); // changed in Settings meanwhile
        d.OnDoubleClick();
        Assert.Equal(new[] { TrayAction.Sensors, TrayAction.AlertSettings }, ran);
    }
}

/// <summary>1.4.3: a click set to an SMS or contacts action ZIGMon does not allow behaves like the locked tray rows.</summary>
public class TrayActionGateTests
{
    private static readonly SmsPermissions Older = SmsPermissions.None; // a ZIGMon before 5.59.4
    private static readonly SmsPermissions Nothing = SmsPermissions.None with { Offered = true };
    private static readonly SmsPermissions ReadOnly = new SmsPermissions(true, false, false, true) { Offered = true };
    private static readonly SmsPermissions All = new SmsPermissions(true, true, true, true) { Offered = true, ContactsEdit = true };

    private static TrayGate Gate(TrayAction a, SmsPermissions p, bool hasConnection = true, bool connected = true, bool hasAddress = true) =>
        TrayActionGate.Decide(a, hasConnection, connected, hasAddress, p);

    [Fact]
    public void LockedSmsActionsSayWhatToSwitchOnInZigmon()
    {
        var send = Gate(TrayAction.Compose, ReadOnly);
        Assert.Equal(TrayGateKind.Locked, send.Kind);
        Assert.Equal("Write an SMS", send.Title);
        Assert.Equal(ReadOnly.LockedReason(send: true), send.Why);
        Assert.Contains("\"SMS: send\"", send.Why);

        var read = Gate(TrayAction.Messages, Nothing);
        Assert.Equal(TrayGateKind.Locked, read.Kind);
        Assert.Equal("Messages", read.Title);
        Assert.Contains("\"SMS: read\"", read.Why);

        var contacts = Gate(TrayAction.Contacts, ReadOnly);
        Assert.Equal(TrayGateKind.Locked, contacts.Kind);
        Assert.Equal("Contacts", contacts.Title);
        Assert.Equal(ReadOnly.ContactsLockedReason(edit: false), contacts.Why);
        Assert.Contains("\"Contacts\"", contacts.Why);

        Assert.Contains("5.59.4", Gate(TrayAction.Messages, Older).Why);
        var noGateway = Gate(TrayAction.Compose, new SmsPermissions(true, true, false, false) { Offered = true });
        Assert.Contains("gateway", noGateway.Why);
    }

    [Fact]
    public void AllowedOnesRun()
    {
        foreach (var a in new[] { TrayAction.Compose, TrayAction.Messages, TrayAction.Contacts })
            Assert.Equal(TrayGateKind.Run, Gate(a, All).Kind);
        Assert.Equal(TrayGateKind.Run, Gate(TrayAction.Messages, ReadOnly).Kind);
        foreach (var a in new[] { TrayAction.Menu, TrayAction.TestAlert, TrayAction.AlertSettings, TrayAction.PauseResume, TrayAction.Connection, TrayAction.Nothing })
            Assert.Equal(TrayGateKind.Run, Gate(a, Older, hasConnection: false, connected: false, hasAddress: false).Kind);
    }

    [Fact]
    public void BeforeTheConnectionItIsNotCalledAnOldZigmon()
    {
        // set up but not connected just now: the permissions are not known, so not "older than 5.59.4"
        var g = Gate(TrayAction.Compose, Older, connected: false);
        Assert.Equal(TrayGateKind.Locked, g.Kind);
        Assert.Equal(TrayActionGate.NotConnected, g.Why);
        Assert.DoesNotContain("5.59.4", g.Why);
    }

    [Fact]
    public void NotSetUpYetOpensConnection()
    {
        foreach (var a in new[] { TrayAction.Compose, TrayAction.Messages, TrayAction.Contacts, TrayAction.Sensors })
            Assert.Equal(TrayGateKind.Connect, Gate(a, Older, hasConnection: false, connected: false).Kind);
        Assert.Equal(TrayGateKind.Connect, Gate(TrayAction.OpenZigmon, Older, hasConnection: false, connected: false, hasAddress: false).Kind);
        // the default double-click, as in 1.4.2's ShowMain: Watched sensors once set up
        Assert.Equal(TrayGateKind.Run, Gate(TrayAction.Sensors, Older, connected: false).Kind);
    }
}

/// <summary>1.4.3: the Settings window's XAML and how the app is wired to it, checked for what cannot be seen on Linux.</summary>
public class SettingsWindowTests
{
    private static readonly XNamespace P = "http://schemas.microsoft.com/winfx/2006/xaml/presentation";
    private static readonly XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";

    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);
    private static XDocument Xaml(string rel) => XDocument.Load(App(rel));
    private static XElement Named(XDocument d, string name) => d.Descendants().Single(e => (string?)e.Attribute(X + "Name") == name);

    [Fact]
    public void TheWindowHasEverySettingWithItsHandler()
    {
        var doc = Xaml("Views/SettingsWindow.xaml");
        string src = File.ReadAllText(App("Views/SettingsWindow.xaml.cs"));
        var handlers = new Dictionary<string, string>
        {
            ["SoundOn"] = "OnSound", ["FrontOn"] = "OnFront", ["StartOn"] = "OnStart", ["AutoUpdateOn"] = "OnAutoUpdate",
            ["UpdateButton"] = "OnUpdate", ["ResetPlacesButton"] = "OnResetPlaces", ["OpenButton"] = "OnOpen",
            ["ResumeButton"] = "OnResume", ["DefaultsButton"] = "OnTrayDefaults",
        };
        foreach (var (name, handler) in handlers)
        {
            Assert.Equal(handler, (string?)Named(doc, name).Attribute("Click"));
            Assert.Contains("private void " + handler + "(object sender, RoutedEventArgs e)", src);
        }
        foreach (var h in new[] { "OnAlertSettings", "OnConnection", "OnPause15", "OnPause60", "OnPauseForever", "OnDone" })
        {
            Assert.Contains(doc.Descendants(), e => (string?)e.Attribute("Click") == h);
            Assert.Contains("private void " + h + "(", src);
        }
        Assert.Equal("CheckBox", Named(doc, "SoundOn").Name.LocalName);
        Assert.Equal("{StaticResource Switch}", (string?)Named(doc, "StartOn").Attribute("Style"));
        Named(doc, "GestureRows");
        Named(doc, "DelayNote");
        // remembers its own place, and the dark look of the other windows
        Assert.Contains("WindowPlacer.Attach(this, WindowPlacement.Settings, app)", src);
        Assert.Contains("Native.DarkTitleBar(this)", src);
        Assert.Equal("{StaticResource BgBrush}", (string?)doc.Root!.Attribute("Background"));
        // the code-behind's own FindResource keys are defined too
        var keys = Xaml("Theme.xaml").Descendants().Concat(doc.Descendants()).Select(e => (string?)e.Attribute(X + "Key")).Where(k => k is not null).ToHashSet();
        foreach (Match m in Regex.Matches(src, @"FindResource\(""([A-Za-z]+)""\)")) Assert.Contains(m.Groups[1].Value, keys);
        // switches through the app, so the tray menu follows
        foreach (var call in new[] { "_app.SetSoundOn(", "_app.SetBringToFront(", "_app.SetAutostart(", "_app.SetAutoUpdate(", "_app.SetTrayAction(", "_app.ResetWindowPlaces()" })
            Assert.Contains(call, src);
        Assert.Contains("_app.StatusChanged += Fill;", src);
        Assert.Contains("_app.StatusChanged -= Fill;", src);
    }

    [Fact]
    public void TheTrayMenuHasSettingsNextToAlertSettings()
    {
        var doc = Xaml("Views/TrayMenu.xaml");
        var items = Named(doc, "Items").Elements().ToList();
        int alert = items.FindIndex(e => (string?)e.Attribute("Click") == "OnAlertSettings");
        Assert.True(alert >= 0);
        Assert.Equal("SettingsRow", (string?)items[alert + 1].Attribute(X + "Name"));
        Assert.Equal("OnSettings", (string?)items[alert + 1].Attribute("Click"));
        Assert.Contains(items[alert + 1].Descendants(P + "TextBlock"), t => (string?)t.Attribute("Text") == "Settings…");
        string src = File.ReadAllText(App("Views/TrayMenu.xaml.cs"));
        Assert.Contains("Then(_app.ShowSettings)", src);
    }

    [Fact]
    public void TheTrayMenuAndSettingsShareTheSwitches()
    {
        string tray = File.ReadAllText(App("Views/TrayMenu.xaml.cs"));
        Assert.Contains("_app.SetSoundOn(SoundToggle.IsChecked == true)", tray);
        Assert.Contains("_app.SetBringToFront(FrontToggle.IsChecked == true)", tray);
        Assert.Contains("_app.SetAutostart(StartToggle.IsChecked == true)", tray);
        Assert.DoesNotContain("_app.Settings.Sound =", tray);
        Assert.DoesNotContain("_app.Settings.BringToFront =", tray);
        // the locked rows and a click set to them take one path
        foreach (var a in new[] { "Compose", "Messages", "Contacts" }) Assert.Contains("_app.RunTrayAction(TrayAction." + a + ")", tray);
        string alerts = File.ReadAllText(App("Views/AlertSettingsWindow.xaml.cs"));
        Assert.Contains("_app.SetSoundOn(", alerts);
        Assert.Contains("_app.SetBringToFront(", alerts);
        Assert.Contains("_app.StatusChanged += FillShared;", alerts);

        string ctl = File.ReadAllText(App("AppController.cs"));
        foreach (var m in new[] { "public void SetSoundOn(", "public void SetBringToFront(", "public bool SetAutostart(", "public void SetTrayAction(" })
        {
            int at = ctl.IndexOf(m, StringComparison.Ordinal);
            Assert.True(at > 0, m);
            int end = ctl.IndexOf("\n    }", at, StringComparison.Ordinal);
            Assert.Contains("StatusChanged?.Invoke();", ctl[at..end]);
        }
    }

    [Fact]
    public void TheTrayIconsClicksGoThroughTheDispatcher()
    {
        string ctl = File.ReadAllText(App("AppController.cs"));
        Assert.Contains("_tray.Clicked += _clicks.OnClick;", ctl);
        Assert.Contains("_tray.DoubleClicked += _clicks.OnDoubleClick;", ctl);
        Assert.DoesNotContain("_tray.DoubleClicked += ShowMain;", ctl);
        Assert.Contains("SystemInformation.DoubleClickTime", ctl);
        Assert.Contains("_tray.MenuRequested += ShowMenu;", ctl); // right-click stays the menu
        // the locked path: the same notice as the menu's locked rows
        int run = ctl.IndexOf("public void RunTrayAction(", StringComparison.Ordinal);
        Assert.True(run > 0);
        string body = ctl[run..ctl.IndexOf("\n    }\n", run, StringComparison.Ordinal)];
        Assert.Contains("TrayActionGate.Decide(", body);
        Assert.Contains("NoticeWindow.ShowSmsLocked(gate.Title, gate.Why)", body);
        Assert.Contains("ShowConnection()", body);
        foreach (var a in Enum.GetValues<TrayAction>().Where(a => a != TrayAction.Nothing))
            Assert.Contains("case TrayAction." + a + ":", body);
        Assert.Contains("_settingsWindow?.Close();", ctl);

        string icon = File.ReadAllText(App("TrayIcon.cs"));
        Assert.Contains("_icon.MouseClick +=", icon);
        Assert.Contains("TrayActions.ForClick(", icon);
        Assert.Contains("Control.ModifierKeys", icon);
    }

    [Fact]
    public void ResetStopsOpenWindowsSavingTheOldPlace()
    {
        string placer = File.ReadAllText(App("WindowPlacer.cs"));
        Assert.Contains("app.WindowPlacesReset += OnReset;", placer);
        Assert.Contains("app.WindowPlacesReset -= OnReset", placer);
        Assert.Contains("if (!_forgotten) Save();", placer);
    }
}
