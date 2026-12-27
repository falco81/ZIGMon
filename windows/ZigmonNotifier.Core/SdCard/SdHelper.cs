// (Pi) The SD card writer's elevated half. The window cannot open a disk for writing (that takes administrator rights),
// so it writes a request into a folder of its own and starts this same program again elevated with --sd-helper <folder>
// (Windows asks the user). The helper reads the request, finds the disk again by itself, checks every guard once more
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

public static class SdHelper {
  public const string RequestFile = "request.json", ProgressFile = "progress.json", ResultFile = "result.json";

  static void WriteJson(string path, object o) {
    var tmp = path + ".tmp";
    File.WriteAllText(tmp, JsonSerializer.Serialize(o));
    File.Move(tmp, path, true);
  }

  // the whole helper: request -> guards -> write / backup -> result; 0 on success
  public static int Run(IDiskSystem sys, string dir, CancellationToken cancel = default) {
    SdResult res;
    try {
      var req = JsonSerializer.Deserialize<SdRequest>(File.ReadAllText(Path.Combine(dir, RequestFile)))
                ?? throw new SdWriteException("no request");
      var chosen = new DiskInfo(req.Disk, BusType.Unknown, true, req.Size, "", req.Serial, req.Instance, false, false, Array.Empty<VolumeInfo>());
      var now = sys.List().FirstOrDefault(d => d.Number == req.Disk) ?? throw new SdWriteException("the card is gone");
      chosen = chosen with { Bus = now.Bus, Model = now.Model };
      DateTime last = DateTime.MinValue;
      Action<long, long, string> prog = (d, t, s) => {
        if ((DateTime.UtcNow - last).TotalMilliseconds < 250 && d < t) return;
        last = DateTime.UtcNow;
        WriteJson(Path.Combine(dir, ProgressFile), new SdProgress(s, d, t));
      };
      if (req.Op == "write") {
        var why = DiskGuard.ForWrite(chosen, now, req.NewDisks, req.Typed);   // before the image is even opened
        if (why != null) throw new SdWriteException("refused: " + string.Join("; ", why.Select(DiskGuard.Words)));
        var (stream, length) = ImageSource.Open(req.Image);
        using (stream) SdWriter.Write(sys, chosen, req.NewDisks, req.Typed, stream, length, prog, cancel);
        res = new SdResult(true, "written and read back");
      } else if (req.Op == "backup") {
        if (string.IsNullOrEmpty(req.Out)) throw new SdWriteException("no file to back up into");
        using (var f = File.Create(req.Out)) SdWriter.Backup(sys, chosen, req.NewDisks, f, prog, cancel);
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
