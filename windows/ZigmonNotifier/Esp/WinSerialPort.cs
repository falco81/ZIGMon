// (1.12.1) A COM port for Flash an ESP and Set up over USB, through kernel32 directly (no System.IO.Ports package): opened
// exclusively, 8N1 with no flow control, DTR and RTS driven by hand (they reset an ESP), reads that return as soon as any
// byte is there. The list of ports comes from Windows' Ports class with each one's USB vendor and product id, so the app
// can tell an ESP's own USB or a CP210x / CH34x / FTDI bridge from a modem.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Esp;

internal sealed class WinSerialPort : ISerialLink
{
    private readonly SafeFileHandle _h;
    private int _baud = 115200, _readTimeout = -1;
    private bool _dtr, _rts;

    public string Name { get; }

    private WinSerialPort(string name, SafeFileHandle h)
    {
        Name = name;
        _h = h;
    }

    public static WinSerialPort Open(string name, int baud = 115200)
    {
        if (!Regex.IsMatch(name, @"^COM\d{1,3}$", RegexOptions.IgnoreCase)) throw new EspException(name + " is not a COM port");
        var h = CreateFileW(@"\\.\" + name, GENERIC_READ | GENERIC_WRITE, 0, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);
        if (h.IsInvalid)
        {
            int err = Marshal.GetLastWin32Error();
            h.Dispose();
            throw new EspException(err == 5 ? name + " is in use by another program (a serial monitor, Arduino IDE, a browser tab?) - close it first"
                : err == 2 ? name + " is gone - unplugged?" : name + " could not be opened: " + new Win32Exception(err).Message);
        }
        var p = new WinSerialPort(name, h);
        try
        {
            SetupComm(h, 65536, 65536);
            p.Apply(baud);
            p.Dtr = false;
            p.Rts = false;
            PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT | PURGE_TXABORT);
        }
        catch
        {
            p.Dispose();
            throw;
        }
        return p;
    }

    private void Apply(int baud)
    {
        var dcb = new Dcb { DCBlength = (uint)Marshal.SizeOf<Dcb>() };
        if (!GetCommState(_h, ref dcb)) throw Fail("read its settings");
        dcb.BaudRate = (uint)baud;
        // fBinary on; parity, CTS/DSR flow, XON/XOFF, DSR sensitivity, error and null chars off; DTR and RTS controlled by hand
        uint f = 1u;                                     // fBinary
        f |= (_dtr ? 1u : 0u) << 4;                      // fDtrControl: enable (1) or disable (0)
        f |= 1u << 7;                                    // fTXContinueOnXoff
        f |= (_rts ? 1u : 0u) << 12;                     // fRtsControl: enable (1) or disable (0)
        dcb.Flags = f;
        dcb.ByteSize = 8;
        dcb.Parity = 0;
        dcb.StopBits = 0;
        if (!SetCommState(_h, ref dcb)) throw Fail("set " + baud + " baud");
        _baud = baud;
    }

    public int BaudRate { get => _baud; set { if (value != _baud) Apply(value); } }

    public bool Dtr
    {
        get => _dtr;
        set { _dtr = value; if (!EscapeCommFunction(_h, value ? SETDTR : CLRDTR)) throw Fail("set DTR"); }
    }

    public bool Rts
    {
        get => _rts;
        set { _rts = value; if (!EscapeCommFunction(_h, value ? SETRTS : CLRRTS)) throw Fail("set RTS"); }
    }

    public void Write(ReadOnlySpan<byte> data)
    {
        var buf = data.ToArray();
        while (buf.Length > 0)
        {
            if (!WriteFile(_h, buf, buf.Length, out int n, IntPtr.Zero)) throw Fail("write");
            if (n <= 0) throw new EspException(Name + ": nothing could be written - unplugged?");
            buf = buf[n..];
        }
    }

    public int Read(Span<byte> buffer, int timeoutMs)
    {
        if (timeoutMs != _readTimeout)
        {
            // MAXDWORD interval and multiplier with a constant: return at once with what is there, or wait up to the constant
            var t = new CommTimeouts { ReadIntervalTimeout = uint.MaxValue, ReadTotalTimeoutMultiplier = uint.MaxValue,
                ReadTotalTimeoutConstant = (uint)Math.Max(1, timeoutMs), WriteTotalTimeoutConstant = 5000 };
            if (!SetCommTimeouts(_h, ref t)) throw Fail("set its timeouts");
            _readTimeout = timeoutMs;
        }
        var arr = new byte[buffer.Length];
        if (!ReadFile(_h, arr, arr.Length, out int n, IntPtr.Zero)) throw Fail("read");
        arr.AsSpan(0, n).CopyTo(buffer);
        return n;
    }

    public void DiscardInput() => PurgeComm(_h, PURGE_RXCLEAR | PURGE_RXABORT);

    public void Dispose()
    {
        try { if (!_h.IsInvalid && !_h.IsClosed) { EscapeCommFunction(_h, CLRDTR); EscapeCommFunction(_h, CLRRTS); } } catch { }
        _h.Dispose();
    }

    private EspException Fail(string what)
    {
        int err = Marshal.GetLastWin32Error();
        return new EspException(Name + ": could not " + what + (err == 22 || err == 1167 || err == 31 ? " - the device is gone (unplugged, or it restarted as a new port)"
            : ": " + new Win32Exception(err).Message));
    }

    // ---- the list of ports --------------------------------------------------------------------------------------

    /// <summary>The COM ports Windows has now, each with its USB VID/PID when it is a USB device.</summary>
    public static IReadOnlyList<SerialPortInfo> List()
    {
        var found = new Dictionary<string, SerialPortInfo>(StringComparer.OrdinalIgnoreCase);
        var cls = PortsClass;
        var set = SetupDiGetClassDevsW(ref cls, IntPtr.Zero, IntPtr.Zero, DIGCF_PRESENT);
        if (set != new IntPtr(-1) && set != IntPtr.Zero)
        {
            try
            {
                for (uint i = 0; i < 256; i++)
                {
                    var dev = new SpDevinfoData { cbSize = Marshal.SizeOf<SpDevinfoData>() };
                    if (!SetupDiEnumDeviceInfo(set, i, ref dev)) break;
                    string friendly = Prop(set, ref dev, SPDRP_FRIENDLYNAME), hw = Prop(set, ref dev, SPDRP_HARDWAREID);
                    var m = Regex.Match(friendly, @"\((COM\d{1,3})\)");
                    if (!m.Success) continue;
                    int vid = 0, pid = 0;
                    var v = Regex.Match(hw, @"VID_([0-9A-Fa-f]{4})", RegexOptions.IgnoreCase);
                    var p = Regex.Match(hw, @"PID_([0-9A-Fa-f]{4})", RegexOptions.IgnoreCase);
                    if (v.Success) vid = Convert.ToInt32(v.Groups[1].Value, 16);
                    if (p.Success) pid = Convert.ToInt32(p.Groups[1].Value, 16);
                    string name = m.Groups[1].Value.ToUpperInvariant();
                    found[name] = new SerialPortInfo(name, friendly.Replace("(" + m.Groups[1].Value + ")", "").Trim(), vid, pid);
                }
            }
            finally { SetupDiDestroyDeviceInfoList(set); }
        }
        // a port Windows lists only in SERIALCOMM (a driver without a friendly name): still offered
        try
        {
            using var k = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DEVICEMAP\SERIALCOMM");
            if (k != null)
                foreach (var n in k.GetValueNames())
                    if (k.GetValue(n) is string port && Regex.IsMatch(port, @"^COM\d{1,3}$", RegexOptions.IgnoreCase) && !found.ContainsKey(port))
                        found[port.ToUpperInvariant()] = new SerialPortInfo(port.ToUpperInvariant(), "", 0, 0);
        }
        catch (Exception) { /* the list as Windows' Ports class has it */ }
        return SerialPortInfo.Order(found.Values);
    }

    private static string Prop(IntPtr set, ref SpDevinfoData dev, uint prop)
    {
        var buf = new byte[1024];
        if (!SetupDiGetDeviceRegistryPropertyW(set, ref dev, prop, out _, buf, buf.Length, out int need)) return "";
        string s = Encoding.Unicode.GetString(buf, 0, Math.Max(0, Math.Min(need, buf.Length)));
        int z = s.IndexOf('\0');
        return z >= 0 ? s[..z] : s;
    }

    // ---- kernel32 / setupapi ------------------------------------------------------------------------------------

    private const uint GENERIC_READ = 0x80000000, GENERIC_WRITE = 0x40000000, OPEN_EXISTING = 3;
    private const uint SETRTS = 3, CLRRTS = 4, SETDTR = 5, CLRDTR = 6;
    private const uint PURGE_TXABORT = 0x1, PURGE_RXABORT = 0x2, PURGE_TXCLEAR = 0x4, PURGE_RXCLEAR = 0x8;
    private const uint DIGCF_PRESENT = 0x2, SPDRP_HARDWAREID = 0x1, SPDRP_FRIENDLYNAME = 0xC;
    private static readonly Guid PortsClass = new("4d36e978-e325-11ce-bfc1-08002be10318");

    [StructLayout(LayoutKind.Sequential)]
    private struct Dcb
    {
        public uint DCBlength, BaudRate, Flags;
        public ushort wReserved, XonLim, XoffLim;
        public byte ByteSize, Parity, StopBits;
        public sbyte XonChar, XoffChar, ErrorChar, EofChar, EvtChar;
        public ushort wReserved1;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct CommTimeouts
    {
        public uint ReadIntervalTimeout, ReadTotalTimeoutMultiplier, ReadTotalTimeoutConstant, WriteTotalTimeoutMultiplier, WriteTotalTimeoutConstant;
    }

    [StructLayout(LayoutKind.Sequential)] private struct SpDevinfoData { public int cbSize; public Guid Class; public uint DevInst; public IntPtr Reserved; }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetCommState(SafeFileHandle h, ref Dcb dcb);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetCommState(SafeFileHandle h, ref Dcb dcb);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetCommTimeouts(SafeFileHandle h, ref CommTimeouts t);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetupComm(SafeFileHandle h, uint inQ, uint outQ);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool EscapeCommFunction(SafeFileHandle h, uint func);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool PurgeComm(SafeFileHandle h, uint flags);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool ReadFile(SafeFileHandle h, [Out] byte[] buf, int n, out int read, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool WriteFile(SafeFileHandle h, byte[] buf, int n, out int written, IntPtr ov);
    [DllImport("setupapi.dll", SetLastError = true)]
    private static extern IntPtr SetupDiGetClassDevsW(ref Guid cls, IntPtr enumerator, IntPtr parent, uint flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    private static extern bool SetupDiEnumDeviceInfo(IntPtr set, uint index, ref SpDevinfoData dev);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool SetupDiGetDeviceRegistryPropertyW(IntPtr set, ref SpDevinfoData dev, uint prop, out uint type, byte[] buf, int size, out int need);
    [DllImport("setupapi.dll", SetLastError = true)] private static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
}
