using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using Microsoft.Win32;
using ZigmonNotifier.Core;

namespace ZigmonNotifier;

/// <summary>
/// (1.4.7) How a Stream Deck key on this computer reaches the app - and nothing from anywhere else can:
/// <list type="bullet">
/// <item>The plugin launches <c>zigmon-notifier://toggle/&lt;topic&gt;</c> (or <c>…/tv?id=…</c>). The scheme is registered for
/// this Windows user only (HKCU\Software\Classes\zigmon-notifier), and only while ZIGMon allows this key a topic window or
/// the TV remote - otherwise it is removed again. Windows starts a second ZigmonNotifier.exe with <c>--deck "&lt;uri&gt;"</c>.</item>
/// <item>That copy reads the URI with <see cref="DeckUri.Parse"/> - fixed names and a TV id of a fixed shape, nothing else -
/// and only sets a named event of this Windows session (<c>Local\…</c>): one per topic, one for "a TV" (its id written
/// first to a file of this user, read and checked again by the running copy). Then it exits.</item>
/// <item>The running copy waits on those events (no thread spins, nothing listens on any port) and toggles the window.</item>
/// <item>Back to the plugin, for its keys' small "open" mark: %LOCALAPPDATA%\ZIGMon Notifier\deck-open.json, the topics and
/// TV ids whose windows are open - names only.</item>
/// </list>
/// </summary>
internal sealed class DeckBridge : IDisposable
{
    public const string ClassesKey = @"Software\Classes\" + DeckUri.Scheme;
    private const string EventPrefix = @"Local\ZIGMonNotifier.Deck.";
    private const string TvFile = "deck-tv.txt";

    private readonly List<(EventWaitHandle Event, RegisteredWaitHandle Wait)> _waits = new();

    public static string Folder => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "ZIGMon Notifier");

    private static string EventName(string view) => EventPrefix + view + ".v1";

    /// <summary>The running copy: one wait per topic and one for a TV; <paramref name="ask"/> is called on a pool thread.</summary>
    public DeckBridge(Action<DeckRequest> ask)
    {
        foreach (var view in TopicNames.All.Append(DeckRequest.Tv))
        {
            try
            {
                var ev = new EventWaitHandle(false, EventResetMode.AutoReset, EventName(view));
                string v = view;
                var wait = ThreadPool.RegisterWaitForSingleObject(ev, (_, _) =>
                {
                    if (v != DeckRequest.Tv)
                    {
                        ask(new DeckRequest(v, null));
                        return;
                    }
                    // the TV's id: read from the file and checked again here - a file of this user, but checked all the same
                    string? id = ReadTvId();
                    if (id is not null) ask(new DeckRequest(DeckRequest.Tv, id));
                }, null, Timeout.Infinite, false);
                _waits.Add((ev, wait));
            }
            catch (Exception ex)
            {
                AppController.Log("deck event " + view + ": " + ex.GetType().Name);
            }
        }
    }

    /// <summary>A second copy: hands the request to the running one. False when none is waiting (then this copy starts).</summary>
    public static bool Forward(DeckRequest r)
    {
        try
        {
            if (r.IsTv && r.TvId is { } id)
            {
                Directory.CreateDirectory(Folder);
                File.WriteAllText(Path.Combine(Folder, TvFile), id, Encoding.ASCII);
            }
            using var ev = EventWaitHandle.OpenExisting(EventName(r.View));
            return ev.Set();
        }
        catch (Exception)
        {
            return false;
        }
    }

    private static string? ReadTvId()
    {
        try
        {
            var f = new FileInfo(Path.Combine(Folder, TvFile));
            if (!f.Exists || f.Length > 64) return null;
            string id = File.ReadAllText(f.FullName, Encoding.ASCII).Trim();
            return RemoteIds.IsValid(id) ? id : null;
        }
        catch (Exception)
        {
            return null;
        }
    }

    /// <summary>Tells the plugin which windows are open now (a small file it watches; a failure costs only the mark).</summary>
    public static void WriteOpen(IEnumerable<string> topics, IEnumerable<string> tvIds)
    {
        try
        {
            Directory.CreateDirectory(Folder);
            string path = Path.Combine(Folder, DeckOpenFile.FileName), tmp = path + ".tmp";
            File.WriteAllText(tmp, DeckOpenFile.Write(topics, tvIds), Encoding.UTF8);
            File.Move(tmp, path, true);
        }
        catch (Exception ex)
        {
            AppController.Log("deck-open: " + ex.GetType().Name);
        }
    }

    /// <summary>The scheme registered (to this exe, for this user) while a deck feature is allowed; removed when none is.</summary>
    public static void Register(bool wanted)
    {
        try
        {
            string? exe = SelfUpdate.ExePath;
            if (wanted && exe is not null)
            {
                string command = "\"" + exe + "\" --deck \"%1\"";
                using var k = Registry.CurrentUser.CreateSubKey(ClassesKey, true);
                if (k.GetValue("") as string != "URL:ZIGMon Notifier") k.SetValue("", "URL:ZIGMon Notifier");
                if (k.GetValue("URL Protocol") is null) k.SetValue("URL Protocol", "");
                using var c = Registry.CurrentUser.CreateSubKey(ClassesKey + @"\shell\open\command", true);
                if (c.GetValue("") as string != command) c.SetValue("", command);
            }
            else if (!wanted)
            {
                using var k = Registry.CurrentUser.OpenSubKey(ClassesKey, false);
                if (k is not null) Registry.CurrentUser.DeleteSubKeyTree(ClassesKey, false);
                if (File.Exists(Path.Combine(Folder, DeckOpenFile.FileName))) WriteOpen(Array.Empty<string>(), Array.Empty<string>());
            }
        }
        catch (Exception ex)
        {
            AppController.Log("deck scheme: " + ex.GetType().Name);
        }
    }

    public void Dispose()
    {
        foreach (var (ev, wait) in _waits)
        {
            wait.Unregister(null);
            ev.Dispose();
        }
        _waits.Clear();
    }
}
