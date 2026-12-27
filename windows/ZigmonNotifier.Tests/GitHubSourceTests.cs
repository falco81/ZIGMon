// (1.13.1) Images straight from GitHub, without ZIGMon: the ESP firmware's signed firmware.json and its factory images
// from the repository's esp32/dist, the Raspberry Pi image from the newest release that carries one. Everything here is
// made up and goes through a fake HTTP handler - nothing reaches the network.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Tests;

public class GitHubSourceTests
{
    static readonly byte[] Seed = Enumerable.Range(1, 32).Select(i => (byte)i).ToArray();
    static readonly IReadOnlyList<ReleaseKey> Keys = new[] { new ReleaseKey("test-key", TestSigner.PublicKey(Seed)) };

    sealed class Fake : HttpMessageHandler
    {
        public readonly Dictionary<string, Func<HttpResponseMessage>> Routes = new();
        public readonly List<string> Asked = new();
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken ct)
        {
            Asked.Add(r.RequestUri!.ToString());
            return Task.FromResult(Routes.TryGetValue(r.RequestUri!.ToString(), out var f) ? f() : new HttpResponseMessage(HttpStatusCode.NotFound));
        }
        public void Bytes(string url, byte[] b) => Routes[url] = () => new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(b) };
        public void Text(string url, string t) => Bytes(url, Encoding.UTF8.GetBytes(t));
    }

    static string Raw(string p) => "https://raw.githubusercontent.com/" + GitHubSource.Repo + "/main/" + p;

    static (Fake fake, byte[] fac) Repo(bool goodSig = true)
    {
        var fac = EspFlashTests.Factory("esp32s3", "1.15.0", "generic");
        var man = Encoding.UTF8.GetBytes("{\"version\":\"1.15.0\",\"builds\":[{\"chip\":\"esp32s3\",\"board\":\"generic\",\"factory\":{\"file\":\"ZigmonGateway-1.15.0-esp32s3-factory.bin\",\"size\":"
            + fac.Length + ",\"sha256\":\"" + Convert.ToHexStringLower(SHA256.HashData(fac)) + "\"}}]}");
        var f = new Fake();
        f.Bytes(Raw("esp32/dist/firmware.json"), man);
        f.Bytes(Raw("esp32/dist/firmware.json.sig"), TestSigner.Sign(goodSig ? Seed : Enumerable.Range(50, 32).Select(i => (byte)i).ToArray(), man));
        f.Bytes(Raw("esp32/dist/ZigmonGateway-1.15.0-esp32s3-factory.bin"), fac);
        return (f, fac);
    }

    [Fact]
    public async Task TheEspCatalogueIsTakenSignedAndItsImageChecked()
    {
        var (f, fac) = Repo();
        using var http = GitHubSource.Client(f);
        var cat = await GitHubSource.EspCatalogAsync(http, Keys, CancellationToken.None);
        Assert.Equal("1.15.0", cat.Version);
        Assert.Equal("test-key", cat.SignedBy);
        var bd = Assert.Single(cat.For("esp32s3"));
        Assert.Equal("generic", bd.Board);
        Assert.Equal(fac, await GitHubSource.EspImageAsync(http, bd, CancellationToken.None));
        Assert.All(f.Asked, u => Assert.StartsWith("https://raw.githubusercontent.com/", u));
    }

    [Fact]
    public async Task AnUnsignedOrForeignCatalogueIsRefused()
    {
        var (f, _) = Repo(goodSig: false);
        using var http = GitHubSource.Client(f);
        Assert.Contains("not signed", (await Assert.ThrowsAsync<EspException>(() => GitHubSource.EspCatalogAsync(http, Keys, CancellationToken.None))).Message);
        f.Bytes(Raw("esp32/dist/firmware.json.sig"), new byte[10]);
        Assert.Contains("no signature", (await Assert.ThrowsAsync<EspException>(() => GitHubSource.EspCatalogAsync(http, Keys, CancellationToken.None))).Message);
    }

    [Fact]
    public async Task AnImageNotTheSignedOneIsRefused()
    {
        var (f, fac) = Repo();
        using var http = GitHubSource.Client(f);
        var cat = await GitHubSource.EspCatalogAsync(http, Keys, CancellationToken.None);
        var bad = (byte[])fac.Clone(); bad[0x20000] ^= 1;
        f.Bytes(Raw("esp32/dist/ZigmonGateway-1.15.0-esp32s3-factory.bin"), bad);
        Assert.Contains("not the one firmware.json describes", (await Assert.ThrowsAsync<EspException>(() => GitHubSource.EspImageAsync(http, cat.Builds[0], CancellationToken.None))).Message);
        // a name that would leave esp32/dist is never asked for
        var odd = cat.Builds[0] with { File = "../../evil.bin" };
        await Assert.ThrowsAsync<EspException>(() => GitHubSource.EspImageAsync(http, odd, CancellationToken.None));
        var huge = cat.Builds[0] with { Size = GitHubSource.MaxEspImage + 1 };
        await Assert.ThrowsAsync<EspException>(() => GitHubSource.EspImageAsync(http, huge, CancellationToken.None));
    }

    static string Asset(string name, string url, long size = 1000) =>
        "{\"name\":\"" + name + "\",\"size\":" + size + ",\"browser_download_url\":\"" + url + "\"}";
    static string Rel(string tag, bool draft, params string[] assets) =>
        "{\"tag_name\":\"" + tag + "\",\"draft\":" + (draft ? "true" : "false") + ",\"assets\":[" + string.Join(",", assets) + "]}";
    static JsonElement Json(string s) => JsonDocument.Parse(s).RootElement;
    const string Gh = "https://github.com/falco81/ZIGMon/releases/download/";

    [Fact]
    public void TheNewestReleaseWithAnImageIsTaken()
    {
        var list = Json("[" + Rel("v9.9.9", true, Asset("zigmon-gw-pi-9.9.9.img.gz", Gh + "v9.9.9/zigmon-gw-pi-9.9.9.img.gz"), Asset("zigmon-gw-pi-9.9.9.img.gz.sha256", Gh + "v9.9.9/x.sha256"))
            + "," + Rel("v5.93.4", false, Asset("notes.txt", Gh + "v5.93.4/notes.txt"))
            + "," + Rel("v5.93.3", false, Asset("zigmon-gw-pi-1.15.3.img.gz", Gh + "v5.93.3/zigmon-gw-pi-1.15.3.img.gz", 600_000_000), Asset("zigmon-gw-pi-1.15.3.img.gz.sha256", Gh + "v5.93.3/zigmon-gw-pi-1.15.3.img.gz.sha256"))
            + "," + Rel("v5.93.2", false, Asset("zigmon-gw-pi-1.15.2.img.gz", Gh + "v5.93.2/zigmon-gw-pi-1.15.2.img.gz"), Asset("zigmon-gw-pi-1.15.2.img.gz.sha256", Gh + "v5.93.2/s")) + "]");
        var c = GitHubSource.PickPi(list, out var why);
        Assert.NotNull(c);
        Assert.Equal("", why);
        Assert.Equal("1.15.3", c!.Version);                 // the draft and the release without an image skipped
        Assert.Equal("v5.93.3", c.Release);
        Assert.Equal(600_000_000, c.Size);
    }

    [Fact]
    public void NoReleaseWithAnImageSaysSoPlainly()
    {
        Assert.Null(GitHubSource.PickPi(Json("[]"), out var why));
        Assert.Equal(GitHubSource.NoPiImage, why);
        Assert.Contains("No GitHub release has a Raspberry Pi image yet", why);
        Assert.Contains("a file of your own", why);
        Assert.Null(GitHubSource.PickPi(Json("[" + Rel("v1", false, Asset("a.zip", Gh + "a.zip")) + "]"), out why));
        Assert.Equal(GitHubSource.NoPiImage, why);
        Assert.Null(GitHubSource.PickPi(Json("{\"message\":\"rate limited\"}"), out why));
        Assert.Contains("list of releases", why);
    }

    [Fact]
    public void AMissingShaOrAnAddressOffGitHubIsRefused()
    {
        Assert.Null(GitHubSource.PickPi(Json("[" + Rel("v2", false, Asset("zigmon-gw-pi-1.0.0.img.gz", Gh + "v2/i")) + "]"), out var why));
        Assert.Contains("no SHA-256", why);
        Assert.Null(GitHubSource.PickPi(Json("[" + Rel("v2", false, Asset("zigmon-gw-pi-1.0.0.img.gz", "https://evil.example/i.img.gz"),
            Asset("zigmon-gw-pi-1.0.0.img.gz.sha256", Gh + "v2/s")) + "]"), out why));
        Assert.Contains("not on github.com", why);
        Assert.Null(GitHubSource.PickPi(Json("[" + Rel("v2", false, Asset("zigmon-gw-pi-1.0.0.img.gz", "http://github.com/x/i.img.gz"),
            Asset("zigmon-gw-pi-1.0.0.img.gz.sha256", Gh + "v2/s")) + "]"), out why));
        Assert.Contains("not on github.com", why);
        Assert.Null(GitHubSource.PickPi(Json("[" + Rel("v2", false, Asset("zigmon-gw-pi-1.0.0.img.gz", Gh + "v2/i", 3L << 30),
            Asset("zigmon-gw-pi-1.0.0.img.gz.sha256", Gh + "v2/s")) + "]"), out why));
        Assert.Contains("larger than 2 GB", why);
        Assert.Null(GitHubSource.ShaOf("not a hash  file.img.gz"));
        Assert.Equal(new string('a', 64), GitHubSource.ShaOf(new string('A', 64) + "  zigmon-gw-pi-1.0.0.img.gz\n"));
    }

    [Fact]
    public async Task ThePiImageComesWithItsSha()
    {
        var f = new Fake();
        string sha = new string('c', 64);
        f.Text("https://api.github.com/repos/" + GitHubSource.Repo + "/releases?per_page=15", "[" + Rel("v5.93.3", false,
            Asset("zigmon-gw-pi-1.15.3.img.gz", Gh + "v5.93.3/zigmon-gw-pi-1.15.3.img.gz"), Asset("zigmon-gw-pi-1.15.3.img.gz.sha256", Gh + "v5.93.3/zigmon-gw-pi-1.15.3.img.gz.sha256")) + "]");
        // a release asset redirects to GitHub's object store: followed, as it is GitHub's own
        f.Routes[Gh + "v5.93.3/zigmon-gw-pi-1.15.3.img.gz.sha256"] = () =>
        {
            var r = new HttpResponseMessage(HttpStatusCode.Found);
            r.Headers.Location = new Uri("https://objects.githubusercontent.com/a/b.sha256");
            return r;
        };
        f.Text("https://objects.githubusercontent.com/a/b.sha256", sha + "  zigmon-gw-pi-1.15.3.img.gz\n");
        using var http = GitHubSource.Client(f);
        var (info, why) = await GitHubSource.PiImageAsync(http, CancellationToken.None);
        Assert.Equal("", why);
        Assert.Equal("1.15.3", info!.Version);
        Assert.Equal(sha, info.Sha256);
        Assert.Equal("github.com", info.Url.Host);
    }

    [Fact]
    public async Task ARedirectOffGitHubIsNotFollowed()
    {
        var f = new Fake();
        f.Routes[Raw("esp32/dist/firmware.json")] = () =>
        {
            var r = new HttpResponseMessage(HttpStatusCode.Found);
            r.Headers.Location = new Uri("https://evil.example/firmware.json");
            return r;
        };
        using var http = GitHubSource.Client(f);
        await Assert.ThrowsAsync<IOException>(() => GitHubSource.EspCatalogAsync(http, Keys, CancellationToken.None));
        Assert.DoesNotContain(f.Asked, u => u.Contains("evil.example"));
        await Assert.ThrowsAsync<IOException>(() => GitHubSource.GetBytesAsync(http, new Uri("https://evil.example/x"), 10, CancellationToken.None));
        Assert.False(GitHubSource.Allowed(new Uri("http://raw.githubusercontent.com/x")));
        Assert.True(GitHubSource.Allowed(new Uri("https://api.github.com/x")));
    }

    [Fact]
    public async Task ADownloadLargerThanItsCapIsNotTaken()
    {
        var f = new Fake();
        f.Bytes(Raw("esp32/dist/firmware.json.sig"), new byte[5000]);
        using var http = GitHubSource.Client(f);
        await Assert.ThrowsAsync<IOException>(() => GitHubSource.GetBytesAsync(http, new Uri(Raw("esp32/dist/firmware.json.sig")), 4096, CancellationToken.None));
    }
}
