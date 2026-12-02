using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.4) The TV remote: the TVs and the gateways' Bluetooth remotes this computer may use (ZIGMon decides),
/// a round pad, the volume and the channel, play, numbers, apps, typing on the TV, and the PC's own keyboard
/// sent to the TV while this window has the focus and "Use this keyboard on the TV" is on. Every press goes to
/// ZIGMon (the app opens no port of its own); a held button repeats at <see cref="HoldRepeater"/>'s pace.
/// What is typed is never logged, kept or shown anywhere but the box.
/// </summary>
public partial class RemoteWindow : Window
{
    private readonly AppController _app;
    private readonly KeyCapture _capture = new();
    private readonly HoldRepeater _repeater;
    private readonly TypingBuffer _typed = new();
    private readonly WheelAccumulator _wheel = new();
    private readonly DispatcherTimer _refresh;
    private readonly DispatcherTimer _escTick;
    private readonly DispatcherTimer _typeFlush;
    private readonly DispatcherTimer _liveLater;
    private readonly DispatcherTimer _problemFade;
    private readonly List<Button> _keys = new();
    private RemoteDevice? _device;
    private bool _filling;
    private Button? _mousePressed;
    private long _mouseUpAt;
    private string _liveSent = "";
    private bool _liveBusy, _liveAgain;
    private bool _allApps;
    private bool _wheelBusy;
    private string _appsShown = "";

    /// <summary>(1.4.7) Opened from a Stream Deck key for one TV: that TV only, its own window and place; else null.</summary>
    public string? PinnedId { get; }

    internal RemoteWindow(AppController app, string? pinnedId = null)
    {
        InitializeComponent();
        Menus.ForWindow(this);    // (1.8.0) right-click anywhere: Close (a key's own menu stays)
        Ui.ApplyIcon(this);
        _app = app;
        PinnedId = pinnedId is not null && RemoteIds.IsValid(pinnedId) ? pinnedId : null;
        WindowPlacer.Attach(this, PinnedId is { } pid ? TopicNames.TvPlacementKey(pid) : WindowPlacement.Remote, app);
        if (PinnedId is not null)
        {
            DeviceBox.Visibility = Visibility.Collapsed;
            PinnedHead.Visibility = Visibility.Visible;
            PinnedIcon.Data = Ui.Geometry(TopicIcons.Tv);
            Height = Math.Min(Height, 900);
        }
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);
        _repeater = new HoldRepeater(Send, new DispatcherRepeatTimer(Dispatcher), () => DateTimeOffset.UtcNow);

        _refresh = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(8) };
        _refresh.Tick += (_, _) => { if (WindowState != WindowState.Minimized) _ = _app.RefreshRemotesAsync(); };
        _escTick = new DispatcherTimer(DispatcherPriority.Input, Dispatcher) { Interval = TimeSpan.FromMilliseconds(100) };
        _escTick.Tick += (_, _) => OnEscTick();
        _typeFlush = new DispatcherTimer(DispatcherPriority.Input, Dispatcher) { Interval = TimeSpan.FromMilliseconds(140) };
        _typeFlush.Tick += (_, _) => { _typeFlush.Stop(); _ = FlushTyped(final: false); };
        _liveLater = new DispatcherTimer(DispatcherPriority.Input, Dispatcher) { Interval = TimeSpan.FromMilliseconds(260) };
        _liveLater.Tick += (_, _) => { _liveLater.Stop(); _ = LiveNow(); };
        _problemFade = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(8) };
        _problemFade.Tick += (_, _) => { _problemFade.Stop(); ProblemBar.Visibility = Visibility.Collapsed; };

        BuildNumberPad();
        foreach (var b in Descendants<Button>(Pad).Where(b => b.Tag is string spec && spec.Contains(':'))) Wire(b);
        BuildKeysHelp();

        var rs = _app.Settings.Remote;
        EnterAfter.IsChecked = rs.Enter;
        LiveBox.IsChecked = rs.Live;
        PinButton.IsChecked = rs.OnTop;
        Topmost = rs.OnTop;

        PreviewKeyDown += OnPreviewKeyDown;
        PreviewKeyUp += OnPreviewKeyUp;
        PreviewTextInput += OnPreviewTextInput;
        Deactivated += (_, _) => OnFocusLost();
        Activated += (_, _) => UpdateCapture();
        _capture.Changed += _ => UpdateCapture();
        _app.RemoteChanged += Fill;
        _app.StatusChanged += Fill;
        Closed += (_, _) =>
        {
            _app.RemoteChanged -= Fill;
            _app.StatusChanged -= Fill;
            _repeater.Release();
            foreach (var t in new[] { _refresh, _escTick, _typeFlush, _liveLater, _problemFade }) t.Stop();
            TypeBox.Clear();
            SecretBox.Clear();
        };
        Loaded += (_, _) => OkButton.Focus();
        _refresh.Start();
        Fill();
    }

    // ---- the TVs ------------------------------------------------------------------------------

    private sealed class DeviceRow
    {
        public DeviceRow(RemoteDevice d)
        {
            Device = d;
            Name = d.Name;
            Sub = (d.BrandWord.Length > 0 ? d.BrandWord + " · " : "") + d.StateText;
            DotBrush = d.Dot switch
            {
                RemoteDot.On => Ui.Brush(Palette.Ok),
                RemoteDot.Idle => Ui.Brush(Palette.TextDim),
                _ => Ui.Brush(Palette.TextMuted),
            };
        }

        public RemoteDevice Device { get; }
        public string Name { get; }
        public string Sub { get; }
        public Brush DotBrush { get; }
        public override string ToString() => Name; // what a screen reader says for the item
    }

    private void Fill()
    {
        if (DeviceBox.IsDropDownOpen) return; // not while the list is open: it would close under the mouse
        var perms = _app.Remote;
        var list = _app.Remotes.Devices;
        string? why = _app.Status.State != ConnectionState.Connected ? "Not connected to ZIGMon just now - the remote works again once the app is connected."
            : perms.LockedReason()
            ?? (list.Count == 0 && _app.RemotesReadAt is not null
                ? "No TV and no Bluetooth remote is shared with this computer yet. In ZIGMon: Settings → Devices → TVs (or a gateway's Bluetooth remote), and this computer's key under Settings → Messages → Desktop app → TV remote."
                : null);
        LockedText.Text = why ?? "";
        LockedBar.Visibility = why is null ? Visibility.Collapsed : Visibility.Visible;
        if (_app.RemoteProblem is { } p && why is null) ShowProblem(p);

        string? keep = PinnedId ?? _device?.Id ?? _app.Settings.Remote.LastDevice;
        if (PinnedId is not null)
        {
            // one TV: nothing else is chosen, and a TV ZIGMon stopped sharing leaves the keys dimmed with the reason
            var mine = list.FirstOrDefault(d => d.Id == PinnedId);
            if (mine is null && why is null && _app.RemotesReadAt is not null)
            {
                LockedText.Text = "ZIGMon no longer shares this TV with this computer.";
                LockedBar.Visibility = Visibility.Visible;
            }
            PinnedName.Text = mine?.Name ?? "TV";
            Title = (mine?.Name ?? "TV") + " – ZIGMon Notifier";
            Apply(mine);
            return;
        }
        _filling = true;
        try
        {
            var rows = list.Select(d => new DeviceRow(d)).ToList();
            DeviceBox.ItemsSource = rows;
            var pick = RemotePick.Choose(list, keep);
            DeviceBox.SelectedItem = rows.FirstOrDefault(r => r.Device.Id == pick?.Id);
        }
        finally
        {
            _filling = false;
        }
        Apply((DeviceBox.SelectedItem as DeviceRow)?.Device);
    }

    private void OnDevice(object sender, SelectionChangedEventArgs e)
    {
        if (_filling || PinnedId is not null) return;
        var d = (DeviceBox.SelectedItem as DeviceRow)?.Device;
        _repeater.Release();
        _ = FlushTyped(final: true);
        ResetLive();
        Apply(d);
        if (d is not null) _app.RememberRemote(r => r.LastDevice = d.Id);
    }

    /// <summary>What the chosen TV can do: its keys enabled or dimmed, its cards shown or not.</summary>
    private void Apply(RemoteDevice? d)
    {
        _device = d;
        var caps = d?.Caps ?? RemoteCaps.Nothing;
        foreach (var b in _keys)
        {
            var (cmd, enabled) = RemoteButtons.Resolve(b.Tag as string, caps);
            b.IsEnabled = d is not null && cmd is not null && enabled;
        }
        PauseKey.Visibility = caps.PlayPause || !caps.Has(RemoteKeys.Pause) ? Visibility.Collapsed : Visibility.Visible;
        OkButton.Content = caps.OkWord.Length > 0 ? caps.OkWord : "OK";
        BackButton.ToolTip = caps.BackWord + " (Esc)";
        AutomationName(BackButton, caps.BackWord);

        StateText.Text = d?.StateText ?? (_app.Remote.Control ? "Choose a TV or a remote" : "");
        StateDot.Fill = d?.Dot switch
        {
            RemoteDot.On => Ui.Brush(Palette.Ok),
            RemoteDot.Idle => Ui.Brush(Palette.TextDim),
            _ => Ui.Brush(Palette.TextMuted),
        };
        RouteText.Text = d is null ? "" : "Keys go " + d.RouteWords + (d.Note.Length > 0 && !d.IsRemote ? " · " + d.Note : "");

        NumbersCard.Visibility = caps.Numbers ? Visibility.Visible : Visibility.Collapsed;
        ColourKeys.Visibility = caps.Colours ? Visibility.Visible : Visibility.Collapsed;
        FillApps(d);
        ApplyTyping();
        UpdateCapture();
    }

    private void FillApps(RemoteDevice? d)
    {
        bool shown = d is { IsRemote: false } && d.Caps.Apps;
        AppsCard.Visibility = shown ? Visibility.Visible : Visibility.Collapsed;
        // the same apps as before (the list is asked again every few seconds): the chips stay as they are
        string key = shown ? d!.Id + "|" + _allApps + "|" + string.Join(",", d.Apps.Select(a => a.Id + (a.Favourite ? "*" : ""))) : "";
        if (key == _appsShown) return;
        _appsShown = key;
        AppsPanel.Children.Clear();
        if (!shown) return;
        var apps = d!.Apps;
        IReadOnlyList<RemoteApp> list = _allApps ? apps : apps.Where(a => a.Favourite).ToList();
        if (!_allApps && list.Count == 0) list = apps.Take(10).ToList();
        foreach (var a in list)
        {
            // (1.4.7) its initial on a tile in a colour of its own, before its name (ZIGMon has no app icons)
            var face = new StackPanel { Orientation = Orientation.Horizontal };
            var tile = new Border
            {
                Width = 20, Height = 20, CornerRadius = new CornerRadius(6), Margin = new Thickness(-6, 0, 8, 0),
                Background = Ui.Brush(AppTile.ColourOf(a.Name)),
                Child = new TextBlock
                {
                    Text = AppTile.Initial(a.Name), FontSize = 11, FontWeight = FontWeights.Bold, Foreground = Brushes.White,
                    HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center,
                },
            };
            face.Children.Add(tile);
            face.Children.Add(new TextBlock { Text = a.Name, VerticalAlignment = VerticalAlignment.Center });
            var chip = new Button { Style = (Style)FindResource("Chip"), Content = face, ToolTip = "Start " + a.Name + " on the TV" };
            System.Windows.Automation.AutomationProperties.SetName(chip, "Start " + a.Name);
            string id = a.Id;
            chip.Click += (_, _) => _ = Send(RemoteCommand.App(id));
            AppsPanel.Children.Add(chip);
        }
        MoreApps.Visibility = apps.Count > list.Count || _allApps ? Visibility.Visible : Visibility.Collapsed;
        MoreApps.Content = _allApps ? "Favourites" : "All apps (" + apps.Count + ")";
        AppsNote.Text = apps.Count == 0 ? "ZIGMon has not read this TV's apps yet (in ZIGMon: Settings → Devices → TVs → Apps)." : "";
        AppsNote.Visibility = apps.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void OnMoreApps(object sender, RoutedEventArgs e)
    {
        _allApps = !_allApps;
        FillApps(_device);
    }

    private void OnRefresh(object sender, RoutedEventArgs e) => _ = _app.RefreshRemotesAsync();

    private void OnPin(object sender, RoutedEventArgs e)
    {
        bool on = PinButton.IsChecked == true;
        Topmost = on;
        _app.RememberRemote(r => r.OnTop = on);
    }

    private void OnNumbersOpen(object sender, RoutedEventArgs e) =>
        NumbersPanel.Visibility = NumbersOpen.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;

    private void OnPowerOn(object sender, RoutedEventArgs e) => _ = Send(RemoteCommand.Power("on"));
    private void OnPowerOff(object sender, RoutedEventArgs e) => _ = Send(RemoteCommand.Power("off"));

    // ---- the buttons: a press, a hold -----------------------------------------------------------

    private void BuildNumberPad()
    {
        foreach (var (label, spec) in RemoteButtons.NumberPad(RemoteCaps.Nothing with
                 { Keys = new[] { "KEY_PRECH", "KEY_CH_LIST" } }))
        {
            if (spec.Length == 0)
            {
                NumberGrid.Children.Add(new Border());
                continue;
            }
            var b = new Button { Style = (Style)FindResource("NumKey"), Content = label, Tag = spec, ToolTip = label };
            System.Windows.Automation.AutomationProperties.SetName(b, label.Length == 1 ? "Number " + label : label);
            NumberGrid.Children.Add(b);
        }
    }

    /// <summary>A key of the remote: pressed with the mouse it is sent and repeats while held; Enter or Space on it (or a screen reader) sends it once.</summary>
    private void Wire(Button b)
    {
        _keys.Add(b);
        b.PreviewMouseLeftButtonDown += (_, _) =>
        {
            if (Command(b) is not { } c) return;
            _mousePressed = b;
            _repeater.Press(c);
        };
        b.PreviewMouseLeftButtonUp += (_, _) =>
        {
            _repeater.Release();
            _mouseUpAt = Environment.TickCount64;
        };
        b.LostMouseCapture += (_, _) => { if (ReferenceEquals(_mousePressed, b)) _repeater.Release(); };
        b.Click += (_, _) =>
        {
            // the mouse already sent it on the way down
            if (ReferenceEquals(_mousePressed, b) && Environment.TickCount64 - _mouseUpAt < 1000)
            {
                _mousePressed = null;
                return;
            }
            if (Command(b) is { } c) _ = Send(c);
        };
    }

    private RemoteCommand? Command(Button b) => RemoteButtons.Resolve(b.Tag as string, _device?.Caps).Command;

    private async Task<bool> Send(RemoteCommand cmd)
    {
        var d = _device;
        if (d is null)
        {
            ShowProblem("Choose a TV or a remote first.");
            return false;
        }
        var r = await _app.SendRemoteAsync(d.Id, cmd);
        if (r.Ok)
        {
            SaidText.Text = r.Message;
            if (cmd.Action is RemoteActions.Power or RemoteActions.App)
                _ = Task.Delay(1500).ContinueWith(_ => Dispatcher.BeginInvoke(() => _ = _app.RefreshRemotesAsync()), TaskScheduler.Default);
        }
        else
        {
            ShowProblem(r.RateLimited ? "Slow down a little: " + r.Message : r.Message);
        }
        return r.Ok;
    }

    private void ShowProblem(string words)
    {
        ProblemText.Text = words;
        ProblemBar.Visibility = Visibility.Visible;
        _problemFade.Stop();
        _problemFade.Start();
    }

    private void OnWheel(object sender, MouseWheelEventArgs e)
    {
        var mode = _app.Settings.Remote.WheelMode;
        if (mode == WheelMode.Nothing || _device is null) return;
        e.Handled = true;
        int n = _wheel.Add(e.Delta);
        if (n == 0 || _wheelBusy) return;
        if (RemoteWheel.For(mode, n > 0, _device.Caps) is not { } cmd) return;
        _ = SendTimes(cmd, Math.Abs(n));
    }

    private async Task SendTimes(RemoteCommand cmd, int times)
    {
        _wheelBusy = true;
        try
        {
            for (int i = 0; i < times; i++)
                if (!await Send(cmd)) break;
        }
        finally
        {
            _wheelBusy = false;
        }
    }

    // ---- typing ----------------------------------------------------------------------------------

    private bool TextAllowed => _app.Remotes.Text && _device is { Caps.Text: true };

    /// <summary>While the keyboard goes to the TV, letters type there (where the TV adds what it is given).</summary>
    private bool TypingNow => _app.Settings.Remote.TypeLetters && TextAllowed && _device!.Caps.TextLive;

    private string BoxText => HideToggle.IsChecked == true ? SecretBox.Password : TypeBox.Text;

    private void ApplyTyping()
    {
        var d = _device;
        string? note = d is null ? null
            : !_app.Remotes.Text ? _app.Remote.TextLockedReason()
            : !d.Caps.Text ? (d.Note.Length > 0 ? d.Note : "ZIGMon does not type on this TV.")
            : null;
        bool can = d is not null && note is null && !_capture.On;
        TypeBox.IsEnabled = SecretBox.IsEnabled = SendButton.IsEnabled = PasteButton.IsEnabled = HideToggle.IsEnabled = can;
        EnterAfter.IsEnabled = can;
        LiveBox.IsEnabled = can && d!.Caps.TextLive;
        LiveBox.ToolTip = d is not null && !d.Caps.TextLive
            ? "This TV takes a whole text at a time (a Samsung's text field): type it all, then Send"
            : "Each letter goes to the TV as you type it";
        if (note is null && d is not null)
        {
            var bits = new List<string>();
            if (d.Caps.TextAscii) bits.Add("Typed over Bluetooth: a US keyboard's letters, digits and punctuation.");
            if (LiveOn && !d.Caps.Backspace) bits.Add("This TV cannot take letters back from here: what is sent stays.");
            note = bits.Count > 0 ? string.Join(" ", bits) : null;
        }
        TypeNote.Text = note ?? "";
        TypeNote.Visibility = note is null ? Visibility.Collapsed : Visibility.Visible;
    }

    private bool LiveOn => LiveBox.IsChecked == true && LiveBox.IsEnabled;

    private void OnTypeOptions(object sender, RoutedEventArgs e)
    {
        bool enter = EnterAfter.IsChecked == true, live = LiveBox.IsChecked == true;
        _app.RememberRemote(r => { r.Enter = enter; r.Live = live; });
        ResetLive();
        ApplyTyping();
    }

    private void OnHide(object sender, RoutedEventArgs e)
    {
        bool hide = HideToggle.IsChecked == true;
        string text = hide ? TypeBox.Text : SecretBox.Password;
        TypeBox.Visibility = hide ? Visibility.Collapsed : Visibility.Visible;
        SecretBox.Visibility = hide ? Visibility.Visible : Visibility.Collapsed;
        if (hide) { SecretBox.Password = text.Length > SecretBox.MaxLength ? text[..SecretBox.MaxLength] : text; TypeBox.Clear(); SecretBox.Focus(); }
        else { TypeBox.Text = text; SecretBox.Clear(); TypeBox.Focus(); TypeBox.CaretIndex = TypeBox.Text.Length; }
    }

    private void OnTypeChanged(object sender, TextChangedEventArgs e) => TypedInBox();
    private void OnSecretChanged(object sender, RoutedEventArgs e) => TypedInBox();

    private void TypedInBox()
    {
        if (!LiveOn) return;
        _liveLater.Stop();
        _liveLater.Start();
    }

    private void ResetLive()
    {
        _liveLater.Stop();
        _liveSent = "";
    }

    /// <summary>Typing as you go: the TV is brought to what the box says - deleted (where it can be) and typed.</summary>
    private async Task LiveNow()
    {
        if (_device is not { } d) return;
        if (_liveBusy)
        {
            _liveAgain = true;
            return;
        }
        _liveBusy = true;
        try
        {
            do
            {
                _liveAgain = false;
                while (true)
                {
                    var step = LiveTyping.Next(_liveSent, BoxText, d.Caps.Backspace, d.Caps.TextAscii);
                    if (step.OutOfStep)
                    {
                        ShowProblem("This TV cannot take letters back from here. Clear its text field on the TV, then empty the box to start again.");
                        if (BoxText.Length == 0) _liveSent = "";
                        break;
                    }
                    if (step.Nothing) break;
                    bool ok = true;
                    for (int i = 0; i < step.Deletes && ok; i++) ok = await Send(RemoteCommand.Key(RemoteKeys.Backspace));
                    if (ok && step.Insert.Length > 0)
                    {
                        if (d.Caps.TextAscii && !RemoteText.IsAscii(step.Insert))
                        {
                            ShowProblem("Over Bluetooth only a US keyboard's letters, digits and punctuation can be typed.");
                            break;
                        }
                        ok = await Send(RemoteCommand.Type(step.Insert));
                    }
                    if (!ok || !ReferenceEquals(d, _device)) break;
                    _liveSent = step.Sent;
                }
            } while (_liveAgain && ReferenceEquals(d, _device));
        }
        finally
        {
            _liveBusy = false;
        }
    }

    private void OnTypeKey(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter && e.Key != Key.Return) return;
        e.Handled = true;
        if (LiveOn)
        {
            // what is there is sent first, then Enter; the box starts again
            _liveLater.Stop();
            _ = LiveThenEnter();
            return;
        }
        OnSendText(sender, e);
    }

    private async Task LiveThenEnter()
    {
        await LiveNow();
        for (int i = 0; i < 100 && _liveBusy; i++) await Task.Delay(50); // a step still on its way finishes first
        if (await Send(RemoteCommand.Key(RemoteKeys.Ok)))
        {
            TypeBox.Clear();
            SecretBox.Clear();
            _liveSent = "";
        }
    }

    private async void OnSendText(object sender, RoutedEventArgs e)
    {
        string text = RemoteText.Clean(BoxText);
        if (text.Length == 0)
        {
            ShowProblem("Type something first.");
            return;
        }
        if (LiveOn)
        {
            await LiveNow();
            return;
        }
        if (_device is { Caps.TextAscii: true } && !RemoteText.IsAscii(text))
        {
            ShowProblem("Over Bluetooth only a US keyboard's letters, digits and punctuation can be typed - take the others out.");
            return;
        }
        SendButton.IsEnabled = false;
        try
        {
            var pieces = RemoteText.Pieces(text);
            bool ok = true;
            for (int i = 0; i < pieces.Count && ok; i++)
                ok = await Send(RemoteCommand.Type(pieces[i], enter: i == pieces.Count - 1 && EnterAfter.IsChecked == true));
            if (ok)
            {
                TypeBox.Clear();
                SecretBox.Clear();
            }
        }
        finally
        {
            SendButton.IsEnabled = TextAllowed && !_capture.On;
        }
    }

    private void OnPaste(object sender, RoutedEventArgs e)
    {
        string clip = ClipboardText();
        if (clip.Length == 0) return;
        if (HideToggle.IsChecked == true) SecretBox.Password += clip;
        else
        {
            int at = TypeBox.CaretIndex;
            TypeBox.Text = TypeBox.Text.Insert(Math.Clamp(at, 0, TypeBox.Text.Length), clip);
            TypeBox.CaretIndex = at + clip.Length;
            TypeBox.Focus();
        }
    }

    private static string ClipboardText()
    {
        try
        {
            return Clipboard.ContainsText() ? RemoteText.Clean(Clipboard.GetText()) : "";
        }
        catch (System.Runtime.InteropServices.COMException)
        {
            return ""; // another app holds the clipboard
        }
    }

    // ---- the PC's keyboard to the TV -------------------------------------------------------------

    private void OnCapture(object sender, RoutedEventArgs e) => _capture.Set(CaptureToggle.IsChecked == true);

    private void UpdateCapture()
    {
        bool on = _capture.On;
        CaptureToggle.IsChecked = on;
        CaptureToggle.IsEnabled = _device is not null || on;
        CaptureEdge.BorderBrush = on ? (IsActive ? Ui.Brush(Palette.Info) : Ui.Brush(Palette.Info, 0x66)) : Brushes.Transparent;
        CaptureBanner.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
        if (on)
        {
            string to = _device?.Name ?? "the TV";
            CaptureText.Text = IsActive ? "Your keyboard goes to " + to + "." : "Paused - click the remote to send the keyboard to " + to + " again.";
            CaptureHint.Text = (TypingNow ? "Letters type on the TV. " : TextAllowed ? "Letters are not typed on this TV - use the box above. " : "")
                + "Hold Esc (or Ctrl + Shift + K) to stop.";
            // the keys go nowhere in the window: a button with the focus would take Space or Enter for itself
            if (IsActive && !CaptureEdge.IsKeyboardFocused) CaptureEdge.Focus();
        }
        ApplyTyping();
    }

    private void OnFocusLost()
    {
        _escTick.Stop();
        if (_capture.LostFocus()) _repeater.Release();
        _repeater.Release();
        _ = FlushTyped(final: true);
        UpdateCapture();
    }

    private void OnPreviewKeyDown(object sender, KeyEventArgs e)
    {
        var pc = PcKeys.From(e.Key == Key.System ? e.SystemKey : e.Key);
        var mods = PcKeys.Mods(Keyboard.Modifiers);
        if (!_capture.On && !KeyCapture.IsToggle(pc, mods)) return;
        var caps = _device?.Caps ?? RemoteCaps.Nothing;
        bool typing = TypingNow;
        if (_capture.On && pc == PcKey.Backspace && typing && !e.IsRepeat && _typed.Backspace())
        {
            e.Handled = true;
            return;
        }
        if (_capture.On && _typed.Length > 0 && pc != PcKey.Escape) _ = FlushTyped(final: false); // what was typed goes before the key
        var step = _capture.KeyDown(pc, mods, e.IsRepeat, DateTimeOffset.UtcNow, caps, typing);
        if (pc == PcKey.Escape && _capture.On) _escTick.Start();
        Run(step);
        if (step.Handled) e.Handled = true;
    }

    private void OnPreviewKeyUp(object sender, KeyEventArgs e)
    {
        var pc = PcKeys.From(e.Key == Key.System ? e.SystemKey : e.Key);
        if (pc == PcKey.Escape) _escTick.Stop();
        var step = _capture.KeyUp(pc, DateTimeOffset.UtcNow);
        Run(step);
        if (step.Handled) e.Handled = true;
    }

    private void OnPreviewTextInput(object sender, TextCompositionEventArgs e)
    {
        if (!_capture.On) return;
        e.Handled = true;
        if (!TypingNow || string.IsNullOrEmpty(e.Text)) return;
        string t = RemoteText.Clean(e.Text);
        if (t.Length == 0) return;
        _typed.Add(t);
        _typeFlush.Stop();
        _typeFlush.Start();
    }

    private void OnEscTick()
    {
        var now = DateTimeOffset.UtcNow;
        if (_capture.EscHeldFor(now) is { } held && held > TimeSpan.FromMilliseconds(250))
            CaptureHint.Text = "Keep holding Esc to stop sending the keyboard…";
        var step = _capture.Tick(now);
        if (step.Kind == CaptureStepKind.Stopped)
        {
            _escTick.Stop();
            Run(step);
        }
    }

    private void Run(CaptureStep step)
    {
        switch (step.Kind)
        {
            case CaptureStepKind.Send when step.Command is { } c:
                _ = Send(c);
                break;
            case CaptureStepKind.Hold when step.Command is { } h:
                _repeater.Press(h);
                break;
            case CaptureStepKind.Release:
                _repeater.Release();
                break;
            case CaptureStepKind.Paste:
                _ = PasteToTv();
                break;
            case CaptureStepKind.Started:
            case CaptureStepKind.Stopped:
                _repeater.Release();
                _ = FlushTyped(final: true);
                UpdateCapture();
                SaidText.Text = step.Kind == CaptureStepKind.Started ? "The keyboard goes to the TV" : "The keyboard is the PC's again";
                break;
        }
    }

    private async Task FlushTyped(bool final)
    {
        _typeFlush.Stop();
        var d = _device;
        if (d is null)
        {
            _typed.Clear();
            return;
        }
        string s = _typed.Take(spacesAtEnd: d.Caps.TextAscii, final: final);
        if (s.Length == 0) return;
        if (d.Caps.TextAscii && !RemoteText.IsAscii(s))
        {
            s = new string(s.Where(c => c is >= ' ' and <= '~').ToArray());
            ShowProblem("Over Bluetooth only a US keyboard's letters, digits and punctuation can be typed.");
            if (s.Length == 0) return;
        }
        await Send(RemoteCommand.Type(s));
    }

    private async Task PasteToTv()
    {
        if (!TextAllowed)
        {
            ShowProblem(_app.Remote.TextLockedReason() ?? "ZIGMon does not type on this TV.");
            return;
        }
        string clip = ClipboardText();
        if (clip.Length == 0) return;
        foreach (var piece in RemoteText.Pieces(clip))
            if (!await Send(RemoteCommand.Type(piece))) break;
    }

    private void OnKeysHelp(object sender, RoutedEventArgs e) =>
        KeysHelp.Visibility = KeysHelpToggle.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;

    private void BuildKeysHelp()
    {
        KeysHelp.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        KeysHelp.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        int row = 0;
        foreach (var (keys, does) in PcKeyMap.Help)
        {
            KeysHelp.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var k = new TextBlock { Text = keys, FontSize = 12, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 2, 14, 2) };
            var w = new TextBlock { Text = does, FontSize = 12, Foreground = Ui.Brush(Palette.TextDim), TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 2, 0, 2) };
            Grid.SetRow(k, row);
            Grid.SetRow(w, row);
            Grid.SetColumn(w, 1);
            KeysHelp.Children.Add(k);
            KeysHelp.Children.Add(w);
            row++;
        }
    }

    private static void AutomationName(DependencyObject o, string name) => System.Windows.Automation.AutomationProperties.SetName(o, name);

    private static IEnumerable<T> Descendants<T>(DependencyObject root) where T : DependencyObject
    {
        // the logical tree: the window is not shown yet, so its visual tree is not built
        foreach (var child in LogicalTreeHelper.GetChildren(root).OfType<DependencyObject>())
        {
            if (child is T t) yield return t;
            foreach (var d in Descendants<T>(child)) yield return d;
        }
    }
}

/// <summary>WPF's keys as the remote's <see cref="PcKey"/>s.</summary>
internal static class PcKeys
{
    public static PcKey From(Key k) => k switch
    {
        Key.Up => PcKey.Up, Key.Down => PcKey.Down, Key.Left => PcKey.Left, Key.Right => PcKey.Right,
        Key.Enter => PcKey.Enter, Key.Escape => PcKey.Escape, Key.Back => PcKey.Backspace, Key.Delete => PcKey.Delete,
        Key.Space => PcKey.Space, Key.Tab => PcKey.Tab, Key.Home => PcKey.Home, Key.End => PcKey.End,
        Key.PageUp => PcKey.PageUp, Key.PageDown => PcKey.PageDown, Key.Apps => PcKey.Apps,
        >= Key.F1 and <= Key.F12 => PcKey.F1 + (k - Key.F1),
        >= Key.D0 and <= Key.D9 => PcKey.D0 + (k - Key.D0),
        >= Key.NumPad0 and <= Key.NumPad9 => PcKey.NumPad0 + (k - Key.NumPad0),
        Key.Add or Key.OemPlus => PcKey.Add, Key.Subtract or Key.OemMinus => PcKey.Subtract,
        Key.V => PcKey.V, Key.K => PcKey.K,
        >= Key.A and <= Key.Z => PcKey.Letter,
        Key.MediaPlayPause or Key.Play or Key.Pause => PcKey.MediaPlayPause, Key.MediaStop => PcKey.MediaStop,
        Key.MediaNextTrack => PcKey.MediaNext, Key.MediaPreviousTrack => PcKey.MediaPrev,
        Key.VolumeUp => PcKey.VolumeUp, Key.VolumeDown => PcKey.VolumeDown, Key.VolumeMute => PcKey.VolumeMute,
        Key.BrowserBack => PcKey.BrowserBack, Key.BrowserHome => PcKey.BrowserHome, Key.BrowserSearch => PcKey.BrowserSearch,
        _ => PcKey.Other,
    };

    public static PcMods Mods(ModifierKeys m) =>
        ((m & ModifierKeys.Control) != 0 ? PcMods.Ctrl : 0) | ((m & ModifierKeys.Shift) != 0 ? PcMods.Shift : 0)
        | ((m & ModifierKeys.Alt) != 0 ? PcMods.Alt : 0) | ((m & ModifierKeys.Windows) != 0 ? PcMods.Win : 0);
}

/// <summary>The hold-repeat's timer on the UI thread: a first wait, then a steady beat, until stopped.</summary>
internal sealed class DispatcherRepeatTimer : IRepeatTimer
{
    private readonly DispatcherTimer _timer;
    private Action? _tick;
    private TimeSpan _every;

    public DispatcherRepeatTimer(Dispatcher ui)
    {
        _timer = new DispatcherTimer(DispatcherPriority.Input, ui);
        _timer.Tick += (_, _) =>
        {
            _timer.Interval = _every;
            _tick?.Invoke();
        };
    }

    public void Start(TimeSpan first, TimeSpan every, Action tick)
    {
        _timer.Stop();
        _tick = tick;
        _every = every;
        _timer.Interval = first;
        _timer.Start();
    }

    public void Stop()
    {
        _timer.Stop();
        _tick = null;
    }
}
