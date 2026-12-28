// (Pico) The Raspberry Pi Pico 2 W has no esptool: its ROM's BOOTSEL mode shows a small USB drive (RP2350) and takes a UF2
// copied onto it. The app writes only onto that drive: one whose INFO_UF2.TXT names the RP2350 and which holds nothing but
// the bootloader's own files (INFO_UF2.TXT, INDEX.HTM, CURRENT.UF2) - checked when it is found and again right before the
// write, by the guard below, never trusting a drive letter alone. Any other drive (a USB stick, a disk, an RP2040's drive)
// is refused, and nothing is written there.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core.Esp;

/// <summary>A drive as the guard sees it: its root ("E:\"), whether Windows calls it removable, its label.</summary>
public sealed record DriveSeen(string Root, bool Removable, string Label);

public static class Uf2
{
    public const uint Magic0 = 0x0A324655, Magic1 = 0x9E5D5157, MagicEnd = 0x0AB16F30;
    public const uint FamilyRp2350Arm = 0xE48BFF59, FamilyAbsolute = 0xE48BFF57, FamilyRp2040 = 0xE48BFF56;

    /// <summary>Null when data is a UF2 for the RP2350 (ARM): whole 512-byte blocks with UF2's magic, at least one block of
    /// the RP2350's family (picotool's absolute-family workaround blocks allowed before them), no other chip's; else why.</summary>
    public static string? Problem(ReadOnlySpan<byte> data)
    {
        if (data.Length == 0 || data.Length % 512 != 0) return "not a UF2 (its size is not whole 512-byte blocks)";
        int rp = 0;
        for (int o = 0; o < data.Length; o += 512)
        {
            var b = data.Slice(o, 512);
            if (U32(b, 0) != Magic0 || U32(b, 4) != Magic1 || U32(b, 508) != MagicEnd) return "block " + (o / 512) + " is not a UF2 block";
            uint fam = U32(b, 28);
            if (fam == FamilyRp2350Arm) rp++;
            else if (fam == FamilyRp2040) return "a UF2 for the RP2040 (a Pico 1), not the Pico 2 W's RP2350";
            else if (fam != FamilyAbsolute) return "a UF2 for another chip (family 0x" + fam.ToString("x8") + ")";
        }
        return rp > 0 ? null : "no block for the RP2350";
    }

    private static uint U32(ReadOnlySpan<byte> b, int at) => BitConverter.ToUInt32(b.Slice(at, 4));
}

public static class PicoDrive
{
    public static readonly IReadOnlyList<string> BootFiles = new[] { "INFO_UF2.TXT", "INDEX.HTM", "CURRENT.UF2" };
    public const string FileName = "ZIGMON.UF2";

    /// <summary>
    /// Null when a drive is the RP2350's BOOTSEL drive: removable, its root holding INFO_UF2.TXT and nothing else but the
    /// bootloader's files (and the hidden folders an operating system leaves), INFO_UF2.TXT naming the RP2350. Else the
    /// refusal in words.
    /// </summary>
    public static string? Check(DriveSeen d, IReadOnlyCollection<string> rootNames, string? info)
    {
        if (!d.Removable) return d.Root + " is not a removable USB drive: not the Pico's bootloader drive";
        var names = rootNames.Select(n => n.ToUpperInvariant()).ToList();
        if (!names.Contains("INFO_UF2.TXT")) return d.Root + " has no INFO_UF2.TXT: not a UF2 bootloader drive";
        var other = names.Where(n => !BootFiles.Contains(n) && !n.StartsWith('.') && n != "SYSTEM VOLUME INFORMATION").ToList();
        if (other.Count > 0) return d.Root + " holds other files (" + string.Join(", ", other.Take(3)) + "): not the RP2350's bootloader drive";
        if (string.IsNullOrEmpty(info)) return d.Root + ": its INFO_UF2.TXT could not be read";
        if (!Regex.IsMatch(info, @"Board-ID:\s*RP2350", RegexOptions.IgnoreCase) && !info.Contains("RP2350", StringComparison.Ordinal))
            return d.Root + ": its INFO_UF2.TXT names " + FirstModel(info) + ", not the RP2350 (an RP2040 or another board)";
        return null;
    }

    /// <summary>The drives that pass the guard now, with their INFO_UF2.TXT (Windows: removable drives only).</summary>
    public static IReadOnlyList<(DriveSeen Drive, string Info)> Find(IEnumerable<DriveSeen> drives, Func<string, IReadOnlyCollection<string>> list,
        Func<string, string?> readInfo)
    {
        var out_ = new List<(DriveSeen, string)>();
        foreach (var d in drives)
        {
            if (!d.Removable) continue;
            IReadOnlyCollection<string> names;
            string? info;
            try { names = list(d.Root); info = names.Any(n => n.Equals("INFO_UF2.TXT", StringComparison.OrdinalIgnoreCase)) ? readInfo(d.Root) : null; }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { continue; }
            if (Check(d, names, info) == null) out_.Add((d, info!));
        }
        return out_;
    }

    /// <summary>
    /// The write, reachable only through the guard: the drive checked again right before (the same root, still the RP2350's
    /// bootloader drive), the UF2 checked, then copied as ZIGMON.UF2. The Pico restarts the moment it has the last block, so
    /// a drive gone while closing after every byte was written is the success it looks like.
    /// </summary>
    public static void Write(DriveSeen d, byte[] uf2, Func<string, IReadOnlyCollection<string>> list, Func<string, string?> readInfo,
        Action<string, byte[], Action<double>?> write, Action<double>? progress = null)
    {
        string? why = Uf2.Problem(uf2);
        if (why != null) throw new EspException("the UF2: " + why + " - nothing written");
        IReadOnlyCollection<string> names;
        string? info;
        try { names = list(d.Root); info = readInfo(d.Root); }
        catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
        { throw new EspException(d.Root + " is gone or cannot be read (" + e.Message + ") - nothing written"); }
        why = Check(d, names, info);
        if (why != null) throw new EspException(why + " - nothing written");
        write(Path.Combine(d.Root, FileName), uf2, progress);
    }

    /// <summary>The file system's side of the guard and the write (Windows, or any system with the drive mounted).</summary>
    public static IReadOnlyCollection<string> ListRoot(string root) =>
        Directory.EnumerateFileSystemEntries(root).Select(p => Path.GetFileName(p.TrimEnd(Path.DirectorySeparatorChar))).ToList();

    public static string? ReadInfo(string root)
    {
        string p = Path.Combine(root, "INFO_UF2.TXT");
        if (!File.Exists(p)) return null;
        var fi = new FileInfo(p);
        return fi.Length > 4096 ? null : File.ReadAllText(p);
    }

    public static void WriteFile(string path, byte[] data, Action<double>? progress)
    {
        int done = 0;
        try
        {
            using var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 64 * 1024, FileOptions.WriteThrough);
            while (done < data.Length)
            {
                int n = Math.Min(64 * 1024, data.Length - done);
                fs.Write(data, done, n);
                done += n;
                progress?.Invoke((double)done / data.Length);
            }
            fs.Flush(true);
        }
        catch (IOException) when (done >= data.Length)
        {
            // every byte went: the Pico took the last block and restarted, its drive gone before the file was closed
        }
    }

    private static string FirstModel(string info)
    {
        var m = Regex.Match(info, @"Model:\s*(.+)");
        return m.Success ? m.Groups[1].Value.Trim() : "another board";
    }
}
