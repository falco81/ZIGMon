"""(1.11.0) The Bluetooth sniffer (module blesniff) in the web mock (esp32/tests/webmock.py), answering its web calls as
the spec gives them (status, devices, alerts, clear, clear_alerts, trust; the blepcap download). States:
"blesniff" (on and listening, the EFR32 feeding the scanner: phones, earbuds, sensors, beacons, five trackers - an AirTag
separated from its owner following for 26 min, a SmartTag trusted, a Tile ZIGMon knows - popup spam, an advertising
flood, a device using the name of one of yours), "blesniff-off" (switched off), "blesniff-wait" (switched on, the
scanner not running), "blesniff-empty" (on, listening, nothing heard yet), "blesniff-nopsram" (on, a board without
PSRAM: 48 devices, no pcap). In every other state the module is not listed. Every name and address here is made up."""
import random
import struct
import time

MODES = ('blesniff', 'blesniff-off', 'blesniff-wait', 'blesniff-empty', 'blesniff-nopsram')
MOD = {'id': 'blesniff', 'name': 'Bluetooth sniffer', 'version': '1.0.0', 'icon': 'bluetooth',
       'description': 'Every Bluetooth advertiser around: phones, earbuds, sensors, beacons and trackers; alerts for a tracker '
                      'following you, popup spam, advertising floods and impersonation; a pcap of the adverts.'}
KW = {'airtag': 'Apple AirTag', 'findmy': 'Apple Find My accessory', 'apple': 'Apple device', 'airpods': 'AirPods', 'ibeacon': 'iBeacon',
      'eddystone': 'Eddystone beacon', 'smarttag': 'Samsung SmartTag', 'samsung': 'Samsung device', 'tile': 'Tile tracker',
      'chipolo': 'Chipolo tracker', 'fastpair': 'Google Fast Pair', 'swiftpair': 'Microsoft Swift Pair', 'mibeacon': 'Xiaomi MiBeacon',
      'bthome': 'BTHome sensor', 'shelly': 'Shelly BLU', 'govee': 'Govee sensor', 'hid': 'Keyboard / mouse', 'heart': 'Heart-rate sensor',
      'generic': 'Bluetooth device'}
TRACKERS = ('airtag', 'findmy', 'smarttag', 'tile', 'chipolo')
LEVEL = {'tracker_following': 'crit', 'ble_spam': 'crit', 'impersonation': 'crit', 'adv_flood': 'warn', 'new_tracker': 'info', 'new_device': 'info'}


def _dev(mac, addr, kind, rssi, first, last, rate, name=None, vendor=None, company=None, services=(), tx=None, disc=False, **kw):
    d = {'mac': mac, 'addr': addr, 'kind': kind, 'kind_words': KW[kind], 'tracker': kind in TRACKERS, 'rssi': rssi,
         'rssi_min': rssi - 6, 'rssi_max': rssi + 4, 'rate': rate, 'adverts': int(rate * first) + 3, 'services': list(services),
         'discoverable': disc, 'first': first, 'last': last, 'trusted': False}
    if name:
        d['name'] = name
    if vendor:
        d['vendor'] = vendor
    if company is not None:
        d['company'] = company
    if tx is not None:
        d['tx'] = tx
    d.update(kw)
    return d


class Ble:
    def __init__(self, mode):
        self.mode = mode
        self.listed = mode in MODES
        self.on = mode in MODES and mode != 'blesniff-off'
        self.running = self.on and mode != 'blesniff-wait'
        self.t0 = time.time()
        self.rnd = random.Random(587)
        self.posts = []
        self.settings = {'active': False, 'scan_window': 10, 'scan_period': 10, 'tracker_minutes': 20, 'tracker_gap': 10, 'spam_threshold': 20,
                         'flood_threshold': 60, 'alert_hold': 600, 'new_alerts': False, 'learn': 10, 'alerts_zigmon': True, 'share_macs': False,
                         'pcap': mode != 'blesniff-nopsram', 'trusted': 'C4:7A:10:3E:55:02'}
        self.devices = [] if mode in ('blesniff-empty', 'blesniff-off', 'blesniff-wait') else self._devices()
        now = int(time.time())
        self.alerts = []
        if mode == 'blesniff':
            self._alert('new_tracker', 'D2:41:8C:6E:19:A7', None, 1, 'A new tracker: Apple AirTag (separated from its owner), signal -63 dBm', now - 1580)
            self._alert('new_tracker', 'E9:12:7B:44:0C:3D', None, 1, 'A new tracker: Apple Find My accessory, signal -78 dBm', now - 480)
            self._alert('adv_flood', None, None, 74, 'Bluetooth advertising flood: 74 new addresses in 10 s', now - 1200)
            self._alert('ble_spam', None, None, 37, 'Bluetooth popup spam: 37 addresses in 10 s (Apple pairing popups)', now - 900)
            self._alert('impersonation', '00:1A:7D:DA:71:13', 'Kitchen sensor', 1,
                        'Something is using the name of your device "Kitchen sensor" from another address', now - 300)
            self._alert('tracker_following', 'D2:41:8C:6E:19:A7', None, 1,
                        'Unknown AirTag (separated from its owner) near the gateway for 23 min, signal -61 dBm', now - 120)

    def _alert(self, kind, mac, name, count, text, at):
        a = {'seq': len(self.alerts) + 1, 'at': at, 'ago': int(time.time()) - at, 'kind': kind, 'level': LEVEL[kind], 'count': count, 'text': text}
        if mac:
            a['mac'] = mac
        if name:
            a['name'] = name
        self.alerts.insert(0, a)

    def _devices(self):
        D = [
            # the trackers: an AirTag separated from its owner (26 min near), a Find My accessory (8 min), a SmartTag trusted,
            # a Tile ZIGMon knows, a Chipolo just heard
            _dev('D2:41:8C:6E:19:A7', 'static', 'airtag', -61, 1560, 2, 0.5, vendor='Apple', company=0x004C, separated=True),
            _dev('E9:12:7B:44:0C:3D', 'static', 'findmy', -78, 490, 6, 0.5, vendor='Apple', company=0x004C),
            _dev('C4:7A:10:3E:55:02', 'static', 'smarttag', -70, 7200, 3, 1.0, name='Keys', vendor='Samsung', company=0x0075, services=['0xFD5A'], trusted=True),
            _dev('F1:3C:2A:9B:70:44', 'static', 'tile', -74, 5400, 9, 0.3, name='Tile', services=['0xFEED'],
                 zigmon={'name': 'Backpack Tile', 'via': 'ble', 'match': 'exact', 'text': 'Backpack Tile (ZIGMon, Bluetooth)'}),
            _dev('CB:88:01:5D:2E:6F', 'static', 'chipolo', -86, 95, 40, 0.2, name='CHIPOLO', services=['0xFE33']),
            # phones, watches, earbuds, computers
            _dev('5A:3F:91:0C:7E:21', 'rpa', 'apple', -55, 3300, 0, 4.1, vendor='Apple', company=0x004C, tx=12),
            _dev('6D:22:4B:E0:19:88', 'rpa', 'airpods', -66, 1900, 1, 3.2, vendor='Apple', company=0x004C),
            _dev('4C:10:7E:A2:33:05', 'rpa', 'apple', -81, 300, 14, 1.9, vendor='Apple', company=0x004C),
            _dev('7B:5E:0A:61:C4:D9', 'rpa', 'samsung', -72, 2600, 2, 2.0, name='Galaxy Watch6 (A1B2)', vendor='Samsung', company=0x0075, disc=True),
            _dev('49:8F:23:D0:6A:12', 'rpa', 'fastpair', -68, 800, 4, 1.4, name='Pixel Buds Pro', vendor='Google', company=0x00E0, services=['0xFE2C']),
            _dev('E4:6C:9A:15:2B:70', 'static', 'hid', -59, 7100, 1, 0.9, name='MX Anywhere 3', vendor='Logitech', company=0x01DA,
                 services=['0x1812', '0x180F'], disc=True, tx=4),
            _dev('3E:91:5D:07:A8:BC', 'rpa', 'swiftpair', -79, 60, 8, 1.1, name='Surface Pen', vendor='Microsoft', company=0x0006),
            _dev('D8:4A:62:19:F0:3E', 'static', 'heart', -83, 420, 22, 1.0, name='Polar H10 8C2F', vendor='Polar', company=0x006B, services=['0x180D', '0x180F']),
            # the home's sensors (ZIGMon knows some), one impostor using a name of theirs
            _dev('A4:C1:38:5B:2E:10', 'public', 'mibeacon', -64, 7200, 3, 0.6, name='Kitchen sensor', vendor='Xiaomi', company=0x038F, services=['0xFE95'],
                 zigmon={'name': 'Kitchen sensor', 'via': 'blesense', 'match': 'exact', 'text': 'Kitchen sensor (ZIGMon, BLE sensors)'}),
            _dev('00:1A:7D:DA:71:13', 'public', 'generic', -58, 310, 5, 6.0, name='Kitchen sensor', vendor='Company 0x0F0F'),
            _dev('7C:C6:B6:61:0A:2D', 'public', 'shelly', -69, 7000, 4, 0.4, name='SBHT-003C', vendor='Shelly (Allterco)', company=0x0BA9, services=['0xFCD2']),
            _dev('A4:C1:38:9E:44:F1', 'public', 'govee', -77, 6900, 11, 0.5, name='GVH5075_44F1', vendor='Govee', company=0xEC88),
            _dev('38:1F:8D:22:B0:5E', 'public', 'bthome', -73, 6400, 7, 0.3, name='Balcony climate', services=['0xFCD2'],
                 zigmon={'name': 'Balcony climate', 'via': 'blesense', 'match': 'exact', 'text': 'Balcony climate (ZIGMon, BLE sensors)'}),
            _dev('DC:23:4D:8E:01:77', 'public', 'generic', -88, 4100, 30, 0.2, name='LED strip', vendor='Telink', company=0x0211),
            # beacons
            _dev('E2:5B:09:73:41:C8', 'static', 'eddystone', -80, 7100, 2, 1.0, services=['0xFEAA'], tx=-12),
            _dev('F7:01:2C:90:3D:5A', 'static', 'ibeacon', -84, 7150, 5, 1.0, vendor='Apple', company=0x004C),
            # randomised, nameless
            _dev('1B:7E:42:C0:9D:33', 'nrpa', 'generic', -90, 40, 38, 0.6),
            _dev('2F:04:D1:8A:65:E7', 'nrpa', 'generic', -87, 25, 12, 0.8, vendor='Microsoft', company=0x0006),
            _dev('68:3A:C2:11:F4:0B', 'rpa', 'apple', -91, 15, 15, 0.4, vendor='Apple', company=0x004C),
        ]
        return D

    def module_entry(self):
        if not self.on:
            return dict(MOD, enabled=False, overview={'text': 'Switched off', 'level': 'off'})
        if not self.running:
            return dict(MOD, enabled=True, overview={'text': 'Bluetooth sniffer: waiting for the scanner', 'level': 'warn'})
        crit = any(a['level'] == 'crit' and int(time.time()) - a['at'] < 600 for a in self.alerts)
        trk = sum(1 for d in self.devices if d['tracker'])
        return dict(MOD, enabled=True, overview={'text': 'Bluetooth sniffer: %d devices, %d trackers' % (len(self.devices), trk), 'level': 'crit' if crit else 'ok'})

    def schema(self, enabled_field):
        def f(k, l, t, h=None, **kw):
            d = {'key': k, 'label': l, 'type': t}
            if h:
                d['help'] = h
            d.update(kw)
            return d
        return {'settings': [
            enabled_field,
            f('active', 'Active scan (ask for names)', 'bool', 'Off by default: asks every device for its scan response, its name. Costs their batteries a little.'),
            f('scan_window', 'Scan window', 'number', 'How long of every period the scanner listens for this module.', min=1, max=60, unit='s'),
            f('scan_period', 'Scan period', 'number', 'Window = period: all the time.', min=1, max=600, unit='s'),
            f('tracker_minutes', 'Tracker alert after', 'number', 'A tracker that is not yours heard this long without a long gap.', min=5, max=240, unit='min'),
            f('tracker_gap', 'Longest gap', 'number', 'Unheard for longer: it starts again.', min=1, max=60, unit='min'),
            f('spam_threshold', 'Popup spam from', 'number', 'Distinct addresses with pairing popups in 10 s.', min=5, max=200, unit='addresses/10 s'),
            f('flood_threshold', 'Advertising flood from', 'number', 'New addresses in 10 s.', min=10, max=500, unit='new/10 s'),
            f('alert_hold', 'The same alert again after', 'number', None, min=60, max=3600, unit='s'),
            f('new_alerts', 'Note new devices', 'bool', 'An info alert for each new stable-address device after the learning time.'),
            f('learn', 'Learning time', 'number', 'After switching on, devices heard are not "new".', min=0, max=120, unit='min'),
            f('alerts_zigmon', 'Security alerts to ZIGMon', 'bool', 'Warnings and critical alerts as ZIGMon security events.'),
            f('share_macs', 'Send addresses to ZIGMon', 'bool', 'Off (default): counts only.'),
            f('pcap', 'Keep adverts for the pcap download', 'bool', 'A ring of 64 KB in PSRAM.'),
            f('trusted', 'Trusted devices', 'text', 'Addresses, comma-separated (up to 32): never a tracker alert.', max=600, placeholder='AA:BB:CC:DD:EE:FF, ...')]}

    def tick(self):
        r = self.rnd
        for d in self.devices:
            d['rssi'] = max(-95, min(-40, d['rssi'] + r.choice((-1, 0, 0, 1))))
            d['rssi_min'], d['rssi_max'] = min(d['rssi_min'], d['rssi']), max(d['rssi_max'], d['rssi'])
            d['adverts'] += int(d['rate'] * 2)

    def pcap_state(self):
        psram = self.mode != 'blesniff-nopsram'
        on = self.running and psram and bool(self.settings['pcap'])
        n = len(self.devices) * 37 if on else 0
        return {'on': on, 'setting': bool(self.settings['pcap']), 'psram': psram, 'capacity': 65536 if on else 0, 'bytes': n * 41, 'records': n}

    def status(self):
        if not self.on:
            return {'running': False, 'why': 'switched off', 'pcap': self.pcap_state(), 'capacity': 0}
        if not self.running:
            return {'running': False, 'why': 'waiting for the Bluetooth scanner (Bluetooth starts after Wi-Fi).', 'devices': 0, 'capacity': 384,
                    'pcap': self.pcap_state()}
        el = int(time.time() - self.t0)
        now = [d for d in self.devices if d['last'] < 60]
        kinds = {}
        for d in self.devices:
            kinds[d['kind']] = kinds.get(d['kind'], 0) + 1
        hist = []
        if self.devices:
            import math
            for t in range(60):
                hist.append({'t': t, 'devices': int(21 + 5 * math.sin(t / 7.0) + (3 if 18 <= t <= 22 else 0)),
                             'rate': round(26 + 9 * math.sin(t / 5.0 + 1) + (60 if t == 15 else 0) + (25 if 19 <= t <= 20 else 0), 1)})
        nop = self.mode == 'blesniff-nopsram'
        return {'running': True, 'devices': len(self.devices), 'now': len(now), 'trackers': sum(1 for d in self.devices if d['tracker']),
                'randomised': sum(1 for d in self.devices if d['addr'] in ('rpa', 'nrpa')),
                'adverts_s': round(sum(d['rate'] for d in now), 1) if self.devices else 0.0,
                'adverts_total': 184213 + el * 30 if self.devices else 0, 'dropped': 3 if self.devices else 0, 'capacity': 48 if nop else 384,
                'scan': {'active': self.settings['active'], 'window': self.settings['scan_window'], 'period': self.settings['scan_period'],
                         'duty_pct': int(100 * self.settings['scan_window'] / max(1, self.settings['scan_period'])), 'efr': self.mode == 'blesniff'},
                'pcap': self.pcap_state(), 'since': 7260 + el, 'learn_left': 0 if self.devices else 540, 'history': hist,
                'kinds': [{'kind': k, 'words': KW[k], 'n': n} for k, n in sorted(kinds.items())],
                'alerts_n': sum(1 for a in self.alerts if a['level'] != 'info')}

    def pcap(self):
        """A small, valid pcap (link type 251): an ADV_NONCONN_IND per device, its name as the AdvData."""
        out = struct.pack('<IHHiIII', 0xA1B2C3D4, 2, 4, 0, 0, 255, 251)
        t = int(time.time()) - 60
        for i, d in enumerate(self.devices):
            adva = bytes.fromhex(d['mac'].replace(':', ''))[::-1]
            data = b'\x02\x01\x06'
            if d.get('name'):
                n = d['name'].encode()[:20]
                data += bytes([len(n) + 1, 0x09]) + n
            pdu = bytes([0x02 | (0x40 if d['addr'] != 'public' else 0), 6 + len(data)]) + adva + data
            pkt = struct.pack('<I', 0x8E89BED6) + pdu + b'\x00\x00\x00'
            out += struct.pack('<IIII', t + i, 0, len(pkt), len(pkt)) + pkt
        return out

    def api(self, p, body, enabled_field):
        if p == '/m/blesniff':
            return 200, {'ok': True, 'module': dict(MOD, enabled=self.on), 'schema': self.schema(enabled_field),
                         'settings': dict(self.settings, enabled=self.on), 'items': [], 'entities': [], 'states': {}, 'discover': {}}
        if p == '/m/blesniff/x/mock_posts':   # (mock only) what the page posted
            return 200, {'ok': True, 'posts': self.posts}
        if p in ('/m/blesniff/enabled', '/m/blesniff/settings') and body is not None:
            self.posts.append({'call': p.rsplit('/', 1)[1], 'body': body})
            if 'enabled' in body:
                self.on = bool(body['enabled'])
                self.running = self.on
                if self.on and not self.devices and self.mode != 'blesniff-empty':
                    self.devices = self._devices()
            for k, v in body.items():
                if k in self.settings:
                    self.settings[k] = v
            return 200, {'ok': True, 'enabled': self.on, 'reboot': False}
        if p == '/m/blesniff/x/status':
            if self.running:
                self.tick()
            return 200, dict(self.status(), ok=True)
        if p in ('/m/blesniff/x/devices', '/m/blesniff/x/alerts') and not self.running:
            return 200, {'ok': True, 'running': False, 'items': []}
        if p == '/m/blesniff/x/devices':
            return 200, {'ok': True, 'running': True, 'items': sorted(self.devices, key=lambda d: -d['rssi'])}
        if p == '/m/blesniff/x/alerts':
            for a in self.alerts:
                a['ago'] = int(time.time()) - a['at']
            tk = {}
            for a in self.alerts:
                tk[a['kind']] = tk.get(a['kind'], 0) + 1
            return 200, {'ok': True, 'items': self.alerts, 'total_by_kind': tk}
        if p == '/m/blesniff/x/trust' and body is not None:
            self.posts.append({'call': 'trust', 'body': body})
            for d in self.devices:
                if d['mac'].upper() == str(body.get('mac', '')).upper():
                    d['trusted'] = bool(body.get('trusted', True))
            return 200, {'ok': True, 'trusted': bool(body.get('trusted', True))}
        if p == '/m/blesniff/x/clear_alerts' and body is not None:
            self.posts.append({'call': 'clear_alerts', 'body': body})
            n = len(self.alerts)
            self.alerts = []
            return 200, {'ok': True, 'cleared': n}
        if p == '/m/blesniff/x/clear' and body is not None:
            self.posts.append({'call': 'clear', 'body': body})
            self.devices = []
            return 200, {'ok': True}
        return 404, {'ok': False, 'error': 'not found'}
