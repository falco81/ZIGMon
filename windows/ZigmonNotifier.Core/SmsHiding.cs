using System;
using System.Collections.Generic;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace ZigmonNotifier.Core;

/// <summary>
/// (1.4.1) What "Delete" in Messages hid on this computer, kept in settings.json. ZIGMon keeps its
/// SMS log; this app only stops showing a conversation up to a moment (so it comes back with the next
/// message), and single messages by their ids. Both are capped, the oldest going first. A conversation
/// is kept by a hash of its key (<see cref="SmsHiding.StoreKey"/>), so no phone number, name or text
/// is written to the file.
/// </summary>
public sealed class SmsHiddenSettings
{
    /// <summary>Hashed thread key (<see cref="SmsHiding.StoreKey"/>) → everything up to and including this moment is hidden.</summary>
    public Dictionary<string, DateTimeOffset> Threads { get; set; } = new(StringComparer.Ordinal);
    /// <summary>Single messages hidden, by id, the oldest first.</summary>
    public List<string> Messages { get; set; } = new();
}

/// <summary>How many conversations and messages "Show deleted" would bring back.</summary>
public sealed record SmsHiddenCount(int Conversations, int Messages)
{
    public bool Any => Conversations > 0 || Messages > 0;

    /// <summary>"2 conversations", "1 conversation, 3 messages", "1 message".</summary>
    public string Text
    {
        get
        {
            var parts = new List<string>();
            if (Conversations > 0) parts.Add(Conversations + (Conversations == 1 ? " conversation" : " conversations"));
            if (Messages > 0) parts.Add(Messages + (Messages == 1 ? " message" : " messages"));
            return string.Join(", ", parts);
        }
    }
}

/// <summary>Hiding conversations and messages on this computer (the pure part; the window asks it).</summary>
public static class SmsHiding
{
    public const int MaxThreads = 500;
    public const int MaxMessages = 2000;
    public const int MaxIdLength = 64;

    /// <summary>What every delete in Messages says it does (and does not do).</summary>
    public const string ServerNote =
        "Deletes it from this computer's Messages. ZIGMon keeps its SMS log; an administrator can clear it in ZIGMon.";

    /// <summary>What a conversation is known by, as <see cref="SmsMessage.ThreadKey"/> makes it.</summary>
    public static bool IsThreadKey(string? key)
    {
        if (string.IsNullOrEmpty(key) || key.Length > 40) return false;
        if (key.StartsWith("contact:", StringComparison.Ordinal)) return ContactIds.IsValid(key["contact:".Length..]);
        if (key.StartsWith("number:", StringComparison.Ordinal))
        {
            string n = key["number:".Length..];
            return n.Length > 0 && SmsNumbers.Key(n) == n;
        }
        return false;
    }

    /// <summary>What a conversation is kept under in settings.json: "h:" and 32 hex of a SHA-256 of its key, not the number.</summary>
    public static string StoreKey(string threadKey)
    {
        byte[] hash = SHA256.HashData(Encoding.UTF8.GetBytes("zigmon-notifier/sms-hidden/" + threadKey));
        return "h:" + Convert.ToHexString(hash, 0, 16).ToLowerInvariant();
    }

    /// <summary>Whether a key read from settings.json is one <see cref="StoreKey"/> makes.</summary>
    public static bool IsStoreKey(string? key)
    {
        if (key is null || key.Length != 34 || !key.StartsWith("h:", StringComparison.Ordinal)) return false;
        for (int i = 2; i < key.Length; i++)
            if (key[i] is not ((>= '0' and <= '9') or (>= 'a' and <= 'f'))) return false;
        return true;
    }

    /// <summary>A message's own id: ZIGMon's, never one the app made up for a message still being sent.</summary>
    public static bool CanHideById(SmsMessage m) =>
        m.Id.Length is > 0 and <= MaxIdLength && !m.Id.StartsWith("local-", StringComparison.Ordinal) && SafeText.Identifier(m.Id, MaxIdLength) == m.Id;

    /// <summary>
    /// The keys a message's conversation may be hidden under: its own, and its number's (a number
    /// that later became a contact keeps what was deleted before).
    /// </summary>
    private static IEnumerable<string> KeysOf(SmsMessage m)
    {
        yield return m.ThreadKey;
        string n = SmsNumbers.Key(m.Number);
        if (n.Length > 0 && m.ThreadKey != "number:" + n) yield return "number:" + n;
    }

    /// <summary>Whether the conversation was deleted up to (and including) this message's moment.</summary>
    public static bool HiddenByThread(SmsHiddenSettings h, SmsMessage m) =>
        KeysOf(m).Any(k => h.Threads.TryGetValue(StoreKey(k), out var upTo) && m.At <= upTo);

    public static bool HiddenById(SmsHiddenSettings h, SmsMessage m) => m.Id.Length > 0 && h.Messages.Contains(m.Id);

    public static bool IsHidden(SmsHiddenSettings h, SmsMessage m) => HiddenById(h, m) || HiddenByThread(h, m);

    /// <summary>The messages to show (all of them when <paramref name="showDeleted"/>).</summary>
    public static IReadOnlyList<SmsMessage> Visible(SmsHiddenSettings h, IEnumerable<SmsMessage> all, bool showDeleted = false) =>
        showDeleted ? all.ToList() : all.Where(m => !IsHidden(h, m)).ToList();

    /// <summary>
    /// Deletes a conversation here: everything in it up to its newest message is hidden, so the next
    /// message brings it back (with only that one). Returns false when there was nothing to hide.
    /// </summary>
    public static bool HideThread(SmsHiddenSettings h, SmsConversation c)
    {
        if (c.Messages.Count == 0) return false;
        var upTo = c.Messages.Max(m => m.At);
        var keys = new HashSet<string>(StringComparer.Ordinal) { c.Key };
        foreach (var m in c.Messages) foreach (var k in KeysOf(m)) keys.Add(k);
        bool changed = false;
        foreach (var k in keys.Where(IsThreadKey).Select(StoreKey))
        {
            if (h.Threads.TryGetValue(k, out var had) && had >= upTo) continue;
            h.Threads[k] = upTo;
            changed = true;
        }
        // the single ones in it are covered now
        var ids = c.Messages.Select(m => m.Id).Where(id => id.Length > 0).ToHashSet(StringComparer.Ordinal);
        if (h.Messages.RemoveAll(ids.Contains) > 0) changed = true;
        Cap(h);
        return changed;
    }

    /// <summary>Deletes one message here. False when it cannot be (no id of ZIGMon's yet) or already is.</summary>
    public static bool HideMessage(SmsHiddenSettings h, SmsMessage m)
    {
        if (!CanHideById(m) || IsHidden(h, m)) return false;
        h.Messages.Add(m.Id);
        Cap(h);
        return true;
    }

    /// <summary>Undoes a deleted conversation: its "up to" and its single hidden messages go.</summary>
    public static bool RestoreThread(SmsHiddenSettings h, SmsConversation c)
    {
        var keys = new HashSet<string>(StringComparer.Ordinal) { c.Key };
        foreach (var m in c.Messages) foreach (var k in KeysOf(m)) keys.Add(k);
        bool changed = false;
        foreach (var k in keys) changed |= h.Threads.Remove(StoreKey(k));
        var ids = c.Messages.Select(m => m.Id).Where(id => id.Length > 0).ToHashSet(StringComparer.Ordinal);
        changed |= h.Messages.RemoveAll(ids.Contains) > 0;
        return changed;
    }

    /// <summary>Undoes one deleted message (one hidden with its conversation comes back with the conversation).</summary>
    public static bool RestoreMessage(SmsHiddenSettings h, SmsMessage m) => m.Id.Length > 0 && h.Messages.Remove(m.Id);

    /// <summary>What is hidden among these messages: whole conversations, and single messages in the others.</summary>
    public static SmsHiddenCount Count(SmsHiddenSettings h, IReadOnlyList<SmsConversation> all)
    {
        int threads = 0, messages = 0;
        foreach (var c in all)
        {
            int hidden = c.Messages.Count(m => IsHidden(h, m));
            if (hidden == 0) continue;
            if (hidden == c.Messages.Count) threads++;
            else messages += hidden;
        }
        return new SmsHiddenCount(threads, messages);
    }

    /// <summary>Keeps the lists small: the most recently deleted conversations, the latest message ids.</summary>
    public static void Cap(SmsHiddenSettings h)
    {
        if (h.Threads.Count > MaxThreads)
        {
            var keep = h.Threads.OrderByDescending(kv => kv.Value).ThenBy(kv => kv.Key, StringComparer.Ordinal).Take(MaxThreads).ToList();
            h.Threads = keep.ToDictionary(kv => kv.Key, kv => kv.Value, StringComparer.Ordinal);
        }
        if (h.Messages.Count > MaxMessages) h.Messages.RemoveRange(0, h.Messages.Count - MaxMessages);
    }

    /// <summary>Puts what came from disk in order: valid keys and ids only, no duplicates, capped.</summary>
    public static SmsHiddenSettings Sanitize(SmsHiddenSettings? h)
    {
        var clean = new SmsHiddenSettings();
        if (h is null) return clean;
        foreach (var (k, v) in h.Threads ?? new())
            if (IsStoreKey(k) && v > DateTimeOffset.MinValue) clean.Threads[k] = v;
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var ids = new List<string>();
        // the latest of a duplicate counts: walk from the end
        foreach (var id in Enumerable.Reverse(h.Messages ?? new()))
        {
            string c = SafeText.Identifier(id, MaxIdLength);
            if (c.Length == 0 || c.StartsWith("local-", StringComparison.Ordinal) || !seen.Add(c)) continue;
            ids.Add(c);
        }
        ids.Reverse();
        clean.Messages = ids;
        Cap(clean);
        return clean;
    }
}
