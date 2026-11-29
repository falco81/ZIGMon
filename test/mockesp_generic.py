#!/usr/bin/env python3
"""Firmware 1.3's generic modules and its configuration backup (esp32/PROTOCOL.md sections 15 and 16),
faked for ZIGMon's side: a subclass of mockesp.FakeGateway.

    gpio        a relay (switch), a door contact and a button (binary_sensor, presses as gpio_received),
                a dimmer (light), a meter's pulse counter (sensor, value_attr "total")
    i2c         a BME280 and an SCD41 (sensor, value_attr = the main quantity)
    onewire     a DS18B20 (sensor, value_attr "temperature")
    localrules  a rule (switch); localrule_fired events
    wifinets, recovery: core sections of GET/POST /config described like a module's
    backup      GET /backup/info, POST /backup/export {"secrets","key"}, /backup/chunk?offset, /backup/preview,
                /backup/apply - the real file format: sections of NVS entries, the secrets sealed with
                AES-256-GCM under PBKDF2-HMAC-SHA256 of the key (the cryptography package), the config hash
                over everything (secrets included, never their values out)

What the tests turn: nvs (the "NVS": namespace -> {key: value}), press(id, kind), fire_rule(), wipe() (a factory
reset: every module's settings gone), applied (each restore's sections), rounds (the KDF's rounds: 100 000 as the
firmware; the tests may lower it to stay quick - the file says it).
"""
import base64
import collections
import hashlib
import hmac
import io
import json
import secrets
import time
from urllib.parse import urlsplit, parse_qs

import mockesp

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

SECRET_KEYS = {('zgw', 'w_pass'), ('zgw', 'pw_dk'), ('zgw', 'pw_salt'), ('zgw', 'z_key'), ('zgw', 'z_name')}
NEVER = {('zgw', 'tls_key'), ('zgw', 'tls_cert')}
MODS = collections.OrderedDict([
    ('gpio', ('GPIO', 'Relays, contacts, buttons, a dimmer or fan, an analog input and meter pulses on the board\'s pins')),
    ('i2c', ('I2C sensors', 'Temperature, humidity, pressure, light, CO2, VOC and power sensors on an I2C bus')),
    ('onewire', ('1-Wire', 'DS18B20 thermometers on one pin, each by its ROM id')),
    ('localrules', ('Local rules', 'When -> then on the gateway itself')),
])


def default_nvs(wifi_pass='hunter22ab', lock_key='5f1e2d3c4b5a69788796a5b4c3d2e1f0'):
    return {
        'zgw': {'w_ssid': 'HomeNet', 'w_pass': wifi_pass, 'name': 'Hall gateway', 'host': 'zigmon-gw-d4e5f6',
                'pw_dk': 'aa' * 32, 'pw_salt': 'bb' * 16, 'z_key': 'cc' * 32, 'z_name': 'ZIGMon (home)',
                'tls_key': '-----BEGIN EC PRIVATE KEY----- never -----END EC PRIVATE KEY-----'},
        'zgw_wifi': {'s2': 'Upstairs', 'p2': 'upstairs-pass-9', 'r2': 2},
        'm_gpio': {'on': 1, 'items': json.dumps([
            {'id': 'relay', 'name': 'Garden pump', 'kind': 'output', 'gpio': 15},
            {'id': 'door', 'name': 'Front door', 'kind': 'input', 'gpio': 17, 'device_class': 'door'},
            {'id': 'bell', 'name': 'Doorbell', 'kind': 'button', 'gpio': 18},
            {'id': 'strip', 'name': 'Shelf strip', 'kind': 'pwm', 'gpio': 21, 'pwm_as': 'light'},
            {'id': 'meter', 'name': 'Electricity meter', 'kind': 'counter', 'gpio': 38, 'per_unit': 1000, 'unit': 'kWh',
             'rate_unit': 'W', 'rate_scale': 1000}])},
        'm_i2c': {'cfg': json.dumps({'on': 1, 'sda': 8, 'scl': 9}), 'devices': json.dumps([
            {'id': 'living', 'name': 'Living room', 'kind': 'bme280', 'address': '0x76'},
            {'id': 'office', 'name': 'Office CO2', 'kind': 'scd4x', 'address': '0x62'}])},
        'm_onewire': {'cfg': json.dumps({'on': 1, 'pin': 14}), 'sensors': json.dumps([
            {'id': 'boiler', 'name': 'Boiler', 'rom': '28-0000a1b2c3d4', 'resolution': '12'}])},
        'm_localrules': {'cfg': json.dumps({'on': 1}), 'rules': json.dumps([
            {'id': 'bell_pump', 'name': 'Bell toggles the pump', 'trigger': 'press', 'source': 'gpio.bell',
             'action': 'toggle', 'target': 'gpio.relay'}])},
        'm_yeelock': {'cfg': 'scan 4', 'l0': lock_key},
    }


def classify(ns, key):
    if (ns, key) in NEVER:
        return 'never'
    if (ns, key) in SECRET_KEYS or (ns == 'zgw_wifi' and key.startswith('p')) or (ns == 'm_yeelock' and key[:1] == 'l'):
        return 'secret'
    return 'normal'


class GenericGateway(mockesp.FakeGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.3.0')
        mockesp.FakeGateway.__init__(self, port, **kw)
        self.nvs_cfg = default_nvs()
        self.rounds = 100000
        self.applied = []
        self.exports = []          # what each export was asked with (never the key itself: its length)
        self.upload = b''
        self.out = {'relay': False, 'strip': 0}
        self.values = {'gpio.door': False, 'gpio.bell': False, 'gpio.meter': 14822.512,
                       'i2c.living': {'temperature': 21.84, 'humidity': 46.2, 'pressure': 1013.6},
                       'i2c.office': {'co2': 784, 'temperature': 23.1, 'humidity': 41.8},
                       'onewire.boiler': 58.44}
        self.gen_cmds = []
        self.cfg_extra = {'wifinets': {'main_priority': 1, 'net2_ssid': 'Upstairs', 'net2_priority': 2, 'switch_back': True},
                          'recovery': {'weekly_reboot': False, 'watchdog': 'off', 'watchdog_min': 30}}

    # ---- what the tests turn ----
    def wipe(self):
        """A factory reset (the pairing kept, as ZIGMon pairs it again): no module settings left."""
        with self.lock:
            for ns in list(self.nvs_cfg):
                if ns.startswith('m_'):
                    del self.nvs_cfg[ns]
            self.nvs_cfg['zgw'].pop('w_pass', None)
        self.reboot()

    def press(self, item, kind='single'):
        name = next((i['name'] for i in self.items('gpio') if i['id'] == item), item)
        self._push_gw('gpio_received', {'module': 'gpio', 'code': {'protocol': 'button', 'value': kind, 'name': '%s %s' % (name, kind)},
                                        'sensor': 'gpio.' + item, 'press': kind})

    def fire_rule(self, rule='bell_pump', ok=True):
        self._push_gw('localrule_fired', {'module': 'localrules', 'rule': rule, 'name': 'Bell toggles the pump', 'ok': ok,
                                          'msg': 'toggle gpio.relay', 'count': 3})

    def _push_gw(self, what, data):
        with self.cond:
            self.seq += 1
            ev = {'seq': self.seq, 'what': what, 'at': int(time.time())}
            ev.update(data)
            self.events.append(ev)
            self.events = self.events[-100:]
            self.cond.notify_all()

    # ---- the modules, from the "NVS" ----
    def items(self, mid):
        ns = self.nvs_cfg.get('m_' + mid) or {}
        key = {'gpio': 'items', 'i2c': 'devices', 'onewire': 'sensors', 'localrules': 'rules'}[mid]
        try:
            return json.loads(ns.get(key) or '[]')
        except ValueError:
            return []

    def mod_on(self, mid):
        return bool(self.nvs_cfg.get('m_' + mid))

    def gen_entities(self, mid):
        if not self.mod_on(mid):
            return []
        out = []
        for it in self.items(mid):
            e = {'id': '%s.%s' % (mid, it['id']), 'module': mid, 'name': it['name'], 'actions': [], 'attrs': [], 'confirm': []}
            if mid == 'gpio':
                k = it['kind']
                if k == 'output':
                    e.update(type='switch', actions=['on', 'off', 'toggle'])
                elif k in ('input', 'button'):
                    e.update(type='binary_sensor', device_class='button' if k == 'button' else it.get('device_class') or '')
                elif k == 'pwm':
                    e.update(type='light', actions=['on', 'off', 'toggle', 'set', 'step'], features=['onoff', 'brightness', 'brightness_step'],
                             attrs=[{'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100, 'step': 1}])
                else:
                    e.update(type='sensor', unit='kWh', value_attr='total',
                             attrs=[{'key': 'total', 'label': 'Total', 'type': 'number', 'unit': 'kWh'},
                                    {'key': 'rate', 'label': 'Rate', 'type': 'number', 'unit': 'W'},
                                    {'key': 'pulses', 'label': 'Pulses', 'type': 'number'}])
            elif mid == 'i2c':
                q = {'bme280': [('temperature', '°C'), ('humidity', '%'), ('pressure', 'hPa')],
                     'scd4x': [('co2', 'ppm'), ('temperature', '°C'), ('humidity', '%')]}[it['kind']]
                e.update(type='sensor', unit=q[0][1], value_attr=q[0][0], kind=it['kind'],
                         attrs=[{'key': k, 'label': k.capitalize(), 'type': 'number', 'unit': u} for k, u in q])
            elif mid == 'onewire':
                e.update(type='sensor', unit='°C', value_attr='temperature',
                         attrs=[{'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'}])
            else:
                e.update(type='switch', actions=['on', 'off', 'toggle', 'run'],
                         attrs=[{'key': 'count', 'label': 'Fired', 'type': 'number'}])
            out.append(e)
        return out

    def gen_state(self, e):
        st = {'available': True, 'busy': False, 'attrs': {}, 'last': None}
        eid, item = e['id'], e['id'].split('.', 1)[1]
        if e['module'] == 'gpio':
            if e['type'] == 'switch':
                st['value'] = 'on' if self.out['relay'] else 'off'
            elif e['type'] == 'light':
                st['value'] = 'on' if self.out['strip'] else 'off'
                st['attrs'] = {'brightness': self.out['strip'] or 100, 'assumed': False}
            elif e['type'] == 'binary_sensor':
                st['value'] = bool(self.values.get(eid))
            else:
                tot = self.values['gpio.meter']
                st['value'] = tot
                st['attrs'] = {'total': tot, 'rate': 1840.0, 'pulses': 31842}
        elif e['module'] in ('i2c',):
            v = self.values[eid]
            st['value'] = v[e['value_attr']]
            st['attrs'] = dict(v)
        elif e['module'] == 'onewire':
            st['value'] = self.values[eid]
            st['attrs'] = {'temperature': self.values[eid]}
        else:
            st['value'] = 'on'
            st['attrs'] = {'count': 3}
        return st

    def set_value(self, eid, value):
        self.values[eid] = value
        e = next((x for m in MODS for x in self.gen_entities(m) if x['id'] == eid), None)
        if e:
            with self.cond:
                self.seq += 1
                self.events.append({'seq': self.seq, 'entity': eid, 'what': 'state', 'state': self.gen_state(e), 'at': int(time.time())})
                self.cond.notify_all()

    # ---- the backup ----
    def entries(self):
        for ns, kv in self.nvs_cfg.items():
            for k, v in kv.items():
                c = classify(ns, k)
                if c != 'never':
                    yield ns, k, v, c

    def config_hash(self):
        acc = bytearray(32)
        for ns, k, v, _c in self.entries():
            d = hashlib.sha256(('%s\0%s\0%s' % (ns, k, json.dumps(v))).encode()).digest()
            acc = bytearray(a ^ b for a, b in zip(acc, d))
        return hashlib.sha256(b'zgw-config-1' + bytes(acc)).hexdigest()

    def module_entries(self):
        return sum(len(kv) for ns, kv in self.nvs_cfg.items() if ns.startswith('m_'))

    @staticmethod
    def value_out(k, v):
        return {'k': k, 't': 'u32' if isinstance(v, int) else 'str', 'v': v}

    def export(self, secrets_on, key):
        created = int(time.time())
        secs, sealed = collections.OrderedDict(), []
        for ns, k, v, c in self.entries():
            if c == 'secret':
                if secrets_on:
                    sealed.append(dict(self.value_out(k, v), ns=ns))
                continue
            s = secs.setdefault(ns, {'id': ns, 'title': ns, 'entries': [], 'pins': []})
            s['entries'].append(self.value_out(k, v))
            if ns == 'm_gpio' and k == 'items':
                s['pins'] = [{'pin': i['gpio'], 'role': i['name']} for i in json.loads(v)]
        out = {'zgw_backup': 1, 'gateway': {'id': self.gw_id, 'name': self.name, 'fw': self.fw, 'board': self.board or 'generic',
                                            'chip': 'esp32s3'},
               'created': created, 'config_hash': self.config_hash(), 'secrets': bool(secrets_on), 'sections': list(secs.values()),
               'secret_entries': sum(1 for x in self.entries() if x[3] == 'secret')}
        if secrets_on:
            salt, iv = secrets.token_bytes(16), secrets.token_bytes(12)
            k = hashlib.pbkdf2_hmac('sha256', key.encode(), salt, self.rounds, 32)
            aad = ('zgw-backup-1|%s|%d' % (self.gw_id, created)).encode()
            ct = AESGCM(k).encrypt(iv, json.dumps(sealed).encode(), aad)
            out['sealed'] = {'cipher': 'aes-256-gcm', 'kdf': 'pbkdf2-sha256', 'rounds': self.rounds,
                             'salt': base64.b64encode(salt).decode(), 'iv': base64.b64encode(iv).decode(),
                             'tag': base64.b64encode(ct[-16:]).decode(), 'data': base64.b64encode(ct[:-16]).decode()}
        return out

    def open_upload(self, key):
        f = json.loads(self.upload.decode())
        s = f.get('sealed')
        if not s:
            return f, None, 'none'
        if not key:
            return f, None, 'locked'
        try:
            k = hashlib.pbkdf2_hmac('sha256', key.encode(), base64.b64decode(s['salt']), int(s['rounds']), 32)
            aad = ('zgw-backup-1|%s|%d' % (f['gateway']['id'], f['created'])).encode()
            plain = AESGCM(k).decrypt(base64.b64decode(s['iv']), base64.b64decode(s['data']) + base64.b64decode(s['tag']), aad)
        except Exception:                                   # noqa: BLE001
            return f, None, 'wrong'
        return f, json.loads(plain), 'open'

    def backup_route(self, h, method, what, url, raw, body, nonce):
        if what == 'backup/info' and method == 'GET':
            return self.answer(h, 200, {'ok': True, 'config_hash': self.config_hash(), 'entries': sum(1 for _ in self.entries()),
                                        'module_entries': self.module_entries(), 'upload_cap': 98304, 'format': 1}, nonce)
        if what == 'backup/export' and method == 'POST':
            key = str(body.get('key') or body.get('passphrase') or '')
            self.exports.append({'secrets': bool(body.get('secrets')), 'key_len': len(key)})
            return self.answer(h, 200, self.export(bool(body.get('secrets')), key), nonce)
        if what == 'backup/chunk' and method == 'POST':
            off = int((parse_qs(url.query).get('offset') or ['0'])[0])
            if off == 0:
                self.upload = b''
            if off != len(self.upload):
                return self.answer(h, 409, {'ok': False, 'expect': len(self.upload)}, nonce)
            self.upload += raw
            return self.answer(h, 200, {'ok': True, 'received': len(self.upload)}, nonce)
        if what == 'backup/preview' and method == 'POST':
            f, sealed, st = self.open_upload(str(body.get('key') or body.get('passphrase') or ''))
            secs = [{'id': s['id'], 'title': s['title'], 'here': True, 'entries': len(s['entries']), 'secrets': 0,
                     'pins': [dict(p, problem='not wired out on this board (no GPIO header)') if self.board else p for p in s.get('pins') or []],
                     'flagged': bool(self.board and s.get('pins'))} for s in f['sections']]
            if sealed and any(x['ns'] == 'zgw' and x['k'] == 'z_key' for x in sealed):
                secs.append({'id': 'zigmon', 'title': 'The ZIGMon pairing', 'here': True, 'entries': 0, 'secrets': 2, 'pairing': True})
            return self.answer(h, 200, {'ok': True, 'source': f['gateway'], 'same_gateway': f['gateway']['id'] == self.gw_id,
                                        'secrets': st, 'sections': secs}, nonce)
        if what == 'backup/apply' and method == 'POST':
            if body.get('confirm') != 'restore':
                return self.answer(h, 400, {'ok': False, 'error': 'confirm: type restore'}, nonce)
            f, sealed, st = self.open_upload(str(body.get('key') or ''))
            if st == 'wrong':
                return self.answer(h, 400, {'ok': False, 'error': 'passphrase: wrong'}, nonce)
            chosen = body.get('sections') or []
            with self.lock:
                for s in f['sections']:
                    if s['id'] in chosen:
                        ns = self.nvs_cfg.setdefault(s['id'], {})
                        for e in s['entries']:
                            ns[e['k']] = e['v']
                for x in sealed or []:
                    if x['ns'] in chosen and not (x['ns'] == 'zgw' and x['k'] in ('z_key', 'z_name')):
                        self.nvs_cfg.setdefault(x['ns'], {})[x['k']] = x['v']
                self.applied.append(list(chosen))
            self.answer(h, 200, {'ok': True, 'reboot': True, 'written': 1}, nonce)
            self.reboot()
            return None
        return self.answer(h, 404, {'ok': False, 'error': 'unknown'}, nonce)

    # ---- the routes ----
    def answer(self, h, status, obj, nonce=None, sign=True):
        if isinstance(obj, dict) and 'mac_tail' in obj and 'fw' in obj:      # hello: the 1.3 flags
            obj = dict(obj, backup=1, wifinets=True, recovery=True, modules=list(MODS) + ['yeelock', 'led'])
        return mockesp.FakeGateway.answer(self, h, status, obj, nonce, sign)

    def handle(self, h, method):
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        try:
            body = json.loads(raw) if raw and what not in ('firmware/chunk', 'backup/chunk') else {}
        except ValueError:
            body = {}
        body = body if isinstance(body, dict) else {}
        mod = str(body.get('entity') or '').split('.')[0]
        sec = body.get('section')
        mine = what.startswith('backup/') or (what in ('describe', 'state') and method == 'GET') or \
            (what == 'command' and method == 'POST' and mod in MODS) or (what == 'config' and method == 'GET') or \
            (what == 'config' and method == 'POST' and (sec in MODS or sec in self.cfg_extra))
        if not mine:
            return mockesp.FakeGateway.handle(self, h, method)
        self.requests.append((method, h.path))
        ts, nonce, sig = (h.headers.get('X-Zigmon-Ts') or ''), (h.headers.get('X-Zigmon-Nonce') or ''), \
            (h.headers.get('X-Zigmon-Sig') or '')
        with self.lock:
            if self.key is None:
                return self.answer(h, 401, {'ok': False, 'error': 'not paired'}, sign=False)
            want = hmac.new(self.key, ('%s\n%s\n%s\n%s\n%s' % (method, h.path, ts, nonce, mockesp.sha(raw))).encode(),
                            hashlib.sha256).hexdigest()
            now = time.time()
            if not hmac.compare_digest(want, sig) or not ts.isdigit() or abs(int(ts) - now) > 120 \
                    or any(x == nonce and now - t < 300 for x, t in self.nonces):
                return self.answer(h, 401, {'ok': False, 'error': 'bad signature'}, sign=False)
            self.nonces.append((nonce, now))
            self.seen_nonces.append(nonce)
        if what.startswith('backup/'):
            return self.backup_route(h, method, what, url, raw, body, nonce)
        if what == 'describe':
            mods = collections.OrderedDict()
            for e in self.entities:
                m = mods.setdefault(e['module'], {'id': e['module'], 'name': {'yeelock': 'Yeelock locks', 'led': 'Status LED'}.get(
                    e['module'], e['module']), 'version': '1.0.0', 'enabled': True, 'entities': []})
                m['entities'].append(e)
            for mid, (name, desc) in MODS.items():
                mods[mid] = {'id': mid, 'name': name, 'version': '1.0.0', 'description': desc, 'enabled': self.mod_on(mid),
                             'entities': self.gen_entities(mid)}
            return self.answer(h, 200, {'v': 1, 'modules': list(mods.values())}, nonce)
        if what == 'state':
            with self.lock:
                ents = json.loads(json.dumps(self.states))
                for mid in MODS:
                    for e in self.gen_entities(mid):
                        ents[e['id']] = self.gen_state(e)
                return self.answer(h, 200, {'v': 1, 'seq': self.seq, 'entities': ents}, nonce)
        if what == 'command':
            e = next((x for x in self.gen_entities(mod) if x['id'] == body.get('entity')), None)
            if e is None:
                return self.answer(h, 404, {'ok': False, 'error': 'unknown entity'}, nonce)
            act, args = body.get('action'), body.get('args') or {}
            if act not in e['actions']:
                return self.answer(h, 400, {'ok': False, 'error': 'unknown action'}, nonce)
            self.gen_cmds.append((e['id'], act, args))
            if e['id'] == 'gpio.relay':
                self.out['relay'] = act == 'on' or (act == 'toggle' and not self.out['relay'])
            if e['id'] == 'gpio.strip':
                self.out['strip'] = 0 if act == 'off' else int(args.get('value', 100)) if act == 'set' else 100
            job = secrets.token_hex(4)
            with self.cond:
                self.seq += 1
                self.events.append({'seq': self.seq, 'entity': e['id'], 'what': 'result', 'job': job, 'state': dict(
                    self.gen_state(e), last={'action': act, 'ok': True, 'at': int(time.time()), 'msg': act})})
                self.cond.notify_all()
            return self.answer(h, 202, {'ok': True, 'job': job}, nonce)
        if what == 'config' and method == 'GET':
            secs = self.config_sections()
            for sid, vals in self.cfg_extra.items():
                secs.append({'id': sid, 'title': sid, 'fields': [{'key': k, 'label': k, 'type': 'bool' if isinstance(v, bool) else
                                                                  'number' if isinstance(v, int) else 'text', 'value': v}
                                                                 for k, v in vals.items()]})
            for mid, (name, _d) in MODS.items():
                fields = [{'key': 'enabled', 'label': 'Enabled', 'type': 'bool', 'value': self.mod_on(mid)}]
                key = {'gpio': 'items', 'i2c': 'devices', 'onewire': 'sensors', 'localrules': 'rules'}[mid]
                item_fields = [{'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True},
                               {'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32}]
                if mid == 'gpio':
                    item_fields += [{'key': 'kind', 'label': 'Kind', 'type': 'select', 'default': 'output',
                                     'options': [{'value': v, 'label': v} for v in ('output', 'input', 'button', 'pwm', 'adc', 'counter')]},
                                    {'key': 'gpio', 'label': 'GPIO', 'type': 'number', 'min': 0, 'max': 48}]
                    # as many as the firmware has (25 in all): over the 16 ZIGMon 5.61 kept
                    for i in range(21):
                        item_fields.append({'key': 'opt_%d' % i, 'label': 'Option %d' % i, 'type': 'number', 'min': 0, 'max': 100,
                                            'when': {'kind': ['counter']} if i % 2 else {'kind': ['output', 'pwm']}})
                fields.append({'key': key, 'label': key.capitalize(), 'type': 'objects', 'item_label': key[:-1], 'can_add': True,
                               'max_items': 16, 'item_fields': item_fields, 'value': self.items(mid)})
                secs.append({'id': mid, 'title': name, 'fields': fields})
            return self.answer(h, 200, {'sections': secs}, nonce)
        if what == 'config' and method == 'POST':
            vals = body.get('values') or {}
            self.config_posts.append(body)
            if sec in self.cfg_extra:
                self.cfg_extra[sec].update({k: v for k, v in vals.items() if not k.endswith('password')})
                return self.answer(h, 200, {'ok': True, 'applied': vals, 'pending': None}, nonce)
            key = {'gpio': 'items', 'i2c': 'devices', 'onewire': 'sensors', 'localrules': 'rules'}[sec]
            with self.lock:
                if vals.get('enabled') is False:
                    self.nvs_cfg.pop('m_' + sec, None)
                elif key in vals:
                    lst = [dict(x, id=x.get('id') or x['name'].lower().replace(' ', '_')) for x in vals[key]]
                    self.nvs_cfg.setdefault('m_' + sec, {})[key] = json.dumps(lst)
            self._push_gw('added', {'entity': sec + '.x'})
            return self.answer(h, 200, {'ok': True, 'applied': vals, 'pending': None}, nonce)
        return self.answer(h, 404, {'ok': False, 'error': 'unknown'}, nonce)
