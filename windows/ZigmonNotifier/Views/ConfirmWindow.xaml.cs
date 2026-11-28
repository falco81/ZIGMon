using System;
using System.Windows;
using System.Windows.Input;
using System.Windows.Threading;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.1) Asks before something is deleted, in the app's style (not Windows' grey message box).
/// Cancel has the keyboard first; Esc cancels.
/// </summary>
public partial class ConfirmWindow : Window
{
    private ConfirmWindow(string heading, string body, string action, string? note)
    {
        InitializeComponent();
        Ui.ApplyIcon(this);
        Heading.Text = heading;
        Body.Text = body;
        Body.Visibility = body.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        // (1.4.2) what it does not do: the Messages' note unless the caller has its own
        Note.Text = note ?? ZigmonNotifier.Core.SmsHiding.ServerNote;
        DeleteText.Text = action;
        Title = heading + " – ZIGMon Notifier";
        Loaded += (_, _) => Dispatcher.BeginInvoke(DispatcherPriority.Input, new Action(() => Keyboard.Focus(CancelButton)));
    }

    /// <summary>True when the user chose to delete.</summary>
    internal static bool Ask(Window owner, string heading, string body, string action = "_Delete", string? note = null)
    {
        var w = new ConfirmWindow(heading, body, action, note);
        if (owner.IsVisible) w.Owner = owner;
        else w.WindowStartupLocation = WindowStartupLocation.CenterScreen;
        return w.ShowDialog() == true;
    }

    private void OnDelete(object sender, RoutedEventArgs e) => DialogResult = true;

    private void OnCancel(object sender, RoutedEventArgs e) => DialogResult = false;

    private void OnDrag(object sender, MouseButtonEventArgs e)
    {
        if (e.ButtonState == MouseButtonState.Pressed && e.OriginalSource is not System.Windows.Controls.Primitives.ButtonBase) DragMove();
    }
}
