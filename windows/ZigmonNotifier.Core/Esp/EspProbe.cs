// (as the web flasher's flProbe, 5.82.1) What is on the ESP already, read through the stub: its flash size from the
// bootloader's header when the chip did not say, the partition table, which app slot otadata boots, and ZIGMon's firmware
// marker in that slot - so a working gateway is updated over USB into the slot it is not running and keeps its settings - or
// SMLIGHT's SLZB-OS. Only reads; a failure leaves nothing found.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core.Esp;

public sealed record ProbeResult(OnIt? OnIt, bool SlzbOs, long? FlashSize, string FlashFrom);

public static class EspProbe
{
    /// <summary>Reads through <paramref name="read"/> (offset, length) → bytes: the loader's ReadFlash, or a fake image in the tests.</summary>
    public static ProbeResult Probe(string chip, Func<uint, int, byte[]> read, long? flashSize, Action<string>? log = null)
    {
        log ??= _ => { };
        string from = flashSize != null ? "its flash's id" : "";
        bool slzb = false;
        try
        {
            uint bootAt = EspImage.BootloaderAt(chip);
            var h = read(bootAt, 16);
            if (flashSize == null && h.Length >= 4 && h[0] == 0xE9 && EspChip.FlashSizeOfHeader(h[3]) is long hs)
            {
                flashSize = hs;
                from = "its bootloader";
            }
            var t = read(0x8000, 0xC00);
            var parts = EspImage.Partitions(t);
            var apps = parts.Where(p => p.Type == 0 && (p.SubType == 0x10 || p.SubType == 0x11)).ToList();
            var od = parts.FirstOrDefault(p => p.Type == 1 && p.SubType == 0);
            if (apps.Count != 2 || od == null) return new ProbeResult(null, false, flashSize, from);
            var best = EspImage.OtaRead(read(od.Offset, 0x2000));
            int slot = best is { } b ? (int)((b.Seq - 1) % 2) : 0;
            var app = apps[slot];
            var hd = read(app.Offset, 32);
            if (hd.Length < 32 || hd[0] != 0xE9) return new ProbeResult(null, false, flashSize, from);
            // the marker sits in the first (flash-mapped, read-only) segment, after the app description: looked for around
            // where it lands in the builds (0x70000-0xA0000 first), never more than 1.5 MB read
            uint segLen = BinaryPrimitives.ReadUInt32LittleEndian(hd.AsSpan(0x1C));
            uint end = (uint)Math.Min(0x18 + 8 + (long)segLen, 0x600000);
            const uint chunk = 0x10000;
            var order = new List<uint>();
            for (uint a = 0x70000; a < Math.Min(end, 0xA0000); a += chunk) order.Add(a);
            for (uint a = 0x20; a < end; a += chunk) if (a < 0x70000 || a >= 0xA0000) order.Add(a);
            long tried = 0;
            FirmwareMark? mk = null;
            foreach (uint at in order)
            {
                if (tried >= 0x180000) break;
                int n = (int)Math.Min(chunk + 96, end - at);
                tried += n;
                var u = read(app.Offset + at, n);
                mk = EspImage.FindMark(u);
                if (mk != null) break;
                if (!slzb && EspImage.HasSlzbOs(u)) slzb = true;      // SMLIGHT's own firmware runs on it
            }
            if (mk == null || mk.Chip != chip) return new ProbeResult(null, slzb, flashSize, from);
            var on = new OnIt(mk.Version, mk.Chip, mk.Board, mk.Build, slot, apps, od, best?.Seq ?? 0, best?.Index ?? -1, t);
            log("on it: ZIGMon Gateway " + on.Fw + " (" + on.Chip + "/" + on.Board + "), running from " + apps[slot].Label);
            return new ProbeResult(on, false, flashSize, from);
        }
        catch (EspException e)
        {
            log("could not read what is on it: " + e.Message);
            return new ProbeResult(null, slzb, flashSize, from);
        }
    }
}
