// (Pi) The SD card writer's image sources: ZIGMon's answer checked (an .img.gz on github.com with its SHA-256 only),
// .img / .img.gz / .zip opened with their length, .xz refused in words.
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text.Json;
using ZigmonNotifier.Core.SdCard;

namespace ZigmonNotifier.Tests;

public class SdImageSourceTests {
  static readonly string Sha = new string('a', 64);
  static PiImageInfo? Info(string json, out string why) => ImageSource.ParseInfo(JsonDocument.Parse(json).RootElement, out why);

  [Fact] public void ZigmonsAnswerIsTaken() {
    var i = Info("{\"ok\":true,\"version\":\"1.14.0\",\"name\":\"zigmon-gw-pi-1.14.0.img.gz\",\"url\":\"https://github.com/x/y/releases/download/v5.93.0/zigmon-gw-pi-1.14.0.img.gz\",\"size\":123456789,\"sha256\":\"" + Sha + "\"}", out _);
    Assert.NotNull(i);
    Assert.Equal(123456789, i!.Size);
    Assert.Equal("1.14.0", i.Version);
  }
  [Theory]
  [InlineData("{\"ok\":false,\"error\":\"no release has a Raspberry Pi image yet\"}", "no release")]
  [InlineData("{\"ok\":true,\"name\":\"evil.exe\",\"url\":\"https://github.com/a\",\"sha256\":\"SHA\"}", "name")]
  [InlineData("{\"ok\":true,\"name\":\"zigmon-gw-pi-1.0.0.img.gz\",\"url\":\"https://example.com/a.img.gz\",\"sha256\":\"SHA\"}", "github.com")]
  [InlineData("{\"ok\":true,\"name\":\"zigmon-gw-pi-1.0.0.img.gz\",\"url\":\"http://github.com/a.img.gz\",\"sha256\":\"SHA\"}", "github.com")]
  [InlineData("{\"ok\":true,\"name\":\"zigmon-gw-pi-1.0.0.img.gz\",\"url\":\"https://github.com/a\",\"sha256\":\"nothex\"}", "SHA-256")]
  public void BadAnswersAreRefused(string json, string words) {
    Assert.Null(Info(json.Replace("SHA", Sha), out var why));
    Assert.Contains(words, why);
  }
  [Fact] public void FilesOpenWithTheirLength() {
    var dir = Directory.CreateTempSubdirectory().FullName;
    var data = Enumerable.Range(0, 3_000_000).Select(i => (byte)(i % 251)).ToArray();
    File.WriteAllBytes(Path.Combine(dir, "a.img"), data);
    using (var f = File.Create(Path.Combine(dir, "a.img.gz"))) using (var g = new GZipStream(f, CompressionLevel.Fastest)) g.Write(data);
    using (var z = ZipFile.Open(Path.Combine(dir, "a.zip"), ZipArchiveMode.Create)) { using var e = z.CreateEntry("pi.img").Open(); e.Write(data); }
    foreach (var n in new[] { "a.img", "a.img.gz", "a.zip" }) {
      var (s, len) = ImageSource.Open(Path.Combine(dir, n));
      using (s) {
        Assert.Equal(data.Length, len);
        var ms = new MemoryStream();
        s.CopyTo(ms);
        Assert.Equal(data, ms.ToArray());
      }
    }
    File.WriteAllBytes(Path.Combine(dir, "a.img.xz"), new byte[10]);
    Assert.Contains(".img.gz", Assert.Throws<SdWriteException>(() => ImageSource.Open(Path.Combine(dir, "a.img.xz"))).Message);
    Assert.Throws<SdWriteException>(() => ImageSource.Open(Path.Combine(dir, "a.exe")));
    Directory.Delete(dir, true);
  }
}
