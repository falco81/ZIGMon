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
    new(3, bus, true, 31_914_983_424, "Generic", "S1", "USBSTOR\\X", false, false, new[] { Vol }, System.DateTime.UtcNow.AddMinutes(-arrivedMinutesAgo));

  static (string, string) Dir(SdRequest r) => (Directory.CreateTempSubdirectory().FullName, SdHelper.Encode(r));
  static SdResult Result(string d) => System.Text.Json.JsonSerializer.Deserialize<SdResult>(File.ReadAllText(Path.Combine(d, SdHelper.ResultFile)))!;

  [Fact] public void TheHelperWritesAfterItsOwnChecks() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, Enumerable.Range(0, 1 << 20).Select(i => (byte)i).ToArray());
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img });
    Assert.Equal(0, SdHelper.Run(sys, d, q));
    Assert.True(Result(d).Ok);
    Assert.True(sys.Wrote);
    Assert.True(File.Exists(Path.Combine(d, SdHelper.ProgressFile)));
  }
  [Fact] public void TheHelperRefusesAPcDiskOnItsOwn() {
    var img = Path.GetTempFileName() + ".img";
    File.WriteAllBytes(img, new byte[4096]);
    var sys = new OneCard(Card(BusType.Nvme));   // the request says nothing of the bus: the helper looks itself
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = img });
    Assert.Equal(1, SdHelper.Run(sys, d, q));
    Assert.Contains("not on USB", Result(d).Message);
    Assert.False(sys.Wrote);
  }
  [Fact] public void TheHelperRefusesAnotherCard() {
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "OTHER", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = "x.img" });
    Assert.Equal(1, SdHelper.Run(sys, d, q));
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
    Assert.Equal(1, SdHelper.Run(sys, d, q));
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
    Assert.Equal(0, SdHelper.Run(sys, d, q));
    Assert.True(Result(d).Ok);
    Assert.True(sys.Wrote);
  }
  [Fact] public void ABadRequestIsSaid() {
    var d = Directory.CreateTempSubdirectory().FullName;
    Assert.Equal(1, SdHelper.Run(new OneCard(Card()), d, "e25vcGU"));   // "{nope"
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
    Assert.Equal(1, SdHelper.Run(sys, d, null));
    Assert.False(sys.Wrote);
  }
  // (1.12.0) the result and progress files: a link planted under their names is replaced, never written through
  [Fact] public void ALinkInTheFolderIsNotFollowed() {
    var victim = Path.GetTempFileName();
    File.WriteAllText(victim, "precious");
    var sys = new OneCard(Card());
    var (d, q) = Dir(new SdRequest { Op = "write", Disk = 3, Serial = "OTHER", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Typed = "ERASE", Image = "x.img" });
    File.CreateSymbolicLink(Path.Combine(d, SdHelper.ResultFile + ".tmp"), victim);
    Assert.Equal(1, SdHelper.Run(sys, d, q));
    Assert.Equal("precious", File.ReadAllText(victim));
    Assert.False(Result(d).Ok);
  }
  // (1.12.0) a backup only into a .img file, never through a link
  [Fact] public void ABackupIntoALinkOrNotAnImageIsRefused() {
    var victim = Path.GetTempFileName();
    File.WriteAllText(victim, "precious");
    var link = Path.Combine(Directory.CreateTempSubdirectory().FullName, "b.img");
    File.CreateSymbolicLink(link, victim);
    foreach (var outFile in new[] { link, Path.Combine(Path.GetTempPath(), "b.txt") }) {
      var sys = new OneCard(Card());
      var (d, q) = Dir(new SdRequest { Op = "backup", Disk = 3, Serial = "S1", Instance = "USBSTOR\\X", Size = 31_914_983_424, NewDisks = new() { 3 }, Out = outFile });
      Assert.Equal(1, SdHelper.Run(sys, d, q));
    }
    Assert.Equal("precious", File.ReadAllText(victim));
  }
}
