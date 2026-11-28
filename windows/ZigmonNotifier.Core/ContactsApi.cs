using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

// ---- (1.4.2) the contacts changed from the app: ZIGMon 5.59.6, hello.sms.contacts_edit ----------

/// <summary>What an import does with each row: add, bring up to date, leave (the same), skip (with why).</summary>
public enum ImportAction { Add, Update, Same, Skip }

/// <summary>One row of a dry import's plan, as ZIGMon read it from the file.</summary>
public sealed record ImportPlanRow(int Line, string Name, IReadOnlyList<string> Numbers, string Group, ImportAction Action, string Why)
{
    public static ImportAction? ParseAction(string s) => s switch
    {
        "add" => ImportAction.Add, "update" => ImportAction.Update, "same" => ImportAction.Same, "skip" => ImportAction.Skip, _ => null,
    };

    /// <summary>"new", "update", "same", "skip": the badge in the preview.</summary>
    public string Badge => Action switch { ImportAction.Add => "new", ImportAction.Update => "update", ImportAction.Same => "same", _ => "skip" };

    /// <summary>The order the preview lists them in: what changes first.</summary>
    public int Order => Action switch { ImportAction.Add => 0, ImportAction.Update => 1, ImportAction.Skip => 2, _ => 3 };
}

public sealed record ImportSkip(int Line, string Why);

/// <summary>An import's answer: what it did (or, dry, would do).</summary>
public sealed record ContactImportResult(
    int Added, int Updated, int Unchanged, int Removed, IReadOnlyList<ImportSkip> Skipped, int SkippedCount, bool Dry,
    string Mode, int Read, IReadOnlyList<ImportPlanRow> Plan, string Message)
{
    /// <summary>How many contacts change: added, updated and (replace) removed.</summary>
    public int Changes => Added + Updated + (Mode == ContactImport.Replace ? Removed : 0);

    /// <summary>The plan in the preview's order (add, update, skip, same; then by line).</summary>
    public IReadOnlyList<ImportPlanRow> Ordered => Plan.OrderBy(p => p.Order).ThenBy(p => p.Line).ToList();

    /// <summary>The skipped lines that have no row of their own in the plan (a card that could not be read at all).</summary>
    public IReadOnlyList<ImportSkip> SkippedOutsidePlan =>
        Skipped.Where(s => !Plan.Any(p => p.Line == s.Line && p.Action == ImportAction.Skip)).ToList();

    /// <summary>The import button's words: "Import 3 contacts", "Replace with these 12", "Nothing to import".</summary>
    public string ButtonText => Changes == 0 ? "Nothing to import"
        : Mode == ContactImport.Replace ? "Replace with these " + (Added + Updated + Unchanged)
        : "Import " + Changes + (Changes == 1 ? " contact" : " contacts");
}

/// <summary>What ZIGMon answered to a change: done (with the book as it is now), or not, in ZIGMon's words.</summary>
public sealed record ContactEditResult(bool Ok, string Message, ContactBook? Book = null, Contact? Contact = null,
    ContactImportResult? Import = null, int Status = 200)
{
    /// <summary>ZIGMon took the permission away meanwhile (403): the app asks hello again.</summary>
    public bool NotAllowed => Status == 403;
}

/// <summary>Reading a file of contacts for an import: its format and its text.</summary>
public static class ContactImport
{
    public const string Merge = "merge";
    public const string Replace = "replace";
    public const string Vcf = "vcf";
    public const string Csv = "csv";

    /// <summary>What the file picker offers.</summary>
    public const string PickerFilter = "Contacts (*.vcf;*.vcard;*.csv)|*.vcf;*.vcard;*.csv|vCard (*.vcf)|*.vcf;*.vcard|CSV (*.csv)|*.csv";

    private static bool _codePages;

    /// <summary>
    /// A file's bytes as text, and whether it is vCard or CSV: UTF-8 (a BOM dropped) when it reads as
    /// UTF-8, else the Windows code page of Czech (an older Outlook writes that); the extension decides
    /// the format, else whether it starts like a vCard. Null when it is too big or empty.
    /// </summary>
    public static (string Format, string Text)? Read(string? fileName, byte[] bytes)
    {
        if (bytes is null || bytes.Length == 0 || bytes.Length > ContactLimits.ImportBytes) return null;
        string text;
        try
        {
            text = new UTF8Encoding(false, true).GetString(bytes);
        }
        catch (DecoderFallbackException)
        {
            if (!_codePages)
            {
                Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
                _codePages = true;
            }
            text = Encoding.GetEncoding(1250).GetString(bytes);
        }
        if (text.Length > 0 && text[0] == '﻿') text = text[1..];
        string ext = Path.GetExtension(fileName ?? "").ToLowerInvariant();
        string fmt = ext == ".csv" ? Csv : ext is ".vcf" or ".vcard" ? Vcf
            : text[..Math.Min(text.Length, 4096)].Contains("BEGIN:VCARD", StringComparison.OrdinalIgnoreCase) ? Vcf : Csv;
        return (fmt, text);
    }

    /// <summary>Whether a dropped or picked file looks like one to import (by its name).</summary>
    public static bool IsContactsFile(string? fileName) =>
        Path.GetExtension(fileName ?? "").ToLowerInvariant() is ".vcf" or ".vcard" or ".csv";

    /// <summary>"12 kB", "830 B".</summary>
    public static string Size(long bytes) => bytes < 1024 ? bytes + " B" : Math.Round(bytes / 1024.0) + " kB";

    /// <summary>The file name an export is saved under.</summary>
    public static string ExportName(string format, DateTimeOffset now) =>
        "ZIGMon contacts " + now.ToLocalTime().ToString("yyyy-MM-dd", System.Globalization.CultureInfo.InvariantCulture)
        + (format == Csv ? ".csv" : ".vcf");
}

public static partial class ProtocolParser
{
    public const int MaxPlan = 6000;
    public const int MaxSkipped = 500;

    /// <summary>The contact a save answers with ("contact"), checked as the list's are; or null.</summary>
    public static Contact? SavedContact(JsonElement root)
    {
        if (!root.TryGetProperty("contact", out var c) || c.ValueKind != JsonValueKind.Object) return null;
        using var doc = JsonDocument.Parse("{\"contacts\":[" + c.GetRawText() + "]}", DocOptions);
        var book = Contacts(doc.RootElement);
        return book.Contacts.Count == 1 ? book.Contacts[0] : null;
    }

    /// <summary>An import's answer: the counts, what was skipped and why, and (dry) the plan row by row.</summary>
    public static ContactImportResult ImportResult(JsonElement root)
    {
        var skipped = new List<ImportSkip>();
        if (root.TryGetProperty("skipped", out var sk) && sk.ValueKind == JsonValueKind.Array)
            foreach (var s in sk.EnumerateArray())
            {
                if (skipped.Count >= MaxSkipped) break;
                if (s.ValueKind != JsonValueKind.Object) continue;
                skipped.Add(new ImportSkip(Math.Max(0, Int(s, "line") ?? 0), Str(s, "why", 120)));
            }
        var plan = new List<ImportPlanRow>();
        if (root.TryGetProperty("plan", out var pl) && pl.ValueKind == JsonValueKind.Array)
            foreach (var p in pl.EnumerateArray())
            {
                if (plan.Count >= MaxPlan) break;
                if (p.ValueKind != JsonValueKind.Object) continue;
                var action = ImportPlanRow.ParseAction(Str(p, "action", 10));
                if (action is null) continue;
                var nums = new List<string>();
                if (p.TryGetProperty("numbers", out var ns) && ns.ValueKind == JsonValueKind.Array)
                    foreach (var n in ns.EnumerateArray())
                        if (n.ValueKind == JsonValueKind.String && nums.Count < MaxNumbersPerContact)
                            nums.Add(SafeText.Clean(n.GetString(), 30));
                plan.Add(new ImportPlanRow(Math.Max(0, Int(p, "line") ?? 0), Str(p, "name", NameMax), nums,
                    Str(p, "group", Recipients.GroupMax), action.Value, Str(p, "why", 120)));
            }
        string mode = Str(root, "mode", 10) == ContactImport.Replace ? ContactImport.Replace : ContactImport.Merge;
        return new ContactImportResult(N(root, "added"), N(root, "updated"), N(root, "unchanged"), N(root, "removed"),
            skipped, Math.Max(N(root, "skipped_n"), skipped.Count), Bool(root, "dry") == true, mode, N(root, "read"), plan,
            Str(root, "message", 200));
    }

    private static int N(JsonElement o, string name) => Math.Clamp(Int(o, name) ?? 0, 0, 1_000_000);
}

public sealed partial class ZigmonClient
{
    /// <summary>A whole import answer (its plan of up to 5000 rows) and the book: bigger than the other answers.</summary>
    public const int MaxContactsAnswerBytes = 8 * 1024 * 1024;
    /// <summary>What the relay takes as one contacts-save body (a 2 MB file and its escapes).</summary>
    public const int MaxContactsBodyBytes = 6 * 1024 * 1024;
    public static readonly TimeSpan ContactsTimeout = TimeSpan.FromSeconds(90);

    private static readonly JsonWriterOptions BodyOptions = new()
    {
        // UTF-8 as it is: a Czech file stays its own size (it is JSON for ZIGMon, never HTML)
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
    };

    /// <summary>POST contacts-save {"action":"save","contact":{...}}: a new contact (no id) or a change.</summary>
    public Task<ContactEditResult> SaveContactAsync(WireContact contact, CancellationToken cancellationToken) =>
        ContactsPostAsync(w =>
        {
            w.WriteString("action", "save");
            w.WriteStartObject("contact");
            if (contact.Id is { Length: > 0 } id) w.WriteString("id", id);
            w.WriteString("name", contact.Name);
            w.WriteStartArray("numbers");
            foreach (var n in contact.Numbers)
            {
                w.WriteStartObject();
                w.WriteString("label", n.Label);
                w.WriteString("number", n.Number);
                w.WriteEndObject();
            }
            w.WriteEndArray();
            w.WriteString("group", contact.Group);
            w.WriteString("note", contact.Note);
            w.WriteBoolean("favourite", contact.Favourite);
            w.WriteEndObject();
        }, cancellationToken);

    /// <summary>POST contacts-save {"action":"delete","id":"c_…"}.</summary>
    public Task<ContactEditResult> DeleteContactAsync(string id, CancellationToken cancellationToken)
    {
        if (!ContactIds.IsValid(id)) return Task.FromResult(new ContactEditResult(false, "There is no such contact.", Status: 400));
        return ContactsPostAsync(w =>
        {
            w.WriteString("action", "delete");
            w.WriteString("id", id);
        }, cancellationToken);
    }

    /// <summary>POST contacts-save {"action":"import",...}: dry says what it would do (the preview), else it does it.</summary>
    public Task<ContactEditResult> ImportContactsAsync(string format, string text, string mode, bool dry, CancellationToken cancellationToken)
    {
        if (format is not (ContactImport.Vcf or ContactImport.Csv)) return Task.FromResult(new ContactEditResult(false, "Only .vcf and .csv files.", Status: 400));
        if (mode is not (ContactImport.Merge or ContactImport.Replace)) mode = ContactImport.Merge;
        if (string.IsNullOrEmpty(text)) return Task.FromResult(new ContactEditResult(false, "The file is empty.", Status: 400));
        if (Encoding.UTF8.GetByteCount(text) > ContactLimits.ImportBytes)
            return Task.FromResult(new ContactEditResult(false, "The file is larger than 2 MB - export fewer contacts at a time.", Status: 400));
        return ContactsPostAsync(w =>
        {
            w.WriteString("action", "import");
            w.WriteString("format", format);
            w.WriteString("text", text);
            w.WriteString("mode", mode);
            w.WriteBoolean("dry", dry);
        }, cancellationToken);
    }

    /// <summary>GET contacts-export&amp;format=vcf|csv: the file ZIGMon makes (vCard 3.0 or Google's CSV).</summary>
    public async Task<byte[]> ExportContactsAsync(string format, CancellationToken cancellationToken)
    {
        string f = format == ContactImport.Csv ? ContactImport.Csv : ContactImport.Vcf;
        byte[] body = await FetchAsync(Address.Endpoint("contacts-export", "format=" + f), ContactsTimeout, "*/*",
            MaxContactsAnswerBytes, cancellationToken).ConfigureAwait(false);
        if (body.Length > 0 && body[0] == (byte)'{')
        {
            // a JSON refusal that came with 200 (a relay that answers so): its words
            try
            {
                using var doc = ProtocolParser.ParseDocument(body);
                if (!ProtocolParser.IsOk(doc.RootElement))
                    throw new ZigmonException(ZigmonErrorKind.Protocol, _key.Scrub(ProtocolParser.ErrorText(doc.RootElement) ?? "ZIGMon did not export."), 200);
            }
            catch (ZigmonException e) when (e.Status != 200)
            {
                // not JSON after all: a file
            }
        }
        return body;
    }

    private async Task<ContactEditResult> ContactsPostAsync(Action<Utf8JsonWriter> write, CancellationToken cancellationToken)
    {
        var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms, BodyOptions))
        {
            w.WriteStartObject();
            write(w);
            w.WriteEndObject();
        }
        if (ms.Length > MaxContactsBodyBytes)
            return new ContactEditResult(false, "The file is too large to send - export fewer contacts at a time.", Status: 413);
        byte[] body;
        try
        {
            body = await FetchAsync(Address.Endpoint("contacts-save"), ContactsTimeout, "application/json", MaxContactsAnswerBytes,
                cancellationToken, HttpMethod.Post, ms.ToArray(), refusalIsAnAnswer: true, notFoundIsAnAnswer: true).ConfigureAwait(false);
        }
        catch (SmsRefused r)
        {
            return new ContactEditResult(false, Sentence(r.Words), Status: r.Status);
        }
        if (body.Length == 0) return new ContactEditResult(false, "ZIGMon answered with nothing.", Status: 502);
        using var doc = ProtocolParser.ParseDocument(body);
        var root = doc.RootElement;
        if (!ProtocolParser.IsOk(root))
            return new ContactEditResult(false, Sentence(_key.Scrub(ProtocolParser.ErrorText(root) ?? "ZIGMon did not change the contacts.")));
        bool import = root.TryGetProperty("added", out _);
        return new ContactEditResult(true, _key.Scrub(ProtocolParser.Str(root, "message", 200)),
            root.TryGetProperty("contacts", out _) ? ProtocolParser.Contacts(root) : null,
            ProtocolParser.SavedContact(root), import ? ProtocolParser.ImportResult(root) : null);
    }

    /// <summary>ZIGMon's words as a sentence: "there is no such contact" → "There is no such contact."</summary>
    internal static string Sentence(string words)
    {
        string w = (words ?? "").Trim();
        if (w.Length == 0) return w;
        w = char.ToUpper(w[0], System.Globalization.CultureInfo.InvariantCulture) + w[1..];
        return w.EndsWith('.') || w.EndsWith('!') || w.EndsWith('?') || w.EndsWith(')') ? w : w + ".";
    }
}
