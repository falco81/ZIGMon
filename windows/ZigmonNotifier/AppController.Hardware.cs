using System;
using System.Collections.Generic;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using ZigmonNotifier.Core;
using ZigmonNotifier.Core.Esp;
using ZigmonNotifier.Views;

namespace ZigmonNotifier;

// ---- (1.12.1, ZIGMon 5.93.1) the hardware tools: the Raspberry Pi SD card writer, Flash an ESP, Set up over USB. Each needs
// its own switch on this computer's key in ZIGMon (Settings → Messages → Desktop app, "Devices"); ZIGMon refuses the roads
// without it too. A tool not allowed shows its row dimmed, and opening it says which switch an administrator turns on.
internal sealed partial class AppController
{
    private HardwarePermissions _hw = HardwarePermissions.None;
    public HardwarePermissions Hardware => _hw;

    private void SetHardwarePermissions(HardwarePermissions p) => _hw = p;

    /// <summary>Why a tool cannot be used now, or null when it may.</summary>
    public string? HardwareLockedReason(string tool)
    {
        if (!Settings.HasConnection || _client is null) return "Connect to ZIGMon first: it decides what this computer may do.";
        return tool switch
        {
            "sd" when !_hw.Sd => HardwarePermissions.Missing("Pi SD card"),
            "flash" when !_hw.Flash => HardwarePermissions.Missing("flash an ESP"),
            "usb" when !_hw.Usb => HardwarePermissions.Missing("set up over USB"),
            _ => null,
        };
    }

    private bool HardwareGate(string tool, string title)
    {
        string? why = HardwareLockedReason(tool);
        if (why is null) return true;
        NoticeWindow.ShowInfo(title, "Not allowed on this computer", why);
        return false;
    }

    private EspWindow? _espFlash, _espSetup;

    public void ShowEspFlash()
    {
        if (!HardwareGate("flash", "Flash an ESP")) return;
        if (_espFlash is null)
        {
            _espFlash = new EspWindow(this, EspWindow.Mode.Flash);
            _espFlash.Closed += (_, _) => _espFlash = null;
            _espFlash.Show();
        }
        Bring(_espFlash);
    }

    public void ShowEspSetup()
    {
        if (!HardwareGate("usb", "Set up over USB")) return;
        if (_espSetup is null)
        {
            _espSetup = new EspWindow(this, EspWindow.Mode.Setup);
            _espSetup.Closed += (_, _) => _espSetup = null;
            _espSetup.Show();
        }
        Bring(_espSetup);
    }

    // what the windows ask ZIGMon, each in words when it does not work
    private ZigmonClient NeedClient() => _client ?? throw new EspException("not connected to ZIGMon");

    private static async Task<T> Words<T>(Func<Task<T>> ask)
    {
        try { return await ask(); }
        catch (ZigmonException e) { throw new EspException(e.Message); }
        catch (HttpRequestException e) { throw new EspException("ZIGMon could not be reached: " + e.Message); }
        catch (TaskCanceledException) { throw new EspException("ZIGMon did not answer in time"); }
    }

    internal Task<FirmwareCatalog> FirmwareCatalogAsync(CancellationToken ct) => Words(() => NeedClient().GetFirmwareCatalogAsync(ct));
    internal Task<byte[]> FactoryImageAsync(FirmwareCatalog cat, FactoryBuild b, CancellationToken ct) => Words(() => NeedClient().GetFactoryImageAsync(cat, b, ct));
    internal Task<(byte[] Data, string Version, string Sha256)> SlzbOsAsync(string chip, CancellationToken ct) => Words(() => NeedClient().GetSlzbOsAsync(chip, ct));
    internal Task<IReadOnlyList<KnownGateway>> KnownGatewaysAsync(CancellationToken ct) => Words(() => NeedClient().GetKnownGatewaysAsync(ct));
    internal Task<(bool Ok, string Words, string Id)> PairGatewayAsync(string address, PairCode code, string name, CancellationToken ct) =>
        Words(() => NeedClient().PairGatewayAsync(address, code, name, ct));

    /// <summary>The dashboard's page for a gateway just paired (Settings → Devices), in the browser.</summary>
    internal void OpenGatewayInZigmon(string id) => OpenDashboard("#control/dev-devices" + (id.Length > 0 ? "/gw-" + id : ""));
}
