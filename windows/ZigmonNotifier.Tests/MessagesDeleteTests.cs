using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.4.1: "Delete conversation…" / "Delete message…" in Messages - hidden on this computer only.</summary>
public class SmsHidingTests
{
    private static readonly DateTimeOffset T0 = new(2026, 11, 28, 9, 0, 0, TimeSpan.Zero);
    private static readonly SmsContactRef Jana = new("c_5f2a9e", "Jana Nováková");

    private static SmsMessage In(string id, int minute, SmsContactRef? c = null, string number = "+420777123456", string text = "ahoj") =>
        new(id, true, number, c, text, T0.AddMinutes(minute), null);

    private static SmsMessage Out(string id, int minute, SmsContactRef? c = null, string number = "+420777123456") =>
        new(id, false, number, c, "ok", T0.AddMinutes(minute), true);

    private static SmsConversation Thread(IEnumerable<SmsMessage> all, string key) => SmsThreads.Group(all).Single(t => t.Key == key);

    [Fact]
    public void ADeletedConversationIsHiddenAndTheOthersStay()
    {
        var h = new SmsHiddenSettings();
        var all = new[] { In("s_1", 0, Jana), Out("s_2", 1, Jana), In("s_3", 2, number: "+420600000001") };
        Assert.True(SmsHiding.HideThread(h, Thread(all, "contact:c_5f2a9e")));
        var left = SmsThreads.Group(SmsHiding.Visible(h, all));
        Assert.Equal("number:+420600000001", Assert.Single(left).Key);
        // all of them still there with "Show deleted"
        Assert.Equal(3, SmsHiding.Visible(h, all, showDeleted: true).Count);
        Assert.Equal(new SmsHiddenCount(1, 0), SmsHiding.Count(h, SmsThreads.Group(all)));
        // deleting it again changes nothing
        Assert.False(SmsHiding.HideThread(h, Thread(all, "contact:c_5f2a9e")));
    }

    [Fact]
    public void ANewerMessageBringsTheConversationBackWithOnlyThatMessage()
    {
        var h = new SmsHiddenSettings();
        var before = new[] { In("s_1", 0, Jana), Out("s_2", 1, Jana) };
        SmsHiding.HideThread(h, Thread(before, "contact:c_5f2a9e"));
        Assert.Empty(SmsHiding.Visible(h, before));

        var after = before.Append(In("s_9", 30, Jana, text: "jsi tam?")).ToList();
        var t = Assert.Single(SmsThreads.Group(SmsHiding.Visible(h, after)));
        Assert.Equal("s_9", Assert.Single(t.Messages).Id);
        // a message at the very moment deleted up to stays deleted
        Assert.True(SmsHiding.IsHidden(h, Out("s_2", 1, Jana)));
    }

    [Fact]
    public void ANumberThatBecameAContactKeepsWhatWasDeleted()
    {
        var h = new SmsHiddenSettings();
        var asNumber = new[] { In("s_1", 0), In("s_2", 1) };
        SmsHiding.HideThread(h, Thread(asNumber, "number:+420777123456"));
        // later ZIGMon names the number: the same messages now group under the contact
        var named = new[] { In("s_1", 0, Jana), In("s_2", 1, Jana) };
        Assert.Empty(SmsHiding.Visible(h, named));
        // and the other way round: a contact's conversation deleted covers its number too
        var h2 = new SmsHiddenSettings();
        SmsHiding.HideThread(h2, Thread(named, "contact:c_5f2a9e"));
        Assert.Empty(SmsHiding.Visible(h2, asNumber));
        // "00420…" and "+420…" are one number
        Assert.Empty(SmsHiding.Visible(h2, new[] { In("s_1", 0, number: "00420777123456") }));
    }

    [Fact]
    public void OneMessageIsDeletedByItsId()
    {
        var h = new SmsHiddenSettings();
        var all = new[] { In("s_1", 0, Jana), Out("s_2", 1, Jana), In("s_3", 2, Jana) };
        Assert.True(SmsHiding.HideMessage(h, all[1]));
        Assert.False(SmsHiding.HideMessage(h, all[1])); // already
        var t = Assert.Single(SmsThreads.Group(SmsHiding.Visible(h, all)));
        Assert.Equal(new[] { "s_1", "s_3" }, t.Messages.Select(m => m.Id));
        Assert.Equal(new SmsHiddenCount(0, 1), SmsHiding.Count(h, SmsThreads.Group(all)));
        Assert.Equal("1 message", SmsHiding.Count(h, SmsThreads.Group(all)).Text);
    }

    [Theory]
    [InlineData("")]
    [InlineData("local-0123456789abcdef")] // still being sent: ZIGMon's log gives it its own id soon
    [InlineData("s 1")]
    public void AMessageWithoutAnIdOfZigmonsCannotBeDeletedAlone(string id)
    {
        var h = new SmsHiddenSettings();
        var m = Out(id, 0);
        Assert.False(SmsHiding.CanHideById(m));
        Assert.False(SmsHiding.HideMessage(h, m));
        Assert.Empty(h.Messages);
    }

    [Fact]
    public void RestoringUndoesTheConversationAndItsSingleMessages()
    {
        var h = new SmsHiddenSettings();
        var all = new[] { In("s_1", 0, Jana), Out("s_2", 1, Jana), In("s_3", 2, number: "+420600000001") };
        SmsHiding.HideMessage(h, all[2]);
        SmsHiding.HideThread(h, Thread(all, "contact:c_5f2a9e"));
        Assert.Equal(new SmsHiddenCount(2, 0), SmsHiding.Count(h, SmsThreads.Group(all)));
        Assert.Equal("2 conversations", SmsHiding.Count(h, SmsThreads.Group(all)).Text);

        Assert.True(SmsHiding.RestoreThread(h, Thread(all, "contact:c_5f2a9e")));
        Assert.Empty(h.Threads); // the contact's key and its number's
        Assert.Equal(2, SmsHiding.Visible(h, all).Count);
        Assert.True(SmsHiding.RestoreMessage(h, all[2]));
        Assert.False(SmsHiding.RestoreMessage(h, all[2]));
        Assert.Equal(3, SmsHiding.Visible(h, all).Count);
        Assert.False(SmsHiding.Count(h, SmsThreads.Group(all)).Any);
    }

    [Fact]
    public void DeletingAConversationTakesInItsSingleDeletedMessages()
    {
        var h = new SmsHiddenSettings();
        var all = new[] { In("s_1", 0, Jana), Out("s_2", 1, Jana) };
        SmsHiding.HideMessage(h, all[0]);
        SmsHiding.HideThread(h, Thread(all, "contact:c_5f2a9e"));
        Assert.Empty(h.Messages); // covered by the "up to" now
        Assert.True(SmsHiding.HiddenByThread(h, all[0]));
    }

    [Fact]
    public void TheListsAreCappedOldestFirst()
    {
        var h = new SmsHiddenSettings();
        for (int i = 0; i < SmsHiding.MaxThreads + 20; i++)
        {
            string n = "+4206" + i.ToString("D8");
            SmsHiding.HideThread(h, Thread(new[] { In("s_t" + i, i, number: n) }, "number:" + n));
        }
        Assert.Equal(SmsHiding.MaxThreads, h.Threads.Count);
        Assert.DoesNotContain(SmsHiding.StoreKey("number:+420600000000"), h.Threads.Keys); // the first deleted went first
        Assert.Contains(SmsHiding.StoreKey("number:+4206" + (SmsHiding.MaxThreads + 19).ToString("D8")), h.Threads.Keys);

        for (int i = 0; i < SmsHiding.MaxMessages + 5; i++) SmsHiding.HideMessage(h, In("s_m" + i, i));
        Assert.Equal(SmsHiding.MaxMessages, h.Messages.Count);
        Assert.Equal("s_m5", h.Messages[0]);
        Assert.Equal("s_m" + (SmsHiding.MaxMessages + 4), h.Messages[^1]);
    }

    [Fact]
    public void WhatComesFromDiskIsCleaned()
    {
        var dirty = new SmsHiddenSettings
        {
            Threads = new Dictionary<string, DateTimeOffset>
            {
                [SmsHiding.StoreKey("contact:c_5f2a9e")] = T0,
                [SmsHiding.StoreKey("number:+420777123456")] = T0,
                ["number:+420777123456"] = T0, // a number written out: not a key the app writes
                ["h:" + new string('A', 32)] = T0,
                ["h:<script>"] = T0,
                [SmsHiding.StoreKey("number:+420600000001")] = DateTimeOffset.MinValue,
            },
            Messages = new List<string> { "s_1", "s_1", "local-abc", "bad id", "", new string('x', 65), "s_2" },
        };
        var clean = SmsHiding.Sanitize(dirty);
        Assert.Equal(new[] { SmsHiding.StoreKey("contact:c_5f2a9e"), SmsHiding.StoreKey("number:+420777123456") }.OrderBy(k => k, StringComparer.Ordinal),
            clean.Threads.Keys.OrderBy(k => k, StringComparer.Ordinal));
        Assert.Equal(new[] { "s_1", "s_2" }, clean.Messages);
        Assert.NotNull(SmsHiding.Sanitize(null));
        var s = new NotifierSettings { SmsHidden = null! };
        s.Sanitize(T0);
        Assert.NotNull(s.SmsHidden);
    }

    [Fact]
    public void WhatWasDeletedIsKeptInTheSettings()
    {
        string dir = Path.Combine(Path.GetTempPath(), "zn-" + Guid.NewGuid().ToString("N"));
        try
        {
            var store = new SettingsStore(Path.Combine(dir, "settings.json"));
            var s = new NotifierSettings();
            var all = new[] { In("s_1", 0, Jana), In("s_2", 5, number: "+420600000001"), In("s_3", 6, number: "+420600000001") };
            SmsHiding.HideThread(s.SmsHidden, Thread(all, "contact:c_5f2a9e"));
            SmsHiding.HideMessage(s.SmsHidden, all[1]);
            store.Save(s);

            var back = store.Load(T0);
            Assert.Equal(s.SmsHidden.Threads.OrderBy(k => k.Key, StringComparer.Ordinal), back.SmsHidden.Threads.OrderBy(k => k.Key, StringComparer.Ordinal));
            Assert.Equal(new[] { "s_2" }, back.SmsHidden.Messages);
            Assert.Equal(new[] { "s_3" }, SmsHiding.Visible(back.SmsHidden, all).Select(m => m.Id));
            string json = File.ReadAllText(store.Path);
            Assert.Contains("\"smsHidden\"", json);
            // what was deleted is kept without the numbers, the names or the text
            Assert.DoesNotContain("777123456", json);
            Assert.DoesNotContain("600000001", json);
            Assert.DoesNotContain("Jana", json);
            Assert.DoesNotContain("c_5f2a9e", json);
            Assert.DoesNotContain("ahoj", json);

            // an older settings.json (1.4.0) has none: nothing is hidden
            File.WriteAllText(store.Path, "{\"format\":1,\"smsPopups\":true}");
            Assert.Equal(3, SmsHiding.Visible(store.Load(T0).SmsHidden, all).Count);
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch (IOException) { }
        }
    }

    [Fact]
    public void TheConfirmationSaysZigmonKeepsItsLog()
    {
        Assert.Equal("Deletes it from this computer's Messages. ZIGMon keeps its SMS log; an administrator can clear it in ZIGMon.", SmsHiding.ServerNote);
        Assert.Equal("1 conversation, 2 messages", new SmsHiddenCount(1, 2).Text);
    }

    [Theory]
    [InlineData("contact:c_5f2a9e", true)]
    [InlineData("number:+420777123456", true)]
    [InlineData("number:777123456", true)]
    [InlineData("number:", false)]
    [InlineData("number:+420 777", false)]
    [InlineData("contact:jana", false)]
    [InlineData("", false)]
    public void ThreadKeysAreTheAppsOwn(string key, bool ok)
    {
        Assert.Equal(ok, SmsHiding.IsThreadKey(key));
        Assert.True(SmsHiding.IsStoreKey(SmsHiding.StoreKey(key)));
        Assert.False(SmsHiding.IsStoreKey(key));
    }
}

/// <summary>1.4.1: Alert settings → "Close by itself after", for the alert cards and the SMS cards alike.</summary>
public class AutoCloseTests
{
    private static readonly DateTimeOffset T0 = new(2026, 11, 28, 9, 0, 0, TimeSpan.Zero);

    [Fact]
    public void NeverMeansNever()
    {
        var c = new AutoCloseClock(T0);
        Assert.False(c.ShouldClose(T0.AddDays(3), 0, CardHold.None));
    }

    [Theory]
    [InlineData(10)] // 1.4.0 waited at least 30 s for an SMS card whatever was chosen
    [InlineData(30)]
    [InlineData(60)]
    [InlineData(300)]
    [InlineData(900)]
    public void ItClosesAfterTheTimeChosen(int seconds)
    {
        var c = new AutoCloseClock(T0);
        Assert.False(c.ShouldClose(T0.AddSeconds(seconds - 1), seconds, CardHold.None));
        Assert.True(c.ShouldClose(T0.AddSeconds(seconds), seconds, CardHold.None));
    }

    [Fact]
    public void ANewSmsJoiningStartsTheTimeAgain()
    {
        var c = new AutoCloseClock(T0);
        c.Restart(T0.AddSeconds(8));
        Assert.False(c.ShouldClose(T0.AddSeconds(12), 10, CardHold.None));
        Assert.True(c.ShouldClose(T0.AddSeconds(18), 10, CardHold.None));
    }

    [Fact]
    public void TheMouseOverItHoldsItAndThenItGetsTheWholeTime()
    {
        var c = new AutoCloseClock(T0);
        Assert.False(c.ShouldClose(T0.AddSeconds(40), 10, CardHold.MouseOver));
        // the mouse left at 40 s: ten more seconds from there
        Assert.False(c.ShouldClose(T0.AddSeconds(49), 10, CardHold.None));
        Assert.True(c.ShouldClose(T0.AddSeconds(50), 10, CardHold.None));
    }

    [Theory]
    [InlineData(false, false, "", false, false, CardHold.None)]
    [InlineData(true, false, "", false, false, CardHold.MouseOver)]
    [InlineData(false, true, "Budu tam", false, false, CardHold.Typing)]
    [InlineData(false, true, "", false, false, CardHold.None)]      // the reply box open but empty: it may close
    [InlineData(false, true, "  \n ", false, false, CardHold.None)] // only spaces are not an answer
    [InlineData(false, false, "Budu tam", false, false, CardHold.None)] // words left in a closed box
    [InlineData(false, true, "Budu tam", true, false, CardHold.Typing | CardHold.Sending)]
    [InlineData(false, false, "", true, false, CardHold.Sending)]
    [InlineData(false, false, "", false, true, CardHold.MenuOpen)]
    public void WhatHoldsAnSmsCard(bool mouse, bool replyOpen, string text, bool sending, bool menu, CardHold expected) =>
        Assert.Equal(expected, AutoCloseClock.SmsHold(mouse, replyOpen, text, sending, menu));

    [Fact]
    public void AnAnswerBeingWrittenOrSentIsNeverClosed()
    {
        var c = new AutoCloseClock(T0);
        for (int s = 0; s <= 3600; s += 60)
            Assert.False(c.ShouldClose(T0.AddSeconds(s), 10, AutoCloseClock.SmsHold(false, true, "Budu tam v 6", s > 1800, false)));
        // sent and the box closed: the card has the whole time again, then goes
        Assert.False(c.ShouldClose(T0.AddSeconds(3605), 10, AutoCloseClock.SmsHold(false, false, "", false, false)));
        Assert.True(c.ShouldClose(T0.AddSeconds(3610), 10, AutoCloseClock.SmsHold(false, false, "", false, false)));
    }

    [Fact]
    public void AnEmptyReplyBoxDoesNotKeepTheCardForever()
    {
        var c = new AutoCloseClock(T0);
        Assert.True(c.ShouldClose(T0.AddSeconds(30), 30, AutoCloseClock.SmsHold(false, true, "", false, false)));
    }

    [Fact]
    public void AlertCardsAreHeldOnlyByTheMouseAndTheirMenu()
    {
        Assert.Equal(CardHold.None, AutoCloseClock.AlertHold(false));
        Assert.Equal(CardHold.MouseOver, AutoCloseClock.AlertHold(true));
        Assert.Equal(CardHold.MenuOpen, AutoCloseClock.AlertHold(false, true));
    }

    [Fact]
    public void TheSmsSectionSaysWhatThePopUpsFollow()
    {
        string t = AutoCloseClock.SmsFollowsText(30, false);
        Assert.Contains("Pop-up window settings", t);
        Assert.Contains("after 30 s", t);
        Assert.Contains("never while you write or send a reply", t);
        Assert.Contains("same monitor", t);
        Assert.Contains("without taking the keyboard", t);
        Assert.Contains("stay until dismissed", AutoCloseClock.SmsFollowsText(0, true));
        Assert.Contains("with the keyboard", AutoCloseClock.SmsFollowsText(0, true));
        Assert.Contains("after 5 min", AutoCloseClock.SmsFollowsText(300, true));
    }
}

/// <summary>1.4.1: the menus' and the new window's XAML, checked for what cannot be seen on Linux.</summary>
public class MenuXamlTests
{
    private static readonly XNamespace P = "http://schemas.microsoft.com/winfx/2006/xaml/presentation";
    private static readonly XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";

    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);
    private static XDocument Xaml(string rel) => XDocument.Load(App(rel));

    private static IEnumerable<string> StaticKeys(XElement e) => e.Attributes().Select(a => a.Value)
        .SelectMany(v => Regex.Matches(v, @"\{StaticResource ([A-Za-z0-9_]+)\}").Select(m => m.Groups[1].Value));

    [Theory]
    [InlineData("Views/ConfirmWindow.xaml")]
    [InlineData("Views/ConnectionWindow.xaml")]
    [InlineData("Views/SdCardWindow.xaml")]
    [InlineData("Views/EspWindow.xaml")]
    [InlineData("Views/SensorsWindow.xaml")]
    [InlineData("Views/NoticeWindow.xaml")]
    [InlineData("Views/AlertWindow.xaml")]
    [InlineData("Views/SmsWindow.xaml")]
    [InlineData("Views/MessagesWindow.xaml")]
    [InlineData("Views/ContactsWindow.xaml")]
    [InlineData("Views/TrayMenu.xaml")]
    [InlineData("Views/SettingsWindow.xaml")]
    [InlineData("Views/RemoteWindow.xaml")]
    [InlineData("Views/TopicWindow.xaml")]
    [InlineData("Views/DetailWindow.xaml")]
    public void EveryStaticResourceIsDefined(string file)
    {
        var theme = Xaml("Theme.xaml").Descendants().Select(e => (string?)e.Attribute(X + "Key")).Where(k => k is not null).ToHashSet();
        var doc = Xaml(file);
        var local = doc.Descendants().Select(e => (string?)e.Attribute(X + "Key")).Where(k => k is not null).ToHashSet();
        var used = doc.Descendants().SelectMany(StaticKeys).Distinct().ToList();
        Assert.NotEmpty(used);
        foreach (var k in used) Assert.True(theme.Contains(k) || local.Contains(k), file + " uses a resource nobody defines: " + k);
    }

    [Fact]
    public void TheThemeUsesOnlyWhatItDefinedAbove()
    {
        // a StaticResource is looked up when the dictionary loads: one defined further down is not found (a crash at start)
        var seen = new HashSet<string>();
        foreach (var e in Xaml("Theme.xaml").Root!.Descendants())
        {
            foreach (var k in StaticKeys(e)) Assert.True(seen.Contains(k), "Theme.xaml uses " + k + " before it is defined");
            if ((string?)e.Attribute(X + "Key") is { } key && e.Parent == e.Document!.Root) seen.Add(key);
        }
        Assert.Contains("DarkMenu", seen);
        Assert.Contains("DarkMenuItem", seen);
        Assert.Contains("MenuLine", seen);
        Assert.Contains("TextMenu", seen);
    }

    [Fact]
    public void TheMenusAreTheAppsOwnNotWindowsGreyOnes()
    {
        var root = Xaml("Theme.xaml").Root!;
        // implicit styles, so every ContextMenu and MenuItem in the app is dark
        Assert.Contains(root.Elements(P + "Style"), s => (string?)s.Attribute("TargetType") == "ContextMenu" && s.Attribute(X + "Key") is null);
        Assert.Contains(root.Elements(P + "Style"), s => (string?)s.Attribute("TargetType") == "MenuItem" && s.Attribute(X + "Key") is null);
        // the text boxes' Cut / Copy / Paste / Select all
        var menu = root.Elements(P + "ContextMenu").Single(m => (string?)m.Attribute(X + "Key") == "TextMenu");
        Assert.Equal("False", (string?)menu.Attribute(X + "Shared"));
        Assert.Equal(new[] { "ApplicationCommands.Cut", "ApplicationCommands.Copy", "ApplicationCommands.Paste", "ApplicationCommands.SelectAll" },
            menu.Elements(P + "MenuItem").Select(i => (string?)i.Attribute("Command")));
        foreach (var key in new[] { "Field", "AreaField", "BareField" })
        {
            var style = root.Elements(P + "Style").Single(s => (string?)s.Attribute(X + "Key") == key);
            Assert.Contains(style.Elements(P + "Setter"), s => (string?)s.Attribute("Property") == "ContextMenu" && (string?)s.Attribute("Value") == "{StaticResource TextMenu}");
        }
    }

    [Fact]
    public void BothCardsShareTheClockAndTheMotion()
    {
        foreach (var f in new[] { "Views/AlertWindow.xaml.cs", "Views/SmsWindow.xaml.cs" })
        {
            string src = File.ReadAllText(App(f));
            Assert.Contains("AutoCloseClock", src);
            Assert.Contains("CardMotion.SlideIn", src);
            Assert.Contains("CardMotion.SlideOut", src);
            // (1.5.0) an alert card closes when its plan says: its source's own time, else Settings' (AlertPlanner)
            Assert.Contains(f.Contains("Alert") ? "_closeClock.ShouldClose(now, _closeAfter," : "_app.Settings.AutoCloseSeconds", src);
            Assert.DoesNotContain("Math.Max(after, 30)", src);
        }
    }

    [Fact]
    public void TheMessagesWindowHasTheWayBack()
    {
        var doc = Xaml("Views/MessagesWindow.xaml");
        var box = doc.Descendants(P + "CheckBox").Single(c => (string?)c.Attribute(X + "Name") == "ShowDeletedBox");
        Assert.Equal("OnShowDeleted", (string?)box.Attribute("Click"));
        var list = doc.Descendants(P + "ListBox").Single(c => (string?)c.Attribute(X + "Name") == "List");
        Assert.Equal("OnListMenu", (string?)list.Attribute("ContextMenuOpening"));
        Assert.Equal("OnListKey", (string?)list.Attribute("PreviewKeyDown"));
    }
}
