using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;
using ZigmonNotifier.Views;

namespace ZigmonNotifier;

/// <summary>What a topic window got from ZIGMon: the answer, or why not (and whether it is because ZIGMon does not allow it).</summary>
internal sealed record TopicFetch(TopicSnapshot? Snapshot, string? Problem, bool Locked);

// ---- (1.4.7) the Stream Deck's windows: a topic overview, or one TV's remote, opened and closed by a key ----------------
// ---- and the tray's at-a-glance rows: each opens its window of the app (House power, Batteries, Offline devices, Alerts)

internal sealed partial class AppController
{
    private readonly DeckBridge _deckBridge;
    private TopicPermissions _topics = TopicPermissions.None;
    private ControlPermissions _controls = ControlPermissions.None;
    private readonly Dictionary<string, TopicWindow> _topicWindows = new(StringComparer.Ordinal);
    private readonly Dictionary<string, RemoteWindow> _tvWindows = new(StringComparer.Ordinal);
    private readonly Dictionary<string, TopicSnapshot> _topicCache = new(StringComparer.Ordinal);
    private (DeckRequest Ask, DateTimeOffset At)? _deckWaiting;
    private DeckSaid? _deckSaid;

    /// <summary>A sensor of a topic changed (heard on the app's own long poll): its open window asks again.</summary>
    public event Action<string>? TopicNudged;

    /// <summary>What this key may do with the topic windows, as the last hello said.</summary>
    public TopicPermissions Topics => _topics;

    /// <summary>What it may do from them (switch sockets, hush the alerts), and whether ZIGMon has Offline devices and Alerts.</summary>
    public ControlPermissions Controls => _controls;

    /// <summary>(1.6.0) Whether a topic's window is open and shown now (the tray's Windows › panel marks it).</summary>
    public bool IsTopicOpen(string topic) => _topicWindows.TryGetValue(topic, out var w) && w.IsVisible;

    /// <summary>The Stream Deck link as it stands, for Settings: wanted, registered for which exe, the last request.</summary>
    public DeckLinkState DeckLink { get; private set; } = DeckLinkState.None;

    private void SetTopicPermissions(TopicPermissions p, ControlPermissions c)
    {
        bool changed = p != _topics || c != _controls;
        _topics = p;
        _controls = c;
        UpdateDeckLink();
        if (changed) TopicPermissionsChanged?.Invoke();
    }

    /// <summary>The permissions of the windows changed (an open window shows or hides its switches, says what is locked).</summary>
    public event Action? TopicPermissionsChanged;

    /// <summary>
    /// The URI the deck launches exists only while a deck window is allowed at all - a topic window OR the TV remote (a key
    /// with the TV remote alone needs it as well); default: neither is. Registered again on every hello (the exe may have
    /// moved with an update), written only when it differs.
    /// </summary>
    private void UpdateDeckLink()
    {
        bool wanted = Core.DeckLink.Wanted(_topics, _remote);
        string? exe = DeckBridge.Register(wanted);
        DeckLink = DeckLink with { Wanted = wanted, Exe = exe };
    }

    private void DeckNoted(DeckRequest ask, bool ok, string result, string? why = null)
    {
        string what = ask.IsTv ? "TV remote" + (Remotes.Devices.FirstOrDefault(d => d.Id == ask.TvId) is { } dev ? " (" + dev.Name + ")" : "")
            : TopicNames.Title(ask.View);
        DeckLink = DeckLink with { Last = new DeckLinkRequest(DateTimeOffset.UtcNow, what, ok, result) };
        _deckSaid = new DeckSaid(DateTimeOffset.UtcNow, ask.View, ask.TvId, ok, why);
        Log("deck " + ask.View + ": " + (ok ? "ok" : "refused " + (why ?? "")));
        StatusChanged?.Invoke();
    }

    /// <summary>Started by a deck key while the app was not running: done once connected (or forgotten after 2 minutes).</summary>
    public void DeckAskOnceConnected(DeckRequest ask)
    {
        if (Status.State == ConnectionState.Connected && _lastHello is not null) OnDeckAsk(ask);
        else
        {
            _deckWaiting = (ask, DateTimeOffset.UtcNow);
            DeckNoted(ask, false, "waiting for the connection to ZIGMon", DeckSaid.Starting);
            TellDeck();
        }
    }

    private void RunDeckAskWaiting()
    {
        if (_deckWaiting is not { } w) return;
        _deckWaiting = null;
        if (DateTimeOffset.UtcNow - w.At < TimeSpan.FromMinutes(2)) _ui.BeginInvoke(() => OnDeckAsk(w.Ask));
    }

    /// <summary>A key pressed: open the window, bring it to the front, or close it (<see cref="DeckToggle"/>).</summary>
    internal void OnDeckAsk(DeckRequest ask)
    {
        if (_disposed) return;
        if (_lastHello is null && Status.State != ConnectionState.Connected)
        {
            // never connected yet (the app just started for this press): done once it is
            DeckAskOnceConnected(ask);
            return;
        }
        if (ask.IsTv)
        {
            if (ask.TvId is { } id) _ = ToggleTvAsync(id);
            return;
        }
        var action = ToggleTopic(ask.View, null, Decide(_topicWindows.GetValueOrDefault(ask.View)));
        DeckNoted(ask, true, action switch { ToggleAction.Close => "closed", ToggleAction.Front => "brought to the front", _ => "opened" });
        TellDeck();
    }

    private static ToggleAction Decide(System.Windows.Window? w) =>
        DeckToggle.Decide(w is not null, w?.IsVisible == true, w?.WindowState == System.Windows.WindowState.Minimized,
            w is not null && Native.IsForeground(w));

    /// <summary>
    /// A row of the tray's overview clicked: its window opens, comes to the front when it is behind, closes when it was in
    /// front when the menu opened (<see cref="TrayToggle"/>). Never the browser.
    /// </summary>
    public void ToggleFromTray(string topic, string? focus, DateTimeOffset menuOpenedAt)
    {
        if (!TopicNames.IsTopic(topic)) return;
        _topicWindows.TryGetValue(topic, out var w);
        bool front = w is not null && TrayToggle.WasInFront(Native.IsForeground(w), w.DeactivatedAt, menuOpenedAt);
        var action = TrayToggle.Decide(w is not null, w?.IsVisible == true, w?.WindowState == System.Windows.WindowState.Minimized, front);
        // a line under a row (one alert, one battery) is shown in its window, never closes it
        if (action == ToggleAction.Close && focus is not null) action = ToggleAction.Front;
        ToggleTopic(topic, focus, action);
    }

    /// <summary>An alert card's Show: the Alerts window, on that alert (opened, or brought to the front - never closed).</summary>
    public void ShowAlertsWindow(string? alertId)
    {
        _topicWindows.TryGetValue(TopicNames.Alerts, out var w);
        ToggleTopic(TopicNames.Alerts, alertId, w is null || !w.IsVisible ? ToggleAction.Open : ToggleAction.Front);
    }

    /// <summary>The topic's window: opened (it says itself what is not allowed), brought forward, or closed.</summary>
    private ToggleAction ToggleTopic(string topic, string? focus, ToggleAction action)
    {
        if (!TopicNames.IsTopic(topic)) return action;
        _topicWindows.TryGetValue(topic, out var w);
        switch (action)
        {
            case ToggleAction.Close when w is not null:
                w.Close();
                return action;
            case ToggleAction.Front when w is not null:
                BringForward(w);
                if (focus is not null) w.FocusOn(focus);
                return action;
        }
        if (w is not null)
        {
            // hidden but not closed: shown again
            w.Show();
            BringForward(w);
            if (focus is not null) w.FocusOn(focus);
            return ToggleAction.Front;
        }
        // not allowed, not connected: the window opens all the same and says so (and what to switch on)
        var win = new TopicWindow(this, topic, focus);
        win.Closed += (_, _) =>
        {
            if (_topicWindows.TryGetValue(topic, out var x) && ReferenceEquals(x, win)) _topicWindows.Remove(topic);
            TellDeck();
        };
        _topicWindows[topic] = win;
        win.Show();
        BringForward(win);
        TellDeck();
        return ToggleAction.Open;
    }

    private async Task ToggleTvAsync(string id)
    {
        var ask = new DeckRequest(DeckRequest.Tv, id);
        _tvWindows.TryGetValue(id, out var w);
        switch (Decide(w))
        {
            case ToggleAction.Close:
                w!.Close();
                DeckNoted(ask, true, "closed");
                TellDeck();
                return;
            case ToggleAction.Front:
                BringForward(w!);
                DeckNoted(ask, true, "brought to the front");
                TellDeck();
                return;
        }
        // the TV must be one ZIGMon shares with this computer now (asked again unless it was listed a moment ago)
        if (_remote.Control && (RemotesReadAt is not { } at || DateTimeOffset.UtcNow - at > TimeSpan.FromSeconds(20) || Remotes.Devices.All(d => d.Id != id)))
            await RefreshRemotesAsync();
        if (_tvWindows.ContainsKey(id)) return; // a second press while ZIGMon was asked
        var (device, why) = DeckTv.Find(_remote, Remotes, id);
        if (device is null)
        {
            string word = !_remote.Offered ? DeckSaid.Old : _remote.LockedReason() is not null ? DeckSaid.NotAllowed : DeckSaid.NoTv;
            DeckNoted(ask, false, why ?? "this TV cannot be used from here", word);
            TellDeck();
            NoticeWindow.ShowInfo("TV remote", why ?? "This TV cannot be used from here.", "Stream Deck");
            return;
        }
        var win = new RemoteWindow(this, id);
        win.Closed += (_, _) =>
        {
            if (_tvWindows.TryGetValue(id, out var x) && ReferenceEquals(x, win)) _tvWindows.Remove(id);
            TellDeck();
        };
        _tvWindows[id] = win;
        win.Show();
        BringForward(win);
        DeckNoted(ask, true, "opened");
        TellDeck();
    }

    /// <summary>The plugin's "open" marks: which windows are open now, and what came of the last press.</summary>
    private void TellDeck()
    {
        if (_disposed && _topicWindows.Count == 0 && _tvWindows.Count == 0) return;
        DeckBridge.WriteOpen(_topicWindows.Where(kv => kv.Value.IsVisible).Select(kv => kv.Key).ToList(), _tvWindows.Keys.ToList(), _deckSaid);
    }

    // ---- (1.6.0) the Zigbee map: where each device was put, and the view -----------------------------------

    /// <summary>A device dropped somewhere on the map: kept by its opaque id.</summary>
    public void SaveMapPlace(string id, double x, double y)
    {
        if (!ZigbeeMapModel.IsNodeId(id) || !double.IsFinite(x) || !double.IsFinite(y)) return;
        var places = Settings.ZigbeeMap.Places;
        if (!places.ContainsKey(id) && places.Count >= ZigbeeMapSettings.MostPlaces) return;
        places[id] = new MapPlace { X = Math.Round(Math.Clamp(x, -ZigbeeMapSettings.Far + 1, ZigbeeMapSettings.Far - 1), 1),
                                    Y = Math.Round(Math.Clamp(y, -ZigbeeMapSettings.Far + 1, ZigbeeMapSettings.Far - 1), 1) };
        Save();
    }

    /// <summary>The map's zoom and centre, kept for the next time it opens.</summary>
    public void SaveMapView(double zoom, double cx, double cy)
    {
        var m = Settings.ZigbeeMap;
        if (!double.IsFinite(zoom) || !double.IsFinite(cx) || !double.IsFinite(cy)) return;
        m.Zoom = Math.Clamp(zoom, ZigbeeMapModel.MinZoom, ZigbeeMapModel.MaxZoom);
        m.CenterX = Math.Clamp(cx, -ZigbeeMapSettings.Far + 1, ZigbeeMapSettings.Far - 1);
        m.CenterY = Math.Clamp(cy, -ZigbeeMapSettings.Far + 1, ZigbeeMapSettings.Far - 1);
        m.ViewSet = true;
        Save();
    }

    /// <summary>Every device back where the map lays it out.</summary>
    public void ResetMapPlaces()
    {
        Settings.ZigbeeMap.Places.Clear();
        Save();
    }

    /// <summary>What was read last time for a topic (shown at once when its window opens).</summary>
    public TopicSnapshot? CachedTopic(string topic) => _topicCache.TryGetValue(topic, out var s) ? s : null;

    /// <summary>One topic from ZIGMon; the request runs on the thread pool, the caller awaits it without blocking.</summary>
    public async Task<TopicFetch> FetchTopicAsync(string topic)
    {
        var client = _client;
        if (client is null) return new TopicFetch(null, Settings.HasConnection ? "Not connected to ZIGMon just now." : "The app is not set up yet (Connection).", false);
        // a window this ZIGMon has not (Offline devices, Alerts from a 5.63): said at once, nothing asked
        if (TopicNames.IsAppOnly(topic) && _topics.Offered && (!_controls.Offered || TopicNames.NeedsListed(topic) && !_controls.Topics.Contains(topic)))
            return new TopicFetch(null, NativeViews.Lock(topic, _topics, _controls)?.Body, true);
        try
        {
            var snap = await Task.Run(() => client.GetTopicAsync(topic, CancellationToken.None));
            if (!ReferenceEquals(client, _client)) return new TopicFetch(null, "The connection changed.", false);
            _topicCache[topic] = snap;
            return new TopicFetch(snap, null, false);
        }
        catch (ZigmonException ex)
        {
            Log("topic " + topic + ": " + ex.Kind);
            if (ex.Status == 403)
            {
                LookAtPermissions(TimeSpan.FromSeconds(20));
                return new TopicFetch(null, new TopicPermissions(false, false) { Offered = true }.LockedReason(), true);
            }
            if (ex.Status is 400 or 404 && !_topics.Offered) return new TopicFetch(null, _topics.LockedReason(), true);
            return new TopicFetch(null, ex.Message, false);
        }
        catch (Exception ex)
        {
            Log("topic " + topic + ": " + ex.GetType().Name);
            return new TopicFetch(null, "ZIGMon could not be asked just now.", false);
        }
    }

    /// <summary>A standing alert acknowledged from the security window (the key's topics.ack, checked by ZIGMon).</summary>
    public async Task<(bool Ok, string Message)> AckAlertAsync(string id)
    {
        var client = _client;
        if (client is null) return (false, "Not connected to ZIGMon just now.");
        try
        {
            return await Task.Run(() => client.AckAlertAsync(id, CancellationToken.None));
        }
        catch (ZigmonException ex)
        {
            return (false, ex.Message);
        }
        catch (Exception ex)
        {
            Log("ack: " + ex.GetType().Name);
            return (false, "ZIGMon could not be asked just now.");
        }
    }

    /// <summary>A socket switched from House power (controls.switch, checked by ZIGMon - the key's list too).</summary>
    public async Task<(bool Ok, string Message, bool? On)> SwitchPlugAsync(string id, bool on, bool byHand)
    {
        var client = _client;
        if (client is null) return (false, "Not connected to ZIGMon just now.", null);
        try
        {
            var r = await Task.Run(() => client.SwitchPlugAsync(id, on, byHand, CancellationToken.None));
            if (r.Ok) LookAtPermissions(TimeSpan.FromMinutes(5));
            return r;
        }
        catch (ZigmonException ex)
        {
            return (false, ex.Message, null);
        }
        catch (Exception ex)
        {
            Log("switch: " + ex.GetType().Name);
            return (false, "ZIGMon could not be asked just now.", null);
        }
    }

    /// <summary>The alert notifications hushed (or heard again) from the Alerts window (controls.hush, checked by ZIGMon).</summary>
    public async Task<(bool Ok, string Message, DateTimeOffset? Until)> HushAsync(HushChoice choice)
    {
        var client = _client;
        if (client is null) return (false, "Not connected to ZIGMon just now.", null);
        try
        {
            return await Task.Run(() => client.HushAsync(choice, CancellationToken.None));
        }
        catch (ZigmonException ex)
        {
            return (false, ex.Message, null);
        }
        catch (Exception ex)
        {
            Log("hush: " + ex.GetType().Name);
            return (false, "ZIGMon could not be asked just now.", null);
        }
    }

    private void CloseDeckWindows()
    {
        bool any = _topicWindows.Count > 0 || _tvWindows.Count > 0;
        foreach (var w in _topicWindows.Values.ToList()) w.Close();
        foreach (var w in _tvWindows.Values.ToList()) w.Close();
        _deckBridge.Dispose();
        if (any) DeckBridge.WriteOpen(Array.Empty<string>(), Array.Empty<string>());
    }
}
