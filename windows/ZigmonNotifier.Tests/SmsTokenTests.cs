using System;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.8.1: the codes, numbers and links in an SMS, to copy with a click; how they are marked is a setting
/// ("link" by default). Every message here is made up.</summary>
public class SmsTokenTests
{
    private static readonly DateTimeOffset Now = new(2026, 12, 7, 12, 0, 0, TimeSpan.Zero);

    private static (string Text, SmsTokenKind Kind, string Copy)[] Tokens(string sms) =>
        SmsTokens.Split(sms).Where(p => p.IsToken).Select(p => (p.Text, p.Kind!.Value, p.Copy)).ToArray();

    [Fact]
    public void ALoginCodeIsFoundAndCopiedWithoutItsSpace()
    {
        var t = Tokens("Dobry den, pro prihlaseni do sluzeb Vasi banky pouzijte kod 482 913. Svuj kod nikomu nesdelujte.");
        Assert.Equal(new[] { ("482 913", SmsTokenKind.Code, "482913") }, t);
        t = Tokens("Dobry den, pro prihlaseni pouzijte kod 615688. Vas operator");
        Assert.Equal(new[] { ("615688", SmsTokenKind.Code, "615688") }, t);
        t = Tokens("Your verification code is 1234-5678");
        Assert.Equal("12345678", Assert.Single(t).Copy);
        t = Tokens("4821 je Váš ověřovací kód");
        Assert.Equal("4821", Assert.Single(t).Copy);
    }

    [Fact]
    public void DigitsWithNoWordForACodeAreLeftAlone()
    {
        Assert.Empty(Tokens("Zasilka 2025 dorazi v pondeli mezi 8 a 12."));
        Assert.Empty(Tokens("Teplota 1234 stupnu, rok 2026"));
        // a date or a time is not a code, even beside the word
        Assert.Empty(Tokens("Kod plati do 12.12.2026 12:30"));
    }

    [Fact]
    public void PhoneNumbersLinksMailsPasswordsSymbolsAndAmounts()
    {
        var t = Tokens("Volejte +420 800 123 456 nebo 777123456, pište na podpora@banka.example, viz https://banka.example/x?a=1.");
        Assert.Contains(("+420 800 123 456", SmsTokenKind.Phone, "+420800123456"), t);
        Assert.Contains(("777123456", SmsTokenKind.Phone, "777123456"), t);
        Assert.Contains(("podpora@banka.example", SmsTokenKind.Email, "podpora@banka.example"), t);
        Assert.Contains(("https://banka.example/x?a=1", SmsTokenKind.Link, "https://banka.example/x?a=1"), t);

        t = Tokens("Vase nove heslo: Ab3x9k. Zmente ho.");
        Assert.Equal(new[] { ("Ab3x9k", SmsTokenKind.Password, "Ab3x9k") }, t);
        t = Tokens("PIN: 1234");
        Assert.Equal(new[] { ("1234", SmsTokenKind.Code, "1234") }, t);

        t = Tokens("Zaplatte 1 250,50 Kč na ucet, VS 20261207.");
        Assert.Contains(("1 250,50 Kč", SmsTokenKind.Amount, "1250,50"), t);
        Assert.Contains(("20261207", SmsTokenKind.Symbol, "20261207"), t);
    }

    [Fact]
    public void ThePiecesPutTogetherAreTheMessage()
    {
        const string sms = "Kod 482 913, volejte 800 123 456 nebo www.banka.example.\nDekujeme";
        var p = SmsTokens.Split(sms);
        Assert.Equal(sms, string.Concat(p.Select(x => x.Text)));
        Assert.DoesNotContain(p, x => x.Text.Length == 0);
        Assert.Empty(SmsTokens.Split(""));
        Assert.Empty(SmsTokens.Split(null));
    }

    [Fact]
    public void ALongOrOddMessageCostsNothing()
    {
        string sms = string.Concat(Enumerable.Repeat("kod 123456 a ", 2000));
        var started = DateTime.UtcNow;
        var p = SmsTokens.Split(sms);
        Assert.True(DateTime.UtcNow - started < TimeSpan.FromSeconds(1));
        Assert.Equal(sms, string.Concat(p.Select(x => x.Text)));
        Assert.True(p.Count(x => x.IsToken) <= SmsTokens.MaxTokens);
        string odd = new string('a', 5000) + "@" + new string('b', 3000);
        Assert.Equal(odd, string.Concat(SmsTokens.Split(odd).Select(x => x.Text)));
    }

    [Fact]
    public void TheBigCodeAndTheChips()
    {
        var p = SmsTokens.Split("Kod 482913, znovu kod 482913, volejte 777123456.");
        Assert.Equal("482913", SmsTokens.MainCode(p)!.Copy);
        Assert.Equal(new[] { "482913", "777123456" }, SmsTokens.Distinct(p).Select(x => x.Copy));
        Assert.Null(SmsTokens.MainCode(SmsTokens.Split("Volejte 777123456")));
        Assert.Equal("482 913", SmsTokens.Grouped("482913"));
        Assert.Equal("1234 5678", SmsTokens.Grouped("12345678"));
        Assert.Equal("4821", SmsTokens.Grouped("4821"));
    }

    [Fact]
    public void TheStyleIsLinkByDefaultAndKeptInSettings()
    {
        Assert.Equal("link", new NotifierSettings().SmsHighlight);
        Assert.Equal(new[] { "link", "chip", "marker", "code" }, SmsHighlight.All.Select(x => x.Id));
        var path = Path.Combine(Path.GetTempPath(), "zn-" + Guid.NewGuid().ToString("N"), "settings.json");
        try
        {
            var store = new SettingsStore(path);
            var s = store.Load(Now);
            Assert.Equal("link", s.SmsHighlight);
            s.SmsHighlight = "code";
            store.Save(s);
            Assert.Equal("code", new SettingsStore(path).Load(Now).SmsHighlight);
            File.WriteAllText(path, "{\"format\":1,\"smsHighlight\":\"rubbish\"}");
            Assert.Equal("link", new SettingsStore(path).Load(Now).SmsHighlight);
        }
        finally
        {
            Directory.Delete(Path.GetDirectoryName(path)!, true);
        }
    }

    [Fact]
    public void ChipsInTheTextHaveRoomAndNeverCoverTheNextLine()
    {
        // 1.8.2: the chips of two lines overlapped - a line was as tall as the words, a chip taller
        foreach (var (size, line) in new[] { (14.0, 20.0), (15.0, 22.0), (13.0, 18.0) })
        {
            double chip = SmsHighlight.ChipHeight(size), got = SmsHighlight.LineFor("chip", size, line);
            Assert.True(chip >= size * 1.4, $"a chip holds its words at {size}");
            Assert.True(got >= chip + 6, $"{got} leaves a gap under a {chip} chip");
            foreach (var other in new[] { "link", "marker", "code", "rubbish" })
                Assert.Equal(line, SmsHighlight.LineFor(other, size, line));
        }
        string view = File.ReadAllText(Path.Combine(Views, "SmsTextView.cs"));
        Assert.Contains("LineHeight = SmsHighlight.LineFor(style, fontSize, lineHeight)", view);
        Assert.Contains("Height = SmsHighlight.ChipHeight(fontSize)", view);
    }

    [Fact]
    public void APillHoldsItsWordsInTheMiddleOnTheSentencesLineAndCopiesWhereverClicked()
    {
        // 1.8.3: the words sat high in the chip and the copy mark low; a click had to hit the words or the mark
        foreach (var (msg, baseline, caps) in new[] { (14.0, 0.95, 0.7), (15.0, 1.02, 0.66), (13.0, 0.9, 0.72), (14.0, double.NaN, 0) })
        {
            double size = msg - 1;
            var (h, top, bl) = SmsHighlight.PillLayout(msg, size, baseline, caps);
            double b = double.IsNaN(baseline) ? 0.95 : baseline, c = caps > 0 ? caps : 0.7;
            Assert.Equal(SmsHighlight.ChipHeight(msg), h);
            double inkTop = bl - c * size, inkBottom = bl;
            Assert.True(Math.Abs(inkTop - (h - inkBottom)) <= 0.21, $"{inkTop} above, {h - inkBottom} below at {msg}");
            Assert.True(inkTop > 2 && inkBottom < h - 2, "the words stay inside the frame");
            Assert.Equal(top + b * size, bl, 6);
        }
        string view = File.ReadAllText(Path.Combine(Views, "SmsTextView.cs"));
        int at = view.IndexOf("private static Inline InlineChip(", StringComparison.Ordinal);
        string chip = view[at..view.IndexOf("private static UIElement RowChip(", at, StringComparison.Ordinal)];
        Assert.Contains("TextBlock.SetBaselineOffset(chip, baseline)", chip);
        Assert.Contains("BaselineAlignment = BaselineAlignment.Baseline", chip);
        Assert.DoesNotContain("BaselineAlignment.Center", chip);
        Assert.Contains("CornerRadius = new CornerRadius(height / 2)", chip);   // D: a pill
        // the whole pill takes the press and copies on the release over it; its words and mark never take the mouse
        Assert.Contains("chip.PreviewMouseLeftButtonDown", chip);
        Assert.Contains("chip.CaptureMouse()", chip);
        Assert.Contains("if (inside) copy(p);", chip);
        Assert.Equal(3, System.Text.RegularExpressions.Regex.Matches(chip, @"IsHitTestVisible = false").Count);
        Assert.Contains("Width = SmsHighlight.PillExtraWidth", view);
    }

    [Fact]
    public void APillsWordsDoNotTakeTheMessagesTallLine()
    {
        // 1.8.4: the paragraph's tall line (LineFor, room for the pills) is inherited by the TextBlocks inside a pill;
        // in it the words and the copy mark sank to the pill's bottom and were cut off
        string view = File.ReadAllText(Path.Combine(Views, "SmsTextView.cs"));
        int at = view.IndexOf("private static Inline InlineChip(", StringComparison.Ordinal);
        string chip = view[at..view.IndexOf("private static UIElement RowChip(", at, StringComparison.Ordinal)];
        Assert.Contains("OwnLine(words);", chip);
        Assert.Contains("OwnLine(glyph);", chip);
        int own = view.IndexOf("private static void OwnLine(TextBlock t)", StringComparison.Ordinal);
        Assert.True(own > 0);
        string body = view[own..view.IndexOf('}', own)];
        Assert.Contains("t.LineHeight = double.NaN;", body);
        Assert.Contains("t.LineStackingStrategy = LineStackingStrategy.MaxHeight;", body);
    }

    private static string Views => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views");

    [Fact]
    public void TheCardsTextCanBeSelectedAndTheStyleChosen()
    {
        // the SMS card: the message is selectable text (Ctrl+C), drawn by SmsTextView, not a plain TextBlock
        var card = XDocument.Load(Path.Combine(Views, "SmsWindow.xaml"));
        Assert.DoesNotContain(card.Descendants(), e => e.Name.LocalName == "TextBlock" && (string?)e.Attribute(XName.Get("Name", "http://schemas.microsoft.com/winfx/2006/xaml")) == "Body");
        Assert.Contains(card.Descendants(), e => (string?)e.Attribute(XName.Get("Name", "http://schemas.microsoft.com/winfx/2006/xaml")) == "CopiedToast");
        string code = File.ReadAllText(Path.Combine(Views, "SmsWindow.xaml.cs"));
        Assert.Contains("SmsTextView.Build(", code);
        string view = File.ReadAllText(Path.Combine(Views, "SmsTextView.cs"));
        Assert.Contains("IsDocumentEnabled = true", view);
        Assert.Contains("ApplicationCommands.Copy", view);
        // Messages draws its bubbles with the same code
        Assert.Contains("SmsTextView.Build(", File.ReadAllText(Path.Combine(Views, "MessagesWindow.xaml.cs")));
        // Settings → SMS pop-ups: the four choices
        var settings = XDocument.Load(Path.Combine(Views, "SettingsWindow.xaml"));
        Assert.Contains(settings.Descendants(), e => (string?)e.Attribute(XName.Get("Name", "http://schemas.microsoft.com/winfx/2006/xaml")) == "SmsHighlightChoices");
        Assert.Matches(new Regex(@"SmsHighlight\.All"), File.ReadAllText(Path.Combine(Views, "SettingsWindow.xaml.cs")));
    }
}
