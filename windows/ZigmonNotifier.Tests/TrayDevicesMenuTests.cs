using System;
using System.IO;
using Xunit;

namespace ZigmonNotifier.Tests;

/// (1.13.0) The hardware tools - the Raspberry Pi SD card, Flash an ESP, Set up over USB - sit in their own "Devices"
/// panel beside the tray menu, as Windows does, not as three rows of the menu itself.
public class TrayDevicesMenuTests
{
    [Fact]
    public void HardwareToolsLiveInTheDevicesPanel()
    {
        string xaml = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TrayMenu.xaml"));
        int row = xaml.IndexOf("x:Name=\"DevicesRow\"", StringComparison.Ordinal);
        int pop = xaml.IndexOf("x:Name=\"DevicesPopup\"", StringComparison.Ordinal);
        Assert.True(row > 0 && pop > row, "a Devices row and its panel");
        int end = xaml.IndexOf("</Popup>", pop, StringComparison.Ordinal);
        foreach (string name in new[] { "SdRow", "FlashRow", "UsbSetupRow" })
        {
            int at = xaml.IndexOf("x:Name=\"" + name + "\"", StringComparison.Ordinal);
            Assert.True(at > pop && at < end, name + " inside the Devices panel");
        }
        string cs = File.ReadAllText(Path.Combine(ReleaseKeyTests.RepoRoot(), "windows", "ZigmonNotifier", "Views", "TrayMenu.xaml.cs"));
        Assert.Contains("OnDevicesRow", cs);
    }
}
