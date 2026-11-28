using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;

namespace ZigmonNotifier.Core;

/// <summary>
/// (1.4.2) The contacts' limits, as ZIGMon checks them (zigmon.py contact_clean, CONTACTS_MOST,
/// CONTACTS_IMPORT_BYTES). The app checks first so a mistake is said beside its field; ZIGMon
/// checks again and its word is the last one.
/// </summary>
public static class ContactLimits
{
    public const int Name = 80;
    public const int Numbers = 5;
    public const int Label = 20;
    public const int Group = 40;
    public const int Note = 200;
    public const int Contacts = 2000;
    public const int ImportBytes = 2 * 1024 * 1024;
    /// <summary>A phone number has 6-15 digits, as ZIGMon's contact_number takes it.</summary>
    public const int DigitsMin = 6, DigitsMax = 15;
}

/// <summary>Which field a problem is in, so the editor can mark it.</summary>
public enum ContactField { None, Name, Number, Label, Group, Note }

public sealed record ContactProblem(ContactField Field, string Message, int Index = -1);

/// <summary>One number row of the editor, as typed.</summary>
public sealed class NumberDraft
{
    public string Label { get; set; } = "";
    public string Number { get; set; } = "";
}

/// <summary>
/// (1.4.2) A contact being written in the editor: the fields as typed, checked as ZIGMon checks
/// them (<see cref="Validate"/>) and sent as ZIGMon takes them (<see cref="ToWire"/>).
/// </summary>
public sealed class ContactDraft
{
    /// <summary>Null for a new contact.</summary>
    public string? Id { get; set; }
    public string Name { get; set; } = "";
    public List<NumberDraft> Numbers { get; set; } = new();
    public string Group { get; set; } = "";
    public string Note { get; set; } = "";
    public bool Favourite { get; set; }

    public bool IsNew => Id is null;

    public static ContactDraft New() => new() { Numbers = { new NumberDraft { Label = ContactLabels.ForRow(0) } } };

    public static ContactDraft From(Contact c) => new()
    {
        Id = c.Id, Name = c.Name, Group = c.Group, Note = c.Note, Favourite = c.Favourite,
        Numbers = c.Numbers.Select(n => new NumberDraft { Label = n.Label, Number = n.Number }).ToList(),
    };

    /// <summary>Whether another row may be added (at most five).</summary>
    public bool CanAddNumber => Numbers.Count < ContactLimits.Numbers;

    public NumberDraft AddNumber()
    {
        var n = new NumberDraft { Label = ContactLabels.ForRow(Numbers.Count) };
        if (CanAddNumber) Numbers.Add(n);
        return n;
    }

    /// <summary>The rows with something typed in their number.</summary>
    public IReadOnlyList<NumberDraft> Filled => Numbers.Where(n => n.Number.Trim().Length > 0).ToList();

    /// <summary>
    /// The first thing ZIGMon would refuse, or null: a name (1-80 characters, no other contact of
    /// that name, ignoring case), 1-5 phone numbers (each 6-15 digits, a label of at most 20), a group
    /// of at most 40 characters, a note of at most 200.
    /// </summary>
    public ContactProblem? Validate(ContactBook? book = null)
    {
        string name = ContactText.Line(Name);
        if (name.Length == 0) return new(ContactField.Name, "A contact needs a name.");
        if (name.Length > ContactLimits.Name) return new(ContactField.Name, "A name is at most " + ContactLimits.Name + " characters.");
        if (book is not null && book.Contacts.Any(c => c.Id != Id && ContactSearch.SameName(c.Name, name)))
            return new(ContactField.Name, "There is already a contact called " + name + ".");
        int filled = 0;
        var seen = new List<string>();
        for (int i = 0; i < Numbers.Count; i++)
        {
            var row = Numbers[i];
            string typed = row.Number.Trim();
            if (typed.Length == 0) continue;
            filled++;
            string n = ContactNumbers.Normalize(typed);
            if (n.Length == 0)
                return new(ContactField.Number, SafeText.Clean(typed, 30) + " does not look like a phone number.", i);
            if (ContactText.Line(row.Label).Length > ContactLimits.Label)
                return new(ContactField.Label, "A label is at most " + ContactLimits.Label + " characters.", i);
            seen.Add(n);
        }
        if (filled == 0) return new(ContactField.Number, "A contact needs at least one phone number.", 0);
        if (seen.Select(ContactNumbers.Key).Distinct().Count() > ContactLimits.Numbers)
            return new(ContactField.Number, "At most " + ContactLimits.Numbers + " numbers.");
        if (ContactText.Line(Group).Length > ContactLimits.Group)
            return new(ContactField.Group, "A group is at most " + ContactLimits.Group + " characters.");
        if (ContactText.Lines(Note).Length > ContactLimits.Note)
            return new(ContactField.Note, "A note is at most " + ContactLimits.Note + " characters.");
        if (IsNew && book is not null && book.Contacts.Count >= ContactLimits.Contacts)
            return new(ContactField.None, "The address book is full (" + ContactLimits.Contacts + " contacts).");
        return null;
    }

    /// <summary>What goes in the save's "contact": trimmed, empty rows left out, the numbers as typed (ZIGMon writes them its way).</summary>
    public WireContact ToWire() => new(
        Id,
        ContactText.Line(Name),
        Numbers.Where(n => n.Number.Trim().Length > 0)
            .Select(n => new ContactNumber(ContactText.Line(n.Label), n.Number.Trim())).ToList(),
        ContactText.Line(Group),
        ContactText.Lines(Note),
        Favourite);
}

/// <summary>A contact as the save sends it.</summary>
public sealed record WireContact(string? Id, string Name, IReadOnlyList<ContactNumber> Numbers, string Group, string Note, bool Favourite);

/// <summary>Text as ZIGMon keeps a contact's (contact_text): control marks out, spaces folded.</summary>
public static class ContactText
{
    public static string Line(string? s)
    {
        string c = SafeText.Clean(s, 10000);
        var sb = new StringBuilder(c.Length);
        bool space = false;
        foreach (char ch in c)
        {
            if (char.IsWhiteSpace(ch)) { space = sb.Length > 0; continue; }
            if (space) sb.Append(' ');
            space = false;
            sb.Append(ch);
        }
        return sb.ToString();
    }

    /// <summary>A note: lines kept (at most one empty line between two), each folded.</summary>
    public static string Lines(string? s)
    {
        string t = (s ?? "").Replace("\r\n", "\n", StringComparison.Ordinal).Replace('\r', '\n');
        var lines = t.Split('\n').Select(Line).ToList();
        var outLines = new List<string>();
        int empty = 0;
        foreach (var l in lines)
        {
            if (l.Length == 0) { if (++empty > 1) continue; }
            else empty = 0;
            outLines.Add(l);
        }
        return string.Join("\n", outLines).Trim('\n');
    }
}

/// <summary>A contact's number, as ZIGMon's contact_number takes it.</summary>
public static class ContactNumbers
{
    /// <summary>
    /// "+420 777 123 456", "00420777123456", "tel:+420…;ext=1" → "+420777123456"; "777 123 456" →
    /// "777123456"; "" when it is not a phone number (letters, or not 6-15 digits).
    /// </summary>
    public static string Normalize(string? typed)
    {
        string s = (typed ?? "").Trim();
        if (s.Length == 0 || s.Length > 64) return "";
        if (s.StartsWith("tel:", StringComparison.OrdinalIgnoreCase)) s = s[4..];
        int semi = s.IndexOf(';');
        if (semi >= 0) s = s[..semi];
        if (s.Any(char.IsLetter)) return "";
        var sb = new StringBuilder();
        foreach (char c in s)
        {
            if (char.IsAsciiDigit(c)) sb.Append(c);
            else if (c == '+' && sb.Length == 0) sb.Append(c);
        }
        string n = sb.ToString();
        if (n.StartsWith("00", StringComparison.Ordinal)) n = "+" + n[2..];
        int digits = n.Count(char.IsAsciiDigit);
        return digits is >= ContactLimits.DigitsMin and <= ContactLimits.DigitsMax ? n : "";
    }

    /// <summary>The same phone however it was typed.</summary>
    public static string Key(string? typed) => Normalize(typed) is { Length: > 0 } n ? n : SmsNumbers.Key(typed);

    /// <summary>"+420777123456" → "+420 777 123 456", "777123456" → "777 123 456"; anything else as it is.</summary>
    public static string Pretty(string? number)
    {
        string n = number ?? "";
        if (n.Length == 13 && n[0] == '+' && n.Skip(1).All(char.IsAsciiDigit))
            return n[..4] + " " + n[4..7] + " " + n[7..10] + " " + n[10..];
        if (n.Length == 9 && n.All(char.IsAsciiDigit)) return n[..3] + " " + n[3..6] + " " + n[6..];
        return n;
    }
}

/// <summary>The labels offered for a number, as the ZIGMon page offers them.</summary>
public static class ContactLabels
{
    public static readonly IReadOnlyList<string> Common = new[] { "mobile", "home", "work", "work mobile", "main", "other" };

    /// <summary>What a new row is labelled: the first "mobile", the others "home".</summary>
    public static string ForRow(int index) => index == 0 ? "mobile" : "home";

    /// <summary>
    /// The suggestions while a label is typed: the common ones and those the book already uses,
    /// each once (ignoring case), the ones starting with what is typed first, then those containing
    /// it; accents and case ignored. Empty typing offers them all.
    /// </summary>
    public static IReadOnlyList<string> Suggest(string? typed, ContactBook? book = null, int max = 8)
    {
        var all = new List<string>();
        foreach (var l in Common.Concat(Used(book)))
            if (l.Length > 0 && !all.Any(x => ContactSearch.Fold(x) == ContactSearch.Fold(l))) all.Add(l);
        string q = ContactSearch.Fold(typed);
        if (q.Length == 0) return all.Take(max).ToList();
        return all.Select(l => (L: l, F: ContactSearch.Fold(l)))
            .Where(x => x.F.Contains(q, StringComparison.Ordinal) && x.F != q)
            .OrderBy(x => x.F.StartsWith(q, StringComparison.Ordinal) ? 0 : 1)
            .Select(x => x.L).Take(max).ToList();
    }

    /// <summary>The labels in the book, most used first.</summary>
    public static IEnumerable<string> Used(ContactBook? book) =>
        (book?.Contacts ?? Array.Empty<Contact>()).SelectMany(c => c.Numbers).Select(n => n.Label)
            .Where(l => l.Length > 0)
            .GroupBy(ContactSearch.Fold).OrderByDescending(g => g.Count()).Select(g => g.First());
}

/// <summary>Finding contacts: accents and case ignored, a number by its digits.</summary>
public static class ContactSearch
{
    private static readonly CompareInfo Czech = CultureInfo.GetCultureInfo("cs-CZ").CompareInfo;

    /// <summary>"Žofie Nováková" → "zofie novakova": the letters without their accents, lower case.</summary>
    public static string Fold(string? s)
    {
        if (string.IsNullOrEmpty(s)) return "";
        string d = s.Normalize(NormalizationForm.FormD);
        var sb = new StringBuilder(d.Length);
        foreach (char c in d)
            if (CharUnicodeInfo.GetUnicodeCategory(c) != UnicodeCategory.NonSpacingMark) sb.Append(c);
        return sb.ToString().Normalize(NormalizationForm.FormC).ToLowerInvariant().Trim();
    }

    public static string Digits(string? s) => new((s ?? "").Where(char.IsAsciiDigit).ToArray());

    public static bool SameName(string? a, string? b) =>
        string.Equals(ContactText.Line(a), ContactText.Line(b), StringComparison.OrdinalIgnoreCase)
        || string.Equals((a ?? "").Trim().ToUpperInvariant(), (b ?? "").Trim().ToUpperInvariant(), StringComparison.Ordinal);

    /// <summary>
    /// Whether a contact has what is searched for: every word of it in the name, the group, the note
    /// or a label (accents and case ignored), or - three digits or more - in one of its numbers.
    /// </summary>
    public static bool Matches(Contact c, string? query)
    {
        string q = Fold(query);
        if (q.Length == 0) return true;
        string digits = Digits(query);
        bool numeric = digits.Length >= 3 && (query ?? "").All(ch => char.IsAsciiDigit(ch) || ch is '+' or ' ' or '-' or '(' or ')' or '/');
        if (numeric) return c.Numbers.Any(n => Digits(n.Number).Contains(digits, StringComparison.Ordinal)
            || (digits.StartsWith("00", StringComparison.Ordinal) && Digits(n.Number).Contains(digits[2..], StringComparison.Ordinal)));
        string hay = Fold(c.Name + " " + c.Group + " " + c.Note + " " + string.Join(" ", c.Numbers.Select(n => n.Label)));
        return q.Split(' ', StringSplitOptions.RemoveEmptyEntries).All(w => hay.Contains(w, StringComparison.Ordinal))
               || (digits.Length >= 3 && c.Numbers.Any(n => Digits(n.Number).Contains(digits, StringComparison.Ordinal)));
    }

    /// <summary>Names in Czech order (Č after C, Ch after H), ignoring case.</summary>
    public static int CompareNames(string? a, string? b) =>
        Czech.Compare(a ?? "", b ?? "", CompareOptions.IgnoreCase);

    /// <summary>The letter a name is listed under: its first letter without the accent, "#" for anything else.</summary>
    public static string Letter(string? name)
    {
        string f = Fold(name);
        if (f.Length == 0) return "#";
        if (f.StartsWith("ch", StringComparison.Ordinal)) return "CH";
        char c = f[0];
        return c is >= 'a' and <= 'z' ? char.ToUpperInvariant(c).ToString() : "#";
    }
}

/// <summary>The chips over the list: everybody, the favourites, each group - with how many each has.</summary>
public sealed record ContactFilter(string Key, string Title, int Count)
{
    public const string All = "all";
    public const string Favourites = "fav";
    public const string GroupPrefix = "g:";

    public bool IsGroup => Key.StartsWith(GroupPrefix, StringComparison.Ordinal);
    public string? Group => IsGroup ? Key[GroupPrefix.Length..] : null;
}

public static class ContactFilters
{
    /// <summary>"Everybody", "Favourites" when there are some, then each group in use (alphabetically).</summary>
    public static IReadOnlyList<ContactFilter> Chips(ContactBook book)
    {
        var list = new List<ContactFilter> { new(ContactFilter.All, "Everybody", book.Contacts.Count) };
        int fav = book.Contacts.Count(c => c.Favourite);
        if (fav > 0) list.Add(new(ContactFilter.Favourites, "Favourites", fav));
        foreach (var g in Groups(book))
            list.Add(new(ContactFilter.GroupPrefix + g, g, book.Contacts.Count(c => SameGroup(c.Group, g))));
        return list;
    }

    /// <summary>The groups in use, each once whatever its case, in Czech alphabetical order.</summary>
    public static IReadOnlyList<string> Groups(ContactBook book)
    {
        var seen = new List<string>();
        foreach (var g in book.Groups.Concat(book.Contacts.Select(c => c.Group)))
            if (g.Length > 0 && !seen.Any(x => SameGroup(x, g)) && book.Contacts.Any(c => SameGroup(c.Group, g))) seen.Add(g);
        seen.Sort(ContactSearch.CompareNames);
        return seen;
    }

    public static bool SameGroup(string? a, string? b) => string.Equals(a ?? "", b ?? "", StringComparison.OrdinalIgnoreCase);

    /// <summary>A filter that no longer has anybody (the last favourite gone, a group emptied) goes back to everybody.</summary>
    public static string Valid(ContactBook book, string? key)
    {
        if (key is null) return ContactFilter.All;
        var chips = Chips(book);
        if (chips.Any(c => c.Key == key)) return key;
        // a group however it is written: "g:RODINA" is the chip "g:rodina"
        if (key.StartsWith(ContactFilter.GroupPrefix, StringComparison.Ordinal))
            return chips.FirstOrDefault(c => c.IsGroup && SameGroup(c.Group, key[ContactFilter.GroupPrefix.Length..]))?.Key ?? ContactFilter.All;
        return ContactFilter.All;
    }

    /// <summary>The contacts the list shows for this chip and this search, in Czech alphabetical order.</summary>
    public static IReadOnlyList<Contact> Apply(ContactBook book, string? filter, string? query)
    {
        string key = Valid(book, filter);
        IEnumerable<Contact> rows = book.Contacts;
        if (key == ContactFilter.Favourites) rows = rows.Where(c => c.Favourite);
        else if (key.StartsWith(ContactFilter.GroupPrefix, StringComparison.Ordinal))
        {
            string g = key[ContactFilter.GroupPrefix.Length..];
            rows = rows.Where(c => SameGroup(c.Group, g));
        }
        return rows.Where(c => ContactSearch.Matches(c, query))
            .OrderBy(c => c.Name, Comparer<string>.Create(ContactSearch.CompareNames)).ToList();
    }
}
