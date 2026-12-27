// (1.13.0) The Raspberry Pi SD card window as a wizard, its logic kept here so it is tested without Windows: which disks
// it lists and how (CardTracker, with the card reader or the card plugged in or pulled out while it is open), what the
// confirmation asks, the host name as typed, the steps that may be opened. None of this decides a write on its own: the
// window offers only a Ready card, and every write still goes through DiskGuard.ForWrite in the elevated helper
// (CLAUDE.md "Disk writer").
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core.SdCard;

public enum CardState
{
    Ready,      // put in while the window is open and every guard passes: the only state that can be chosen
    AlreadyIn,  // in since before the window opened: take it out and put it back in
    NoCard,     // a card reader with no card in it
    Refused,    // put in now, but a guard refuses it (the reasons in words)
}

public sealed record CardRow(DiskInfo Disk, CardState State, IReadOnlyList<Refusal> Why)
{
    public bool CanChoose => State == CardState.Ready;
    public string Title => Disk.Model.Length > 0 ? Disk.Model : "A card reader";
    public string Size => Disk.SizeBytes > 0 ? DiskGuard.SizeText(Disk.SizeBytes) : "no card";
    public string Bus => DiskGuard.BusWords(Disk.Bus);
    public string Volumes => string.Join(", ", (Disk.Volumes ?? Array.Empty<VolumeInfo>())
        .Select(v => (v.Letter + " " + v.Label).Trim()).Where(s => s.Length > 0));
    public string Words => State switch
    {
        CardState.Ready => "Ready to be written",
        CardState.AlreadyIn => "It was already in when this window opened: take the card out and put it back in",
        CardState.NoCard => "No card in this reader: put the microSD card in",
        _ => "Not offered: " + string.Join("; ", Why.Select(DiskGuard.Words)),
    };
}

/// <summary>
/// Which disks count as put in while the window is open. The first look's disks that hold media are "already in"; one
/// that later goes away - the card or the whole reader pulled out, or a reader left with no card - is dropped from them,
/// so putting it back in makes it new (the user's own flow: take the card out, put it back). The first look failing makes
/// nothing new, ever (an empty first list would make every disk of the PC look new). The PC's own disks are never listed:
/// only disks on USB, SD or MMC with removable media.
/// </summary>
public sealed class CardTracker
{
    private readonly HashSet<string>? _already;

    public CardTracker(IReadOnlyList<DiskInfo>? first)
    {
        _already = first is null ? null : new HashSet<string>(first.Where(HasMedia).Select(Key));
    }

    public bool FirstLookFailed => _already is null;

    private static bool HasMedia(DiskInfo d) => d.SizeBytes > 0;
    private static string Key(DiskInfo d) => d.Number + "|" + d.Serial + "|" + (d.InstancePath ?? "").ToUpperInvariant();

    /// <summary>A disk the window lists at all: on USB, SD or MMC with removable media, never disk 0.</summary>
    public static bool Listed(DiskInfo d) =>
        d.Number != 0 && d.Removable && (d.Bus == BusType.Usb || d.Bus == BusType.Sd || d.Bus == BusType.Mmc);

    /// <summary>A new look: what went away since is no longer "already in".</summary>
    public void Seen(IReadOnlyList<DiskInfo> now)
    {
        if (_already is null) return;
        var present = new HashSet<string>(now.Where(HasMedia).Select(Key));
        _already.RemoveWhere(k => !present.Contains(k));
    }

    /// <summary>The disk numbers put in while the window is open (what DiskGuard calls new disks).</summary>
    public IReadOnlyCollection<int> NewDisks(IReadOnlyList<DiskInfo> now) =>
        _already is null ? Array.Empty<int>() : now.Where(d => HasMedia(d) && !_already.Contains(Key(d))).Select(d => d.Number).ToList();

    /// <summary>Seen, then each listed disk with its state, Ready ones first.</summary>
    public IReadOnlyList<CardRow> Rows(IReadOnlyList<DiskInfo> now, DateTime? nowUtc = null)
    {
        Seen(now);
        var fresh = NewDisks(now);
        var rows = new List<CardRow>();
        foreach (var d in now.Where(Listed).OrderBy(d => d.Number))
        {
            if (!HasMedia(d)) { rows.Add(new CardRow(d, CardState.NoCard, Array.Empty<Refusal>())); continue; }
            if (!fresh.Contains(d.Number)) { rows.Add(new CardRow(d, CardState.AlreadyIn, new[] { Refusal.NotNew })); continue; }
            var why = DiskGuard.Check(d, fresh, nowUtc);
            rows.Add(new CardRow(d, why.Count == 0 ? CardState.Ready : CardState.Refused, why));
        }
        return rows.OrderBy(r => r.State == CardState.Ready ? 0 : r.State == CardState.Refused ? 1 : 2).ToList();
    }

    /// <summary>The chosen card still there and still Ready (else null: it was taken out or changed).</summary>
    public static DiskInfo? StillChosen(DiskInfo? chosen, IReadOnlyList<CardRow> rows) =>
        chosen is null ? null : rows.FirstOrDefault(r => r.CanChoose && DiskGuard.SameDisk(chosen, r.Disk))?.Disk;
}

public enum SdSource { Zigmon, File, Backup, GitHub }   // (1.13.1) GitHub: the newest release's image, without ZIGMon

/// <summary>The wizard's own rules: the steps, the confirmation, the names.</summary>
public static class SdWizard
{
    public static readonly string[] Steps = { "Image", "Card", "First start", "Write" };

    /// <summary>Whether a step can be opened: Image always; Card once there is an image (or it is a backup); First start
    /// only for a write; Write once a card is chosen.</summary>
    public static bool StepOpen(int step, SdSource src, bool haveImage, bool haveCard) => step switch
    {
        0 => true,
        1 => src == SdSource.Backup || haveImage,
        2 => src != SdSource.Backup && haveImage,
        3 => haveCard && (src == SdSource.Backup || haveImage),
        _ => false,
    };

    /// <summary>The label over the confirmation box (rule 6: the size or the word ERASE typed).</summary>
    public static string ConfirmLabel(long bytes) => "Type " + DiskGuard.SizeText(bytes) + " or ERASE to confirm";

    /// <summary>The Write button: a card, an image, the confirmation typed (a backup needs no confirmation).</summary>
    public static bool CanGo(SdSource src, bool haveImage, DiskInfo? card, string typed, bool busy) =>
        !busy && card is not null && (src == SdSource.Backup || (haveImage && DiskGuard.Confirmed(typed, card.SizeBytes)));

    /// <summary>A host name as typed: lower case, a-z 0-9 and - only (the gateway name keeps its capitals).</summary>
    public static string HostTyped(string? v) => Esp.GatewayConsole.HostClean(v, typing: true);
    public static bool HostOk(string v) => v.Length == 0 || Regex.IsMatch(v, "^[a-z0-9]([a-z0-9-]{0,30}[a-z0-9])?$");

    /// <summary>An admin password's strength, 0 (none) to 4, and its word.</summary>
    public static (int Score, string Words) Strength(string? pw)
    {
        pw ??= "";
        if (pw.Length == 0) return (0, "");
        int s = 0;
        if (pw.Length >= 8) s++;
        if (pw.Length >= 12) s++;
        if (Regex.IsMatch(pw, "[a-z]") && Regex.IsMatch(pw, "[A-Z]")) s++;
        if (Regex.IsMatch(pw, "[0-9]") && Regex.IsMatch(pw, "[^A-Za-z0-9]")) s++;
        if (pw.Length < 8) s = Math.Min(s, 1);
        return (Math.Max(1, s), s <= 1 ? "weak" : s == 2 ? "fair" : s == 3 ? "good" : "strong");
    }

    /// <summary>The Wi-Fi networks Windows sees, from `netsh wlan show networks` (none on a PC without Wi-Fi).</summary>
    public static IReadOnlyList<string> NetshNetworks(string? output)
    {
        var list = new List<string>();
        foreach (Match m in Regex.Matches(output ?? "", @"^\s*SSID \d+\s*:\s*(.*?)\s*$", RegexOptions.Multiline))
        {
            var n = m.Groups[1].Value;
            if (n.Length > 0 && n.Length <= 32 && !list.Contains(n)) list.Add(n);
        }
        return list;
    }

    /// <summary>Speed and the time left of a write, in words.</summary>
    public static string Pace(long done, long total, double seconds)
    {
        if (seconds <= 0.5 || done <= 0) return "";
        double bps = done / seconds;
        string speed = (bps / 1e6).ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) + " MB/s";
        if (total <= done) return speed;
        double left = (total - done) / bps;
        return speed + " · " + (left < 60 ? Math.Max(1, (int)left) + " s left" : (int)(left / 60) + " min " + (int)(left % 60) + " s left");
    }
}
