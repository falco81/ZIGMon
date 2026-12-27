// The ESP chips ZIGMon's firmware is for, as esptool knows them: how each says what it is (its chip id from
// GET_SECURITY_INFO, or the classic ESP32's magic value at 0x40001000), where its MAC is in the eFuses, its SPI flash
// controller's registers (for the flash's JEDEC id), where its bootloader starts, and (on the ESP's own USB) the
// watchdogs to hold off while the stub runs.
using System;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core.Esp;

public sealed record EspChip(
    string Key,                 // ZIGMon's name: esp32, esp32s3, esp32c5
    string Name,                // as esptool says it: ESP32, ESP32-S3, ESP32-C5
    int? ChipId,                // GET_SECURITY_INFO's chip id (null: the classic ESP32 has no such command)
    uint? Magic,                // the value at 0x40001000 (the classic ESP32's way)
    uint BootloaderAt,          // where the second-stage bootloader starts in flash
    uint SpiBase, uint SpiUsr, uint SpiUsr1, uint SpiUsr2, uint SpiW0, uint SpiMosiDlen, uint SpiMisoDlen,
    uint MacEfuse,              // the first of the two MAC words (esptool's MAC_EFUSE_REG); the classic ESP32: its EFUSE_RD base
    uint? WdtBase,              // the RTC/LP watchdog block (null: nothing to hold off)
    uint WdtConfig0, uint WdtProtect, uint SwdConf, uint SwdProtect)
{
    public const uint MagicAddress = 0x40001000;

    public static readonly EspChip Esp32 = new("esp32", "ESP32", null, 0x00F01D83, 0x1000,
        0x3FF42000, 0x1C, 0x20, 0x24, 0x80, 0x28, 0x2C, 0x3FF5A000, null, 0, 0, 0, 0);
    public static readonly EspChip Esp32S3 = new("esp32s3", "ESP32-S3", 9, 0x00000009, 0x0,
        0x60002000, 0x18, 0x1C, 0x20, 0x58, 0x24, 0x28, 0x60007044, 0x60008000, 0x98, 0xB0, 0xB4, 0xB8);
    public static readonly EspChip Esp32C5 = new("esp32c5", "ESP32-C5", 23, null, 0x2000,
        0x60003000, 0x18, 0x1C, 0x20, 0x58, 0x24, 0x28, 0x600B4844, null, 0, 0, 0, 0);

    public static IReadOnlyList<EspChip> All { get; } = new[] { Esp32, Esp32S3, Esp32C5 };

    /// <summary>The other chips esptool knows by id: named in words, nothing to flash into them.</summary>
    private static readonly Dictionary<int, string> OtherIds = new()
    {
        [2] = "ESP32-S2", [5] = "ESP32-C3", [12] = "ESP32-C2", [13] = "ESP32-C6", [16] = "ESP32-H2", [18] = "ESP32-P4", [20] = "ESP32-C61",
    };

    public static EspChip? ById(int id) => All.FirstOrDefault(c => c.ChipId == id);
    public static EspChip? ByMagic(uint magic) => All.FirstOrDefault(c => c.Magic == magic && c.ChipId is null);
    public static EspChip? ByKey(string? key) => All.FirstOrDefault(c => c.Key == key);
    public static string NameOfId(int id) => ById(id)?.Name ?? (OtherIds.TryGetValue(id, out var n) ? n : "an ESP with chip id " + id);

    /// <summary>The ESP32-S3's and the C5's id in an image header (bytes 12-13 of the bootloader's header), as FL_CHIP_ID.</summary>
    public int ImageChipId => ChipId ?? 0;

    // the SPI flash controller's command bits (esptool's run_spiflash_command)
    internal const uint SpiCmdUsr = 1u << 18, SpiUsrCommand = 1u << 31, SpiUsrMiso = 1u << 28, SpiUsrMosi = 1u << 27;
    internal const uint WdtKey = 0x50D83AA1, SwdKey = 0x8F1D312A, SwdAutoFeed = 1u << 31;

    /// <summary>The flash size the JEDEC id's third byte names (esptool's DETECTED_FLASH_SIZES); null for one it does not.</summary>
    public static long? FlashSizeOfId(uint jedecId)
    {
        int code = (int)((jedecId >> 16) & 0xFF);
        return code switch
        {
            0x12 => 256L << 10, 0x13 => 512L << 10, 0x14 => 1L << 20, 0x15 => 2L << 20, 0x16 => 4L << 20, 0x17 => 8L << 20,
            0x18 => 16L << 20, 0x19 => 32L << 20, 0x1A => 64L << 20, 0x1B => 128L << 20, 0x1C => 256L << 20,
            0x20 => 64L << 20, 0x21 => 128L << 20, 0x22 => 256L << 20, 0x32 => 256L << 10, 0x33 => 512L << 10,
            0x34 => 1L << 20, 0x35 => 2L << 20, 0x36 => 4L << 20, 0x37 => 8L << 20, 0x38 => 16L << 20, 0x39 => 32L << 20, 0x3A => 64L << 20,
            _ => null,
        };
    }

    /// <summary>The flash size a bootloader header's byte 3 says (its high nibble), as the web flasher reads it.</summary>
    public static long? FlashSizeOfHeader(byte b3)
    {
        int n = b3 >> 4;
        return n <= 7 ? (1L << 20) << n : null;
    }

    public static string SizeText(long bytes) =>
        bytes >= 1L << 20 ? (bytes >> 20) + " MB" : bytes >= 1024 ? (bytes >> 10) + " KB" : bytes + " B";

    /// <summary>The MAC from the two eFuse words, as esptool forms it.</summary>
    public string MacFrom(uint w0, uint w1)
    {
        // esptool: struct.pack('>II', high, low)[2:] - the classic ESP32's high word EFUSE_RD(2), low EFUSE_RD(1);
        // the S3's and C5's high MAC_EFUSE_REG + 4, low MAC_EFUSE_REG (the first two bytes are a CRC, dropped)
        Span<byte> b = stackalloc byte[8];
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(b, w1);
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(b[4..], w0);
        return string.Join(":", b[2..].ToArray().Select(x => x.ToString("x2", System.Globalization.CultureInfo.InvariantCulture)));
    }

    /// <summary>The addresses of the two MAC words, (first, second) for <see cref="MacFrom"/>.</summary>
    public (uint W0, uint W1) MacAddresses => Key == "esp32" ? (MacEfuse + 4, MacEfuse + 8) : (MacEfuse, MacEfuse + 4);
}
