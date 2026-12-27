using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Threading;
using ZigmonNotifier.Core;
using ZigmonNotifier.Views;

namespace ZigmonNotifier;

/// <summary>
/// The app's one owner of state: settings, the long-poll service, the tray icon,
/// the alerts and the windows. Everything here runs on the UI thread; the
/// service's events are passed over with the dispatcher.
/// </summary>
internal sealed partial class AppController : IDisposable
{
    private readonly Dispatcher _ui;
    private readonly SettingsStore _store;
    private readonly ISecretProtector _protector = new DpapiProtector();
    private readonly TrayIcon _tray;
    private readonly DispatcherTimer _tick;
    private readonly DispatcherTimer _updateTimer;
    private readonly UpdateManager _updates;
    private CancellationTokenSource? _cts;
    private NotifierService? _service;
    private ZigmonClient? _client;
    private HelloInfo? _lastHello;
    private DateTimeOffset _lastAutoCheck = DateTimeOffset.MinValue;
    private ConnectionWindow? _connectionWindow;
    private SensorsWindow? _sensorsWindow;
    private MessagesWindow? _messagesWindow;
    private ContactsWindow? _contactsWindow;
    private SettingsWindow? _settingsWindow;
    private RemoteWindow? _remoteWindow;
    private GlobalHotkey? _hotkey;
    private RemotePermissions _remote = RemotePermissions.None;
    private readonly TrayClickDispatcher _clicks;
    private SmsPermissions _sms = SmsPermissions.None;
    /// <summary>Thread key → SMS that came in there since it was last looked at.</summary>
    private readonly Dictionary<string, int> _unread = new(StringComparer.Ordinal);
    private TrayMenu? _menu;
    private bool _disposed;

    public NotifierSettings Settings { get; }
    public AlertManager Alerts { get; }
    public ConnectionStatus Status { get; private set; } = ConnectionStatus.NotConfigured;
    public IReadOnlyList<SensorInfo> Sensors { get; private set; } = Array.Empty<SensorInfo>();
    public UpdateStatus Update => _updates.Status;

    public event Action? StatusChanged;
    public event Action? SensorsChanged;
    public event Action? ExitRequested;
    /// <summary>(1.4.0) The SMS list, the contacts, the unread ones or the SMS permissions changed.</summary>
    public event Action? SmsChanged;
    /// <summary>(1.4.3) Settings' "Reset window positions": the open windows stop saving where they are until moved.</summary>
    public event Action? WindowPlacesReset;
    /// <summary>(1.4.4) The TVs and remotes, or what this key may do with them, changed.</summary>
    public event Action? RemoteChanged;

    public AppController(Dispatcher ui)
    {
        _ui = ui;
        // (1.5.0) a VPN up or down, another network, back from sleep: the connection is made again at once, not left on
        // a network that went away (or stopped on the VPN's certificate) - a burst of changes is one try, 2 s after the last
        _netSettle = new DispatcherTimer(DispatcherPriority.Background, ui) { Interval = TimeSpan.FromSeconds(2) };
        _netSettle.Tick += (_, _) => { _netSettle.Stop(); _client?.ResetConnections(); _service?.Nudge(); };
        System.Net.NetworkInformation.NetworkChange.NetworkAddressChanged += OnNetworkChanged;
        System.Net.NetworkInformation.NetworkChange.NetworkAvailabilityChanged += OnNetworkAvailability;
        Microsoft.Win32.SystemEvents.PowerModeChanged += OnPowerMode;
        _store = new SettingsStore(SettingsStore.DefaultPath());
        Settings = _store.Load(DateTimeOffset.UtcNow);
        Alerts = new AlertManager(this);
        _tray = new TrayIcon();
        _tray.MenuRequested += ShowMenu;
        // (1.4.3) the left, double and middle clicks do what Settings says (by default: as in 1.4.2)
        _clicks = new TrayClickDispatcher(g => Settings.TrayClicks.Get(g),
            () => TrayActions.DoubleClickDelay(System.Windows.Forms.SystemInformation.DoubleClickTime),
            new DispatcherDelayTimer(ui), RunTrayAction);
        _tray.Clicked += _clicks.OnClick;
        _tray.DoubleClicked += _clicks.OnDoubleClick;
        _tick = new DispatcherTimer(DispatcherPriority.Background, ui) { Interval = TimeSpan.FromSeconds(20) };
        _tick.Tick += (_, _) => Housekeeping();
        _tick.Start();

        _updates = new UpdateManager(AppVersions.Running, ReleaseKeys.Embedded, new UpdateInstaller(RealFileSystem.Instance),
            SelfUpdate.ExePath, UpdateInstaller.DefaultStagingDir(), SelfUpdate.Start, Log);
        _updates.StatusChanged += _ => _ui.BeginInvoke(() => StatusChanged?.Invoke());
        _updateTimer = new DispatcherTimer(DispatcherPriority.Background, ui) { Interval = UpdateManager.Period };
        _updateTimer.Tick += (_, _) => PeriodicUpdateLook();
        _updateTimer.Start();
        ApplyHotkey();
        UpdateTray();
        // (1.4.7) a Stream Deck key on this computer: a named event of this session, nothing on the network
        _deckBridge = new DeckBridge(r => _ui.BeginInvoke(() => OnDeckAsk(r)));
    }

    public static void Log(string line) => Debug.WriteLine("[ZIGMon Notifier] " + line); // never given the key

    public ServerAddress? Address => ServerAddress.TryParse(Settings.ServerUrl, out var a, out _) ? a : null;

    // ---- the connection ------------------------------------------------------------------

    public void Start()
    {
        Stop();
        Sensors = Array.Empty<SensorInfo>();
        SensorsChanged?.Invoke();
        if (!Settings.HasConnection || Address is not { } address)
        {
            SetStatus(ConnectionStatus.NotConfigured);
            return;
        }
        var key = KeyVault.TryLoad(Settings, _protector);
        if (key is null)
        {
            SetStatus(new ConnectionStatus(ConnectionState.NeedsAttention,
                "The saved key cannot be read on this Windows account. Enter it again in Connection."));
            return;
        }

        var client = ZigmonClient.Create(address, key, Settings.GetPin());
        var service = new NotifierService(client, Log);
        service.StatusChanged += s => _ui.BeginInvoke(() => { if (ReferenceEquals(service, _service)) SetStatus(s); });
        service.SensorsChanged += list => _ui.BeginInvoke(() =>
        {
            if (!ReferenceEquals(service, _service)) return;
            Sensors = list;
            RememberNames(list);
            SensorsChanged?.Invoke();
        });
        service.EventsArrived += list => _ui.BeginInvoke(() => { if (ReferenceEquals(service, _service)) OnEvents(list); });
        // (1.7.0) a permission changed in ZIGMon: applied now, not at the next look a minute or two later
        service.PermissionsChanged += h => _ui.BeginInvoke(() => { if (ReferenceEquals(service, _service)) ApplyPermissions(h); });
        // (1.7.0) a new key when ZIGMon wants one: made here, given to ZIGMon, saved, used
        service.Rotate = ct => RotateKeyAsync(client, ct);

        var cts = new CancellationTokenSource();
        _cts = cts;
        _service = service;
        _client = client;
        _lastHello = null;
        SetStatus(new ConnectionStatus(ConnectionState.Connecting, "Connecting…"));
        Task.Run(() => service.RunAsync(cts.Token)).ContinueWith(_ =>
        {
            client.Dispose();
            cts.Dispose();
        }, TaskScheduler.Default);
    }

    public void Stop()
    {
        SmsMessages = Array.Empty<SmsMessage>();
        Contacts = ContactBook.Empty;
        _unread.Clear();
        _sms = SmsPermissions.None;
        _remote = RemotePermissions.None;
        Remotes = RemoteList.Empty;
        Overview = null;
        var cts = _cts;
        _cts = null;
        _service = null;
        _client = null;
        try { cts?.Cancel(); } catch (ObjectDisposedException) { }
    }

    private void SetStatus(ConnectionStatus s)
    {
        Status = s;
        if (s.State == ConnectionState.Connected && s.Hello is { } hello && !ReferenceEquals(hello, _lastHello))
        {
            _lastHello = hello;
            OnHello(hello);
            SetSmsPermissions(hello.Sms, fresh: true);
            SetRemotePermissions(hello.Remote, fresh: true);
            SetAudioPermissions(hello.Audio);   // (ZIGMon 5.90) the gateways' audio
            SetHardwarePermissions(hello.Hardware);   // (1.12.1) the SD card, flashing, set-up over USB
            SetTopicPermissions(hello.Topics, hello.Controls);
            RunDeckAskWaiting();
            Overview = hello.Overview;
        }
        if (s.Hello is { } h && h.House.Length > 0 && h.House != Settings.House)
        {
            Settings.House = h.House;
            Save();
        }
        UpdateTray();
        StatusChanged?.Invoke();
    }

    private void RememberNames(IReadOnlyList<SensorInfo> list)
    {
        bool changed = false;
        foreach (var w in Settings.Watched)
        {
            var s = list.FirstOrDefault(x => x.Id == w.Id);
            if (s is not null && s.Name != w.Name) { w.Name = s.Name; changed = true; }
        }
        if (changed) Save();
    }

    private void OnEvents(IReadOnlyList<TriggerEvent> events)
    {
        var now = DateTimeOffset.UtcNow;
        foreach (var e in events)
        {
            if (e.Kind == SensorKinds.Sms)
            {
                if (e.Sms is { } m) OnSms(m);
                continue;
            }
            if (e.Kind == SensorKinds.Deck)
            {
                if (e.Deck is { } ask) OnDeck(ask);
                continue;
            }
            if (e.Kind == SensorKinds.Contact) TopicNudged?.Invoke(TopicNames.Openings); // (1.4.7) an open window asks again
            if (e.Kind == SensorKinds.Alert) TopicNudged?.Invoke(TopicNames.Alerts);     // a new standing alert: the Alerts window too
            if (e.Kind is SensorKinds.Smoke or SensorKinds.Gas or SensorKinds.Co) TopicNudged?.Invoke(TopicNames.Smoke); // (1.10.0)
            var local = DateTime.Now;   // (1.5.0) a source's times are this computer's local time
            var d = AlertFilter.Decide(Settings, e, now, local);
            if (d == AlertDecision.Alert && AlertPlanner.Plan(Settings, e, local) is { } plan)
                Alerts.Show(e, test: e.Kind == SensorKinds.Test, plan);
        }
    }

    // ---- SMS (1.4.0) -----------------------------------------------------------------------

    /// <summary>What this key may do with SMS, as the last hello said (nothing from an older ZIGMon).</summary>
    public SmsPermissions Sms => _sms;
    public IReadOnlyList<SmsMessage> SmsMessages { get; private set; } = Array.Empty<SmsMessage>();
    public ContactBook Contacts { get; private set; } = ContactBook.Empty;
    /// <summary>Why the SMS list could not be read last time, or null.</summary>
    public string? SmsProblem { get; private set; }
    public DateTimeOffset? SmsReadAt { get; private set; }
    /// <summary>SMS that came in since they were last looked at.</summary>
    public int UnreadSms => _unread.Values.Sum();

    public bool IsUnread(string threadKey) => _unread.ContainsKey(threadKey);

    public void MarkRead(string threadKey)
    {
        if (!_unread.Remove(threadKey)) return;
        SmsChanged?.Invoke();
        StatusChanged?.Invoke();
    }

    // ---- deleting in Messages (1.4.1): hidden on this computer; ZIGMon keeps its SMS log ----------

    /// <summary>Whether this message was deleted in this app's Messages.</summary>
    public bool IsHidden(SmsMessage m) => SmsHiding.IsHidden(Settings.SmsHidden, m);

    /// <summary>Deletes a conversation here (up to its newest message; the next one brings it back).</summary>
    public void HideConversation(SmsConversation c)
    {
        if (!SmsHiding.HideThread(Settings.SmsHidden, c)) return;
        _unread.Remove(c.Key);
        Save();
        // its pop-up goes too, unless an answer is being written in it
        if (Alerts.SmsCard(c.Key) is { } card && !(card.IsReplying && card.ReplyText.Trim().Length > 0)) card.Dismiss();
        SmsChanged?.Invoke();
        StatusChanged?.Invoke();
    }

    public void HideMessage(SmsMessage m)
    {
        if (!SmsHiding.HideMessage(Settings.SmsHidden, m)) return;
        Save();
        SmsChanged?.Invoke();
    }

    public void RestoreConversation(SmsConversation c)
    {
        if (!SmsHiding.RestoreThread(Settings.SmsHidden, c)) return;
        Save();
        SmsChanged?.Invoke();
    }

    public void RestoreMessage(SmsMessage m)
    {
        if (!SmsHiding.RestoreMessage(Settings.SmsHidden, m)) return;
        Save();
        SmsChanged?.Invoke();
    }

    private void SetSmsPermissions(SmsPermissions p, bool fresh)
    {
        bool changed = p != _sms;
        _sms = p;
        if (!p.Read) SmsMessages = Array.Empty<SmsMessage>();
        if (!p.Contacts) Contacts = ContactBook.Empty;
        if (changed)
        {
            SmsChanged?.Invoke();
            StatusChanged?.Invoke();
        }
        if (fresh || changed)
        {
            _ = RefreshSmsAsync();
            _ = RefreshContactsAsync();
        }
    }

    /// <summary>Reads the latest SMS again (when the key may read them). Never logs what they say.</summary>
    public async Task RefreshSmsAsync()
    {
        var client = _client;
        if (client is null || !_sms.Read) return;
        try
        {
            var list = await client.GetSmsAsync(100, CancellationToken.None);
            if (!ReferenceEquals(client, _client)) return;
            // what was just sent and is not in ZIGMon's log yet stays shown for a while
            var now = DateTimeOffset.UtcNow;
            var pending = SmsMessages.Where(m => m.Id.StartsWith("local-", StringComparison.Ordinal) && now - m.At < TimeSpan.FromMinutes(2)
                && !list.Any(x => !x.Incoming && x.Text == m.Text && SmsNumbers.Key(x.Number) == SmsNumbers.Key(m.Number))).ToList();
            SmsMessages = pending.Concat(list).OrderByDescending(m => m.At).ToList();
            SmsProblem = null;
            SmsReadAt = DateTimeOffset.UtcNow;
        }
        catch (ZigmonException ex)
        {
            SmsProblem = "Messages could not be read: " + ex.Message;
            Log("sms list: " + ex.Kind);
        }
        catch (Exception ex)
        {
            SmsProblem = "Messages could not be read just now.";
            Log("sms list: " + ex.GetType().Name);
        }
        SmsChanged?.Invoke();
    }

    public async Task RefreshContactsAsync()
    {
        var client = _client;
        if (client is null || !_sms.Contacts) return;
        try
        {
            var book = await client.GetContactsAsync(CancellationToken.None);
            if (!ReferenceEquals(client, _client)) return;
            Contacts = book;
            ContactsProblem = null;
            ContactsReadAt = DateTimeOffset.UtcNow;
        }
        catch (Exception ex)
        {
            ContactsProblem = "The contacts could not be read" + (ex is ZigmonException z ? ": " + z.Message : " just now.");
            Log("contacts: " + (ex is ZigmonException zz ? zz.Kind.ToString() : ex.GetType().Name));
        }
        SmsChanged?.Invoke();
    }

    // ---- (1.4.2) the contacts changed from here: ZIGMon 5.60, sms.contacts_edit ----------------------

    /// <summary>Why the contacts could not be read last time, or null.</summary>
    public string? ContactsProblem { get; private set; }
    public DateTimeOffset? ContactsReadAt { get; private set; }

    /// <summary>A new contact, or a change to one. ZIGMon's answer carries the whole book: it is taken at once.</summary>
    public Task<ContactEditResult> SaveContactAsync(WireContact c) => ContactsChangeAsync("contact save", (cl, ct) => cl.SaveContactAsync(c, ct));

    public Task<ContactEditResult> DeleteContactAsync(string id) => ContactsChangeAsync("contact delete", (cl, ct) => cl.DeleteContactAsync(id, ct));

    /// <summary>An import: dry for the preview (nothing changes), else done.</summary>
    public Task<ContactEditResult> ImportContactsAsync(string format, string text, string mode, bool dry) =>
        ContactsChangeAsync(dry ? "contacts preview" : "contacts import", (cl, ct) => cl.ImportContactsAsync(format, text, mode, dry, ct));

    /// <summary>The contacts as a file (vCard or CSV), or null with why.</summary>
    public async Task<(byte[]? Bytes, string? Problem)> ExportContactsAsync(string format)
    {
        var client = _client;
        if (client is null || Status.State != ConnectionState.Connected) return (null, "Not connected to ZIGMon just now.");
        try
        {
            return (await client.ExportContactsAsync(format, CancellationToken.None), null);
        }
        catch (ZigmonException ex)
        {
            Log("contacts export: " + ex.Kind);
            if (ex.Status == 403) LookAtPermissions(TimeSpan.Zero);
            return (null, ex.Message);
        }
        catch (Exception ex)
        {
            Log("contacts export: " + ex.GetType().Name);
            return (null, "The contacts could not be exported just now.");
        }
    }

    private async Task<ContactEditResult> ContactsChangeAsync(string what, Func<ZigmonClient, CancellationToken, Task<ContactEditResult>> call)
    {
        var client = _client;
        if (client is null || Status.State != ConnectionState.Connected)
            return new ContactEditResult(false, "Not connected to ZIGMon just now - nothing was changed.", Status: 0);
        if (!_sms.ContactsEdit)
            return new ContactEditResult(false, _sms.ContactsLockedReason(edit: true) ?? "Not allowed.", Status: 403);
        ContactEditResult r;
        try
        {
            r = await call(client, CancellationToken.None);
        }
        catch (ZigmonException ex)
        {
            Log(what + ": " + ex.Kind); // never a name or a number
            r = new ContactEditResult(false, ex.Message, Status: ex.Status ?? 0);
        }
        catch (Exception ex)
        {
            Log(what + ": " + ex.GetType().Name);
            r = new ContactEditResult(false, "ZIGMon could not be asked just now.", Status: 0);
        }
        if (!ReferenceEquals(client, _client)) return r;
        if (r.Ok && r.Book is { } book)
        {
            Contacts = book;
            ContactsProblem = null;
            ContactsReadAt = DateTimeOffset.UtcNow;
            SmsChanged?.Invoke();
        }
        else if (!r.Ok) Log(what + ": refused " + r.Status);
        // taken away in ZIGMon meanwhile: what this key may do is asked again, and the windows follow
        if (r.NotAllowed) LookAtPermissions(TimeSpan.Zero);
        return r;
    }

    /// <summary>(1.4.2) The Contacts window: every contact, and (with contacts_edit) the editor, import and export.</summary>
    public void ShowContacts(string? contactId = null)
    {
        if (_contactsWindow is null)
        {
            var w = new ContactsWindow(this);
            w.Closed += (_, _) => { if (ReferenceEquals(_contactsWindow, w)) _contactsWindow = null; };
            _contactsWindow = w;
            w.Show();
            _ = RefreshContactsAsync();
        }
        if (contactId is not null) _contactsWindow.Open(contactId);
        BringForward(_contactsWindow);
    }

    /// <summary>
    /// Sends through ZIGMon. ZIGMon's refusals (its limits, the gateway) come back as a result
    /// that is not Ok with ZIGMon's words, for the window to show. Logged: only that it was tried.
    /// </summary>
    public async Task<SmsSendResult> SendSmsAsync(IReadOnlyList<string> to, string text, string? replyTo)
    {
        var client = _client;
        if (client is null || Status.State != ConnectionState.Connected)
            return new SmsSendResult(false, 0, 0, "Not connected to ZIGMon just now – it was not sent.");
        if (!_sms.CanSend)
            return new SmsSendResult(false, 0, 0, _sms.Send ? "ZIGMon's SMS gateway is not set up." : "This computer may not send SMS.");
        SmsSendResult r;
        try
        {
            r = await client.SendSmsAsync(to, text, replyTo, CancellationToken.None);
        }
        catch (ZigmonException ex)
        {
            Log("sms send: " + ex.Kind);
            return new SmsSendResult(false, 0, 0, ex.Message);
        }
        catch (Exception ex)
        {
            Log("sms send: " + ex.GetType().Name);
            return new SmsSendResult(false, 0, 0, "Something went wrong; it may not have been sent.");
        }
        Log("sms send: " + (r.Ok ? "accepted" : "refused"));
        if (r.Ok)
        {
            // shown at once as "Sending…"; ZIGMon's own log replaces it on the next read
            string clean = SafeText.CleanMultiline(text, ProtocolParser.SmsTextMax);
            var local = new List<SmsMessage>();
            foreach (var w in to)
            {
                string number = SmsNumbers.Clean(w);
                Contact? c = null;
                if (w.StartsWith("contact:", StringComparison.Ordinal) && Contacts.Find(w["contact:".Length..]) is { } found)
                {
                    c = found;
                    number = found.Numbers[0].Number;
                }
                else if (number.Length > 0) c = Contacts.ByNumber(number);
                if (number.Length == 0) continue; // a group: ZIGMon's log has it soon enough
                local.Add(new SmsMessage("local-" + Guid.NewGuid().ToString("N"), false, number,
                    c is null ? null : new SmsContactRef(c.Id, c.Name), clean, DateTimeOffset.UtcNow, null));
            }
            SmsMessages = local.Concat(SmsMessages).ToList();
            SmsChanged?.Invoke();
            _ = RefreshSoon();
        }
        return r;
    }

    private async Task RefreshSoon()
    {
        await Task.Delay(TimeSpan.FromSeconds(2));
        await RefreshSmsAsync();
    }

    private void OnSms(SmsMessage m)
    {
        if (m.Id.Length > 0 && SmsMessages.Any(x => x.Id == m.Id)) return;
        SmsMessages = new[] { m }.Concat(SmsMessages).Take(500).ToList();
        bool looking = _messagesWindow is { IsActive: true } w && w.CurrentKey == m.ThreadKey;
        if (m.Incoming && !looking)
        {
            _unread[m.ThreadKey] = _unread.GetValueOrDefault(m.ThreadKey) + 1;
        }
        SmsChanged?.Invoke();
        StatusChanged?.Invoke();
        if (m.Incoming && Settings.ShowsSmsPopup(DateTimeOffset.UtcNow)) Alerts.ShowSms(m, asked: false);
    }

    /// <summary>A Stream Deck key asked (it was pressed on purpose: shown even while alerts are paused).</summary>
    private async void OnDeck(DeckAsk ask)
    {
        if (!Settings.DeckPopups)
        {
            Log("stream deck ask ignored (switched off)");
            return;
        }
        if (ask.What == DeckAsk.Compose)
        {
            // pressed again while Messages is up: the key closes it, nothing is sent
            if (DeckAsk.OnComposePress(_messagesWindow is { IsVisible: true }) == ComposePress.Close)
            {
                _messagesWindow!.Close();
                return;
            }
            if (!_sms.CanSend)
            {
                ShowMessages();
                return;
            }
            var to = ask.To.Select(r => Recipient.ForNumber(r.Number, r.Name.Length > 0 ? r.Name : Contacts.ByNumber(r.Number)?.Name)).ToList();
            ShowCompose(to);
            return;
        }
        // "last": the latest SMS that came in, even when it was seen already
        if (!SmsMessages.Any(m => m.Incoming && !IsHidden(m))) await RefreshSmsAsync();
        // (1.4.1) not one deleted in Messages
        var latest = SmsMessages.Where(m => m.Incoming && !IsHidden(m)).OrderByDescending(m => m.At).FirstOrDefault();
        if (latest is null)
        {
            ShowMessages();
            return;
        }
        // pressed again while its card is up: the key closes it (an answer being typed only comes forward)
        var card = Alerts.SmsCard(latest.ThreadKey);
        switch (DeckAsk.OnLastPress(card is not null, card is { IsReplying: true } c && c.ReplyText.Trim().Length > 0))
        {
            case LastPress.Close:
                card!.Dismiss();
                return;
            case LastPress.Focus:
                card!.Attention(true, true);
                return;
        }
        MarkRead(latest.ThreadKey);
        Alerts.ShowSms(latest, asked: true);
    }

    /// <summary>Messages, on a conversation (by its key) or on a new message; brought to the front.</summary>
    public void ShowMessages(string? threadKey = null, string? draft = null)
    {
        var w = MessagesWin();
        if (threadKey is not null) w.OpenThread(threadKey, draft);
        BringForward(w);
        if (threadKey is not null) w.FocusText();
    }

    /// <summary>A new message to these people, the cursor in the text: the Stream Deck's "compose", or "Write an SMS…".</summary>
    public void ShowCompose(IReadOnlyList<Recipient> to)
    {
        var w = MessagesWin();
        w.ShowNew(to);
        BringForward(w);
        if (to.Count > 0) w.FocusText();
    }

    private MessagesWindow MessagesWin()
    {
        if (_messagesWindow is null)
        {
            var w = new MessagesWindow(this);
            w.Closed += (_, _) => { if (ReferenceEquals(_messagesWindow, w)) _messagesWindow = null; };
            _messagesWindow = w;
            w.Show();
            _ = RefreshSmsAsync();
            _ = RefreshContactsAsync();
        }
        return _messagesWindow;
    }

    /// <summary>To the front with the keyboard, past Windows' foreground lock (a Stream Deck press is not our input).</summary>
    private static void BringForward(System.Windows.Window w)
    {
        if (w.WindowState == System.Windows.WindowState.Minimized) w.WindowState = System.Windows.WindowState.Normal;
        if (!w.IsVisible) w.Show();
        w.Activate();
        if (!Native.ForceForeground(w))
        {
            w.Topmost = true;  // at least on top, and the taskbar button flashes
            w.Topmost = false;
            Native.Flash(w);
        }
        w.Focus();
    }

    // ---- settings ------------------------------------------------------------------------

    public void Save()
    {
        try
        {
            _store.Save(Settings);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Log("settings not saved: " + ex.GetType().Name);
        }
    }

    public bool IsWatched(string id) => Settings.FindWatched(id) is not null;

    public void SetWatched(SensorInfo s, bool watched)
    {
        var w = Settings.FindWatched(s.Id);
        if (watched && w is null) Settings.Watched.Add(new WatchedSensor { Id = s.Id, Name = s.Name });
        else if (!watched && w is not null) Settings.Watched.Remove(w);
        Save();
        UpdateTray();
        StatusChanged?.Invoke();
    }

    public void SetAlsoWhenClears(string id, bool on)
    {
        var w = Settings.FindWatched(id);
        if (w is null || w.AlsoWhenClears == on) return;
        w.AlsoWhenClears = on;
        Save();
    }

    /// <summary>A sensor's own sound (null = the default one).</summary>
    public void SetSound(string id, string? soundId, string? file)
    {
        var w = Settings.FindWatched(id);
        if (w is null) return;
        w.SoundId = soundId;
        w.SoundFile = soundId == AlarmSounds.FileId ? NotifierSettings.CleanSoundFile(file) : null;
        if (w.SoundId == AlarmSounds.FileId && w.SoundFile is null) w.SoundId = null;
        Save();
    }

    /// <summary>Asks for a .wav file; null when cancelled or not usable (the user is told why).</summary>
    public string? PickSoundFile()
    {
        var dlg = new Microsoft.Win32.OpenFileDialog
        {
            Title = "Choose a sound (WAV)",
            Filter = "WAV sound (*.wav)|*.wav",
            CheckFileExists = true,
            Multiselect = false,
        };
        if (dlg.ShowDialog() != true) return null;
        string path = dlg.FileName;
        string? clean = NotifierSettings.CleanSoundFile(path);
        string why = clean is null ? "Choose a .wav file." : "";
        if (clean is not null)
        {
            try
            {
                var info = new FileInfo(clean);
                if (info.Length > WavAudio.MaxFileBytes) why = "The file is larger than 20 MB.";
                else if (WavAudio.FromFile(File.ReadAllBytes(clean), 50, out string reason) is null) why = reason;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                why = "The file cannot be read.";
            }
        }
        if (why.Length > 0)
        {
            System.Windows.MessageBox.Show(why, "ZIGMon Notifier", System.Windows.MessageBoxButton.OK, System.Windows.MessageBoxImage.Warning);
            return null;
        }
        return clean;
    }

    public void ForgetWatched(string id)
    {
        var w = Settings.FindWatched(id);
        if (w is null) return;
        Settings.Watched.Remove(w);
        Save();
        UpdateTray();
        StatusChanged?.Invoke();
    }

    public void Mute(string id, TimeSpan howLong)
    {
        Settings.Mutes[id] = DateTimeOffset.UtcNow + howLong;
        Save();
    }

    public void Pause(TimeSpan? howLong)
    {
        if (howLong is null)
        {
            Settings.PausedUntilResumed = true;
            Settings.PausedUntil = null;
        }
        else
        {
            Settings.PausedUntilResumed = false;
            Settings.PausedUntil = DateTimeOffset.UtcNow + howLong.Value;
        }
        Save();
        UpdateTray();
        StatusChanged?.Invoke();
    }

    public void Resume()
    {
        Settings.PausedUntilResumed = false;
        Settings.PausedUntil = null;
        Save();
        UpdateTray();
        StatusChanged?.Invoke();
    }

    public bool IsPaused => Settings.IsPaused(DateTimeOffset.UtcNow);

    // ---- (1.4.3) the switches: (1.4.4) only in Settings now, which follows StatusChanged ------------------

    /// <summary>Alerts play a sound; switched on (with <paramref name="preview"/>), the default sound is heard once.</summary>
    public void SetSoundOn(bool on, bool preview = true)
    {
        Settings.Sound = on;
        Save();
        if (on && preview)
        {
            var (id, file) = Settings.SoundFor(null);
            Sounds.Play(id, file, Settings.Volume, AlertChoices.Once);
        }
        else Sounds.Stop();
        StatusChanged?.Invoke();
    }

    public void SetBringToFront(bool on)
    {
        if (Settings.BringToFront == on) return;
        Settings.BringToFront = on;
        Save();
        StatusChanged?.Invoke();
    }

    /// <summary>Start with Windows; returns what the registry says now.</summary>
    public bool SetAutostart(bool on)
    {
        Autostart.Set(on);
        StatusChanged?.Invoke();
        return Autostart.IsEnabled;
    }

    public void SetTrayAction(TrayGesture g, TrayAction a)
    {
        if (Settings.TrayClicks.Get(g) == a) return;
        Settings.TrayClicks.Set(g, a);
        Save();
        StatusChanged?.Invoke();
    }

    /// <summary>Every window forgets where it was and opens where it first did. Returns how many were kept.</summary>
    public int ResetWindowPlaces()
    {
        int n = WindowPlacement.Forget(Settings.Windows);
        Save();
        WindowPlacesReset?.Invoke();
        return n;
    }

    /// <summary>
    /// (1.4.3) A tray action - from a click on the icon (as Settings says) or a row of the tray menu - with
    /// the menu rows' checks: an SMS or contacts one that ZIGMon does not allow shows the notice saying what
    /// to switch on in ZIGMon; one that needs the connection opens Connection while there is none.
    /// </summary>
    public void RunTrayAction(TrayAction a)
    {
        var gate = TrayActionGate.Decide(a, Settings.HasConnection, Status.State == ConnectionState.Connected, Address is not null, _sms, _remote);
        if (gate.Kind == TrayGateKind.Connect)
        {
            ShowConnection();
            return;
        }
        if (gate.Kind == TrayGateKind.Locked)
        {
            NoticeWindow.ShowSmsLocked(gate.Title, gate.Why);
            return;
        }
        switch (a)
        {
            case TrayAction.Menu: ShowMenu(); break;
            case TrayAction.Messages: ShowMessages(); break;
            case TrayAction.Compose: ShowCompose(Array.Empty<Recipient>()); break;
            case TrayAction.Contacts: ShowContacts(); break;
            case TrayAction.Remote: ShowRemote(); break;
            case TrayAction.Sensors: ShowSensors(); break;
            case TrayAction.OpenZigmon: OpenDashboard(); break;
            case TrayAction.AlertSettings: ShowAlertSettings(); break;
            case TrayAction.PauseResume:
                if (IsPaused)
                {
                    Resume();
                    NoticeWindow.ShowInfo("Alerts", "Alerts resumed", "Watched sensors alert again.");
                }
                else
                {
                    Pause(null);
                    NoticeWindow.ShowInfo("Alerts", "Alerts paused", "Until you resume them: the same click again, or the tray menu.");
                }
                break;
            case TrayAction.TestAlert: TestAlert(); break;
            case TrayAction.Connection: ShowConnection(); break;
        }
    }

    public string PauseText => TimeText.Until(Settings.PausedUntil, Settings.PausedUntilResumed);

    /// <summary>Called by the Connection window once a test went well.</summary>
    public void ApplyConnection(ServerAddress address, NotifierKey? newKey, CertificatePin? pin, string house)
    {
        Settings.ServerUrl = address.Base;
        if (newKey is not null) KeyVault.Store(Settings, newKey, _protector);
        Settings.SetPin(pin);
        Settings.House = SafeText.Clean(house, ProtocolParser.NameMax);
        Save();
        Start();
    }

    public void RemoveConnection()
    {
        Stop();
        Settings.ServerUrl = null;
        KeyVault.Forget(Settings);
        Settings.SetPin(null);
        Settings.House = null;
        Save();
        Start();
    }

    public NotifierKey? SavedKey() => KeyVault.TryLoad(Settings, _protector);

    private void Housekeeping()
    {
        LookAtPermissions(TimeSpan.FromMinutes(2));
        bool wasPaused = Settings.PausedUntil is not null;
        int mutes = Settings.Mutes.Count;
        Settings.Sanitize(DateTimeOffset.UtcNow);
        if (wasPaused && Settings.PausedUntil is null || mutes != Settings.Mutes.Count)
        {
            Save();
            UpdateTray();
            StatusChanged?.Invoke();
        }
    }

    // ---- updates -------------------------------------------------------------------------

    public bool AutoUpdate => Settings.AutoUpdate;

    /// <summary>Whether "Check for updates now" can do anything (it needs the connection's client).</summary>
    public bool CanCheckForUpdates => _client is not null && !_updates.Status.IsBusy;

    public void SetAutoUpdate(bool on)
    {
        if (Settings.AutoUpdate == on) return;
        Settings.AutoUpdate = on;
        Save();
        // switched on with an update already waiting: take it now
        if (on && _updates.Status.State == UpdateState.Available) _ = RunUpdateAsync(install: true);
        StatusChanged?.Invoke();
    }

    /// <summary>From the menu: asks the server even when its hello said nothing about the app (an older ZIGMon answers "no updates").</summary>
    public void CheckForUpdatesNow() => _ = RunUpdateAsync(install: Settings.AutoUpdate);

    /// <summary>From the menu, with automatic updates off: install the update it showed.</summary>
    public void InstallUpdateNow() => _ = RunUpdateAsync(install: true);

    /// <summary>After a hello: only when the server says it has a newer app (older servers say nothing and are not asked).</summary>
    private void OnHello(HelloInfo hello)
    {
        if (!_updates.HelloOffersNewer(hello)) return;
        if (DateTimeOffset.UtcNow - _lastAutoCheck < TimeSpan.FromMinutes(30)) return; // a flapping connection is not a reason to ask again
        _ = RunUpdateAsync(install: Settings.AutoUpdate);
    }

    /// <summary>Every 6 hours: a fresh hello says whether there is something newer; then as after any hello.</summary>
    private async void PeriodicUpdateLook()
    {
        var client = _client;
        if (client is null || Status.State != ConnectionState.Connected || _updates.Status.IsBusy) return;
        try
        {
            var hello = await client.HelloAsync(CancellationToken.None);
            if (!ReferenceEquals(client, _client)) return;
            _lastAutoCheck = DateTimeOffset.MinValue;
            OnHello(hello);
            SetSmsPermissions(hello.Sms, fresh: false);
            SetRemotePermissions(hello.Remote, fresh: false);
        SetAudioPermissions(hello.Audio);
            SetAudioPermissions(hello.Audio);
            SetHardwarePermissions(hello.Hardware);
            SetTopicPermissions(hello.Topics, hello.Controls);
            SetOverview(hello.Overview);
        }
        catch (Exception ex)
        {
            Log("update look: " + ex.GetType().Name); // the long poll reports connection trouble on its own
        }
    }

    private async System.Threading.Tasks.Task RunUpdateAsync(bool install)
    {
        var client = _client;
        if (client is null || _updates.Status.IsBusy) return;
        _lastAutoCheck = DateTimeOffset.UtcNow;
        UpdateStatus result;
        try
        {
            result = await _updates.CheckAsync(client, install, CancellationToken.None);
        }
        catch (Exception ex)
        {
            Log("update: " + ex.GetType().Name);
            return;
        }
        StatusChanged?.Invoke();
        // the new version is running and waits for this one to let go of the single-instance lock
        if (result.State == UpdateState.Restarting) RequestExit();
    }

    // ---- (1.4.4) the TV remote: ZIGMon 5.62, tv.control and tv.text ---------------------------------

    public RemotePermissions Remote => _remote;
    /// <summary>The TVs and remotes this key may use, as ZIGMon last listed them.</summary>
    public RemoteList Remotes { get; private set; } = RemoteList.Empty;
    /// <summary>Why the list could not be read last time, or null.</summary>
    public string? RemoteProblem { get; private set; }
    public DateTimeOffset? RemotesReadAt { get; private set; }
    /// <summary>Why the global shortcut does not work (another app has it), or null.</summary>
    public string? HotkeyProblem => _hotkey?.Problem;

    private void SetRemotePermissions(RemotePermissions p, bool fresh)
    {
        bool changed = p != _remote;
        _remote = p;
        if (!p.Control) Remotes = RemoteList.Empty;
        if (changed) UpdateDeckLink(); // the TV remote alone needs the Stream Deck link too
        if (changed)
        {
            RemoteChanged?.Invoke();
            StatusChanged?.Invoke();
        }
        if ((fresh || changed) && _remoteWindow is not null) _ = RefreshRemotesAsync();
    }

    /// <summary>Reads the TVs and remotes again (when the key may use them).</summary>
    public async Task RefreshRemotesAsync()
    {
        var client = _client;
        if (client is null || !_remote.Control) return;
        try
        {
            var list = await client.GetRemotesAsync(CancellationToken.None);
            if (!ReferenceEquals(client, _client)) return;
            Remotes = list;
            RemoteProblem = null;
            RemotesReadAt = DateTimeOffset.UtcNow;
        }
        catch (ZigmonException ex)
        {
            RemoteProblem = "The TVs could not be read: " + ex.Message;
            Log("tv list: " + ex.Kind);
            if (ex.Status == 403) LookAtPermissions(TimeSpan.Zero);
        }
        catch (Exception ex)
        {
            RemoteProblem = "The TVs could not be read just now.";
            Log("tv list: " + ex.GetType().Name);
        }
        RemoteChanged?.Invoke();
    }

    /// <summary>
    /// One press or one text through ZIGMon. Its refusals come back as a result that is not Ok, in its words.
    /// Logged: only what kind of command it was - never what is typed (it may be a password).
    /// </summary>
    public async Task<RemoteResult> SendRemoteAsync(string deviceId, RemoteCommand command)
    {
        var client = _client;
        if (client is null || Status.State != ConnectionState.Connected)
            return new RemoteResult(false, "Not connected to ZIGMon just now - nothing was sent.", 0);
        string? why = command.IsText ? _remote.TextLockedReason() : _remote.LockedReason();
        if (why is not null) return new RemoteResult(false, why, 403);
        RemoteResult r;
        try
        {
            r = await client.SendRemoteAsync(deviceId, command, CancellationToken.None);
        }
        catch (ZigmonException ex)
        {
            Log("tv " + (command.IsText ? "text" : command.Action) + ": " + ex.Kind);
            r = new RemoteResult(false, ex.Message, ex.Status ?? 0);
        }
        catch (Exception ex)
        {
            Log("tv " + (command.IsText ? "text" : command.Action) + ": " + ex.GetType().Name);
            r = new RemoteResult(false, "ZIGMon could not be asked just now.", 0);
        }
        if (!r.Ok) Log("tv " + (command.IsText ? "text" : command.Action) + ": refused " + r.Status);
        if (r.NotAllowed) LookAtPermissions(TimeSpan.Zero);
        return r;
    }

    /// <summary>(1.4.4) The TV remote: a window of its own; locked, the notice says what to switch on in ZIGMon.</summary>
    public void ShowRemote()
    {
        if (_remoteWindow is null)
        {
            var w = new RemoteWindow(this);
            w.Closed += (_, _) => { if (ReferenceEquals(_remoteWindow, w)) _remoteWindow = null; };
            _remoteWindow = w;
            w.Show();
            _ = RefreshRemotesAsync();
        }
        BringForward(_remoteWindow);
    }

    /// <summary>The global shortcut pressed: as a tray click set to the remote.</summary>
    private void OnHotkey() => _ui.BeginInvoke(() => RunTrayAction(TrayAction.Remote));

    private void ApplyHotkey()
    {
        try
        {
            if (Settings.Remote.Hotkey) _hotkey ??= new GlobalHotkey(OnHotkey);
            _hotkey?.Apply(Settings.Remote);
        }
        catch (Exception ex)
        {
            Log("hotkey: " + ex.GetType().Name);
        }
    }

    /// <summary>(1.4.4) Settings → TV remote: the shortcut, the wheel, typing. Saved at once.</summary>
    public void SetRemoteOption(Action<RemoteSettings> change)
    {
        change(Settings.Remote);
        Settings.Remote = RemoteSettings.Sanitize(Settings.Remote);
        Save();
        ApplyHotkey();
        RemoteChanged?.Invoke();
        StatusChanged?.Invoke();
    }

    /// <summary>What the Remote window is like (the TV chosen, typing as you go, Enter, on top): kept by the window.</summary>
    public void RememberRemote(Action<RemoteSettings> change)
    {
        change(Settings.Remote);
        Settings.Remote = RemoteSettings.Sanitize(Settings.Remote);
        Save();
    }

    // ---- the tray ------------------------------------------------------------------------

    public StatusDot Dot
    {
        get
        {
            switch (Status.State)
            {
                case ConnectionState.Retrying:
                case ConnectionState.NeedsAttention:
                    return StatusDot.Red;
                case ConnectionState.Connected:
                    return IsPaused ? StatusDot.Amber : StatusDot.Green;
                default:
                    return IsPaused ? StatusDot.Amber : StatusDot.Grey;
            }
        }
    }

    public string ShortStatus
    {
        get
        {
            if (Status.State == ConnectionState.Connected)
            {
                if (IsPaused) return "Alerts paused " + PauseText;
                int n = Settings.Watched.Count;
                return n == 0 ? "Connected · no sensors watched yet" : "Connected · watching " + n;
            }
            return Status.State switch
            {
                ConnectionState.NotConfigured => "Not set up yet",
                ConnectionState.Connecting => "Connecting…",
                ConnectionState.Retrying => Status.Error == ZigmonErrorKind.RateLimited
                    ? "Too many tries – waiting"
                    : "Cannot reach ZIGMon – trying again",
                ConnectionState.NeedsAttention => Status.Error switch
                {
                    ZigmonErrorKind.Unauthorized => "Key not accepted",
                    ZigmonErrorKind.Certificate => "Certificate not trusted – trying again",
                    _ => "Needs your attention",
                },
                _ => "Stopped",
            };
        }
    }

    private void UpdateTray()
    {
        string house = string.IsNullOrEmpty(Settings.House) ? "" : " – " + Settings.House;
        _tray.SetState(Dot, "ZIGMon Notifier" + house + "\n" + ShortStatus);
    }

    // ---- windows -------------------------------------------------------------------------

    public void ShowMenu()
    {
        if (_menu is not null) { _menu.Close(); return; }
        var menu = new TrayMenu(this);
        menu.Closed += (_, _) => { if (ReferenceEquals(_menu, menu)) _menu = null; };
        _menu = menu;
        menu.ShowAtCursor();
        LookAtPermissions(TimeSpan.FromSeconds(5)); // what ZIGMon allows now: the menu redraws when it changes
    }

    private DateTimeOffset _lastPermLook = DateTimeOffset.MinValue;

    /// <summary>(1.4.1) What ZIGMon allows this key now (its SMS permissions), asked again with a fresh
    /// hello when the tray menu opens and every 2 minutes. Before, they were read only on connecting
    /// and every 6 hours, so switching SMS on in ZIGMon showed nothing until the app restarted.</summary>
    internal async void LookAtPermissions(TimeSpan notSooner)
    {
        var client = _client;
        if (client is null || Status.State != ConnectionState.Connected) return;
        var now = DateTimeOffset.UtcNow;
        if (now - _lastPermLook < notSooner) return;
        _lastPermLook = now;
        try
        {
            var hello = await client.HelloAsync(CancellationToken.None);
            if (!ReferenceEquals(client, _client)) return;
            ApplyPermissions(hello);
        }
        catch (Exception ex)
        {
            Log("permissions look: " + ex.GetType().Name); // the long poll reports connection trouble on its own
        }
    }

    /// <summary>What a hello says the key may do, applied everywhere: the tray menu, the windows, the remote.</summary>
    private void ApplyPermissions(HelloInfo hello)
    {
        _lastPermLook = DateTimeOffset.UtcNow;
        SetSmsPermissions(hello.Sms, fresh: false);
        SetRemotePermissions(hello.Remote, fresh: false);
        SetTopicPermissions(hello.Topics, hello.Controls);
        SetOverview(hello.Overview); // (1.4.7) the menu shows what it held at once and redraws now
    }

    /// <summary>
    /// (1.7.0) A rotation, when ZIGMon says this key is due: a new key made here (or the one made before and not yet in
    /// use - a crash half-way loses nothing), saved encrypted, given to ZIGMon beside the old one, and - once ZIGMon has
    /// taken it - saved as the key and used. Until then the old key goes on working; refused (400, 409), the new one is
    /// dropped and another is made next time. The key never leaves the request header and DPAPI.
    /// </summary>
    private async Task<bool> RotateKeyAsync(ZigmonClient client, CancellationToken ct)
    {
        NotifierKey? next = null;
        await _ui.InvokeAsync(() =>
        {
            next = KeyVault.TryLoadNext(Settings, _protector);
            if (next is null || next.SameAs(client.Key))
            {
                next = NotifierKey.Generate();
                KeyVault.StoreNext(Settings, next, _protector);
                Save();
            }
        });
        if (next is null) return false;
        try
        {
            if (!await client.RotateAsync(next!, ct).ConfigureAwait(false)) return false;
        }
        catch (ZigmonException ex) when (ex.Status is 400 or 409)
        {
            await _ui.InvokeAsync(() => { KeyVault.ForgetNext(Settings); Save(); });
            Log("ZIGMon did not take the new key (" + ex.Status + "); the key in use goes on working");
            return false;
        }
        bool saved = false;
        await _ui.InvokeAsync(() =>
        {
            if (!ReferenceEquals(client, _client)) return;
            KeyVault.Store(Settings, next!, _protector);
            Save();
            saved = true;
        });
        if (!saved) return false;
        client.UseKey(next!);
        Log("the key was changed: …" + next!.Hint);
        return true;
    }

    /// <summary>What a double-click (or a second start of the app) opens.</summary>
    public void ShowMain()
    {
        if (!Settings.HasConnection) ShowConnection();
        else ShowSensors();
    }

    public void ShowSensors()
    {
        if (_sensorsWindow is null)
        {
            _sensorsWindow = new SensorsWindow(this);
            _sensorsWindow.Closed += (_, _) => _sensorsWindow = null;
            _sensorsWindow.Show();
        }
        Bring(_sensorsWindow);
    }

    /// <summary>
    /// (1.4.3) The one place for the app's settings - (1.4.4) the only one: the tray icon's clicks, alerts
    /// (sound, pop-up window, SMS pop-ups), start and updates, the connection, the windows. With a
    /// <paramref name="section"/> (one of <see cref="SettingsSections"/>) it opens scrolled there.
    /// </summary>
    public void ShowSettings(string? section = null)
    {
        if (_settingsWindow is null)
        {
            var w = new SettingsWindow(this);
            w.Closed += (_, _) => { if (ReferenceEquals(_settingsWindow, w)) _settingsWindow = null; };
            _settingsWindow = w;
            w.Show();
        }
        if (section is not null) _settingsWindow.ShowSection(section);
        Bring(_settingsWindow);
    }

    /// <summary>(1.4.4) The Alert settings window is the Alerts section of Settings: whatever opened it lands there.</summary>
    public void ShowAlertSettings() => ShowSettings(SettingsSections.For(TrayAction.AlertSettings));

    // (Pi) the Raspberry Pi SD card writer
    private SdCardWindow? _sdWindow;
    public void ShowSdCard()
    {
        if (!HardwareGate("sd", "Raspberry Pi SD card")) return;   // (1.12.1) its own switch on the key, as ZIGMon's road
        if (_sdWindow is null)
        {
            _sdWindow = new SdCardWindow(this);
            _sdWindow.Closed += (_, _) => _sdWindow = null;
            _sdWindow.Show();
        }
        Bring(_sdWindow);
    }
    internal async Task<(Core.SdCard.PiImageInfo? Info, string Why)> PiImageAsync(CancellationToken ct)
    {
        var c = _client;
        if (c is null) return (null, "not connected to ZIGMon");
        try { return await c.PiImageAsync(ct); }
        catch (ZigmonException e) { return (null, e.Message); }
        catch (HttpRequestException e) { return (null, e.Message); }
        catch (TaskCanceledException) { return (null, "ZIGMon did not answer"); }
    }

    public void ShowConnection()
    {
        if (_connectionWindow is null)
        {
            _connectionWindow = new ConnectionWindow(this);
            _connectionWindow.Closed += (_, _) => _connectionWindow = null;
            _connectionWindow.Show();
        }
        Bring(_connectionWindow);
    }

    private static void Bring(System.Windows.Window w)
    {
        if (w.WindowState == System.Windows.WindowState.Minimized) w.WindowState = System.Windows.WindowState.Normal;
        w.Activate();
        w.Topmost = true;  // the classic nudge past the foreground lock
        w.Topmost = false;
        w.Focus();
    }

    public void OpenDashboard() => Browser.OpenDashboard(Settings.ServerUrl);

    /// <summary>(1.4.7) One page of the dashboard (a fragment such as "#alerts/1a2b3c4d"), checked before it is opened.</summary>
    public bool OpenDashboard(string? fragment) => Browser.OpenDashboard(Settings.ServerUrl, fragment);
    // ---- (1.4.7) the overview in the tray, and a place on the dashboard --------------------------

    /// <summary>The house at a glance as the last hello said it (ZIGMon 5.63, "Overview in the tray"); null: no section.</summary>
    public TrayOverview? Overview { get; private set; }

    private void SetOverview(TrayOverview? o)
    {
        bool changed = o is not null || Overview is not null; // not granted: nothing redraws, as before
        Overview = o;
        if (changed) StatusChanged?.Invoke();
    }

    /// <summary>A place on the configured dashboard (#alerts/ab12, #devices...) - never another address (see <see cref="AlertLinks"/>).</summary>
    public void OpenOnDashboard(string? link)
    {
        if (!ServerAddress.TryParse(Settings.ServerUrl, out var a, out _)) return;
        if (AlertLinks.Resolve(a, link) is { } uri) Browser.Open(uri);
    }

    /// <summary>An alert card's Show: the address AlertLinks made from the configured dashboard.</summary>
    public void OpenShow(AlertCardView card)
    {
        if (!ServerAddress.TryParse(Settings.ServerUrl, out var a, out _)) return;
        // made again from the dashboard this app is set to now, never taken as it is
        if (card.ShowUri is { } u && AlertLinks.Resolve(a, u.Fragment) is { } uri) Browser.Open(uri);
        else Browser.OpenDashboard(Settings.ServerUrl);
    }

    public void TestAlert()
    {
        var first = Settings.Watched.FirstOrDefault();
        var s = first is null ? null : Sensors.FirstOrDefault(x => x.Id == first.Id);
        string name = s?.Name ?? (first?.Name is { Length: > 0 } fn ? fn : "Hallway motion sensor");
        var e = new TriggerEvent(0, DateTimeOffset.UtcNow, "test-alert", name,
            s?.Room ?? "Test", s?.Kind ?? SensorKinds.Motion, "test", true, "test alert");
        Alerts.Show(e, test: true, AlertPlanner.Plan(Settings, null, null, DateTime.Now) ?? Silent);
    }

    /// <summary>A plan with nothing but the card (the defaults' plan is null only when nothing would show).</summary>
    private AlertPlan Silent => new(true, null, null, AlertChoices.Once, Settings.Volume, Settings.AutoCloseSeconds, Settings.BringToFront);

    /// <summary>(1.5.0) "Try it" in Watched sensors: a test card of this sensor, or of this kind of ZIGMon's alerts, as
    /// its own settings make it now (the times aside: it is tried whatever the time). Nothing, when it is set to nothing.</summary>
    public bool TryAlert(string? sensorId, string? sourceId)
    {
        AlertStyle? st = sensorId is not null ? Settings.FindWatched(sensorId) : sourceId is not null ? Settings.FindSource(sourceId) : null;
        if (st?.Times is not null)
        {
            // tried as it would be inside its times
            var copy = new WatchedSensor();
            copy.CopyStyle(st);
            copy.Times = null;
            st = copy;
        }
        var plan = AlertPlanner.Plan(Settings, st, null, DateTime.Now);
        if (plan is null) return false;
        TriggerEvent e;
        if (sourceId is not null && AlertSources.Find(sourceId) is { } src)
        {
            bool mine = src.Id == AlertSources.WifiMine;
            string kind = mine ? "deauth_flood" : src.Kinds.Length > 0 ? src.Kinds[0] : "alert";
            e = new TriggerEvent(0, DateTimeOffset.UtcNow, "zigmon-alert", "ZIGMon", null, SensorKinds.Alert, kind, true, "test alert")
            {
                Alert = new AlertInfo("", "crit", kind, src.Name, "A test of how this kind of alert looks and sounds here.", "") { Mine = mine },
            };
        }
        else
        {
            var s = Sensors.FirstOrDefault(x => x.Id == sensorId);
            e = new TriggerEvent(0, DateTimeOffset.UtcNow, "test-alert", s?.Name ?? "Sensor", s?.Room ?? "Test",
                s?.Kind ?? SensorKinds.Motion, "test", true, "test alert");
        }
        Alerts.Show(e, test: true, plan);
        return true;
    }

    /// <summary>(1.5.0) A sensor's or a kind's style was changed in Watched sensors: kept.</summary>
    public void SaveAlertStyle() => Save();

    /// <summary>(1.5.0) A kind of ZIGMon's alerts on or off on this computer.</summary>
    public void SetSourceOn(string id, bool on)
    {
        if (AlertSources.Find(id) is not { } src) return;
        if (AlertSources.IsOn(Settings, src) == on && Settings.FindSource(id)?.Enabled is not null) return;
        Settings.Source(id).Enabled = on;   // (1.9.1) said so: kept, whatever the kind's default
        Save();
    }

    public void RequestExit() => ExitRequested?.Invoke();

    private readonly DispatcherTimer _netSettle;

    private void NetworkChanged() => _ui.BeginInvoke(() => { if (_disposed) return; _netSettle.Stop(); _netSettle.Start(); });
    private void OnNetworkChanged(object? sender, EventArgs e) => NetworkChanged();
    private void OnNetworkAvailability(object? sender, System.Net.NetworkInformation.NetworkAvailabilityEventArgs e) => NetworkChanged();
    private void OnPowerMode(object? sender, Microsoft.Win32.PowerModeChangedEventArgs e)
    {
        if (e.Mode == Microsoft.Win32.PowerModes.Resume) NetworkChanged();
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        System.Net.NetworkInformation.NetworkChange.NetworkAddressChanged -= OnNetworkChanged;
        System.Net.NetworkInformation.NetworkChange.NetworkAvailabilityChanged -= OnNetworkAvailability;
        Microsoft.Win32.SystemEvents.PowerModeChanged -= OnPowerMode;
        _netSettle.Stop();
        Stop();
        _tick.Stop();
        _updateTimer.Stop();
        Alerts.CloseAll();
        _menu?.Close();
        _connectionWindow?.Close();
        _sensorsWindow?.Close();
        _messagesWindow?.Close();
        _contactsWindow?.Close();
        _settingsWindow?.Close();
        _remoteWindow?.Close();
        CloseDeckWindows();
        _hotkey?.Dispose();
        _tray.Dispose();
    }
}

/// <summary>(1.4.3) The click dispatcher's wait, on the UI thread.</summary>
internal sealed class DispatcherDelayTimer : IDelayTimer
{
    private readonly DispatcherTimer _timer;
    private Action? _then;

    public DispatcherDelayTimer(Dispatcher ui)
    {
        _timer = new DispatcherTimer(DispatcherPriority.Input, ui);
        _timer.Tick += (_, _) =>
        {
            _timer.Stop();
            var then = _then;
            _then = null;
            then?.Invoke();
        };
    }

    public void Start(TimeSpan after, Action then)
    {
        _timer.Stop();
        _then = then;
        _timer.Interval = after;
        _timer.Start();
    }

    public void Cancel()
    {
        _timer.Stop();
        _then = null;
    }
}
