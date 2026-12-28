namespace ZigmonNotifier.Core;

/// <summary>(1.13.3) Every new password is typed twice (the user's rule, everywhere it is set: the SD card's Wi-Fi and admin
/// passwords, an ESP's Wi-Fi and admin passwords). One check for all of them: what the two boxes say, in words, or null when
/// it may go on. An empty password where empty is allowed (an open network, "the gateway asks at its first visit", "keeps
/// the one it has") needs no repeat.</summary>
public static class PasswordTwice
{
    /// <param name="first">the password</param>
    /// <param name="again">the same typed again</param>
    /// <param name="what">its name in the words, e.g. "Wi-Fi password"</param>
    /// <param name="min">its least length (0: any)</param>
    /// <param name="max">its greatest length</param>
    /// <param name="emptyOk">whether no password at all is allowed here</param>
    public static string? Problem(string? first, string? again, string what, int min, int max, bool emptyOk)
    {
        first ??= ""; again ??= "";
        if (first.Length == 0)
            return again.Length > 0 ? "The " + what + " is empty but typed again" : emptyOk ? null : "Type the " + what;
        if (min > 0 && first.Length < min) return "The " + what + " has at least " + min + " characters";
        if (first.Length > max) return "The " + what + " has at most " + max + " characters";
        if (again.Length == 0) return "Type the " + what + " again";
        if (first != again) return "The two " + what + "s differ";
        return null;
    }

    /// <summary>The line under the two boxes: "" while nothing is typed, else the problem or that they match.</summary>
    public static (string Words, bool Ok) Status(string? first, string? again, string what, int min, int max, bool emptyOk)
    {
        if ((first ?? "").Length == 0 && (again ?? "").Length == 0) return ("", emptyOk);
        string? p = Problem(first, again, what, min, max, emptyOk);
        return p is null ? ("The two match", true) : (p, false);
    }
}
