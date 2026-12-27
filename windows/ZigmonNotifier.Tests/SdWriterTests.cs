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
    new(n, bus, true, 31_914_983_424, "Generic STORAGE DEVICE", serial, "USBSTOR\\X", false, false, new[] { Vol });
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
