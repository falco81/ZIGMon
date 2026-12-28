// What is on an ESP and what goes on it, as the web flasher reads it (web/index.php flParts, flOtaRead, flFindMark,
// flOwnCheck, flSlotWrite): the partition table at 0x8000, which app slot otadata boots, ZIGMon's firmware marker in
// that slot (ZGWFW1|version|chip|protocol|build|board|), SMLIGHT's SLZB-OS, a full image of your own checked for the chip,
// and an update over USB written the way an update over the network is - the app into the slot not running, otadata
// pointed at it, every setting kept.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core.Esp;

public sealed record Partition(byte Type, byte SubType, uint Offset, uint Size, string Label);

/// <summary>ZIGMon's firmware marker in an image.</summary>
public sealed record FirmwareMark(string Version, string Chip, int Proto, long Build, string Board);

/// <summary>A ZIGMon gateway found on the ESP: its marker, the slot it runs from, what the update over USB needs.</summary>
public sealed record OnIt(string Fw, string Chip, string Board, long Build, int Slot, IReadOnlyList<Partition> Apps,
    Partition Otadata, uint Seq, int OtaIndex, byte[] Table);

public static class EspImage
{
    private static readonly Regex Mark = new(@"ZGWFW1\|([0-9][0-9A-Za-z.+-]{0,23})\|(esp32[a-z0-9]*)\|(\d{1,3})\|(\d{1,12})\|(?:([a-z0-9-]{1,40})\|)?",
        RegexOptions.CultureInvariant);

    public static uint BootloaderAt(string chip) => chip switch { "esp32c5" => 0x2000u, "esp32" or "esp32s2" => 0x1000u, _ => 0u };

    public static readonly IReadOnlyDictionary<string, int> ChipIds = new Dictionary<string, int>
    {
        ["esp32"] = 0, ["esp32s2"] = 2, ["esp32c3"] = 5, ["esp32s3"] = 9, ["esp32c6"] = 13, ["esp32h2"] = 16, ["esp32c5"] = 23,
    };

    /// <summary>zlib's crc32(data, init) - what otatool.py and the bootloader use for otadata.</summary>
    public static uint Crc32(ReadOnlySpan<byte> data, uint init)
    {
        uint c = ~init;
        foreach (byte b in data)
        {
            c ^= b;
            for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint)-(int)(c & 1));
        }
        return ~c;
    }

    public static IReadOnlyList<Partition> Partitions(ReadOnlySpan<byte> t)
    {
        var o = new List<Partition>();
        for (int i = 0; i + 32 <= t.Length; i += 32)
        {
            if (t[i] != 0xAA || t[i + 1] != 0x50) break;
            var lab = new StringBuilder();
            for (int k = 12; k < 28 && t[i + k] != 0; k++) lab.Append((char)t[i + k]);
            o.Add(new Partition(t[i + 2], t[i + 3], BinaryPrimitives.ReadUInt32LittleEndian(t[(i + 4)..]),
                BinaryPrimitives.ReadUInt32LittleEndian(t[(i + 8)..]), lab.ToString()));
        }
        return o;
    }

    /// <summary>The otadata entry that boots: the valid one with the highest sequence (seq, index 0 or 1), or null.</summary>
    public static (uint Seq, int Index)? OtaRead(ReadOnlySpan<byte> od)
    {
        (uint, int)? best = null;
        foreach (var (at, idx) in new[] { (0, 0), (0x1000, 1) })
        {
            if (at + 32 > od.Length) continue;
            uint seq = BinaryPrimitives.ReadUInt32LittleEndian(od[at..]), crc = BinaryPrimitives.ReadUInt32LittleEndian(od[(at + 28)..]);
            if (seq == 0xFFFFFFFF || seq == 0) continue;
            if (Crc32(od.Slice(at, 4), 0xFFFFFFFF) != crc) continue;
            if (best == null || seq > best.Value.Item1) best = (seq, idx);
        }
        return best;
    }

    /// <summary>One 4 KB otadata sector choosing slot (seq - 1) % 2; its state left undefined: no rollback.</summary>
    public static byte[] OtaSector(uint seq)
    {
        var sec = Enumerable.Repeat((byte)0xFF, 0x1000).ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(sec, seq);
        BinaryPrimitives.WriteUInt32LittleEndian(sec.AsSpan(28), Crc32(sec.AsSpan(0, 4), 0xFFFFFFFF));
        return sec;
    }

    public static FirmwareMark? FindMark(ReadOnlySpan<byte> data)
    {
        var m = Mark.Match(Encoding.Latin1.GetString(data));
        if (!m.Success) return null;
        return new FirmwareMark(m.Groups[1].Value, m.Groups[2].Value, int.Parse(m.Groups[3].Value, System.Globalization.CultureInfo.InvariantCulture),
            long.Parse(m.Groups[4].Value, System.Globalization.CultureInfo.InvariantCulture), m.Groups[5].Success ? m.Groups[5].Value : "generic");
    }

    public static bool HasSlzbOs(ReadOnlySpan<byte> data) => data.IndexOf("SLZB-OS"u8) >= 0;

    /// <summary>
    /// A full image of your own, checked as the web flasher checks it: a bootloader where this chip starts one, built for this
    /// chip, a partition table at 0x8000, no bigger than the flash, and (a ZIGMon image) its marker for this chip. Null words
    /// when it may be flashed; the marker when it is ZIGMon's.
    /// </summary>
    public static (string? Error, FirmwareMark? Mark) CheckOwn(byte[] u8, string chip, long? flashBytes)
    {
        uint bootAt = BootloaderAt(chip);
        bool hasTable = u8.Length > 0x8020 && u8[0x8000] == 0xAA && u8[0x8001] == 0x50;
        if (u8.Length < 0x8020 || (!hasTable && u8[0] == 0xE9))
            return ("This is an app image only (it starts with the app header, no bootloader and no partition table at 0x8000): over USB it "
                + "would not start. Give the full image - the …-factory.bin, or Arduino's Sketch → Export Compiled Binary …ino.merged.bin - or "
                + "send this one over the air: the gateway's page → Firmware.", null);
        if (u8.Length <= bootAt + 14 || u8[bootAt] != 0xE9)
            return ("No bootloader at 0x" + bootAt.ToString("x") + ", where " + chip + " starts one: this image is not a full image for this chip.", null);
        if (!hasTable) return ("No partition table at 0x8000: this is not a full image to write at 0x0.", null);
        int id = u8[bootAt + 12] | (u8[bootAt + 13] << 8);
        if (ChipIds.TryGetValue(chip, out int want) && id != want)
        {
            string? named = ChipIds.FirstOrDefault(kv => kv.Value == id).Key;
            return ("Built for " + (named ?? "another chip (id " + id + ")") + ", not for this " + chip + ": nothing will be written.", null);
        }
        if (flashBytes is long fb && u8.Length > fb)
            return ("It is " + EspChip.SizeText(u8.Length) + ", bigger than this ESP's flash (" + EspChip.SizeText(fb) + ").", null);
        var mark = FindMark(u8);
        if (mark != null && mark.Chip != chip) return ("A ZIGMon gateway image for " + mark.Chip + ", not for this " + chip + ".", null);
        return (null, mark);
    }

    /// <summary>(as FL_KEEP) What an update over USB writes when the partition table changes: bootloader, table, otadata cleared, app0.</summary>
    public const uint KeepBootEnd = 0x9000, KeepOtadata = 0xE000, KeepOtadataSize = 0x2000, KeepApp = 0x10000;

    /// <summary>
    /// An update over USB that keeps every setting, as the network's: the factory image's app (at 0x10000 in it) into the slot not
    /// running and otadata pointed at it (never over the entry that boots it now); when the image's partition table is not the one
    /// on the ESP, the bootloader, the table and app0 instead with otadata cleared. The settings (NVS) are never written.
    /// </summary>
    public static (IReadOnlyList<FlashFile> Files, string How) SlotPlan(OnIt on, byte[] factory)
    {
        if (factory.Length <= 0x10000 || factory[0x10000] != 0xE9)
            throw new EspException("the image has no program where it should - nothing written");
        var app = factory[0x10000..];
        bool same = factory.Length >= 0x8000 + on.Table.Length && factory.AsSpan(0x8000, on.Table.Length).SequenceEqual(on.Table);
        if (same)
        {
            int to = 1 - on.Slot;
            var part = on.Apps[to];
            if (app.Length > part.Size)
                throw new EspException("the firmware (" + EspChip.SizeText(app.Length) + ") is larger than " + part.Label + " - nothing written");
            uint seq = on.Seq != 0 ? on.Seq + 1 : (uint)to + 1;
            if ((seq - 1) % 2 != to) seq++;
            uint secAt = on.Otadata.Offset + (on.OtaIndex == 0 ? 0x1000u : 0u);
            return (new[] { new FlashFile(part.Offset, app), new FlashFile(secAt, OtaSector(seq)) },
                "into " + part.Label + " at 0x" + part.Offset.ToString("x") + ", otadata sequence " + seq + " at 0x" + secAt.ToString("x"));
        }
        var ota = Enumerable.Repeat((byte)0xFF, (int)KeepOtadataSize).ToArray();
        return (new[] { new FlashFile(0, factory[..(int)KeepBootEnd]), new FlashFile(KeepOtadata, ota), new FlashFile(KeepApp, app) },
            "its partition table changes: bootloader, table and app0 written, otadata cleared (settings kept)");
    }

    // ---- the boards, as the web flasher names them (FL_BOARDS, FL_SLZB) --------------------------------------------------

    public static readonly IReadOnlyDictionary<string, (string Name, string Words)> Boards = new Dictionary<string, (string, string)>
    {
        ["esp32s3/generic"] = ("ESP32-S3 N16R8 board", "A DevKitC-1 or one of its many clones: 16 MB flash, 8 MB octal PSRAM. Wi-Fi, Bluetooth, an RGB LED."),
        ["esp32s3/slzb-06mg26u"] = ("SMLIGHT SLZB-06Mg26U", "Ethernet and the EFR32MG26 radio. This replaces SMLIGHT's SLZB-OS - back it up first if you may want it back."),
        ["esp32s3/slzb-06u"] = ("SMLIGHT SLZB-06U", "Ethernet and the TI CC2652P radio (Z-Stack coordinator or router). This replaces SMLIGHT's SLZB-OS - back it up first if you may want it back."),
        ["esp32c5/generic"] = ("ESP32-C5 N16R8 board", "Wi-Fi 6 on 2.4 and 5 GHz, Bluetooth 5: 16 MB flash, 8 MB PSRAM."),
        ["esp32c5/ws-c5-wifi6-kit"] = ("Waveshare ESP32-C5-WIFI6-KIT", "Its RGB LED (GPIO 27), BOOT button (GPIO 28) and battery sensor (GPIO 6) known."),
        ["esp32/m5stack-core2"] = ("M5Stack Core2", "Its screen with the gateway's pages and the deck's tiles, its speaker and vibration, Bluetooth Classic audio to a speaker."),
        // (Pico) its UF2 goes onto the RP2350's BOOTSEL drive, not over esptool
        ["rp2350/rpi-pico2w"] = ("Raspberry Pi Pico 2 W", "RP2350, 520 KB RAM, 4 MB flash, the CYW43439 for Wi-Fi and Bluetooth (BLE sensors, locks, presence). No display, no second radio, no Wi-Fi sniffer."),
    };

    /// <summary>SMLIGHT's SLZB family of each chip, as ZIGMon fetches SLZB-OS for it.</summary>
    public static readonly IReadOnlyDictionary<string, (string Family, string Name)> Slzb = new Dictionary<string, (string, string)>
    {
        ["esp32s3"] = ("u", "SMLIGHT SLZB-06U / 06Mg26U / 06Mg24U / 06MU / 06p10U"),
        ["esp32"] = ("classic", "SMLIGHT SLZB-06 / 06M / 06p7 / 06p10 / 06Mg24"),
    };

    /// <summary>The board it most likely is (as the web flasher guesses): the one on it, a C5 behind a CH34x the Waveshare kit,
    /// a classic ESP32 the Core2, else the generic build.</summary>
    public static string GuessBoard(string chip, int vid, OnIt? onIt) =>
        onIt != null ? onIt.Board : chip == "esp32c5" && vid == 0x1A86 ? "ws-c5-wifi6-kit" : chip == "esp32" ? "m5stack-core2" : "generic";
}
