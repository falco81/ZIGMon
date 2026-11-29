"""(PROTOCOL.md 19) The Bluetooth remote (module blehid) in the web mock (esp32/tests/webmock.py). States: "blehid" (on, a
Samsung TV connected, a PC and a streamer paired), "blehid-pairing" (on, the pairing window open: 87 s left, one host
paired), "blehid-empty" (on, nothing paired yet). Off in every other state. A pad key, a text, Connect, Forget, Rename,
Pair and Stop work here as on the gateway (the host "connects" at once). Every name and address here is made up."""
import time

MODES = ('blehid', 'blehid-pairing', 'blehid-empty')
MOD = {'id': 'blehid', 'name': 'Bluetooth remote', 'version': '1.0.0', 'icon': 'remote',
       'description': 'The gateway as a Bluetooth LE keyboard and remote (HID): arrows, OK, Back, Home, volume, media keys, '
                      'text - for a TV, a streamer or a PC.'}
KEYS = [('up', 'Up', 'pad', 'keyboard', 0x52), ('down', 'Down', 'pad', 'keyboard', 0x51), ('left', 'Left', 'pad', 'keyboard', 0x50),
        ('right', 'Right', 'pad', 'keyboard', 0x4F), ('ok', 'OK / Enter', 'pad', 'keyboard', 0x28),
        ('back', 'Back (AC Back)', 'nav', 'consumer', 0x224), ('home', 'Home (AC Home)', 'nav', 'consumer', 0x223),
        ('menu', 'Menu', 'nav', 'consumer', 0x40), ('esc', 'Escape', 'nav', 'keyboard', 0x29),
        ('volup', 'Volume up', 'sound', 'consumer', 0xE9), ('voldown', 'Volume down', 'sound', 'consumer', 0xEA),
        ('mute', 'Mute', 'sound', 'consumer', 0xE2), ('playpause', 'Play / Pause', 'media', 'consumer', 0xCD),
        ('next', 'Next (Scan Next Track)', 'media', 'consumer', 0xB5), ('prev', 'Previous (Scan Previous Track)', 'media', 'consumer', 0xB6),
        ('chup', 'Channel up', 'channel', 'consumer', 0x9C), ('chdown', 'Channel down', 'channel', 'consumer', 0x9D),
        ('power', 'Power', 'power', 'consumer', 0x30)] + [(str(i), str(i), 'number', 'keyboard', 0x1D + i if i else 0x27) for i in range(10)]
NAMES = [k[0] for k in KEYS]


class Hid:
    def __init__(self, mode):
        self.mode = mode
        self.on = mode in MODES
        now = int(time.time())
        self.settings = {'name': 'ZIGMon Remote', 'pair_seconds': 120, 'profile': 'balanced', 'press_ms': 40, 'type_ms': 15}
        self.hosts = []
        if mode == 'blehid':
            self.hosts = [
                {'id': '6a1f20', 'name': 'Living room TV', 'address': 'F4:7B:09:6A:1F:20', 'random': False, 'paired_at': now - 86400 * 9,
                 'last_seen': now, 'last_key': 'volup'},
                {'id': 'c3d901', 'name': 'Office PC', 'address': 'D8:3B:BF:C3:D9:01', 'random': False, 'paired_at': now - 86400 * 30,
                 'last_seen': now - 3600 * 5},
                {'id': '0e77a4', 'name': 'Bedroom streamer', 'address': 'C2:5A:11:0E:77:A4', 'random': True, 'paired_at': now - 86400 * 2,
                 'last_seen': now - 86400},
            ]
            self.connected = '6a1f20'
        elif mode == 'blehid-pairing':
            self.hosts = [{'id': '6a1f20', 'name': 'Living room TV', 'address': 'F4:7B:09:6A:1F:20', 'random': False,
                           'paired_at': now - 86400 * 9, 'last_seen': now - 600}]
            self.connected = None
        else:
            self.connected = None
        self.preferred = self.connected
        self.pair_until = time.time() + 87 if mode == 'blehid-pairing' else 0
        self.typing_until = 0

    def module_entry(self):
        if not self.on:
            return dict(MOD, enabled=False, overview={'text': 'Switched off', 'level': 'off'})
        c = next((h for h in self.hosts if h['id'] == self.connected), None)
        left = self.left()
        text = ('Pairing as "%s": %d s left' % (self.settings['name'], left)) if left else ('%s connected' % c['name']) if c else \
            ('%d hosts paired, none connected' % len(self.hosts)) if self.hosts else 'No host paired yet'
        return dict(MOD, enabled=True, overview={'text': text, 'level': 'ok' if self.hosts or left else 'warn'})

    def left(self):
        return max(0, int(self.pair_until - time.time() + 0.999)) if self.pair_until else 0

    def schema(self, enabled_field):
        return {'settings': [enabled_field,
                             {'key': 'name', 'label': 'Name', 'type': 'text', 'max': 29,
                              'help': 'What a TV or a computer lists while pairing, and calls the remote afterwards.'},
                             {'key': 'pair_seconds', 'label': 'Pairing window', 'type': 'number', 'min': 30, 'max': 300, 'unit': 's',
                              'help': 'How long "Pair a new device" makes the gateway visible.'},
                             {'key': 'profile', 'label': 'Link timing', 'type': 'select',
                              'help': 'The connection interval the gateway asks the host for (the host decides). Balanced leaves the radio '
                                      'time for the BLE scan and Yeelock; Fast answers a little sooner; Saver keeps the radio quietest.',
                              'options': [{'value': 'balanced', 'label': 'Balanced (30-50 ms)'}, {'value': 'fast', 'label': 'Fast (15-30 ms)'},
                                          {'value': 'saver', 'label': 'Saver (50-100 ms)'}]},
                             {'key': 'press_ms', 'label': 'Key press', 'type': 'number', 'min': 20, 'max': 300, 'unit': 'ms',
                              'help': 'How long a key is held down for one press. Some TVs miss presses shorter than 40 ms.'},
                             {'key': 'type_ms', 'label': 'Typing pause', 'type': 'number', 'min': 5, 'max': 100, 'unit': 'ms',
                              'help': 'The pause after each typed character\'s down and up.'}],
                'most_hosts': 3}

    def entities(self):
        out = [{'id': 'blehid.pair', 'module': 'blehid', 'type': 'switch', 'name': 'Bluetooth remote: pairing', 'actions': ['on', 'off'],
                'attrs': [{'key': 'left', 'label': 'Pairing time left', 'type': 'number', 'unit': 's'},
                          {'key': 'hosts', 'label': 'Hosts paired', 'type': 'number'},
                          {'key': 'advertising', 'label': 'Advertising', 'type': 'string'}], 'confirm': []}]
        for h in self.hosts:
            out.append({'id': 'blehid.' + h['id'], 'module': 'blehid', 'type': 'remote', 'name': h['name'],
                        'actions': ['key', 'media', 'text', 'connect', 'disconnect'],
                        'attrs': [{'key': 'connected', 'label': 'Connected', 'type': 'bool'}, {'key': 'address', 'label': 'Address', 'type': 'string'},
                                  {'key': 'last_key', 'label': 'Last key', 'type': 'string'},
                                  {'key': 'last_seen', 'label': 'Last connected', 'type': 'number', 'unit': 's'}],
                        'confirm': [], 'keys': NAMES})
        return out

    def adv(self):
        if not self.on:
            return 'off'
        if self.left():
            return 'pairing'
        if self.connected:
            return 'connected'
        return 'reconnecting' if self.hosts else 'off'

    def states(self):
        if not self.on:
            return {}
        out = {'blehid.pair': {'available': True, 'busy': False, 'value': 'on' if self.left() else 'off',
                               'attrs': {'left': self.left(), 'hosts': len(self.hosts), 'advertising': self.adv()}, 'last': None}}
        for h in self.hosts:
            c = h['id'] == self.connected
            out['blehid.' + h['id']] = {'available': True, 'busy': c and time.time() < self.typing_until,
                                        'value': 'connected' if c else 'advertising' if not self.connected else 'idle',
                                        'attrs': {'connected': c, 'address': h['address'], 'last_key': h.get('last_key'),
                                                  'last_seen': h.get('last_seen'), 'preferred': h['id'] == self.preferred}, 'last': None}
        return out

    def status(self):
        hosts = [dict(h, entity='blehid.' + h['id'], connected=h['id'] == self.connected, preferred=h['id'] == self.preferred) for h in self.hosts]
        for h in hosts:
            if h['connected']:
                h['last_seen'] = int(time.time())
        return {'on': self.on, 'server': self.on, 'name': self.settings['name'], 'advertising': self.adv(), 'pairing_left': self.left(),
                'pair_seconds': self.settings['pair_seconds'], 'most': 3, 'typing': time.time() < self.typing_until, 'switching': 0,
                'connected': self.connected, 'hosts': hosts,
                'link': {'profile': self.settings['profile'], 'min_ms': 30.0, 'max_ms': 50.0, 'latency': 4, 'timeout_ms': 5000},
                'scan': {'window_ms': 30 if self.connected else 40, 'interval_ms': 100, 'pct': 30 if self.connected else 40,
                         'why': 'hid link' if self.connected else 'coexistence', 'listening': self.mode == 'blehid'},
                'ble_jobs': 0}

    def api(self, p, body, enabled_field):
        if p == '/m/blehid':
            return 200, {'ok': True, 'module': dict(MOD, enabled=self.on), 'schema': self.schema(enabled_field),
                         'settings': dict(self.settings, enabled=self.on), 'items': [],
                         'entities': self.entities() if self.on else [], 'states': self.states(), 'discover': {}}
        if p == '/m/blehid/enabled' and body is not None:
            self.on = bool(body.get('enabled'))
            return 200, {'ok': True, 'enabled': self.on, 'reboot': False}
        if p == '/m/blehid/settings' and body is not None:
            for k, v in body.items():
                if k in self.settings:
                    self.settings[k] = v
                elif k == 'enabled':
                    self.on = bool(v)
            return 200, {'ok': True}
        if p == '/m/blehid/x/status':
            return 200, dict(self.status(), ok=True)
        if p == '/m/blehid/x/keys':
            return 200, {'ok': True, 'keys': [{'name': n, 'label': l, 'group': g, 'page': pg, 'usage': u} for n, l, g, pg, u in KEYS]}
        if body is None:
            return 405, {'ok': False, 'error': 'POST'}
        if not self.on:
            return 409, {'ok': False, 'error': 'the Bluetooth remote is off'}
        call = p[len('/m/blehid/x/'):]
        if call == 'pair':
            if len(self.hosts) >= 3:
                return 409, {'ok': False, 'error': '3 hosts are paired already: forget one first'}
            self.connected = None
            self.pair_until = time.time() + int(body.get('seconds') or self.settings['pair_seconds'])
        elif call == 'pair_stop':
            self.pair_until = 0
        elif call == 'disconnect':
            self.connected = None
        elif call in ('select', 'forget', 'rename'):
            h = next((x for x in self.hosts if x['id'] == body.get('host')), None)
            if h is None:
                return 404, {'ok': False, 'error': 'host: no such host'}
            if call == 'select':
                self.connected = self.preferred = h['id']
                h['last_seen'] = int(time.time())
            elif call == 'forget':
                self.hosts.remove(h)
                if self.connected == h['id']:
                    self.connected = None
            else:
                name = str(body.get('name') or '').strip()
                if not name or len(name) > 31:
                    return 400, {'ok': False, 'error': 'name: 1 to 31 characters'}
                h['name'] = name
        elif call in ('key', 'text'):
            c = next((x for x in self.hosts if x['id'] == self.connected), None)
            if c is None:
                return 409, {'ok': False, 'error': 'no host is connected'}
            if call == 'key':
                if body.get('key') not in NAMES:
                    return 400, {'ok': False, 'error': 'key: an unknown key name (blehid keys)'}
                c['last_key'] = body['key']
            else:
                t = str(body.get('text') or '')
                if not 1 <= len(t) <= 200 or any(not 0x20 <= ord(ch) < 0x7F for ch in t):
                    return 400, {'ok': False, 'error': 'text: ASCII letters, digits, space and punctuation only (typed on a US keyboard layout)'}
                self.typing_until = time.time() + len(t) * 0.03
                c['last_key'] = 'text'
            return 200, {'ok': True, 'job': 'jbeefcafe', 'host': c['id']}
        else:
            return 404, {'ok': False, 'error': 'not found'}
        return 200, dict(self.status(), ok=True)
