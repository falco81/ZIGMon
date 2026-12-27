// (Pi) The SD card writer's write and backup over a fake disk system: the guards right before the raw open (a PC disk,
// a swapped card, no confirmation, a locked volume never reach the disk), the write and its read-back.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using ZigmonNotifier.Core.SdCard;

namespace ZigmonNotifier.Tests;

public class SdWriterTests {
  sealed class FakeDisks : IDiskSystem {
    public List<DiskInfo> Disks = new();
    public Dictionary<int, MemoryStream> Data = new();
    public List<string> Calls = new();
    public bool LockOk = true, Corrupt = false;
    public IReadOnlyList<DiskInfo> List() => Disks;
    public bool LockVolumes(int d) { Calls.Add("lock " + d); return LockOk; }
    public Stream OpenRaw(int d, bool write) {
      Calls.Add((write ? "write " : "read ") + d);
      if (!Data.ContainsKey(d)) Data[d] = new MemoryStream(new byte[Disks.First(x => x.Number == d).SizeBytes > 64 << 20 ? 64 << 20 : 0]);
      var ms = Data[d];
      if (!write && Corrupt) { ms.Position = 3; ms.WriteByte(0x55); }
      ms.Position = 0;
      return new NonClosing(ms);
    }
    public DiskInfo? Again;   // (1.12.0) what the open handle says (null: the listed disk)
    public DiskInfo? Reopened(Stream raw, int d) => Again ?? Disks.First(x => x.Number == d);
    public void Release(int d) => Calls.Add("release " + d);
  }
  sealed class NonClosing : Stream {
    readonly MemoryStream s; public NonClosing(MemoryStream m) => s = m;
    public override bool CanRead => true; public override bool CanSeek => true; public override bool CanWrite => true;
    public override long Length => s.Length; public override long Position { get => s.Position; set => s.Position = value; }
    public override void Flush() { } public override int Read(byte[] b, int o, int c) => s.Read(b, o, c);
    public override long Seek(long o, SeekOrigin r) => s.Seek(o, r); public override void SetLength(long v) => s.SetLength(v);
    public override void Write(byte[] b, int o, int c) => s.Write(b, o, c);
  }
  static readonly VolumeInfo Vol = new("E:", "bootfs", false, false, false, false, false, true);
  static DiskInfo Card(int n = 3, BusType bus = BusType.Usb, string serial = "S1") =>
    new(n, bus, true, 31_914_983_424, "Generic STORAGE DEVICE", serial, "USBSTOR\\X", false, false, new[] { Vol }, System.DateTime.UtcNow.AddMinutes(-1));
  static byte[] Image(int n) => Enumerable.Range(0, n).Select(i => (byte)(i * 7)).ToArray();

  [Fact] public void ACardIsWrittenAndReadBack() {
    var f = new FakeDisks { Disks = { Card() } };
    var img = Image(9 * 1024 * 1024 + 100);   // not a whole sector: padded
    var steps = new List<string>();
    SdWriter.Write(f, Card(), new[] { 3 }, "ERASE", new MemoryStream(img), img.Length, (d, t, s) => steps.Add(s));
    Assert.Equal(img, f.Data[3].ToArray().Take(img.Length).ToArray());
    Assert.Equal(new[] { "lock 3", "write 3", "read 3", "release 3" }, f.Calls);
    Assert.Contains("verifying", steps);
  }
  [Fact] public void APcDiskNeverReachesTheRawOpen() {
    var f = new FakeDisks { Disks = { Card(bus: BusType.Sata) } };
    Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(bus: BusType.Sata), new[] { 3 }, "ERASE", new MemoryStream(Image(1024)), 1024));
    Assert.Empty(f.Calls);
  }
  [Fact] public void ASwappedCardNeverReachesTheRawOpen() {
    var f = new FakeDisks { Disks = { Card(serial: "OTHER") } };
    var e = Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new[] { 3 }, "ERASE", new MemoryStream(Image(1024)), 1024));
    Assert.Contains("not the same card", e.Message);
    Assert.Empty(f.Calls);
  }
  // (1.12.0) rule (5) on the open handle: a card swapped while the volumes were being locked never gets a byte
  [Fact] public void ACardSwappedAfterTheLockGetsNoByte() {
    var f = new FakeDisks { Disks = { Card() }, Again = Card(serial: "OTHER") };
    var e = Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new[] { 3 }, "ERASE", new MemoryStream(Image(4096)), 4096));
    Assert.Contains("not the same card", e.Message);
    Assert.True(f.Data[3].ToArray().All(b => b == 0));
    Assert.DoesNotContain("read 3", f.Calls);
  }
  [Fact] public void AHandleThatCannotBeDescribedGetsNoByte() {
    var f = new FakeDisks { Disks = { Card() }, Again = Card(bus: BusType.Nvme) };
    Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new[] { 3 }, "ERASE", new MemoryStream(Image(4096)), 4096));
    Assert.True(f.Data[3].ToArray().All(b => b == 0));
  }
  [Fact] public void NoConfirmationNoWrite() {
    var f = new FakeDisks { Disks = { Card() } };
    Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new[] { 3 }, "yes", new MemoryStream(Image(1024)), 1024));
    Assert.Empty(f.Calls);
  }
  [Fact] public void AnOldDiskNeverReachesTheRawOpen() {
    var f = new FakeDisks { Disks = { Card() } };
    Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new int[0], "ERASE", new MemoryStream(Image(1024)), 1024));
    Assert.Empty(f.Calls);
  }
  [Fact] public void ALockedVolumeStopsBeforeTheWrite() {
    var f = new FakeDisks { Disks = { Card() }, LockOk = false };
    Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new[] { 3 }, "ERASE", new MemoryStream(Image(1024)), 1024));
    Assert.Equal(new[] { "lock 3" }, f.Calls);
  }
  [Fact] public void ABadReadBackIsSaid() {
    var f = new FakeDisks { Disks = { Card() }, Corrupt = true };
    var e = Assert.Throws<SdWriteException>(() => SdWriter.Write(f, Card(), new[] { 3 }, "ERASE", new MemoryStream(Image(4096)), 4096));
    Assert.Contains("reads back different", e.Message);
    Assert.Contains("release 3", f.Calls);
  }
  [Fact] public void ABackupReadsTheCard() {
    var f = new FakeDisks { Disks = { Card() } };
    f.Data[3] = new MemoryStream(Image(64 << 20));
    var c = Card();   // the card's reader ends after the 64 MB the fake has
    var into = new MemoryStream();
    SdWriter.Backup(f, c, new[] { 3 }, into);
    Assert.Equal(64 << 20, into.Length);
    var f2 = new FakeDisks { Disks = { Card(bus: BusType.Nvme) } };
    Assert.Throws<SdWriteException>(() => SdWriter.Backup(f2, Card(bus: BusType.Nvme), new[] { 3 }, new MemoryStream()));
    Assert.Empty(f2.Calls);
  }
}

public class SdHelperTests {
  sealed class OneCard : IDiskSystem {
    public DiskInfo Card;
    public MemoryStream Data = new(new byte[16 << 20]);
    public bool Wrote;
    public OneCard(DiskInfo c) { Card = c; }
    public IReadOnlyList<DiskInfo> List() => new[] { Card };
    public bool LockVolumes(int d) => true;
    public Stream OpenRaw(int d, bool write) { if (write) Wrote = true; Data.Position = 0; return new Keep(Data); }
    public DiskInfo? Reopened(Stream raw, int d) => Card;
    public void Release(int d) { }
    sealed class Keep : Stream {
      readonly MemoryStream s; public Keep(MemoryStream m) => s = m;
      public override bool CanRead => true; public override bool CanSeek => true; public override bool CanWrite => true;
      public override long Length => s.Length; public override long Position { get => s.Position; set => s.Position = value; }
      public override void Flush() { } public override int Read(byte[] b, int o, int c) => s.Read(b, o, c);
      public override long Seek(long o, SeekOrigin r) => s.Seek(o, r); public override void SetLength(long v) => s.SetLength(v);
      public override void Write(byte[] b, int o, int c) => s.Write(b, o, c);
    }
  }
  static readonly VolumeInfo Vol = new("E:", "bootfs", false, false, false, false, false, true);
  static DiskInfo Card(BusType bus = BusType.Usb, double arrivedMinutesAgo = 1) =>
    new(3, bus, true, 31_914_983_424, "Generic- SD/MMC", "S1", "USBSTOR\\X", false, false, new[] { Vol }, System.DateTime.UtcNow.AddMinutes(-arrivedMinutesAgo));

  // (1.12.0) a profiles folder of the test's own: <root>\alice\AppData\Local\ZIGMonNotifier\sd\<32 hex>
  static readonly string Root = Directory.CreateTempSubdirectory("zgwprofiles").FullName;
  static readonly SdHelperPaths P = new() { ProfilesRoot = Root };
  static string Profile => Path.Combine(Root, "alice");
  static string AnswerDir() {
    var d = Path.Combine(Profile, "AppData", "Local", "ZIGMonNotifier", "sd", System.Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(d);
    return d;
  }
  static (string, string) Dir(SdRequest r) => (AnswerDir(), SdHelper.Encode(r));
  static SdResult Result(string d) => System.Text.Json.JsonSerializer.Deserialize<SdResult>(File.ReadAllText(Path.Combine(d, SdHelper.ResultFile)))!;

  [Fact] public void TheHelperWritesAfterItsOwnChecks() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, Enumerable.Range(0, 1 << 20).Select(i => (byte)i).ToArray());
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img });
    Assert.Equal(0, SdHelper.Run(sys, d, q, P));
    Assert.True(Result(d).Ok);
    Assert.True(sys.Wrote);
    Assert.True(File.Exists(Path.Combine(d, SdHelper.ProgressFile)));
  }
  [Fact] public void TheHelperRefusesAPcDiskOnItsOwn() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, new byte[4096]);
    var sys = new OneCard(Card(BusType.Nvme));   // the request says nothing of the bus: the helper looks itself
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img });
    Assert.Equal(1, SdHelper.Run(sys, d, q, P));
    Assert.Contains("not on USB", Result(d).Message);
    Assert.False(sys.Wrote);
  }
  [Fact] public void TheHelperRefusesAnotherCard() {
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "OTHER", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = "x.img" });
    Assert.Equal(1, SdHelper.Run(sys, d, q, P));
    Assert.Contains("not the same card", Result(d).Message);
    Assert.False(sys.Wrote);
  }
  // (1.12.0) rule (1) decided by the helper from Windows: a request (any program can start the helper with one) that
  // calls an old disk new is refused - a card in for hours, a USB stick plugged in yesterday
  [Fact] public void TheHelperRefusesADiskThatArrivedLongAgo() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, new byte[4096]);
    var sys = new OneCard(Card(arrivedMinutesAgo: 600));
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img });
    Assert.Equal(1, SdHelper.Run(sys, d, q, P));
    Assert.Contains("before this window opened", Result(d).Message);
    Assert.False(sys.Wrote);
  }
  // (1.12.0) the progress file cannot be replaced (the window reading it just then): the write goes on to the end
  [Fact] public void AProgressClashNeverStopsAWrite() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, Enumerable.Range(0, 1 << 20).Select(i => (byte)i).ToArray());
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img });
    Directory.CreateDirectory(Path.Combine(d, SdHelper.ProgressFile + ".tmp"));   // every progress write fails
    Assert.Equal(0, SdHelper.Run(sys, d, q, P));
    Assert.True(Result(d).Ok);
    Assert.True(sys.Wrote);
  }
  [Fact] public void ABadRequestIsSaid() {
    var d = AnswerDir();
    Assert.Equal(1, SdHelper.Run(new OneCard(Card()), d, "e25vcGU", P));   // "{nope"
    Assert.False(Result(d).Ok);
  }
  // (1.12.0) a request.json in the folder (any unelevated program could swap one while UAC asks) is never read
  [Fact] public void ARequestFileInTheFolderIsNotRead() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, new byte[4096]);
    var sys = new OneCard(Card());
    var (d, _) = Dir(new SdRequest());
    File.WriteAllText(Path.Combine(d, "request.json"), System.Text.Json.JsonSerializer.Serialize(new SdRequest {
      Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img }));
    Assert.Equal(1, SdHelper.Run(sys, d, null, P));
    Assert.False(sys.Wrote);
  }
  // (1.12.0) the result and progress files: a link planted under their names is replaced, never written through
  [Fact] public void ALinkInTheFolderIsNotFollowed() {
    var victim = Path.GetTempFileName();
    File.WriteAllText(victim, "precious");
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "OTHER", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = "x.img" });
    File.CreateSymbolicLink(Path.Combine(d, SdHelper.ResultFile + ".tmp"), victim);
    Assert.Equal(1, SdHelper.Run(sys, d, q, P));
    Assert.Equal("precious", File.ReadAllText(victim));
    Assert.False(Result(d).Ok);
  }
  // (1.12.0) a backup only into a .img file, never through a link
  [Fact] public void ABackupIntoALinkOrNotAnImageIsRefused() {
    var victim = Path.GetTempFileName();
    File.WriteAllText(victim, "precious");
    Directory.CreateDirectory(Path.Combine(Profile, "Backups"));
    var link = Path.Combine(Profile, "Backups", "b.img");
    File.CreateSymbolicLink(link, victim);
    foreach (var outFile in new[] { link, Path.Combine(Profile, "b.txt") }) {
      var sys = new OneCard(Card());
      var (d, q) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = outFile });
      Assert.Equal(1, SdHelper.Run(sys, d, q, P));
    }
    Assert.Equal("precious", File.ReadAllText(victim));
  }
  // (1.12.0, the third bug hunt) any unelevated program can start the helper: an answer folder it names anywhere else
  // (a system folder, another app's) gets nothing written or deleted
  [Fact] public void AnAnswerFolderOutsideTheWindowsOwnIsRefused() {
    var elsewhere = Directory.CreateTempSubdirectory("zgwelse").FullName;
    File.WriteAllText(Path.Combine(elsewhere, SdHelper.ResultFile), "precious");
    var sys = new OneCard(Card());
    var q = SdHelper.Encode(new SdRequest { Op = "write", Disk = 3, Serial = "OTHER" });
    Assert.Equal(2, SdHelper.Run(sys, elsewhere, q, P));
    Assert.Equal("precious", File.ReadAllText(Path.Combine(elsewhere, SdHelper.ResultFile)));
    var notHex = Path.Combine(Profile, "AppData", "Local", "ZIGMonNotifier", "sd", "x");
    Directory.CreateDirectory(notHex);
    Assert.Equal(2, SdHelper.Run(sys, notHex, q, P));
    Assert.False(File.Exists(Path.Combine(notHex, SdHelper.ResultFile)));
    Assert.Equal(2, SdHelper.Run(sys, Path.Combine(Root, "AppData", "Local", "ZIGMonNotifier", "sd", System.Guid.NewGuid().ToString("N")), q, P));
  }
  // a backup only as a new file inside that user's profile: never outside it, never replacing a file
  [Fact] public void ABackupOutsideTheProfileOrOverAFileIsRefused() {
    var outside = Path.Combine(Directory.CreateTempSubdirectory("zgwout").FullName, "b.img");
    var existing = Path.Combine(Profile, "old.img");
    File.WriteAllText(existing, "precious");
    foreach (var outFile in new[] { outside, existing }) {
      var sys = new OneCard(Card());
      var (d, q) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = outFile });
      Assert.Equal(1, SdHelper.Run(sys, d, q, P));
      Assert.False(Result(d).Ok);
    }
    Assert.False(File.Exists(outside));
    Assert.Equal("precious", File.ReadAllText(existing));
    var fine = Path.Combine(Profile, "new.img");
    var sys2 = new OneCard(Card());
    var (d2, q2) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = fine });
    Assert.Equal(0, SdHelper.Run(sys2, d2, q2, P));
    Assert.True(File.Exists(fine));
  }
  // a folder reached through a link (the profile's subfolder pointing elsewhere) is refused
  [Fact] public void ABackupThroughALinkedFolderIsRefused() {
    var target = Directory.CreateTempSubdirectory("zgwtarget").FullName;
    var linkDir = Path.Combine(Profile, "Linked" + System.Guid.NewGuid().ToString("N"));
    Directory.CreateSymbolicLink(linkDir, target);
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = Path.Combine(linkDir, "b.img") });
    Assert.Equal(1, SdHelper.Run(sys, d, q, P));
    Assert.Empty(Directory.GetFiles(target));
  }

  // (1.12.0, the fourth bug hunt) the helper holds every folder from the profile down to the answer folder and to the
  // backup's folder open while it works, lets them all go at the end, and does nothing when one cannot be held
  sealed class Pins : IFolderPins {
    public readonly List<string> Held = new(), Released = new();
    public string? RefuseBelow;
    public int NewFiles;
    public System.IDisposable? Pin(string f) {
      if (RefuseBelow != null && f.StartsWith(RefuseBelow, System.StringComparison.OrdinalIgnoreCase)) return null;
      Held.Add(f);
      return new Let(() => Released.Add(f));
    }
    public Stream NewFile(string path) { NewFiles++; return new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None); }
    sealed class Let : System.IDisposable { readonly System.Action a; public Let(System.Action x) => a = x; public void Dispose() => a(); }
  }
  [Fact] public void TheHelperHoldsItsFoldersWhileItWorks() {
    Directory.CreateDirectory(Path.Combine(Profile, "Backups"));
    var outFile = Path.Combine(Profile, "Backups", System.Guid.NewGuid().ToString("N") + ".img");
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = outFile });
    var pins = new Pins();
    Assert.Equal(0, SdHelper.Run(sys, d, q, P, pins));
    Assert.Equal(Path.GetFullPath(Profile), pins.Held[0]);
    Assert.Contains(Path.GetFullPath(d), pins.Held);
    Assert.Contains(Path.GetFullPath(Path.Combine(Profile, "Backups")), pins.Held);
    Assert.Equal(pins.Held.OrderBy(x => x), pins.Released.OrderBy(x => x));   // all let go at the end
    Assert.True(pins.NewFiles >= 2);                                            // the backup and the result through NewFile
    Assert.True(File.Exists(outFile));
  }
  [Fact] public void AFolderThatCannotBeHeldStopsTheHelper() {
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = "x.img" });
    var pins = new Pins { RefuseBelow = Path.GetFullPath(Path.Combine(Profile, "AppData", "Local")) };
    Assert.Equal(2, SdHelper.Run(sys, d, q, P, pins));
    Assert.False(File.Exists(Path.Combine(d, SdHelper.ResultFile)));
    Assert.False(sys.Wrote);
    Assert.Equal(pins.Held.OrderBy(x => x), pins.Released.OrderBy(x => x));
  }
  [Fact] public void ABackupFolderThatCannotBeHeldIsRefused() {
    Directory.CreateDirectory(Path.Combine(Profile, "Held"));
    var outFile = Path.Combine(Profile, "Held", "b.img");
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = outFile });
    var pins = new Pins { RefuseBelow = Path.GetFullPath(Path.Combine(Profile, "Held")) };
    Assert.Equal(1, SdHelper.Run(sys, d, q, P, pins));
    Assert.Contains("could not be held", Result(d).Message);
    Assert.False(File.Exists(outFile));
  }
  [Fact] public void AttributesThatCannotBeReadCountAsALink() {
    Assert.True(SdHelperPaths.IsLink("x", _ => throw new System.UnauthorizedAccessException()));
    Assert.True(SdHelperPaths.IsLink("x", _ => throw new IOException("sharing")));
    Assert.False(SdHelperPaths.IsLink("x", _ => throw new FileNotFoundException()));
    Assert.False(SdHelperPaths.IsLink("x", _ => throw new DirectoryNotFoundException()));
  }
  // the window asks the same before moving an old backup aside: outside the profile is refused, an existing file is fine
  [Fact] public void TheWindowsBackupCheckRefusesOutsideAndAllowsAnOldFile() {
    var outside = Path.Combine(Directory.CreateTempSubdirectory("zgwout2").FullName, "b.img");
    Assert.NotNull(SdHelperPaths.BackupProblem(Profile, outside, existingIsFine: true));
    var old = Path.Combine(Profile, "older.img");
    File.WriteAllText(old, "x");
    Assert.Null(SdHelperPaths.BackupProblem(Profile, old, existingIsFine: true));
    Assert.NotNull(SdHelperPaths.BackupProblem(Profile, old));
  }
}
