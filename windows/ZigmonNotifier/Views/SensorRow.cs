using System;
using System.Collections.Generic;
using System.Linq;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Media;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>A choice in a drop-down: its key ("" = the default from Settings → Alerts) and its words.</summary>
public sealed record Pick(string Key, string Name)
{
    public override string ToString() => Name;
}

/// <summary>(1.5.0) One day of the week as a toggle under "Only at these times".</summary>
public sealed class DayPick : INotifyPropertyChanged
{
    private readonly AlertStyleModel _owner;
    public int Bit { get; }
    public string Name { get; }
    public event PropertyChangedEventHandler? PropertyChanged;

    internal DayPick(AlertStyleModel owner, int index)
    {
        _owner = owner;
        Bit = 1 << index;
        Name = AlertTimes.DayNames[index];
    }

    public bool IsOn
    {
        get => _owner.HasDay(Bit);
        set => _owner.SetDay(Bit, value);
    }

    internal void Raise() => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(IsOn)));
}

/// <summary>
/// (1.5.0) The options of one source - a watched sensor or a kind of ZIGMon's alerts: a card or not, its sound, how long
/// and how loud, when the card closes, whether it takes the focus, what happens when it clears, the days and hours.
/// Everything starts at "Default", which is Settings → Alerts; a change is saved at once.
/// </summary>
public sealed class AlertStyleModel : INotifyPropertyChanged
{
    private readonly AppController _app;
    private readonly Func<AlertStyle?> _read;
    private readonly Func<AlertStyle> _write;
    private readonly bool _sensor;
    private readonly Action _changed;
    private bool _expanded;

    public event PropertyChangedEventHandler? PropertyChanged;

    internal AlertStyleModel(AppController app, Func<AlertStyle?> read, Func<AlertStyle> write, bool sensor, Action changed)
    {
        _app = app;
        _read = read;
        _write = write;
        _sensor = sensor;
        _changed = changed;
        Days = Enumerable.Range(0, 7).Select(i => new DayPick(this, i)).ToList();
        Clocks = Enumerable.Range(0, 48).Select(i => new Pick((i * 30).ToString(System.Globalization.CultureInfo.InvariantCulture), AlertTimes.Clock(i * 30))).ToList();
        Build();
    }

    private NotifierSettings S => _app.Settings;
    private AlertStyle? St => _read();
    private WatchedSensor? Watched => St as WatchedSensor;

    /// <summary>"Try it": a test card as these options make it (false: set to nothing, no card and no sound).</summary>
    internal Func<bool>? TryIt { get; set; }

    public bool Try() => TryIt?.Invoke() ?? false;

    /// <summary>Whether the sensor is a button (a press never clears), set by its row.</summary>
    internal bool IsButton { get; set; }

    // ---- the lists (made again when the defaults may have changed: each time the panel opens) ----

    public List<Pick> Sounds { get; private set; } = new();
    public List<Pick> Lengths { get; private set; } = new();
    public List<Pick> Volumes { get; private set; } = new();
    public List<Pick> Closes { get; private set; } = new();
    public List<Pick> Focuses { get; private set; } = new();
    public List<Pick> ClearsChoices { get; } = new()
    {
        new("off", "Nothing"), new("sound", "A card and its sound"), new("silent", "A card without sound"),
    };
    public List<Pick> OutsideChoices { get; } = new()
    {
        new(AlertTimes.OutsideIgnore, "Nothing at all"), new(AlertTimes.OutsideSilent, "A card without sound"),
    };
    public List<DayPick> Days { get; }
    public List<Pick> Clocks { get; private set; }

    private void Build()
    {
        string def = DefaultSoundName();
        var sounds = new List<Pick> { new("", "Default (" + def + ")"), new(AlarmSounds.NoneId, "No sound") };
        sounds.AddRange(AlarmSounds.All.Select(a => new Pick(a.Id, a.Name)));
        string fileName = St?.SoundId == AlarmSounds.FileId && St.SoundFile is { } f ? System.IO.Path.GetFileName(f) : "";
        sounds.Add(new Pick(AlarmSounds.FileId, fileName.Length > 0 ? "Own file: " + fileName : "Own WAV file…"));
        Sounds = sounds;
        Lengths = new List<Pick> { new("", "Default (" + AlertChoices.SoundLengthText(S.SoundSeconds).ToLowerInvariant() + ")") }
            .Concat(AlertChoices.SoundLengths.Select(v => new Pick(Num(v), AlertChoices.SoundLengthText(v)))).ToList();
        Volumes = new List<Pick> { new("", "Default (" + S.Volume + " %)") }
            .Concat(AlertChoices.Volumes.Reverse().Select(v => new Pick(Num(v), v + " %"))).ToList();
        Closes = new List<Pick> { new("", "Default (" + AlertChoices.CloseAfterText(S.AutoCloseSeconds).ToLowerInvariant() + ")") }
            .Concat(AlertChoices.CloseAfter.Select(v => new Pick(Num(v), v == 0 ? "Stays until dismissed" : "After " + AlertChoices.CloseAfterText(v)))).ToList();
        Focuses = new List<Pick>
        {
            new("", "Default (" + (S.BringToFront ? "takes the focus" : "stays in the background") + ")"),
            new("1", "Takes the keyboard focus"), new("0", "Stays in the background"),
        };
        // a time not on the half hour (set by hand in settings.json) is offered as it is
        var clocks = Enumerable.Range(0, 48).Select(i => i * 30).ToList();
        if (St?.Times is { } t) { if (!clocks.Contains(t.From)) clocks.Add(t.From); if (!clocks.Contains(t.To)) clocks.Add(t.To); }
        Clocks = clocks.OrderBy(m => m).Select(m => new Pick(Num(m), AlertTimes.Clock(m))).ToList();
    }

    private static string Num(int v) => v.ToString(System.Globalization.CultureInfo.InvariantCulture);
    private static int? Int(string key) => int.TryParse(key, System.Globalization.NumberStyles.Integer, System.Globalization.CultureInfo.InvariantCulture, out int v) ? v : null;

    private string DefaultSoundName()
    {
        if (S.SoundId == AlarmSounds.FileId && S.SoundFile is { } f) return System.IO.Path.GetFileName(f);
        return AlarmSounds.Find(S.SoundId).Name;
    }

    private static Pick Find(List<Pick> list, string key) => list.FirstOrDefault(p => p.Key == key) ?? list[0];

    // ---- the panel ----

    public bool IsExpanded
    {
        get => _expanded;
        set
        {
            if (_expanded == value) return;
            _expanded = value;
            if (value) { Build(); Raise(string.Empty); }
            else Raise(nameof(IsExpanded), nameof(PanelVisibility), nameof(Chevron));
        }
    }

    public Visibility PanelVisibility => _expanded ? Visibility.Visible : Visibility.Collapsed;
    /// <summary>Segoe MDL2: ChevronUp / ChevronDown.</summary>
    public string Chevron => _expanded ? "" : "";

    /// <summary>The line under the row: what its alerts do now.</summary>
    public string Summary => AlertPlanner.Describe(S, St, _sensor);
    public bool IsCustom => St?.IsCustom == true || Watched?.AlsoWhenClears == true && Watched.ClearsSilent;
    public Visibility CustomVisibility => IsCustom ? Visibility.Visible : Visibility.Collapsed;
    /// <summary>The master switch in Settings → Alerts is off: no source makes a sound.</summary>
    public Visibility SoundsOffVisibility => S.Sound ? Visibility.Collapsed : Visibility.Visible;

    public bool CardOn
    {
        get => St?.Popup != false;
        set
        {
            if (CardOn == value) return;
            _write().Popup = value ? null : false;
            Saved();
        }
    }

    public bool LengthEnabled => CardOn;
    public string LengthTip => CardOn ? "How long the sound plays" : "Without a card the sound plays once (there is nothing to dismiss it with)";
    public bool CloseEnabled => CardOn;

    public Pick SelectedSound
    {
        get => Find(Sounds, St?.SoundId ?? "");
        set
        {
            if (value is null || value.Key == (St?.SoundId ?? "") && value.Key != AlarmSounds.FileId) return;
            if (value.Key == AlarmSounds.FileId)
            {
                string? file = _app.PickSoundFile();
                if (file is null) { Raise(nameof(SelectedSound)); return; }   // cancelled: back to what it was
                var w = _write();
                w.SoundId = AlarmSounds.FileId;
                w.SoundFile = NotifierSettings.CleanSoundFile(file);
                if (w.SoundFile is null) w.SoundId = null;
            }
            else
            {
                var w = _write();
                w.SoundId = value.Key.Length == 0 ? null : value.Key;
                w.SoundFile = null;
            }
            Build();
            Saved();
            Hear();
        }
    }

    public Pick SelectedLength
    {
        get => Find(Lengths, St?.SoundSeconds is { } v ? Num(v) : "");
        set { if (value is null || value == SelectedLength) return; _write().SoundSeconds = Int(value.Key); Saved(); }
    }

    public Pick SelectedVolume
    {
        get => Find(Volumes, St?.Volume is { } v ? Num(v) : "");
        set { if (value is null || value == SelectedVolume) return; _write().Volume = Int(value.Key); Saved(); }
    }

    public Pick SelectedClose
    {
        get => Find(Closes, St?.CloseAfter is { } v ? Num(v) : "");
        set { if (value is null || value == SelectedClose) return; _write().CloseAfter = Int(value.Key); Saved(); }
    }

    public Pick SelectedFocus
    {
        get => Find(Focuses, St?.TakeFocus is { } v ? (v ? "1" : "0") : "");
        set { if (value is null || value == SelectedFocus) return; _write().TakeFocus = value.Key.Length == 0 ? null : value.Key == "1"; Saved(); }
    }

    // ---- when it clears (sensors, not buttons) ----

    public Visibility ClearsVisibility => _sensor && !IsButton ? Visibility.Visible : Visibility.Collapsed;

    public Pick SelectedClears
    {
        get => Find(ClearsChoices, Watched is not { AlsoWhenClears: true } w ? "off" : w.ClearsSilent ? "silent" : "sound");
        set
        {
            if (value is null || value == SelectedClears || _write() is not WatchedSensor w) return;
            w.AlsoWhenClears = value.Key != "off";
            w.ClearsSilent = value.Key == "silent";
            Saved();
        }
    }

    // ---- the days and hours ----

    public bool TimesOn
    {
        get => St?.Times is not null;
        set
        {
            if (TimesOn == value) return;
            _write().Times = value ? new AlertTimes() : null;
            Build();
            Saved();
        }
    }

    public Visibility TimesVisibility => TimesOn ? Visibility.Visible : Visibility.Collapsed;

    internal bool HasDay(int bit) => ((St?.Times?.Days ?? AlertTimes.AllDays) & bit) != 0;

    internal void SetDay(int bit, bool on)
    {
        var t = _write().Times;
        if (t is null) return;
        int days = on ? t.Days | bit : t.Days & ~bit;
        if (days == 0) { foreach (var d in Days) d.Raise(); return; }   // at least one day
        t.Days = days;
        Saved();
    }

    public Pick SelectedFrom
    {
        get => Find(Clocks, Num(St?.Times?.From ?? 0));
        set { if (value is null || value == SelectedFrom || _write().Times is not { } t || Int(value.Key) is not { } m) return; t.From = m; Saved(); }
    }

    public Pick SelectedTo
    {
        get => Find(Clocks, Num(St?.Times?.To ?? 0));
        set { if (value is null || value == SelectedTo || _write().Times is not { } t || Int(value.Key) is not { } m) return; t.To = m; Saved(); }
    }

    public Pick SelectedOutside
    {
        get => Find(OutsideChoices, St?.Times?.Outside ?? AlertTimes.OutsideIgnore);
        set { if (value is null || value == SelectedOutside || _write().Times is not { } t) return; t.Outside = value.Key; Saved(); }
    }

    /// <summary>"Over midnight: Monday 22:00 into Tuesday 06:00", "the whole day" - so the times read as meant.</summary>
    public string TimesNote
    {
        get
        {
            if (St?.Times is not { } t) return "";
            if (t.From == t.To) return "From and to the same: the whole of each day ticked.";
            return t.From > t.To ? "Over midnight: a ticked day's night, into the next morning." : "";
        }
    }

    // ---- actions ----

    /// <summary>Back to Settings → Alerts for everything (the sensor stays watched; a kind stays on).</summary>
    public void Reset()
    {
        if (St is null) return;
        var w = _write();
        w.ResetStyle();
        if (w is WatchedSensor ws) ws.ClearsSilent = false;
        Build();
        Saved();
    }

    /// <summary>Plays its sound once, at its volume (the default sound for "No sound").</summary>
    public void PlaySound()
    {
        var (id, file) = S.SoundOf(St);
        global::ZigmonNotifier.Sounds.Play(id, file, St?.Volume ?? S.Volume, AlertChoices.Once);
    }

    /// <summary>A sound picked is heard at once.</summary>
    private void Hear()
    {
        if (St?.SoundId is { } id && id != AlarmSounds.NoneId) PlaySound();
    }

    private void Saved()
    {
        _app.SaveAlertStyle();
        foreach (var d in Days) d.Raise();
        Raise(string.Empty);
        _changed();
    }

    internal void Refresh()
    {
        if (_expanded) Build();
        Raise(string.Empty);
    }

    private void Raise(params string[] names)
    {
        foreach (var n in names) PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(n));
    }
}

/// <summary>One line of the Watched sensors list. All text is cleaned plain text from the core.</summary>
public sealed class SensorRow : INotifyPropertyChanged, IDeviceRef
{
    /// <summary>(1.8.0) Its id for its details - only while ZIGMon offers it to this key (a watched one it no longer offers has none).</summary>
    string? IDeviceRef.DeviceRef => _sensor is null ? null : Id;

    private readonly AppController _app;
    private SensorInfo? _sensor;
    private bool _watched;

    public event PropertyChangedEventHandler? PropertyChanged;

    public string Id { get; }
    public string Name { get; private set; } = "";
    public string Subtitle { get; private set; } = "";
    public string Search { get; private set; } = "";
    public Geometry Icon { get; private set; } = Geometry.Empty;
    public Brush Accent { get; private set; } = Brushes.Gray;
    public Brush AccentSoft { get; private set; } = Brushes.Transparent;
    public Brush AccentEdge { get; private set; } = Brushes.Transparent;
    public string StateText { get; private set; } = "";
    public Brush StateFg { get; private set; } = Brushes.Gray;
    public Brush StateBg { get; private set; } = Brushes.Transparent;
    public Brush StateEdge { get; private set; } = Brushes.Transparent;
    public string StateTip { get; private set; } = "";
    public bool IsMissing => _sensor is null;
    public Visibility MissingVisibility => IsMissing ? Visibility.Visible : Visibility.Collapsed;
    public Visibility WatchedVisibility => _watched && _sensor is not null ? Visibility.Visible : Visibility.Collapsed;

    /// <summary>(1.5.0) Its alerts' options: card, sound, length, volume, closing, focus, clearing, times.</summary>
    public AlertStyleModel Style { get; }

    /// <summary>"Also when it clears" in its kind's words (the clears drop-down's label).</summary>
    public string ClearsText { get; private set; } = "When it clears";

    internal SensorRow(AppController app, string id)
    {
        _app = app;
        Id = id;
        Style = new AlertStyleModel(app, () => app.Settings.FindWatched(id), () => app.Settings.FindWatched(id) ?? new WatchedSensor { Id = id },
            sensor: true, changed: () => Raise(nameof(Style)));
        Style.TryIt = () => app.TryAlert(id, null);
    }

    public bool IsWatched
    {
        get => _watched;
        set
        {
            if (_watched == value) return;
            _watched = value;
            if (_sensor is not null) _app.SetWatched(_sensor, value);
            else if (!value) _app.ForgetWatched(Id);
            if (!value) Style.IsExpanded = false;
            Style.Refresh();
            Raise(string.Empty);
        }
    }

    /// <summary>Plays this sensor's sound once, at its volume.</summary>
    public void PlaySound() => Style.PlaySound();

    /// <summary>From what ZIGMon said (or, for a sensor the key no longer offers, from the settings).</summary>
    internal void Fill(SensorInfo? s, string fallbackName)
    {
        _sensor = s;
        var style = KindStyle.For(s?.Kind);
        Name = s?.Name ?? (fallbackName.Length > 0 ? fallbackName : Id);
        Icon = Ui.Geometry(style.IconPath);
        string accent = s is null ? Palette.TextMuted : style.Accent;
        Accent = Ui.Brush(accent);
        AccentSoft = Ui.Brush(accent, 0x1F);
        AccentEdge = Ui.Brush(accent, 0x4D);

        if (s is null)
        {
            Subtitle = "No longer offered by this key";
            SetState("Gone", Palette.TextMuted);
            StateTip = "ZIGMon no longer lists this sensor for this key. Switch it off to forget it.";
            ClearsText = "When it clears";
        }
        else
        {
            string sub = s.Kind == SensorKinds.Rule && s.RuleText is { } rt
                ? rt + (s.ValueText is { } vt ? " · now " + vt : "")
                : style.Label;
            if (s.Kind == SensorKinds.Rule && s.DeviceName is { } dn && dn != s.Name) sub = dn + " · " + sub;
            if (!string.IsNullOrEmpty(s.Room)) sub = s.Room + " · " + sub;
            if (s.Battery is { } b) sub += " · battery " + b.ToString(System.Globalization.CultureInfo.CurrentCulture) + " %";
            Subtitle = sub;
            string word = style.StateWord(s.Active, s.Online);
            string colour = !s.Online ? Palette.TextMuted
                : s.Kind == SensorKinds.Button ? Palette.TextDim
                : s.Active == true ? style.Accent
                : s.Active == false ? Palette.Ok
                : Palette.TextMuted;
            SetState(word, colour);
            StateTip = s.At is { } at ? "Changed " + TimeText.Ago(at, DateTimeOffset.UtcNow) : "No change seen yet";
            ClearsText = s.Kind == SensorKinds.Rule
                ? "When it is no longer met"
                : "When it clears (" + style.QuietWord.ToLowerInvariant() + " again)";
        }
        Search = (Name + " " + Subtitle + " " + style.Kind).ToLowerInvariant();

        _watched = _app.Settings.FindWatched(Id) is not null;
        Style.IsButton = s?.Kind == SensorKinds.Button;
        Style.Refresh();
        Raise(string.Empty); // everything
    }

    private void SetState(string word, string colour)
    {
        StateText = word;
        StateFg = Ui.Brush(colour);
        StateBg = Ui.Brush(colour, 0x1C);
        StateEdge = Ui.Brush(colour, 0x47);
    }

    private void Raise([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}

/// <summary>(1.5.0) One kind of ZIGMon's standing alerts in the Watched sensors window: on or off here, and its options.</summary>
public sealed class SourceRow : INotifyPropertyChanged
{
    private readonly AppController _app;
    public event PropertyChangedEventHandler? PropertyChanged;

    public string Id { get; }
    public string Name { get; }
    public string About { get; }
    /// <summary>(1.9.1) Its heading and icon.</summary>
    public string Group { get; }
    public string Glyph { get; }
    public bool IsRadio => Group == AlertSources.GroupRadio;
    public AlertStyleModel Style { get; }

    internal SourceRow(AppController app, AlertSource src)
    {
        _app = app;
        Id = src.Id;
        Name = src.Name;
        About = src.About;
        Group = src.Group;
        Glyph = src.Glyph;
        Style = new AlertStyleModel(app, () => app.Settings.FindSource(src.Id), () => app.Settings.Source(src.Id),
            sensor: false, changed: () => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Style))));
        Style.TryIt = () => app.TryAlert(null, src.Id);
    }

    public bool IsOn
    {
        get => AlertSources.Find(Id) is { } src && AlertSources.IsOn(_app.Settings, src);
        set
        {
            if (IsOn == value) return;
            _app.SetSourceOn(Id, value);
            if (!value) Style.IsExpanded = false;
            Style.Refresh();
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(string.Empty));
        }
    }

    public Visibility OnVisibility => IsOn ? Visibility.Visible : Visibility.Collapsed;
    public Visibility OffVisibility => IsOn ? Visibility.Collapsed : Visibility.Visible;

    internal void Refresh()
    {
        Style.Refresh();
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(string.Empty));
    }
}
