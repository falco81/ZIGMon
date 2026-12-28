// (1.12.1) The gateway's serial console, as the web flasher talks to it after a flash and in Set up over USB (web/index.php
// flHello, flRun, flStatus, flScan, flApply, flPairNow): Enter until it shows "zgw> ", `status json` (gateway 1.7.3; an older
// gateway's `status` read as before), `wifi scan`, and one form applied as a checklist - hostname, name (capitals kept),
// admin password, Wi-Fi, the address - each typed and its answer checked, then `pair`: the code and the certificate's
// fingerprint go to ZIGMon, which checks that certificate at the gateway's address before it pairs. Passwords are typed to the
// ESP only and never written to the log.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core.Esp;

public sealed record LinkState(bool Used, bool Up, bool Connected, string Ssid, string Address, bool? Dhcp, string Ip, string Mask,
    string Gw, string Dns1, bool DnsManual, int? Rssi);

public sealed record GatewayStatus(string Fw, string Chip, string Board, string Id, string Name, string Hostname, string Ip,
    bool Password, bool Paired, string Zigmon, LinkState Wifi, LinkState Eth, long Uptime, string Fingerprint, bool Pending, bool Json);

public sealed record WifiNetwork(int Rssi, int Channel, bool Secure, string Ssid);

public sealed record PairCode(string Code, string Fingerprint, string Ip, string Host);

/// <summary>The gateway ZIGMon has for this id (GET devices/known): no address, no key.</summary>
public sealed record KnownGateway(string Id, string Name, string Fingerprint, string Fw);

public sealed class GatewayConsole
{
    private static readonly Regex Prompt = new("zgw> ", RegexOptions.CultureInvariant);
    private readonly ISerialLink _port;
    private readonly StringBuilder _con = new();
    private readonly byte[] _buf = new byte[4096];
    private readonly List<string> _secrets = new();
    private readonly Action<string> _log;

    public Action<int> Sleep { get; init; } = ms => System.Threading.Thread.Sleep(ms);

    public GatewayConsole(ISerialLink port, Action<string>? log = null)
    {
        _port = port ?? throw new ArgumentNullException(nameof(port));
        _log = log ?? (_ => { });
    }

    /// <summary>Everything read so far, with the passwords typed in it hidden.</summary>
    public string Text => Mask(_con.ToString());

    public string Mask(string t)
    {
        foreach (var s in _secrets.Where(x => x.Length > 0).OrderByDescending(x => x.Length)) t = t.Replace(s, "••••••", StringComparison.Ordinal);
        return t;
    }

    private void Pump(int ms)
    {
        int n = _port.Read(_buf, ms);
        if (n <= 0) return;
        string s = Encoding.UTF8.GetString(_buf, 0, n);
        _con.Append(s);
        if (_con.Length > 400_000) _con.Remove(0, _con.Length - 200_000);
        foreach (var line in Mask(s).Split('\n')) if (line.Trim().Length > 0) _log(line.TrimEnd('\r'));
    }

    public void Send(string text) => _port.Write(Encoding.UTF8.GetBytes(text));

    /// <summary>What came after <paramref name="from"/> once <paramref name="re"/> is in it; throws when it does not come in time.</summary>
    public string WaitFor(Regex re, int ms, int from)
    {
        long until = Environment.TickCount64 + ms;
        while (true)
        {
            string t = from < _con.Length ? _con.ToString(from, _con.Length - from) : "";
            if (re.IsMatch(t)) return t;
            if (Environment.TickCount64 >= until) throw new EspException("no answer from its console");
            Pump(100);
        }
    }

    /// <summary>Enter until it shows its prompt: a running gateway answers each one with "zgw> ".</summary>
    public void Hello(int ms)
    {
        int from = _con.Length;
        long until = Environment.TickCount64 + ms, next = 0;
        while (true)
        {
            if (Prompt.IsMatch(_con.ToString(from, _con.Length - from))) return;
            if (Environment.TickCount64 >= until) throw new EspException("no prompt from its console in " + ms / 1000 + " s");
            if (Environment.TickCount64 >= next) { Send("\r\n"); next = Environment.TickCount64 + 1500; }
            Pump(100);
        }
    }

    public string Cmd(string line, Regex until, int ms = 10000)
    {
        int from = _con.Length;
        Send(line + "\n");
        return WaitFor(until, ms, from);
    }

    /// <summary>A command run to its next prompt: the answer without the echo and the prompt.</summary>
    public string Run(string line, int ms = 10000)
    {
        string t = Cmd(line, Prompt, ms);
        bool echo = false;
        var keep = new List<string>();
        foreach (var l in t.Replace("\r", "").Split('\n'))
        {
            if (!echo && l.Trim() == line.Trim()) { echo = true; continue; }
            if (l.Contains("zgw> ", StringComparison.Ordinal)) continue;
            keep.Add(l);
        }
        return string.Join("\n", keep).Trim();
    }

    public static string LastLine(string t) => (t ?? "").Split('\n').Select(x => x.Trim()).LastOrDefault(x => x.Length > 0) ?? "";
    public static string Quote(string s) => "\"" + s.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
    public static bool IsIp(string? s) =>
        s != null && Regex.IsMatch(s, @"^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$") && s.Split('.').All(x => int.Parse(x, CultureInfo.InvariantCulture) <= 255);

    /// <summary>A hostname as typed or pasted, made one: lower case, spaces _ and . to -, nothing else outside a-z 0-9 -.</summary>
    public static string HostClean(string? v, bool typing = false)
    {
        v = Regex.Replace((v ?? "").ToLowerInvariant(), @"[\s_.]+", "-");
        v = Regex.Replace(v, "[^a-z0-9-]", "");
        v = Regex.Replace(v, "-{2,}", "-").TrimStart('-');
        if (!typing) v = v.TrimEnd('-');
        return v.Length > 32 ? v[..32] : v;
    }

    // ---- what it says ------------------------------------------------------------------------------------------------

    private static readonly Regex StatusDone = new(@"STATUS-JSON [^\n]*\n|ZIGMon\s+(?:paired|not paired)[^\n]*\n", RegexOptions.CultureInvariant);

    /// <summary>`status json` (asked again when it does not answer: a gateway that has just started can lose the first one).</summary>
    public GatewayStatus Status()
    {
        string t = "";
        for (int n = 3; ; n--)
        {
            try { t = Cmd("status json", StatusDone, n == 3 ? 9000 : 4000); break; }
            catch (EspException) when (n > 0) { Send("\r\n"); Sleep(600); }
        }
        var m = Regex.Match(t, "STATUS-JSON ([^\n]*)");
        if (m.Success)
        {
            try { return ParseJson(m.Groups[1].Value.Trim()); } catch (JsonException) { /* below */ }
        }
        return ParseOld(t);
    }

    internal static GatewayStatus ParseJson(string json)
    {
        using var doc = JsonDocument.Parse(json);
        var d = doc.RootElement;
        LinkState L(string k)
        {
            if (!d.TryGetProperty(k, out var o) || o.ValueKind != JsonValueKind.Object)
                return new LinkState(false, false, false, "", "", null, "", "", "", "", false, null);
            return new LinkState(B(o, "used"), B(o, "up"), B(o, "connected"), S(o, "ssid"), S(o, "address"),
                o.TryGetProperty("dhcp", out var dh) && dh.ValueKind is JsonValueKind.True or JsonValueKind.False ? dh.GetBoolean() : null,
                S(o, "ip"), S(o, "mask"), S(o, "gw"), S(o, "dns1"), B(o, "dns_manual"),
                o.TryGetProperty("rssi", out var r) && r.TryGetInt32(out int ri) ? ri : null);
        }
        return new GatewayStatus(S(d, "fw"), S(d, "chip"), S(d, "board"), S(d, "id"), S(d, "name"), S(d, "hostname"), S(d, "ip"),
            B(d, "password"), B(d, "paired"), S(d, "zigmon"), L("wifi"), L("eth"),
            d.TryGetProperty("uptime", out var u) && u.TryGetInt64(out long ul) ? ul : 0, Regex.Replace(S(d, "fingerprint"), "[^0-9A-Fa-f]", "").ToLowerInvariant(), B(d, "pending"), true);
    }

    internal static GatewayStatus ParseOld(string t)
    {
        string fw = "", chip = "", board = "", id = "", eth = "", wifi = "", ssid = "", host = "";
        var m = Regex.Match(t, @"ZIGMon Gateway (\S+)\s+\((\S+), board (\S+), id ([0-9a-f]+)");
        if (m.Success) { fw = m.Groups[1].Value; chip = m.Groups[2].Value; board = m.Groups[3].Value; id = m.Groups[4].Value; }
        m = Regex.Match(t, @"ethernet\s+IP (\d+\.\d+\.\d+\.\d+)"); if (m.Success) eth = m.Groups[1].Value;
        m = Regex.Match(t, "wifi\\s+\"([^\"]*)\"\\s+IP (\\d+\\.\\d+\\.\\d+\\.\\d+)"); if (m.Success) { ssid = m.Groups[1].Value; wifi = m.Groups[2].Value; }
        m = Regex.Match(t, "wifi\\s+\"([^\"]*)\"\\s+not connected"); if (m.Success) ssid = m.Groups[1].Value;
        bool pw = false;
        m = Regex.Match(t, @"web UI\s+https://([^/\s]+)/\s+\(password (set|NOT SET)");
        if (m.Success) { host = m.Groups[1].Value; pw = m.Groups[2].Value == "set"; }
        string ip = eth.Length > 0 ? eth : wifi;
        return new GatewayStatus(fw, chip, board, id, "", host.EndsWith(".local", StringComparison.Ordinal) ? host[..^6] : host, ip, pw,
            Regex.IsMatch(t, @"ZIGMon\s+paired"), "",
            new LinkState(true, wifi.Length > 0, wifi.Length > 0, ssid, wifi, true, wifi, "", "", "", false, null),
            new LinkState(eth.Length > 0, eth.Length > 0, eth.Length > 0, "", eth, true, eth, "", "", "", false, null), 0, "", false, false);
    }

    public static IReadOnlyList<WifiNetwork> ParseScan(string text)
    {
        var o = new List<WifiNetwork>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var l in (text ?? "").Split('\n'))
        {
            var m = Regex.Match(l.TrimEnd('\r'), @"^\s*(-?\d+) dBm\s+ch\s+(\d+)\s+(WPA|open)\s+(.*?)\s*$");
            if (!m.Success || m.Groups[4].Value.Length == 0 || !seen.Add(m.Groups[4].Value)) continue;
            o.Add(new WifiNetwork(int.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture), int.Parse(m.Groups[2].Value, CultureInfo.InvariantCulture),
                m.Groups[3].Value == "WPA", m.Groups[4].Value));
        }
        return o.OrderByDescending(x => x.Rssi).ToList();
    }

    public IReadOnlyList<WifiNetwork> Scan() =>
        ParseScan(Cmd("wifi scan", new Regex(@"no networks found|dBm[^\n]*\n[\s\S]*zgw> |scan[^\n]*(?:failed|busy)[^\n]*\n"), 25000));

    public static PairCode? ParsePair(string text)
    {
        string t = text ?? "", code = "", fp = "", ip = "", host = "";
        var m = Regex.Match(t, @"Pairing code:\s+(\d{6})"); if (m.Success) code = m.Groups[1].Value;
        m = Regex.Match(t, @"Fingerprint:\s+([0-9A-Fa-f: ]{64,})"); if (m.Success) fp = Regex.Replace(m.Groups[1].Value, "[^0-9A-Fa-f]", "").ToLowerInvariant();
        m = Regex.Match(t, @"Address:\s+(\S+)\s+or\s+(\S+)"); if (m.Success) { ip = m.Groups[1].Value; host = m.Groups[2].Value; }
        return code.Length > 0 && fp.Length == 64 ? new PairCode(code, fp, ip, host) : null;
    }

    public PairCode PairCode()
    {
        string t = Cmd("pair", new Regex(@"Address:[^\n]*\n|locked[^\n]*\n"), 9000);
        return ParsePair(t) ?? throw new EspException(t.Contains("locked", StringComparison.Ordinal) ? LastLine(t) : "the gateway gave no pairing code");
    }

    /// <summary>Its status until it has an address and a link that is up (Wi-Fi connected or the cable).</summary>
    public GatewayStatus WaitNet(int ms)
    {
        long until = Environment.TickCount64 + ms;
        while (true)
        {
            var s = Status();
            if (s.Ip.Length > 0 && !s.Pending && (s.Eth.Up || s.Wifi.Connected)) return s;
            if (Environment.TickCount64 >= until) throw new EspException("it has no address yet: check the Wi-Fi password, or the cable");
            Sleep(3000);
        }
    }

    public void SetPassword(string p1, string p2)
    {
        _secrets.Add(p1);
        if (p2 != p1) _secrets.Add(p2);
        Cmd("password", new Regex("New admin password: "), 6000);
        Cmd(p1, new Regex("Repeat it: |cancelled", RegexOptions.IgnoreCase), 6000);
        string t = Cmd(p2, new Regex("admin password set|differ|zgw> ", RegexOptions.IgnoreCase), 25000);
        if (!t.Contains("admin password set", StringComparison.Ordinal)) throw new EspException("the gateway did not take it: " + LastLine(Mask(t)));
    }

    public void HideSecret(string s) { if (!string.IsNullOrEmpty(s)) _secrets.Add(s); }

    private static string S(JsonElement o, string k) => o.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
    private static bool B(JsonElement o, string k) => o.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.True;
}

/// <summary>The set-up form, as the web flasher's (flFormInit): names, Wi-Fi, the address, the admin password, pairing.</summary>
public sealed class SetupForm
{
    public string Name { get; set; } = "";
    public string Host { get; set; } = "";
    public string Ssid { get; set; } = "";
    public bool Secure { get; set; } = true;
    public bool Hidden { get; set; }
    public string WifiPassword { get; set; } = "";
    /// <summary>(1.13.3) the Wi-Fi password typed again: every new password is typed twice</summary>
    public string WifiPassword2 { get; set; } = "";
    public bool OnEthernet { get; set; }
    public bool StaticIp { get; set; }
    public string Ip { get; set; } = "";
    public string Mask { get; set; } = "255.255.255.0";
    public string Gw { get; set; } = "";
    public string Dns { get; set; } = "";
    public bool ChangePassword { get; set; }
    public string Password1 { get; set; } = "";
    public string Password2 { get; set; } = "";
    public bool Pair { get; set; } = true;

    public static SetupForm From(GatewayStatus st, KnownGateway? known, bool fingerprintBad)
    {
        bool onEth = st.Eth.Used;
        var a = onEth ? st.Eth : st.Wifi;
        bool stat = a.Dhcp == false;
        string ip = stat ? a.Ip : st.Ip;
        return new SetupForm
        {
            Name = st.Name.Length > 0 ? st.Name : known?.Name ?? "",
            Host = GatewayConsole.HostClean(st.Hostname),
            Ssid = st.Wifi.Ssid,
            OnEthernet = onEth,
            StaticIp = stat,
            Ip = ip,
            Mask = stat ? a.Mask : "255.255.255.0",
            Gw = stat ? a.Gw : GatewayConsole.IsIp(ip) ? string.Join(".", ip.Split('.').Take(3)) + ".1" : "",
            Dns = stat && a.DnsManual ? a.Dns1 : "",
            ChangePassword = !st.Password,
            Pair = known == null || !st.Paired || fingerprintBad,
        };
    }
}

/// <summary>One step of Apply: its key, its words, what it does on the console.</summary>
public sealed record SetupTask(string Key, string Words, Action<GatewayConsole> Run);

public static class SetupPlan
{
    /// <summary>What is wrong with the form, in words; null when it may be applied (as flApply checks it).</summary>
    public static string? Problem(SetupForm f, GatewayStatus st)
    {
        if (f.Name.Length > 40) return "The name has at most 40 characters.";
        f.Host = GatewayConsole.HostClean(f.Host);
        if (f.Host.Length > 0 && !Regex.IsMatch(f.Host, "^[a-z0-9](?:[a-z0-9-]{0,30}[a-z0-9])?$"))
            return "The hostname: a-z, 0-9 and - (not at either end), up to 32 characters.";
        string ssid = f.Ssid.Trim();
        bool wifiChange = ssid.Length > 0 && (ssid != st.Wifi.Ssid || f.WifiPassword.Length > 0);
        if (wifiChange && f.WifiPassword.Length > 0 && (f.WifiPassword.Length < 8 || f.WifiPassword.Length > 63))
            return "A Wi-Fi (WPA) password has 8 to 63 characters.";
        if (PasswordTwice.Problem(f.WifiPassword, f.WifiPassword2, "Wi-Fi password", 8, 63, true) is { } twice) return twice + ".";
        if (wifiChange && f.Secure && f.WifiPassword.Length == 0 && ssid != st.Wifi.Ssid && !f.Hidden) return "“" + ssid + "” needs its password.";
        if (st.Ip.Length == 0 && !f.OnEthernet && ssid.Length == 0) return "Which Wi-Fi network? Pick one, or type a hidden one.";
        if (f.ChangePassword && !st.Password && f.Password1.Length == 0) return "A new gateway needs an admin password for its web page.";
        if (f.ChangePassword && f.Password1.Length > 0 && (f.Password1.Length < 8 || f.Password1.Length > 64)) return "The admin password has 8 to 64 characters.";
        if (f.ChangePassword && f.Password1 != f.Password2) return "The two admin passwords differ.";
        if (f.StaticIp && (!GatewayConsole.IsIp(f.Ip) || !GatewayConsole.IsIp(f.Mask) || !GatewayConsole.IsIp(f.Gw) || (f.Dns.Length > 0 && !GatewayConsole.IsIp(f.Dns))))
            return "The static address: four numbers 0-255 each, as 192.168.1.40.";
        return null;
    }

    /// <summary>
    /// The steps, in an order the gateway takes (names and the password before the network: a network change being tried
    /// refuses the rest until it holds); pairing last, through <paramref name="pair"/> (the app hands the code to ZIGMon).
    /// </summary>
    public static IReadOnlyList<SetupTask> Tasks(SetupForm f, GatewayStatus st, bool known, Action<GatewayConsole>? pair)
    {
        var tasks = new List<SetupTask>();
        string ssid = f.Ssid.Trim();
        bool wifiChange = ssid.Length > 0 && (ssid != st.Wifi.Ssid || f.WifiPassword.Length > 0);
        bool hostTask = f.Host.Length > 0 && f.Host != st.Hostname;
        if (hostTask)
        {
            string h = f.Host;
            tasks.Add(new SetupTask("host", "Hostname " + h + ".local", c =>
            {
                string t = c.Run("hostname " + h);
                if (!Regex.IsMatch(t, @"^hostname \S+ \(https", RegexOptions.Multiline)) throw new EspException(GatewayConsole.LastLine(t));
            }));
        }
        // a new hostname renames a gateway whose name was its hostname: the name is set again after it, as typed
        if (f.Name.Length > 0 && (f.Name != st.Name || hostTask) && st.Json)
        {
            string n = f.Name;
            tasks.Add(new SetupTask("name", "Name “" + n + "”", c =>
            {
                string t = c.Run("name " + GatewayConsole.Quote(n));
                if (!Regex.IsMatch(t, "^name \"", RegexOptions.Multiline)) throw new EspException(GatewayConsole.LastLine(t));
            }));
        }
        if (f.ChangePassword && f.Password1.Length > 0)
        {
            string p1 = f.Password1, p2 = f.Password2;
            tasks.Add(new SetupTask("pw", "Admin password", c => c.SetPassword(p1, p2)));
        }
        if (wifiChange)
        {
            string pass = f.WifiPassword;
            bool eth = f.OnEthernet;
            tasks.Add(new SetupTask("wifi", "Wi-Fi “" + ssid + "”", c =>
            {
                if (pass.Length > 0) { c.HideSecret(pass); c.HideSecret(GatewayConsole.Quote(pass)); }
                string t = c.Run("wifi set " + GatewayConsole.Quote(ssid) + (pass.Length > 0 ? " " + GatewayConsole.Quote(pass) : ""));
                if (!Regex.IsMatch(t, "saved, connecting|trying it")) throw new EspException(c.Mask(GatewayConsole.LastLine(t)));
                if (!eth) c.WaitNet(60000);
            }));
        }
        var a = f.OnEthernet ? st.Eth : st.Wifi;
        bool addrChange = f.StaticIp
            ? a.Dhcp != false || a.Ip != f.Ip || a.Mask != f.Mask || a.Gw != f.Gw || f.Dns != (a.DnsManual ? a.Dns1 : "")
            : a.Dhcp == false;
        if (addrChange)
        {
            string cmd = (f.OnEthernet ? "eth " : "wifi ") + (f.StaticIp ? string.Join(" ", new[] { "static", f.Ip, f.Mask, f.Gw }.Concat(f.Dns.Length > 0 ? new[] { f.Dns } : Array.Empty<string>())) : "dhcp");
            tasks.Add(new SetupTask("addr", (f.StaticIp ? "Static address " + f.Ip : "Address from DHCP") + (f.OnEthernet ? " (Ethernet)" : ""), c =>
            {
                string t = c.Run(cmd);
                if (!Regex.IsMatch(t, "static IP;|DHCP;|saved|trying it|kept", RegexOptions.IgnoreCase) || Regex.IsMatch(t, "usage|refused|invalid|wrong|must|not a", RegexOptions.IgnoreCase))
                    throw new EspException(GatewayConsole.LastLine(t) is { Length: > 0 } l ? l : "not taken");
            }));
        }
        tasks.Add(new SetupTask("net", "Connected", c => c.WaitNet(70000)));
        if (f.Pair && pair != null) tasks.Add(new SetupTask("pair", known ? "Paired again with ZIGMon" : "Added to ZIGMon", pair));
        return tasks;
    }
}
