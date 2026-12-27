using System;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Xunit;

namespace ZigmonNotifier.Tests;

/// (1.13.1) Every window with Windows' own title bar draws it dark (Native.DarkTitleBar), as the SD card writer does:
/// Flash an ESP and Set up over USB had a white one. Borderless windows (WindowStyle="None") draw their own.
public class DarkTitleBarTests
{
    [Fact]
    public void EveryTitledWindowIsDark()
    {
        string views = Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views");
        var missing = Directory.GetFiles(views, "*.xaml")
            .Where(x => Regex.IsMatch(File.ReadAllText(x), @"^\s*<Window\b", RegexOptions.Multiline))
            .Where(x => !File.ReadAllText(x).Contains("WindowStyle=\"None\""))
            .Where(x => !File.Exists(x + ".cs") || !File.ReadAllText(x + ".cs").Contains("Native.DarkTitleBar(this)"))
            .Select(Path.GetFileName).ToList();
        Assert.True(missing.Count == 0, "a white title bar: " + string.Join(", ", missing));
    }
}
