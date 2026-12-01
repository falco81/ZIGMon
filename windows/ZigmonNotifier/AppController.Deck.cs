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

internal sealed partial class AppController
{
    private readonly DeckBridge _deckBridge;
    private TopicPermissions _topics = TopicPermissions.None;
    private readonly Dictionary<string, TopicWindow> _topicWindows = new(StringComparer.Ordinal);
    private readonly Dictionary<string, RemoteWindow> _tvWindows = new(StringComparer.Ordinal);
    private readonly Dictionary<string, TopicSnapshot> _topicCache = new(StringComparer.Ordinal);
    private (DeckRequest Ask, DateTimeOffset At)? _deckWaiting;

    /// <summary>A sensor of a topic changed (heard on the app's own long poll): its open window asks again.</summary>
    public event Action<string>? TopicNudged;

    /// <summary>What this key may do with the topic windows, as the last hello said.</summary>
    public TopicPermissions Topics => _topics;

    private void SetTopicPermissions(TopicPermissions p)
    {
        _topics = p;
        // the URI the deck launches exists only while a deck window is allowed at all (default: neither is)
        DeckBridge.Register(p.View || _remote.Control);
    }

    /// <summary>Started by a deck key while the app was not running: done once connected (or forgotten after 2 minutes).</summary>
    public void DeckAskOnceConnected(DeckRequest ask)
    {
        if (Status.State == ConnectionState.Connected && _lastHello is not null) OnDeckAsk(ask);
        else _deckWaiting = (ask, DateTimeOffset.UtcNow);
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
        if (ask.IsTv)
        {
            if (ask.TvId is { } id) _ = ToggleTvAsync(id);
            return;
        }
        ToggleTopic(ask.View);
    }

    private static ToggleAction Decide(System.Windows.Window? w) =>
        DeckToggle.Decide(w is not null, w?.IsVisible == true, w?.WindowState == System.Windows.WindowState.Minimized,
            w is not null && Native.IsForeground(w));

    public void ToggleTopic(string topic)
    {
        if (!TopicNames.IsTopic(topic)) return;
        _topicWindows.TryGetValue(topic, out var w);
        switch (Decide(w))
        {
            case ToggleAction.Close:
                w!.Close();
                return;
            case ToggleAction.Front:
                BringForward(w!);
                return;
        }
        // not allowed, not connected: the window opens all the same and says so (and what to switch on)
        var win = new TopicWindow(this, topic);
        win.Closed += (_, _) =>
        {
            if (_topicWindows.TryGetValue(topic, out var x) && ReferenceEquals(x, win)) _topicWindows.Remove(topic);
            TellDeck();
        };
        _topicWindows[topic] = win;
        win.Show();
        BringForward(win);
        TellDeck();
    }

    private async Task ToggleTvAsync(string id)
    {
        _tvWindows.TryGetValue(id, out var w);
        switch (Decide(w))
        {
            case ToggleAction.Close:
                w!.Close();
                return;
            case ToggleAction.Front:
                BringForward(w!);
                return;
        }
        // the TV must be one ZIGMon shares with this computer now (asked again unless it was listed a moment ago)
        if (_remote.Control && (RemotesReadAt is not { } at || DateTimeOffset.UtcNow - at > TimeSpan.FromSeconds(20) || Remotes.Devices.All(d => d.Id != id)))
            await RefreshRemotesAsync();
        if (_tvWindows.ContainsKey(id)) return; // a second press while ZIGMon was asked
        var (device, why) = DeckTv.Find(_remote, Remotes, id);
        if (device is null)
        {
            Log("deck tv: refused");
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
        TellDeck();
    }

    /// <summary>The plugin's "open" marks: which windows are open now.</summary>
    private void TellDeck()
    {
        if (_disposed && _topicWindows.Count == 0 && _tvWindows.Count == 0) return;
        DeckBridge.WriteOpen(_topicWindows.Keys.ToList(), _tvWindows.Keys.ToList());
    }

    /// <summary>What was read last time for a topic (shown at once when its window opens).</summary>
    public TopicSnapshot? CachedTopic(string topic) => _topicCache.TryGetValue(topic, out var s) ? s : null;

    /// <summary>One topic from ZIGMon; the request runs on the thread pool, the caller awaits it without blocking.</summary>
    public async Task<TopicFetch> FetchTopicAsync(string topic)
    {
        var client = _client;
        if (client is null) return new TopicFetch(null, Settings.HasConnection ? "Not connected to ZIGMon just now." : "The app is not set up yet (Connection).", false);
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

    private void CloseDeckWindows()
    {
        bool any = _topicWindows.Count > 0 || _tvWindows.Count > 0;
        foreach (var w in _topicWindows.Values.ToList()) w.Close();
        foreach (var w in _tvWindows.Values.ToList()) w.Close();
        _deckBridge.Dispose();
        if (any) DeckBridge.WriteOpen(Array.Empty<string>(), Array.Empty<string>());
    }
}
