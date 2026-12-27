// (1.13.0) Serial ports plugged in and pulled out while Flash an ESP / Set up over USB is open: the list follows by
// itself (Windows' device-arrival message pokes it, a poll once a second catches what the message misses), a port that
// just appeared is marked and chosen when it is the only one that looks like an ESP, a port that vanishes while it is in
// use is said in words, and an ESP's own USB that goes away and comes back under another name after a reset (into its
// bootloader, or after a flash) is waited for - the same vendor and product - and taken again.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;

namespace ZigmonNotifier.Core.Esp;

/// <summary>What changed between two looks at the ports.</summary>
public sealed record PortChange(IReadOnlyList<SerialPortInfo> Now, IReadOnlyList<SerialPortInfo> Added, IReadOnlyList<SerialPortInfo> Removed)
{
    public bool Any => Added.Count > 0 || Removed.Count > 0;

    public static PortChange Between(IEnumerable<SerialPortInfo> before, IEnumerable<SerialPortInfo> after)
    {
        var b = before.ToList();
        var a = after.ToList();
        var bn = b.Select(p => p.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var an = a.Select(p => p.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        return new PortChange(SerialPortInfo.Order(a), a.Where(p => !bn.Contains(p.Name)).ToList(), b.Where(p => !an.Contains(p.Name)).ToList());
    }
}

public static class PortPick
{
    /// <summary>The port to have chosen after a change: the one chosen while it is still there; else the only ESP-looking
    /// port that just appeared; else the only ESP-looking port there is; else none.</summary>
    public static SerialPortInfo? After(PortChange c, SerialPortInfo? chosen)
    {
        if (chosen != null)
        {
            var still = c.Now.FirstOrDefault(p => string.Equals(p.Name, chosen.Name, StringComparison.OrdinalIgnoreCase));
            if (still != null) return still;
        }
        var fresh = c.Added.Where(p => p.IsEspLike).ToList();
        if (fresh.Count == 1) return fresh[0];
        var esp = c.Now.Where(p => p.IsEspLike).ToList();
        return esp.Count == 1 ? esp[0] : null;
    }

    /// <summary>The same device under any name: its vendor and product (an ESP's own USB comes back as another COM port).</summary>
    public static bool SameDevice(SerialPortInfo a, SerialPortInfo b)
        => string.Equals(a.Name, b.Name, StringComparison.OrdinalIgnoreCase) || (a.Vid != 0 && a.Vid == b.Vid && a.Pid == b.Pid);

    /// <summary>Waits for a port that went away to come back - by its name, or (its own USB) as the same vendor and
    /// product under a new name - at most <paramref name="timeoutMs"/>. Null when it does not.</summary>
    public static SerialPortInfo? WaitForReturn(Func<IReadOnlyList<SerialPortInfo>> list, SerialPortInfo gone, ISet<string>? before,
        int timeoutMs, CancellationToken ct, Action<int>? sleep = null)
    {
        sleep ??= Thread.Sleep;
        int waited = 0;
        while (true)
        {
            ct.ThrowIfCancellationRequested();
            IReadOnlyList<SerialPortInfo> now;
            try { now = list(); } catch (Exception) { now = Array.Empty<SerialPortInfo>(); }
            var same = now.FirstOrDefault(p => string.Equals(p.Name, gone.Name, StringComparison.OrdinalIgnoreCase));
            if (same != null) return same;
            var moved = now.FirstOrDefault(p => gone.Vid != 0 && p.Vid == gone.Vid && p.Pid == gone.Pid
                                                && (before == null || !before.Contains(p.Name)));
            if (moved != null) return moved;
            if (waited >= timeoutMs) return null;
            sleep(200);
            waited += 200;
        }
    }

    /// <summary>Whether an error on a port means the device was pulled out: its name is no longer among the ports.</summary>
    public static bool IsUnplugged(string name, IReadOnlyList<SerialPortInfo> now)
        => !now.Any(p => string.Equals(p.Name, name, StringComparison.OrdinalIgnoreCase));
}

/// <summary>Looks at the ports when poked (a device arrived or left) and once a second, and says what changed.</summary>
public sealed class PortWatcher : IDisposable
{
    private readonly Func<IReadOnlyList<SerialPortInfo>> _list;
    private readonly object _gate = new();
    private IReadOnlyList<SerialPortInfo> _last;
    private Timer? _timer;

    public event Action<PortChange>? Changed;

    public PortWatcher(Func<IReadOnlyList<SerialPortInfo>> list)
    {
        _list = list;
        _last = Safe();
    }

    public IReadOnlyList<SerialPortInfo> Current { get { lock (_gate) return _last; } }

    /// <summary>The poll fallback, once a second (0 = none: the tests poke by hand).</summary>
    public void Start(int pollMs = 1000)
    {
        if (pollMs > 0) _timer = new Timer(_ => Poke(), null, pollMs, pollMs);
    }

    /// <summary>Look now (Windows said a device arrived or left).</summary>
    public PortChange? Poke()
    {
        var now = Safe();
        PortChange c;
        lock (_gate)
        {
            c = PortChange.Between(_last, now);
            if (!c.Any) return null;
            _last = now;
        }
        Changed?.Invoke(c);
        return c;
    }

    private IReadOnlyList<SerialPortInfo> Safe()
    {
        try { return _list(); } catch (Exception) { return Array.Empty<SerialPortInfo>(); }
    }

    public void Dispose()
    {
        _timer?.Dispose();
        _timer = null;
    }
}
