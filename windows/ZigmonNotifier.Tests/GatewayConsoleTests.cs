// (1.12.1) Set up over USB: the gateway's console as the desktop app talks to it - the prompt, `status json` and an older
// gateway's `status`, the Wi-Fi scan, the pairing code, and the form applied as a checklist in the gateway's order (hostname,
// the name with its capitals, the admin password typed and never logged, Wi-Fi, the address), each answer checked.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using ZigmonNotifier.Core.Esp;

namespace ZigmonNotifier.Tests;

/// <summary>A ZIGMon gateway's console behind a serial port: it answers what is typed, line by line.</summary>
internal sealed class FakeGateway : ISerialLink
{
    private readonly Queue<byte> _out = new();
    private readonly StringBuilder _line = new();
    public readonly List<string> Typed = new();
    public string Name = "", Hostname = "zigmon-gw-a1b2c3", Ssid = "", Ip = "";
    public bool Password, Connected, Paired;
    public bool OldFirmware;
    private string _pwStage = "";

    public int BaudRate { get; set; } = 115200;
    public bool Dtr { get; set; }
    public bool Rts { get; set; }
    public void DiscardInput() => _out.Clear();
    public void Dispose() { }

    public int Read(Span<byte> buffer, int timeoutMs)
    {
        if (_out.Count == 0) { System.Threading.Thread.Sleep(Math.Min(timeoutMs, 2)); return 0; }
        int n = 0;
        while (n < buffer.Length && _out.Count > 0) buffer[n++] = _out.Dequeue();
        return n;
    }

    private void Say(string s) { foreach (var b in Encoding.UTF8.GetBytes(s.Replace("\n", "\r\n"))) _out.Enqueue(b); }

    public void Write(ReadOnlySpan<byte> data)
    {
        foreach (char c in Encoding.UTF8.GetString(data))
        {
            if (c == '\r') continue;
            if (c != '\n') { _line.Append(c); continue; }
            string l = _line.ToString();
            _line.Clear();
            Typed.Add(l);
            Answer(l);
        }
    }

    private void Answer(string l)
    {
        if (_pwStage == "new") { _pwStage = "repeat:" + l; Say("Repeat it: "); return; }
        if (_pwStage.StartsWith("repeat:", StringComparison.Ordinal))
        {
            bool same = _pwStage[7..] == l;
            _pwStage = "";
            if (same) Password = true;
            Say(same ? "admin password set\nzgw> " : "the two differ\nzgw> ");
            return;
        }
        Say(l + "\n");                                   // its echo
        if (l.Length == 0) { Say("zgw> "); return; }
        if (l == "status json")
        {
            if (OldFirmware)
            {
                Say("ZIGMon Gateway 1.6.0  (esp32s3, board generic, id a1b2c3d4e5f6)\n  wifi      \"" + Ssid + "\" IP " + Ip + "\n"
                    + "  web UI    https://" + Hostname + ".local/  (password " + (Password ? "set" : "NOT SET") + ")\n  ZIGMon    not paired (pair)\nzgw> ");
                return;
            }
            Say("STATUS-JSON {\"fw\":\"1.15.0\",\"chip\":\"esp32s3\",\"board\":\"generic\",\"id\":\"a1b2c3d4e5f6\",\"name\":\"" + Name + "\",\"hostname\":\""
                + Hostname + "\",\"uptime\":12,\"ip\":\"" + Ip + "\",\"password\":" + (Password ? "true" : "false") + ",\"paired\":" + (Paired ? "true" : "false")
                + ",\"pending\":false,\"fingerprint\":\"" + string.Join(":", Enumerable.Repeat("AB", 32)) + "\",\"wifi\":{\"ssid\":\"" + Ssid
                + "\",\"connected\":" + (Connected ? "true" : "false") + ",\"dhcp\":true,\"ip\":\"0.0.0.0\",\"mask\":\"0.0.0.0\",\"gw\":\"0.0.0.0\","
                + "\"dns_manual\":false,\"dns1\":\"0.0.0.0\"},\"eth\":{\"used\":false,\"up\":false,\"dhcp\":true}}\nzgw> ");
            return;
        }
        if (l == "wifi scan") { Say(" -48 dBm  ch  6  WPA   Home Net\n -71 dBm  ch 11  open  Cafe\n -60 dBm  ch  1  WPA   Home Net\nzgw> "); return; }
        if (l.StartsWith("hostname ", StringComparison.Ordinal)) { Hostname = l[9..]; Say("hostname " + Hostname + " (https://" + Hostname + ".local/)\nzgw> "); return; }
        if (l.StartsWith("name ", StringComparison.Ordinal)) { Name = l[6..^1]; Say("name \"" + Name + "\"\nzgw> "); return; }
        if (l == "password") { _pwStage = "new"; Say("New admin password: "); return; }
        if (l.StartsWith("wifi set ", StringComparison.Ordinal))
        {
            var q = System.Text.RegularExpressions.Regex.Matches(l, "\"((?:[^\"\\\\]|\\\\.)*)\"");
            Ssid = q[0].Groups[1].Value; Connected = true; Ip = "192.0.2.40";
            Say("saved, connecting to \"" + Ssid + "\"\nzgw> ");
            return;
        }
        if (l == "pair")
        {
            Say("Pairing code: 123456\nFingerprint: " + string.Join(":", Enumerable.Repeat("AB", 32)) + "\nAddress: " + Ip + " or " + Hostname + ".local\nzgw> ");
            return;
        }
        Say("unknown command\nzgw> ");
    }
}

public class GatewayConsoleTests {
  static GatewayConsole Con(FakeGateway g, List<string>? log = null) => new(g, s => log?.Add(s)) { Sleep = _ => { } };

  [Fact] public void ThePromptAndStatusJsonAreRead() {
    var g = new FakeGateway { Name = "Hall", Ssid = "Home Net", Ip = "192.0.2.40", Connected = true, Password = true };
    var c = Con(g);
    c.Hello(3000);
    var s = c.Status();
    Assert.True(s.Json);
    Assert.Equal("1.15.0", s.Fw);
    Assert.Equal("Hall", s.Name);
    Assert.Equal("192.0.2.40", s.Ip);
    Assert.True(s.Wifi.Connected && s.Password);
    Assert.Equal(new string('a', 0) + string.Concat(Enumerable.Repeat("ab", 32)), s.Fingerprint);
  }

  [Fact] public void AnOlderGatewaysStatusIsReadToo() {
    var g = new FakeGateway { OldFirmware = true, Ssid = "Home Net", Ip = "192.0.2.41" };
    var s = Con(g).Status();
    Assert.False(s.Json);
    Assert.Equal("1.6.0", s.Fw);
    Assert.Equal("192.0.2.41", s.Ip);
    Assert.Equal("zigmon-gw-a1b2c3", s.Hostname);
    Assert.False(s.Password);
  }

  [Fact] public void TheScanIsOneLinePerNetworkStrongestFirst() {
    var nets = Con(new FakeGateway()).Scan();
    Assert.Equal(new[] { "Home Net", "Cafe" }, nets.Select(n => n.Ssid));
    Assert.True(nets[0].Secure && !nets[1].Secure);
    Assert.Equal(-48, nets[0].Rssi);
  }

  [Fact] public void TheHostnameIsLowerCaseTheNameKeepsItsCapitals() {
    Assert.Equal("hall-gateway-2", GatewayConsole.HostClean(" Hall Gateway_2. "));
    Assert.Equal("hall-", GatewayConsole.HostClean("Hall ", typing: true));
    var g = new FakeGateway();
    var c = Con(g);
    var st = c.Status();
    var f = SetupForm.From(st, null, false);
    f.Name = "Hall Gateway"; f.Host = "Hall-GW"; f.Ssid = "Home Net"; f.WifiPassword = f.WifiPassword2 = "wifi secret 1"; f.Password1 = f.Password2 = "admin secret 9";
    Assert.Null(SetupPlan.Problem(f, st));
    Assert.Equal("hall-gw", f.Host);
    var paired = new List<string>();
    var tasks = SetupPlan.Tasks(f, st, known: false, pair: con => paired.Add(con.PairCode().Code));
    Assert.Equal(new[] { "host", "name", "pw", "wifi", "net", "pair" }, tasks.Select(t => t.Key));
    foreach (var t in tasks) t.Run(c);
    Assert.Equal("Hall Gateway", g.Name);                  // capitals kept
    Assert.Equal("hall-gw", g.Hostname);
    Assert.True(g.Password && g.Connected);
    Assert.Equal(new[] { "123456" }, paired);
    // the passwords went to the ESP only: masked in what the console shows and in the log
    Assert.DoesNotContain("admin secret 9", c.Text);
    Assert.DoesNotContain("wifi secret 1", c.Text);
  }

  [Fact] public void TheFormSaysWhatIsWrongInWords() {
    var st = Con(new FakeGateway()).Status();
    var f = SetupForm.From(st, null, false);
    Assert.Equal("Which Wi-Fi network? Pick one, or type a hidden one.", SetupPlan.Problem(f, st));
    f.Ssid = "Home Net";
    Assert.Contains("needs its password", SetupPlan.Problem(f, st));
    f.WifiPassword = "short";
    Assert.Contains("8 to 63", SetupPlan.Problem(f, st));
    f.WifiPassword = "long enough";
    // (1.13.3) a new Wi-Fi password is typed twice: not again, then again but different, then the same
    Assert.Equal("Type the Wi-Fi password again.", SetupPlan.Problem(f, st));
    f.WifiPassword2 = "long enougg";
    Assert.Equal("The two Wi-Fi passwords differ.", SetupPlan.Problem(f, st));
    f.WifiPassword2 = "long enough"; f.Password1 = "admin pass 1"; f.Password2 = "admin pass 2";
    Assert.Contains("differ", SetupPlan.Problem(f, st));
    f.Password2 = f.Password1; f.StaticIp = true; f.Ip = "192.168.1.300";
    Assert.Contains("static address", SetupPlan.Problem(f, st));
  }

  [Fact] public void ThePairingCodeAndFingerprintAreRead() {
    var p = GatewayConsole.ParsePair("Pairing code: 654321\nFingerprint: " + string.Join(" ", Enumerable.Repeat("0F", 32)) + "\nAddress: 192.0.2.9 or gw.local\n");
    Assert.NotNull(p);
    Assert.Equal("654321", p!.Code);
    Assert.Equal(string.Concat(Enumerable.Repeat("0f", 32)), p.Fingerprint);
    Assert.Equal("192.0.2.9", p.Ip);
    Assert.Null(GatewayConsole.ParsePair("Pairing code: 12345\n"));
  }

  [Fact] public void AKnownPairedGatewayIsNotPairedAgainUnlessItsCertificateChanged() {
    var g = new FakeGateway { Paired = true, Name = "Hall", Ssid = "Home Net", Ip = "192.0.2.40", Connected = true, Password = true };
    var st = Con(g).Status();
    var known = new KnownGateway("a1b2c3d4e5f6", "Hall", st.Fingerprint, "1.15.0");
    Assert.False(SetupForm.From(st, known, fingerprintBad: false).Pair);
    Assert.True(SetupForm.From(st, known, fingerprintBad: true).Pair);
    Assert.True(SetupForm.From(st, null, false).Pair);
  }
}
