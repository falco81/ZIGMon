// SLIP framing (RFC 1055) as the ESP ROM loader and its stub flasher speak it: each packet between two 0xC0, a 0xC0 inside
// sent as 0xDB 0xDC and a 0xDB as 0xDB 0xDD.
using System;
using System.Collections.Generic;
using System.IO;

namespace ZigmonNotifier.Core.Esp;

public static class Slip
{
    public const byte End = 0xC0, Esc = 0xDB, EscEnd = 0xDC, EscEsc = 0xDD;

    public static byte[] Encode(ReadOnlySpan<byte> packet)
    {
        var o = new MemoryStream(packet.Length + 8);
        o.WriteByte(End);
        foreach (byte b in packet)
        {
            if (b == End) { o.WriteByte(Esc); o.WriteByte(EscEnd); }
            else if (b == Esc) { o.WriteByte(Esc); o.WriteByte(EscEsc); }
            else o.WriteByte(b);
        }
        o.WriteByte(End);
        return o.ToArray();
    }
}

/// <summary>Packets out of a byte stream: bytes before the first 0xC0 (a booting ESP's text) are kept aside, not lost.</summary>
public sealed class SlipReader
{
    private readonly List<byte> _cur = new();
    private bool _in, _esc;
    private readonly Queue<byte[]> _ready = new();
    private readonly System.Text.StringBuilder _text = new();

    /// <summary>The longest packet taken: a stub's read-back block is 4 KB, its MD5 frame 16 bytes.</summary>
    public int MaxPacket { get; init; } = 64 * 1024;

    public void Feed(ReadOnlySpan<byte> data)
    {
        foreach (byte b in data)
        {
            if (!_in)
            {
                if (b == Slip.End) { _in = true; _cur.Clear(); _esc = false; }
                else if (_text.Length < 8192) _text.Append((char)b);
                continue;
            }
            if (_esc)
            {
                _esc = false;
                if (b == Slip.EscEnd) _cur.Add(Slip.End);
                else if (b == Slip.EscEsc) _cur.Add(Slip.Esc);
                else { _cur.Clear(); _in = false; }           // a broken escape: the packet is dropped
                continue;
            }
            if (b == Slip.Esc) { _esc = true; continue; }
            if (b == Slip.End)
            {
                if (_cur.Count > 0) { _ready.Enqueue(_cur.ToArray()); _cur.Clear(); _in = false; }
                // two 0xC0 together: the end of one and the start of the next - stay inside
                continue;
            }
            if (_cur.Count >= MaxPacket) { _cur.Clear(); _in = false; continue; }
            _cur.Add(b);
        }
    }

    public bool TryTake(out byte[] packet)
    {
        if (_ready.Count > 0) { packet = _ready.Dequeue(); return true; }
        packet = Array.Empty<byte>();
        return false;
    }

    /// <summary>Text the ESP printed outside packets (its boot messages), taken once.</summary>
    public string TakeText()
    {
        string t = _text.ToString();
        _text.Clear();
        return t;
    }
}
