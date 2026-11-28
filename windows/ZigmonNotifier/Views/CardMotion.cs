using System;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Animation;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.4.1) How a card of the alert stack comes, moves and goes - one code for the alert cards
/// (AlertWindow) and the SMS cards (SmsWindow), so both follow the Alert window settings the same
/// way. Where the stack is (the "Show alerts on" monitor) is AlertManager's; when a card closes by
/// itself is <see cref="Core.AutoCloseClock"/>'s.
/// </summary>
internal static class CardMotion
{
    /// <summary>Slides in from the right at its place, taking the keyboard only when asked to.</summary>
    public static void SlideIn(Window w, UIElement root, double left, double top, bool takeFocus)
    {
        w.Left = left + 56;
        w.Top = top;
        w.ShowActivated = takeFocus;
        w.Show();
        w.Left = left + 56; // again, in the units of the monitor it is now on
        w.Top = top;
        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        w.BeginAnimation(Window.LeftProperty, new DoubleAnimation(left, TimeSpan.FromMilliseconds(320)) { EasingFunction = ease });
        root.BeginAnimation(UIElement.OpacityProperty, new DoubleAnimation(1, TimeSpan.FromMilliseconds(220)));
    }

    /// <summary>To its new place in the stack (straight there before it is shown).</summary>
    public static void MoveTo(Window w, bool shown, double left, double top)
    {
        if (!shown)
        {
            w.Left = left;
            w.Top = top;
            return;
        }
        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        if (Math.Abs(w.Top - top) > 0.5)
            w.BeginAnimation(Window.TopProperty, new DoubleAnimation(top, TimeSpan.FromMilliseconds(260)) { EasingFunction = ease });
    }

    /// <summary>Fades out to the right, then closes.</summary>
    public static void SlideOut(Window w, UIElement root)
    {
        var fade = new DoubleAnimation(0, TimeSpan.FromMilliseconds(170));
        fade.Completed += (_, _) => w.Close();
        w.BeginAnimation(Window.LeftProperty, new DoubleAnimation(w.Left + 40, TimeSpan.FromMilliseconds(170)));
        root.BeginAnimation(UIElement.OpacityProperty, fade);
    }

    /// <summary>The ring around the icon or avatar pulses twice.</summary>
    public static void Pulse(UIElement ring, ScaleTransform scale, double to)
    {
        var grow = new DoubleAnimation(1, to, TimeSpan.FromMilliseconds(900))
        {
            EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut },
            RepeatBehavior = new RepeatBehavior(2),
        };
        var fade = new DoubleAnimation(0.9, 0, TimeSpan.FromMilliseconds(900)) { RepeatBehavior = new RepeatBehavior(2) };
        scale.BeginAnimation(ScaleTransform.ScaleXProperty, grow);
        scale.BeginAnimation(ScaleTransform.ScaleYProperty, grow);
        ring.BeginAnimation(UIElement.OpacityProperty, fade);
    }
}
