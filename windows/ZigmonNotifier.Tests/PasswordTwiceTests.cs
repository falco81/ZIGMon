using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Xunit;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// (1.13.3) Every new password is typed twice, with one shared check (Core's PasswordTwice) and one shared control
/// (Views/PasswordPair) - the SD card's Wi-Fi and admin passwords, an ESP's Wi-Fi and admin passwords. And the Wi-Fi
/// network's name can be typed on a PC that sees no Wi-Fi: the shared drop list had no part to type into.
public class PasswordTwiceTests
{
    [Fact]
    public void TheTwoMustMatch()
    {
        Assert.Null(PasswordTwice.Problem("", "", "Wi-Fi password", 8, 63, emptyOk: true));            // an open network
        Assert.Equal("Type the admin password", PasswordTwice.Problem("", "", "admin password", 8, 64, emptyOk: false));
        Assert.Equal("Type the Wi-Fi password again", PasswordTwice.Problem("secret word", "", "Wi-Fi password", 8, 63, true));
        Assert.Equal("The two Wi-Fi passwords differ", PasswordTwice.Problem("secret word", "secret wird", "Wi-Fi password", 8, 63, true));
        Assert.Null(PasswordTwice.Problem("secret word", "secret word", "Wi-Fi password", 8, 63, true));
        Assert.Equal("The Wi-Fi password has at least 8 characters", PasswordTwice.Problem("short", "short", "Wi-Fi password", 8, 63, true));
        Assert.Equal("The Wi-Fi password has at most 63 characters", PasswordTwice.Problem(new string('x', 64), new string('x', 64), "Wi-Fi password", 8, 63, true));
        Assert.Equal("The admin password is empty but typed again", PasswordTwice.Problem("", "x", "admin password", 0, 128, true));
        Assert.Null(PasswordTwice.Problem("Ab", "Ab", "admin password", 0, 128, true));             // no least length: the strength says it
        Assert.Equal(("", true), PasswordTwice.Status("", "", "Wi-Fi password", 8, 63, true));
        Assert.Equal(("The two match", true), PasswordTwice.Status("secret word", "secret word", "Wi-Fi password", 8, 63, true));
        Assert.False(PasswordTwice.Status("secret word", "secret", "Wi-Fi password", 8, 63, true).Ok);
    }

    static string Src(string rel) => File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", rel));

    [Fact]
    public void EveryNewPasswordHasItsPartner()
    {
        // every PasswordBox made in code is the shared pair's own (no window builds a lone one for a new password)
        var views = Directory.GetFiles(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views"), "*.cs");
        var lone = views.Where(f => !f.EndsWith("PasswordPair.cs") && Regex.IsMatch(File.ReadAllText(f), @"new PasswordBox\b|PasswordBox _\w+\s*=")).Select(Path.GetFileName).ToList();
        Assert.True(lone.Count == 0, "a password box outside the shared pair: " + string.Join(", ", lone));
        string pair = Src("Views/PasswordPair.cs");
        Assert.Contains("PasswordTwice.Problem(", pair);
        Assert.Contains("public Grid Again", pair);
        // the SD card: the Wi-Fi and admin passwords as pairs, each with its "Again" row, and Next only when they match
        string sd = Src("Views/SdCardWindow.xaml.cs");
        Assert.Contains("new(\"Wi-Fi password\", 8, 63, true)", sd);
        Assert.Contains("new(\"admin password\", 0, 128, true)", sd);
        Assert.Contains("Row(\"Again\", _wifiPw.Again)", sd);
        Assert.Contains("Row(\"Again\", _adminPw.Again)", sd);
        Assert.Contains("_nextButton.IsEnabled = _chosen is not null && !_busy && why is null", sd);
        // an ESP: the Wi-Fi and admin passwords as pairs, Apply only when they match
        string esp = Src("Views/EspWindow.xaml.cs");
        Assert.Contains("Pair(_wifiPair, \"Wi-Fi password\"", esp);
        Assert.Contains("Pair(_adminPair, \"Admin password\"", esp);
        Assert.Contains("_primary.IsEnabled = why is null", esp);
        // the XAML password boxes left are not new passwords: text typed to a TV, the desktop-app key from ZIGMon
        var xaml = Directory.GetFiles(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views"), "*.xaml")
            .Where(f => File.ReadAllText(f).Contains("<PasswordBox")).Select(Path.GetFileName).OrderBy(x => x).ToList();
        Assert.Equal(new[] { "ConnectionWindow.xaml", "RemoteWindow.xaml" }, xaml);
    }

    [Fact]
    public void AnEditableDropListCanBeTypedInto()
    {
        // WPF types into an editable ComboBox only through a part named PART_EditableTextBox; the shared "Drop" style's
        // template had none, so the Wi-Fi network (and the country) took no keys on a PC that sees no Wi-Fi networks
        string theme = Src("Theme.xaml");
        int at = theme.IndexOf("<Style x:Key=\"Drop\" TargetType=\"ComboBox\">");
        Assert.True(at >= 0);
        int end = theme.IndexOf("</Style>", at);
        string drop = theme.Substring(at, end - at);
        Assert.Contains("x:Name=\"PART_EditableTextBox\"", drop);
        Assert.Contains("<Trigger Property=\"IsEditable\" Value=\"True\">", drop);
        Assert.Contains("<Setter TargetName=\"PART_EditableTextBox\" Property=\"Visibility\" Value=\"Visible\" />", drop);
        Assert.Contains("Background=\"Transparent\" BorderThickness=\"0\"", drop);   // dark as every input, no white edge
        string sd = Src("Views/SdCardWindow.xaml.cs");
        Assert.Contains("_ssid = new ComboBox { IsEditable = true, Style = (Style)FindResource(\"Drop\") }", sd);
    }
}
