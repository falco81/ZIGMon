// (Pi) The Raspberry Pi SD card writer's guard (CLAUDE.md "Disk writer"): it may only ever write a microSD card in a USB
// card reader, never one of the PC's own disks. Pure logic over a description of each disk (read by the Windows layer
// with IOCTL_STORAGE_QUERY_PROPERTY and friends), so every refusal is testable without Windows; the window checks it
// to offer a disk, the elevated helper checks it again right before it opens the disk for writing.
using System;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core.SdCard;

// STORAGE_BUS_TYPE (winioctl.h)
public enum BusType { Unknown = 0, Scsi = 1, Atapi = 2, Ata = 3, Ieee1394 = 4, Ssa = 5, Fibre = 6, Usb = 7, Raid = 8, Iscsi = 9,
  Sas = 10, Sata = 11, Sd = 12, Mmc = 13, Virtual = 14, FileBackedVirtual = 15, Spaces = 16, Nvme = 17, Scm = 18, Ufs = 19 }

public sealed record VolumeInfo(
  string Letter,            // "E:" or "" (no letter)
  string Label,
  bool IsSystem,            // the Windows volume
  bool IsBoot,              // the boot volume (or EFI / recovery / the system partition)
  bool HasPagefile,
  bool HasHibernation,
  bool BitLocker,
  bool CanLock);            // FSCTL_LOCK_VOLUME would succeed (nothing holds it open)

public sealed record DiskInfo(
  int Number,               // \\.\PhysicalDriveN
  BusType Bus,
  bool Removable,           // STORAGE_DEVICE_DESCRIPTOR.RemovableMedia
  long SizeBytes,
  string Model,             // vendor + product, as the device says
  string Serial,
  string InstancePath,      // the PnP instance path (USBSTOR\...)
  bool IsDynamic,           // a dynamic disk (LDM)
  bool InStoragePool,       // part of Storage Spaces
  IReadOnlyList<VolumeInfo> Volumes,
  // (1.12.0) when Windows last saw the card arrive (DEVPKEY_Device_LastArrivalDate of the disk or of a volume on it,
  // UTC), read by whoever lists the disks - the elevated helper reads it itself. Null: not known (refused).
  DateTime? ArrivedUtc = null);

public enum Refusal {
  NotNew,                   // (1) it was there before the dialog opened
  WrongBus,                 // (2) not USB, SD or MMC
  NotACardReader,           // (2) on USB, but not a card reader by what it says of itself (a USB stick, a drive)
  NotRemovable,             // (2) RemovableMedia false
  TooSmall, TooLarge,       // (3) under 1 GB, over 512 GB
  DiskZero,                 // (4) disk 0
  SystemVolume, BootVolume, Pagefile, Hibernation, BitLocker, Dynamic, StoragePool, VolumeInUse,
  Changed,                  // (5) not the same disk any more (number, serial, instance path or size)
  NotConfirmed,             // (6) the size or ERASE not typed
}

public static class DiskGuard {
  public const long MinBytes = 1L * 1000 * 1000 * 1000;     // 1 GB
  public const long MaxBytes = 512L * 1000 * 1000 * 1000;   // 512 GB

  static readonly BusType[] Allowed = { BusType.Usb, BusType.Sd, BusType.Mmc };
  // (1.12.0) rule (1) as Windows itself sees it: the card arrived at most this long ago. The window's own list of new
  // disks comes in the helper's request, which another program could have made up: the arrival time is read by the
  // helper from Windows, so a disk that has been in for hours never qualifies, whatever a request says.
  public static readonly TimeSpan NewFor = TimeSpan.FromMinutes(30);

  // (1.12.0, the third bug hunt) USB sticks and external drives are out of scope (CLAUDE.md): a USB stick says USB and
  // removable media too, so a disk on USB must also say it is a card reader, by its vendor and product strings (what
  // STORAGE_DEVICE_DESCRIPTOR and the PnP instance path give, read by the helper itself). Anything that names itself a
  // stick or a drive is refused, and so is anything that does not say - fail safe: "only a microSD card in a USB card reader".
  static readonly string[] ReaderWords = { "CARD", "READER", "SD/MMC", "SD MMC", "SDXC", "SDHC", "MICROSD", "MICRO SD",
    "CRW", "MULTI", "STORAGE DEVICE", "MASSSTORAGECLASS", "MS/MS-PRO", "CF/SM",
    // (the fourth bug hunt) branded readers that name only their product code: Transcend TS-RDF5/8/9, SanDisk
    // MobileMate/ImageMate SDDR-xxx, Kingston MobileLite FCR-xxx
    "RDF", "SDDR", "FCR", "MOBILELITE", "MOBILE LITE", "MOBILEMATE", "MOBILE MATE", "IMAGEMATE", "IMAGE MATE" };
  static readonly string[] NotReaderWords = { "FLASH DRIVE", "FLASH DISK", "CRUZER", "DATATRAVELER", "JUMPDRIVE", "THUMB",
    "PENDRIVE", "PEN DRIVE", "DISK ON KEY", "ULTRA FIT", "STICK", "SSD", "HDD", "HARD DISK", "HARD DRIVE", "PORTABLE",
    "EXTERNAL", "ELEMENTS", "PASSPORT", "EXPANSION", "BACKUP PLUS", "EXPRESS" };
  public static bool LooksLikeCardReader(DiskInfo d) {
    var t = ((d.Model ?? "") + " " + (d.InstancePath ?? "")).ToUpperInvariant().Replace('_', ' ').Replace('&', ' ').Replace('-', ' ');
    t = string.Join(' ', t.Split(' ', StringSplitOptions.RemoveEmptyEntries));
    if (NotReaderWords.Any(w => t.Contains(w))) return false;
    return ReaderWords.Any(w => t.Contains(w));
  }

  public static bool ArrivedRecently(DiskInfo d, DateTime nowUtc) =>
    d.ArrivedUtc is DateTime a && a <= nowUtc + TimeSpan.FromMinutes(5) && nowUtc - a <= NewFor;

  // Everything wrong with writing this disk (none = allowed). newDisks: the disk numbers that appeared while the dialog
  // was open (the card put in then) - a disk that was already there never qualifies; nor one Windows says arrived more
  // than NewFor ago (or cannot say when).
  public static IReadOnlyList<Refusal> Check(DiskInfo d, IReadOnlyCollection<int> newDisks, DateTime? nowUtc = null) {
    var r = new List<Refusal>();
    if (newDisks == null || !newDisks.Contains(d.Number) || !ArrivedRecently(d, nowUtc ?? DateTime.UtcNow)) r.Add(Refusal.NotNew);
    if (!Allowed.Contains(d.Bus)) r.Add(Refusal.WrongBus);
    else if (d.Bus == BusType.Usb && !LooksLikeCardReader(d)) r.Add(Refusal.NotACardReader);
    if (!d.Removable) r.Add(Refusal.NotRemovable);
    if (d.SizeBytes < MinBytes) r.Add(Refusal.TooSmall);
    if (d.SizeBytes > MaxBytes) r.Add(Refusal.TooLarge);
    if (d.Number == 0) r.Add(Refusal.DiskZero);
    if (d.IsDynamic) r.Add(Refusal.Dynamic);
    if (d.InStoragePool) r.Add(Refusal.StoragePool);
    foreach (var v in d.Volumes ?? Array.Empty<VolumeInfo>()) {
      if (v.IsSystem) r.Add(Refusal.SystemVolume);
      if (v.IsBoot) r.Add(Refusal.BootVolume);
      if (v.HasPagefile) r.Add(Refusal.Pagefile);
      if (v.HasHibernation) r.Add(Refusal.Hibernation);
      if (v.BitLocker) r.Add(Refusal.BitLocker);
      if (!v.CanLock) r.Add(Refusal.VolumeInUse);
    }
    return r.Distinct().ToList();
  }

  // (1) the disks that appeared since the window's first look (before). before null - that first look failed - means no
  // disk is new: an empty first list would make every disk of the PC look new
  public static IReadOnlyCollection<int> NewSince(IReadOnlyCollection<int>? before, IEnumerable<DiskInfo> now) =>
    before is null ? Array.Empty<int>() : now.Select(d => d.Number).Where(n => !before.Contains(n)).ToList();

  // (6) the words a card is offered with: model, size and how it is connected ("USB card reader")
  public static string BusWords(BusType b) => b switch {
    BusType.Usb => "USB card reader", BusType.Sd => "SD card slot", BusType.Mmc => "MMC card slot", _ => b.ToString(),
  };
  public static string Describe(DiskInfo d) =>
    "Disk " + d.Number + ": " + (d.Model.Length > 0 ? d.Model : "a disk") + ", " + SizeText(d.SizeBytes) + ", " + BusWords(d.Bus);

  // (5) right before writing: still the disk chosen
  public static bool SameDisk(DiskInfo chosen, DiskInfo now) =>
    chosen.Number == now.Number && chosen.SizeBytes == now.SizeBytes &&
    string.Equals(chosen.Serial, now.Serial, StringComparison.Ordinal) &&
    string.Equals(chosen.InstancePath, now.InstancePath, StringComparison.OrdinalIgnoreCase);

  // (6) what the user must type: the size as shown ("29.7 GB") or the word ERASE
  public static string SizeText(long bytes) => (bytes / 1e9).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) + " GB";
  public static bool Confirmed(string typed, long bytes) {
    var t = (typed ?? "").Trim();
    return t == "ERASE" || string.Equals(t.Replace(',', '.'), SizeText(bytes), StringComparison.OrdinalIgnoreCase);
  }

  // The one way to a write: every guard, the same disk again, the confirmation. Null = go; else why not.
  public static IReadOnlyList<Refusal>? ForWrite(DiskInfo chosen, DiskInfo now, IReadOnlyCollection<int> newDisks, string typed) {
    var r = Check(now, newDisks).ToList();
    if (!SameDisk(chosen, now)) r.Add(Refusal.Changed);
    if (!Confirmed(typed, now.SizeBytes)) r.Add(Refusal.NotConfirmed);
    return r.Count == 0 ? null : r;
  }

  public static string Words(Refusal r) => r switch {
    Refusal.NotNew => "it was connected before this window opened (or Windows cannot say when it arrived): put the card in now, or pull the card reader out and plug it in again",
    Refusal.WrongBus => "it is not on USB, SD or MMC (a PC disk)",
    Refusal.NotACardReader => "only a microSD card in a USB card reader: this one does not say it is a card reader (a USB stick or a drive is never written)",
    Refusal.NotRemovable => "it is not removable media",
    Refusal.TooSmall => "it is under 1 GB",
    Refusal.TooLarge => "it is over 512 GB (not a microSD card)",
    Refusal.DiskZero => "it is disk 0",
    Refusal.SystemVolume => "it holds Windows",
    Refusal.BootVolume => "it holds a boot, EFI or recovery partition",
    Refusal.Pagefile => "it holds a page file",
    Refusal.Hibernation => "it holds the hibernation file",
    Refusal.BitLocker => "it holds a BitLocker volume",
    Refusal.Dynamic => "it is a dynamic disk",
    Refusal.StoragePool => "it is part of Storage Spaces",
    Refusal.VolumeInUse => "a program has a volume on it open",
    Refusal.Changed => "it is not the same card any more",
    Refusal.NotConfirmed => "the size or ERASE was not typed",
    _ => r.ToString(),
  };
}
