using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using ZigmonNotifier.Core;
using ZigmonNotifier.Views;

namespace ZigmonNotifier;

// ---- (ZIGMon 5.90) the gateways' audio: the siren, stop, a sound on every output, listening live -------------
internal sealed partial class AppController
{
    private AudioPermissions _audio = AudioPermissions.None;
    private LivePlayer? _live;

    public AudioPermissions Audio => _audio;
    /// <summary>The sounds and gateways as ZIGMon last listed them (empty until the Audio menu is opened).</summary>
    public AudioList? AudioLibrary { get; private set; }
    public bool SirenOn { get; private set; }
    /// <summary>The gateway listened to now, or null.</summary>
    public string? ListeningTo => _live?.Gateway;

    private void SetAudioPermissions(AudioPermissions p)
    {
        _audio = p;
        if (!p.Listen) StopListening(quiet: true);
        if (!p.Any) AudioLibrary = null;
    }

    /// <summary>Reads the sounds and gateways again (when the key may use them).</summary>
    public async Task<AudioList?> RefreshAudioAsync()
    {
        var client = _client;
        if (client is null || _audio.LockedReason() is not null) return null;
        try
        {
            var list = await client.GetAudioAsync(CancellationToken.None);
            AudioLibrary = list;
            SirenOn = list.Siren;
            return list;
        }
        catch (Exception e) when (e is ZigmonException or System.Net.Http.HttpRequestException)
        {
            return AudioLibrary;
        }
    }

    private async void AudioDo(Func<ZigmonClient, Task<AudioResult>> act, string title)
    {
        var client = _client;
        if (client is null) return;
        try
        {
            var r = await act(client);
            if (!r.Ok) NoticeWindow.ShowInfo("Audio", title, r.Message);
            else SirenOn = r.Siren;
        }
        catch (Exception e) when (e is ZigmonException or System.Net.Http.HttpRequestException)
        {
            NoticeWindow.ShowInfo("Audio", title, e.Message);
        }
    }

    public void PlaySound(string sound, string name) =>
        AudioDo(c => c.PlaySoundAsync(sound, null, CancellationToken.None), "\u201c" + name + "\u201d not played");

    public void StopSound() => AudioDo(c => c.StopSoundAsync(CancellationToken.None), "The sound was not stopped");

    public void Siren(bool on) => AudioDo(c => c.SirenAsync(on, CancellationToken.None), on ? "The siren did not sound" : "The siren was not stopped");

    public void ListenLive(string gateway)
    {
        var client = _client;
        if (client is null || !_audio.Listen) return;
        StopListening(quiet: true);
        var live = new LivePlayer(client, gateway);
        live.Ended += why => Application.Current?.Dispatcher.BeginInvoke(() =>
        {
            if (ReferenceEquals(_live, live)) { _live = null; NoticeWindow.ShowInfo("Audio", "Listening stopped", why); }
        });
        _live = live;
        live.Start();
    }

    public void StopListening(bool quiet = false)
    {
        var live = _live;
        _live = null;
        if (live is null) return;
        live.Stop();
        var client = _client;
        if (client is not null) _ = client.StopListeningAsync(live.Gateway, CancellationToken.None);
    }
}
