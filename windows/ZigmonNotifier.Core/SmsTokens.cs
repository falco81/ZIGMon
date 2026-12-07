using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core;

/// <summary>(1.8.1) What a part of an SMS is, when it is something to copy on its own.</summary>
public enum SmsTokenKind
{
    /// <summary>A one-time code or a PIN: 4 to 8 digits near "kód", "code", "PIN", "heslo", … ("482 913" → 482913).</summary>
    Code,
    /// <summary>The word after "heslo:" / "password:" (and its kin).</summary>
    Password,
    /// <summary>A phone number (+420 800 123 456, 777123456).</summary>
    Phone,
    /// <summary>A web address.</summary>
    Link,
    /// <summary>An e-mail address.</summary>
    Email,
    /// <summary>A payment's variable symbol (VS).</summary>
    Symbol,
    /// <summary>An amount of money (1 250,50 Kč → 1250,50).</summary>
    Amount,
}

/// <summary>A piece of an SMS: plain text (<see cref="Kind"/> null) or something to copy, with what is copied.</summary>
public sealed record SmsPiece(string Text, SmsTokenKind? Kind = null, string Copy = "")
{
    public bool IsToken => Kind is not null;
}

/// <summary>
/// (1.8.1) Finds, in an SMS, what a person copies out of it - a code, a password, a number, an address - so the
/// card can mark them and copy one with a click. Only here, in this app: nothing is sent anywhere, nothing is
/// remembered. Plain text in, plain text out; never markup. Bounded (the first <see cref="MaxTokens"/> things in the
/// first <see cref="MaxLength"/> characters, every expression with a time limit), so a long or odd message costs nothing.
/// </summary>
public static class SmsTokens
{
    public const int MaxLength = 4000;
    public const int MaxTokens = 24;
    private static readonly TimeSpan Limit = TimeSpan.FromMilliseconds(50);
    private const RegexOptions Opt = RegexOptions.CultureInvariant | RegexOptions.IgnoreCase;

    private static readonly Regex LinkRx = new(@"\b(?:https?://|www\.)[^\s<>""']+", Opt, Limit);
    private static readonly Regex MailRx = new(@"\b[A-Z0-9._%+-]+@[A-Z0-9-]+(?:\.[A-Z0-9-]+)*\.[A-Z]{2,}\b", Opt, Limit);
    // "heslo: Ab3x9", "password = k9#Lm": the word after it, without the sentence's full stop
    private static readonly Regex PasswordRx = new(@"\b(?:heslo|hesla|password|passwd|pwd|passcode|kl[ií][cč]|key)\s*(?:je|is)?\s*[:=]\s*(?<v>[^\s""'„“”]{3,64})", Opt, Limit);
    private static readonly Regex SymbolRx = new(@"\b(?:VS|var\.?\s*symbol|variabiln[ií]\s+symbol)\s*[:.]?\s*(?<v>\d{1,10})\b", Opt, Limit);
    private static readonly Regex PhoneRx = new(@"(?<![\w+])(?:(?:\+|00)\d{3}[ -]?\d{3}[ -]?\d{3}[ -]?\d{3}|(?:\+|00)\d{1,3}[ -]?\d{2,4}(?:[ -]?\d{2,4}){2,3}|[1-9]\d{2}[ -]\d{3}[ -]\d{3}|[67]\d{8})(?![\w])", Opt, Limit);
    private static readonly Regex AmountRx = new(@"(?<![\w,.])\d{1,3}(?:[  .]\d{3})*(?:,\d{1,2}|\.\d{2})?(?:,-)?\s?(?:Kč|Kc|CZK|EUR|€|USD|\$)(?![\w])", Opt, Limit);
    // 4-8 digits, or two groups of 3 or 4 ("482 913", "1234-5678"); a code only with a word that says so near it
    private static readonly Regex DigitsRx = new(@"(?<![\w,.+-])(?:\d{3,4}[ -]\d{3,4}|\d{4,8})(?![\w]|[,.]\d)", Opt, Limit);
    private static readonly Regex CodeWordRx = new(@"k[oó]d|code|pin\b|heslo|password|otp|token|ov[eě][rř]ovac|verifi|potvrzovac|jednor[aá]zov|autoriza|authori|passcode", Opt, Limit);

    /// <summary>The message cut into plain text and the things in it to copy, in order; never null, never empty pieces.</summary>
    public static IReadOnlyList<SmsPiece> Split(string? text)
    {
        text ??= "";
        var found = Find(text);
        var pieces = new List<SmsPiece>();
        int at = 0;
        foreach (var (start, length, kind, copy) in found)
        {
            if (start > at) pieces.Add(new SmsPiece(text[at..start]));
            pieces.Add(new SmsPiece(text.Substring(start, length), kind, copy));
            at = start + length;
        }
        if (at < text.Length) pieces.Add(new SmsPiece(text[at..]));
        return pieces;
    }

    /// <summary>The things to copy, each once (by what is copied), in order: for the row of chips under the message.</summary>
    public static IReadOnlyList<SmsPiece> Distinct(IEnumerable<SmsPiece> pieces)
    {
        var seen = new HashSet<string>(StringComparer.Ordinal);
        return pieces.Where(p => p.IsToken && seen.Add(p.Kind + "\n" + p.Copy)).ToList();
    }

    /// <summary>The code a "big code" card shows: the first code, else the first password - null when there is none.</summary>
    public static SmsPiece? MainCode(IEnumerable<SmsPiece> pieces)
    {
        var list = pieces as IReadOnlyList<SmsPiece> ?? pieces.ToList();
        return list.FirstOrDefault(p => p.Kind == SmsTokenKind.Code) ?? list.FirstOrDefault(p => p.Kind == SmsTokenKind.Password);
    }

    /// <summary>The short word for a kind, as the chips and the "Copied" note say it.</summary>
    public static string Label(SmsTokenKind kind) => kind switch
    {
        SmsTokenKind.Code => "Code",
        SmsTokenKind.Password => "Password",
        SmsTokenKind.Phone => "Number",
        SmsTokenKind.Link => "Link",
        SmsTokenKind.Email => "E-mail",
        SmsTokenKind.Symbol => "VS",
        SmsTokenKind.Amount => "Amount",
        _ => "",
    };

    /// <summary>A code as a "big code" card shows it: in groups of three (or four), "482913" → "482 913".</summary>
    public static string Grouped(string code)
    {
        if (code.Length < 6 || !code.All(char.IsAsciiDigit)) return code;
        int g = code.Length % 3 == 0 ? 3 : code.Length % 4 == 0 ? 4 : 3;
        var sb = new StringBuilder();
        for (int i = 0; i < code.Length; i++)
        {
            if (i > 0 && i % g == 0) sb.Append(' ');
            sb.Append(code[i]);
        }
        return sb.ToString();
    }

    private static List<(int Start, int Length, SmsTokenKind Kind, string Copy)> Find(string text)
    {
        var taken = new List<(int Start, int Length, SmsTokenKind Kind, string Copy)>();
        if (text.Length == 0) return taken;
        string t = text.Length > MaxLength ? text[..MaxLength] : text;

        bool Free(int s, int l) => taken.All(x => s + l <= x.Start || s >= x.Start + x.Length);
        void Add(int s, int l, SmsTokenKind k, string copy)
        {
            if (l > 0 && copy.Length > 0 && Free(s, l)) taken.Add((s, l, k, copy));
        }

        try
        {
            foreach (Match m in LinkRx.Matches(t))
            {
                string v = TrimEnd(m.Value);
                Add(m.Index, v.Length, SmsTokenKind.Link, v);
            }
            foreach (Match m in MailRx.Matches(t)) Add(m.Index, m.Length, SmsTokenKind.Email, m.Value);
            foreach (Match m in PasswordRx.Matches(t))
            {
                var g = m.Groups["v"];
                string v = TrimEnd(g.Value);
                if (v.Length >= 3) Add(g.Index, v.Length, v.All(char.IsAsciiDigit) ? SmsTokenKind.Code : SmsTokenKind.Password, v);
            }
            foreach (Match m in SymbolRx.Matches(t))
            {
                var g = m.Groups["v"];
                Add(g.Index, g.Length, SmsTokenKind.Symbol, g.Value);
            }
            foreach (Match m in PhoneRx.Matches(t)) Add(m.Index, m.Length, SmsTokenKind.Phone, Squeeze(m.Value, keepPlus: true));
            foreach (Match m in AmountRx.Matches(t)) Add(m.Index, m.Length, SmsTokenKind.Amount, AmountValue(m.Value));
            foreach (Match m in DigitsRx.Matches(t))
            {
                if (!NearCodeWord(t, m.Index, m.Length)) continue;
                string v = Squeeze(m.Value, keepPlus: false);
                if (v.Length is >= 4 and <= 8) Add(m.Index, m.Length, SmsTokenKind.Code, v);
            }
        }
        catch (RegexMatchTimeoutException)
        {
            // an odd message: what was found so far, the rest as plain text
        }
        return taken.OrderBy(x => x.Start).Take(MaxTokens).ToList();
    }

    /// <summary>A word that says "code" in the 60 characters before the digits, or the 30 after them.</summary>
    private static bool NearCodeWord(string t, int start, int length)
    {
        int from = Math.Max(0, start - 60), to = Math.Min(t.Length, start + length + 30);
        try
        {
            return CodeWordRx.IsMatch(t[from..start]) || CodeWordRx.IsMatch(t[(start + length)..to]);
        }
        catch (RegexMatchTimeoutException)
        {
            return false;
        }
    }

    /// <summary>A link or a password without the sentence's end: "www.x.cz." → "www.x.cz", "(heslo: ab1)" → "ab1".</summary>
    private static string TrimEnd(string v)
    {
        int n = v.Length;
        while (n > 0 && ".,;:!?)]}>»“”\"'".IndexOf(v[n - 1]) >= 0) n--;
        return v[..n];
    }

    private static string Squeeze(string v, bool keepPlus)
    {
        var sb = new StringBuilder(v.Length);
        foreach (char c in v)
            if (char.IsAsciiDigit(c) || (keepPlus && c == '+' && sb.Length == 0)) sb.Append(c);
        return sb.ToString();
    }

    /// <summary>"1 250,50 Kč" → "1250,50"; "99,- Kč" → "99"; "12.50 EUR" → "12.50".</summary>
    private static string AmountValue(string v)
    {
        var sb = new StringBuilder();
        foreach (char c in v)
        {
            if (char.IsAsciiDigit(c)) sb.Append(c);
            else if ((c == ',' || c == '.') && sb.Length > 0) sb.Append(c);
            else if (!char.IsWhiteSpace(c) && c != ' ' && sb.Length > 0 && c != '-') break;
        }
        string s = sb.ToString().TrimEnd(',', '.');
        // thousands written with a dot ("1.250 Kč"): the dot is not a decimal point when three digits follow it at the end
        var parts = s.Split('.');
        if (parts.Length > 1 && parts.Skip(1).All(p => p.Length == 3) && !s.Contains(',')) s = string.Concat(parts);
        return s;
    }
}

/// <summary>(1.8.1) How an SMS marks the things to copy (Settings → SMS pop-ups → "Codes, numbers and links").</summary>
public static class SmsHighlight
{
    /// <summary>A: as a link - the card's colour, a dashed line under it (the default).</summary>
    public const string Link = "link";
    /// <summary>B: each one in a chip of its own, with a copy mark.</summary>
    public const string Chip = "chip";
    /// <summary>C: a highlighter's stroke in the text, and a row of chips under the message.</summary>
    public const string Marker = "marker";
    /// <summary>D: a one-time code large under the message, the rest as links.</summary>
    public const string BigCode = "code";
    public const string Default = Link;

    public static readonly IReadOnlyList<(string Id, string Name, string Note)> All = new[]
    {
        (Link, "Link", "In the card's colour with a dashed line under it; the quietest."),
        (Chip, "Chip", "Each one in a chip of its own, with a copy mark."),
        (Marker, "Highlighter + chips", "A highlighter's stroke in the text, and a row of chips under the message to click."),
        (BigCode, "Big code", "A one-time code large under the message, the rest as links."),
    };

    public static string Clean(string? id) => All.Any(x => x.Id == id) ? id! : Default;

    /// <summary>(1.8.2) How tall a chip in the text is, for a message in this size of letters.</summary>
    public static double ChipHeight(double fontSize) => Math.Ceiling(fontSize * 1.5) + 2;

    /// <summary>(1.8.2) The height of a line of the message in this style: chips get the room they take and a
    /// gap between two lines of them, so the chip of one line never covers the chip of the next.</summary>
    public static double LineFor(string? style, double fontSize, double lineHeight) =>
        Clean(style) == Chip ? Math.Max(lineHeight, ChipHeight(fontSize) + 7) : lineHeight;

    /// <summary>(1.8.3) What a pill takes in width besides its words: the padding (10 + 9), the copy mark (11) and
    /// the gap to it (6), the frame (2) and the margin either side (2 + 2).</summary>
    public const double PillExtraWidth = 10 + 9 + 11 + 6 + 2 + 4;

    /// <summary>(1.8.3) Where the words sit in a pill of <see cref="ChipHeight"/>: the middle of their capitals and
    /// digits on the pill's middle, so there is as much room above them as below, and the pill's baseline (from its
    /// top) on the words' own, so the words in the pill sit on the same line as the words of the sentence.</summary>
    /// <param name="fontSize">The size of the pill's words.</param>
    /// <param name="baseline">The face's baseline, a fraction of the size (FontFamily.Baseline).</param>
    /// <param name="capsHeight">The face's capital height, a fraction of the size (GlyphTypeface.CapsHeight).</param>
    public static (double Height, double TextTop, double Baseline) PillLayout(double messageSize, double fontSize, double baseline, double capsHeight)
    {
        double height = ChipHeight(messageSize);
        if (!(baseline > 0 && baseline < 2)) baseline = 0.95;
        if (!(capsHeight > 0.3 && capsHeight < 1.2)) capsHeight = 0.7;
        double inkMiddle = baseline * fontSize - capsHeight * fontSize / 2;   // from the top of the words' line
        double top = Math.Round(height / 2 - inkMiddle, 1);
        return (height, top, top + baseline * fontSize);
    }
}
