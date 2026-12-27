// (Pi) The SD card writer's guard (CLAUDE.md "Disk writer"): every refusal on a fake disk descriptor, the confirmation,
// the same disk right before writing - and zigmon-gw.txt's checks and rendering.
using System.Collections.Generic;
using System.Linq;
using ZigmonNotifier.Core.SdCard;

namespace ZigmonNotifier.Tests;

public class SdCardGuardTests {
  static readonly VolumeInfo Boot = new("E:", "bootfs", false, false, false, false, false, true);
  static DiskInfo Card(int n = 3, BusType bus = BusType.Usb, bool removable = true, long size = 31_914_983_424,
                       IReadOnlyList<VolumeInfo>? vols = null, bool dynamic = false, bool pool = false, string serial = "000000264001")
    => new(n, bus, removable, size, "Generic STORAGE DEVICE", serial, @"USBSTOR\DISK&VEN_GENERIC\000000264001&0", dynamic, pool, vols ?? new[] { Boot },
           System.DateTime.UtcNow.AddMinutes(-1));
  static readonly int[] New = { 3 };

  [Fact] public void ACardInAUsbReaderIsAllowed() => Assert.Empty(DiskGuard.Check(Card(), New));
  [Fact] public void SdAndMmcBusesToo() {
    Assert.Empty(DiskGuard.Check(Card(bus: BusType.Sd), New));
    Assert.Empty(DiskGuard.Check(Card(bus: BusType.Mmc), New));
  }
  [Fact] public void ADiskThatWasThereBeforeIsRefused() => Assert.Contains(Refusal.NotNew, DiskGuard.Check(Card(), new[] { 4 }));
  [Fact] public void NoNewDisksAtAllRefusesEverything() => Assert.Contains(Refusal.NotNew, DiskGuard.Check(Card(), new int[0]));
  [Theory]
  [InlineData(BusType.Sata)] [InlineData(BusType.Nvme)] [InlineData(BusType.Scsi)] [InlineData(BusType.Sas)] [InlineData(BusType.Raid)]
  [InlineData(BusType.Virtual)] [InlineData(BusType.FileBackedVirtual)] [InlineData(BusType.Spaces)] [InlineData(BusType.Iscsi)]
  [InlineData(BusType.Ata)] [InlineData(BusType.Unknown)]
  public void PcBusesAreRefused(BusType b) => Assert.Contains(Refusal.WrongBus, DiskGuard.Check(Card(bus: b), New));
  [Fact] public void FixedMediaIsRefused() => Assert.Contains(Refusal.NotRemovable, DiskGuard.Check(Card(removable: false), New));
  [Fact] public void SizesOutsideOneTo512GbAreRefused() {
    Assert.Contains(Refusal.TooSmall, DiskGuard.Check(Card(size: 512L * 1024 * 1024), New));
    Assert.Contains(Refusal.TooLarge, DiskGuard.Check(Card(size: 1_000_204_886_016), New));
    Assert.Empty(DiskGuard.Check(Card(size: DiskGuard.MaxBytes), New));
  }
  [Fact] public void DiskZeroIsRefused() => Assert.Contains(Refusal.DiskZero, DiskGuard.Check(Card(n: 0), new[] { 0 }));
  [Fact] public void SystemBootPagefileHibernationBitLockerVolumesAreRefused() {
    Assert.Contains(Refusal.SystemVolume, DiskGuard.Check(Card(vols: new[] { Boot with { IsSystem = true } }), New));
    Assert.Contains(Refusal.BootVolume, DiskGuard.Check(Card(vols: new[] { Boot with { IsBoot = true } }), New));
    Assert.Contains(Refusal.Pagefile, DiskGuard.Check(Card(vols: new[] { Boot with { HasPagefile = true } }), New));
    Assert.Contains(Refusal.Hibernation, DiskGuard.Check(Card(vols: new[] { Boot with { HasHibernation = true } }), New));
    Assert.Contains(Refusal.BitLocker, DiskGuard.Check(Card(vols: new[] { Boot with { BitLocker = true } }), New));
    Assert.Contains(Refusal.VolumeInUse, DiskGuard.Check(Card(vols: new[] { Boot with { CanLock = false } }), New));
  }
  [Fact] public void DynamicAndStorageSpacesDisksAreRefused() {
    Assert.Contains(Refusal.Dynamic, DiskGuard.Check(Card(dynamic: true), New));
    Assert.Contains(Refusal.StoragePool, DiskGuard.Check(Card(pool: true), New));
  }
  [Fact] public void ASwappedCardIsRefusedRightBeforeWriting() {
    var chosen = Card();
    Assert.Null(DiskGuard.ForWrite(chosen, Card(), New, "ERASE"));
    Assert.Contains(Refusal.Changed, DiskGuard.ForWrite(chosen, Card(serial: "OTHER"), New, "ERASE")!);
    Assert.Contains(Refusal.Changed, DiskGuard.ForWrite(chosen, Card(size: 15_931_539_456), New, "ERASE")!);
    Assert.Contains(Refusal.Changed, DiskGuard.ForWrite(chosen, Card(n: 4), new[] { 4 }, "ERASE")!);
  }
  [Fact] public void TheSizeOrEraseMustBeTyped() {
    var c = Card();
    Assert.Equal("31.9 GB", DiskGuard.SizeText(c.SizeBytes));
    Assert.True(DiskGuard.Confirmed("31.9 GB", c.SizeBytes));
    Assert.True(DiskGuard.Confirmed("31,9 gb", c.SizeBytes));
    Assert.True(DiskGuard.Confirmed(" ERASE ", c.SizeBytes));
    Assert.False(DiskGuard.Confirmed("erase", c.SizeBytes));
    Assert.False(DiskGuard.Confirmed("32 GB", c.SizeBytes));
    Assert.Contains(Refusal.NotConfirmed, DiskGuard.ForWrite(c, c, New, "")!);
  }
  [Fact] public void EveryRefusalHasWords() {
    foreach (Refusal r in System.Enum.GetValues(typeof(Refusal))) Assert.NotEqual(r.ToString(), DiskGuard.Words(r));
  }

  // (1.12.0) rule (1) as Windows tells it: whatever a request says is new, a card Windows saw arrive hours ago (or
  // cannot say when) is refused
  [Fact] public void ACardThatArrivedLongAgoIsRefused() =>
    Assert.Contains(Refusal.NotNew, DiskGuard.Check(Card() with { ArrivedUtc = System.DateTime.UtcNow.AddHours(-3) }, New));
  [Fact] public void AnUnknownArrivalIsRefused() =>
    Assert.Contains(Refusal.NotNew, DiskGuard.Check(Card() with { ArrivedUtc = null }, New));
  [Fact] public void AnArrivalInTheFutureIsRefused() =>
    Assert.Contains(Refusal.NotNew, DiskGuard.Check(Card() with { ArrivedUtc = System.DateTime.UtcNow.AddHours(2) }, New));
  [Fact] public void AFailedFirstLookOffersNoDisk() {
    Assert.Empty(DiskGuard.NewSince(null, new[] { Card(), Card(n: 4) }));
    Assert.Equal(new[] { 4 }, DiskGuard.NewSince(new[] { 0, 1, 3 }, new[] { Card(), Card(n: 4) }));
  }
  [Fact] public void TheCardIsOfferedWithItsBus() {
    Assert.Contains("USB card reader", DiskGuard.Describe(Card()));
    Assert.Contains("SD card slot", DiskGuard.Describe(Card(bus: BusType.Sd)));
  }

  [Fact] public void GwTxtNeedsOnlyTheWifi() {
    var v = new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["wifi_password"] = "a long secret" };
    Assert.Empty(GwTxt.Check(v));
    var t = GwTxt.Render(v);
    Assert.Contains("wifi_ssid = Home\r\n", t);
    Assert.Contains("wifi_password = a long secret\r\n", t);
    Assert.DoesNotContain("hostname", t);
  }
  // (1.12.0) a value the Pi would change (spaces at its ends, quotes around it) goes in quotes; test/review593_pizero_fixes2.py
  // feeds exactly these lines to the Pi's parser and gets the values back
  [Fact] public void GwTxtQuotesWhatThePiWouldStrip() {
    Assert.Equal("\" lead space pw\"", GwTxt.Quote(" lead space pw"));
    Assert.Equal("\"trail space pw \"", GwTxt.Quote("trail space pw "));
    Assert.Equal("\"'secret12'\"", GwTxt.Quote("'secret12'"));
    Assert.Equal("\"\"dq secret\"\"", GwTxt.Quote("\"dq secret\""));
    Assert.Equal("plain # hash", GwTxt.Quote("plain # hash"));
    var t = GwTxt.Render(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["wifi_password"] = "'secret12'" });
    Assert.Contains("wifi_password = \"'secret12'\"\r\n", t);
  }
  [Fact] public void GwTxtRefusesBadValues() {
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_password"] = "x" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "a\nb" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["wifi_password"] = "short" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["hostname"] = "Bad Name" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["wifi_country"] = "CZE" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["ssh"] = "yes" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["static_ip"] = "192.168.1.50/24" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["rm"] = "-rf" }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = new string('x', 33) }));
  }
  // (1.12.0) the Pi's limits exactly: what the form passes, the Pi applies (an empty password = an open network)
  [Fact] public void GwTxtLimitsAreThePisLimits() {
    Assert.Empty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Cafe", ["wifi_password"] = "" }));
    Assert.Empty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["wifi_password"] = new string('a', 64) }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["wifi_password"] = new string('z', 64) }));
    Assert.Empty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["hostname"] = new string('h', 32) }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["hostname"] = new string('h', 33) }));
    Assert.Empty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["admin_password"] = new string('p', 64) }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["admin_password"] = new string('p', 65) }));
    Assert.NotEmpty(GwTxt.Check(new Dictionary<string, string> { ["wifi_ssid"] = "Home", ["name"] = new string('n', 41) }));
  }
  [Fact] public void GwTxtKeysAreTheOnesThePiReads() {
    var dir = System.IO.Path.GetDirectoryName(typeof(SdCardGuardTests).Assembly.Location)!;
    string? root = dir;
    while (root != null && !System.IO.File.Exists(System.IO.Path.Combine(root, "esp32", "linux", "pi", "zigmon-gw-firstboot.py"))) root = System.IO.Path.GetDirectoryName(root);
    Assert.NotNull(root);
    var py = System.IO.File.ReadAllText(System.IO.Path.Combine(root!, "esp32", "linux", "pi", "zigmon-gw-firstboot.py"));
    var block = py.Substring(py.IndexOf("KEYS = {"), py.IndexOf("}", py.IndexOf("KEYS = {")) - py.IndexOf("KEYS = {"));
    var keys = System.Text.RegularExpressions.Regex.Matches(block, "'([a-z_]+)'").Select(m => m.Groups[1].Value).ToList();
    Assert.Equal(keys.OrderBy(k => k), GwTxt.Keys.OrderBy(k => k));
  }

  // (1.12.0, the third bug hunt) a USB stick says USB and removable media too (CLAUDE.md: out of scope): on USB, only a
  // disk that says it is a card reader qualifies; one that names itself a stick or a drive, or says nothing, never does
  static DiskInfo Named(string model, string instance) =>
    new(3, BusType.Usb, true, 31_914_983_424, model, "S1", instance, false, false, new[] { Boot }, System.DateTime.UtcNow.AddMinutes(-1));
  [Theory]
  [InlineData("SanDisk Cruzer Blade", @"USBSTOR\DISK&VEN_SANDISK&PROD_CRUZER_BLADE\4C53&0")]
  [InlineData("Kingston DataTraveler 3.0", @"USBSTOR\DISK&VEN_KINGSTON&PROD_DATATRAVELER_3.0\1&0")]
  [InlineData("Generic Flash Disk", @"USBSTOR\DISK&VEN_GENERIC&PROD_FLASH_DISK\1&0")]
  [InlineData("SanDisk Ultra Fit", @"USBSTOR\DISK&VEN_SANDISK&PROD_ULTRA_FIT\1&0")]
  [InlineData("WD Elements 25A2", @"USBSTOR\DISK&VEN_WD&PROD_ELEMENTS_25A2\1&0")]
  [InlineData("Samsung Portable SSD T7", @"USBSTOR\DISK&VEN_SAMSUNG&PROD_PORTABLE_SSD_T7\1&0")]
  // (the fourth bug hunt) still refused with the reader codes added
  [InlineData("SanDisk Ultra Flair", @"USBSTOR\DISK&VEN_SANDISK&PROD_ULTRA_FLAIR\1&0")]
  [InlineData("Kingston DataTraveler Exodia", @"USBSTOR\DISK&VEN_KINGSTON&PROD_DATATRAVELER_EXODIA\1&0")]
  [InlineData("Transcend JetFlash 790", @"USBSTOR\DISK&VEN_JETFLASH&PROD_TRANSCEND_32GB\1&0")]
  [InlineData("Intenso Speed Line", @"USBSTOR\DISK&VEN_INTENSO&PROD_SPEED_LINE\1&0")]
  [InlineData("SMI USB DISK", @"USBSTOR\DISK&VEN_SMI&PROD_USB_DISK\1&0")]
  public void AUsbStickOrDriveIsRefused(string model, string instance) =>
    Assert.Contains(Refusal.NotACardReader, DiskGuard.Check(Named(model, instance), New));
  [Theory]
  [InlineData("Generic- SD/MMC", @"USBSTOR\DISK&VEN_GENERIC-&PROD_SD/MMC\1&0")]
  [InlineData("Generic STORAGE DEVICE", @"USBSTOR\DISK&VEN_GENERIC&PROD_STORAGE_DEVICE\1&0")]
  [InlineData("Realtek RTL9210 Card Reader", @"USBSTOR\DISK&VEN_REALTEK&PROD_CARD_READER\1&0")]
  [InlineData("Generic USB3.0-CRW -SD", @"USBSTOR\DISK&VEN_GENERIC&PROD_USB3.0-CRW_-SD\1&0")]
  [InlineData("Mass Storage Device", @"USB\VID_0BDA&PID_0129\20100201396000000&MassStorageClass")]
  // (the fourth bug hunt) branded readers that give only a product code
  [InlineData("TS-RDF5 SD Transcend", @"USBSTOR\DISK&VEN_TS-RDF5&PROD_SD_TRANSCEND\000000000037&0")]
  [InlineData("SanDisk SDDR-B531", @"USBSTOR\DISK&VEN_SANDISK&PROD_SDDR-B531\1&0")]
  [InlineData("Kingston FCR-HS4", @"USBSTOR\DISK&VEN_KINGSTON&PROD_FCR-HS4\1&0")]
  [InlineData("Kingston MobileLite Plus", @"USBSTOR\DISK&VEN_KINGSTON&PROD_MOBILELITE_PLUS\1&0")]
  [InlineData("SanDisk MobileMate", @"USBSTOR\DISK&VEN_SANDISK&PROD_MOBILEMATE\1&0")]
  [InlineData("SanDisk ImageMate", @"USBSTOR\DISK&VEN_SANDISK&PROD_IMAGEMATE\1&0")]
  public void ACardReaderIsAccepted(string model, string instance) =>
    Assert.DoesNotContain(Refusal.NotACardReader, DiskGuard.Check(Named(model, instance), New));
  [Fact] public void AUsbDiskThatSaysNothingIsRefused() {
    var r = DiskGuard.Check(Named("USB DISK 2.0", @"USBSTOR\DISK&VEN_&PROD_USB_DISK_2.0\1&0"), New);
    Assert.Contains(Refusal.NotACardReader, r);
    Assert.Contains("only a microSD card in a USB card reader", DiskGuard.Words(Refusal.NotACardReader));
  }
  [Fact] public void ACardSlotNeedsNoReaderWords() =>
    Assert.Empty(DiskGuard.Check(Named("SD Card", "SD\\X") with { Bus = BusType.Sd }, New));
}
