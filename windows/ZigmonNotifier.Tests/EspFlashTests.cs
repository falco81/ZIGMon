// (1.12.1) Flash an ESP and Set up over USB from the desktop app, against a fake serial port that answers as an ESP's ROM
// bootloader, esptool's stub flasher and a ZIGMon gateway's console: SLIP framing, commands and their status bytes, the
// reset sequences, chip detection (security info, the classic ESP32's magic), the MAC, the stub loaded, the flash's JEDEC id,
// a compressed write checked by MD5 (and a corrupted one caught), the flash read back for a backup, what is on it (ZIGMon's
// marker in the slot otadata boots, SLZB-OS), the update over USB into the other slot, an image of your own checked, the
// signed firmware.json and the factory image checked against it, and the set-up form applied on the console.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ZigmonNotifier.Core;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Tests;

/// <summary>An ESP behind a serial port: its ROM bootloader, the stub once loaded, and its flash.</summary>
internal sealed class FakeEsp : ISerialLink
{
    public readonly EspChip Chip;
    public readonly byte[] Flash;
    public readonly string BootMode;          // classic, jtag, button (held in its bootloader by BOOT)
    public bool InBootloader, Stub;
    public bool CorruptWrites;                // writes one byte wrong: the MD5 must catch it
    public readonly List<string> Log = new();
    public readonly List<(bool Dtr, bool Rts)> Lines = new();
    private readonly Queue<byte> _out = new();
    private readonly SlipReader _in = new();
    private bool _dtr, _rts;
    private int _baud = 115200;
    private uint _spiUsr, _spiUsr2, _spiW0, _spiCmd;
    private MemoryStream? _defl;
    private uint _deflAt, _deflSize;
    private bool _reading;
    private readonly Dictionary<uint, uint> _regs = new();

    public FakeEsp(EspChip chip, string bootMode = "classic", int flashMb = 16)
    {
        Chip = chip;
        BootMode = bootMode;
        Flash = Enumerable.Repeat((byte)0xFF, flashMb << 20).ToArray();
        InBootloader = bootMode == "button";
    }

    public int BaudRate { get => _baud; set { _baud = value; Log.Add("baud " + value); } }
    public bool Dtr { get => _dtr; set { _dtr = value; Line(); } }
    public bool Rts
    {
        get => _rts;
        set
        {
            bool was = _rts;
            _rts = value;
            Line();
            if (was && !value)
            {
                // EN let go: the chip starts - into its bootloader when IO0 is held low, or by its own USB's sequence
                bool jtagSeq = Lines.Count >= 3 && Lines.Skip(Math.Max(0, Lines.Count - 8)).Any(l => l.Dtr && !l.Rts)
                    && Lines.Skip(Math.Max(0, Lines.Count - 4)).Any(l => !l.Dtr && l.Rts);
                InBootloader = BootMode == "button" || (BootMode == "classic" && _dtr) || (BootMode == "jtag" && jtagSeq);
                Stub = false;
                _out.Clear();
                if (!InBootloader) Emit(Encoding.ASCII.GetBytes("rst:0x1 (POWERON_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)\r\n"));
                else Emit(Encoding.ASCII.GetBytes("rst:0x1 (POWERON_RESET),boot:0x3 (DOWNLOAD(USB/UART0))\r\nwaiting for download\r\n"));
            }
        }
    }
    private void Line() { if (Lines.Count == 0 || Lines[^1] != (_dtr, _rts)) Lines.Add((_dtr, _rts)); }

    public void Write(ReadOnlySpan<byte> data)
    {
        _in.Feed(data);
        while (_in.TryTake(out var p)) Handle(p);
    }

    public int Read(Span<byte> buffer, int timeoutMs)
    {
        if (_out.Count == 0) { System.Threading.Thread.Sleep(Math.Min(timeoutMs, 2)); return 0; }
        int n = 0;
        while (n < buffer.Length && _out.Count > 0) buffer[n++] = _out.Dequeue();
        return n;
    }

    public void DiscardInput() => _out.Clear();
    public void Dispose() { }

    private void Emit(ReadOnlySpan<byte> raw) { foreach (byte b in raw) _out.Enqueue(b); }
    private void Frame(ReadOnlySpan<byte> pkt) => Emit(Slip.Encode(pkt));

    private void Reply(byte op, uint value, byte[] data, bool fail = false, byte err = 0x05)
    {
        int st = Stub ? 2 : 4;
        var body = new byte[data.Length + st];
        data.CopyTo(body, 0);
        if (fail) { body[data.Length] = 1; body[data.Length + 1] = err; }
        var p = new byte[8 + body.Length];
        p[0] = 0x01; p[1] = op;
        BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(2), (ushort)body.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(p.AsSpan(4), value);
        body.CopyTo(p, 8);
        Frame(p);
    }

    private static uint W(byte[] d, int i) => BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(i * 4));

    private void Handle(byte[] p)
    {
        if (_reading && p.Length == 4) return;                   // the host's acknowledgement of a read block
        if (!InBootloader || p.Length < 8 || p[0] != 0x00) return;
        byte op = p[1];
        int len = BinaryPrimitives.ReadUInt16LittleEndian(p.AsSpan(2));
        uint chk = BinaryPrimitives.ReadUInt32LittleEndian(p.AsSpan(4));
        var d = p.AsSpan(8, len).ToArray();
        Log.Add("op 0x" + op.ToString("x2"));
        switch (op)
        {
            case EspLoader.OpSync:
                for (int i = 0; i < 3; i++) Reply(op, 0, Array.Empty<byte>());
                break;
            case EspLoader.OpReadReg: Reply(op, ReadReg(W(d, 0)), Array.Empty<byte>()); break;
            case EspLoader.OpWriteReg: WriteReg(W(d, 0), W(d, 1)); Reply(op, 0, Array.Empty<byte>()); break;
            case EspLoader.OpSecurityInfo:
                if (Chip.ChipId is int id)
                {
                    var si = new byte[20];
                    BinaryPrimitives.WriteUInt32LittleEndian(si.AsSpan(12), (uint)id);
                    Reply(op, 0, si);
                }
                else Reply(op, 0, Array.Empty<byte>(), fail: true);
                break;
            case EspLoader.OpMemBegin: case EspLoader.OpMemData: Reply(op, 0, Array.Empty<byte>()); break;
            case EspLoader.OpMemEnd:
                Reply(op, 0, Array.Empty<byte>());
                Stub = true;
                Frame("OHAI"u8);
                break;
            case EspLoader.OpChangeBaud: Reply(op, 0, Array.Empty<byte>()); break;
            case EspLoader.OpSpiAttach: case EspLoader.OpSpiSetParams: Reply(op, 0, Array.Empty<byte>()); break;
            case EspLoader.OpEraseFlash:
                Array.Fill(Flash, (byte)0xFF);
                Reply(op, 0, Array.Empty<byte>());
                break;
            case EspLoader.OpDeflBegin:
                _deflSize = W(d, 0); _deflAt = W(d, 3); _defl = new MemoryStream();
                Reply(op, 0, Array.Empty<byte>());
                break;
            case EspLoader.OpDeflData:
            {
                var block = d.AsSpan(16, (int)W(d, 0));
                if (EspLoader.Checksum(block) != chk) { Reply(op, 0, Array.Empty<byte>(), fail: true, err: 0x07); break; }
                _defl!.Write(block);
                Reply(op, 0, Array.Empty<byte>());
                break;
            }
            case EspLoader.OpMd5:
            {
                if (_defl != null)
                {
                    using var z = new ZLibStream(new MemoryStream(_defl.ToArray()), CompressionMode.Decompress);
                    var plain = new MemoryStream();
                    z.CopyTo(plain);
                    var bytes = plain.ToArray();
                    if (CorruptWrites && bytes.Length > 10) bytes[10] ^= 0x5A;
                    Array.Copy(bytes, 0, Flash, _deflAt, Math.Min(bytes.Length, (int)_deflSize));
                    _defl = null;
                }
                uint at = W(d, 0), size = W(d, 1);
                Reply(op, 0, MD5.HashData(Flash.AsSpan((int)at, (int)size)));
                break;
            }
            case EspLoader.OpReadFlash:
            {
                uint at = W(d, 0), size = W(d, 1), sec = W(d, 2);
                Reply(op, 0, Array.Empty<byte>());
                _reading = true;
                for (uint o = 0; o < size; o += sec) Frame(Flash.AsSpan((int)(at + o), (int)Math.Min(sec, size - o)));
                Frame(MD5.HashData(Flash.AsSpan((int)at, (int)size)));
                break;
            }
            default:
                Reply(op, 0, Array.Empty<byte>(), fail: true);
                break;
        }
    }

    private uint ReadReg(uint a)
    {
        if (a == EspChip.MagicAddress) return Chip.Magic ?? 0xDEADBEEF;
        var (m0, m1) = Chip.MacAddresses;
        if (a == m0) return 0x33445566;                         // the low word: the MAC's last four bytes
        if (a == m1) return 0x00001122;                         // the high word: a CRC (dropped) and its first two
        uint b = Chip.SpiBase;
        if (a == b + Chip.SpiUsr) return _spiUsr;
        if (a == b + Chip.SpiUsr2) return _spiUsr2;
        if (a == b + Chip.SpiW0) return _spiW0;
        if (a == b) return _spiCmd;
        return _regs.TryGetValue(a, out var v) ? v : 0;
    }

    private void WriteReg(uint a, uint v)
    {
        uint b = Chip.SpiBase;
        if (a == b + Chip.SpiUsr) _spiUsr = v;
        else if (a == b + Chip.SpiUsr2) _spiUsr2 = v;
        else if (a == b + Chip.SpiW0) _spiW0 = v;
        else if (a == b)
        {
            // a user command: 0x9F answers the JEDEC id - a 16 MB flash (0x18), done at once
            if ((v & (1u << 18)) != 0 && (_spiUsr2 & 0xFF) == 0x9F) _spiW0 = 0x001840EF;
            _spiCmd = 0;
        }
        else _regs[a] = v;
    }
}

public class EspFlashTests {
  static EspLoader Loader(FakeEsp esp, List<string>? log = null) => new(esp, s => log?.Add(s)) { Sleep = _ => { } };

  static EspLoader Connected(FakeEsp esp, List<string>? log = null) {
    var l = Loader(esp, log);
    l.Connect(esp.BootMode == "jtag");
    l.Detect(esp.BootMode == "jtag");
    l.RunStub();
    l.ChangeBaud(460800);
    l.DetectFlash();
    return l;
  }

  [Fact] public void SlipEscapesAndFramesBothWays() {
    var raw = new byte[] { 1, 0xC0, 2, 0xDB, 3 };
    var enc = Slip.Encode(raw);
    Assert.Equal(new byte[] { 0xC0, 1, 0xDB, 0xDC, 2, 0xDB, 0xDD, 3, 0xC0 }, enc);
    var r = new SlipReader();
    r.Feed(Encoding.ASCII.GetBytes("boot text"));
    r.Feed(enc.AsSpan(0, 4));
    Assert.False(r.TryTake(out _));
    r.Feed(enc.AsSpan(4));
    Assert.True(r.TryTake(out var back));
    Assert.Equal(raw, back);
    Assert.Equal("boot text", r.TakeText());
  }

  [Fact] public void ChecksumIsEspressifs() {
    Assert.Equal(0xEF, EspLoader.Checksum(ReadOnlySpan<byte>.Empty));
    Assert.Equal((byte)(0xEF ^ 0x01 ^ 0x02), EspLoader.Checksum(new byte[] { 1, 2 }));
  }

  [Theory]
  [InlineData("esp32s3", "classic")]
  [InlineData("esp32s3", "jtag")]
  [InlineData("esp32c5", "classic")]
  [InlineData("esp32", "classic")]
  [InlineData("esp32", "button")]
  public void ConnectsDetectsAndLoadsTheStub(string key, string boot) {
    var chip = EspChip.ByKey(key)!;
    var esp = new FakeEsp(chip, boot);
    var log = new List<string>();
    var l = Connected(esp, log);
    Assert.Same(chip, l.Chip);
    Assert.Equal(chip.Name, l.ChipName);
    Assert.Equal("11:22:33:44:55:66", l.Mac);
    Assert.True(l.IsStub && esp.Stub);
    Assert.Equal(16L << 20, l.FlashSize);
    Assert.Equal(460800, esp.BaudRate);
    // the reset for the port: the ESP's own USB its own sequence, a bridge DTR/RTS - and a held chip answers without one
    if (boot == "jtag") Assert.Contains(log, x => x.Contains("USB-Serial/JTAG"));
    if (boot == "classic") Assert.Contains(log, x => x.Contains("DTR/RTS"));
  }

  [Fact] public void TheClassicEsp32IsToldByItsMagicTheOthersByTheirId() {
    var l = Loader(new FakeEsp(EspChip.Esp32));
    l.Connect(false);
    l.Detect(false);
    Assert.Same(EspChip.Esp32, l.Chip);
    var s3 = new FakeEsp(EspChip.Esp32S3);
    var l3 = Loader(s3);
    l3.Connect(false);
    l3.Detect(false);
    Assert.Same(EspChip.Esp32S3, l3.Chip);
    Assert.DoesNotContain("op 0x0a", s3.Log.Take(s3.Log.IndexOf("op 0x14") + 1));   // the S3 asked by id first, not by magic
  }

  [Fact] public void NothingInItsBootloaderIsSaidInWords() {
    var esp = new FakeEsp(EspChip.Esp32S3, "none");       // its reset lines reach nothing, and BOOT is not held
    var l = Loader(esp);
    var e = Assert.Throws<EspException>(() => l.Connect(false));
    Assert.Contains("Hold BOOT", e.Message);
  }

  [Fact] public void AWriteIsCompressedAndVerifiedByMd5() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    var l = Connected(esp);
    var img = new byte[300_000];
    new Random(7).NextBytes(img.AsSpan(0, 100_000));       // part random, part repeated: compresses
    var prog = new List<FlashProgress>();
    l.WriteFlash(new[] { new FlashFile(0x10000, img) }, eraseAll: false, new Progress(prog));
    Assert.Equal(img, esp.Flash.AsSpan(0x10000, img.Length).ToArray());
    Assert.Contains(prog, p => p.Phase == "verify");
    Assert.Equal(1.0, prog[^1].Fraction, 3);
    Assert.Contains("op 0x10", esp.Log);                   // FLASH_DEFL_BEGIN, not the uncompressed FLASH_BEGIN
    Assert.DoesNotContain("op 0x02", esp.Log);
  }

  [Fact] public void AWriteThatDoesNotReadBackIsCaught() {
    var esp = new FakeEsp(EspChip.Esp32C5) { CorruptWrites = true };
    var l = Connected(esp);
    var e = Assert.Throws<EspException>(() => l.WriteFlash(new[] { new FlashFile(0, new byte[50_000]) }, false));
    Assert.Contains("MD5", e.Message);
  }

  [Fact] public void EraseAllFirstWhenAsked() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    esp.Flash[0x500000] = 0x12;
    var l = Connected(esp);
    l.WriteFlash(new[] { new FlashFile(0, new byte[] { 1, 2, 3 }) }, eraseAll: true);
    Assert.Equal(0xFF, esp.Flash[0x500000]);
    Assert.Contains("op 0xd0", esp.Log);
  }

  [Fact] public void TheFlashIsReadBackForABackupAndChecked() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    new Random(3).NextBytes(esp.Flash.AsSpan(0, 40_000));
    var l = Connected(esp);
    var got = l.ReadFlash(0, 40_000);
    Assert.Equal(esp.Flash.AsSpan(0, 40_000).ToArray(), got);
  }

  [Fact] public void TooBigForItsFlashIsRefusedBeforeWriting() {
    var esp = new FakeEsp(EspChip.Esp32S3, flashMb: 16);
    var l = Connected(esp);
    l.SetFlashSize(4L << 20);
    var e = Assert.Throws<EspException>(() => l.WriteFlash(new[] { new FlashFile(0x300000, new byte[0x200000]) }, false));
    Assert.Contains("does not fit", e.Message);
  }

  [Fact] public void HardResetLeavesTheBootloader() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    var l = Connected(esp);
    l.HardReset();
    Assert.False(esp.InBootloader);
    Assert.False(l.IsStub);
  }

  [Fact] public void TheStubsOfTheThreeChipsAreInTheBuild() {
    foreach (var c in EspChip.All) {
      var s = EspLoader.StubFor(c);
      Assert.True(s.Text.Length > 4000 && s.Data.Length > 100 && s.Entry >= s.TextStart, c.Key);
    }
  }

  [Fact] public void FlashSizesFromTheJedecIdAndTheHeader() {
    Assert.Equal(16L << 20, EspChip.FlashSizeOfId(0x001840EF));
    Assert.Equal(4L << 20, EspChip.FlashSizeOfId(0x00164020));
    Assert.Null(EspChip.FlashSizeOfId(0x00FF0000));
    Assert.Equal(16L << 20, EspChip.FlashSizeOfHeader(0x4F));
    Assert.Equal(4L << 20, EspChip.FlashSizeOfHeader(0x2F));
  }

  sealed class Progress : IProgress<FlashProgress> {
    readonly List<FlashProgress> _to;
    public Progress(List<FlashProgress> to) => _to = to;
    public void Report(FlashProgress value) => _to.Add(value);
  }

  // ---- what is on it, and the update over USB -------------------------------------------------------------------------

  internal static byte[] Table(params (byte Type, byte Sub, uint Off, uint Size, string Label)[] parts) {
    var t = Enumerable.Repeat((byte)0xFF, 0xC00).ToArray();
    for (int i = 0; i < parts.Length; i++) {
      var p = parts[i];
      t[i * 32] = 0xAA; t[i * 32 + 1] = 0x50; t[i * 32 + 2] = p.Type; t[i * 32 + 3] = p.Sub;
      BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(i * 32 + 4), p.Off);
      BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(i * 32 + 8), p.Size);
      var lab = Encoding.ASCII.GetBytes(p.Label);
      Array.Clear(t, i * 32 + 12, 16);
      lab.CopyTo(t, i * 32 + 12);
      Array.Clear(t, i * 32 + 28, 4);
    }
    return t;
  }

  internal static readonly byte[] GatewayTable = Table((1, 2, 0x9000, 0x5000, "nvs"), (1, 0, 0xE000, 0x2000, "otadata"),
    (0, 0x10, 0x10000, 0x600000, "app0"), (0, 0x11, 0x610000, 0x600000, "app1"), (1, 0x82, 0xC10000, 0x3F0000, "spiffs"));

  /// <summary>A gateway running from app1 (otadata entry 0, sequence 2), its marker where the builds put it.</summary>
  internal static void PutGateway(byte[] flash, string chip, string version, string board) {
    uint boot = EspImage.BootloaderAt(chip);
    flash[boot] = 0xE9; flash[boot + 3] = 0x4F;
    GatewayTable.CopyTo(flash, 0x8000);
    var od = EspImage.OtaSector(2);
    od.CopyTo(flash, 0xE000);
    flash[0x610000] = 0xE9;
    BinaryPrimitives.WriteUInt32LittleEndian(flash.AsSpan(0x610000 + 0x1C), 0x200000);
    var mark = Encoding.ASCII.GetBytes("ZGWFW1|" + version + "|" + chip + "|1|1798351122|" + board + "|");
    mark.CopyTo(flash, 0x610000 + 0x70000 + 200);
  }

  [Fact] public void AWorkingGatewayIsFoundInTheSlotItRuns() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    PutGateway(esp.Flash, "esp32s3", "1.14.0", "slzb-06u");
    var l = Connected(esp);
    var r = EspProbe.Probe("esp32s3", (a, n) => l.ReadFlash(a, n), l.FlashSize);
    Assert.NotNull(r.OnIt);
    Assert.Equal("1.14.0", r.OnIt!.Fw);
    Assert.Equal("slzb-06u", r.OnIt.Board);
    Assert.Equal(1, r.OnIt.Slot);
    Assert.Equal("slzb-06u", EspImage.GuessBoard("esp32s3", 0x303A, r.OnIt));
  }

  [Fact] public void SlzbOsIsRecognised() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    GatewayTable.CopyTo(esp.Flash, 0x8000);
    esp.Flash[0x10000] = 0xE9;
    BinaryPrimitives.WriteUInt32LittleEndian(esp.Flash.AsSpan(0x10000 + 0x1C), 0x100000);
    Encoding.ASCII.GetBytes("SLZB-OS v2.9.6").CopyTo(esp.Flash, 0x10000 + 0x80000);
    var r = EspProbe.Probe("esp32s3", (a, n) => esp.Flash.AsSpan((int)a, n).ToArray(), null);
    Assert.Null(r.OnIt);
    Assert.True(r.SlzbOs);
    Assert.Equal(16L << 20, r.FlashSize is null ? 16L << 20 : r.FlashSize);
  }

  internal static byte[] Factory(string chip, string version, string board, byte[]? table = null) {
    var f = Enumerable.Repeat((byte)0xFF, 0x10000 + 0x90000).ToArray();
    uint boot = EspImage.BootloaderAt(chip);
    f[boot] = 0xE9; f[boot + 3] = 0x4F;
    int id = EspImage.ChipIds[chip];
    f[boot + 12] = (byte)id; f[boot + 13] = (byte)(id >> 8);
    (table ?? GatewayTable).CopyTo(f, 0x8000);
    f[0x10000] = 0xE9;
    Encoding.ASCII.GetBytes("ZGWFW1|" + version + "|" + chip + "|1|1798999999|" + board + "|").CopyTo(f, 0x10000 + 0x70000 + 64);
    return f;
  }

  [Fact] public void TheUpdateOverUsbGoesIntoTheOtherSlotAndKeepsTheSettings() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    PutGateway(esp.Flash, "esp32s3", "1.14.0", "generic");
    esp.Flash[0x9000] = 0x42;                                  // a setting in NVS
    var l = Connected(esp);
    var on = EspProbe.Probe("esp32s3", (a, n) => l.ReadFlash(a, n), l.FlashSize).OnIt!;
    var fac = Factory("esp32s3", "1.15.0", "generic");
    var (files, how) = EspImage.SlotPlan(on, fac);
    Assert.Contains("app0", how);
    l.WriteFlash(files, false);
    Assert.Equal(0x42, esp.Flash[0x9000]);
    Assert.Equal(fac.AsSpan(0x10000).ToArray(), esp.Flash.AsSpan(0x10000, fac.Length - 0x10000).ToArray());
    // otadata now boots app0, written beside the entry that boots it now (never over it)
    var best = EspImage.OtaRead(esp.Flash.AsSpan(0xE000, 0x2000))!.Value;
    Assert.Equal(0u, (best.Seq - 1) % 2);
    Assert.Equal(1, best.Index);
    var after = EspProbe.Probe("esp32s3", (a, n) => esp.Flash.AsSpan((int)a, n).ToArray(), null).OnIt!;
    Assert.Equal("1.15.0", after.Fw);
    Assert.Equal(0, after.Slot);
  }

  [Fact] public void ANewPartitionTableRewritesBootloaderTableAndApp0() {
    var esp = new FakeEsp(EspChip.Esp32S3);
    PutGateway(esp.Flash, "esp32s3", "1.14.0", "generic");
    var on = EspProbe.Probe("esp32s3", (a, n) => esp.Flash.AsSpan((int)a, n).ToArray(), null).OnIt!;
    var other = Table((1, 2, 0x9000, 0x5000, "nvs"), (1, 0, 0xE000, 0x2000, "otadata"), (0, 0x10, 0x10000, 0x700000, "app0"),
      (0, 0x11, 0x710000, 0x700000, "app1"));
    var (files, how) = EspImage.SlotPlan(on, Factory("esp32s3", "1.15.0", "generic", other));
    Assert.Contains("partition table changes", how);
    Assert.Equal(new uint[] { 0, 0xE000, 0x10000 }, files.Select(f => f.Address).ToArray());
    Assert.Equal(0x9000, files[0].Data.Length);                   // never into NVS at 0x9000
  }

  [Fact] public void AnImageOfYourOwnIsCheckedForTheChip() {
    Assert.Null(EspImage.CheckOwn(Factory("esp32s3", "1.15.0", "generic"), "esp32s3", 16L << 20).Error);
    Assert.Equal("1.15.0", EspImage.CheckOwn(Factory("esp32s3", "1.15.0", "generic"), "esp32s3", null).Mark!.Version);
    Assert.Contains("No bootloader at 0x2000", EspImage.CheckOwn(Factory("esp32s3", "1.15.0", "generic"), "esp32c5", null).Error);
    var c3 = Factory("esp32s3", "1.15.0", "generic"); c3[12] = 5;          // an ESP32-C3's image: its bootloader also at 0x0
    Assert.Contains("Built for esp32c3", EspImage.CheckOwn(c3, "esp32s3", null).Error);
    var appOnly = new byte[0x10000]; appOnly[0] = 0xE9;
    Assert.Contains("app image only", EspImage.CheckOwn(appOnly, "esp32s3", null).Error);
    Assert.Contains("bigger than", EspImage.CheckOwn(Factory("esp32s3", "1.15.0", "generic"), "esp32s3", 0x20000).Error);
  }

  [Fact] public void OtadataCrcIsZlibs() {
    // crc32 of 4 bytes 01 00 00 00 with zlib's init 0xFFFFFFFF, as the bootloader checks it
    Assert.Equal(0xFFFFFFFFu ^ Crc(new byte[] { 1, 0, 0, 0 }, 0xFFFFFFFF), 0xFFFFFFFFu ^ EspImage.Crc32(new byte[] { 1, 0, 0, 0 }, 0xFFFFFFFF));
    var s = EspImage.OtaSector(5);
    Assert.Equal((5u, 0), EspImage.OtaRead(s.Concat(Enumerable.Repeat((byte)0xFF, 0x1000)).ToArray()));
  }
  static uint Crc(byte[] d, uint init) { uint c = ~init; foreach (var b in d) { c ^= b; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? (c >> 1) ^ 0xEDB88320 : c >> 1; } return ~c; }

  // ---- the signed firmware.json, and the factory image checked against it -----------------------------------------------

  static readonly byte[] Seed = Enumerable.Range(1, 32).Select(i => (byte)i).ToArray();

  static JsonElement Answer(byte[] manifest, byte[] sig) =>
    JsonDocument.Parse("{\"ok\":true,\"manifest\":\"" + Convert.ToBase64String(manifest) + "\",\"signature\":\"" + Convert.ToBase64String(sig) + "\"}").RootElement;

  static byte[] Manifest(byte[] fac) => Encoding.UTF8.GetBytes("{\"version\":\"1.15.0\",\"builds\":[{\"chip\":\"esp32s3\",\"board\":\"generic\","
    + "\"factory\":{\"file\":\"ZigmonGateway-1.15.0-esp32s3-factory.bin\",\"size\":" + fac.Length + ",\"sha256\":\"" + Convert.ToHexStringLower(SHA256.HashData(fac)) + "\"}}],"
    + "\"large_builds\":[{\"chip\":\"linux\",\"board\":\"rpi-zero2w\",\"factory\":{\"file\":\"x\",\"size\":1,\"sha256\":\"" + new string('a', 64) + "\"}},"
    + "{\"chip\":\"esp32\",\"board\":\"m5stack-core2\",\"factory\":{\"file\":\"c2.bin\",\"size\":5,\"sha256\":\"" + new string('b', 64) + "\"}}]}");

  [Fact] public void FirmwareJsonIsTakenOnlySignedByAReleaseKey() {
    var fac = Factory("esp32s3", "1.15.0", "generic");
    var man = Manifest(fac);
    var keys = new[] { new ReleaseKey("test-key", TestSigner.PublicKey(Seed)) };
    var cat = FirmwareCatalog.FromAnswer(Answer(man, TestSigner.Sign(Seed, man)), keys);
    Assert.Equal("1.15.0", cat.Version);
    Assert.Equal("test-key", cat.SignedBy);
    Assert.Equal(new[] { "esp32s3/generic", "esp32/m5stack-core2" }, cat.Builds.Select(b => b.Chip + "/" + b.Board));   // the Pi's package left out
    var other = Enumerable.Range(40, 32).Select(i => (byte)i).ToArray();
    Assert.Contains("not signed", Assert.Throws<EspException>(() => FirmwareCatalog.FromAnswer(Answer(man, TestSigner.Sign(other, man)), keys)).Message);
    var changed = (byte[])man.Clone(); changed[5] ^= 1;
    Assert.Throws<EspException>(() => FirmwareCatalog.FromAnswer(Answer(changed, TestSigner.Sign(Seed, man)), keys));
    Assert.Contains("older than 5.93.1", Assert.Throws<EspException>(() => FirmwareCatalog.FromAnswer(
      JsonDocument.Parse("{\"ok\":true,\"version\":\"1.15.0\",\"builds\":[]}").RootElement, keys)).Message);
  }

  [Fact] public void TheFactoryImageMustBeTheSignedOne() {
    var fac = Factory("esp32s3", "1.15.0", "generic");
    var man = Manifest(fac);
    var cat = FirmwareCatalog.Parse(man, "k");
    var b = cat.Builds[0];
    var ok = JsonDocument.Parse("{\"ok\":true,\"data\":\"" + Convert.ToBase64String(fac) + "\"}").RootElement;
    Assert.Equal(fac, cat.TakeFactory(ok, b));
    var bad = (byte[])fac.Clone(); bad[0x20000] ^= 1;
    var no = JsonDocument.Parse("{\"ok\":true,\"data\":\"" + Convert.ToBase64String(bad) + "\"}").RootElement;
    Assert.Contains("not the one firmware.json describes", Assert.Throws<EspException>(() => cat.TakeFactory(no, b)).Message);
  }

  [Fact] public void SlzbOsIsCheckedForItsChip() {
    var img = Factory("esp32s3", "x", "generic");
    string sha = Convert.ToHexStringLower(SHA256.HashData(img));
    var ok = JsonDocument.Parse("{\"ok\":true,\"chip\":\"esp32s3\",\"version\":\"2.9.6\",\"sha256\":\"" + sha + "\",\"data\":\"" + Convert.ToBase64String(img) + "\"}").RootElement;
    Assert.Equal("2.9.6", FirmwareCatalog.TakeSlzbOs(ok, "esp32s3").Version);
    Assert.Throws<EspException>(() => FirmwareCatalog.TakeSlzbOs(ok, "esp32"));
  }

  [Fact] public void TheNewRoadsAreAddressable() {
    var a = ServerAddress.Parse("https://zigmon.example");
    foreach (var w in new[] { "pi-image", "devices-builds", "devices-factory", "devices-slzb", "devices-known", "devices-pair" })
      Assert.Contains("do=" + w, a.Endpoint(w).Query);
  }

  [Fact] public void HelloSaysTheHardwareSwitches() {
    var root = JsonDocument.Parse("{\"hardware\":{\"sd\":true,\"flash\":false,\"usb\":true}}").RootElement;
    Assert.Equal(new HardwarePermissions(true, false, true), ProtocolParser.HardwarePerms(root));
    Assert.Equal(HardwarePermissions.None, ProtocolParser.HardwarePerms(JsonDocument.Parse("{}").RootElement));
  }

  [Fact] public void PortsAnEspIsBehindComeFirst() {
    var ports = SerialPortInfo.Order(new[] { new SerialPortInfo("COM12", "", 0, 0), new SerialPortInfo("COM3", "USB-SERIAL CH340", 0x1A86, 0x7523),
      new SerialPortInfo("COM1", "", 0, 0), new SerialPortInfo("COM7", "USB JTAG/serial debug unit", 0x303A, 0x1001) });
    Assert.Equal(new[] { "COM3", "COM7", "COM1", "COM12" }, ports.Select(p => p.Name));
    Assert.Equal(460800, ports[0].FastBaud);
    Assert.Equal(921600, ports[1].FastBaud);
  }
}
