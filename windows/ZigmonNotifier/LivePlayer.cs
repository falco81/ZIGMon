using System;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;

namespace ZigmonNotifier;

/// <summary>
/// (ZIGMon 5.90) Listening live: what a gateway hears, long-polled from ZIGMon (audio-live) into an
/// <see cref="AudioLiveBuffer"/> and played through the default output with winmm's waveOut - 16 kHz mono, a few
/// fifths of a second behind. Nothing is written to disk. Stop() ends the poll and closes the output; ZIGMon stops the
/// gateway's capture when asked (or by itself 20 s after the app stops asking).
/// </summary>
internal sealed class LivePlayer : IDisposable
{
    private const int BlockBytes = AudioLiveBuffer.Rate * 2 / 5;   // 200 ms
    private const int Blocks = 3;
    private readonly ZigmonClient _client;
    private readonly AudioLiveBuffer _buffer = new();
    private readonly CancellationTokenSource _stop = new();
    public string Gateway { get; }
    public double? Level { get; private set; }
    public event Action<string>? Ended;

    public LivePlayer(ZigmonClient client, string gateway)
    {
        _client = client;
        Gateway = gateway;
    }

    public void Start()
    {
        _ = Task.Run(PollAsync);
        var t = new Thread(Play) { IsBackground = true, Name = "zigmon-live" };
        t.Start();
    }

    private async Task PollAsync()
    {
        long after = 0;
        int fails = 0;
        while (!_stop.IsCancellationRequested)
        {
            try
            {
                var b = await _client.GetAudioLiveAsync(Gateway, after, _stop.Token).ConfigureAwait(false);
                if (b.Idle) { Ended?.Invoke("The gateway stopped sending."); return; }
                foreach (var c in b.Chunks) _buffer.Add(c);
                after = Math.Max(after, b.N);
                Level = b.Level;
                fails = 0;
            }
            catch (OperationCanceledException) { return; }
            catch (Exception e) when (e is ZigmonException or System.Net.Http.HttpRequestException or System.IO.IOException)
            {
                if (++fails >= 5) { Ended?.Invoke("ZIGMon did not answer: " + e.Message); return; }
                try { await Task.Delay(1500, _stop.Token).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
            }
        }
    }

    // ---- waveOut ----
    [StructLayout(LayoutKind.Sequential)]
    private struct WAVEFORMATEX { public ushort wFormatTag, nChannels; public uint nSamplesPerSec, nAvgBytesPerSec; public ushort nBlockAlign, wBitsPerSample, cbSize; }

    [StructLayout(LayoutKind.Sequential)]
    private struct WAVEHDR { public IntPtr lpData; public uint dwBufferLength, dwBytesRecorded; public IntPtr dwUser; public uint dwFlags, dwLoops; public IntPtr lpNext, reserved; }

    private const uint WHDR_DONE = 1;
    [DllImport("winmm.dll")] private static extern int waveOutOpen(out IntPtr h, int dev, ref WAVEFORMATEX f, IntPtr cb, IntPtr inst, int flags);
    [DllImport("winmm.dll")] private static extern int waveOutPrepareHeader(IntPtr h, IntPtr hdr, int size);
    [DllImport("winmm.dll")] private static extern int waveOutUnprepareHeader(IntPtr h, IntPtr hdr, int size);
    [DllImport("winmm.dll")] private static extern int waveOutWrite(IntPtr h, IntPtr hdr, int size);
    [DllImport("winmm.dll")] private static extern int waveOutReset(IntPtr h);
    [DllImport("winmm.dll")] private static extern int waveOutClose(IntPtr h);

    private void Play()
    {
        var fmt = new WAVEFORMATEX { wFormatTag = 1, nChannels = 1, nSamplesPerSec = AudioLiveBuffer.Rate, nAvgBytesPerSec = AudioLiveBuffer.Rate * 2,
                                     nBlockAlign = 2, wBitsPerSample = 16, cbSize = 0 };
        if (waveOutOpen(out var h, -1, ref fmt, IntPtr.Zero, IntPtr.Zero, 0) != 0) { Ended?.Invoke("This computer has no sound output."); return; }
        int hs = Marshal.SizeOf<WAVEHDR>();
        var hdrs = new IntPtr[Blocks];
        var data = new IntPtr[Blocks];
        try
        {
            for (int i = 0; i < Blocks; i++)
            {
                data[i] = Marshal.AllocHGlobal(BlockBytes);
                hdrs[i] = Marshal.AllocHGlobal(hs);
                Marshal.StructureToPtr(new WAVEHDR { lpData = data[i], dwBufferLength = BlockBytes, dwFlags = WHDR_DONE }, hdrs[i], false);
            }
            // a little to start with, so the first gaps of the network are covered
            while (!_stop.IsCancellationRequested && _buffer.BufferedMs < 400) Thread.Sleep(20);
            while (!_stop.IsCancellationRequested)
            {
                bool wrote = false;
                for (int i = 0; i < Blocks; i++)
                {
                    var hdr = Marshal.PtrToStructure<WAVEHDR>(hdrs[i]);
                    if ((hdr.dwFlags & WHDR_DONE) == 0) continue;
                    waveOutUnprepareHeader(h, hdrs[i], hs);
                    var block = _buffer.Take(BlockBytes);
                    Marshal.Copy(block, 0, data[i], BlockBytes);
                    Marshal.StructureToPtr(new WAVEHDR { lpData = data[i], dwBufferLength = BlockBytes }, hdrs[i], false);
                    waveOutPrepareHeader(h, hdrs[i], hs);
                    waveOutWrite(h, hdrs[i], hs);
                    wrote = true;
                }
                if (!wrote) Thread.Sleep(15);
            }
        }
        finally
        {
            waveOutReset(h);
            for (int i = 0; i < Blocks; i++)
            {
                if (hdrs[i] != IntPtr.Zero) { waveOutUnprepareHeader(h, hdrs[i], hs); Marshal.FreeHGlobal(hdrs[i]); }
                if (data[i] != IntPtr.Zero) Marshal.FreeHGlobal(data[i]);
            }
            waveOutClose(h);
        }
    }

    public void Stop() { try { _stop.Cancel(); } catch (ObjectDisposedException) { } }

    public void Dispose() { Stop(); }
}
