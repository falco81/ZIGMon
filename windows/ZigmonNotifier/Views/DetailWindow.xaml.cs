using System;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Animation;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.8.0) One device's details (controls.details), its name changed in place where the key may (controls.configure).
/// Asked when it opens, again with F5 or when ZIGMon says the permissions changed; closed by the app when details are
/// taken away. Nothing is kept: closed, it is gone.
/// </summary>
public partial class DetailWindow : Window
{
    private readonly AppController _app;
    private readonly DispatcherTimer _toastTimer = new() { Interval = TimeSpan.FromSeconds(2.6) };
    private DetailView? _view;
    private bool _busy;

    /// <summary>The id ZIGMon gave for the device - one window per device.</summary>
    public string DeviceRef { get; }

    /// <summary>The device's name changed here: the windows showing it ask again.</summary>
    public event Action? Renamed;

    internal DetailWindow(AppController app, string deviceRef, string name, bool rename)
    {
        InitializeComponent();
        Ui.ApplyIcon(this);
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);
        _app = app;
        DeviceRef = deviceRef;
        Title = name + " – ZIGMon Notifier";
        NameText.Text = name;
        Paint(Tones.Info, "");
        SayMessage("", Tones.Info, "Asking ZIGMon…");
        _toastTimer.Tick += (_, _) => { _toastTimer.Stop(); Toast.Visibility = Visibility.Collapsed; };
        Root.ContextMenu = Menus.New();
        Root.ContextMenuOpening += OnMenu;
        PreviewKeyDown += OnKey;
        Loaded += async (_, _) =>
        {
            await LoadAsync();
            if (rename) StartRename();
        };
    }

    public async Task LoadAsync()
    {
        if (_busy) return;
        _busy = true;
        try
        {
            var (detail, message) = await _app.DetailAsync(DeviceRef);
            if (detail is null)
            {
                Body.Visibility = Visibility.Collapsed;
                SayMessage("", Tones.Warn, message.Length > 0 ? message : "ZIGMon could not be asked just now.");
                RenameButton.Visibility = Visibility.Collapsed;
                return;
            }
            Show(DetailViews.Build(detail, DateTimeOffset.UtcNow));
        }
        finally
        {
            _busy = false;
        }
    }

    private void Show(DetailView v)
    {
        _view = v;
        Title = v.Name + " – ZIGMon Notifier";
        if (NameEdit.Visibility != Visibility.Visible) NameText.Text = v.Name;
        SubText.Text = v.Sub;
        Paint(v.Tone, v.Glyph);
        StateText.Text = v.StateWord;
        RenameButton.Visibility = v.CanRename ? Visibility.Visible : Visibility.Collapsed;
        Message.Visibility = Visibility.Collapsed;
        Body.Visibility = Visibility.Visible;
        Facts.ItemsSource = v.Facts;
        Notes.ItemsSource = v.Notes;
        NotesCard.Visibility = v.Notes.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        TrendCard.Visibility = v.HasTrend ? Visibility.Visible : Visibility.Collapsed;
        TrendTitle.Text = v.TrendTitle.ToUpperInvariant();
        TrendRange.Text = v.TrendRange;
        Trend.Unit = v.TrendUnit;
        Trend.Points = v.Trend;
        ReadingsCard.Visibility = v.Readings.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        Readings.ItemsSource = v.Readings;
        Events.ItemsSource = v.Events;
        NoEvents.Visibility = v.Events.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        Footer.Text = "Read " + DateTime.Now.ToString("HH:mm") + " · F5 reads it again" + (v.CanRename ? " · F2 renames it" : "");
    }

    private void Paint(string tone, string glyph)
    {
        IconBox.Background = ToneColors.Brush(tone, 0x1F);
        IconBox.BorderBrush = ToneColors.Brush(tone, 0x59);
        IconGlyph.Text = glyph;
        IconGlyph.Foreground = ToneColors.Brush(tone);
        StateChip.Background = ToneColors.Brush(tone, 0x1A);
        StateChip.BorderBrush = ToneColors.Brush(tone, 0x4D);
        StateDot.Fill = ToneColors.Brush(tone);
        StateText.Foreground = ToneColors.Brush(tone);
    }

    private void SayMessage(string glyph, string tone, string words)
    {
        Message.Visibility = Visibility.Visible;
        MessageGlyph.Text = glyph;
        MessageGlyph.Foreground = ToneColors.Brush(tone);
        MessageText.Text = words;
    }

    // ---- the name -------------------------------------------------------------------------------------------------

    private void StartRename()
    {
        if (_view is not { CanRename: true }) return;
        NameBox.Text = _view.Name;
        NameShow.Visibility = Visibility.Collapsed;
        NameEdit.Visibility = Visibility.Visible;
        NameHint.Visibility = Visibility.Visible;
        NameBox.Focus();
        NameBox.SelectAll();
    }

    private void EndRename()
    {
        NameEdit.Visibility = Visibility.Collapsed;
        NameHint.Visibility = Visibility.Collapsed;
        NameShow.Visibility = Visibility.Visible;
    }

    private void OnRename(object sender, RoutedEventArgs e) => StartRename();
    private void OnCancelRename(object sender, RoutedEventArgs e) => EndRename();

    private void OnNameKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter) { e.Handled = true; _ = SaveAsync(); }
        else if (e.Key == Key.Escape) { e.Handled = true; EndRename(); }
    }

    private void OnSave(object sender, RoutedEventArgs e) => _ = SaveAsync();

    private async Task SaveAsync()
    {
        string name = NameBox.Text.Trim();
        if (!DeviceRefs.IsName(name))
        {
            Say("Letters, digits, spaces, dots, dashes and underscores - at most 60.");
            return;
        }
        SaveButton.IsEnabled = NameBox.IsEnabled = false;
        var (ok, message, now) = await _app.RenameAsync(DeviceRef, name);
        SaveButton.IsEnabled = NameBox.IsEnabled = true;
        Say(message);
        if (!ok) return;
        EndRename();
        if (now is not null) NameText.Text = now;
        Renamed?.Invoke();
        await LoadAsync();
    }

    // ---- the menu, the keys ---------------------------------------------------------------------------------------

    private void OnMenu(object sender, ContextMenuEventArgs e)
    {
        if (e.OriginalSource is DependencyObject d && Ui.FindParent<TextBox>(d) is not null) return; // the field keeps its own
        var m = Menus.New();
        m.Items.Add(Menus.Item("_Read it again", "", () => _ = LoadAsync(), !_busy, "F5"));
        if (_view is { CanRename: true }) m.Items.Add(Menus.Item("Re_name…", "", StartRename, true, "F2"));
        m.Items.Add(Menus.Line());
        m.Items.Add(Menus.Item("_Copy the name", "", () => Ui.CopyText(NameText.Text)));
        if (_view is { } v)
            m.Items.Add(Menus.Item("Copy _all of it", "", () => Ui.CopyText(DetailText(v))));
        m.Items.Add(Menus.Line());
        m.Items.Add(Menus.Item("C_lose", "", Close, true, "Esc"));
        Menus.Open(m, Root, e);
    }

    /// <summary>The details as text (names and figures only - nothing more than the window shows).</summary>
    private static string DetailText(DetailView v)
    {
        var sb = new System.Text.StringBuilder();
        sb.AppendLine(v.Name).AppendLine(v.Sub).AppendLine(v.StateWord);
        foreach (var f in v.Facts) sb.Append(f.Label).Append(": ").AppendLine(f.Value);
        foreach (var f in v.Readings) sb.Append(f.Label).Append(": ").AppendLine(f.Value);
        foreach (var e in v.Events) sb.Append(e.Clock).Append("  ").AppendLine(e.Text);
        return sb.ToString().TrimEnd();
    }

    private void OnKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.F5) { e.Handled = true; _ = LoadAsync(); }
        else if (e.Key == Key.F2 && NameEdit.Visibility != Visibility.Visible) { e.Handled = true; StartRename(); }
        else if (e.Key == Key.Escape && NameEdit.Visibility != Visibility.Visible) { e.Handled = true; Close(); }
    }

    private void Say(string words)
    {
        ToastText.Text = words;
        Toast.Visibility = Visibility.Visible;
        if (SystemParameters.ClientAreaAnimation)
            Toast.BeginAnimation(OpacityProperty, new DoubleAnimation(0, 1, TimeSpan.FromMilliseconds(160)));
        _toastTimer.Stop();
        _toastTimer.Start();
    }
}
