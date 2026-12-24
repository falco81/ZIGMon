"""(1.11.0) The Bluetooth sniffer (module blesniff) in the web mock (esp32/tests/webmock.py), answering its web calls as
the spec gives them (status, devices, alerts, clear, clear_alerts, trust; the blepcap download). States:
"blesniff" (on and listening, the EFR32 feeding the scanner: phones, earbuds, sensors, beacons, five trackers - an AirTag
separated from its owner following for 26 min, a SmartTag trusted, a Tile ZIGMon knows - popup spam, an advertising
flood, a device using the name of one of yours; (PROTOCOL.md 23.7/23.8) devices whose advertisements carry readings - a BTHome
thermometer set up in BLE sensors here, a Govee, a Ruuvi, an Eddystone TLM beacon, an iBeacon, a Shelly BLU encrypted
without a key here, a MiBeacon ZIGMon has - each with its device sheet (x/device), and ZIGMon's list of yours), "blesniff-off" (switched off), "blesniff-wait" (switched on, the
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
        self.refreshed = 0   # (mock only) "Refresh now": the list a moment old again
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
                 zigmon={'name': 'Backpack Tile', 'via': 'ble', 'match': 'exact', 'gw': 'Hall gateway', 'text': 'Already added on Hall gateway as Backpack Tile'}),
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
                 reading='21.4 °C · 48 %', zigmon={'name': 'Kitchen sensor', 'via': 'ble', 'match': 'exact', 'gw': 'Hall gateway',
                                                   'text': 'Already added on Hall gateway as Kitchen sensor'}),
            _dev('00:1A:7D:DA:71:13', 'public', 'generic', -58, 310, 5, 6.0, name='Kitchen sensor', vendor='Company 0x0F0F'),
            _dev('7C:C6:B6:61:0A:2D', 'public', 'shelly', -69, 7000, 4, 0.4, name='SBHT-003C', vendor='Shelly (Allterco)', company=0x0BA9, services=['0xFCD2'],
                 reading='encrypted'),
            _dev('A4:C1:38:9E:44:F1', 'public', 'govee', -77, 6900, 11, 0.5, name='GVH5075_44F1', vendor='Govee', company=0xEC88, reading='22.5 °C · 45 % · 89 %'),
            _dev('38:1F:8D:22:B0:5E', 'public', 'bthome', -73, 6400, 7, 0.3, name='Balcony climate', services=['0xFCD2'],
                 reading='25.1 °C · 51 % · 93 % · Window on',
                 configured={'module': 'blesense', 'name': 'Balcony climate', 'key_set': False}),
            _dev('D5:4F:2A:61:0C:88', 'static', 'generic', -76, 4100, 3, 1.0, name='Ruuvi 4F2A', vendor='Ruuvi', company=0x0499,
                 reading='24.30 °C · 53.5 % · 1000.4 hPa'),
            # beacons
            _dev('E2:5B:09:73:41:C8', 'static', 'eddystone', -80, 7100, 2, 1.0, services=['0xFEAA'], tx=-12, reading='3.00 V · 21.5 °C'),
            _dev('F7:01:2C:90:3D:5A', 'static', 'ibeacon', -84, 7150, 5, 1.0, vendor='Apple', company=0x004C, reading='iBeacon 1 / 2'),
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

    def zigmon(self):
        """(PROTOCOL.md 23.8) What ZIGMon gave this gateway: its list of yours (none in the empty state)."""
        if self.mode == 'blesniff-empty':
            return {'have': False, 'count': 0, 'gateways': 0, 'zigbee': 0, 'shelly': 0, 'ble': 0, 'heard_now': 0, 'yours_now': 0}
        mine = sum(1 for d in self.devices if (d.get('zigmon') or d.get('configured')) and d['last'] < 60) if self.running else 0
        return {'have': True, 'count': 23, 'gateways': 2, 'zigbee': 12, 'shelly': 6, 'ble': 3, 'ago': 260 - self.refreshed, 'heard_now': 2 if self.running else 0,
                'yours_now': mine}

    def status(self):
        if not self.on:
            return {'running': False, 'why': 'switched off', 'pcap': self.pcap_state(), 'capacity': 0, 'zigmon': self.zigmon()}
        if not self.running:
            return {'running': False, 'why': 'waiting for the Bluetooth scanner (Bluetooth starts after Wi-Fi).', 'devices': 0, 'capacity': 384,
                    'pcap': self.pcap_state(), 'zigmon': self.zigmon()}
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
                'alerts_n': sum(1 for a in self.alerts if a['level'] != 'info'), 'zigmon': self.zigmon()}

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
        if p == '/m/blesniff/x/device' and body is not None:   # (PROTOCOL.md 23.7) one device's sheet
            self.posts.append({'call': 'device', 'body': body})
            d = next((x for x in self.devices if x['mac'].upper() == str(body.get('mac', '')).upper()), None)
            if not self.running or not d:
                return 404, {'ok': False, 'error': 'not heard (or no longer in the table)'}
            return 200, {'ok': True, 'running': True, 'device': dict(d, rssi_last=d['rssi'] + 1, decoded=decoded(d))}
        if p == '/m/blesniff/x/known_refresh' and body is not None:   # (PROTOCOL.md 23.8)
            self.posts.append({'call': 'known_refresh', 'body': body})
            self.refreshed = 255
            return 200, {'ok': True, 'asked': True}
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


# ---- (PROTOCOL.md 23.7) the device sheets: what the firmware's ble_decode.cpp writes, for the devices above ---------
def _v(k, label, v, unit, d):
    o = {'k': k, 'label': label, 'v': v, 'd': d}
    if unit:
        o['unit'] = unit
    return o


def _adv(hexs, ago=2, name=None, sd=None, mf=None, flags=None, **kw):
    a = {'ago': ago, 'len': len(hexs) // 2, 'hex': hexs}
    if name:
        a['name'], a['name_complete'] = name, True
    if flags is not None:
        a['flags'] = {'v': flags, 'words': [w for b, w in ((0, 'LE limited discoverable'), (1, 'LE general discoverable'), (2, 'BR/EDR not supported'))
                                            if flags & (1 << b)]}
    if sd:
        a['service_data'] = sd
    if mf:
        a['manufacturer'] = mf
    a.update(kw)
    return a


def decoded(d):
    m = d['mac']
    ident = {'category': 'unknown'}
    if d.get('vendor'):
        ident['maker'] = d['vendor']
    out = {'ident': ident}
    if m == '38:1F:8D:22:B0:5E':      # a BTHome thermometer, plain, set up in BLE sensors here
        ident.update(what='Door/window sensor (BTHome)', category='sensor')
        out['readings'] = {'source': 'bthome', 'source_words': 'BTHome v2', 'state': 'plain', 'values': [
            _v('temperature', 'Temperature', 25.06, '°C', 2), _v('humidity', 'Humidity', 50.55, '%', 2), _v('battery', 'Battery', 93, '%', 0)],
            'binary': [{'k': 'window', 'label': 'Window', 'on': True}], 'events': [{'k': 'button', 'n': 1, 'v': 'press'}], 'packet_id': 42}
        out['adv'] = _adv('020106100942616C636F6E7920636C696D6174651216D2FC40002A02CA0903BF13015D2D013A01', name='Balcony climate', flags=6,
                          sd=[{'uuid': '0xFCD2', 'name': 'BTHome', 'hex': '40002A02CA0903BF13015D2D013A01'}])
    elif m == 'A4:C1:38:9E:44:F1':    # Govee H5075
        ident.update(what='Thermometer (Govee H5075)', category='sensor')
        out['readings'] = {'source': 'govee', 'source_words': 'Govee', 'model': 'H5075', 'state': 'plain', 'values': [
            _v('temperature', 'Temperature', 22.5, '°C', 1), _v('humidity', 'Humidity', 45.0, '%', 1), _v('battery', 'Battery', 89, '%', 0)]}
        out['adv'] = _adv('0D094756483530373535F34345F310909FF88EC000370AA5900', name='GVH5075_44F1',
                          mf=[{'company': '0xEC88', 'hex': '000370AA5900'}])
    elif m == 'D5:4F:2A:61:0C:88':    # Ruuvi RAWv2
        out['readings'] = {'source': 'ruuvi', 'source_words': 'Ruuvi RAWv2 (format 5)', 'model': 'RuuviTag', 'state': 'plain', 'values': [
            _v('temperature', 'Temperature', 24.3, '°C', 2), _v('humidity', 'Humidity', 53.49, '%', 2), _v('pressure', 'Pressure', 1000.44, 'hPa', 2),
            _v('voltage', 'Battery', 2.977, 'V', 3), _v('accel_x', 'Acceleration X', 0.004, 'g', 3), _v('accel_y', 'Acceleration Y', -0.004, 'g', 3),
            _v('accel_z', 'Acceleration Z', 1.036, 'g', 3), _v('tx_power', 'TX power', 4, 'dBm', 0), _v('movement', 'Movements', 66, None, 0)], 'packet_id': 205}
        out['adv'] = _adv('0201061BFF99040512FC5394C37C0004FFFC040CAC364200CDD54F2A610C88', flags=6,
                          mf=[{'company': '0x0499', 'vendor': 'Ruuvi', 'hex': '0512FC5394C37C0004FFFC040CAC364200CDD54F2A610C88'}])
    elif m == 'E2:5B:09:73:41:C8':    # Eddystone TLM
        ident.update(what='Eddystone TLM', category='beacon')
        out['beacon'] = {'type': 'eddystone_tlm', 'words': 'Eddystone TLM (telemetry)', 'values': [
            _v('voltage', 'Battery', 3.0, 'V', 2), _v('temperature', 'Temperature', 21.5, '°C', 1), _v('adverts', 'Adverts sent', 12345, None, 0),
            _v('uptime', 'Uptime', 1000, 's', 0)]}
        out['adv'] = _adv('0303AAFE1116AAFE20000BB8158000003039000027100A0AF4', flags=None, tx=-12,
                          sd=[{'uuid': '0xFEAA', 'name': 'Eddystone', 'hex': '20000BB8158000003039000027100A0A'}],
                          services=[{'uuid': '0xFEAA', 'name': 'Eddystone'}])
        out['data_adv'] = dict(out['adv'], ago=9)
        out['adv'] = _adv('0303AAFE1516AAFE00F4A0A1A2A3A4A5A6A7A8A9AAABACADAEAF', sd=[{'uuid': '0xFEAA', 'name': 'Eddystone', 'hex': '00F4A0A1A2A3A4A5A6A7A8A9AAABACADAEAF'}])
    elif m == 'F7:01:2C:90:3D:5A':    # iBeacon
        ident.update(what='iBeacon', category='beacon')
        out['beacon'] = {'type': 'ibeacon', 'words': 'iBeacon', 'uuid': '11111111-1111-1111-1111-111111111111', 'major': 1, 'minor': 2, 'power': -59}
        out['adv'] = _adv('0201061AFF4C000215111111111111111111111111111111110001000' + '2C5', flags=6,
                          mf=[{'company': '0x004C', 'vendor': 'Apple', 'hex': '0215111111111111111111111111111111110001000' + '2C5'}])
    elif m == '7C:C6:B6:61:0A:2D':    # a Shelly BLU H&T, encrypted, no key on this gateway
        ident.update(what='Shelly BLU H&T', category='sensor')
        out['readings'] = {'source': 'bthome', 'source_words': 'BTHome v2', 'model': 'Shelly BLU H&T', 'encryption': 'BTHome', 'key_on_gateway': False,
                           'state': 'encrypted', 'counter': 261}
        out['adv'] = _adv('0201060A09534248542D303033431316D2FC41A1B2C3D4E5F605010000DEADBEEF', name='SBHT-003C', flags=6,
                          sd=[{'uuid': '0xFCD2', 'name': 'BTHome', 'hex': '41A1B2C3D4E5F605010000DEADBEEF'}])
    elif m == 'A4:C1:38:5B:2E:10':    # a MiBeacon thermometer, plain (ATC-flashed): ZIGMon has it
        ident.update(what='Thermometer (Xiaomi LYWSD03MMC)', category='sensor')
        out['readings'] = {'source': 'mibeacon', 'source_words': 'Xiaomi MiBeacon', 'model': 'LYWSD03MMC', 'state': 'plain', 'values': [
            _v('temperature', 'Temperature', 21.4, '°C', 1), _v('humidity', 'Humidity', 48.0, '%', 1)]}
        out['adv'] = _adv('151695FE5030', name='Kitchen sensor', sd=[{'uuid': '0xFE95', 'name': 'MiBeacon', 'hex': '5030'}])
    else:
        hexs = '020106' + ''.join('%02X' % b for b in (d.get('name') or 'x').encode()[:20])
        out['adv'] = _adv(hexs, flags=6)
        if d['kind'] in ('apple', 'airpods', 'airtag', 'findmy'):
            out['apple'] = ['Nearby info'] if d['kind'] == 'apple' else ['Find My'] if d['kind'] in ('airtag', 'findmy') else ['Proximity pairing (AirPods / Beats)']
            out['adv']['manufacturer'] = [{'company': '0x004C', 'vendor': 'Apple', 'hex': '1005031C' + 'A1B2C3'}]
    return out
