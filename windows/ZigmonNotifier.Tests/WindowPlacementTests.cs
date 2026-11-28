using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.4.2: the windows remember their size, position, maximised state and monitor.</summary>
public class WindowPlacementTests
{
    // a laptop at 150 % on the left (primary, taskbar at the bottom), a 4K-ish screen at 100 % on the right
    private static readonly MonitorInfo Laptop = new(@"\\.\DISPLAY1", new PixelRect(0, 0, 2880, 1800), new PixelRect(0, 0, 2880, 1728), true, 1.5);
    private static readonly MonitorInfo Big = new(@"\\.\DISPLAY2", new PixelRect(2880, 0, 5440, 1440), new PixelRect(2880, 0, 5440, 1400), false, 1.0);
    private static readonly IReadOnlyList<MonitorInfo> Two = new[] { Laptop, Big };

    private static PixelRect R(int l, int t, int w, int h) => new(l, t, l + w, t + h);

    [Fact]
    public void ANormalWindowIsKeptWithItsMonitor()
    {
        var p = WindowPlacement.Capture(R(3000, 100, 1000, 690), R(3000, 100, 1000, 690), PlaceState.Normal, Two)!;
        Assert.Equal((3000, 100, 1000, 690, false), (p.Left, p.Top, p.Width, p.Height, p.Maximized));
        Assert.Equal(@"\\.\DISPLAY2", p.Monitor);
        Assert.Equal(Big.Work, p.Work);
        Assert.Equal(1.0, p.Scale);
        // most of it on the laptop: the laptop's
        var q = WindowPlacement.Capture(R(2000, 100, 1000, 690), R(2000, 100, 1000, 690), PlaceState.Normal, Two)!;
        Assert.Equal((@"\\.\DISPLAY1", 1.5), (q.Monitor, q.Scale));
    }

    [Fact]
    public void AMinimisedWindowIsNeverSaved()
    {
        Assert.Null(WindowPlacement.Capture(R(-32000, -32000, 160, 28), R(-32000, -32000, 160, 28), PlaceState.Minimized, Two));
        var before = WindowPlacement.Capture(R(100, 100, 900, 600), R(100, 100, 900, 600), PlaceState.Normal, Two);
        Assert.Same(before, WindowPlacement.Capture(R(-32000, -32000, 160, 28), R(-32000, -32000, 160, 28), PlaceState.Minimized, Two, before));
    }

    [Fact]
    public void AMaximisedWindowKeepsItsRestoreBoundsAndItsMonitor()
    {
        // maximised on the big screen, its normal bounds there too
        var p = WindowPlacement.Capture(R(3100, 200, 1000, 690), Big.Work, PlaceState.Maximized, Two)!;
        Assert.True(p.Maximized);
        Assert.Equal((3100, 200, 1000, 690), (p.Left, p.Top, p.Width, p.Height));
        Assert.Equal(@"\\.\DISPLAY2", p.Monitor);
        // Win+Shift+→ took a maximised window to the other monitor: its normal bounds go along with it
        var moved = WindowPlacement.Capture(R(100, 100, 1500, 1035), Big.Work, PlaceState.Maximized, Two)!;
        Assert.Equal(@"\\.\DISPLAY2", moved.Monitor);
        Assert.True(Big.Work.Contains(moved.Left, moved.Top));
        var r = WindowPlacement.Restore(moved, Two, 780, 500)!;
        Assert.True(r.Maximized);
        Assert.Same(Big, r.Monitor);
        Assert.False(r.Moved);
    }

    [Fact]
    public void ItComesBackWhereItWas()
    {
        var p = WindowPlacement.Capture(R(3000, 100, 1000, 690), R(3000, 100, 1000, 690), PlaceState.Normal, Two)!;
        var r = WindowPlacement.Restore(p, Two, 780, 500)!;
        Assert.Equal(R(3000, 100, 1000, 690), r.Bounds);
        Assert.False(r.Maximized);
        Assert.False(r.Moved);
        Assert.Same(Big, r.Monitor);
    }

    [Fact]
    public void TheMonitorIsFoundByNameElseByItsWorkArea()
    {
        var p = WindowPlacement.Capture(R(3000, 100, 1000, 690), R(3000, 100, 1000, 690), PlaceState.Normal, Two)!;
        Assert.Same(Big, WindowPlacement.Match(p, Two));
        // Windows numbered the displays again after a docking: the same screen under another name
        var renamed = new[] { Laptop with { Device = @"\\.\DISPLAY5" }, Big with { Device = @"\\.\DISPLAY7" } };
        Assert.Equal(@"\\.\DISPLAY7", WindowPlacement.Match(p, renamed)!.Device);
        Assert.Equal(R(3000, 100, 1000, 690), WindowPlacement.Restore(p, renamed, 780, 500)!.Bounds);
        // neither the name nor the work area: gone
        Assert.Null(WindowPlacement.Match(p, new[] { Laptop }));
    }

    [Fact]
    public void AMonitorThatMovedTakesTheWindowAlong()
    {
        var p = WindowPlacement.Capture(R(3000, 100, 1000, 690), R(3000, 100, 1000, 690), PlaceState.Normal, Two)!;
        // the big screen is now arranged on the left of the laptop
        var big = Big with { Bounds = new PixelRect(-2560, 0, 0, 1440), Work = new PixelRect(-2560, 0, 0, 1400) };
        var r = WindowPlacement.Restore(p, new[] { Laptop, big }, 780, 500)!;
        Assert.Equal(R(-2560 + 120, 100, 1000, 690), r.Bounds);
        Assert.False(r.Moved);
    }

    [Fact]
    public void AScaleChangedOnTheSameMonitorKeepsTheSizeInWpfUnits()
    {
        // kept on the big screen at 100 %; it is at 150 % now: 1000 × 690 px are 1500 × 1035
        var p = WindowPlacement.Capture(R(3000, 100, 1000, 690), R(3000, 100, 1000, 690), PlaceState.Normal, Two)!;
        var bigger = Big with { Scale = 1.5 };
        var r = WindowPlacement.Restore(p, new[] { Laptop, bigger }, 780, 500)!;
        Assert.Equal(R(2880 + 180, 150, 1500, 1035), r.Bounds);
    }

    [Fact]
    public void AMonitorThatIsGoneSendsItToThePrimaryOneClampedInside()
    {
        // kept on the big screen (100 %) far right; only the laptop (150 %) is left
        var p = WindowPlacement.Capture(R(4400, 900, 1000, 500), R(4400, 900, 1000, 500), PlaceState.Normal, Two)!;
        var r = WindowPlacement.Restore(p, new[] { Laptop }, 780, 400)!;
        Assert.True(r.Moved);
        Assert.Same(Laptop, r.Monitor);
        // 1000 × 500 WPF units at 100 % are 1500 × 750 px at 150 %
        Assert.Equal((1500, 750), (r.Bounds.Width, r.Bounds.Height));
        Assert.True(r.Bounds.Left >= Laptop.Work.Left && r.Bounds.Right <= Laptop.Work.Right);
        Assert.True(r.Bounds.Top >= Laptop.Work.Top && r.Bounds.Bottom <= Laptop.Work.Bottom);
    }

    [Fact]
    public void OrToTheMonitorUnderTheCursor()
    {
        var p = new WindowPlace { Left = 9000, Top = 50, Width = 900, Height = 600, Monitor = @"\\.\DISPLAY9", WorkLeft = 8000, WorkRight = 10000, WorkBottom = 1000, Scale = 1 };
        var r = WindowPlacement.Restore(p, Two, 500, 400, cursorX: 3500, cursorY: 700)!;
        Assert.Same(Big, r.Monitor);
        Assert.Equal((900, 600), (r.Bounds.Width, r.Bounds.Height));
        Assert.True(Big.Work.Contains(r.Bounds.Left, r.Bounds.Top) && r.Bounds.Right <= Big.Work.Right && r.Bounds.Bottom <= Big.Work.Bottom);
        var primary = WindowPlacement.Restore(p, Two, 500, 400)!;
        Assert.Same(Laptop, primary.Monitor);
    }

    [Theory]
    [InlineData(-950, 100)]    // mostly off the left edge of everything
    [InlineData(5300, 100)]    // mostly off the right
    [InlineData(500, 1700)]    // its title bar below the taskbar
    [InlineData(500, -660)]    // its title bar above the screen
    public void AMostlyOffScreenPlaceIsBroughtBack(int left, int top)
    {
        var p = WindowPlacement.Capture(R(100, 100, 1000, 690), R(100, 100, 1000, 690), PlaceState.Normal, Two)!;
        p.Left = left;
        p.Top = top;
        p.Scale = 1.0;
        var monitors = new[] { Laptop with { Scale = 1.0 }, Big };
        var r = WindowPlacement.Restore(p, monitors, 780, 500)!;
        Assert.True(r.Moved);
        Assert.True(WindowPlacement.OnScreen(r.Bounds, monitors));
        var work = r.Monitor.Work;
        Assert.True(r.Bounds.Left >= work.Left && r.Bounds.Right <= work.Right && r.Bounds.Top >= work.Top && r.Bounds.Bottom <= work.Bottom);
        Assert.Equal((1000, 690), (r.Bounds.Width, r.Bounds.Height));
    }

    [Fact]
    public void ALittleOffTheEdgeIsLeftWhereItIs()
    {
        var p = WindowPlacement.Capture(R(-200, 100, 1000, 690), R(-200, 100, 1000, 690), PlaceState.Normal, Two)!;
        var r = WindowPlacement.Restore(p, Two, 780, 500)!;
        Assert.False(r.Moved);
        Assert.Equal(-200, r.Bounds.Left);
    }

    [Fact]
    public void TooBigForItsMonitorItFits()
    {
        var p = new WindowPlace { Left = 0, Top = 0, Width = 2560, Height = 1400, Monitor = @"\\.\DISPLAY3", Scale = 1 };
        var small = new MonitorInfo(@"\\.\DISPLAY1", new PixelRect(0, 0, 1366, 768), new PixelRect(0, 0, 1366, 728), true, 1.0);
        var r = WindowPlacement.Restore(p, new[] { small }, 780, 500)!;
        Assert.Equal(small.Work, r.Bounds);
    }

    [Fact]
    public void NeverSmallerThanItsMinimum()
    {
        var p = WindowPlacement.Capture(R(3000, 100, 300, 200), R(3000, 100, 300, 200), PlaceState.Normal, Two)!;
        var r = WindowPlacement.Restore(p, Two, 780, 500)!;
        Assert.Equal((780, 500), (r.Bounds.Width, r.Bounds.Height));
        // on the laptop at 150 %: 780 × 500 WPF units are 1170 × 750 px
        var q = WindowPlacement.Capture(R(100, 100, 300, 200), R(100, 100, 300, 200), PlaceState.Normal, Two)!;
        var s = WindowPlacement.Restore(q, Two, 780, 500)!;
        Assert.Equal((1170, 750), (s.Bounds.Width, s.Bounds.Height));
    }

    [Fact]
    public void AWindowThatSizesItselfKeepsItsSize()
    {
        var p = WindowPlacement.Capture(R(3000, 100, 560, 640), R(3000, 100, 560, 640), PlaceState.Normal, Two)!;
        var r = WindowPlacement.Restore(p, Two, 0, 0, positionOnly: true, currentWidth: 560, currentHeight: 702)!;
        Assert.Equal(R(3000, 100, 560, 702), r.Bounds);
    }

    [Fact]
    public void NothingKeptOrNoMonitorsLeavesItToTheXaml()
    {
        Assert.Null(WindowPlacement.Restore(null, Two, 780, 500));
        Assert.Null(WindowPlacement.Restore(new WindowPlace { Width = 900, Height = 600 }, Array.Empty<MonitorInfo>(), 780, 500));
        Assert.Null(WindowPlacement.Restore(new WindowPlace { Width = 0, Height = 600 }, Two, 780, 500));
    }

    [Fact]
    public void TheSettingsKeepThePlaces()
    {
        string dir = Path.Combine(Path.GetTempPath(), "zigmon-place-" + Guid.NewGuid().ToString("N"));
        try
        {
            var store = new SettingsStore(Path.Combine(dir, "settings.json"));
            var s = new NotifierSettings();
            s.Windows[WindowPlacement.Messages] = WindowPlacement.Capture(R(3000, 100, 1000, 690), Big.Work, PlaceState.Maximized, Two)!;
            s.Windows[WindowPlacement.Contacts] = WindowPlacement.Capture(R(100, 50, 1650, 1080), R(100, 50, 1650, 1080), PlaceState.Normal, Two)!;
            s.ContactsView = "list";
            store.Save(s);
            string json = File.ReadAllText(store.Path);
            Assert.Contains("\"windows\"", json);
            Assert.Contains("\"messages\"", json);
            Assert.DoesNotContain("\"bounds\"", json);                       // what is worked out is not written
            var back = store.Load(DateTimeOffset.UtcNow);
            var m = back.Windows[WindowPlacement.Messages];
            Assert.Equal((3000, 100, 1000, 690, true, @"\\.\DISPLAY2", 1.0), (m.Left, m.Top, m.Width, m.Height, m.Maximized, m.Monitor, m.Scale));
            Assert.Equal(Big.Work, m.Work);
            var c = back.Windows[WindowPlacement.Contacts];
            Assert.Equal((1650, 1080, 1.5), (c.Width, c.Height, c.Scale));
            Assert.Equal("list", back.ContactsView);
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch (IOException) { }
        }
    }

    [Fact]
    public void WhatCameFromDiskIsPutInOrder()
    {
        var s = new NotifierSettings
        {
            ContactsView = "tiles",
            Windows = new Dictionary<string, WindowPlace>
            {
                ["messages"] = new() { Left = 10, Top = 10, Width = 900, Height = 600, Scale = 99, Monitor = "\\\\.\\DISPLAY1\u0007" },
                ["../evil"] = new() { Width = 900, Height = 600 },
                ["huge"] = new() { Width = 900_000, Height = 600 },
                ["nowhere"] = new() { Left = 5_000_000, Width = 900, Height = 600 },
                ["empty"] = null!,
            },
        };
        s.Sanitize(DateTimeOffset.UtcNow);
        Assert.Equal(new[] { "messages" }, s.Windows.Keys);
        Assert.Equal(1, s.Windows["messages"].Scale);
        Assert.Null(s.Windows["messages"].Monitor);
        Assert.Equal("cards", s.ContactsView);
    }
}
