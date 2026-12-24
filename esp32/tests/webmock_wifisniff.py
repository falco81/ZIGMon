"""(1.3.0) The Wi-Fi mode and the Wi-Fi sniffer (module wifisniff) in the web mock (esp32/tests/webmock.py). States:
"wifi-off" (an SLZB-06Mg26U on Ethernet with the Wi-Fi mode Off: priority eth_only, the radio unloaded), "sniffer" (on
Ethernet, the Wi-Fi mode Sniffer: hopping 1-13, access points, stations and channels heard), "sniffer-alerts" (the same
with a deauthentication flood, an evil twin of the home network, an open twin, a beacon flood, a WPA handshake seen),
"sniffer-unifi" (the same alerts, and ZIGMon has told the gateway the user's own network from UniFi - PROTOCOL.md 18.5:
the home network's access points are "yours", the evil-twin alert of one of them cleared, the real twins still alerting).
(PROTOCOL.md 18.6) "sniffer-jam": attacks on the user's network and possible jamming (both switched on): a deauthentication
attack on the home network, spoofed deauthentication in its name, the 2.4 GHz band jammed for minutes; "sniffer-watch":
both on, the band normal but three channels raised (a microwave oven - not said); "sniffer-learn": both on, the jamming
detector still learning and no description from ZIGMon yet.
In the other states the sniffer is off. Every name, address and number here is made up (locally administered MACs or
made-up tails)."""
import random
import struct
import time

MODES = ('wifi-off', 'sniffer', 'sniffer-alerts', 'sniffer-unifi', 'sniffer-jam', 'sniffer-watch', 'sniffer-learn')
ATTACK_MODES = ('sniffer-jam', 'sniffer-watch', 'sniffer-learn')
MOD = {'id': 'wifisniff', 'name': 'Wi-Fi sniffer', 'version': '1.0.0', 'icon': 'wifi',
       'description': 'The Wi-Fi radio as a monitor while Ethernet carries the network: access points, stations, channel load, '
                      'attack alerts (deauth floods, evil twins), a pcap of headers.'}
SEC = ['Open', 'WEP', 'WPA', 'WPA2', 'WPA2/WPA3', 'WPA3', 'OWE']
ALERT_LEVEL = {'deauth_flood': 'crit', 'disassoc_flood': 'crit', 'weak_twin': 'crit', 'beacon_flood': 'warn', 'evil_twin': 'warn',
               'probe_flood': 'warn', 'new_ap': 'info', 'eapol': 'info',
               'own_deauth': 'crit', 'spoofed_deauth': 'crit', 'jamming': 'crit', 'jamming_over': 'warn'}
KINDS = list(ALERT_LEVEL)


def mac(rnd, oui=None):
    o = oui or [0x02 | (rnd.randrange(0, 64) << 2), rnd.randrange(256), rnd.randrange(256)]
    return ':'.join('%02X' % b for b in o + [rnd.randrange(256) for _ in range(3)])


class Sniff:
    def __init__(self, mode):
        self.mode = mode
        self.on = mode in ('sniffer', 'sniffer-alerts', 'sniffer-unifi') + ATTACK_MODES
        self.off = mode == 'wifi-off'
        self.rnd = random.Random(62)
        self.t0 = time.time()
        self.settings = {'hop': 'all', 'channels': '1,6,11', 'fixed_channel': 6, 'dwell_ms': 250, 'region': 'auto', 'data_headers': True,
                         'watch_ssids': '', 'trusted_bssids': '', 'watch_channels': '', 'deauth_threshold': 30, 'beacon_threshold': 30,
                         'probe_threshold': 60, 'alert_hold': 300, 'alerts_zigmon': True, 'eapol_alerts': True, 'share_macs': False,
                         'show_probes': True, 'pcap': True, 'presence': False,
                         'attack_alerts': mode in ATTACK_MODES, 'own_deauth_threshold': 10, 'jam_detect': mode in ATTACK_MODES,
                         'jam_min_s': 30, 'jam_clear_s': 60, 'jam_noise_rise': 10, 'jam_beacon_drop': 80, 'jam_efr_rise': 10,
                         'tracked': [{'name': 'Living-room TV', 'mac': '00:00:5E:00:53:10', 'away': 10, 'id': 'living_room_tv'}]}
        self.nvs_full = False   # (mock only: POST /m/wifisniff/x/mock_nvs_full) the next saves fail as the firmware's does
        r = self.rnd
        nets = [('Home Wi-Fi', 6, 'WPA2/WPA3', 'required', [0x3C, 0xA6, 0x2F], 'ax', 40, 2, True),
                ('Home Wi-Fi', 11, 'WPA2/WPA3', 'required', [0x3C, 0xA6, 0x2F], 'ax', 20, 2, True),
                ('Neighbour 2.4', 1, 'WPA2', '', [0x50, 0xC7, 0xBF], 'n', 20, 2, False),
                ('Vodafone-7F3A', 1, 'WPA2', 'capable', [0x00, 0x14, 0x6C], 'n', 40, 2, False),
                ('', 6, 'WPA2', '', [0x02, 0x11, 0x22], 'n', 20, 1, False),
                ('DIRECT-42-Printer', 6, 'WPA2', '', [0x00, 0x1E, 0x75], 'n', 20, 1, False),
                ('Cafe guest', 3, 'Open', '', [0x00, 0x0D, 0x88], 'b/g', 20, 1, False),
                ('Attic AP', 11, 'WPA3', 'required', [0x74, 0x83, 0xC2], 'ax', 20, 2, False),
                ('Smart plug setup', 13, 'Open', '', [0x24, 0x0A, 0xC4], 'n', 20, 1, False),
                ('Office', 9, 'WPA2', 'capable', [0x00, 0x18, 0x0A], 'ac', 20, 2, False)]
        self.aps = []
        for ssid, ch, sec, pmf, oui, std, width, ss, trusted in nets:
            rssi = r.randrange(-88, -42)
            self.aps.append({'bssid': mac(r, oui), 'ssid': ssid, 'hidden': ssid == '', 'revealed': False,
                             'vendor': {0x3C: 'AVM (FRITZ!)', 0x50: 'TP-Link', 0x00: None, 0x74: 'Ubiquiti', 0x24: 'Espressif'}.get(oui[0]),
                             'random': bool(oui[0] & 2), 'ch': ch, 'width': width, 'std': std, 'streams': ss, 'rssi': rssi,
                             'min': rssi - r.randrange(2, 9), 'max': rssi + r.randrange(1, 6), 'sec': sec, 'pmf': pmf, 'ent': ssid == 'Office',
                             'wps': ssid.startswith('DIRECT'), 'bi': 100, 'cc': 'CZ' if trusted else '', 'clients': r.randrange(0, 6),
                             'bps': round(r.uniform(2.5, 9.8), 1), 'seen': r.randrange(60, 5000), 'ago': r.randrange(0, 20), 'trusted': trusted,
                             'watched': ssid == 'Home Wi-Fi'})
        self.aps[0]['bss_sta'] = 5
        self.aps[0]['bss_util'] = 23
        if mode in ('sniffer-alerts', 'sniffer-unifi', 'sniffer-jam'):
            self.aps.append(dict(self.aps[0], bssid='02:5E:AD:0B:EE:F1', ch=11, rssi=-51, min=-55, max=-48, vendor=None, random=True,
                                 trusted=False, clients=0, seen=95, cc='', sec='WPA2', pmf=''))
            self.aps.append(dict(self.aps[0], bssid='02:5E:AD:0B:EE:F2', ch=1, rssi=-49, min=-52, max=-46, vendor=None, random=True,
                                 trusted=False, clients=0, seen=40, cc='', sec='Open', pmf=''))
        # The stations heard (the tracked-devices picker lists them). Addresses from the documentation range of RFC 7042
        # (00:00:5E:00:53:xx) - the stable ones as they are, the randomised ones with a locally administered first byte
        # (second hex digit 2, 6, A or E); the vendors are made up for the page, as the firmware's OUI table would name them.
        home, home11, vod = self.aps[0], self.aps[1], self.aps[3]
        sta = [('00:00:5E:00:53:10', 'LG', home, 6, -58, 4, []),          # tracked already: the living-room TV
               ('00:00:5E:00:53:21', 'Brother', home, 6, -64, 12, []),
               ('00:00:5E:00:53:32', 'Sony', home11, 11, -71, 40, []),
               ('00:00:5E:00:53:43', 'Espressif', home, 6, -49, 2, []),
               ('00:00:5E:00:53:54', 'Raspberry Pi', None, 1, -83, 600, ['Workshop']),
               ('00:00:5E:00:53:65', None, None, 11, -86, 3500, ['DIRECT-42-Printer']),
               ('02:00:5E:00:53:A1', None, home, 6, -52, 1, []),
               ('06:00:5E:00:53:B2', None, None, 1, -77, 30, ['Train Wi-Fi', 'Hotel Lobby']),
               ('0A:00:5E:00:53:C3', None, None, 6, -80, 200, ['Office']),
               ('0E:00:5E:00:53:D4', None, home11, 11, -60, 5, []),
               ('12:00:5E:00:53:E5', None, None, 13, -88, 900, ['Gym']),
               ('1E:00:5E:00:53:F6', None, vod, 1, -74, 60, [])]
        self.clients = []
        for m, vendor, ap, ch, rssi, ago, pr in sta:
            c = {'mac': m, 'random': bool(int(m[1], 16) & 2), 'bssid': ap['bssid'] if ap else None, 'ssid': ap['ssid'] if ap else None,
                 'rssi': rssi, 'ch': ch, 'fps': round(r.uniform(0, 30), 1), 'frames': r.randrange(10, 40000), 'bytes': r.randrange(800, 9000000),
                 'probes': pr, 'seen': ago + r.randrange(30, 4000), 'ago': ago}
            if vendor:
                c['vendor'] = vendor
            self.clients.append(c)
        self.alerts = []
        self.own = None
        if mode in ('sniffer-alerts', 'sniffer-unifi', 'sniffer-jam'):
            now = int(time.time())
            home = self.aps[0]
            self.add_alert('eapol', 6, home['bssid'], self.clients[1]['mac'], 4, 'Home Wi-Fi', now - 2900)
            self.add_alert('beacon_flood', 1, None, None, 41, None, now - 1300)
            self.add_alert('evil_twin', 11, '02:5E:AD:0B:EE:F1', None, 1, 'Home Wi-Fi', now - 600, 'WPA2')
            self.add_alert('weak_twin', 1, '02:5E:AD:0B:EE:F2', None, 1, 'Home Wi-Fi', now - 420, 'Open')
            self.add_alert('deauth_flood', 6, home['bssid'], 'FF:FF:FF:FF:FF:FF', 212, 'Home Wi-Fi', now - 95)
        if mode in ('sniffer-unifi', 'sniffer-jam'):
            # (PROTOCOL.md 18.5) ZIGMon's description of the user's network: the two Home Wi-Fi radios are "yours", one more
            # access point of theirs (a second SSID) too; the evil-twin alert raised for a third radio before the
            # description came is cleared - the real twins (02:5E:AD:..) still alert
            now = int(time.time())
            own3 = dict(self.aps[0], bssid='06:00:5E:10:20:32', ch=1, rssi=-71, min=-75, max=-66, vendor=None, random=True, trusted=True,
                        own=True, own_ap='Attic AP', clients=1, seen=4000, cc='CZ')
            self.aps.append(own3)
            self.aps.append(dict(self.aps[0], bssid='06:00:5E:10:20:33', ssid='Home IoT', ch=1, rssi=-72, min=-76, max=-68, vendor=None,
                                 random=True, trusted=True, own=True, own_ap='Attic AP', sec='WPA2', pmf='capable', clients=3, seen=4000))
            for a, name in ((self.aps[0], 'Hall AP'), (self.aps[1], 'Hall AP')):
                a['own'], a['own_ap'] = True, name
            self.add_alert('evil_twin', 1, own3['bssid'], None, 1, 'Home Wi-Fi', now - 3500, 'WPA2/WPA3')
            self.alerts[0]['cleared'] = True
            self.alerts[0]['note'] = 'Your access point Attic AP (from ZIGMon, UniFi): cleared automatically'
            self.alerts.sort(key=lambda a: -a['at'])
            # (PROTOCOL.md 23.8) a Shelly ZIGMon has: its station, and its setup access point (its soft AP: likely)
            sh = next(c for c in self.clients if c['mac'] == '00:00:5E:00:53:43')
            sh['zigmon'] = {'name': 'Kitchen plug', 'via': 'shelly', 'model': 'S3PL-00112EU', 'match': 'exact',
                            'text': 'Already in ZIGMon as Kitchen plug (Shelly Wi-Fi)'}
            ap = next(a for a in self.aps if a['ssid'] == 'Smart plug setup')
            ap['zigmon'] = {'name': 'Garage relay', 'via': 'shelly', 'match': 'likely', 'text': 'Probably in ZIGMon as Garage relay (Shelly Wi-Fi)'}
            self.own = {'have': True, 'source': 'unifi', 'at': now - 240, 'ago': 240, 'ssids': 2, 'aps': 2, 'bssids': 6, 'dropped': 0,
                        'heard': 4, 'cleared': 1, 'watch': 'zigmon', 'ssid_list': ['Home Wi-Fi', 'Home IoT'], 'channels': [1, 6, 11]}
        if mode == 'sniffer-jam':
            now = int(time.time())
            home = self.aps[0]
            self.add_alert('own_deauth', 6, home['bssid'], 'FF:FF:FF:FF:FF:FF', 48, 'Home Wi-Fi', now - 260)
            self.add_alert('spoofed_deauth', 1, home['bssid'], self.clients[0]['mac'], 9, 'Home Wi-Fi', now - 250)
            self.add_alert('jamming', 1, None, None, 30, None, now - 140)
            self.alerts[0]['channels'] = list(range(1, 14))
        self.frames = 184_233
        self.hops = 7310

    def add_alert(self, kind, ch, m, target, count, ssid, at, sec='WPA2'):
        texts = {
            'deauth_flood': 'Deauthentication flood: %d frames in 10 s from %s to every station "%s" (channel %d)' % (count, m, ssid, ch),
            'evil_twin': 'Your network "%s" on an unknown access point %s (channel %d, %s): an evil twin, or a new access point of yours' % (ssid, m, ch, sec),
            'weak_twin': 'Your network "%s" with weaker security (%s) on an unknown access point %s (channel %d)' % (ssid, sec, m, ch),
            'beacon_flood': 'Beacon flood: %d new access points in 10 s (channel %d)' % (count, ch),
            'eapol': 'WPA handshake (EAPOL) seen on %s "%s", channel %d: counted only, no key data kept' % (m, ssid, ch),
            'own_deauth': 'Deauthentication attack on your network "%s": %d frames in 10 s against your access point %s, broadcast to '
                          'every station (channel %d)' % (ssid, count, m, ch),
            'spoofed_deauth': 'Spoofed deauthentication: %d frames in 10 s claim to come from your access point %s "%s" (heard on '
                              'channel %d, it beacons on 6; sequence numbers not its own)' % (count, m, ssid, ch),
            'jamming': 'Possible jamming on 2.4 GHz for %d s: beacons lost, your access points unheard, noise floor up, the EFR32 sees '
                       'the whole band raised (+23 dB) on channels 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13' % count,
            'jamming_over': '2.4 GHz jamming over after %d s (channels 1, 6, 11)' % count}
        a = {'seq': len(self.alerts) + 1, 'at': at, 'ago': int(time.time()) - at, 'kind': kind, 'level': ALERT_LEVEL[kind], 'ch': ch,
             'count': count, 'text': texts[kind]}
        if m:
            a['mac'] = m
        if target:
            a['target'] = target
        if ssid:
            a['ssid'] = ssid
        self.alerts.insert(0, a)

    # ---- the Wi-Fi mode ----
    def wifi_mode(self, eth_up):
        mode = 'off' if self.off else 'sniffer' if self.on else 'client'
        return {'mode': mode, 'radio': 'off' if self.off else 'sniffer' if self.on and eth_up else 'client',
                'off_ok': eth_up, 'off_why': '' if eth_up else 'Wi-Fi off needs Ethernet with an address now (connect the cable, set the network priority to Ethernet first, and wait until it has one) - else the gateway would be unreachable',
                'sniffer_ok': True, 'sniffer_why': '', 'sniffer_kind': 'hop' if eth_up else 'same', 'eth_up': eth_up, 'eth_available': True}

    def set_mode(self, m, eth_up):
        if m == 'off' and not eth_up:
            return 409, {'ok': False, 'error': self.wifi_mode(eth_up)['off_why']}
        if m not in ('off', 'client', 'sniffer'):
            return 400, {'ok': False, 'error': 'mode: off, client or sniffer'}
        self.off, self.on = m == 'off', m == 'sniffer'
        return 200, {'ok': True, 'pending': {'active': False, 'left': 0, 'timeout': 60, 'outcome': '', 'source': ''}}

    def chip(self):
        if self.off:
            return 'Wi-Fi off (Ethernet only)'
        if not self.on:
            return 'Client'
        return 'Sniffer — hopping 1-13'

    # ---- the module ----
    def schema(self, enabled_field):
        def f(k, l, t, h=None, **kw):
            d = {'key': k, 'label': l, 'type': t}
            if h:
                d['help'] = h
            d.update(kw)
            return d
        return {'settings': [
            dict(enabled_field, label='Sniffer (Wi-Fi mode)'),
            f('hop', 'Channels', 'select', 'All channels of the region, a list, or one fixed channel.',
              options=[{'value': 'all', 'label': 'All (hop)'}, {'value': 'list', 'label': 'A list (hop)'}, {'value': 'fixed', 'label': 'One fixed channel'}]),
            f('channels', 'Channel list', 'text', 'With Channels = a list: e.g. 1,6,11 or 1-13.', max=39),
            f('fixed_channel', 'Fixed channel', 'number', 'With Channels = one fixed channel.', min=1, max=14),
            f('dwell_ms', 'Time per channel', 'number', 'How long each channel is listened to while hopping.', min=100, max=2000, unit='ms'),
            f('region', 'Region', 'select', 'Which channels exist.', options=[{'value': 'auto', 'label': 'Automatic'}, {'value': '11', 'label': '1-11 (US, CA)'},
                                                                          {'value': '13', 'label': '1-13 (EU, most)'}, {'value': '14', 'label': '1-14 (JP)'}]),
            f('data_headers', 'Data frame headers', 'bool', 'Count data frames (their 802.11 headers only, never a payload).'),
            f('watch_ssids', 'Your networks (SSIDs)', 'text', 'Comma-separated, up to 16. Empty: the gateway\'s own Wi-Fi.', max=560),
            f('trusted_bssids', 'Trusted access points', 'text', 'Comma-separated BSSIDs. Empty: those heard in the first 10 minutes are learned.', max=300),
            f('watch_channels', 'Watched channels', 'text', 'A new access point on these channels raises an alert.', max=39),
            f('deauth_threshold', 'Deauthentication flood from', 'number', None, min=5, max=1000, unit='frames/10 s'),
            f('beacon_threshold', 'Beacon flood from', 'number', None, min=5, max=1000, unit='new APs/10 s'),
            f('probe_threshold', 'Probe flood from', 'number', None, min=10, max=2000, unit='requests/10 s'),
            f('alert_hold', 'The same alert again after', 'number', None, min=30, max=86400, unit='s'),
            f('attack_alerts', 'Attacks on your network', 'bool', 'Off by default. Needs your network from ZIGMon (UniFi). A deauthentication '
              'or disassociation storm against one of your access points, and frames spoofed in its name: critical alerts.'),
            f('own_deauth_threshold', 'Attack on your network from', 'number', 'Deauthentication or disassociation frames against one of your '
              'access points in 10 s. A station leaving sends one or two.', min=3, max=500, unit='frames/10 s'),
            f('jam_detect', 'Possible jamming on 2.4 GHz', 'bool', 'Off by default. Beacons lost and the noise floor raised across the band, '
              'for longer than the time below: a critical alert, and a warning when it is over.'),
            f('jam_min_s', 'Jamming said after', 'number', 'Shorter bursts are ignored.', min=10, max=600, unit='s'),
            f('jam_clear_s', 'Jamming over after', 'number', 'Clean this long before it is said to be over.', min=30, max=3600, unit='s'),
            f('jam_noise_rise', 'Noise floor rise', 'number', 'Above what each channel normally reads.', min=5, max=40, unit='dB'),
            f('jam_beacon_drop', 'Beacons lost', 'number', 'Fewer beacons than each channel normally carries.', min=50, max=100, unit='%'),
            f('jam_efr_rise', 'EFR32 band rise', 'number', 'The EFR32 spectrum\'s quietest Zigbee channels above normal.', min=5, max=40, unit='dB'),
            f('alerts_zigmon', 'Security alerts to ZIGMon', 'bool', 'Warnings and critical alerts as ZIGMon security events.'),
            f('eapol_alerts', 'Note WPA handshakes', 'bool', 'Counted only: never its key data.'),
            f('share_macs', 'Send station MACs to ZIGMon', 'bool', 'Off (default): counts only.'),
            f('show_probes', 'Show probe requests', 'bool', 'The networks each station searches for, on this page.'),
            f('pcap', 'Keep frames for the pcap download', 'bool', 'Management and control frames, data frames\' headers only.'),
            f('presence', 'Presence by Wi-Fi', 'bool', 'Here / away for fixed devices by their MAC address.'),
            f('tracked', 'Tracked devices', 'objects', None, web=False, max_items=8)]}

    def module_entry(self):
        if not self.on:
            return dict(MOD, enabled=False, overview={'text': 'Switched off', 'level': 'off'})
        crit = any(a['level'] == 'crit' and a['ago'] < 600 for a in self.alerts)
        return dict(MOD, enabled=True, overview={'text': self.chip() + ': %d access points, %d stations' % (len(self.aps), len(self.clients)),
                                                 'level': 'crit' if crit else 'ok'})

    def tick(self):
        el = time.time() - self.t0
        r = self.rnd
        self.frames += r.randrange(200, 900)
        self.hops += 8
        for a in self.aps:
            a['rssi'] = max(-92, min(-38, a['rssi'] + r.choice((-1, 0, 0, 1))))
            a['min'], a['max'] = min(a['min'], a['rssi']), max(a['max'], a['rssi'])
            a['ago'] = r.randrange(0, 8)
        for c in self.clients:
            c['fps'] = round(max(0, c['fps'] + r.uniform(-2, 2)), 1)
            c['frames'] += r.randrange(0, 40)
            c['bytes'] += r.randrange(0, 40000)
        return el

    def channels(self):
        out = []
        load = {1: 34.0, 2: 9.0, 3: 6.5, 4: 4.0, 5: 7.0, 6: 46.0, 7: 12.0, 8: 5.0, 9: 9.5, 10: 6.0, 11: 22.0, 12: 3.0, 13: 4.5}
        for ch in range(1, 14):
            u = round(load[ch] + self.rnd.uniform(-1.5, 1.5), 1)
            aps = sum(1 for a in self.aps if a['ch'] == ch)
            out.append({'ch': ch, 'util': u, 'fps': round(u * 4.1 + self.rnd.uniform(0, 5), 1), 'frames': int(u * 900), 'mgmt': int(u * 300),
                        'ctrl': int(u * 220), 'data': int(u * 380), 'beacons': aps * 900, 'aps': aps,
                        'noise': -95.0 if ch != 3 else -82.0, 'listen_s': 412, 'load': round(sum(load[k] * max(0, 5 - abs(k - ch)) / 5 for k in load), 1)})
        return {'running': True, 'max': 13, 'current': 6, 'items': out, 'busiest': 6, 'recommend': 13, 'own': 6,
                'hint': 'A high noise floor on some channels: non-Wi-Fi interference (a microwave oven, a video sender, a baby monitor) is likely there.'}

    def status(self, eth_up):
        st = {'chip': self.chip(), 'enabled': self.on, 'active': self.on and eth_up, 'radio': 'sniffer' if self.on else 'off' if self.off else 'client',
              'channel': 1 + int(time.time() * 4) % 13, 'hopping': self.on, 'dwell_ms': 250, 'channels': list(range(1, 14)), 'max_channel': 13,
              'hops': self.hops, 'queue_kb': 32, 'dropped': 17 if self.on else 0, 'eth_up': eth_up, 'board_eth': True,
              'share_macs': self.settings['share_macs'], 'show_probes': self.settings['show_probes'],
              'memory': {'aps_max': 64, 'stations_max': 128, 'tables_kb': 29},
              'pcap': {'on': self.on, 'setting': True, 'capacity': 262144, 'bytes': 187320 if self.on else 24, 'records': 1630 if self.on else 0, 'psram': True}}
        if self.on:
            st.update(frames=self.frames, aps=len(self.aps), stations=len(self.clients), eapol=4 if self.alerts else 0,
                      alerts=sum(1 for a in self.alerts if a['level'] != 'info'), alert_seq=len(self.alerts),
                      learn_left=0 if self.mode in ('sniffer-alerts', 'sniffer-unifi') + ATTACK_MODES else 212)
        st['own'] = self.own or {'have': False}
        if self.on:   # (PROTOCOL.md 18.6) the attack monitor
            a = {'own': self.settings['attack_alerts'], 'own_ready': self.own is not None, 'jam': self.settings['jam_detect']}
            if a['jam']:
                a.update(jamming=False, suspect_s=0, min_s=self.settings['jam_min_s'], bad=[], learned=13, listened=13, efr=True, learned_ch=list(range(1, 14)))
                if self.mode == 'sniffer-jam':
                    a.update(jamming=True, since=140 + int(time.time() - self.t0), suspect_s=140, bad=list(range(1, 14)),
                             why=['beacons', 'own', 'noise', 'efr'], rise=23)
                elif self.mode == 'sniffer-watch':
                    a.update(bad=[9, 10, 11], suspect_s=0)
                elif self.mode == 'sniffer-learn':
                    a.update(learned=2, listened=13, efr=False, learned_ch=[1, 6])
            st['attacks'] = a
        return st

    def entities(self):
        if not self.on:
            return []
        def s(i, n, attrs, unit=None):
            e = {'id': 'wifisniff.' + i, 'module': 'wifisniff', 'type': 'sensor', 'name': n, 'category': 'diagnostic', 'actions': [],
                 'attrs': [{'key': k, 'label': l, 'type': t} for k, l, t in attrs], 'confirm': []}
            if unit:
                e['unit'] = unit
            return e
        return [s('aps', 'Wi-Fi access points seen', [('hidden', 'Hidden networks', 'number'), ('open', 'Open networks', 'number'), ('wpa3', 'WPA3 networks', 'number')]),
                s('stations', 'Wi-Fi stations seen', [('randomised', 'Randomised addresses', 'number')]),
                s('busiest', 'Busiest Wi-Fi channel', [('util', 'Utilisation', 'number')]),
                s('quietest', 'Quietest Wi-Fi channel', [('util', 'Utilisation', 'number')]),
                s('own_util', 'Own Wi-Fi channel utilisation', [('channel', 'Channel', 'number')], '%'),
                s('alerts', 'Wi-Fi security alerts', [('last_kind', 'Last alert', 'text'), ('last_text', 'What happened', 'text'), ('last_at', 'When', 'number')])]

    def states(self):
        if not self.on:
            return {}
        last = next((a for a in self.alerts if a['level'] != 'info'), None)
        st = lambda v, a: {'available': True, 'value': v, 'busy': False, 'attrs': a, 'last': None}
        return {'wifisniff.aps': st(len(self.aps), {'hidden': 1, 'open': 2, 'wpa3': 3}),
                'wifisniff.stations': st(len(self.clients), {'randomised': sum(c['random'] for c in self.clients)}),
                'wifisniff.busiest': st(6, {'util': 46.0}), 'wifisniff.quietest': st(13, {'util': 4.5}),
                'wifisniff.own_util': st(46.0, {'channel': 6}),
                'wifisniff.alerts': st(sum(1 for a in self.alerts if a['level'] != 'info'),
                                       {'last_kind': last['kind'] if last else None, 'last_text': last['text'] if last else None, 'last_at': last['at'] if last else None})}

    def pcap(self):
        """A small, valid pcap (radiotap): beacons of the access points above, headers only for data."""
        out = struct.pack('<IHHiIII', 0xA1B2C3D4, 2, 4, 0, 0, 16 + 512, 127)
        t = int(time.time()) - 60
        for i, a in enumerate(self.aps):
            b = bytes.fromhex(a['bssid'].replace(':', ''))
            frame = b'\x80\x00\x00\x00' + b'\xff' * 6 + b + b + b'\x10\x00' + bytes(8) + b'\x64\x00\x31\x04'
            ssid = a['ssid'].encode()
            frame += bytes([0, len(ssid)]) + ssid + bytes([3, 1, a['ch']])
            rt = struct.pack('<BBHIBxHHbb', 0, 0, 16, 0x6A, 0, 2407 + 5 * a['ch'], 0x00C0, a['rssi'], -95)
            out += struct.pack('<IIII', t + i, 0, len(rt) + len(frame), len(rt) + len(frame)) + rt + frame
        return out

    def api(self, p, body, enabled_field, eth_up):
        if p == '/m/wifisniff':
            s = dict(self.settings, enabled=self.on)
            return 200, {'ok': True, 'module': dict(MOD, enabled=self.on), 'schema': self.schema(enabled_field), 'settings': s, 'items': [],
                         'entities': self.entities(), 'states': self.states(), 'discover': {}}
        if p == '/m/wifisniff/x/mock_nvs_full' and body is not None:
            self.nvs_full = bool(body.get('on', True))
            return 200, {'ok': True}
        if p == '/m/wifisniff/settings' and body is not None and self.nvs_full:
            # as mod_wifisniff.cpp's settingsSet() when NVS refuses the write: 400, nothing changed
            return 400, {'ok': False, 'error': 'the settings could not be stored (NVS full or out of memory): nothing changed, try again'}
        if p in ('/m/wifisniff/enabled', '/m/wifisniff/settings') and body is not None:
            if 'enabled' in body:
                code, r = self.set_mode('sniffer' if body.get('enabled') else 'client', eth_up)
                if code != 200:
                    return code, r
            for k, v in body.items():
                if k in self.settings:
                    self.settings[k] = v
            return 200, {'ok': True, 'enabled': self.on, 'reboot': False}
        if p == '/m/wifisniff/x/status':
            if self.on:
                self.tick()
            return 200, dict(self.status(eth_up), ok=True)
        if not self.on and p.startswith('/m/wifisniff/x/') and p[15:] in ('aps', 'clients', 'channels', 'alerts'):
            return 200, {'ok': True, 'running': False, 'items': []}
        if p == '/m/wifisniff/x/aps':
            return 200, {'ok': True, 'running': True, 'items': self.aps}
        if p == '/m/wifisniff/x/clients':
            items = [dict(c, probes=c['probes'] if self.settings['show_probes'] else None) for c in self.clients]
            return 200, {'ok': True, 'running': True, 'probes_shown': self.settings['show_probes'], 'items': items}
        if p == '/m/wifisniff/x/channels':
            return 200, dict(self.channels(), ok=True)
        if p == '/m/wifisniff/x/alerts':
            for a in self.alerts:
                a['ago'] = int(time.time()) - a['at']
            pk = {k: sum(1 for a in self.alerts if a['kind'] == k) for k in KINDS}
            return 200, {'ok': True, 'running': True, 'seq': len(self.alerts), 'items': self.alerts, 'per_kind': pk,
                         'eapol': 4 if self.alerts else 0, 'sent': sum(1 for a in self.alerts if a['level'] != 'info'), 'held_back': 0}
        if p == '/m/wifisniff/x/trust' and body is not None:
            for a in self.aps:
                if a['bssid'] == body.get('bssid'):
                    a['trusted'] = body.get('trusted', True)
            return 200, {'ok': True, 'trusted': body.get('trusted', True)}
        if p == '/m/wifisniff/x/own':   # (PROTOCOL.md 18.5) what ZIGMon sent, as the firmware's x/own lists it
            if not self.own:
                return 200, {'ok': True, 'have': False}
            heard = [a['bssid'].upper() for a in sorted(self.aps, key=lambda a: -a['rssi']) if a.get('own')]
            return 200, {'ok': True, 'have': True, 'ago': self.own['ago'], 'ssids': self.own['ssid_list'],
                         'aps': [{'name': 'Hall AP', 'mac': '04:00:5E:10:20:30'}, {'name': 'Attic AP', 'mac': '04:00:5E:10:20:32'}],
                         'heard': heard, 'channels': self.own['channels']}
        if p == '/m/wifisniff/x/own_refresh' and body is not None:
            return 200, {'ok': True}
        if p == '/m/wifisniff/x/clear_alerts' and body is not None:   # (1.5.5)
            n = len(self.alerts)
            self.alerts = []
            return 200, {'ok': True, 'cleared': n}
        if p == '/m/wifisniff/x/clear' and body is not None:
            self.aps, self.clients, self.alerts = [], [], []
            return 200, {'ok': True}
        return 404, {'ok': False, 'error': 'not found'}
