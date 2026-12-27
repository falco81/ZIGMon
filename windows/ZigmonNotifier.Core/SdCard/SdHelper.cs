// (Pi) The SD card writer's elevated half. The window cannot open a disk for writing (that takes administrator rights),
// so it starts this same program again elevated with --sd-helper <folder> --sd-request <the request, base64url JSON>
// (Windows asks the user). (1.12.0) The request is on the command line, fixed when Windows starts the helper: a file
// any unelevated program could swap while the UAC prompt is open is never read; the folder (the window's, possibly
// another account's with over-the-shoulder UAC) only gets the helper's progress and result, never through a link. The helper reads the request, finds the disk again by itself, checks every guard once more
// (DiskGuard through SdWriter: the same card, still removable USB/SD/MMC 1-512 GB, put in while the window was open,
// nothing of Windows on it, the confirmation typed) and only then writes - or backs the card up into a file. It writes
// progress.json while it works and result.json at the end. No secret is ever in the request: zigmon-gw.txt is written
// by the window, after, onto the card's boot partition.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading;

namespace ZigmonNotifier.Core.SdCard;

public sealed class SdRequest {
  [JsonPropertyName("op")] public string Op { get; set; } = "";          // write | backup
  [JsonPropertyName("disk")] public int Disk { get; set; }
  [JsonPropertyName("serial")] public string Serial { get; set; } = "";
  [JsonPropertyName("instance")] public string Instance { get; set; } = "";
  [JsonPropertyName("size")] public long Size { get; set; }
  [JsonPropertyName("new_disks")] public List<int> NewDisks { get; set; } = new();
  [JsonPropertyName("typed")] public string Typed { get; set; } = "";
  [JsonPropertyName("image")] public string Image { get; set; } = "";   // write: the image file
  [JsonPropertyName("out")] public string Out { get; set; } = "";       // backup: the file to make
}

public sealed record SdProgress(string Step, long Done, long Total);
public sealed record SdResult(bool Ok, string Message);

// (1.12.0, the third bug hunt) where the elevated helper may make files. Any unelevated program can start the helper
// (the UAC prompt shows only this app), so its command line is not trusted for paths either: the answer folder must be
// one the window makes, <profiles>\<user>\AppData\Local\ZIGMonNotifier\sd\<32 hex>, and a backup a new .img file
// inside that same user's profile, with no link on the way down from the profile. Nothing existing is ever replaced.
public sealed class SdHelperPaths {
  public string ProfilesRoot { get; init; } = "";
  public static SdHelperPaths ForThisMachine() {
    var me = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
    return new SdHelperPaths { ProfilesRoot = Path.GetDirectoryName(Path.GetFullPath(me)) ?? "" };
  }

  static string[] Parts(string p) => Path.GetFullPath(p).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
    .Split(new[] { Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar }, StringSplitOptions.RemoveEmptyEntries);
  static bool Same(string a, string b) => string.Equals(a, b, StringComparison.OrdinalIgnoreCase);

  // the profile (its full path) the answer folder belongs to, or null when the folder is not one the window makes
  public string? ProfileOfAnswerFolder(string dir) {
    if (string.IsNullOrEmpty(ProfilesRoot)) return null;
    var root = Parts(ProfilesRoot);
    var d = Parts(dir);
    string[] tail = { "AppData", "Local", "ZIGMonNotifier", "sd" };
    if (d.Length != root.Length + 1 + tail.Length + 1) return null;
    for (int i = 0; i < root.Length; i++) if (!Same(d[i], root[i])) return null;
    for (int i = 0; i < tail.Length; i++) if (!Same(d[root.Length + 1 + i], tail[i])) return null;
    var leaf = d[^1];
    if (leaf.Length != 32 || !leaf.All(Uri.IsHexDigit)) return null;
    return Path.Combine(Path.GetFullPath(ProfilesRoot), d[root.Length]);
  }

  static bool IsLink(string path) {
    try { return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
    catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { return false; }
  }

  // no link from the profile down to (and including) path
  public static bool NoLinkBelow(string profile, string path) {
    var p = Parts(profile);
    var x = Parts(path);
    if (x.Length < p.Length) return false;
    for (int i = 0; i < p.Length; i++) if (!Same(x[i], p[i])) return false;
    string cur = Path.GetFullPath(profile);
    if (IsLink(cur)) return false;
    for (int i = p.Length; i < x.Length; i++) {
      cur = Path.Combine(cur, x[i]);
      if (IsLink(cur)) return false;
    }
    return true;
  }

  // why a backup cannot go to out, or null
  public static string? BackupProblem(string profile, string out_) {
    if (string.IsNullOrEmpty(out_) || !Path.IsPathFullyQualified(out_) || !out_.EndsWith(".img", StringComparison.OrdinalIgnoreCase))
      return "a backup goes into a .img file the window chose";
    var p = Parts(profile);
    var x = Parts(out_);
    if (x.Length <= p.Length) return "a backup goes into a file in your own folders";
    for (int i = 0; i < p.Length; i++) if (!Same(x[i], p[i])) return "a backup goes into a file in your own folders";
    if (File.Exists(out_) || Directory.Exists(out_) || IsLink(out_)) return "the backup's file is there already: the window removes it first";
    if (!NoLinkBelow(profile, Path.GetDirectoryName(out_) ?? "")) return "the backup's folder is reached through a link: refused";
    return null;
  }
}

public static class SdHelper {
  public const string RequestFile = "request.json", ProgressFile = "progress.json", ResultFile = "result.json";

  public static string Encode(SdRequest r) =>
    Convert.ToBase64String(JsonSerializer.SerializeToUtf8Bytes(r)).TrimEnd('=').Replace('+', '-').Replace('/', '_');
  public static SdRequest? Decode(string? b64) {
    if (string.IsNullOrEmpty(b64) || b64.Length > 16384) return null;
    var s = b64.Replace('-', '+').Replace('_', '/');
    s = s.PadRight(s.Length + (4 - s.Length % 4) % 4, '=');
    try { return JsonSerializer.Deserialize<SdRequest>(Convert.FromBase64String(s)); }
    catch (Exception e) when (e is FormatException || e is JsonException) { return null; }
  }

  static bool IsLink(string path) {
    try { return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
    catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { return false; }
  }

  // a file made new: an existing name (a link someone planted among them) deleted first, then created only if absent
  static FileStream CreateNew(string path) {
    if (File.Exists(path) || IsLink(path)) File.Delete(path);
    return new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
  }

  static void WriteJson(string path, object o) {
    var tmp = path + ".tmp";
    using (var f = CreateNew(tmp)) JsonSerializer.Serialize(f, o);
    File.Move(tmp, path, true);   // replaces the name, never follows it
  }

  // the whole helper: request -> guards -> write / backup -> result; 0 on success
  public static int Run(IDiskSystem sys, string dir, string? requestB64, SdHelperPaths paths, CancellationToken cancel = default) {
    SdResult res;
    var profile = paths.ProfileOfAnswerFolder(dir);
    if (profile is null) return 2;                         // (1.12.0) only a folder the window makes, in a profile
    if (!Directory.Exists(dir) || !SdHelperPaths.NoLinkBelow(profile, dir)) return 2;   // a folder, no link on the way
    try {
      var req = Decode(requestB64) ?? throw new SdWriteException("no request");
      var chosen = new DiskInfo(req.Disk, BusType.Unknown, true, req.Size, "", req.Serial, req.Instance, false, false, Array.Empty<VolumeInfo>());
      var now = sys.List().FirstOrDefault(d => d.Number == req.Disk) ?? throw new SdWriteException("the card is gone");
      chosen = chosen with { Bus = now.Bus, Model = now.Model };
      DateTime last = DateTime.MinValue;
      Action<long, long, string> prog = (d, t, s) => {
        if ((DateTime.UtcNow - last).TotalMilliseconds < 250 && d < t) return;
        last = DateTime.UtcNow;
        // (1.12.0) best effort: the window reading the file just then (a sharing clash) must never stop a write halfway
        try { WriteJson(Path.Combine(dir, ProgressFile), new SdProgress(s, d, t)); }
        catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }
      };
      if (req.Op == "write") {
        var why = DiskGuard.ForWrite(chosen, now, req.NewDisks, req.Typed);   // before the image is even opened
        if (why != null) throw new SdWriteException("refused: " + string.Join("; ", why.Select(DiskGuard.Words)));
        var (stream, length) = ImageSource.Open(req.Image);
        using (stream) SdWriter.Write(sys, chosen, req.NewDisks, req.Typed, stream, length, prog, cancel);
        res = new SdResult(true, "written and read back");
      } else if (req.Op == "backup") {
        if (string.IsNullOrEmpty(req.Out)) throw new SdWriteException("no file to back up into");
        var bad = SdHelperPaths.BackupProblem(profile, req.Out);
        if (bad != null) throw new SdWriteException(bad);
        using (var f = new FileStream(req.Out, FileMode.CreateNew, FileAccess.Write, FileShare.None))   // never an existing file
          SdWriter.Backup(sys, chosen, req.NewDisks, f, prog, cancel);
        res = new SdResult(true, "backed up");
      } else {
        throw new SdWriteException("write or backup");
      }
    } catch (SdWriteException e) {
      res = new SdResult(false, e.Message);
    } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is JsonException || e is OperationCanceledException) {
      res = new SdResult(false, e.Message);
    }
    WriteJson(Path.Combine(dir, ResultFile), res);
    return res.Ok ? 0 : 1;
  }
}
