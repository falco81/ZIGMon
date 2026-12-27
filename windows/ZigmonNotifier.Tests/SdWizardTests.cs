// (1.13.0) The Raspberry Pi SD card window as a wizard: the card list (CardTracker) with the reader or the card plugged in
// and pulled out while it is open, a card already in never chosen, the PC's own disks never listed; the confirmation, the
// steps, the host name; and the window's structure (a card list, a labelled confirmation, words that wrap). Made-up disks.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using ZigmonNotifier.Core.SdCard;
using Xunit;

namespace ZigmonNotifier.Tests;

public class SdWizardTests
{
    static readonly VolumeInfo Vol = new("E:", "bootfs", false, false, false, false, false, true);
    static DiskInfo Card(int n = 3, long size = 31_914_983_424, string serial = "000000264001", BusType bus = BusType.Usb, bool removable = true,
                         string model = "Generic STORAGE DEVICE", DateTime? arrived = null) =>
        new(n, bus, removable, size, model, serial, @"USBSTOR\DISK&VEN_GENERIC\" + serial + "&0", false, false, size > 0 ? new[] { Vol } : Array.Empty<VolumeInfo>(),
            arrived ?? DateTime.UtcNow.AddSeconds(-5));
    static DiskInfo Pc(int n, BusType bus = BusType.Nvme) => new(n, bus, false, 512_000_000_000, "Samsung SSD 980", "S1", @"SCSI\DISK&VEN_NVME\1", false, false,
        new[] { new VolumeInfo("C:", "Windows", true, true, true, false, false, false) }, DateTime.UtcNow.AddDays(-3));

    [Fact]
    public void ACardPutInNowIsReady()
    {
        var t = new CardTracker(new[] { Pc(0) });
        var rows = t.Rows(new[] { Pc(0), Card() });
        var r = Assert.Single(rows);
        Assert.Equal(CardState.Ready, r.State);
        Assert.True(r.CanChoose);
    }

    [Fact]
    public void ThePcsOwnDisksAreNeverListed()
    {
        var t = new CardTracker(new[] { Pc(0), Pc(1, BusType.Sata) });
        var rows = t.Rows(new[] { Pc(0), Pc(1, BusType.Sata), Pc(2, BusType.Usb) with { Removable = false } });
        Assert.Empty(rows);
        Assert.False(CardTracker.Listed(Card(n: 0)));   // disk 0 never, even a card-like one
    }

    [Fact]
    public void ACardAlreadyInIsListedGreyedAndCanNeverBeChosen()
    {
        var t = new CardTracker(new[] { Pc(0), Card() });
        var rows = t.Rows(new[] { Pc(0), Card() });
        var r = Assert.Single(rows);
        Assert.Equal(CardState.AlreadyIn, r.State);
        Assert.False(r.CanChoose);
        Assert.Contains("take the card out", r.Words);
        Assert.DoesNotContain(3, t.NewDisks(new[] { Pc(0), Card() }));
        Assert.Null(CardTracker.StillChosen(Card(), rows));
    }

    [Fact]
    public void ACardTakenOutAndPutBackInCountsAsPutInNow()
    {
        var t = new CardTracker(new[] { Pc(0), Card() });
        Assert.Equal(CardState.AlreadyIn, t.Rows(new[] { Pc(0), Card() })[0].State);
        // the card out: the reader stays, with no card (size 0)
        var gone = t.Rows(new[] { Pc(0), Card(size: 0) });
        Assert.Equal(CardState.NoCard, Assert.Single(gone).State);
        // back in
        var back = t.Rows(new[] { Pc(0), Card() });
        Assert.Equal(CardState.Ready, Assert.Single(back).State);
    }

    [Fact]
    public void TheWholeReaderPulledOutAndPluggedBackIn()
    {
        var t = new CardTracker(new[] { Pc(0), Card() });
        Assert.Empty(t.Rows(new[] { Pc(0) }));
        Assert.Equal(CardState.Ready, Assert.Single(t.Rows(new[] { Pc(0), Card() })).State);
    }

    [Fact]
    public void AnEmptyReaderAtTheStartThenACardIsReady()
    {
        var t = new CardTracker(new[] { Pc(0), Card(size: 0) });
        Assert.Equal(CardState.NoCard, Assert.Single(t.Rows(new[] { Pc(0), Card(size: 0) })).State);
        Assert.Equal(CardState.Ready, Assert.Single(t.Rows(new[] { Pc(0), Card() })).State);
    }

    [Fact]
    public void TheChosenCardTakenOutIsNoLongerChosen()
    {
        var t = new CardTracker(new[] { Pc(0) });
        var rows = t.Rows(new[] { Pc(0), Card() });
        var chosen = CardTracker.StillChosen(Card(), rows);
        Assert.NotNull(chosen);
        Assert.Null(CardTracker.StillChosen(chosen, t.Rows(new[] { Pc(0) })));
        // another card in its place (another serial) is not the chosen one
        Assert.Null(CardTracker.StillChosen(chosen, t.Rows(new[] { Pc(0), Card(serial: "000000999999") })));
    }

    [Fact]
    public void ARefusedCardSaysWhyInWords()
    {
        var t = new CardTracker(new[] { Pc(0) });
        var stick = Card(model: "SanDisk Cruzer Blade");
        var r = Assert.Single(t.Rows(new[] { Pc(0), stick }));
        Assert.Equal(CardState.Refused, r.State);
        Assert.Contains(Refusal.NotACardReader, r.Why);
        Assert.StartsWith("Not offered: ", r.Words);
        var big = Assert.Single(new CardTracker(new[] { Pc(0) }).Rows(new[] { Pc(0), Card(size: 1_000_000_000_000) }));
        Assert.Contains(Refusal.TooLarge, big.Why);
        // Windows cannot say when it arrived: refused (rule 1), never offered
        var unknown = Assert.Single(new CardTracker(new[] { Pc(0) }).Rows(new[] { Pc(0), Card() with { ArrivedUtc = null } }));
        Assert.Equal(CardState.Refused, unknown.State);
    }

    [Fact]
    public void TheFirstLookFailingMakesNothingNew()
    {
        var t = new CardTracker(null);
        Assert.True(t.FirstLookFailed);
        var rows = t.Rows(new[] { Pc(0), Card() });
        Assert.DoesNotContain(rows, r => r.CanChoose);
        Assert.Empty(t.NewDisks(new[] { Pc(0), Card() }));
    }

    [Fact]
    public void ReadyCardsComeFirst()
    {
        var t = new CardTracker(new[] { Pc(0), Card(n: 2, serial: "A1") });
        var rows = t.Rows(new[] { Pc(0), Card(n: 2, serial: "A1"), Card(n: 5, serial: "B2") });
        Assert.Equal(CardState.Ready, rows[0].State);
        Assert.Equal(5, rows[0].Disk.Number);
    }

    [Fact]
    public void TheConfirmationIsLabelledAndParsed()
    {
        Assert.Equal("Type 31.9 GB or ERASE to confirm", SdWizard.ConfirmLabel(31_914_983_424));
        var c = Card();
        Assert.False(SdWizard.CanGo(SdSource.Zigmon, true, c, "", false));
        Assert.True(SdWizard.CanGo(SdSource.Zigmon, true, c, "31.9 GB", false));
        Assert.True(SdWizard.CanGo(SdSource.Zigmon, true, c, "31,9 gb", false));
        Assert.True(SdWizard.CanGo(SdSource.File, true, c, "ERASE", false));
        Assert.False(SdWizard.CanGo(SdSource.File, true, c, "erase", false));
        Assert.False(SdWizard.CanGo(SdSource.Zigmon, false, c, "ERASE", false));
        Assert.False(SdWizard.CanGo(SdSource.Zigmon, true, null, "ERASE", false));
        Assert.False(SdWizard.CanGo(SdSource.Zigmon, true, c, "ERASE", true));
        Assert.True(SdWizard.CanGo(SdSource.Backup, false, c, "", false));   // a backup writes nothing to the card
    }

    [Fact]
    public void StepsOpenInOrder()
    {
        Assert.True(SdWizard.StepOpen(0, SdSource.Zigmon, false, false));
        Assert.False(SdWizard.StepOpen(1, SdSource.Zigmon, false, false));
        Assert.True(SdWizard.StepOpen(1, SdSource.Zigmon, true, false));
        Assert.True(SdWizard.StepOpen(1, SdSource.Backup, false, false));
        Assert.False(SdWizard.StepOpen(2, SdSource.Backup, false, true));
        Assert.False(SdWizard.StepOpen(3, SdSource.File, true, false));
        Assert.True(SdWizard.StepOpen(3, SdSource.File, true, true));
    }

    [Fact]
    public void TheHostNameIsLowerCasedAsTyped()
    {
        Assert.Equal("zigmon-gw-kitchen", SdWizard.HostTyped("Zigmon-GW Kitchen"));
        Assert.Equal("my-pi-", SdWizard.HostTyped("My Pi "));   // typing: the trailing - stays while typing
        Assert.True(SdWizard.HostOk("zigmon-gw-1"));
        Assert.False(SdWizard.HostOk("-bad"));
        Assert.True(SdWizard.HostOk(""));
    }

    [Fact]
    public void PasswordStrengthAndNetworksAndPace()
    {
        Assert.Equal(0, SdWizard.Strength("").Score);
        Assert.Equal("weak", SdWizard.Strength("abc").Words);
        Assert.Equal("strong", SdWizard.Strength("Correct-Horse-42!").Words);
        var nets = SdWizard.NetshNetworks("Interface name : Wi-Fi\nThere are 2 networks currently visible.\n\nSSID 1 : HomeNet\n    Network type : Infrastructure\nSSID 2 : Guest Net\nSSID 3 : HomeNet\n");
        Assert.Equal(new[] { "HomeNet", "Guest Net" }, nets);
        Assert.Empty(SdWizard.NetshNetworks("The Wireless AutoConfig Service (wlansvc) is not running."));
        Assert.Contains("MB/s", SdWizard.Pace(50_000_000, 100_000_000, 5));
        Assert.Contains("left", SdWizard.Pace(50_000_000, 100_000_000, 5));
    }

    [Fact]
    public void TheWindowIsAWizardWithACardListAndALabelledConfirmation()
    {
        string root = Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views");
        string xaml = File.ReadAllText(Path.Combine(root, "SdCardWindow.xaml"));
        string cs = File.ReadAllText(Path.Combine(root, "SdCardWindow.xaml.cs"));
        Assert.Contains("ResizeMode=\"CanResize\"", xaml);
        Assert.Contains("MinWidth=", xaml);
        Assert.Contains("x:Name=\"Steps\"", xaml);
        Assert.DoesNotContain("SizeToContent", xaml);
        Assert.Contains("CardList", cs);
        Assert.Contains("SdWizard.ConfirmLabel", cs);                // the box is labelled with what to type
        Assert.Contains("Waiting for a microSD card", cs);
        Assert.Contains("WM_DEVICECHANGE", cs);                      // plugged in or pulled out: followed at once
        Assert.Contains("RegisterDeviceNotification", cs);
        Assert.Contains("CardTracker", cs);
        Assert.Contains("--sd-helper", cs);                          // the write is still the elevated helper's
        Assert.DoesNotContain("TextTrimming=\"CharacterEllipsis\" MaxWidth=\"380\"", xaml);
        // every TextBlock in the XAML with a long text wraps
        foreach (System.Text.RegularExpressions.Match m in System.Text.RegularExpressions.Regex.Matches(xaml, "<TextBlock[^>]*Text=\"([^\"]{40,})\"[^>]*>"))
            Assert.Contains("TextWrapping=\"Wrap\"", m.Value);
    }
}
