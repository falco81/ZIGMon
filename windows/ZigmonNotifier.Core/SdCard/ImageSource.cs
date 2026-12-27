// (Pi) Where the SD card writer's image comes from: a file on this computer (.img, .img.gz or a .zip with one .img in
// it - .xz is not read by .NET, so the release has an .img.gz beside it) or the newest one ZIGMon names
// (GET /api/notifier/pi-image: an .img.gz on GitHub, its size and SHA-256), downloaded and checked before anything is
// written. Opening gives the image's bytes as a stream and, where it is known, their length.
using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core.SdCard;

public sealed record PiImageInfo(string Version, string Name, Uri Url, long? Size, string Sha256);

public static class ImageSource {
  public const long MaxImage = 64L * 1000 * 1000 * 1000;   // an image larger than this is not a Raspberry Pi OS Lite one

  // ZIGMon's answer: the image named, or why not (null info)
  public static PiImageInfo? ParseInfo(JsonElement root, out string why) {
    why = "";
    if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("ok", out var ok) || ok.ValueKind != JsonValueKind.True) {
      why = root.ValueKind == JsonValueKind.Object && root.TryGetProperty("error", out var e) && e.ValueKind == JsonValueKind.String
        ? (e.GetString() ?? "") : "ZIGMon names no image";
      return null;
    }
    string S(string k) => root.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
    var name = S("name");
    var sha = S("sha256").ToLowerInvariant();
    if (!Regex.IsMatch(name, @"^zigmon-gw-pi-\d+\.\d+\.\d+\.img\.gz$")) { why = "not a Raspberry Pi image's name"; return null; }
    if (!Regex.IsMatch(sha, "^[0-9a-f]{64}$")) { why = "no SHA-256"; return null; }
    if (!Uri.TryCreate(S("url"), UriKind.Absolute, out var url) || url.Scheme != Uri.UriSchemeHttps || url.Host != "github.com") {
      why = "the image is not on github.com"; return null;
    }
    long? size = root.TryGetProperty("size", out var sz) && sz.ValueKind == JsonValueKind.Number && sz.TryGetInt64(out var l) && l > 0 && l < MaxImage ? l : null;
    return new PiImageInfo(S("version"), name, url, size, sha);
  }

  public static string Sha256Of(string path) {
    using var f = File.OpenRead(path);
    return Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant();
  }

  // the image's bytes and their length (-1: not known before reading, a .gz); throws in words on anything else
  public static (Stream stream, long length) Open(string path) {
    var lower = path.ToLowerInvariant();
    if (lower.EndsWith(".xz")) throw new SdWriteException(".xz is not read here: take the .img.gz from the same release (or unpack it to .img)");
    if (lower.EndsWith(".gz")) {
      var f = File.OpenRead(path);
      long len = GzipSize(path);
      return (new GZipStream(f, CompressionMode.Decompress), len);
    }
    if (lower.EndsWith(".zip")) {
      var z = ZipFile.OpenRead(path);
      var imgs = z.Entries.Where(e => e.FullName.EndsWith(".img", StringComparison.OrdinalIgnoreCase)).ToList();
      if (imgs.Count != 1) { z.Dispose(); throw new SdWriteException("the .zip must hold exactly one .img"); }
      return (new ZipEntryStream(z, imgs[0].Open()), imgs[0].Length);
    }
    if (!lower.EndsWith(".img")) throw new SdWriteException("an image is a .img, .img.gz or .zip file");
    var s = File.OpenRead(path);
    return (s, s.Length);
  }

  // a gzip file's last 4 bytes: the uncompressed size modulo 4 GiB - an SD image is larger, so the size is found by
  // reading it through once (it is the length the writer must know to say how far it is)
  public static long GzipSize(string path) {
    using var g = new GZipStream(File.OpenRead(path), CompressionMode.Decompress);
    var buf = new byte[1 << 20];
    long n = 0;
    int r;
    while ((r = g.Read(buf, 0, buf.Length)) > 0) { n += r; if (n > MaxImage) throw new SdWriteException("the image is larger than any SD card it is meant for"); }
    return n;
  }

  sealed class ZipEntryStream : Stream {
    readonly ZipArchive z;
    readonly Stream s;
    public ZipEntryStream(ZipArchive z, Stream s) { this.z = z; this.s = s; }
    public override bool CanRead => true; public override bool CanSeek => false; public override bool CanWrite => false;
    public override long Length => throw new NotSupportedException();
    public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
    public override void Flush() { }
    public override int Read(byte[] b, int o, int c) => s.Read(b, o, c);
    public override long Seek(long o, SeekOrigin r) => throw new NotSupportedException();
    public override void SetLength(long v) => throw new NotSupportedException();
    public override void Write(byte[] b, int o, int c) => throw new NotSupportedException();
    protected override void Dispose(bool d) { if (d) { s.Dispose(); z.Dispose(); } base.Dispose(d); }
  }
}
