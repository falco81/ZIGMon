// (Pi) zigmon-gw.txt, the Raspberry Pi gateway's first-start settings on the SD card's boot partition: the writer's
// wizard fills it in. The same keys and rules as esp32/linux/pi/zigmon-gw.txt (the template) and zigmon-gw-firstboot.py
// (which reads it on the Pi): only wifi_ssid and wifi_password are needed; every value one line, no line breaks.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace ZigmonNotifier.Core.SdCard;

public static class GwTxt {
  // the keys the Pi reads (esp32/linux/pi/zigmon-gw-firstboot.py KEYS), in the template's order
  public static readonly string[] Keys = { "wifi_ssid", "wifi_password", "wifi_country", "wifi_hidden", "static_ip",
    "static_gateway", "static_dns", "name", "hostname", "timezone", "admin_password", "zigmon_address", "ssh", "ssh_user",
    "ssh_public_key", "ssh_password", "ssh_sudo", "ssh_password_login", "ssh_root_login", "root_password" };
  static readonly string[] YesNo = { "wifi_hidden", "ssh_sudo", "ssh_password_login", "ssh_root_login" };

  // problems in words (empty = fine); the Pi checks it all once more
  public static List<string> Check(IReadOnlyDictionary<string, string> v) {
    var bad = new List<string>();
    string Get(string k) => v.TryGetValue(k, out var s) ? s ?? "" : "";
    foreach (var kv in v) {
      if (!Keys.Contains(kv.Key)) bad.Add(kv.Key + ": not a setting the Pi reads");
      if ((kv.Value ?? "").IndexOfAny(new[] { '\r', '\n', '\0' }) >= 0) bad.Add(kv.Key + ": one line only");
    }
    var ssid = Get("wifi_ssid");
    if (ssid.Length == 0) bad.Add("wifi_ssid: the Wi-Fi network's name is needed");
    else if (Encoding.UTF8.GetByteCount(ssid) > 32) bad.Add("wifi_ssid: at most 32 bytes");
    var pw = Get("wifi_password");
    if (pw.Length != 0 && (pw.Length < 8 || pw.Length > 63)) bad.Add("wifi_password: 8 to 63 characters (empty for an open network)");
    var cc = Get("wifi_country");
    if (cc.Length != 0 && !Regex.IsMatch(cc, "^[A-Za-z]{2}$")) bad.Add("wifi_country: two letters, like CZ");
    var host = Get("hostname");
    if (host.Length != 0 && !Regex.IsMatch(host, "^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?$")) bad.Add("hostname: a-z, 0-9 and -");
    var ap = Get("admin_password");
    if (ap.Length != 0 && (ap.Length < 8 || ap.Length > 128)) bad.Add("admin_password: 8 to 128 characters");
    var ssh = Get("ssh").ToLowerInvariant();
    if (ssh.Length != 0 && ssh != "on" && ssh != "off") bad.Add("ssh: on or off");
    foreach (var k in YesNo) {
      var x = Get(k).ToLowerInvariant();
      if (x.Length != 0 && x != "yes" && x != "no") bad.Add(k + ": yes or no");
    }
    if (Get("static_ip").Length != 0 && Get("static_gateway").Length == 0) bad.Add("static_gateway: needed with static_ip");
    return bad;
  }

  // the file as the Pi reads it: key = value lines, Windows line ends (Notepad shows it right), the empty ones left out
  public static string Render(IReadOnlyDictionary<string, string> v) {
    var sb = new StringBuilder("# ZIGMon Gateway for Raspberry Pi: first start settings (written by ZIGMon Notifier)\r\n");
    foreach (var k in Keys)
      if (v.TryGetValue(k, out var s) && !string.IsNullOrEmpty(s)) sb.Append(k).Append(" = ").Append(s).Append("\r\n");
    return sb.ToString();
  }
}
