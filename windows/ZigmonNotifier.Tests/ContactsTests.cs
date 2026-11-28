using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using System.Xml.Linq;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>1.4.2: the contacts edited from the app (windows/PROTOCOL-SMS.md section 2a, ZIGMon 5.59.7).</summary>
public class ContactsParserTests
{
    private static JsonDocument Doc(string json) => ProtocolParser.ParseDocument(Encoding.UTF8.GetBytes(json));

    private const string HelloBase = "\"ok\":true,\"api\":1,\"server\":\"zigmon\",\"version\":\"5.59.7\",\"house\":\"mqtt\",\"boot\":\"ab12\",\"seq\":3";

    [Fact]
    public void HelloSaysContactsEdit()
    {
        using var d = Doc("{" + HelloBase + ",\"sms\":{\"read\":false,\"send\":false,\"contacts\":true,\"contacts_edit\":true,\"ready\":true}}");
        var s = ProtocolParser.Hello(d.RootElement).Sms;
        Assert.True(s.ContactsEdit);
        Assert.True(s.Contacts);
        Assert.Null(s.ContactsLockedReason(edit: true));
        Assert.Null(s.ContactsLockedReason(edit: false));
    }

    [Fact]
    public void EditingImpliesSeeing()
    {
        // a ZIGMon that sends the edit flag alone (or contacts false beside it): the app may still see them
        using var d = Doc("{" + HelloBase + ",\"sms\":{\"contacts\":false,\"contacts_edit\":true}}");
        var s = ProtocolParser.Hello(d.RootElement).Sms;
        Assert.True(s.Contacts);
        Assert.True(s.ContactsEdit);
    }

    [Theory]
    [InlineData(",\"sms\":{\"read\":true,\"send\":true,\"contacts\":true,\"ready\":true}")]         // a 5.59.4 ZIGMon: no flag
    [InlineData(",\"sms\":{\"contacts\":true,\"contacts_edit\":\"yes\"}")]                          // not a bool
    [InlineData(",\"sms\":{\"contacts\":true,\"contacts_edit\":1}")]
    [InlineData(",\"sms\":{\"contacts\":true,\"contacts_edit\":false}")]
    public void WithoutTheFlagItIsReadOnly(string extra)
    {
        using var d = Doc("{" + HelloBase + extra + "}");
        var s = ProtocolParser.Hello(d.RootElement).Sms;
        Assert.False(s.ContactsEdit);
        Assert.True(s.Contacts);
        Assert.Contains("Contacts: edit", s.ContactsLockedReason(edit: true));
        Assert.Contains("Read-only", s.ContactsLockedReason(edit: true));
        Assert.Null(s.ContactsLockedReason(edit: false));
    }

    [Fact]
    public void TheLockedWordsSayWhatToSwitchOn()
    {
        Assert.Contains("5.59.4", SmsPermissions.None.ContactsLockedReason(edit: false));
        var none = new SmsPermissions(true, true, false, true) { Offered = true };
        Assert.Contains("\"Contacts\"", none.ContactsLockedReason(edit: false));
        Assert.Contains("\"Contacts\"", none.ContactsLockedReason(edit: true));
        Assert.Contains("Settings → Messages → Desktop app", none.ContactsLockedReason(edit: false));
    }

    [Fact]
    public void ANoteKeepsItsLines()
    {
        using var d = Doc("{\"ok\":true,\"contacts\":[{\"id\":\"c_5f2a9e\",\"name\":\"Jana\",\"numbers\":[{\"label\":\"\",\"number\":\"+420777123456\"}],"
            + "\"group\":\"\",\"note\":\"one\\r\\ntwo\\u0007\",\"favourite\":false}]}");
        Assert.Equal("one\ntwo", ProtocolParser.Contacts(d.RootElement).Contacts[0].Note);
    }

    [Fact]
    public void ADryImportIsRead()
    {
        using var d = Doc("{\"ok\":true,\"added\":1,\"updated\":1,\"unchanged\":2,\"removed\":3,\"dry\":true,\"mode\":\"replace\",\"read\":5,"
            + "\"skipped\":[{\"line\":9,\"why\":\"no phone number\"},{\"line\":20,\"why\":\"no name\"}],\"skipped_n\":2,"
            + "\"plan\":[{\"line\":4,\"name\":\"Petr Novák\",\"numbers\":[\"+420602111333\"],\"group\":\"\",\"action\":\"same\"},"
            + "{\"line\":9,\"name\":\"Bez čísla\",\"numbers\":[],\"group\":\"\",\"action\":\"skip\",\"why\":\"no phone number\"},"
            + "{\"line\":1,\"name\":\"Žofie Malá\",\"numbers\":[\"+420731555101\"],\"group\":\"Neighbours\",\"action\":\"add\"},"
            + "{\"line\":2,\"name\":\"Jana\",\"numbers\":[\"+420777123456\"],\"group\":\"Family\",\"action\":\"update\"},"
            + "{\"line\":3,\"name\":\"?\",\"action\":\"explode\"}],\"message\":\"1 to add, 1 to update\"}");
        var r = ProtocolParser.ImportResult(d.RootElement);
        Assert.True(r.Dry);
        Assert.Equal(ContactImport.Replace, r.Mode);
        Assert.Equal((1, 1, 2, 3, 2, 5), (r.Added, r.Updated, r.Unchanged, r.Removed, r.SkippedCount, r.Read));
        Assert.Equal(4, r.Plan.Count);                                       // an action it does not know is left out
        Assert.Equal(new[] { "Žofie Malá", "Jana", "Bez čísla", "Petr Novák" }, r.Ordered.Select(p => p.Name));
        Assert.Equal(new[] { "new", "update", "skip", "same" }, r.Ordered.Select(p => p.Badge));
        Assert.Equal(20, Assert.Single(r.SkippedOutsidePlan).Line);           // line 9 has a row of its own
        Assert.Equal(5, r.Changes);                                           // 1 + 1 + 3 removed
        Assert.Equal("Replace with these 4", r.ButtonText);
    }

    [Fact]
    public void TheImportButtonSaysWhatItDoes()
    {
        static ContactImportResult R(int a, int u, string mode) =>
            new(a, u, 0, 0, Array.Empty<ImportSkip>(), 0, true, mode, a + u, Array.Empty<ImportPlanRow>(), "");
        Assert.Equal("Import 1 contact", R(1, 0, ContactImport.Merge).ButtonText);
        Assert.Equal("Import 3 contacts", R(2, 1, ContactImport.Merge).ButtonText);
        Assert.Equal("Nothing to import", R(0, 0, ContactImport.Merge).ButtonText);
    }

    [Fact]
    public void ASavedContactIsReadAsTheListsAre()
    {
        using var d = Doc("{\"ok\":true,\"contact\":{\"id\":\"c_77aa88\",\"name\":\"Kamil\",\"numbers\":[{\"label\":\"mobile\",\"number\":\"+420739000777\"}],"
            + "\"group\":\"Work\",\"note\":\"\",\"favourite\":true}}");
        var c = ProtocolParser.SavedContact(d.RootElement);
        Assert.NotNull(c);
        Assert.Equal(("c_77aa88", "Kamil", true), (c!.Id, c.Name, c.Favourite));
        using var bad = Doc("{\"ok\":true,\"contact\":{\"id\":\"nope\",\"name\":\"Kamil\"}}");
        Assert.Null(ProtocolParser.SavedContact(bad.RootElement));
    }
}

public class ContactsClientTests
{
    private const string Book = "{\"ok\":true,\"message\":\"saved\",\"contact\":{\"id\":\"c_77aa88\",\"name\":\"Kamil Dvořák\",\"numbers\":[{\"label\":\"mobile\",\"number\":\"+420739000777\"}],\"group\":\"Work\",\"note\":\"\",\"favourite\":false},"
        + "\"contacts\":[{\"id\":\"c_77aa88\",\"name\":\"Kamil Dvořák\",\"numbers\":[{\"label\":\"mobile\",\"number\":\"+420739000777\"}],\"group\":\"Work\",\"note\":\"\",\"favourite\":false}],\"groups\":[\"Work\"]}";

    private static WireContact Kamil(string? id = null) => new(id, "Kamil Dvořák",
        new[] { new ContactNumber("mobile", "+420 739 000 777") }, "Work", "two\nlines", true);

    [Fact]
    public async Task SaveSendsTheContactAndTakesTheBook()
    {
        var fake = new FakeZigmon { ContactsAnswer = _ => (200, Book) };
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        var r = await c.SaveContactAsync(Kamil(), default);
        Assert.True(r.Ok);
        Assert.Equal("c_77aa88", r.Contact!.Id);
        Assert.Equal("Kamil Dvořák", Assert.Single(r.Book!.Contacts).Name);
        Assert.Null(r.Import);
        var q = fake.Requests.Last();
        Assert.Contains("api=notifier&do=contacts-save", q.Uri.Query);
        Assert.Equal("POST", fake.Methods.Last());
        Assert.StartsWith("application/json", fake.ContentTypes.Last());
        Assert.Equal(FakeZigmon.GoodKey, q.Headers[AppInfo.KeyHeader]);
        string body = fake.ContactBodies.Single();
        Assert.Contains("Dvořák", body);                                     // UTF-8 as it is, not \u escapes
        Assert.DoesNotContain(FakeZigmon.GoodKey, body);
        using var sent = JsonDocument.Parse(body);
        var root = sent.RootElement;
        Assert.Equal("save", root.GetProperty("action").GetString());
        var contact = root.GetProperty("contact");
        Assert.False(contact.TryGetProperty("id", out _));                  // a new one has none
        Assert.Equal("+420 739 000 777", contact.GetProperty("numbers")[0].GetProperty("number").GetString());
        Assert.Equal("two\nlines", contact.GetProperty("note").GetString());
        Assert.True(contact.GetProperty("favourite").GetBoolean());
        await c.SaveContactAsync(Kamil("c_77aa88"), default);
        using var again = JsonDocument.Parse(fake.ContactBodies.Last());
        Assert.Equal("c_77aa88", again.RootElement.GetProperty("contact").GetProperty("id").GetString());
    }

    [Theory]
    [InlineData(403, "This desktop app may not change the contacts - an administrator allows it in ZIGMon under Settings - Messages - Desktop app (Contacts: edit).")]
    [InlineData(400, "there is already a contact called Kamil Dvořák")]
    [InlineData(404, "there is no such contact")]
    [InlineData(429, "At most 60 changes to the contacts a minute from this desktop app - wait a moment and try again.")]
    public async Task ARefusalComesBackInZigmonsWords(int status, string words)
    {
        var fake = new FakeZigmon { ContactsAnswer = _ => (status, JsonSerializer.Serialize(new { ok = false, error = words })) };
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        var r = await c.SaveContactAsync(Kamil(), default);
        Assert.False(r.Ok);
        Assert.Equal(status, r.Status);
        Assert.Equal(status == 403, r.NotAllowed);
        Assert.StartsWith(char.ToUpperInvariant(words[0]) + words[1..Math.Min(20, words.Length)], r.Message);
        Assert.EndsWith(".", r.Message);
        Assert.Null(r.Book);
    }

    [Fact]
    public async Task DeleteAsksByItsId()
    {
        var fake = new FakeZigmon { ContactsAnswer = _ => (200, "{\"ok\":true,\"message\":\"the contact is removed\",\"contacts\":[],\"groups\":[]}") };
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        var r = await c.DeleteContactAsync("c_77aa88", default);
        Assert.True(r.Ok);
        Assert.Empty(r.Book!.Contacts);
        Assert.Equal("{\"action\":\"delete\",\"id\":\"c_77aa88\"}", fake.ContactBodies.Single());
        var bad = await c.DeleteContactAsync("../hello", default);
        Assert.False(bad.Ok);
        Assert.Single(fake.ContactBodies);                                   // not asked at all
    }

    [Fact]
    public async Task AnImportIsPreviewedThenDone()
    {
        var fake = new FakeZigmon
        {
            ContactsAnswer = q => (200, "{\"ok\":true,\"added\":2,\"updated\":0,\"unchanged\":0,\"removed\":0,\"skipped\":[],\"skipped_n\":0,"
                + "\"dry\":" + (q.GetProperty("dry").GetBoolean() ? "true" : "false") + ",\"mode\":\"" + q.GetProperty("mode").GetString() + "\",\"read\":2,"
                + "\"plan\":[],\"message\":\"2 to add, 0 to update\",\"contacts\":[],\"groups\":[]}"),
        };
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        string vcf = "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Žofie Malá\r\nTEL:+420731555101\r\nEND:VCARD\r\n";
        var dry = await c.ImportContactsAsync(ContactImport.Vcf, vcf, ContactImport.Merge, true, default);
        Assert.True(dry.Ok);
        Assert.True(dry.Import!.Dry);
        Assert.Equal(2, dry.Import.Added);
        using (var sent = JsonDocument.Parse(fake.ContactBodies.Last()))
        {
            var root = sent.RootElement;
            Assert.Equal(("import", "vcf", "merge", true), (root.GetProperty("action").GetString(), root.GetProperty("format").GetString(),
                root.GetProperty("mode").GetString(), root.GetProperty("dry").GetBoolean()));
            Assert.Equal(vcf, root.GetProperty("text").GetString());
        }
        var done = await c.ImportContactsAsync(ContactImport.Vcf, vcf, ContactImport.Replace, false, default);
        Assert.False(done.Import!.Dry);
        Assert.Equal(ContactImport.Replace, done.Import.Mode);
        // a mode it does not know is a merge; a format it does not know is not asked
        await c.ImportContactsAsync(ContactImport.Csv, "Name\r\nX", "everything", true, default);
        Assert.Contains("\"mode\":\"merge\"", fake.ContactBodies.Last());
        int asked = fake.ContactBodies.Count;
        Assert.False((await c.ImportContactsAsync("xls", "x", ContactImport.Merge, true, default)).Ok);
        Assert.False((await c.ImportContactsAsync(ContactImport.Vcf, new string('x', ContactLimits.ImportBytes + 1), ContactImport.Merge, true, default)).Ok);
        Assert.Equal(asked, fake.ContactBodies.Count);
    }

    [Fact]
    public async Task ExportFetchesTheFile()
    {
        var fake = new FakeZigmon();
        using var c = new ZigmonClient(K.Address, K.Good, fake);
        var bytes = await c.ExportContactsAsync(ContactImport.Csv, default);
        Assert.Equal(fake.ExportBytes, bytes);
        Assert.Contains("api=notifier&do=contacts-export&format=csv", fake.Requests.Last().Uri.Query);
        Assert.Equal("GET", fake.Methods.Last());
        await c.ExportContactsAsync("anything", default);
        Assert.Contains("format=vcf", fake.Requests.Last().Uri.Query);
        fake.ExportStatus = 403;
        var e = await Assert.ThrowsAsync<ZigmonException>(() => c.ExportContactsAsync(ContactImport.Vcf, default));
        Assert.Equal(403, e.Status);
        Assert.Contains("may not change the contacts", e.Message);
    }

    [Fact]
    public void TheNewRoadsAreKnown()
    {
        Assert.Contains("do=contacts-save", K.Address.Endpoint("contacts-save").Query);
        Assert.Contains("do=contacts-export&format=csv", K.Address.Endpoint("contacts-export", "format=csv").Query);
    }
}

public class ContactEditingTests
{
    private static ContactBook Book(params Contact[] c) => new(c, c.Select(x => x.Group).Where(g => g.Length > 0).Distinct().ToList());

    private static Contact C(string id, string name, string group = "", bool fav = false, string note = "", params (string Label, string Number)[] numbers) =>
        new(id, name, (numbers.Length == 0 ? new (string Label, string Number)[] { ("mobile", "+420777000" + id[^3..]) } : numbers).Select(n => new ContactNumber(n.Label, n.Number)).ToList(),
            group, note, fav);

    private static ContactDraft D(string name, params string[] numbers) => new()
    {
        Name = name, Numbers = numbers.Select(n => new NumberDraft { Label = "mobile", Number = n }).ToList(),
    };

    [Fact]
    public void AGoodContactPasses()
    {
        var d = D("  Jana   Nováková ", "+420 777 123 456", "");
        d.Group = " Family ";
        d.Note = "one\r\n\r\n\r\ntwo";
        Assert.Null(d.Validate(Book()));
        var w = d.ToWire();
        Assert.Equal("Jana Nováková", w.Name);
        Assert.Equal("+420 777 123 456", Assert.Single(w.Numbers).Number);    // ZIGMon writes it its way
        Assert.Equal("Family", w.Group);
        Assert.Equal("one\n\ntwo", w.Note);
        Assert.Null(w.Id);
    }

    [Theory]
    [InlineData("", "+420777123456", ContactField.Name, "needs a name")]
    [InlineData("   ", "+420777123456", ContactField.Name, "needs a name")]
    [InlineData("Jana", "", ContactField.Number, "at least one phone number")]
    [InlineData("Jana", "hello", ContactField.Number, "does not look like a phone number")]
    [InlineData("Jana", "12345", ContactField.Number, "does not look like a phone number")]         // 5 digits
    [InlineData("Jana", "+4207771234567890", ContactField.Number, "does not look like a phone number")] // 16 digits
    [InlineData("Jana", "777 12x 456", ContactField.Number, "does not look like a phone number")]
    public void WhatZigmonRefusesIsSaidFirst(string name, string number, ContactField field, string words)
    {
        var p = D(name, number).Validate(Book());
        Assert.NotNull(p);
        Assert.Equal(field, p!.Field);
        Assert.Contains(words, p.Message);
    }

    [Fact]
    public void TheLimitsAreZigmons()
    {
        Assert.Equal(ContactField.Name, D(new string('x', 81), "+420777123456").Validate()!.Field);
        Assert.Null(D(new string('x', 80), "+420777123456").Validate());
        var label = D("Jana", "+420777123456");
        label.Numbers[0].Label = new string('l', 21);
        Assert.Equal((ContactField.Label, 0), (label.Validate()!.Field, label.Validate()!.Index));
        label.Numbers[0].Label = new string('l', 20);
        Assert.Null(label.Validate());
        var group = D("Jana", "+420777123456");
        group.Group = new string('g', 41);
        Assert.Equal(ContactField.Group, group.Validate()!.Field);
        var note = D("Jana", "+420777123456");
        note.Note = new string('n', 201);
        Assert.Equal(ContactField.Note, note.Validate()!.Field);
        note.Note = new string('n', 200);
        Assert.Null(note.Validate());
        var bad = D("Jana", "+420777123456", "+420777123457", "nonsense");
        var p = bad.Validate()!;
        Assert.Equal((ContactField.Number, 2), (p.Field, p.Index));
    }

    [Fact]
    public void AtMostFiveNumbers()
    {
        var d = ContactDraft.New();
        Assert.Equal("mobile", d.Numbers[0].Label);
        for (int i = 0; i < 9; i++) d.AddNumber();
        Assert.Equal(ContactLimits.Numbers, d.Numbers.Count);
        Assert.False(d.CanAddNumber);
        Assert.Equal("home", d.Numbers[1].Label);
        var six = D("Jana", "+420777000001", "+420777000002", "+420777000003", "+420777000004", "+420777000005", "+420777000006");
        Assert.Contains("At most 5", six.Validate()!.Message);
    }

    [Fact]
    public void NamesAreUniqueIgnoringCase()
    {
        var book = Book(C("c_000001", "Jana Nováková"));
        var p = D("JANA NOVÁKOVÁ", "+420777123456").Validate(book);
        Assert.Equal(ContactField.Name, p!.Field);
        Assert.Contains("already a contact", p.Message);
        var same = ContactDraft.From(book.Contacts[0]);
        same.Note = "changed";
        Assert.Null(same.Validate(book));                                    // itself is no clash
        Assert.Null(D("Jana Novákova", "+420777123456").Validate(book));    // another name (á ≠ a)
    }

    [Fact]
    public void AFullBookTakesNoNewOne()
    {
        var many = Enumerable.Range(0, ContactLimits.Contacts).Select(i => C("c_" + i.ToString("x6"), "Person " + i)).ToArray();
        var book = new ContactBook(many, Array.Empty<string>());
        Assert.Contains("full", D("Somebody", "+420777123456").Validate(book)!.Message);
        var change = ContactDraft.From(many[0]);
        Assert.Null(change.Validate(book));
    }

    [Theory]
    [InlineData("+420 777 123 456", "+420777123456")]
    [InlineData("00420 777 123 456", "+420777123456")]
    [InlineData("tel:+420777123456;ext=12", "+420777123456")]
    [InlineData("777-123-456", "777123456")]
    [InlineData("(777) 123/456", "777123456")]
    [InlineData("123456", "123456")]
    [InlineData("12345", "")]
    [InlineData("call me", "")]
    [InlineData("", "")]
    public void NumbersAsZigmonTakesThem(string typed, string expected) => Assert.Equal(expected, ContactNumbers.Normalize(typed));

    [Fact]
    public void NumbersArePrettyWhereTheyCanBe()
    {
        Assert.Equal("+420 777 123 456", ContactNumbers.Pretty("+420777123456"));
        Assert.Equal("777 123 456", ContactNumbers.Pretty("777123456"));
        Assert.Equal("+44207946000", ContactNumbers.Pretty("+44207946000"));
    }

    [Fact]
    public void LabelsAreSuggested()
    {
        Assert.Equal(ContactLabels.Common, ContactLabels.Suggest(""));
        Assert.Equal(new[] { "mobile", "work mobile" }, ContactLabels.Suggest("mo"));
        Assert.Equal(new[] { "mobile", "work mobile" }, ContactLabels.Suggest("MO"));
        Assert.Equal(new[] { "work", "work mobile" }, ContactLabels.Suggest("wor"));
        Assert.DoesNotContain("mobile", ContactLabels.Suggest("mobile"));  // what is typed already is not offered
        // the book's own labels, accents ignored, each once
        var book = Book(C("c_000001", "A", "", false, "", ("Práce", "+420777000001")), C("c_000002", "B", "", false, "", ("chata", "+420777000002")),
            C("c_000003", "C", "", false, "", ("Mobile", "+420777000003")));
        var all = ContactLabels.Suggest("", book, 20);
        Assert.Contains("Práce", all);
        Assert.Contains("chata", all);
        Assert.Single(all, l => l.Equals("mobile", StringComparison.OrdinalIgnoreCase));
        Assert.Equal(new[] { "Práce" }, ContactLabels.Suggest("prac", book));
        Assert.Equal(new[] { "chata" }, ContactLabels.Suggest("CHA", book));
    }

    private static readonly ContactBook Czech = Book(
        C("c_000001", "Žofie Malá", "Sousedé", true, "klíče od garáže", ("mobil", "+420731555101")),
        C("c_000002", "Čestmír Dvořák", "Práce", false, "", ("work", "+420602111333")),
        C("c_000003", "Cyril Novák", "rodina", false, "", ("", "777123456")),
        C("c_000004", "Chrudoš Veselý", "Rodina", true, "", ("", "+420608222404")),
        C("c_000005", "Hana Horáková", "", false, "", ("", "+420739000777")),
        C("c_000006", "David Šťastný", "Práce", false, "", ("", "+421903111222")));

    [Theory]
    [InlineData("zofie", new[] { "c_000001" })]
    [InlineData("ŽOFIE", new[] { "c_000001" })]
    [InlineData("dvorak", new[] { "c_000002" })]
    [InlineData("novák", new[] { "c_000003" })]
    [InlineData("stastny", new[] { "c_000006" })]
    [InlineData("prace", new[] { "c_000002", "c_000006" })]               // the group, accents ignored
    [InlineData("garaze", new[] { "c_000001" })]                          // the note
    [InlineData("hana hor", new[] { "c_000005" })]                        // every word
    [InlineData("777 123", new[] { "c_000003" })]                         // a number by its digits
    [InlineData("+420 608", new[] { "c_000004" })]
    [InlineData("421903", new[] { "c_000006" })]
    [InlineData("nobody", new string[0])]
    public void SearchIgnoresAccentsAndFindsNumbers(string q, string[] ids) =>
        Assert.Equal(ids.OrderBy(x => x), ContactFilters.Apply(Czech, ContactFilter.All, q).Select(c => c.Id).OrderBy(x => x));

    [Fact]
    public void FoldingTakesTheAccentsAway()
    {
        Assert.Equal("zofie mala", ContactSearch.Fold("Žofie Malá"));
        Assert.Equal("cestmir dvorak", ContactSearch.Fold("ČESTMÍR DVOŘÁK"));
        Assert.Equal("", ContactSearch.Fold(null));
    }

    [Fact]
    public void NamesAreInCzechOrder()
    {
        // C, Č, D … H, CH, I …: Čestmír after Cyril, Chrudoš after Hana
        Assert.Equal(new[] { "Cyril Novák", "Čestmír Dvořák", "David Šťastný", "Hana Horáková", "Chrudoš Veselý", "Žofie Malá" },
            ContactFilters.Apply(Czech, ContactFilter.All, "").Select(c => c.Name));
        Assert.Equal("CH", ContactSearch.Letter("Chrudoš"));
        Assert.Equal("C", ContactSearch.Letter("Čestmír"));
        Assert.Equal("Z", ContactSearch.Letter("Žofie"));
        Assert.Equal("#", ContactSearch.Letter("+420"));
    }

    [Fact]
    public void TheChipsCountAndFilter()
    {
        var chips = ContactFilters.Chips(Czech);
        Assert.Equal(new[] { "all", "fav", "g:Práce", "g:rodina", "g:Sousedé" }, chips.Select(c => c.Key));
        Assert.Equal(new[] { 6, 2, 2, 2, 1 }, chips.Select(c => c.Count));       // "rodina" and "Rodina" are one group
        Assert.Equal(new[] { "Chrudoš Veselý", "Žofie Malá" }, ContactFilters.Apply(Czech, ContactFilter.Favourites, "").Select(c => c.Name));
        Assert.Equal(new[] { "Cyril Novák", "Chrudoš Veselý" }, ContactFilters.Apply(Czech, "g:RODINA", "").Select(c => c.Name));
        Assert.Equal(new[] { "Chrudoš Veselý" }, ContactFilters.Apply(Czech, "g:rodina", "veselý").Select(c => c.Name));
        // a chip that has nobody any more goes back to everybody
        Assert.Equal(ContactFilter.All, ContactFilters.Valid(Czech, "g:Nobody"));
        var noFav = Book(C("c_000009", "X"));
        Assert.Equal(ContactFilter.All, ContactFilters.Valid(noFav, ContactFilter.Favourites));
        Assert.Equal(new[] { "all" }, ContactFilters.Chips(noFav).Select(c => c.Key));
    }

    [Fact]
    public void AFileIsReadAsUtf8OrTheCzechCodePage()
    {
        var utf8 = Encoding.UTF8.GetPreamble().Concat(Encoding.UTF8.GetBytes("Name\r\nŽofie Malá,+420731555101\r\n")).ToArray();
        var a = ContactImport.Read("google.csv", utf8)!.Value;
        Assert.Equal((ContactImport.Csv, "Name\r\nŽofie Malá,+420731555101\r\n"), (a.Format, a.Text));
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        var cp = Encoding.GetEncoding(1250).GetBytes("Name\r\nŽofie Malá,+420731555101\r\n");
        Assert.Contains("Žofie Malá", ContactImport.Read("outlook.csv", cp)!.Value.Text);
        Assert.Equal(ContactImport.Vcf, ContactImport.Read("contacts.VCF", Encoding.UTF8.GetBytes("x"))!.Value.Format);
        Assert.Equal(ContactImport.Vcf, ContactImport.Read("export", Encoding.UTF8.GetBytes("BEGIN:VCARD\r\n"))!.Value.Format);
        Assert.Equal(ContactImport.Csv, ContactImport.Read("export", Encoding.UTF8.GetBytes("Name,Phone"))!.Value.Format);
        Assert.Null(ContactImport.Read("big.vcf", new byte[ContactLimits.ImportBytes + 1]));
        Assert.Null(ContactImport.Read("empty.vcf", Array.Empty<byte>()));
        Assert.True(ContactImport.IsContactsFile(@"C:\x\Kontakty.vcf"));
        Assert.True(ContactImport.IsContactsFile("a.CSV"));
        Assert.False(ContactImport.IsContactsFile("a.xlsx"));
        Assert.EndsWith(".csv", ContactImport.ExportName(ContactImport.Csv, DateTimeOffset.Now));
        Assert.StartsWith("ZIGMon contacts ", ContactImport.ExportName(ContactImport.Vcf, DateTimeOffset.Now));
    }
}

/// <summary>The Contacts window's XAML and code, checked for what cannot be seen on Linux.</summary>
public class ContactsWindowTests
{
    private static readonly XNamespace P = "http://schemas.microsoft.com/winfx/2006/xaml/presentation";
    private static readonly XNamespace X = "http://schemas.microsoft.com/winfx/2006/xaml";

    private static string App(string rel) => Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel);
    private static XDocument Xaml(string rel) => XDocument.Load(App(rel));

    [Fact]
    public void TheWindowHasItsKeysMenusAndDrop()
    {
        var doc = Xaml("Views/ContactsWindow.xaml");
        Assert.Equal("True", (string?)doc.Root!.Attribute("AllowDrop"));
        var list = doc.Descendants(P + "ListBox").Single(c => (string?)c.Attribute(X + "Name") == "List");
        Assert.Equal("OnListMenu", (string?)list.Attribute("ContextMenuOpening"));
        Assert.Equal("OnListKey", (string?)list.Attribute("PreviewKeyDown"));
        string src = File.ReadAllText(App("Views/ContactsWindow.xaml.cs"));
        foreach (var k in new[] { "Key.F", "Key.N", "Key.Delete", "Key.Enter", "Key.F5", "Key.Escape" }) Assert.Contains(k, src);
        foreach (var m in new[] { "_Write SMS", "Copy _number", "_Favourite", "_Delete…" }) Assert.Contains(m, src);
        Assert.Contains("WindowPlacer.Attach(this, WindowPlacement.Contacts", src);
        Assert.Contains("ConfirmWindow.Ask(this, \"Replace the whole address book?\"", src);
        // never a name or a number in the log
        Assert.DoesNotContain("AppController.Log(", src);
        Assert.DoesNotContain("Debug.", src);
    }

    [Fact]
    public void TheGlyphsAreNotLost()
    {
        // a glyph is a private-use character: written as \uXXXX so no editor drops it
        string src = File.ReadAllText(App("Views/ContactsWindow.xaml.cs"));
        Assert.DoesNotContain("Menus.Item(\"_Write SMS\", \"\",", src);
        Assert.DoesNotMatch(@"Menus\.Item\([^;]*, """", \(\) =>", src);
    }

    [Fact]
    public void TheTrayAndMessagesOpenIt()
    {
        var tray = Xaml("Views/TrayMenu.xaml");
        Assert.Equal("OnContacts", (string?)tray.Descendants(P + "Button").Single(b => (string?)b.Attribute(X + "Name") == "ContactsRow").Attribute("Click"));
        var msg = Xaml("Views/MessagesWindow.xaml");
        Assert.Equal("OnContacts", (string?)msg.Descendants(P + "Button").Single(b => (string?)b.Attribute(X + "Name") == "ContactsButton").Attribute("Click"));
        string ctl = File.ReadAllText(App("AppController.cs"));
        Assert.Contains("public void ShowContacts(", ctl);
        Assert.Contains("_contactsWindow?.Close();", ctl);
    }

    [Fact]
    public void TheAppNeverLogsWhatAContactIs()
    {
        string ctl = File.ReadAllText(App("AppController.cs"));
        int from = ctl.IndexOf("the contacts changed from here", StringComparison.Ordinal);
        Assert.True(from > 0);
        string part = ctl[from..ctl.IndexOf("public void ShowContacts(", StringComparison.Ordinal)];
        foreach (System.Text.RegularExpressions.Match m in System.Text.RegularExpressions.Regex.Matches(part, @"Log\(([^;]*)\);"))
        {
            string arg = m.Groups[1].Value.Replace("GetType().Name", "", StringComparison.Ordinal); // the kind of an error, never what it was about
            Assert.DoesNotContain("Name", arg);
            Assert.DoesNotContain("Number", arg);
            Assert.DoesNotContain("Message", arg);
            Assert.DoesNotContain("text", arg);
        }
    }
}
