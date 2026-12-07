using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.0) An SMS card in the alert stack: who wrote, when, the text (scrolling when long),
/// and Reply (inline, with the character and SMS-part counter), Copy, Dismiss. Further SMS
/// from the same person join this card. Shown on top without taking the keyboard, unless the
/// user asked for it (a Stream Deck key) or chose "Bring to front".
/// (1.4.1) It follows the Alert window settings as the alert cards do - "Close by itself after"
/// (never while an answer is being written or sent), "Show alerts on", "Bring to front" - with the
/// same code (CardMotion, AutoCloseClock, AlertManager); and has a right-click menu.
/// </summary>
public partial class SmsWindow : Window, IStackCard
{
    private readonly AppController _app;
    private readonly DispatcherTimer _clock;
    private readonly List<SmsMessage> _messages = new();
    private readonly AutoCloseClock _closeClock = new(DateTimeOffset.UtcNow);
    private bool _menuOpen;
    private bool _shown;
    private bool _sending;
    private bool _sent;

    internal event Action? HeightSettled;

    public string ThreadKey { get; }
    public bool IsClosing { get; private set; }
    public bool IsReplying => ReplyPanel.Visibility == Visibility.Visible;
    /// <summary>The answer typed so far (empty when none).</summary>
    public string ReplyText => ReplyBox.Text ?? "";
    internal double TargetScale { get; init; } = 1;
    public double ExpectedHeight => ActualHeight > 0 ? ActualHeight : 230;

    private SmsMessage Latest => _messages[^1];
    /// <summary>(1.8.1) The latest message's text, selectable.</summary>
    private RichTextBox? _body;
    private DispatcherTimer? _copiedTimer;

    internal SmsWindow(AppController app, SmsMessage first)
    {
        InitializeComponent();
        Ui.ApplyIcon(this);
        _app = app;
        ThreadKey = first.ThreadKey;
        _messages.Add(first);
        Root.ContextMenu = Menus.New(); // before Fill: the message's text takes this menu too
        Fill();

        _clock = new DispatcherTimer(DispatcherPriority.Background) { Interval = TimeSpan.FromSeconds(1) };
        _clock.Tick += (_, _) => Tick();
        SizeChanged += (_, args) => { if (args.HeightChanged) HeightSettled?.Invoke(); };
        PreviewKeyDown += (_, args) =>
        {
            if (args.Key != Key.Escape) return;
            if (IsReplying && !_sending) CloseReply();
            else Dismiss();
            args.Handled = true;
        };
        Closed += (_, _) => _clock.Stop();
        SourceInitialized += (_, _) => Native.MoveWindow(this, (int)Math.Round(Left * TargetScale), (int)Math.Round(Top * TargetScale));
        // reading it: the auto-close waits, and starts again when the mouse leaves
        MouseEnter += (_, _) => _closeClock.Restart(DateTimeOffset.UtcNow);
        MouseLeave += (_, _) => _closeClock.Restart(DateTimeOffset.UtcNow);
        // the right-click menu (and Shift+F10 / the Menu key while the card has the keyboard)
        Root.ContextMenuOpening += OnMenu;
    }

    /// <summary>What holds the card open now (Settings → Alerts → Pop-up window → "Close by itself after" waits for it).</summary>
    internal CardHold Hold => AutoCloseClock.SmsHold(IsMouseOver, IsReplying, ReplyBox.Text, _sending, _menuOpen);

    /// <summary>Another SMS from the same person: it joins this card.</summary>
    internal void Add(SmsMessage m)
    {
        if (m.Id.Length > 0 && _messages.Any(x => x.Id == m.Id)) { _closeClock.Restart(DateTimeOffset.UtcNow); return; }
        _messages.Add(m);
        _messages.Sort((a, b) => a.At.CompareTo(b.At));
        if (_messages.Count > 20) _messages.RemoveAt(0);
        _closeClock.Restart(DateTimeOffset.UtcNow); // a new SMS joined: the whole time again
        if (_sent) ShowFeedback(null, false); // a new message after a reply: the card is about it now
        _sent = false;
        Fill();
    }

    private void Fill()
    {
        var m = Latest;
        string accent = Avatars.Accent(ThreadKey);
        Stripe.Background = Ui.Brush(accent);
        Avatar.Fill = Ui.Brush(accent, 0x26);
        Avatar.Stroke = Ui.Brush(accent, 0x66);
        Pulse.Stroke = Ui.Brush(accent);
        Headline.Foreground = Ui.Brush(accent);
        string initials = Avatars.Initials(m.Contact?.Name);
        Initials.Text = initials;
        Initials.Foreground = Ui.Brush(accent);
        PersonGlyph.Foreground = Ui.Brush(accent);
        PersonGlyph.Visibility = initials.Length == 0 ? Visibility.Visible : Visibility.Collapsed;

        // all plain text, cleaned by the core; never markup
        WhoText.Text = m.Who;
        NumberText.Text = m.Contact is not null ? m.Number : "Not in your contacts";
        NumberText.Visibility = m.Number.Length > 0 || m.Contact is null ? Visibility.Visible : Visibility.Collapsed;
        // (1.8.1) selectable, its codes, numbers and links marked as Settings → SMS pop-ups chooses, copied with a click
        string style = _app.Settings.SmsHighlight;
        _body = SmsTextView.Build(m.Text.Length > 0 ? m.Text : "(an empty message)", m.Text.Length > 0 ? style : SmsHighlight.Link, accent,
            14, 20, m.Text.Length > 0 ? Ui.Brush(Palette.Text) : Ui.Brush(Palette.TextMuted), extras: true, ShowCopied, out var under);
        _body.ContextMenu = Root.ContextMenu; // the card's own menu (with Copy for the selection), not the text box's
        BodyHost.Content = _body;
        ExtrasHost.Content = under;
        ExtrasHost.Visibility = under is null ? Visibility.Collapsed : Visibility.Visible;

        Earlier.Children.Clear();
        foreach (var e in _messages.Take(_messages.Count - 1))
        {
            Earlier.Children.Add(new TextBlock
            {
                Text = Clock(e.At), FontSize = 11, Foreground = Ui.Brush(Palette.TextMuted), Margin = new Thickness(0, 0, 0, 2),
            });
            var earlier = SmsTextView.Build(e.Text, style, accent, 13.5, 19, Ui.Brush(Palette.TextDim), extras: false, ShowCopied, out _);
            earlier.Margin = new Thickness(0, 0, 6, 10);
            earlier.ContextMenu = Root.ContextMenu;
            Earlier.Children.Add(earlier);
        }
        if (_messages.Count > 1)
            Earlier.Children.Add(new TextBlock { Text = Clock(m.At), FontSize = 11, Foreground = Ui.Brush(Palette.TextMuted), Margin = new Thickness(0, 0, 0, 2) });
        CountText.Text = "×" + _messages.Count.ToString(CultureInfo.InvariantCulture);
        CountBadge.Visibility = _messages.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        CountBadge.ToolTip = _messages.Count + " messages from " + m.Who;
        Title = "SMS from " + m.Who;
        ReplyBox.Tag = "Reply to " + m.Who + "…";
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(() => Scroller.ScrollToEnd()));

        bool canReply = _app.Sms.CanSend && m.Number.Length > 0;
        ReplyButton.Visibility = canReply ? Visibility.Visible : Visibility.Collapsed;
        if (!canReply && IsReplying) CloseReply();
        ThreadButton.Visibility = _app.Sms.Read ? Visibility.Visible : Visibility.Collapsed;
        Tick();
    }

    private static string Clock(DateTimeOffset at)
    {
        var local = at.ToLocalTime();
        return local.Date == DateTimeOffset.Now.Date ? local.ToString("t", CultureInfo.CurrentCulture) : local.ToString("g", CultureInfo.CurrentCulture);
    }

    private void Tick()
    {
        var now = DateTimeOffset.UtcNow;
        When.Text = "· " + TimeText.Ago(Latest.At, now);
        When.ToolTip = Latest.At.ToLocalTime().ToString("F", CultureInfo.CurrentCulture);
        // Settings → Alerts → Pop-up window → "Close by itself after", as the alert cards - but never while the mouse is
        // on it, an answer is being written or sent, or its menu is open (each starts the time again)
        if (_closeClock.ShouldClose(now, _app.Settings.AutoCloseSeconds, Hold)) Dismiss();
    }

    // ---- showing, moving, leaving (as the alert cards) -------------------------------------

    internal void Appear(double left, double top, bool takeFocus, bool asked)
    {
        CardMotion.SlideIn(this, Root, left, top, takeFocus);
        _shown = true;
        _closeClock.Restart(DateTimeOffset.UtcNow);
        _clock.Start();
        Attention(takeFocus, asked);
    }

    public void MoveTo(double left, double top) => CardMotion.MoveTo(this, _shown, left, top);

    internal void Attention(bool takeFocus, bool asked)
    {
        if (!asked) Native.Flash(this);
        CardMotion.Pulse(Pulse, PulseScale, 1.4);
        if (takeFocus) TakeFocus(IsReplying ? ReplyBox : ReplyButton.Visibility == Visibility.Visible ? ReplyButton : DismissButton);
    }

    private void TakeFocus(IInputElement target)
    {
        Activate();
        Native.ForceForeground(this);
        Topmost = true;
        Dispatcher.BeginInvoke(DispatcherPriority.Input, new Action(() => Keyboard.Focus(target)));
    }

    public void Dismiss()
    {
        if (IsClosing) return;
        IsClosing = true;
        _clock.Stop();
        CardMotion.SlideOut(this, Root);
    }

    // ---- the right-click menu (1.4.1) --------------------------------------------------------

    private void OnMenu(object sender, ContextMenuEventArgs e)
    {
        // the reply box has its own (Cut, Copy, Paste, Select all)
        if (e.OriginalSource is DependencyObject d && IsWithin(d, ReplyBox)) return;
        if (IsClosing) { e.Handled = true; return; }
        var menu = Menus.New();
        bool canReply = ReplyButton.Visibility == Visibility.Visible || IsReplying;
        if (canReply)
            menu.Items.Add(Menus.Item("_Reply", "\uE97A", () =>
            {
                if (IsReplying) TakeFocus(ReplyBox);
                else OnReply(this, new RoutedEventArgs());
            }));
        // (1.8.1) the words selected in the message, when some are
        var selected = Selected(e.OriginalSource as DependencyObject);
        if (selected.Length > 0)
            menu.Items.Add(Menus.Item("_Copy", "\uE8C8", () => { if (Ui.CopyText(selected)) ShowCopied(null); }, gesture: "Ctrl+C"));
        menu.Items.Add(Menus.Item(selected.Length > 0 ? "Copy the whole _text" : "_Copy text", "\uE8C8", () => OnCopy(this, new RoutedEventArgs())));
        if (_app.Sms.Read)
            menu.Items.Add(Menus.Item("_Open in Messages", "\uE8F2", () => OnOpenThread(this, new RoutedEventArgs())));
        menu.Items.Add(Menus.Line());
        menu.Items.Add(Menus.Item("_Dismiss", "\uE711", Dismiss, enabled: !_sending, gesture: "Esc"));
        menu.Opened += (_, _) => _menuOpen = true;
        menu.Closed += (_, _) =>
        {
            _menuOpen = false;
            _closeClock.Restart(DateTimeOffset.UtcNow);
        };
        Menus.Open(menu, Root, e);
    }

    /// <summary>(1.8.1) The words selected in the message the menu was opened on (the latest, or an earlier one).</summary>
    private static string Selected(DependencyObject? source)
    {
        for (DependencyObject? x = source; x is not null; x = x is Visual or System.Windows.Media.Media3D.Visual3D ? VisualTreeHelper.GetParent(x) : LogicalTreeHelper.GetParent(x))
            if (x is RichTextBox rtb) return SmsTextView.SelectedText(rtb);
        return "";
    }

    /// <summary>(1.8.1) "Copied 482913" over the bottom of the card for a moment (null: the selected words).</summary>
    private void ShowCopied(SmsPiece? p)
    {
        CopiedText.Text = p is null ? "Copied" : "Copied " + (p.Kind is SmsTokenKind.Link or SmsTokenKind.Email ? SmsTokens.Label(p.Kind.Value).ToLowerInvariant() : p.Copy);
        _closeClock.Restart(DateTimeOffset.UtcNow);
        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        CopiedToast.BeginAnimation(OpacityProperty, new DoubleAnimation(1, TimeSpan.FromMilliseconds(160)) { EasingFunction = ease });
        CopiedShift.BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(0, TimeSpan.FromMilliseconds(160)) { EasingFunction = ease });
        _copiedTimer?.Stop();
        _copiedTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1.4) };
        _copiedTimer.Tick += (_, _) =>
        {
            _copiedTimer?.Stop();
            CopiedToast.BeginAnimation(OpacityProperty, new DoubleAnimation(0, TimeSpan.FromMilliseconds(220)));
            CopiedShift.BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(6, TimeSpan.FromMilliseconds(220)));
        };
        _copiedTimer.Start();
    }

    private static bool IsWithin(DependencyObject d, DependencyObject ancestor)
    {
        for (DependencyObject? x = d; x is not null; x = x is Visual or System.Windows.Media.Media3D.Visual3D ? VisualTreeHelper.GetParent(x) : LogicalTreeHelper.GetParent(x))
            if (ReferenceEquals(x, ancestor)) return true;
        return false;
    }

    // ---- buttons -------------------------------------------------------------------------

    private void OnDismiss(object sender, RoutedEventArgs e) => Dismiss();

    private void OnOpenThread(object sender, RoutedEventArgs e)
    {
        _app.ShowMessages(ThreadKey, IsReplying ? ReplyBox.Text : null);
        Dismiss();
    }

    private void OnCopy(object sender, RoutedEventArgs e)
    {
        string text = string.Join("\n\n", _messages.Select(m => m.Text));
        if (!Ui.CopyText(text)) return;
        CopyGlyph.Text = ""; // a tick for a moment
        CopyButton.ToolTip = "Copied";
        var t = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1.6) };
        t.Tick += (_, _) => { t.Stop(); CopyGlyph.Text = ""; CopyButton.ToolTip = "Copy the text"; };
        t.Start();
    }

    private void OnReply(object sender, RoutedEventArgs e)
    {
        ShowFeedback(null, false);
        ReplyPanel.Visibility = Visibility.Visible;
        ReadButtons.Visibility = Visibility.Collapsed;
        ReplyButtons.Visibility = Visibility.Visible;
        UpdateCounter();
        _closeClock.Restart(DateTimeOffset.UtcNow);
        TakeFocus(ReplyBox);
    }

    private void OnCancelReply(object sender, RoutedEventArgs e) => CloseReply();

    private void CloseReply()
    {
        ReplyPanel.Visibility = Visibility.Collapsed;
        ReplyButtons.Visibility = Visibility.Collapsed;
        ReadButtons.Visibility = Visibility.Visible;
        _closeClock.Restart(DateTimeOffset.UtcNow);
    }

    private void OnReplyChanged(object sender, TextChangedEventArgs e)
    {
        UpdateCounter();
        _closeClock.Restart(DateTimeOffset.UtcNow); // typing: the whole time again (and never while there are words in it)
    }

    private void UpdateCounter()
    {
        var c = SmsCounter.Count(ReplyBox.Text);
        Counter.Text = c.Text;
        bool many = c.Parts >= SmsCounter.ManyParts;
        Counter.Foreground = many ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.TextDim);
        CounterChip.BorderBrush = many ? Ui.Brush(Palette.Warn, 0x59) : Ui.Brush(Palette.Line);
        SendButton.IsEnabled = !_sending && ReplyBox.Text.Trim().Length > 0;
    }

    private void OnReplyKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter && (Keyboard.Modifiers & ModifierKeys.Control) != 0)
        {
            e.Handled = true;
            if (SendButton.IsEnabled) OnSend(sender, e);
        }
    }

    private async void OnSend(object sender, RoutedEventArgs e)
    {
        if (_sending) return;
        string text = ReplyBox.Text;
        if (text.Trim().Length == 0) return;
        var m = Latest;
        string? replyTo = _messages.LastOrDefault(x => x.Incoming)?.Id;
        _sending = true;
        ReplyBox.IsReadOnly = true;
        SendButton.IsEnabled = false;
        CancelButton.IsEnabled = false;
        SendText.Text = "Sending…";
        ShowFeedback(null, false);
        SmsSendResult r;
        try
        {
            r = await _app.SendSmsAsync(new[] { m.Number }, text, replyTo);
        }
        finally
        {
            _sending = false;
            ReplyBox.IsReadOnly = false;
            CancelButton.IsEnabled = true;
            SendText.Text = "Send";
        }
        if (r.Ok)
        {
            _sent = true;
            ReplyBox.Clear();
            CloseReply();
            ShowFeedback("Sent to " + m.Who + (r.Message.Length > 0 && r.Message != "Sent." ? " · " + r.Message : ""), true);
            ReplyButton.Visibility = Visibility.Collapsed;
            DismissButton.Content = "Close";
            // done: the card goes by itself a moment later, unless the mouse is on it
            var t = new DispatcherTimer { Interval = TimeSpan.FromSeconds(4) };
            t.Tick += (_, _) => { if (!IsMouseOver && _sent) { t.Stop(); Dismiss(); } };
            t.Start();
        }
        else
        {
            ShowFeedback(r.Message, false, error: true);
            UpdateCounter();
            Keyboard.Focus(ReplyBox);
        }
    }

    private void ShowFeedback(string? text, bool ok, bool error = false)
    {
        if (text is null)
        {
            Feedback.Visibility = Visibility.Collapsed;
            return;
        }
        string accent = ok ? Palette.Ok : error ? Palette.Crit : Palette.Info;
        Feedback.Background = Ui.Brush(accent, 0x1F);
        Feedback.BorderBrush = Ui.Brush(accent, 0x59);
        FeedbackGlyph.Text = ok ? "" : "";
        FeedbackGlyph.Foreground = Ui.Brush(accent);
        FeedbackText.Text = text;
        FeedbackText.Foreground = Ui.Brush(Palette.Text);
        Feedback.Visibility = Visibility.Visible;
    }
}
