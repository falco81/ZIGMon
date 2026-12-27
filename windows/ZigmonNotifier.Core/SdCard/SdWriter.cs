// (Pi) Writing (and backing up) the Raspberry Pi SD card. The disks come from an IDiskSystem (the Windows one in the
// app, a fake in the tests); the only way to a raw write is Write() here, and it checks every guard right before it
// opens the disk (DiskGuard.ForWrite: the same card, still a USB/SD/MMC removable 1-512 GB disk that appeared while
// the window was open, nothing of Windows on it, the size or ERASE typed). Then every volume of the card is locked and
// dismounted, the image written in 4 MB blocks (the last one padded to the sector), read back and compared.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Threading;

namespace ZigmonNotifier.Core.SdCard;

public interface IDiskSystem {
  IReadOnlyList<DiskInfo> List();
  // every volume on the disk locked and dismounted (false: one could not be)
  bool LockVolumes(int disk);
  Stream OpenRaw(int disk, bool write);   // \\.\PhysicalDriveN
  // (1.12.0) the disk described again through the handle OpenRaw gave (its number, bus, removable, size, serial and
  // PnP instance asked of that very handle), right before the first write: null when it cannot be told
  DiskInfo? Reopened(Stream raw, int disk);
  void Release(int disk);                 // the volumes back (Windows mounts the card's partitions again)
}

public sealed class SdWriteException : Exception { public SdWriteException(string m) : base(m) { } }

public static class SdWriter {
  public const int Block = 4 * 1024 * 1024;

  static DiskInfo Now(IDiskSystem sys, int number) =>
    sys.List().FirstOrDefault(d => d.Number == number) ?? throw new SdWriteException("the card is gone");

  // image: the raw image (.img), length known; progress(bytes done, bytes total, "writing"/"verifying")
  public static void Write(IDiskSystem sys, DiskInfo chosen, IReadOnlyCollection<int> newDisks, string typed, Stream image, long length,
                           Action<long, long, string>? progress = null, CancellationToken cancel = default, bool verify = true) {
    var now = Now(sys, chosen.Number);
    var why = DiskGuard.ForWrite(chosen, now, newDisks, typed);
    if (why != null) throw new SdWriteException("refused: " + string.Join("; ", why.Select(DiskGuard.Words)));
    if (length <= 0) throw new SdWriteException("the image is empty");
    if (length > now.SizeBytes) throw new SdWriteException("the image is larger than the card");
    if (!sys.LockVolumes(now.Number)) throw new SdWriteException("a volume of the card could not be locked (a program has it open)");
    try {
      var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
      using (var disk = sys.OpenRaw(now.Number, true)) {
        // (1.12.0) rule (5) on the open handle: locking the volumes took a while, and the raw open went by number
        var again = sys.Reopened(disk, now.Number) ?? throw new SdWriteException("refused: the card could not be described again once open");
        again = again with { Volumes = now.Volumes, IsDynamic = now.IsDynamic, InStoragePool = now.InStoragePool || again.InStoragePool,
                              ArrivedUtc = again.ArrivedUtc ?? now.ArrivedUtc };
        var why2 = DiskGuard.ForWrite(chosen, again, newDisks, typed);
        if (why2 != null) throw new SdWriteException("refused: " + string.Join("; ", why2.Select(DiskGuard.Words)));
        var buf = new byte[Block];
        long done = 0;
        while (done < length) {
          cancel.ThrowIfCancellationRequested();
          int want = (int)Math.Min(Block, length - done), got = 0;
          while (got < want) {
            int n = image.Read(buf, got, want - got);
            if (n <= 0) throw new SdWriteException("the image ended early");
            got += n;
          }
          sha.AppendData(buf, 0, got);
          int padded = (got + 511) / 512 * 512;   // whole sectors
          if (padded > got) Array.Clear(buf, got, padded - got);
          disk.Write(buf, 0, padded);
          done += got;
          progress?.Invoke(done, length, "writing");
        }
        disk.Flush();
      }
      if (verify) {
        var want = sha.GetHashAndReset();
        var back = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        using var disk = sys.OpenRaw(now.Number, false);
        var buf = new byte[Block];
        long done = 0;
        while (done < length) {
          cancel.ThrowIfCancellationRequested();
          int want2 = (int)Math.Min(Block, length - done);
          int padded = (want2 + 511) / 512 * 512, got = 0;
          while (got < padded) {
            int n = disk.Read(buf, got, padded - got);
            if (n <= 0) break;
            got += n;
          }
          back.AppendData(buf, 0, Math.Min(got, want2));
          done += want2;
          progress?.Invoke(done, length, "verifying");
        }
        if (!want.AsSpan().SequenceEqual(back.GetHashAndReset())) throw new SdWriteException("the card reads back different: try another card");
      }
    } finally {
      sys.Release(now.Number);
    }
  }

  // the whole card to a file (a backup): the same guards but the confirmation (reading changes nothing)
  public static void Backup(IDiskSystem sys, DiskInfo chosen, IReadOnlyCollection<int> newDisks, Stream into,
                            Action<long, long, string>? progress = null, CancellationToken cancel = default) {
    var now = Now(sys, chosen.Number);
    var why = DiskGuard.Check(now, newDisks).ToList();
    if (!DiskGuard.SameDisk(chosen, now)) why.Add(Refusal.Changed);
    if (why.Count > 0) throw new SdWriteException("refused: " + string.Join("; ", why.Select(DiskGuard.Words)));
    using var disk = sys.OpenRaw(now.Number, false);
    var buf = new byte[Block];
    long done = 0;
    while (done < now.SizeBytes) {
      cancel.ThrowIfCancellationRequested();
      int n = disk.Read(buf, 0, (int)Math.Min(Block, now.SizeBytes - done));
      if (n <= 0) break;
      into.Write(buf, 0, n);
      done += n;
      progress?.Invoke(done, now.SizeBytes, "reading");
    }
  }
}
