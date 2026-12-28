// (Pi) The Windows side of the SD card writer: the PC's disks described for DiskGuard (bus type, removable media, size,
// model, serial, its volumes and what is on them), the volumes locked and dismounted, the raw disk opened. Read only
// what the guard needs; SdWriter decides. A raw open for writing needs administrator rights: the elevated helper
// (SdHelper) does that, and checks the guard once more itself.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;
using ZigmonNotifier.Core.SdCard;

namespace ZigmonNotifier.SdCard;

internal sealed class WindowsDisks : IDiskSystem
{
    const uint GENERIC_READ = 0x80000000, GENERIC_WRITE = 0x40000000;
    const uint FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2, OPEN_EXISTING = 3;
    const uint FILE_FLAG_NO_BUFFERING = 0x20000000, FILE_FLAG_WRITE_THROUGH = 0x80000000;
    const uint IOCTL_STORAGE_QUERY_PROPERTY = 0x002D1400, IOCTL_DISK_GET_LENGTH_INFO = 0x0007405C;
    const uint IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS = 0x00560000, IOCTL_DISK_GET_DRIVE_LAYOUT_EX = 0x00070050;
    const uint FSCTL_LOCK_VOLUME = 0x00090018, FSCTL_DISMOUNT_VOLUME = 0x00090020, FSCTL_UNLOCK_VOLUME = 0x0009001C;
    const uint IOCTL_DISK_UPDATE_PROPERTIES = 0x00070140;

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, byte[]? inBuf, int inLen, byte[]? outBuf, int outLen, out int ret, IntPtr ov);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr FindFirstVolumeW(StringBuilder name, int len);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool FindNextVolumeW(IntPtr h, StringBuilder name, int len);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool FindVolumeClose(IntPtr h);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool GetVolumePathNamesForVolumeNameW(string vol, char[] buf, int len, out int ret);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool GetVolumeInformationW(string root, StringBuilder label, int labelLen, out uint serial, out uint maxLen,
                                             out uint flags, StringBuilder fs, int fsLen);

    // (1.12.0) the device nodes behind the disks and the volumes: the real PnP instance id and when Windows last saw each
    // arrive (DEVPKEY_Device_LastArrivalDate) - rule (1) as Windows itself tells it, read by the elevated helper too
    const uint DIGCF_PRESENT = 0x2, DIGCF_DEVICEINTERFACE = 0x10, IOCTL_STORAGE_GET_DEVICE_NUMBER = 0x002D1080, DEVPROP_TYPE_FILETIME = 0x10;
    static readonly Guid DiskIface = new("53f56307-b6bf-11d0-94f2-00a0c91efb8b"), VolumeIface = new("53f5630d-b6bf-11d0-94f2-00a0c91efb8b");
    [StructLayout(LayoutKind.Sequential)] struct SpIfaceData { public int cbSize; public Guid Class; public uint Flags; public IntPtr Reserved; }
    [StructLayout(LayoutKind.Sequential)] struct SpDevinfoData { public int cbSize; public Guid Class; public uint DevInst; public IntPtr Reserved; }
    [StructLayout(LayoutKind.Sequential)] struct DevPropKey { public Guid fmtid; public uint pid; }
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern IntPtr SetupDiGetClassDevsW(ref Guid cls, IntPtr enumerator, IntPtr parent, uint flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr set, IntPtr dev, ref Guid cls, uint index, ref SpIfaceData data);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr set, ref SpIfaceData data, IntPtr detail, int size, out int need, ref SpDevinfoData dev);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInstanceIdW(IntPtr set, ref SpDevinfoData dev, StringBuilder id, int size, out int need);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDevicePropertyW(IntPtr set, ref SpDevinfoData dev, ref DevPropKey key, out uint type, byte[] buf, int size, out int need, uint flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);

    sealed record Node(string Path, string Instance, DateTime? Arrived);

    static List<Node> Nodes(Guid iface)
    {
        var res = new List<Node>();
        var set = SetupDiGetClassDevsW(ref iface, IntPtr.Zero, IntPtr.Zero, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == new IntPtr(-1) || set == IntPtr.Zero) return res;
        try
        {
            var key = new DevPropKey { fmtid = new Guid("83da6326-97a6-4088-9453-a1923f573b29"), pid = 102 };
            for (uint i = 0; i < 256; i++)
            {
                var ifd = new SpIfaceData { cbSize = Marshal.SizeOf<SpIfaceData>() };
                if (!SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref iface, i, ref ifd)) break;
                var dev = new SpDevinfoData { cbSize = Marshal.SizeOf<SpDevinfoData>() };
                SetupDiGetDeviceInterfaceDetailW(set, ref ifd, IntPtr.Zero, 0, out int need, ref dev);
                if (need <= 0 || need > 4096) continue;
                IntPtr buf = Marshal.AllocHGlobal(need);
                string path;
                try
                {
                    Marshal.WriteInt32(buf, IntPtr.Size == 8 ? 8 : 6);   // SP_DEVICE_INTERFACE_DETAIL_DATA_W.cbSize
                    if (!SetupDiGetDeviceInterfaceDetailW(set, ref ifd, buf, need, out _, ref dev)) continue;
                    path = Marshal.PtrToStringUni(buf + 4) ?? "";
                }
                finally { Marshal.FreeHGlobal(buf); }
                var id = new StringBuilder(512);
                string inst = SetupDiGetDeviceInstanceIdW(set, ref dev, id, id.Capacity, out _) ? id.ToString() : "";
                var ft = new byte[8];
                DateTime? arrived = null;
                if (SetupDiGetDevicePropertyW(set, ref dev, ref key, out uint type, ft, 8, out _, 0) && type == DEVPROP_TYPE_FILETIME)
                {
                    long t = BitConverter.ToInt64(ft, 0);
                    if (t > 0) arrived = DateTime.FromFileTimeUtc(t);
                }
                res.Add(new Node(path, inst, arrived));
            }
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
        return res;
    }

    static int DeviceNumber(SafeFileHandle h)
    {
        var o = new byte[12];   // STORAGE_DEVICE_NUMBER { DeviceType, DeviceNumber, PartitionNumber }
        return DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, null, 0, o, 12, out _, IntPtr.Zero) && BitConverter.ToInt32(o, 0) == 7 /* FILE_DEVICE_DISK */
            ? BitConverter.ToInt32(o, 4) : -1;
    }

    // disk number -> (its PnP instance id, the newest arrival of the disk or a volume on it)
    static Dictionary<int, (string inst, DateTime? arrived)> NodesByDisk()
    {
        var map = new Dictionary<int, (string, DateTime?)>();
        foreach (var n in Nodes(DiskIface))
        {
            using var h = Open(n.Path, 0);
            if (h.IsInvalid) continue;
            int num = DeviceNumber(h);
            if (num >= 0) map[num] = (n.Instance, n.Arrived);
        }
        foreach (var v in Nodes(VolumeIface))
        {
            if (v.Arrived is not DateTime a) continue;
            foreach (int d in Extents(v.Path))
                if (map.TryGetValue(d, out var e) && (e.Item2 is null || a > e.Item2)) map[d] = (e.Item1, a);
        }
        return map;
    }

    readonly Dictionary<int, List<SafeFileHandle>> _locked = new();

    static SafeFileHandle Open(string path, uint access) =>
        CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);

    // ---- what each disk is ----------------------------------------------------------------------------------------
    public IReadOnlyList<DiskInfo> List()
    {
        var vols = Volumes();
        var nodes = NodesByDisk();
        var list = new List<DiskInfo>();
        for (int n = 0; n < 32; n++)
        {
            using var h = Open(@"\\.\PhysicalDrive" + n, 0);   // no access: the properties only (works unelevated)
            if (h.IsInvalid) continue;
            var (bus, removable, model, serial) = Describe(h);
            long size = Length(h);
            var (dynamicDisk, bootParts) = Layout(h);
            var mine = vols.Where(v => v.disks.Contains(n)).Select(v => v.info with { IsBoot = v.info.IsBoot || bootParts }).ToList();
            if (bootParts && mine.Count == 0) mine.Add(new VolumeInfo("", "EFI/recovery", false, true, false, false, false, true));
            var node = nodes.TryGetValue(n, out var x) ? x : ("", (DateTime?)null);
            list.Add(new DiskInfo(n, bus, removable, size, model, serial, node.Item1.Length > 0 ? node.Item1 : model + "|" + serial,
                                  dynamicDisk, bus == BusType.Spaces, mine, node.Item2));
        }
        return list;
    }

    static (BusType, bool, string, string) Describe(SafeFileHandle h)
    {
        var q = new byte[12];   // STORAGE_PROPERTY_QUERY { StorageDeviceProperty = 0, PropertyStandardQuery = 0 }
        var o = new byte[4096];
        if (!DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, q, q.Length, o, o.Length, out _, IntPtr.Zero)) return (BusType.Unknown, false, "", "");
        // STORAGE_DEVICE_DESCRIPTOR: Version, Size, DeviceType, DeviceTypeModifier, RemovableMedia(10), CommandQueueing,
        // VendorIdOffset(12), ProductIdOffset(16), ProductRevisionOffset(20), SerialNumberOffset(24), BusType(28)
        bool removable = o[10] != 0;
        string Str(int at) { int off = BitConverter.ToInt32(o, at); if (off <= 0 || off >= o.Length) return ""; int e = off; while (e < o.Length && o[e] != 0) e++; return Encoding.ASCII.GetString(o, off, e - off).Trim(); }
        var bus = (BusType)BitConverter.ToInt32(o, 28);
        return (bus, removable, (Str(12) + " " + Str(16)).Trim(), Str(24));
    }

    // (1.13.2) The disk's size. IOCTL_DISK_GET_DRIVE_GEOMETRY_EX is FILE_ANY_ACCESS: it answers on the handle the window
    // opens with no access at all (unelevated), where IOCTL_DISK_GET_LENGTH_INFO needs read access and failed - every card
    // then read as 0 bytes, "no card in this reader". DISK_GEOMETRY_EX: DISK_GEOMETRY (24 bytes), then DiskSize (8 bytes).
    // The window and the elevated helper read it the same way first, so the size compared right before writing (guard 5)
    // is the same reading; the length IOCTL is only the fallback where the geometry has no answer. No medium: 0.
    const uint IOCTL_DISK_GET_DRIVE_GEOMETRY_EX = 0x000700A0;

    static long Length(SafeFileHandle h)
    {
        var g = new byte[256];
        if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, null, 0, g, g.Length, out int got, IntPtr.Zero) && got >= 32)
        {
            long size = BitConverter.ToInt64(g, 24);
            if (size > 0) return size;
        }
        var o = new byte[8];
        return DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, null, 0, o, 8, out _, IntPtr.Zero) ? BitConverter.ToInt64(o, 0) : 0;
    }

    // a dynamic disk (MBR type 0x42 or the LDM GPT types) and EFI/MSR/recovery partitions
    static readonly Guid EfiGuid = new("c12a7328-f81f-11d2-ba4b-00a0c93ec93b"), MsrGuid = new("e3c9e316-0b5c-4db8-817d-f92df00215ae"),
        RecoveryGuid = new("de94bba4-06d1-4d40-a16a-bfd50179d6ac"), LdmMeta = new("5808c8aa-7e8f-42e0-85d2-e1e90434cfb3"),
        LdmData = new("af9b60a0-1431-4f62-bc68-3311714a69ad");
    static (bool dynamicDisk, bool boot) Layout(SafeFileHandle h)
    {
        var o = new byte[48 + 144 * 128];
        if (!DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, null, 0, o, o.Length, out _, IntPtr.Zero)) return (false, false);
        int style = BitConverter.ToInt32(o, 0), count = BitConverter.ToInt32(o, 4);
        bool dyn = false, boot = false;
        for (int i = 0; i < count && i < 128; i++)
        {
            int p = 48 + i * 144;   // PARTITION_INFORMATION_EX
            if (style == 0)        // MBR: PartitionType at +32, BootIndicator +33
            {
                byte type = o[p + 32];
                if (type == 0x42) dyn = true;
                if (type == 0xEF || type == 0x27) boot = true;
            }
            else if (style == 1)   // GPT: PartitionType GUID at +32
            {
                var g = new Guid(o.AsSpan(p + 32, 16));
                if (g == LdmMeta || g == LdmData) dyn = true;
                if (g == EfiGuid || g == MsrGuid || g == RecoveryGuid) boot = true;
            }
        }
        return (dyn, boot);
    }

    // every volume: its disks, its letter, what is on it
    static List<(VolumeInfo info, int[] disks, string name)> Volumes()
    {
        var res = new List<(VolumeInfo, int[], string)>();
        var sb = new StringBuilder(260);
        var fh = FindFirstVolumeW(sb, sb.Capacity);
        if (fh == new IntPtr(-1)) return res;
        string sysRoot = Path.GetPathRoot(Environment.SystemDirectory) ?? "C:\\";
        do
        {
            string vol = sb.ToString();   // \\?\Volume{...}\
            var disks = Extents(vol.TrimEnd('\\'));
            var buf = new char[1024];
            string letter = GetVolumePathNamesForVolumeNameW(vol, buf, buf.Length, out _) ? new string(buf).Split('\0')[0] : "";
            var label = new StringBuilder(64);
            var fs = new StringBuilder(32);
            GetVolumeInformationW(vol, label, label.Capacity, out _, out _, out _, fs, fs.Capacity);
            bool isSys = letter.Length > 0 && string.Equals(letter, sysRoot, StringComparison.OrdinalIgnoreCase);
            bool page = letter.Length > 0 && File.Exists(Path.Combine(letter, "pagefile.sys"));
            bool hiber = letter.Length > 0 && File.Exists(Path.Combine(letter, "hiberfil.sys"));
            bool bitlocker = IsBitLocker(vol.TrimEnd('\\'));
            res.Add((new VolumeInfo(letter.TrimEnd('\\'), label.ToString(), isSys, false, page, hiber, bitlocker, true), disks, vol));
            sb.Clear();
        } while (FindNextVolumeW(fh, sb, sb.Capacity));
        FindVolumeClose(fh);
        return res;
    }

    static int[] Extents(string vol)
    {
        using var h = Open(vol, 0);
        if (h.IsInvalid) return Array.Empty<int>();
        var o = new byte[8 + 24 * 32];
        if (!DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, null, 0, o, o.Length, out _, IntPtr.Zero)) return Array.Empty<int>();
        int n = BitConverter.ToInt32(o, 0);
        return Enumerable.Range(0, Math.Min(n, 32)).Select(i => BitConverter.ToInt32(o, 8 + i * 24)).ToArray();
    }

    // BitLocker: the volume's boot sector says -FVE-FS- (readable only elevated: unknown is "no" in the window, the
    // helper reads it for real)
    static bool IsBitLocker(string vol)
    {
        using var h = Open(vol, GENERIC_READ);
        if (h.IsInvalid) return false;
        try
        {
            using var s = new FileStream(h, FileAccess.Read, 512, false);
            var b = new byte[512];
            return s.Read(b, 0, 512) == 512 && Encoding.ASCII.GetString(b, 3, 8) == "-FVE-FS-";
        }
        catch (IOException) { return false; }
    }

    // ---- the write's steps (the helper, elevated) --------------------------------------------------------------------
    public bool LockVolumes(int disk)
    {
        var handles = new List<SafeFileHandle>();
        foreach (var v in Volumes().Where(v => v.disks.Contains(disk)))
        {
            var h = Open(v.name.TrimEnd('\\'), GENERIC_READ | GENERIC_WRITE);
            if (h.IsInvalid) { handles.ForEach(x => x.Dispose()); return false; }
            bool ok = false;
            for (int i = 0; i < 10 && !ok; i++)
            {
                ok = DeviceIoControl(h, FSCTL_LOCK_VOLUME, null, 0, null, 0, out _, IntPtr.Zero);
                if (!ok) System.Threading.Thread.Sleep(300);
            }
            if (!ok) { h.Dispose(); handles.ForEach(x => x.Dispose()); return false; }
            DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, null, 0, null, 0, out _, IntPtr.Zero);
            handles.Add(h);
        }
        _locked[disk] = handles;
        return true;
    }

    public Stream OpenRaw(int disk, bool write)
    {
        var h = CreateFileW(@"\\.\PhysicalDrive" + disk, write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            IntPtr.Zero, OPEN_EXISTING, write ? FILE_FLAG_WRITE_THROUGH : 0, IntPtr.Zero);
        if (h.IsInvalid) throw new SdWriteException("the card could not be opened: " + new Win32Exception(Marshal.GetLastWin32Error()).Message);
        return new FileStream(h, write ? FileAccess.ReadWrite : FileAccess.Read, 0, false);
    }

    // (1.12.0) rule (5) on the very handle the write goes through: its number, descriptor and length asked of it
    public DiskInfo? Reopened(Stream raw, int disk)
    {
        if (raw is not FileStream fs) return null;
        var h = fs.SafeFileHandle;
        if (h.IsInvalid || DeviceNumber(h) != disk) return null;
        var (bus, removable, model, serial) = Describe(h);
        long size = Length(h);
        var node = NodesByDisk().TryGetValue(disk, out var x) ? x : ("", (DateTime?)null);
        return new DiskInfo(disk, bus, removable, size, model, serial, node.Item1.Length > 0 ? node.Item1 : model + "|" + serial,
                            false, bus == BusType.Spaces, Array.Empty<VolumeInfo>(), node.Item2);
    }

    public void Release(int disk)
    {
        using (var h = Open(@"\\.\PhysicalDrive" + disk, GENERIC_READ | GENERIC_WRITE))
            if (!h.IsInvalid) DeviceIoControl(h, IOCTL_DISK_UPDATE_PROPERTIES, null, 0, null, 0, out _, IntPtr.Zero);   // re-read the new partitions
        if (_locked.TryGetValue(disk, out var hs))
        {
            foreach (var h in hs)
            {
                DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, null, 0, null, 0, out _, IntPtr.Zero);
                h.Dispose();
            }
            _locked.Remove(disk);
        }
    }

    // the card's boot partition once Windows mounted it again (its label bootfs), to write zigmon-gw.txt
    public static string? BootfsRoot(int disk)
    {
        foreach (var v in Volumes())
            if (v.disks.Contains(disk) && v.info.Letter.Length > 0 && string.Equals(v.info.Label, "bootfs", StringComparison.OrdinalIgnoreCase))
                return v.info.Letter + "\\";
        return null;
    }
}
