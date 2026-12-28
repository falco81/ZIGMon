using System;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>(1.13.3) A new password typed twice - the one piece every window uses for it (the SD card's Wi-Fi and admin
/// passwords, an ESP's Wi-Fi and admin passwords): the password with its eye, "Again" under it, and a line saying whether
/// the two match (Core's <see cref="PasswordTwice"/>). The eye shows both as plain text, and hides both again.</summary>
internal sealed class PasswordPair
{
    private readonly PasswordBox _a, _b;
    private readonly TextBox _aShown, _bShown;
    private readonly string _what;
    private readonly int _min, _max;
    private readonly bool _emptyOk;
    private bool _shown;

    /// <summary>The password with its eye (the first row's field).</summary>
    public Grid First { get; }
    /// <summary>The same typed again (the second row's field).</summary>
    public Grid Again { get; }
    /// <summary>Whether the two match, in words (under the second row).</summary>
    public TextBlock Status { get; }
    /// <summary>Whenever either box changes.</summary>
    public event Action? Changed;

    public PasswordPair(string what, int min, int max, bool emptyOk)
    {
        _what = what; _min = min; _max = max; _emptyOk = emptyOk;
        var app = Application.Current;
        Style secret = (Style)app.FindResource("SecretField"), field = (Style)app.FindResource("Field");
        _a = new PasswordBox { Style = secret, MaxLength = max };
        _b = new PasswordBox { Style = secret, MaxLength = max };
        _aShown = new TextBox { Style = field, MaxLength = max, Visibility = Visibility.Collapsed };
        _bShown = new TextBox { Style = field, MaxLength = max, Visibility = Visibility.Collapsed };
        AutomationProperties.SetName(_a, what);
        AutomationProperties.SetName(_aShown, what);
        AutomationProperties.SetName(_b, what + " again");
        AutomationProperties.SetName(_bShown, what + " again");
        _a.PasswordChanged += (_, _) => Tell();
        _b.PasswordChanged += (_, _) => Tell();
        _aShown.TextChanged += (_, _) => Tell();
        _bShown.TextChanged += (_, _) => Tell();

        First = new Grid();
        First.ColumnDefinitions.Add(new ColumnDefinition());
        First.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        First.Children.Add(_a);
        First.Children.Add(_aShown);
        var eye = new Button { Style = (Style)app.FindResource("IconButton"), Margin = new Thickness(6, 0, 0, 0), ToolTip = "Show or hide the password",
            Content = new TextBlock { Text = "\uE7B3", FontFamily = (FontFamily)app.FindResource("IconFont") } };
        AutomationProperties.SetName(eye, "Show the " + what);
        eye.Click += (_, _) => Show(!_shown);
        Grid.SetColumn(eye, 1);
        First.Children.Add(eye);

        Again = new Grid();
        Again.ColumnDefinitions.Add(new ColumnDefinition());
        Again.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Again.Children.Add(_b);
        Again.Children.Add(_bShown);
        // the eye's width kept free, so both boxes line up
        var pad = new Border { Width = 38, Margin = new Thickness(6, 0, 0, 0) };
        Grid.SetColumn(pad, 1);
        Again.Children.Add(pad);

        Status = new TextBlock { FontSize = 11.5, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 2, 0, 4) };
        Tell();
    }

    /// <summary>The password, from whichever box shows it.</summary>
    public string Password => _shown ? _aShown.Text : _a.Password;
    /// <summary>The same typed again.</summary>
    public string Repeat => _shown ? _bShown.Text : _b.Password;
    /// <summary>What stops it, in words - null when it may go on.</summary>
    public string? Problem => PasswordTwice.Problem(Password, Repeat, _what, _min, _max, _emptyOk);
    public bool IsOk => Problem is null;

    private void Show(bool on)
    {
        if (on == _shown) return;
        if (on) { _aShown.Text = _a.Password; _bShown.Text = _b.Password; }
        else { _a.Password = _aShown.Text; _b.Password = _bShown.Text; _aShown.Clear(); _bShown.Clear(); }
        _shown = on;
        _a.Visibility = _b.Visibility = on ? Visibility.Collapsed : Visibility.Visible;
        _aShown.Visibility = _bShown.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
        Tell();
    }

    private void Tell()
    {
        var (words, ok) = PasswordTwice.Status(Password, Repeat, _what, _min, _max, _emptyOk);
        Status.Text = words;
        Status.Visibility = words.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        Status.Foreground = (Brush)Application.Current.FindResource(ok ? "OkBrush" : "WarnBrush");
        Changed?.Invoke();
    }

    /// <summary>Both boxes emptied (the window closes, or the form is drawn anew).</summary>
    public void Clear()
    {
        _a.Clear(); _b.Clear(); _aShown.Clear(); _bShown.Clear();
        Show(false);
    }

    /// <summary>The fields taken out of the panel they were last put in (a step drawn again).</summary>
    public void Detach()
    {
        foreach (var e in new FrameworkElement[] { First, Again, Status })
            if (e.Parent is Panel p) p.Children.Remove(e);
    }
}
