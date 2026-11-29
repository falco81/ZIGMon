using System;

namespace ZigmonNotifier.Core;

/// <summary>What keeps a card in the alert stack from closing by itself just now.</summary>
[Flags]
public enum CardHold
{
    None = 0,
    /// <summary>The mouse is over it: it is being read.</summary>
    MouseOver = 1,
    /// <summary>(SMS) the reply box is open with words in it.</summary>
    Typing = 2,
    /// <summary>(SMS) a reply is on its way.</summary>
    Sending = 4,
    /// <summary>Its right-click menu is open.</summary>
    MenuOpen = 8,
}

/// <summary>
/// (1.4.1) "Close by itself after" (Settings → Alerts → Pop-up window), for alert cards and SMS cards
/// alike. The time counts from the card's last news (shown, a new trigger, a new SMS joining it,
/// the reply box closed or typed in); anything that holds the card starts it again, so the card
/// gets the whole time once the mouse leaves or the reply is sent.
/// </summary>
public sealed class AutoCloseClock
{
    private DateTimeOffset _since;

    public AutoCloseClock(DateTimeOffset now) => _since = now;

    /// <summary>When the time started last.</summary>
    public DateTimeOffset Since => _since;

    /// <summary>Something new on the card: the whole time again.</summary>
    public void Restart(DateTimeOffset now) => _since = now;

    /// <summary>
    /// Whether the card should close now. <paramref name="afterSeconds"/> is the setting (0 = never);
    /// while anything holds the card, it does not close and the time starts again.
    /// </summary>
    public bool ShouldClose(DateTimeOffset now, int afterSeconds, CardHold hold)
    {
        if (afterSeconds <= 0) return false;
        if (hold != CardHold.None)
        {
            _since = now;
            return false;
        }
        return now - _since >= TimeSpan.FromSeconds(afterSeconds);
    }

    /// <summary>What holds an SMS card: the mouse, an answer being written (the box open with text in it), a send, its menu.</summary>
    public static CardHold SmsHold(bool mouseOver, bool replyOpen, string? replyText, bool sending, bool menuOpen)
    {
        var h = CardHold.None;
        if (mouseOver) h |= CardHold.MouseOver;
        if (replyOpen && !string.IsNullOrWhiteSpace(replyText)) h |= CardHold.Typing;
        if (sending) h |= CardHold.Sending;
        if (menuOpen) h |= CardHold.MenuOpen;
        return h;
    }

    /// <summary>
    /// (Settings → Alerts → SMS pop-ups) what the SMS pop-ups take from the Pop-up window settings: the
    /// same "close by itself", the same monitor, the same "bring to front".
    /// </summary>
    public static string SmsFollowsText(int closeSeconds, bool bringToFront)
    {
        string close = closeSeconds > 0
            ? "close by themselves after " + AlertChoices.CloseAfterText(AlertChoices.Snap(closeSeconds, AlertChoices.CloseAfter, 0))
              + " (never while you write or send a reply)"
            : "stay until dismissed";
        string front = bringToFront ? "come to the front with the keyboard" : "show on top without taking the keyboard";
        return "The pop-ups follow the Pop-up window settings above: they " + close + ", show on the same monitor, and " + front + ".";
    }

    /// <summary>What holds an alert card: the mouse, its menu.</summary>
    public static CardHold AlertHold(bool mouseOver, bool menuOpen = false) =>
        (mouseOver ? CardHold.MouseOver : CardHold.None) | (menuOpen ? CardHold.MenuOpen : CardHold.None);
}
