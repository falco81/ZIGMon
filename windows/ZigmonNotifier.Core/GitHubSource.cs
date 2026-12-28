// (1.13.1) Images straight from GitHub, without ZIGMon: the ESP gateway firmware from the release repository's
// esp32/dist (firmware.json and its raw Ed25519 signature, checked here against the release keys the app trusts, then
// each factory image's size and SHA-256 from that signed file) and the Raspberry Pi SD card image attached to the newest
// GitHub release that has one (zigmon-gw-pi-X.Y.Z.img.gz with its .sha256, the rule ZIGMon's notifier_pi_image uses).
// Only https to GitHub's own hosts, size caps, nothing downloaded is ever run - it is only written to a card or an ESP.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core.Esp;
using ZigmonNotifier.Core.SdCard;

namespace ZigmonNotifier.Core;

public static class GitHubSource
{
    /// <summary>The release repository (owner/name).</summary>
    public const string Repo = "falco81/ZIGMon";
    public const string Branch = "main";
    public const long MaxEspImage = 16L << 20;
    public const long MaxPiImage = 2L * 1024 * 1024 * 1024;
    const long MaxManifest = 1L << 20;

    /// <summary>The words when no release carries a Raspberry Pi image yet.</summary>
    public const string NoPiImage = "No GitHub release has a Raspberry Pi image yet - it appears with the next release; meanwhile a file of your own.";

    static readonly string[] Hosts = { "github.com", "api.github.com", "raw.githubusercontent.com", "objects.githubusercontent.com",
        "release-assets.githubusercontent.com" };

    /// <summary>Only https to GitHub's own hosts.</summary>
    public static bool Allowed(Uri? u) => u is not null && u.IsAbsoluteUri && u.Scheme == Uri.UriSchemeHttps && u.Port == 443
        && Hosts.Contains(u.Host, StringComparer.OrdinalIgnoreCase);

    public static Uri Raw(string path) => new("https://raw.githubusercontent.com/" + Repo + "/" + Branch + "/" + path);

    /// <summary>A client that follows redirects only within GitHub's hosts (release assets redirect to objects.githubusercontent.com).</summary>
    public static HttpClient Client(HttpMessageHandler? inner = null)
    {
        var h = new GitHubOnlyHandler(inner ?? new SocketsHttpHandler { AllowAutoRedirect = false, ConnectTimeout = TimeSpan.FromSeconds(15) });
        var c = new HttpClient(h) { Timeout = Timeout.InfiniteTimeSpan };
        c.DefaultRequestHeaders.UserAgent.ParseAdd("ZIGMon-Notifier/" + AppInfo.Version);
        return c;
    }

    // ---- the ESP firmware -------------------------------------------------------------------------------------------

    /// <summary>firmware.json and its signature from the repository, checked against <paramref name="keys"/>.</summary>
    public static async Task<FirmwareCatalog> EspCatalogAsync(HttpClient http, IReadOnlyList<ReleaseKey> keys, CancellationToken ct)
    {
        byte[] man = await GetBytesAsync(http, Raw("esp32/dist/firmware.json"), MaxManifest, ct);
        byte[] sig = await GetBytesAsync(http, Raw("esp32/dist/firmware.json.sig"), 4096, ct);
        return EspCatalog(man, sig, keys);
    }

    /// <summary>The signed file as a catalogue; throws in words when it is not signed by a known release key.</summary>
    public static FirmwareCatalog EspCatalog(byte[] manifest, byte[] signature, IReadOnlyList<ReleaseKey> keys)
    {
        if (manifest.Length == 0) throw new EspException("GitHub has no firmware.json");
        if (signature.Length != 64) throw new EspException("firmware.json on GitHub has no signature - nothing is flashed");
        var key = keys.FirstOrDefault(k => Ed25519.Verify(signature, manifest, k.PublicKey))
            ?? throw new EspException("firmware.json on GitHub is not signed by a ZIGMon release key this app knows - nothing is flashed");
        return FirmwareCatalog.Parse(manifest, key.Name);
    }

    /// <summary>One factory image from the repository, only when it is the one the signed catalogue describes.</summary>
    public static async Task<byte[]> EspImageAsync(HttpClient http, FactoryBuild want, CancellationToken ct)
    {
        if (want.Size <= 0 || want.Size > MaxEspImage) throw new EspException("the image is larger than any ESP's flash");
        if (!Regex.IsMatch(want.File, want.IsUf2 ? @"^[A-Za-z0-9._-]{1,120}\.uf2$" : @"^[A-Za-z0-9._-]{1,120}\.bin$"))
            throw new EspException("not an image's name: " + want.File);   // (Pico) the Pico 2 W's is a .uf2
        var data = await GetBytesAsync(http, Raw("esp32/dist/" + want.File), MaxEspImage, ct);
        return CheckEsp(data, want);
    }

    public static byte[] CheckEsp(byte[] data, FactoryBuild want)
    {
        string got = Convert.ToHexStringLower(SHA256.HashData(data));
        if (data.LongLength != want.Size || got != want.Sha256)
            throw new EspException("the firmware from GitHub is not the one firmware.json describes (SHA-256 " + got[..16] + "…) - nothing written");
        string? why = want.IsUf2 ? Uf2.Problem(data) : EspImage.CheckOwn(data, want.Chip, null).Error;
        if (why != null) throw new EspException(want.File + ": " + why);
        return data;
    }

    // ---- the Raspberry Pi image -------------------------------------------------------------------------------------

    static readonly Regex PiName = new(@"^zigmon-gw-pi-(\d+)\.(\d+)\.(\d+)\.img\.gz$");

    /// <summary>A release's image and the address of its .sha256 (the newest release that has both), or why not.</summary>
    public sealed record PiCandidate(string Version, string Name, Uri Url, long? Size, Uri ShaUrl, string Release);

    /// <summary>GitHub's releases list (newest first): the first one, not a draft, with the image and its .sha256 on github.com.</summary>
    public static PiCandidate? PickPi(JsonElement releases, out string why)
    {
        why = NoPiImage;
        if (releases.ValueKind != JsonValueKind.Array) { why = "GitHub did not answer with a list of releases"; return null; }
        foreach (var rel in releases.EnumerateArray())
        {
            if (rel.ValueKind != JsonValueKind.Object) continue;
            if (rel.TryGetProperty("draft", out var d) && d.ValueKind == JsonValueKind.True) continue;
            if (!rel.TryGetProperty("assets", out var assets) || assets.ValueKind != JsonValueKind.Array) continue;
            var byName = new Dictionary<string, JsonElement>();
            foreach (var a in assets.EnumerateArray())
                if (a.ValueKind == JsonValueKind.Object && Str(a, "name") is { Length: > 0 } n) byName[n] = a;
            var img = byName.Where(kv => PiName.IsMatch(kv.Key)).Select(kv => kv.Value).FirstOrDefault();
            if (img.ValueKind != JsonValueKind.Object) continue;
            string name = Str(img, "name"), tag = Str(rel, "tag_name");
            if (!Uri.TryCreate(Str(img, "browser_download_url"), UriKind.Absolute, out var url) || !Allowed(url) || url.Host != "github.com")
            {
                why = "the image of " + (tag.Length > 0 ? tag : "the release") + " is not on github.com";
                return null;
            }
            if (!byName.TryGetValue(name + ".sha256", out var sh) || !Uri.TryCreate(Str(sh, "browser_download_url"), UriKind.Absolute, out var shu)
                || !Allowed(shu) || shu.Host != "github.com")
            {
                why = "the image of " + (tag.Length > 0 ? tag : "the release") + " has no SHA-256 next to it";
                return null;
            }
            long? size = img.TryGetProperty("size", out var s) && s.ValueKind == JsonValueKind.Number && s.TryGetInt64(out long z) && z > 0 ? z : null;
            if (size > MaxPiImage) { why = "the image of " + tag + " is larger than 2 GB"; return null; }
            var m = PiName.Match(name);
            why = "";
            return new PiCandidate(m.Groups[1].Value + "." + m.Groups[2].Value + "." + m.Groups[3].Value, name, url, size, shu, tag);
        }
        return null;
    }

    /// <summary>A .sha256 file's hash (the first word), or null.</summary>
    public static string? ShaOf(string text)
    {
        var w = (text ?? "").Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault()?.ToLowerInvariant() ?? "";
        return Regex.IsMatch(w, "^[0-9a-f]{64}$") ? w : null;
    }

    /// <summary>The newest Raspberry Pi image on GitHub as the SD writer takes it (the same record ZIGMon's answer gives), or why not.</summary>
    public static async Task<(PiImageInfo? Info, string Why)> PiImageAsync(HttpClient http, CancellationToken ct)
    {
        var list = await GetBytesAsync(http, new Uri("https://api.github.com/repos/" + Repo + "/releases?per_page=15"), 4L << 20, ct);
        using var doc = JsonDocument.Parse(list);
        var c = PickPi(doc.RootElement, out var why);
        if (c is null) return (null, why);
        var sha = ShaOf(System.Text.Encoding.ASCII.GetString(await GetBytesAsync(http, c.ShaUrl, 4096, ct)));
        if (sha is null) return (null, "the image of " + c.Release + " has no SHA-256 next to it");
        return (new PiImageInfo(c.Version, c.Name, c.Url, c.Size, sha), "");
    }

    // ---- the transfer ------------------------------------------------------------------------------------------------

    public static async Task<byte[]> GetBytesAsync(HttpClient http, Uri url, long max, CancellationToken ct)
    {
        if (!Allowed(url)) throw new IOException("only GitHub's own addresses are fetched here: " + url.Host);
        using var rsp = await http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, ct);
        if ((int)rsp.StatusCode == 404) throw new IOException("GitHub has no " + Path.GetFileName(url.AbsolutePath));
        if (!rsp.IsSuccessStatusCode) throw new IOException("GitHub answered HTTP " + (int)rsp.StatusCode);
        if (rsp.Content.Headers.ContentLength > max) throw new IOException("larger than " + max + " bytes - not taken");
        using var s = await rsp.Content.ReadAsStreamAsync(ct);
        using var ms = new MemoryStream();
        var buf = new byte[81920];
        int n;
        while ((n = await s.ReadAsync(buf, ct)) > 0)
        {
            if (ms.Length + n > max) throw new IOException("larger than " + max + " bytes - not taken");
            ms.Write(buf, 0, n);
        }
        return ms.ToArray();
    }

    static string Str(JsonElement o, string k) =>
        o.ValueKind == JsonValueKind.Object && o.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";

    /// <summary>Follows a redirect only to another GitHub host, at most 5 times; anything else is refused.</summary>
    public sealed class GitHubOnlyHandler : DelegatingHandler
    {
        public GitHubOnlyHandler(HttpMessageHandler inner) : base(inner) { }

        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage req, CancellationToken ct)
        {
            for (int hop = 0; ; hop++)
            {
                if (!Allowed(req.RequestUri)) throw new IOException("only GitHub's own addresses are fetched here: " + req.RequestUri?.Host);
                var rsp = await base.SendAsync(req, ct);
                int code = (int)rsp.StatusCode;
                if (code is < 300 or > 399 || rsp.Headers.Location is null) return rsp;
                if (hop >= 5) throw new IOException("GitHub redirected too often");
                var next = rsp.Headers.Location.IsAbsoluteUri ? rsp.Headers.Location : new Uri(req.RequestUri!, rsp.Headers.Location);
                rsp.Dispose();
                var again = new HttpRequestMessage(HttpMethod.Get, next);
                foreach (var h in req.Headers) if (h.Key != "Authorization") again.Headers.TryAddWithoutValidation(h.Key, h.Value);
                req = again;
            }
        }
    }
}
