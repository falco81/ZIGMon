// ---- (1.12.1, ZIGMon 5.93.1) the hardware tools: hello.hardware; GET devices-builds, devices-factory, devices-slzb,
// devices-known; POST devices-pair. Each needs its own switch on the key (Settings - Messages - Desktop app, "Devices"):
// sd (the Raspberry Pi SD card writer), flash (flash an ESP over USB), usb (set a gateway up over USB and pair it). A key
// without the switch gets ZIGMon's 403 in words, said as it is.
using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Core;

/// <summary>What the key may do with the hardware tools.</summary>
public sealed record HardwarePermissions(bool Sd, bool Flash, bool Usb)
{
    public static readonly HardwarePermissions None = new(false, false, false);

    /// <summary>The switch a tool needs, in ZIGMon's words, for a menu item that is greyed out without it.</summary>
    public static string Missing(string what) => "An administrator allows it in ZIGMon: Settings → Messages → Desktop app → this computer's key, "
        + "Devices: " + what + ".";
}

public static partial class ProtocolParser
{
    internal static HardwarePermissions HardwarePerms(JsonElement root)
    {
        if (!root.TryGetProperty("hardware", out var o) || o.ValueKind != JsonValueKind.Object) return HardwarePermissions.None;
        static bool T(JsonElement x, string k) => x.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.True;
        return new HardwarePermissions(T(o, "sd"), T(o, "flash"), T(o, "usb"));
    }

    internal static IReadOnlyList<KnownGateway> KnownGateways(JsonElement root)
    {
        var o = new List<KnownGateway>();
        if (!root.TryGetProperty("gateways", out var arr) || arr.ValueKind != JsonValueKind.Array) return o;
        foreach (var g in arr.EnumerateArray())
        {
            string id = SafeText.Identifier(FirmwareCatalog.Str(g, "id"), 12);
            if (id.Length == 0) continue;
            o.Add(new KnownGateway(id, SafeText.Clean(FirmwareCatalog.Str(g, "name"), 60),
                System.Text.RegularExpressions.Regex.Replace(FirmwareCatalog.Str(g, "fingerprint"), "[^0-9a-fA-F]", "").ToLowerInvariant(),
                SafeText.Clean(FirmwareCatalog.Str(g, "fw"), 24)));
        }
        return o;
    }
}

public sealed partial class ZigmonClient
{
    /// <summary>A factory image or SLZB-OS, base64 in JSON: up to 6 MB of firmware and its header.</summary>
    public const int MaxFirmwareAnswerBytes = 16 * 1024 * 1024;
    /// <summary>ZIGMon fetches the image from GitHub or SMLIGHT first.</summary>
    public static readonly TimeSpan FirmwareTimeout = TimeSpan.FromMinutes(3);

    private async Task<JsonDocument> GetBigAsync(Uri uri, CancellationToken ct)
    {
        byte[] body = await FetchAsync(uri, FirmwareTimeout, "application/json", MaxFirmwareAnswerBytes, ct).ConfigureAwait(false);
        if (body.Length == 0) throw new ZigmonException(ZigmonErrorKind.Protocol, "ZIGMon answered with nothing.");
        return ProtocolParser.ParseDocument(body);
    }

    /// <summary>What there is to flash: firmware.json checked here against the release keys this app trusts (needs flash or usb).</summary>
    public async Task<FirmwareCatalog> GetFirmwareCatalogAsync(CancellationToken ct)
    {
        using var doc = await GetAsync(Address.Endpoint("devices-builds"), FirmwareTimeout, ct).ConfigureAwait(false);
        return FirmwareCatalog.FromAnswer(doc.RootElement, ReleaseKeys.Embedded);
    }

    /// <summary>One build's factory image, written only when it is the one the signed firmware.json describes.</summary>
    public async Task<byte[]> GetFactoryImageAsync(FirmwareCatalog catalog, FactoryBuild build, CancellationToken ct)
    {
        string q = "chip=" + Uri.EscapeDataString(build.Chip) + "&board=" + Uri.EscapeDataString(build.Board);
        using var doc = await GetBigAsync(Address.Endpoint("devices-factory", q), ct).ConfigureAwait(false);
        return catalog.TakeFactory(doc.RootElement, build);
    }

    /// <summary>SMLIGHT's SLZB-OS for the chip's SLZB family, fetched by ZIGMon (needs flash). Not ZIGMon's - said so on the page.</summary>
    public async Task<(byte[] Data, string Version, string Sha256)> GetSlzbOsAsync(string chip, CancellationToken ct)
    {
        if (!EspImage.Slzb.TryGetValue(chip, out var fam)) throw new EspException("SLZB-OS is not made for " + chip);
        using var doc = await GetBigAsync(Address.Endpoint("devices-slzb", "family=" + fam.Family), ct).ConfigureAwait(false);
        return FirmwareCatalog.TakeSlzbOs(doc.RootElement, chip);
    }

    /// <summary>The gateways ZIGMon has (needs usb): to tell one it knows, and whether its certificate is the paired one.</summary>
    public async Task<IReadOnlyList<KnownGateway>> GetKnownGatewaysAsync(CancellationToken ct)
    {
        using var doc = await GetAsync(Address.Endpoint("devices-known"), RequestTimeout, ct).ConfigureAwait(false);
        return ProtocolParser.KnownGateways(doc.RootElement);
    }

    /// <summary>
    /// Pairs the gateway (needs usb): the code and fingerprint it showed on its console, and its address. ZIGMon checks the
    /// certificate at that address against the fingerprint before it pairs. (ok, words, the gateway's id in ZIGMon).
    /// </summary>
    public async Task<(bool Ok, string Words, string Id)> PairGatewayAsync(string address, PairCode code, string name, CancellationToken ct)
    {
        var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms))
        {
            w.WriteStartObject();
            w.WriteString("address", address);
            w.WriteString("code", code.Code);
            w.WriteString("fingerprint", code.Fingerprint);
            w.WriteString("name", name);
            w.WriteEndObject();
        }
        byte[] body;
        try
        {
            body = await FetchAsync(Address.Endpoint("devices-pair"), TimeSpan.FromSeconds(60), "application/json", MaxErrorBytes, ct,
                HttpMethod.Post, ms.ToArray(), refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r) { return (false, r.Words, ""); }
        if (body.Length == 0) return (false, "ZIGMon answered with nothing.", "");
        using var doc = ProtocolParser.ParseDocument(body);
        var root = doc.RootElement;
        if (!ProtocolParser.IsOk(root)) return (false, _key.Scrub(ProtocolParser.ErrorText(root) ?? "ZIGMon did not pair it."), "");
        return (true, "Paired with ZIGMon.", SafeText.Identifier(FirmwareCatalog.Str(root, "id"), 12));
    }
}
