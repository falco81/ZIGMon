// (Pico) The Raspberry Pi Pico 2 W in the desktop app: its UF2 checked (RP2350 only, never an RP2040's or another chip's),
// the drive guard (only the RP2350's BOOTSEL drive: removable, INFO_UF2.TXT naming the RP2350, nothing but the bootloader's
// files - checked again right before the write, which cannot be reached without it), the signed firmware.json's Pico build
// offered as a UF2 and its file taken only when it is the signed one, and the Pico's own USB port told apart.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Tests;

public class PicoFlashTests
{
  internal static byte[] Uf2Of(byte[] prog, uint family = Uf2.FamilyRp2350Arm, bool e10 = true)
  {
    var blocks = new List<byte[]>();
    if (e10)   // picotool's RP2350-E10 workaround: two blocks of the absolute family first
      for (int i = 0; i < 2; i++) blocks.Add(Block(0x10FFFF00, i, 2, Uf2.FamilyAbsolute, new byte[256]));
    int n = (prog.Length + 255) / 256;
    for (int i = 0; i < n; i++)
    {
      var p = new byte[256];
      Array.Copy(prog, i * 256, p, 0, Math.Min(256, prog.Length - i * 256));
      blocks.Add(Block(0x10000000u + (uint)(256 * i), i, n, family, p));
    }
    return blocks.SelectMany(b => b).ToArray();
  }

  private static byte[] Block(uint addr, int no, int total, uint family, byte[] payload)
  {
    var b = new byte[512];
    void W(int at, uint v) => BitConverter.GetBytes(v).CopyTo(b, at);
    W(0, Uf2.Magic0); W(4, Uf2.Magic1); W(8, 0x2000); W(12, addr); W(16, 256); W(20, (uint)no); W(24, (uint)total); W(28, family);
    payload.CopyTo(b, 32);
    W(508, Uf2.MagicEnd);
    return b;
  }

  private static readonly byte[] Prog = Encoding.ASCII.GetBytes("\0\0\0\0ZGWFW1|1.15.3|rp2350|1|1798462294|rpi-pico2w|" + new string('x', 700));
  private const string Info = "UF2 Bootloader v1.0\r\nModel: Raspberry Pi RP2350\r\nBoard-ID: RP2350\r\n";

  [Fact] public void TheUf2IsTheRp2350s()
  {
    Assert.Null(Uf2.Problem(Uf2Of(Prog)));
    Assert.Null(Uf2.Problem(Uf2Of(Prog, e10: false)));
    Assert.Contains("RP2040", Uf2.Problem(Uf2Of(Prog, Uf2.FamilyRp2040))!);
    Assert.Contains("another chip", Uf2.Problem(Uf2Of(Prog, 0x1c5f21b0))!);
    Assert.Contains("size", Uf2.Problem(new byte[700])!);
    var bad = Uf2Of(Prog); bad[512] ^= 0xFF;   // the second block's first magic
    Assert.NotNull(Uf2.Problem(bad));
  }

  [Fact] public void OnlyTheRp2350BootDriveIsTaken()
  {
    var e = new DriveSeen("E:\\", true, "RP2350");
    Assert.Null(PicoDrive.Check(e, new[] { "INFO_UF2.TXT", "INDEX.HTM", "CURRENT.UF2" }, Info));
    Assert.Null(PicoDrive.Check(e, new[] { "INFO_UF2.TXT", "INDEX.HTM", "System Volume Information", ".fseventsd" }, Info));
    // a fixed disk, whatever is on it
    Assert.Contains("not a removable", PicoDrive.Check(new DriveSeen("C:\\", false, "Windows"), new[] { "INFO_UF2.TXT" }, Info)!);
    // a USB stick: no INFO_UF2.TXT, or other files beside it
    Assert.Contains("no INFO_UF2.TXT", PicoDrive.Check(e, new[] { "photos", "notes.txt" }, null)!);
    Assert.Contains("other files", PicoDrive.Check(e, new[] { "INFO_UF2.TXT", "INDEX.HTM", "thesis.docx" }, Info)!);
    // an RP2040 (a Pico 1) or another UF2 board
    Assert.Contains("not the RP2350", PicoDrive.Check(e, new[] { "INFO_UF2.TXT", "INDEX.HTM" },
      "UF2 Bootloader v3.0\r\nModel: Raspberry Pi RP2\r\nBoard-ID: RPI-RP2\r\n")!);
    Assert.Contains("could not be read", PicoDrive.Check(e, new[] { "INFO_UF2.TXT" }, "")!);
  }

  [Fact] public void FindListsOnlyGuardedDrives()
  {
    var drives = new[] { new DriveSeen("C:\\", false, "OS"), new DriveSeen("E:\\", true, "STICK"), new DriveSeen("F:\\", true, "RP2350") };
    var files = new Dictionary<string, string[]> { ["C:\\"] = new[] { "INFO_UF2.TXT" }, ["E:\\"] = new[] { "a.jpg" }, ["F:\\"] = new[] { "INFO_UF2.TXT", "INDEX.HTM" } };
    var found = PicoDrive.Find(drives, r => files[r], r => Info);
    Assert.Equal(new[] { "F:\\" }, found.Select(f => f.Drive.Root));
  }

  [Fact] public void TheWriteChecksTheDriveAgainFirst()
  {
    var f = new DriveSeen("F:\\", true, "RP2350");
    var uf2 = Uf2Of(Prog);
    var wrote = new List<string>();
    string[] now = { "INFO_UF2.TXT", "INDEX.HTM", "CURRENT.UF2" };
    PicoDrive.Write(f, uf2, r => now, r => Info, (p, d, _) => wrote.Add(p));
    Assert.Equal(new[] { Path.Combine("F:\\", "ZIGMON.UF2") }, wrote);
    // the drive letter now belongs to something else (unplugged, a stick put in): refused, nothing written
    wrote.Clear();
    var ex = Assert.Throws<EspException>(() => PicoDrive.Write(f, uf2, r => new[] { "backup.zip" }, r => null, (p, d, _) => wrote.Add(p)));
    Assert.Contains("nothing written", ex.Message);
    Assert.Empty(wrote);
    // a UF2 for another chip: refused before the drive is even looked at
    Assert.Throws<EspException>(() => PicoDrive.Write(f, Uf2Of(Prog, Uf2.FamilyRp2040), r => now, r => Info, (p, d, _) => wrote.Add(p)));
    Assert.Empty(wrote);
    // gone while it reads: refused
    Assert.Throws<EspException>(() => PicoDrive.Write(f, uf2, r => throw new IOException("gone"), r => Info, (p, d, _) => wrote.Add(p)));
    Assert.Empty(wrote);
  }

  [Fact] public void TheSignedCatalogOffersThePicoAsAUf2()
  {
    var uf2 = Uf2Of(Prog);
    string sha = Convert.ToHexStringLower(SHA256.HashData(uf2));
    var man = Encoding.UTF8.GetBytes("{\"product\":\"ZIGMon Gateway\",\"name\":\"ZigmonGateway\",\"version\":\"1.15.3\",\"large_builds\":[" +
      "{\"chip\":\"rp2350\",\"board\":\"rpi-pico2w\",\"file\":\"ZigmonGateway-1.15.3-rp2350-pico2w.bin\",\"size\":1000,\"sha256\":\"" + new string('a', 64) + "\"," +
      "\"uf2\":{\"file\":\"ZigmonGateway-1.15.3-rp2350-pico2w.uf2\",\"size\":" + uf2.Length + ",\"sha256\":\"" + sha + "\"}}," +
      "{\"chip\":\"linux\",\"board\":\"rpi-zero2w\",\"file\":\"x.bin\",\"size\":10,\"sha256\":\"" + new string('b', 64) + "\"}]}");
    var cat = FirmwareCatalog.Parse(man, "k");
    var b = Assert.Single(cat.Builds);
    Assert.True(b.IsUf2);
    Assert.Equal("rp2350/rpi-pico2w", b.Chip + "/" + b.Board);
    Assert.Equal("Raspberry Pi Pico 2 W", b.BoardName);
    var ok = JsonDocument.Parse("{\"ok\":true,\"data\":\"" + Convert.ToBase64String(uf2) + "\"}").RootElement;
    Assert.Equal(uf2, cat.TakeFactory(ok, b));
    var changed = (byte[])uf2.Clone(); changed[1500] ^= 1;
    var no = JsonDocument.Parse("{\"ok\":true,\"data\":\"" + Convert.ToBase64String(changed) + "\"}").RootElement;
    Assert.Contains("not the one firmware.json describes", Assert.Throws<EspException>(() => cat.TakeFactory(no, b)).Message);
  }

  [Fact] public void ThePicosPortIsAGatewayPort()
  {
    var p = new SerialPortInfo("COM9", "USB Serial Device", 0x2E8A, 0x000F);
    Assert.True(p.IsPico && p.IsGatewayLike && !p.IsEspLike);
    Assert.Equal("Raspberry Pi Pico (RP2350)", p.BridgeName);
    var order = SerialPortInfo.Order(new[] { new SerialPortInfo("COM1", "", 0, 0), p });
    Assert.Equal("COM9", order[0].Name);
  }
}
