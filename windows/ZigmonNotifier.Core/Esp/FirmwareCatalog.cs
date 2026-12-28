// What there is to flash, checked here: ZIGMon hands the app firmware.json and its signature exactly as the release repository
// has them (GET devices/builds); the app checks the signature against the release keys it trusts (the ones its own updates
// are checked with) and takes each factory image's size and SHA-256 from that file - an image ZIGMon then hands over
// (devices/factory) is written only when it is that one. SMLIGHT's SLZB-OS is not ZIGMon's: it is checked only as a full
// image for its chip, and said so.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Security.Cryptography;
using System.Text.Json;

namespace ZigmonNotifier.Core.Esp;

public sealed record FactoryBuild(string Chip, string Board, string BoardName, string File, long Size, string Sha256)
{
    /// <summary>(Pico) how it goes onto the board: "esptool" (the ESPs) or "uf2" (the Pico 2 W's BOOTSEL drive).</summary>
    public string Kind { get; init; } = "esptool";
    public bool IsUf2 => Kind == "uf2";
}

public sealed record FirmwareCatalog(string Version, string SignedBy, IReadOnlyList<FactoryBuild> Builds)
{
    public IEnumerable<FactoryBuild> For(string chip) => Builds.Where(b => b.Chip == chip);

    /// <summary>
    /// ZIGMon's answer to devices/builds: firmware.json (base64) signed by one of <paramref name="keys"/> (raw Ed25519 over the
    /// file's bytes, as make-release.sh signs it), its builds with a factory image. Throws in words otherwise - nothing is offered.
    /// </summary>
    public static FirmwareCatalog FromAnswer(JsonElement root, IReadOnlyList<ReleaseKey> keys)
    {
        if (root.TryGetProperty("ok", out var ok) && ok.ValueKind == JsonValueKind.False)
            throw new EspException(Str(root, "error") is { Length: > 0 } e ? e : "ZIGMon has nothing to flash");
        byte[] man, sig;
        try
        {
            man = Convert.FromBase64String(Str(root, "manifest"));
            sig = Convert.FromBase64String(Str(root, "signature"));
        }
        catch (FormatException) { throw new EspException("ZIGMon did not hand over firmware.json and its signature"); }
        if (man.Length == 0 || sig.Length != 64)
            throw new EspException("ZIGMon did not hand over firmware.json and its signature (a ZIGMon older than 5.93.1?)");
        var key = keys.FirstOrDefault(k => Ed25519.Verify(sig, man, k.PublicKey))
            ?? throw new EspException("firmware.json is not signed by a ZIGMon release key this app knows - nothing is flashed");
        return Parse(man, key.Name);
    }

    internal static FirmwareCatalog Parse(byte[] manifest, string signedBy)
    {
        using var doc = JsonDocument.Parse(manifest);
        var m = doc.RootElement;
        string ver = Str(m, "version");
        if (ver.Length == 0) throw new EspException("firmware.json names no version");
        var list = new List<FactoryBuild>();
        var seen = new HashSet<string>();
        foreach (string k in new[] { "builds", "board_builds", "large_builds" })
        {
            if (!m.TryGetProperty(k, out var arr) || arr.ValueKind != JsonValueKind.Array) continue;
            foreach (var b in arr.EnumerateArray())
            {
                string chip = Str(b, "chip"), board = Str(b, "board");
                if (board.Length == 0) board = "generic";
                bool pico = chip == "rp2350";                               // (Pico) the Pico 2 W: its UF2
                if (EspChip.ByKey(chip) == null && !pico) continue;         // the Raspberry Pi's package, a chip this app cannot flash
                if (!b.TryGetProperty(pico ? "uf2" : "factory", out var f) || f.ValueKind != JsonValueKind.Object) continue;
                string sha = Str(f, "sha256").ToLowerInvariant(), file = Str(f, "file");
                long size = f.TryGetProperty("size", out var s) && s.TryGetInt64(out long z) ? z : 0;
                if (sha.Length != 64 || size <= 0 || file.Length == 0 || !seen.Add(chip + "/" + board)) continue;
                string name = EspImage.Boards.TryGetValue(chip + "/" + board, out var w) ? w.Name : board;
                if (pico && !file.EndsWith(".uf2", StringComparison.OrdinalIgnoreCase)) continue;
                list.Add(new FactoryBuild(chip, board, name, file, size, sha) { Kind = pico ? "uf2" : "esptool" });
            }
        }
        return new FirmwareCatalog(ver, signedBy, list);
    }

    /// <summary>ZIGMon's devices/factory answer as the image, only when it is the one this catalogue's signed file describes.</summary>
    public byte[] TakeFactory(JsonElement root, FactoryBuild want)
    {
        if (root.TryGetProperty("ok", out var ok) && ok.ValueKind == JsonValueKind.False)
            throw new EspException(Str(root, "error") is { Length: > 0 } e ? e : "ZIGMon did not hand over the firmware");
        byte[] data;
        try { data = Convert.FromBase64String(Str(root, "data")); }
        catch (FormatException) { throw new EspException("the firmware that arrived is not readable"); }
        string got = Convert.ToHexStringLower(SHA256.HashData(data));
        if (data.LongLength != want.Size || got != want.Sha256)
            throw new EspException("the firmware that arrived is not the one firmware.json describes (SHA-256 " + got[..16] + "…) - nothing written");
        string? why = want.IsUf2 ? Uf2.Problem(data) : EspImage.CheckOwn(data, want.Chip, null).Error;
        if (why != null) throw new EspException(want.File + ": " + why);
        return data;
    }

    /// <summary>ZIGMon's devices/slzb answer: SLZB-OS for the chip, checked as a full image for it and against the SHA-256 ZIGMon says.</summary>
    public static (byte[] Data, string Version, string Sha256) TakeSlzbOs(JsonElement root, string chip)
    {
        if (root.TryGetProperty("ok", out var ok) && ok.ValueKind == JsonValueKind.False)
            throw new EspException(Str(root, "error") is { Length: > 0 } e ? e : "ZIGMon did not fetch SLZB-OS");
        byte[] data;
        try { data = Convert.FromBase64String(Str(root, "data")); }
        catch (FormatException) { throw new EspException("SLZB-OS that arrived is not readable"); }
        string got = Convert.ToHexStringLower(SHA256.HashData(data));
        if (got != Str(root, "sha256").ToLowerInvariant()) throw new EspException("SLZB-OS changed on its way here (SHA-256) - nothing written");
        if (Str(root, "chip") is { Length: > 0 } c && c != chip) throw new EspException("SLZB-OS for " + c + ", not for this " + chip);
        string? why = EspImage.CheckOwn(data, chip, null).Error;
        if (why != null) throw new EspException("SLZB-OS: " + why);
        return (data, Str(root, "version"), got);
    }

    internal static string Str(JsonElement o, string k) =>
        o.ValueKind == JsonValueKind.Object && o.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
}
