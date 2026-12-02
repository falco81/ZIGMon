using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;

namespace ZigmonNotifier.Core;

public enum ConnectionState
{
    /// <summary>No address or key yet.</summary>
    NotConfigured,
    Connecting,
    Connected,
    /// <summary>Something failed; trying again by itself after <see cref="ConnectionStatus.RetryIn"/>.</summary>
    Retrying,
    /// <summary>Stopped until the user does something (wrong key, certificate changed, redirect).</summary>
    NeedsAttention,
    Stopped,
}

public sealed record ConnectionStatus(
    ConnectionState State, string Message, HelloInfo? Hello = null, TimeSpan? RetryIn = null, ZigmonErrorKind? Error = null)
{
    public static readonly ConnectionStatus NotConfigured =
        new(ConnectionState.NotConfigured, "Not set up yet - right-click the icon and choose Connection.");
}

/// <summary>
/// The long-poll loop: hello → sensors → wait, wait, wait... A reset (or a new
/// boot id) re-reads the sensors and goes on from their seq; failures back off
/// 1 s, 2 s, 4 s ... 60 s; a 429 waits at least a minute; a wrong key stops
/// the loop until the user acts. (1.5.0) A rejected certificate or a redirect
/// no longer stops it: a VPN or a network that inspects HTTPS shows another
/// certificate only while it is up, so they are said (Needs attention) and tried
/// again every minute - the key is never sent, as TLS fails before any request.
/// <see cref="Nudge"/> (the network changed) tries again at once.
/// Events are raised on the loop's thread.
/// </summary>
public sealed class NotifierService
{
    public static readonly TimeSpan MaxBackoff = TimeSpan.FromSeconds(60);

    private readonly INotifierApi _api;
    private readonly Action<string> _log;
    private readonly Func<TimeSpan, CancellationToken, Task> _delay;
    private readonly object _gate = new();
    private Dictionary<string, SensorInfo> _sensors = new(StringComparer.Ordinal);
    private List<string> _order = new();
    private ConnectionStatus _status = new(ConnectionState.Connecting, "Connecting…");

    public event Action<ConnectionStatus>? StatusChanged;
    public event Action<IReadOnlyList<SensorInfo>>? SensorsChanged;
    public event Action<IReadOnlyList<TriggerEvent>>? EventsArrived;
    /// <summary>(1.7.0) A hello read again because ZIGMon said a permission changed (the wait's mark, ZIGMon 5.67) - what
    /// the key may do now, for the app to apply at once.</summary>
    public event Action<HelloInfo>? PermissionsChanged;

    /// <summary>(1.7.0) Asked when hello says a new key is due (ZIGMon 5.67): makes one, gives it to ZIGMon and starts using
    /// it; true when the key changed. Never asked more than once in <see cref="RotateRetry"/> after one that did not.</summary>
    public Func<CancellationToken, Task<bool>>? Rotate { get; set; }
    public static readonly TimeSpan RotateRetry = TimeSpan.FromMinutes(10);
    private DateTimeOffset _rotateTried = DateTimeOffset.MinValue;

    public NotifierService(INotifierApi api, Action<string>? log = null, Func<TimeSpan, CancellationToken, Task>? delay = null)
    {
        _api = api ?? throw new ArgumentNullException(nameof(api));
        _log = log ?? (_ => { });
        _delay = delay ?? ((t, ct) => Task.Delay(t, ct));
    }

    public ConnectionStatus Status { get { lock (_gate) return _status; } }

    /// <summary>The sensors as last read, with states kept up to date by the events.</summary>
    public IReadOnlyList<SensorInfo> Sensors
    {
        get { lock (_gate) return _order.Select(id => _sensors[id]).ToList(); }
    }

    /// <summary>1, 2, 4, 8, 16, 32, 60, 60 ... seconds for the 1st, 2nd ... failure in a row.</summary>
    /// <summary>(1.5.0) How often a rejected certificate or a redirect is tried again.</summary>
    public static readonly TimeSpan AttentionRetry = TimeSpan.FromSeconds(60);

    private readonly object _wakeGate = new();
    private CancellationTokenSource _wake = new();

    /// <summary>(1.5.0) The network changed (a VPN up or down, another Wi-Fi, back from sleep): the request under way and
    /// any wait end, and the loop tries again at once. A connection is never kept on a network that went away.</summary>
    public void Nudge()
    {
        CancellationTokenSource old;
        lock (_wakeGate) { old = _wake; _wake = new CancellationTokenSource(); }
        try { old.Cancel(); } catch (ObjectDisposedException) { }
        old.Dispose();
    }

    private CancellationToken WakeToken() { lock (_wakeGate) return _wake.Token; }

    public static TimeSpan Backoff(int failuresInARow)
    {
        if (failuresInARow <= 1) return TimeSpan.FromSeconds(1);
        if (failuresInARow > 7) return MaxBackoff;
        double s = Math.Pow(2, failuresInARow - 1);
        return TimeSpan.FromSeconds(Math.Min(s, MaxBackoff.TotalSeconds));
    }

    public async Task RunAsync(CancellationToken cancellationToken)
    {
        HelloInfo? hello = null;
        string boot = "";
        long seq = 0;
        string? perms = null;
        int failures = 0;
        SetStatus(new ConnectionStatus(ConnectionState.Connecting, "Connecting…"));

        while (true)
        {
            // (1.5.0) each round can be ended by a nudge (the network changed) as well as by Stop
            using var round = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, WakeToken());
            var ct = round.Token;
            try
            {
                cancellationToken.ThrowIfCancellationRequested();
                if (hello is null)
                {
                    var h = await _api.HelloAsync(ct).ConfigureAwait(false);
                    var snap = await _api.SensorsAsync(ct).ConfigureAwait(false);
                    PublishSensors(snap.Sensors);
                    boot = h.Boot;
                    seq = h.Seq;
                    if (snap.Boot != h.Boot) { boot = snap.Boot; seq = snap.Seq; } // restarted in between
                    hello = h;
                    perms = h.Perms;
                    failures = 0;
                    _log("connected to " + (h.House.Length > 0 ? h.House : "ZIGMon") + " " + h.Version);
                    SetStatus(Connected(h));
                    if (await RotateIfDue(h, ct).ConfigureAwait(false)) { hello = null; continue; }
                }

                var w = await _api.WaitAsync(seq, boot, perms, ct).ConfigureAwait(false);
                if (failures > 0 || Status.State != ConnectionState.Connected)
                {
                    failures = 0;
                    SetStatus(Connected(hello));
                }

                if (w.Perms is { } mark && perms is not null && mark != perms)
                {
                    // (1.7.0) a permission changed in ZIGMon (or a new key is wanted): what the key may do and see, now
                    _log("permissions changed in ZIGMon; reading them again");
                    var h = await _api.HelloAsync(ct).ConfigureAwait(false);
                    var snap = await _api.SensorsAsync(ct).ConfigureAwait(false);
                    PublishSensors(snap.Sensors);
                    hello = h;
                    perms = h.Perms ?? mark;
                    SetStatus(Connected(h));
                    Raise(() => PermissionsChanged?.Invoke(h));
                    if (snap.Boot != boot || w.Reset) { boot = snap.Boot; seq = snap.Seq; continue; }
                    if (await RotateIfDue(h, ct).ConfigureAwait(false)) { hello = null; continue; }
                }

                if (w.Reset || w.Boot != boot)
                {
                    _log("event stream reset; reading the sensors again");
                    var snap = await _api.SensorsAsync(ct).ConfigureAwait(false);
                    PublishSensors(snap.Sensors);
                    boot = snap.Boot;
                    seq = snap.Seq;
                    continue;
                }

                long from = seq;
                var fresh = w.Events.Where(e => e.Seq > from).OrderBy(e => e.Seq).ToList();
                if (fresh.Count > 0)
                {
                    ApplyEvents(fresh);
                    seq = Math.Max(seq, fresh[^1].Seq);
                    Raise(() => EventsArrived?.Invoke(fresh));
                }
                seq = Math.Max(seq, w.Seq);
            }
            catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
            {
                SetStatus(new ConnectionStatus(ConnectionState.Stopped, "Stopped.", hello));
                return;
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                // (1.5.0) nudged: the network changed - ask again at once, from where the events stood (none is lost)
                _log("the network changed; connecting again");
                failures = 0;
                continue;
            }
            catch (Exception ex)
            {
                var z = ex as ZigmonException
                    ?? new ZigmonException(ZigmonErrorKind.Protocol, "Something unexpected went wrong (" + ex.GetType().Name + ").");
                if (z.Kind is ZigmonErrorKind.Unauthorized)
                {
                    _log("stopped: " + z.Kind);
                    SetStatus(new ConnectionStatus(ConnectionState.NeedsAttention, z.Message, hello, null, z.Kind));
                    return;
                }
                TimeSpan wait;
                if (z.Kind is ZigmonErrorKind.Certificate or ZigmonErrorKind.Redirect)
                {
                    // (1.5.0) said, and tried again in a minute (or at once when the network changes): a VPN's or a
                    // captive portal's certificate goes away with it. Logged once, not every minute.
                    wait = AttentionRetry;
                    if (Status.State != ConnectionState.NeedsAttention || Status.Error != z.Kind)
                        _log("not accepted (" + z.Kind + "), trying again every " + (int)wait.TotalSeconds + " s: " + z.Message);
                    SetStatus(new ConnectionStatus(ConnectionState.NeedsAttention, z.Message, null, wait, z.Kind));
                }
                else
                {
                    failures++;
                    wait = Backoff(failures);
                    if (z.Kind == ZigmonErrorKind.RateLimited)
                        wait = z.RetryAfter is { } ra && ra > MaxBackoff ? ra : MaxBackoff;
                    _log("failed (" + z.Kind + "), trying again in " + (int)wait.TotalSeconds + " s: " + z.Message);
                    SetStatus(new ConnectionStatus(ConnectionState.Retrying, z.Message, hello, wait, z.Kind));
                }
                try
                {
                    await _delay(wait, ct).ConfigureAwait(false);
                }
                catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
                {
                    // (1.5.0) nudged while waiting: try again now
                    _log("the network changed; connecting again");
                    failures = 0;
                }
                catch (OperationCanceledException)
                {
                    SetStatus(new ConnectionStatus(ConnectionState.Stopped, "Stopped.", hello));
                    return;
                }
            }
        }
    }

    /// <summary>(1.7.0) A new key when ZIGMon wants one: true when the key changed (hello is then asked again with it,
    /// which makes it the key in ZIGMon).</summary>
    private async Task<bool> RotateIfDue(HelloInfo h, CancellationToken ct)
    {
        if (!h.Rotate.Due || Rotate is not { } rotate) return false;
        var now = DateTimeOffset.UtcNow;
        if (now - _rotateTried < RotateRetry) return false;
        _rotateTried = now;
        try
        {
            if (!await rotate(ct).ConfigureAwait(false)) return false;
            _rotateTried = DateTimeOffset.MinValue;
            _log("the key was changed (rotation)");
            return true;
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            throw;
        }
        catch (Exception ex)
        {
            // the key in use goes on working: tried again later, nothing else stops
            _log("changing the key did not work this time (" + ex.GetType().Name + "); the key in use goes on working");
            return false;
        }
    }

    private static ConnectionStatus Connected(HelloInfo h) =>
        new(ConnectionState.Connected, "Connected" + (h.House.Length > 0 ? " to " + h.House : ""), h);

    private void PublishSensors(IReadOnlyList<SensorInfo> sensors)
    {
        lock (_gate)
        {
            _sensors = sensors.ToDictionary(s => s.Id, StringComparer.Ordinal);
            _order = sensors.Select(s => s.Id).ToList();
        }
        var copy = Sensors;
        Raise(() => SensorsChanged?.Invoke(copy));
    }

    private void ApplyEvents(IReadOnlyList<TriggerEvent> events)
    {
        bool changed = false;
        lock (_gate)
        {
            foreach (var e in events)
            {
                if (!_sensors.TryGetValue(e.Device, out var s)) continue;
                bool? active = e.Kind == SensorKinds.Button ? s.Active : e.Active;
                _sensors[e.Device] = s with { Active = active, At = e.At, Online = true };
                changed = true;
            }
        }
        if (changed)
        {
            var copy = Sensors;
            Raise(() => SensorsChanged?.Invoke(copy));
        }
    }

    private void SetStatus(ConnectionStatus status)
    {
        lock (_gate) _status = status;
        Raise(() => StatusChanged?.Invoke(status));
    }

    private void Raise(Action a)
    {
        try { a(); }
        catch (Exception ex) { _log("a listener failed: " + ex.GetType().Name); }
    }
}
