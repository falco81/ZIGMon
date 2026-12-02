using System;
using System.Collections.Concurrent;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>(1.7.0, ZIGMon 5.67) The key rotated when ZIGMon asks, and a permission changed in ZIGMon seen at once.</summary>
public class KeyRotationTests
{
    private static async Task Until(Func<bool> condition, int ms = 5000)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (!condition())
        {
            if (sw.ElapsedMilliseconds > ms) throw new TimeoutException("condition not met");
            await Task.Delay(10);
        }
    }

    [Fact]
    public void AGeneratedKeyHasZigmonsShapeAndIsNewEachTime()
    {
        var a = NotifierKey.Generate();
        var b = NotifierKey.Generate();
        Assert.False(a.SameAs(b));
        Assert.Matches("^notifier key …[A-Za-z0-9_-]{2}$", a.ToString());
        Assert.True(NotifierKey.TryParse(a.Reveal(), out var parsed, out _));
        Assert.True(parsed!.SameAs(a));
        Assert.Matches("^zmn_[A-Za-z0-9_-]{40}$", a.Reveal());
    }

    [Fact]
    public async Task TheNewKeyTravelsOnlyInItsHeaderAndTheOldOneIsUsedUntilSwapped()
    {
        var fake = new FakeZigmon();
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var next = NotifierKey.Generate();
        Assert.True(await client.RotateAsync(next, CancellationToken.None));
        var seen = fake.Requests.Last();
        Assert.Equal(FakeZigmon.GoodKey, seen.Headers[AppInfo.KeyHeader]);
        Assert.Equal(next.Reveal(), seen.Headers[AppInfo.NextKeyHeader]);
        Assert.DoesNotContain(next.Reveal(), seen.Uri.ToString());
        // the old key still works until the new one is used
        await client.HelloAsync(CancellationToken.None);
        Assert.Equal(FakeZigmon.GoodKey, fake.Key);
        client.UseKey(next);
        await client.HelloAsync(CancellationToken.None);
        Assert.Equal(next.Reveal(), fake.Key);
        Assert.Equal(next.Reveal(), fake.Requests.Last().Headers[AppInfo.KeyHeader]);
        Assert.False(fake.Requests.Last().Headers.ContainsKey(AppInfo.NextKeyHeader));
        Assert.Equal("1", fake.Requests.Last().Headers[AppInfo.RotateHeader]);
    }

    [Fact]
    public async Task ARefusedNewKeyIsAnExceptionWithItsStatusAndNoKeyInIt()
    {
        var fake = new FakeZigmon { RotateStatus = 409 };
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var next = NotifierKey.Generate();
        var ex = await Assert.ThrowsAnyAsync<ZigmonException>(() => client.RotateAsync(next, CancellationToken.None));
        Assert.Equal(409, ex.Status);
        Assert.DoesNotContain(next.Reveal(), ex.Message);
        Assert.DoesNotContain(FakeZigmon.GoodKey, ex.Message);
    }

    [Fact]
    public async Task TheServiceRotatesWhenHelloSaysDueAndCarriesOn()
    {
        var fake = new FakeZigmon { Rotate = (30, true), Perms = "abc123" };
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var service = new NotifierService(client, _ => { });
        int asked = 0;
        NotifierKey? made = null;
        service.Rotate = async ct =>
        {
            Interlocked.Increment(ref asked);
            made = NotifierKey.Generate();
            if (!await client.RotateAsync(made, ct)) return false;
            client.UseKey(made);
            return true;
        };
        using var cts = new CancellationTokenSource();
        var run = service.RunAsync(cts.Token);
        await Until(() => made is not null && fake.Key == made.Reveal() && service.Status.State == ConnectionState.Connected);
        Assert.Equal(1, asked);
        Assert.False(fake.Rotate!.Value.Due);
        // events still arrive, with the new key
        fake.Push("0x00158d0001a2b3c4", "PIR-Chodba", "motion", true, "motion");
        await Until(() => service.Sensors.Any(s => s.Id == "0x00158d0001a2b3c4" && s.Active == true));
        cts.Cancel();
        await run;
    }

    [Fact]
    public async Task ARotationThatFailsIsNotTriedAgainAtOnceAndNothingStops()
    {
        var fake = new FakeZigmon { Rotate = (30, true), RotateStatus = 409 };
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var service = new NotifierService(client, _ => { });
        int asked = 0;
        service.Rotate = async ct =>
        {
            Interlocked.Increment(ref asked);
            try { return await client.RotateAsync(NotifierKey.Generate(), ct); }
            catch (ZigmonException) { return false; }
        };
        using var cts = new CancellationTokenSource();
        var run = service.RunAsync(cts.Token);
        await Until(() => service.Status.State == ConnectionState.Connected && asked == 1);
        fake.Push("0x00158d0001a2b3c4", "PIR-Chodba", "motion", true, "motion");
        await Until(() => service.Sensors.Any(s => s.Id == "0x00158d0001a2b3c4" && s.Active == true));
        Assert.Equal(1, asked);
        Assert.Equal(FakeZigmon.GoodKey, fake.Key);
        cts.Cancel();
        await run;
    }

    [Fact]
    public async Task APermissionChangedInZigmonIsSeenAtOnce()
    {
        var fake = new FakeZigmon { Perms = "aaaa", Hold = TimeSpan.FromSeconds(20) };
        using var client = new ZigmonClient(K.Address, K.Good, fake);
        var service = new NotifierService(client, _ => { });
        var changed = new ConcurrentQueue<HelloInfo>();
        service.PermissionsChanged += h => changed.Enqueue(h);
        using var cts = new CancellationTokenSource();
        var run = service.RunAsync(cts.Token);
        await Until(() => service.Status.State == ConnectionState.Connected);
        await Task.Delay(200);
        Assert.Contains(fake.Requests, r => r.Uri.Query.Contains("perms=aaaa", StringComparison.Ordinal));
        fake.Perms = "bbbb";
        fake.Push("0x00158d0001a2b3c4", "PIR-Chodba", "motion", false, "clear"); // wakes the held wait, as ZIGMon does
        await Until(() => changed.Count >= 1, 3000);
        Assert.Equal("bbbb", changed.First().Perms);
        cts.Cancel();
        await run;
    }

    [Fact]
    public void TheNewKeyIsKeptEncryptedAndGoesWhenAKeyIsStored()
    {
        var p = new FakeProtector();
        var s = new NotifierSettings();
        KeyVault.Store(s, K.Good, p);
        var next = NotifierKey.Generate();
        KeyVault.StoreNext(s, next, p);
        Assert.DoesNotContain(next.Reveal(), s.ProtectedNextKey!);
        Assert.True(KeyVault.TryLoadNext(s, p)!.SameAs(next));
        KeyVault.Store(s, next, p);
        Assert.Null(s.ProtectedNextKey);
        Assert.True(KeyVault.TryLoad(s, p)!.SameAs(next));
        KeyVault.StoreNext(s, NotifierKey.Generate(), p);
        KeyVault.Forget(s);
        Assert.Null(s.ProtectedNextKey);
    }
}
