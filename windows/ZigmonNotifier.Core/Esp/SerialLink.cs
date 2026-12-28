// (1.12.1, ZIGMon 5.93.1) Flash an ESP and Set up over USB: the serial port as the protocol sees it. The app gives a
// Windows COM port (ZigmonNotifier/Esp/WinSerialPort.cs); the tests give a fake that answers as an ESP's ROM, its stub
// flasher or a gateway's console would. Nothing here knows Windows.
using System;
using System.Collections.Generic;

namespace ZigmonNotifier.Core.Esp;

/// <summary>An open serial port: bytes both ways, the speed, and the two modem lines that reset an ESP.</summary>
public interface ISerialLink : IDisposable
{
    /// <summary>The speed now, in baud; set to change it (the port stays open).</summary>
    int BaudRate { get; set; }
    /// <summary>DTR (on most boards: GPIO0 / BOOT through a transistor pair).</summary>
    bool Dtr { get; set; }
    /// <summary>RTS (on most boards: EN / RESET through a transistor pair).</summary>
    bool Rts { get; set; }
    void Write(ReadOnlySpan<byte> data);
    /// <summary>What has arrived, waiting up to <paramref name="timeoutMs"/> for the first byte; 0 when nothing came.</summary>
    int Read(Span<byte> buffer, int timeoutMs);
    /// <summary>Whatever arrived and was not read yet, thrown away.</summary>
    void DiscardInput();
}

/// <summary>A serial port of this computer, as the port list shows it.</summary>
public sealed record SerialPortInfo(string Name, string Description, int Vid, int Pid)
{
    /// <summary>Espressif's own USB (the S3's and C5's USB-Serial/JTAG): reset by its own sequence, 921600 baud.</summary>
    public bool IsUsbJtag => Vid == 0x303A;
    /// <summary>A USB-to-UART bridge known to sit in front of an ESP.</summary>
    public bool IsKnownBridge => Vid is 0x10C4 or 0x1A86 or 0x0403 or 0x067B;
    public bool IsEspLike => IsUsbJtag || IsKnownBridge;
    /// <summary>(Pico) the Raspberry Pi Pico's own USB (the RP2350 running the gateway): its console wants DTR set.</summary>
    public bool IsPico => Vid == 0x2E8A;
    /// <summary>A port a gateway's console is likely on: an ESP's, or a Pico 2 W's.</summary>
    public bool IsGatewayLike => IsEspLike || IsPico;

    /// <summary>What the bridge is, in words ("Silicon Labs CP210x").</summary>
    public string BridgeName => Vid switch
    {
        0x303A => "the ESP's own USB",
        0x1A86 => "WCH CH340 / CH343 / CH9102",
        0x10C4 => "Silicon Labs CP210x",
        0x0403 => "FTDI",
        0x067B => "Prolific PL2303",
        0x2E8A => "Raspberry Pi Pico (RP2350)",
        0 => "",
        _ => "VID " + Vid.ToString("x4", System.Globalization.CultureInfo.InvariantCulture),
    };

    /// <summary>
    /// (as the web flasher, 5.90.2) A USB-to-UART bridge runs at 460800, not 921600: an old DevKit's CP2102 wrote at 921600
    /// but lost bytes reading the flash back. The ESP's own USB keeps 921600.
    /// </summary>
    public int FastBaud => IsKnownBridge ? 460800 : 921600;

    /// <summary>The ports an ESP is likely behind first, then the rest by name.</summary>
    public static IReadOnlyList<SerialPortInfo> Order(IEnumerable<SerialPortInfo> ports)
    {
        var list = new List<SerialPortInfo>(ports);
        list.Sort((a, b) => a.IsGatewayLike != b.IsGatewayLike ? (a.IsGatewayLike ? -1 : 1) : ComNumber(a.Name).CompareTo(ComNumber(b.Name)));
        return list;
    }

    private static int ComNumber(string name) =>
        name.StartsWith("COM", StringComparison.OrdinalIgnoreCase) && int.TryParse(name.AsSpan(3), out int n) ? n : int.MaxValue;
}
