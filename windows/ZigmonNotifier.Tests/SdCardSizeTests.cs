using System.IO;
using System.Text.RegularExpressions;
using Xunit;

namespace ZigmonNotifier.Tests;

/// (1.13.2) A card in a USB reader read as "no card": the window lists the disks on handles opened with no access (it
/// runs unelevated), and IOCTL_DISK_GET_LENGTH_INFO needs read access - it failed, the size was 0, every card "no card".
/// The size comes first from IOCTL_DISK_GET_DRIVE_GEOMETRY_EX (FILE_ANY_ACCESS: its access bits, 15-14, are 0), in the
/// window and in the elevated helper alike, so guard 5 compares the same reading.
public class SdCardSizeTests
{
    static string Src() => File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "SdCard", "WindowsDisks.cs"));

    [Fact]
    public void TheSizeIsReadWithoutAccessRights()
    {
        string s = Src();
        var m = Regex.Match(s, @"IOCTL_DISK_GET_DRIVE_GEOMETRY_EX = 0x([0-9A-Fa-f]{8})");
        Assert.True(m.Success, "the geometry IOCTL");
        uint code = System.Convert.ToUInt32(m.Groups[1].Value, 16);
        Assert.Equal(0x000700A0u, code);
        Assert.Equal(0u, (code >> 14) & 3);            // FILE_ANY_ACCESS: answers on an access-0 handle
        var len = Regex.Match(s, @"static long Length\(SafeFileHandle h\)\s*\{(?<b>.*?)\n    \}", RegexOptions.Singleline);
        Assert.True(len.Success, "Length()");
        string body = len.Groups["b"].Value;
        int geo = body.IndexOf("IOCTL_DISK_GET_DRIVE_GEOMETRY_EX"), li = body.IndexOf("IOCTL_DISK_GET_LENGTH_INFO");
        Assert.True(geo >= 0 && li > geo, "the geometry first, the length IOCTL only as the fallback");
        Assert.Contains("BitConverter.ToInt64(g, 24)", body);   // DiskSize after the 24-byte DISK_GEOMETRY
        // the window's listing opens with no access, and both it and the helper's re-check take the size from Length()
        Assert.Matches(@"Open\(@""\\\\\.\\PhysicalDrive"" \+ n, 0\)", s);
        Assert.True(Regex.Matches(s, @"long size = Length\(h\);").Count >= 2, "the window and the helper read it the same way");
    }
}
