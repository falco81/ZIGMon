// (1.13.0) Serial ports plugged in and pulled out while Flash an ESP / Set up over USB is open, against a fake list of
// ports: the list follows by itself, a port that just appeared is chosen when it is the only ESP-looking one, a chosen
// port stays chosen, one pulled out mid-operation is told apart, and an ESP's own USB re-enumerating after a reset is
// waited for (same vendor and product, a new name) and taken again - or given up after 10 s.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Tests;

public class PortHotplugTests
{
    private static readonly SerialPortInfo Cp = new("COM5", "Silicon Labs CP210x", 0x10C4, 0xEA60);
    private static readonly SerialPortInfo Jtag = new("COM7", "USB JTAG/serial debug unit", 0x303A, 0x1001);
    private static readonly SerialPortInfo JtagBack = new("COM9", "USB JTAG/serial debug unit", 0x303A, 0x1001);
    private static readonly SerialPortInfo Bt = new("COM3", "Standard Serial over Bluetooth link", 0, 0);

    [Fact]
    public void TheListFollowsPluggingAndPulling()
    {
        var now = new List<SerialPortInfo> { Bt };
        using var w = new PortWatcher(() => now.ToList());
        var seen = new List<PortChange>();
        w.Changed += seen.Add;
        Assert.Null(w.Poke());                    // nothing changed: nothing said
        now.Add(Cp);
        var c = w.Poke();
        Assert.NotNull(c);
        Assert.Equal(new[] { "COM5" }, c!.Added.Select(p => p.Name));
        Assert.Empty(c.Removed);
        Assert.Equal("COM5", c.Now[0].Name);      // an ESP-looking port first
        now.Remove(Cp);
        c = w.Poke();
        Assert.Equal(new[] { "COM5" }, c!.Removed.Select(p => p.Name));
        Assert.Equal(2, seen.Count);
        Assert.Equal(new[] { "COM3" }, w.Current.Select(p => p.Name));
    }

    [Fact]
    public void ThePollFallbackNoticesWithoutAPoke()
    {
        var now = new List<SerialPortInfo>();
        using var w = new PortWatcher(() => now.ToList());
        using var got = new ManualResetEventSlim();
        w.Changed += _ => got.Set();
        w.Start(50);
        now.Add(Jtag);
        Assert.True(got.Wait(3000), "the poll saw the new port");
    }

    [Fact]
    public void TheOnlyNewEspIsChosenAndAChosenOneStays()
    {
        var c = PortChange.Between(new[] { Bt }, new[] { Bt, Cp });
        Assert.Equal("COM5", PortPick.After(c, null)?.Name);
        // a chosen port that is still there stays chosen, a new ESP or not
        c = PortChange.Between(new[] { Bt, Cp }, new[] { Bt, Cp, Jtag });
        Assert.Equal("COM5", PortPick.After(c, Cp)?.Name);
        // two new ESP-looking ports and nothing chosen: none picked for you
        c = PortChange.Between(new[] { Bt }, new[] { Bt, Cp, Jtag });
        Assert.Null(PortPick.After(c, null));
        // the chosen one pulled out: the only ESP left is taken
        c = PortChange.Between(new[] { Cp, Jtag }, new[] { Jtag });
        Assert.Equal("COM7", PortPick.After(c, Cp)?.Name);
        // only a Bluetooth port: never picked
        c = PortChange.Between(Array.Empty<SerialPortInfo>(), new[] { Bt });
        Assert.Null(PortPick.After(c, null));
    }

    [Fact]
    public void AnUnplugIsToldFromAnError()
    {
        Assert.True(PortPick.IsUnplugged("COM5", new[] { Bt, Jtag }));
        Assert.False(PortPick.IsUnplugged("com5", new[] { Cp }));
    }

    [Fact]
    public void ItsOwnUsbComingBackUnderANewNameIsTakenAgain()
    {
        // after the reset: gone for a moment, then back as COM9 (the same vendor and product)
        int looks = 0;
        var before = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "COM3", "COM7" };
        IReadOnlyList<SerialPortInfo> List() => ++looks < 4 ? new[] { Bt } : new[] { Bt, JtagBack };
        int slept = 0;
        var back = PortPick.WaitForReturn(List, Jtag, before, 10000, CancellationToken.None, ms => slept += ms);
        Assert.Equal("COM9", back?.Name);
        Assert.True(slept < 10000);
        // a bridge comes back under its own name
        looks = 0;
        back = PortPick.WaitForReturn(() => ++looks < 3 ? Array.Empty<SerialPortInfo>() : new[] { Cp }, Cp, null, 10000, CancellationToken.None, _ => { });
        Assert.Equal("COM5", back?.Name);
    }

    [Fact]
    public void ItGivesUpAfterTenSecondsAndAnotherDeviceIsNotTaken()
    {
        int slept = 0;
        // another ESP's port (a different product) appears: not this one
        var other = new SerialPortInfo("COM11", "USB JTAG/serial debug unit", 0x303A, 0x4001);
        var back = PortPick.WaitForReturn(() => new[] { Bt, other }, Jtag, new HashSet<string> { "COM3" }, 10000, CancellationToken.None, ms => slept += ms);
        Assert.Null(back);
        Assert.InRange(slept, 10000, 10400);
        using var cts = new CancellationTokenSource();
        cts.Cancel();
        Assert.Throws<OperationCanceledException>(() => PortPick.WaitForReturn(() => new[] { Bt }, Jtag, null, 10000, cts.Token, _ => { }));
    }

    [Fact]
    public void TheWindowWatchesThePortsAndSaysAnUnplug()
    {
        string cs = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "EspWindow.xaml.cs"));
        Assert.Contains("new PortWatcher(WinSerialPort.List)", cs);
        Assert.Contains("0x0219", cs);                 // WM_DEVICECHANGE pokes the list
        Assert.Contains("UnpluggedStep", cs);
        Assert.Contains("Plug in your ESP", cs);
        Assert.Contains("just plugged in", cs);
        Assert.Contains("PortPick.WaitForReturn", cs);   // the console after a reset waits for its USB to come back
    }
}
