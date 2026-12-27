// (1.12.1, ZIGMon 5.93.1) The ESP's ROM bootloader and esptool's stub flasher, spoken over a serial port - what the web
// flasher does with esptool.js, here for the desktop app. Into the bootloader by the DTR/RTS reset (the classic bridge
// sequence, or the ESP's own USB-Serial/JTAG one), or with no reset for a chip held there by its BOOT button; SYNC; what
// the chip is (GET_SECURITY_INFO's chip id, or the classic ESP32's magic value), its MAC, the stub flasher loaded into its
// RAM (the same stubs esptool.js carries, Esp/Stubs/*.json), a faster baud rate, the flash's JEDEC id and size; then
// reading the flash (a backup), erasing it, writing images compressed (FLASH_DEFL_*) with each checked by the MD5 the
// stub computes over what it wrote, and a hard reset into the new firmware. The ROM bootloader itself is never written.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;

namespace ZigmonNotifier.Core.Esp;

public sealed class EspException : Exception
{
    public EspException(string message) : base(message) { }
}

/// <summary>An image and where it goes in flash.</summary>
public sealed record FlashFile(uint Address, byte[] Data);

/// <summary>How far a write or a read is: the file (0-based), bytes of it done, its size.</summary>
public readonly record struct FlashProgress(int File, int Files, long Done, long Total, string Phase)
{
    public double Fraction => Files <= 0 ? 0 : Math.Clamp((File + (Total <= 0 ? 0 : (double)Done / Total)) / Files, 0, 1);
}

public enum ResetMode { Classic, UsbJtag, None }

public sealed class EspLoader
{
    // the ROM's and the stub's commands (esptool's ESP_* opcodes)
    internal const byte OpMemBegin = 0x05, OpMemEnd = 0x06, OpMemData = 0x07, OpSync = 0x08, OpWriteReg = 0x09, OpReadReg = 0x0A,
        OpSpiSetParams = 0x0B, OpSpiAttach = 0x0D, OpChangeBaud = 0x0F, OpDeflBegin = 0x10, OpDeflData = 0x11, OpDeflEnd = 0x12,
        OpMd5 = 0x13, OpSecurityInfo = 0x14, OpEraseFlash = 0xD0, OpEraseRegion = 0xD1, OpReadFlash = 0xD2;
    internal const int RamBlock = 0x1800, FlashWriteSize = 0x4000, SectorSize = 0x1000;
    public const int RomBaud = 115200;

    private readonly ISerialLink _port;
    private readonly SlipReader _rx = new();
    private readonly byte[] _buf = new byte[8192];
    private readonly Action<string> _log;

    /// <summary>Waits (milliseconds); the tests give one that only counts.</summary>
    public Action<int> Sleep { get; init; } = ms => Thread.Sleep(ms);

    public EspLoader(ISerialLink port, Action<string>? log = null)
    {
        _port = port ?? throw new ArgumentNullException(nameof(port));
        _log = log ?? (_ => { });
    }

    public bool IsStub { get; private set; }
    public EspChip? Chip { get; private set; }
    /// <summary>What the chip said it is, in words, also when ZIGMon has nothing for it ("ESP32-C3").</summary>
    public string ChipName { get; private set; } = "";
    public string Mac { get; private set; } = "";
    public uint FlashId { get; private set; }
    public long? FlashSize { get; private set; }
    /// <summary>Text the chip printed before the bootloader answered (its boot line says why it started).</summary>
    public string BootText { get; private set; } = "";

    // ---- packets ------------------------------------------------------------------------------------------------

    internal static byte Checksum(ReadOnlySpan<byte> data)
    {
        byte c = 0xEF;
        foreach (byte b in data) c ^= b;
        return c;
    }

    private static byte[] Words(params uint[] w)
    {
        var b = new byte[w.Length * 4];
        for (int i = 0; i < w.Length; i++) BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(i * 4), w[i]);
        return b;
    }

    private void Send(byte op, ReadOnlySpan<byte> data, uint chk)
    {
        var p = new byte[8 + data.Length];
        p[0] = 0x00;
        p[1] = op;
        BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(2), (ushort)data.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(p.AsSpan(4), chk);
        data.CopyTo(p.AsSpan(8));
        _port.Write(Slip.Encode(p));
    }

    /// <summary>The next SLIP packet, or null when none came in <paramref name="timeoutMs"/>.</summary>
    internal byte[]? ReadPacket(int timeoutMs)
    {
        long until = Environment.TickCount64 + Math.Max(1, timeoutMs);
        while (true)
        {
            if (_rx.TryTake(out var p)) return p;
            int left = (int)Math.Max(0, until - Environment.TickCount64);
            int n = _port.Read(_buf, Math.Min(left, 100));
            if (n > 0) _rx.Feed(_buf.AsSpan(0, n));
            else if (left == 0) return null;
        }
    }

    /// <summary>One command and its answer: (value, data without the status bytes). Throws in words on an error status.</summary>
    internal (uint Value, byte[] Data) Command(byte op, ReadOnlySpan<byte> data, uint chk = 0, int timeoutMs = 3000, string what = "")
    {
        Send(op, data, chk);
        long until = Environment.TickCount64 + timeoutMs;
        for (int tries = 0; tries < 100; tries++)
        {
            int left = (int)Math.Max(1, until - Environment.TickCount64);
            var p = ReadPacket(left);
            if (p == null) break;
            if (p.Length < 8 || p[0] != 0x01 || p[1] != op) continue;        // another command's late answer, or noise
            int len = BinaryPrimitives.ReadUInt16LittleEndian(p.AsSpan(2));
            uint val = BinaryPrimitives.ReadUInt32LittleEndian(p.AsSpan(4));
            var body = p.AsSpan(8, Math.Min(len, p.Length - 8)).ToArray();
            int st = IsStub ? 2 : 4;
            if (body.Length < st) st = Math.Min(2, body.Length);
            if (st > 0 && body[body.Length - st] != 0)
                throw new EspException((what.Length > 0 ? what : "command 0x" + op.ToString("x2")) + " refused by the ESP (error 0x"
                    + (body.Length - st + 1 < body.Length ? body[body.Length - st + 1] : 0).ToString("x2") + ")");
            return (val, body[..^st]);
        }
        throw new EspException((what.Length > 0 ? what : "command 0x" + op.ToString("x2")) + ": no answer from the ESP");
    }

    // ---- into the bootloader -------------------------------------------------------------------------------------

    /// <summary>esptool's resets. DTR is set again after RTS: Windows' usbser.sys sends the line state only then.</summary>
    internal void Reset(ResetMode mode, int holdMs)
    {
        void Rts(bool v) { _port.Rts = v; _port.Dtr = _port.Dtr; }
        switch (mode)
        {
            case ResetMode.Classic:
                _port.Dtr = false; Rts(true);          // IO0 high, EN low: in reset
                Sleep(100);
                _port.Dtr = true; Rts(false);          // IO0 low, EN high: starts into the bootloader
                Sleep(holdMs);
                _port.Dtr = false;                     // IO0 let go
                break;
            case ResetMode.UsbJtag:
                Rts(false); _port.Dtr = false;
                Sleep(100);
                _port.Dtr = true; Rts(false);
                Sleep(100);
                Rts(true); _port.Dtr = false; Rts(true);
                Sleep(100);
                _port.Dtr = false; Rts(false);
                break;
        }
    }

    internal bool Sync()
    {
        var data = new byte[36];
        data[0] = 0x07; data[1] = 0x07; data[2] = 0x12; data[3] = 0x20;
        for (int i = 4; i < 36; i++) data[i] = 0x55;
        for (int i = 0; i < 5; i++)
        {
            try
            {
                Command(OpSync, data, 0, 150, "sync");
                // the ROM answers a SYNC several times: the extra answers are drained
                while (ReadPacket(80) != null) { }
                return true;
            }
            catch (EspException) { }
        }
        return false;
    }

    /// <summary>
    /// Into the bootloader and talking: the reset for the port (the ESP's own USB, or a bridge: a short and a long hold),
    /// then once more without one - for a chip held in its bootloader by BOOT (an old DevKit whose auto-reset does not
    /// catch it). Throws in words when nothing answers.
    /// </summary>
    public void Connect(bool usbJtag, CancellationToken ct = default)
    {
        var tries = usbJtag
            ? new[] { (ResetMode.UsbJtag, 0), (ResetMode.UsbJtag, 0), (ResetMode.None, 0) }
            : new[] { (ResetMode.Classic, 50), (ResetMode.Classic, 550), (ResetMode.None, 0) };
        _port.BaudRate = RomBaud;
        foreach (var (mode, hold) in tries)
        {
            ct.ThrowIfCancellationRequested();
            _log(mode == ResetMode.None ? "asking without a reset (a chip held in its bootloader by BOOT answers now)"
                                        : "resetting it into its bootloader (" + (mode == ResetMode.UsbJtag ? "USB-Serial/JTAG" : "DTR/RTS, " + hold + " ms") + ")");
            Reset(mode, hold);
            Sleep(mode == ResetMode.None ? 10 : 50);
            _port.DiscardInput();
            if (Sync())
            {
                BootText = _rx.TakeText();
                return;
            }
        }
        throw new EspException("It did not answer as an ESP in its bootloader. Hold BOOT down, press and let go of RESET (EN), keep BOOT "
            + "down and try again - let go of BOOT once it starts talking. An old DevKit with a CP2102 often needs this.");
    }

    // ---- what it is ----------------------------------------------------------------------------------------------

    public uint ReadReg(uint addr) => Command(OpReadReg, Words(addr), 0, 3000, "read register").Value;

    public void WriteReg(uint addr, uint value, uint mask = 0xFFFFFFFF, uint delayUs = 0) =>
        Command(OpWriteReg, Words(addr, value, mask, delayUs), 0, 3000, "write register");

    /// <summary>What chip it is, its MAC; on its own USB, the S3's watchdogs held off (as esptool does) so the stub is not reset.</summary>
    public void Detect(bool usbJtag)
    {
        Chip = null;
        try
        {
            var (_, d) = Command(OpSecurityInfo, ReadOnlySpan<byte>.Empty, 0, 2000, "security info");
            if (d.Length >= 20)
            {
                int id = (int)BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(12));
                Chip = EspChip.ById(id);
                ChipName = EspChip.NameOfId(id);
            }
        }
        catch (EspException)
        {
            // the classic ESP32's ROM has no GET_SECURITY_INFO: its magic value says it
        }
        if (Chip == null && ChipName.Length == 0)
        {
            uint magic = ReadReg(EspChip.MagicAddress);
            Chip = EspChip.ByMagic(magic);
            ChipName = Chip?.Name ?? "an unknown ESP (magic 0x" + magic.ToString("x8") + ")";
        }
        if (Chip == null) return;
        try
        {
            var (a0, a1) = Chip.MacAddresses;
            Mac = Chip.MacFrom(ReadReg(a0), ReadReg(a1));
        }
        catch (EspException) { Mac = ""; }
        if (usbJtag && Chip.WdtBase is uint wb)
        {
            try
            {
                WriteReg(wb + Chip.WdtProtect, EspChip.WdtKey);
                WriteReg(wb + Chip.WdtConfig0, 0);
                WriteReg(wb + Chip.WdtProtect, 0);
                WriteReg(wb + Chip.SwdProtect, EspChip.SwdKey);
                WriteReg(wb + Chip.SwdConf, ReadReg(wb + Chip.SwdConf) | EspChip.SwdAutoFeed);
                WriteReg(wb + Chip.SwdProtect, 0);
            }
            catch (EspException e) { _log("the watchdogs were not held off: " + e.Message); }
        }
    }

    // ---- the stub flasher ----------------------------------------------------------------------------------------

    public sealed record Stub(uint Entry, uint TextStart, byte[] Text, uint DataStart, byte[] Data);

    /// <summary>esptool's stub flasher for the chip, from the copies esptool.js carries (Esp/Stubs/*.json, embedded).</summary>
    public static Stub StubFor(EspChip chip)
    {
        var asm = typeof(EspLoader).Assembly;
        string name = asm.GetManifestResourceNames().FirstOrDefault(n => n.EndsWith(".Esp.Stubs." + chip.Key + ".json", StringComparison.Ordinal))
            ?? throw new EspException("no stub flasher for " + chip.Name + " in this build");
        using var s = asm.GetManifestResourceStream(name)!;
        using var doc = JsonDocument.Parse(s);
        var r = doc.RootElement;
        return new Stub(r.GetProperty("entry").GetUInt32(), r.GetProperty("text_start").GetUInt32(),
            Convert.FromBase64String(r.GetProperty("text").GetString() ?? ""), r.GetProperty("data_start").GetUInt32(),
            Convert.FromBase64String(r.GetProperty("data").GetString() ?? ""));
    }

    /// <summary>The stub into its RAM and started; it says "OHAI" when it runs.</summary>
    public void RunStub(Stub? stub = null)
    {
        if (Chip == null) throw new EspException("ZIGMon's firmware is not for " + ChipName + ": nothing to load into it");
        stub ??= StubFor(Chip);
        foreach (var (start, bytes) in new[] { (stub.TextStart, stub.Text), (stub.DataStart, stub.Data) })
        {
            if (bytes.Length == 0) continue;
            int blocks = (bytes.Length + RamBlock - 1) / RamBlock;
            Command(OpMemBegin, Words((uint)bytes.Length, (uint)blocks, RamBlock, start), 0, 3000, "load the stub");
            for (int seq = 0; seq < blocks; seq++)
            {
                var block = bytes.AsSpan(seq * RamBlock, Math.Min(RamBlock, bytes.Length - seq * RamBlock));
                var pkt = new byte[16 + block.Length];
                Words((uint)block.Length, (uint)seq, 0, 0).CopyTo(pkt, 0);
                block.CopyTo(pkt.AsSpan(16));
                Command(OpMemData, pkt, Checksum(block), 3000, "load the stub");
            }
        }
        try { Command(OpMemEnd, Words(0, stub.Entry), 0, 500, "start the stub"); }
        catch (EspException) { /* the ROM may jump before its answer is out */ }
        long until = Environment.TickCount64 + 3000;
        while (Environment.TickCount64 < until)
        {
            var p = ReadPacket(500);
            if (p != null && p.Length == 4 && p[0] == (byte)'O' && p[1] == (byte)'H' && p[2] == (byte)'A' && p[3] == (byte)'I')
            {
                IsStub = true;
                _log("the stub flasher runs");
                return;
            }
        }
        throw new EspException("the stub flasher did not start");
    }

    /// <summary>A faster baud rate (the stub's CHANGE_BAUDRATE); kept at 115200 when the chip does not take it.</summary>
    public void ChangeBaud(int baud)
    {
        if (baud <= _port.BaudRate) return;
        Command(OpChangeBaud, Words((uint)baud, IsStub ? (uint)_port.BaudRate : 0), 0, 3000, "change baud");
        _port.BaudRate = baud;
        Sleep(50);
        _port.DiscardInput();
        _log("talking at " + baud + " baud");
    }

    // ---- the flash -----------------------------------------------------------------------------------------------

    /// <summary>esptool's run_spiflash_command: one SPI flash command through the chip's SPI controller registers.</summary>
    internal uint SpiFlashCommand(byte cmd, int readBits)
    {
        var c = Chip ?? throw new EspException("no chip");
        uint b = c.SpiBase, usrReg = b + c.SpiUsr, usr2Reg = b + c.SpiUsr2, w0 = b + c.SpiW0;
        uint oldUsr = ReadReg(usrReg), oldUsr2 = ReadReg(usr2Reg);
        uint flags = EspChip.SpiUsrCommand | (readBits > 0 ? EspChip.SpiUsrMiso : 0);
        if (readBits > 0) WriteReg(b + c.SpiMisoDlen, (uint)readBits - 1);
        WriteReg(usrReg, flags);
        WriteReg(usr2Reg, (7u << 28) | cmd);
        WriteReg(w0, 0);
        WriteReg(b, EspChip.SpiCmdUsr);
        for (int i = 0; i < 10; i++)
            if ((ReadReg(b) & EspChip.SpiCmdUsr) == 0) break;
        uint status = ReadReg(w0);
        WriteReg(usrReg, oldUsr);
        WriteReg(usr2Reg, oldUsr2);
        return status;
    }

    /// <summary>The flash attached, its JEDEC id read and its size from it; the stub told that size.</summary>
    public void DetectFlash()
    {
        Command(OpSpiAttach, IsStub ? Words(0) : Words(0, 0), 0, 3000, "attach the flash");
        try
        {
            FlashId = SpiFlashCommand(0x9F, 24);
            FlashSize = EspChip.FlashSizeOfId(FlashId);
        }
        catch (EspException e) { _log("the flash's id was not read: " + e.Message); }
        if (FlashSize is long sz) SetFlashSize(sz);
    }

    public void SetFlashSize(long bytes)
    {
        FlashSize = bytes;
        Command(OpSpiSetParams, Words(0, (uint)bytes, 64 * 1024, SectorSize, 256, 0xFFFF), 0, 3000, "set the flash size");
    }

    /// <summary>The flash read back (the stub's READ_FLASH: 4 KB blocks, each acknowledged), checked against its MD5.</summary>
    public byte[] ReadFlash(uint offset, int length, IProgress<FlashProgress>? progress = null, CancellationToken ct = default)
    {
        if (!IsStub) throw new EspException("reading the flash needs the stub flasher");
        if (length <= 0) return Array.Empty<byte>();
        Command(OpReadFlash, Words(offset, (uint)length, SectorSize, 64), 0, 3000, "read the flash");
        var data = new MemoryStream(length);
        while (data.Length < length)
        {
            ct.ThrowIfCancellationRequested();
            var p = ReadPacket(5000) ?? throw new EspException("the flash read stopped at " + data.Length + " of " + length + " bytes");
            data.Write(p);
            if (data.Length < length && p.Length < SectorSize)
                throw new EspException("the flash read gave a short block (" + p.Length + " bytes) at " + data.Length);
            var ack = new byte[4];
            BinaryPrimitives.WriteUInt32LittleEndian(ack, (uint)data.Length);
            _port.Write(Slip.Encode(ack));
            progress?.Report(new FlashProgress(0, 1, data.Length, length, "read"));
        }
        var digest = ReadPacket(5000);
        var bytes = data.ToArray();
        if (bytes.Length > length) bytes = bytes[..length];
        if (digest == null || digest.Length != 16 || !digest.AsSpan().SequenceEqual(MD5.HashData(bytes)))
            throw new EspException("what was read does not match the MD5 the ESP computed - read it again");
        return bytes;
    }

    public void EraseAll()
    {
        if (!IsStub) throw new EspException("erasing the whole flash needs the stub flasher");
        Command(OpEraseFlash, ReadOnlySpan<byte>.Empty, 0, 180_000, "erase the flash");
    }

    /// <summary>Every file written compressed and checked by the MD5 the stub computes over the flash it wrote.</summary>
    public void WriteFlash(IReadOnlyList<FlashFile> files, bool eraseAll, IProgress<FlashProgress>? progress = null, CancellationToken ct = default)
    {
        if (!IsStub) throw new EspException("writing needs the stub flasher");
        if (eraseAll)
        {
            progress?.Report(new FlashProgress(0, files.Count, 0, 1, "erase"));
            EraseAll();
        }
        for (int i = 0; i < files.Count; i++)
        {
            var f = files[i];
            if (FlashSize is long fs && f.Address + (long)f.Data.Length > fs)
                throw new EspException("the image (" + EspChip.SizeText(f.Data.Length) + " at 0x" + f.Address.ToString("x") + ") does not fit its "
                    + EspChip.SizeText(fs) + " flash - nothing more written");
            byte[] z = Deflate(f.Data);
            int blocks = (z.Length + FlashWriteSize - 1) / FlashWriteSize;
            int eraseMs = Math.Max(3000, (int)(30_000L * f.Data.Length / (1 << 20)));
            Command(OpDeflBegin, Words((uint)f.Data.Length, (uint)blocks, FlashWriteSize, f.Address), 0, eraseMs, "start writing");
            for (int seq = 0; seq < blocks; seq++)
            {
                ct.ThrowIfCancellationRequested();
                var block = z.AsSpan(seq * FlashWriteSize, Math.Min(FlashWriteSize, z.Length - seq * FlashWriteSize));
                var pkt = new byte[16 + block.Length];
                Words((uint)block.Length, (uint)seq, 0, 0).CopyTo(pkt, 0);
                block.CopyTo(pkt.AsSpan(16));
                Command(OpDeflData, pkt, Checksum(block), 20_000, "write block " + (seq + 1) + " of " + blocks);
                progress?.Report(new FlashProgress(i, files.Count, (long)f.Data.Length * (seq + 1) / blocks, f.Data.Length, "write"));
            }
            progress?.Report(new FlashProgress(i, files.Count, f.Data.Length, f.Data.Length, "verify"));
            var (_, md5) = Command(OpMd5, Words(f.Address, (uint)f.Data.Length, 0, 0), 0,
                Math.Max(5000, (int)(8000L * f.Data.Length / (1 << 20))), "check what was written");
            byte[] want = MD5.HashData(f.Data);
            bool same = md5.Length >= 16 && md5.AsSpan(0, 16).SequenceEqual(want)
                || md5.Length >= 32 && System.Text.Encoding.ASCII.GetString(md5, 0, 32) == Convert.ToHexStringLower(want);
            if (!same) throw new EspException("the flash at 0x" + f.Address.ToString("x") + " does not read back as written (MD5) - try again");
            _log("written and verified: " + EspChip.SizeText(f.Data.Length) + " at 0x" + f.Address.ToString("x"));
        }
    }

    internal static byte[] Deflate(byte[] data)
    {
        var o = new MemoryStream();
        using (var z = new ZLibStream(o, CompressionLevel.SmallestSize, leaveOpen: true)) z.Write(data);
        return o.ToArray();
    }

    /// <summary>Out of the bootloader, into the firmware: EN pulled low a moment over RTS.</summary>
    public void HardReset()
    {
        _port.Dtr = false;
        _port.Rts = true; _port.Dtr = _port.Dtr;
        Sleep(120);
        _port.Rts = false; _port.Dtr = _port.Dtr;
        Sleep(50);
        IsStub = false;
    }
}
