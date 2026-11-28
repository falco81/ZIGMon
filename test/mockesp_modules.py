#!/usr/bin/env python3
"""The four modules of firmware 1.1.0 (esp32/PROTOCOL.md section 11), faked for ZIGMon's side - a
subclass of mockesp.FakeGateway, kept apart from it so the firmware's own fake can grow beside it.

    blesense      BLE thermometers: a sensor each (temperature, humidity, battery, rssi; value = temperature)
    blepresence   BLE tags: a binary_sensor each (true = here; rssi, last_seen)
    ir            AC units as climate entities (11.2), learned buttons (press); ir_received events
    rf433         learned codes as buttons, on/off pairs as switches, sensors as binary_sensors; rf_received

Every module is off by default (11.1): it shows in describe as {"id","name","version","enabled":false,
"entities":[]}, and its settings section in GET /config starts with {"key":"enabled","type":"bool"}.
Switching a BLE module restarts the gateway ({"reboot": true}, then a new boot); ir and rf433 switch
at once. Each module's collection is an "objects" field (11.5): item_fields, read-only fields for
what is learned, can_add false where new ones only come from learning.

What the tests turn: modules_on (the "NVS" switches), mods (each module's settings), push_ble(name,
**attrs), tag(name, here), ir_receive(name|None, protocol, value), rf_receive(name|None, protocol,
value), climate_cmds (every command a climate was sent), module_posts (every module section posted).
"""
import io
import json
import re
import secrets
import threading
import time
from urllib.parse import urlsplit

import hashlib
import hmac

import mockesp

MODES = ['off', 'cool', 'heat', 'dry', 'fan', 'auto']
FANS = ['auto', 'low', 'medium', 'high']
SWINGS = ['off', 'on']
MOD_INFO = {
    'blesense': ('BLE sensors', 'Thermometers and plant sensors over Bluetooth, read passively (ATC/PVVX, MiBeacon, '
                                'SwitchBot, Govee, BTHome)', True),
    'blepresence': ('BLE presence', 'Tags and beacons a person carries: here while one is in range', True),
    'ir': ('Infrared', 'Air conditioners and remotes: sends and learns IR codes', False),
    'rf433': ('433 MHz', 'Remote sockets, doorbells and sensors on 433 MHz: sends and learns codes', False),
}


def slug(name):
    return re.sub(r'[^a-z0-9]+', '_', name.lower()).strip('_')[:24] or 'x'


class ModuleGateway(mockesp.FakeGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.1.0')
        mockesp.FakeGateway.__init__(self, port, **kw)
        self.modules_on = {m: False for m in MOD_INFO}
        self.mods = {
            'blesense': {'scan_s': 30, 'every_s': 60,
                         'devices': [{'name': 'Living room', 'mac': 'a4:c1:38:11:22:33', 'kind': 'pvvx'},
                                     {'name': 'Bathroom', 'mac': 'd4:e5:f6:01:02:03', 'kind': 'switchbot'}]},
            'blepresence': {'tags': [{'name': 'Jana keys', 'kind': 'ibeacon',
                                      'ident': 'fda50693-a4e2-4fb1-afcf-c6eb07647825:1:7', 'rssi': -85, 'away_s': 120}]},
            'ir': {'tx_pin': 4, 'rx_pin': 5, 'report': True,
                   'acs': [{'name': 'AC living room', 'brand': 'daikin', 'model': 'ARC470A1'}],
                   'buttons': [{'name': 'TV power', 'protocol': 'NEC', 'code': '0x20DF10EF', 'remote': 'TV'}]},
            'rf433': {'radio': 'ook', 'tx_pin': 13, 'rx_pin': 14,
                      'codes': [{'name': 'Doorbell', 'kind': 'sensor', 'code': '1:24:5393', 'hold_s': 5},
                                {'name': 'Garden socket', 'kind': 'switch', 'code': '1:24:4433/4436', 'hold_s': 0}]},
        }
        self.climate_cmds = []
        self.last_on = {}
        self.module_posts = []
        self.mod_states = {}
        self.ble_values = {'Living room': {'temperature': 22.4, 'humidity': 48, 'battery': 87, 'rssi': -71},
                           'Bathroom': {'temperature': 24.1, 'humidity': 63, 'battery': 9, 'rssi': -80}}
        self.tag_here = {'Jana keys': False}
        self._mod_sync()

    # -- what each module carries, when it is on --
    def mod_entities(self, mid):
        if not self.modules_on.get(mid):
            return []
        c = self.mods[mid]
        out = []
        if mid == 'blesense':
            for d in c['devices']:
                out.append({'id': 'blesense.' + slug(d['name']), 'module': mid, 'type': 'sensor', 'name': d['name'],
                            'actions': [], 'confirm': [],
                            'attrs': [{'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'},
                                      {'key': 'humidity', 'label': 'Humidity', 'type': 'number', 'unit': '%'},
                                      {'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%', 'min': 0,
                                       'max': 100},
                                      {'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}]})
        elif mid == 'blepresence':
            for t in c['tags']:
                out.append({'id': 'blepresence.' + slug(t['name']), 'module': mid, 'type': 'binary_sensor',
                            'name': t['name'], 'actions': [], 'confirm': [],
                            'attrs': [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'},
                                      {'key': 'last_seen', 'label': 'Last seen', 'type': 'number'}]})
        elif mid == 'ir':
            for a in c['acs']:
                out.append({'id': 'ir.ac_' + slug(a['name']), 'module': mid, 'type': 'climate', 'name': a['name'],
                            'actions': ['set', 'on', 'off'], 'confirm': [],
                            'attrs': [{'key': 'mode', 'type': 'select', 'options': MODES},
                                      {'key': 'target', 'type': 'number', 'unit': '°C', 'min': 16, 'max': 30, 'step': 1},
                                      {'key': 'fan', 'type': 'select', 'options': FANS},
                                      {'key': 'swing', 'type': 'select', 'options': SWINGS}]})
            for b in c['buttons']:
                out.append({'id': 'ir.' + slug(b['name']), 'module': mid, 'type': 'button', 'name': b['name'],
                            'actions': ['press'], 'confirm': [], 'attrs': []})
        elif mid == 'rf433':
            for x in c['codes']:
                kind = {'sensor': 'binary_sensor', 'switch': 'switch'}.get(x['kind'], 'button')
                out.append({'id': 'rf433.' + slug(x['name']), 'module': mid, 'type': kind, 'name': x['name'],
                            'actions': {'switch': ['on', 'off'], 'button': ['press']}.get(kind, []), 'confirm': [],
                            'attrs': []})
        return out

    def _mod_state(self, e):
        old = self.mod_states.get(e['id'])
        if old is not None:
            return old
        st = {'available': True, 'value': None, 'busy': False, 'attrs': {}, 'last': None}
        if e['module'] == 'blesense':
            vals = dict(self.ble_values.get(e['name']) or {})
            st.update(value=vals.get('temperature'), attrs=vals)
        elif e['module'] == 'blepresence':
            st.update(value=bool(self.tag_here.get(e['name'])), attrs={'rssi': -66, 'last_seen': int(time.time())})
        elif e['type'] == 'climate':
            st.update(value='off', attrs={'mode': 'off', 'target': 24, 'fan': 'auto', 'swing': 'off', 'current': 26.5})
        elif e['type'] == 'switch':
            st.update(value='off')
        elif e['type'] == 'binary_sensor':
            st.update(value=False)
        self.mod_states[e['id']] = st
        return st

    def _mod_sync(self):
        """self.entities and self.states: the base gateway's own, then what the modules that are on carry."""
        with self.lock:
            mine = {e['id'] for m in MOD_INFO for e in self._all_mod_ents()}
            self.entities = [e for e in self.entities if e['id'] not in mine and e.get('module') not in MOD_INFO]
            for k in list(self.states):
                if k.split('.')[0] in MOD_INFO:
                    del self.states[k]
            for m in MOD_INFO:
                for e in self.mod_entities(m):
                    self.entities.append(e)
                    self.states[e['id']] = self._mod_state(e)

    def _all_mod_ents(self):
        keep = dict(self.modules_on)
        self.modules_on = {m: True for m in MOD_INFO}
        try:
            return [e for m in MOD_INFO for e in self.mod_entities(m)]
        finally:
            self.modules_on = keep

    # -- what the tests turn --
    def push_ble(self, name, **attrs):
        eid = 'blesense.' + slug(name)
        self.ble_values.setdefault(name, {}).update(attrs)
        if eid in self.states:
            st = self.mod_states[eid]
            st['attrs'] = dict(st['attrs'], **attrs)
            if 'temperature' in attrs:
                st['value'] = attrs['temperature']
            self.push(eid, 'state')

    def tag(self, name, here):
        eid = 'blepresence.' + slug(name)
        self.tag_here[name] = here
        if eid in self.states:
            st = self.mod_states[eid]
            st['value'] = bool(here)
            st['attrs'] = dict(st['attrs'], last_seen=int(time.time()), rssi=-62 if here else -99)
            self.push(eid, 'state')

    def _received(self, what, module, code, extra=None):
        with self.cond:
            self.seq += 1
            ev = {'seq': self.seq, 'what': what, 'module': module, 'code': code, 'at': int(time.time())}
            ev.update(extra or {})
            self.events.append(ev)
            self.events = self.events[-100:]
            self.cond.notify_all()

    def ir_receive(self, name, protocol='NEC', value='0x20DF10EF'):
        code = {'protocol': protocol, 'bits': 32, 'value': value}
        extra = {}
        if name:
            code['name'] = name
            extra['button'] = 'ir.' + slug(name)
        self._received('ir_received', 'ir', code, extra)

    def rf_receive(self, name, protocol='1', value='5393'):
        code = {'protocol': protocol, 'bits': 24, 'value': value}
        extra = {}
        if name:
            code['name'] = name
            eid = 'rf433.' + slug(name)
            extra['sensor'] = eid
            if eid in self.states and self.states[eid].get('value') is False:
                self.mod_states[eid]['value'] = True
                self.push(eid, 'state')
        self._received('rf_received', 'rf433', code, extra)

    # -- the config sections of the modules --
    def mod_sections(self):
        c = self.mods
        sel = lambda vals: [{'value': v, 'label': v.upper() if len(v) <= 4 else v.capitalize()} for v in vals]
        en = lambda m: {'key': 'enabled', 'label': 'Enabled', 'type': 'bool', 'value': self.modules_on[m],
                        'help': MOD_INFO[m][1]}
        out = []
        out.append({'id': 'blesense', 'title': 'BLE sensors', 'fields': [
            en('blesense'),
            {'key': 'scan_s', 'label': 'Scan for', 'type': 'number', 'value': c['blesense']['scan_s'], 'min': 5, 'max': 120,
             'unit': 's'},
            {'key': 'every_s', 'label': 'Scan every', 'type': 'number', 'value': c['blesense']['every_s'], 'min': 30,
             'max': 600, 'unit': 's'},
            {'key': 'devices', 'label': 'Sensors', 'type': 'objects', 'max_items': 16, 'item_label': 'sensor',
             'help': 'The thermometers it reads; learn finds the ones in range',
             'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 40},
                             {'key': 'mac', 'label': 'Address', 'type': 'text', 'max_len': 17, 'help': 'aa:bb:cc:dd:ee:ff'},
                             {'key': 'kind', 'label': 'Kind', 'type': 'select', 'default': 'pvvx',
                              'options': sel(['pvvx', 'atc', 'mibeacon', 'switchbot', 'govee', 'miflora', 'bthome'])}],
             'value': c['blesense']['devices']}]})
        out.append({'id': 'blepresence', 'title': 'BLE presence', 'fields': [
            en('blepresence'),
            {'key': 'tags', 'label': 'Tags', 'type': 'objects', 'max_items': 16, 'item_label': 'tag',
             'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 40},
                             {'key': 'kind', 'label': 'By', 'type': 'select', 'default': 'ibeacon',
                              'options': [{'value': 'ibeacon', 'label': 'iBeacon'}, {'value': 'mac', 'label': 'MAC address'}]},
                             {'key': 'ident', 'label': 'UUID:major:minor or MAC', 'type': 'text', 'max_len': 48},
                             {'key': 'rssi', 'label': 'Closer than', 'type': 'number', 'min': -100, 'max': -30,
                              'unit': 'dBm', 'default': -85},
                             {'key': 'away_s', 'label': 'Away after', 'type': 'number', 'min': 10, 'max': 3600,
                              'unit': 's', 'default': 120}],
             'value': c['blepresence']['tags']}]})
        out.append({'id': 'ir', 'title': 'Infrared', 'fields': [
            en('ir'),
            {'key': 'tx_pin', 'label': 'Send pin', 'type': 'number', 'value': c['ir']['tx_pin'], 'min': -1, 'max': 48},
            {'key': 'rx_pin', 'label': 'Receive pin', 'type': 'number', 'value': c['ir']['rx_pin'], 'min': -1, 'max': 48},
            {'key': 'report', 'label': 'Report received codes', 'type': 'bool', 'value': c['ir']['report']},
            {'key': 'acs', 'label': 'Air conditioners', 'type': 'objects', 'max_items': 8, 'item_label': 'AC unit',
             'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 40},
                             {'key': 'brand', 'label': 'Brand', 'type': 'select', 'default': 'daikin',
                              'options': sel(['daikin', 'mitsubishi', 'panasonic', 'lg', 'samsung', 'gree', 'midea',
                                              'fujitsu', 'toshiba', 'coolix'])},
                             {'key': 'model', 'label': 'Model', 'type': 'text', 'max_len': 24}],
             'value': c['ir']['acs']},
            {'key': 'buttons', 'label': 'Learned buttons', 'type': 'objects', 'max_items': 64, 'can_add': False,
             'item_label': 'button', 'help': 'Learned on the gateway’s page; rename, group or remove them here',
             'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 40},
                             {'key': 'remote', 'label': 'Remote', 'type': 'text', 'max_len': 24},
                             {'key': 'protocol', 'label': 'Protocol', 'type': 'text', 'readonly': True},
                             {'key': 'code', 'label': 'Code', 'type': 'text', 'readonly': True}],
             'value': c['ir']['buttons']}]})
        out.append({'id': 'rf433', 'title': '433 MHz', 'fields': [
            en('rf433'),
            {'key': 'radio', 'label': 'Radio', 'type': 'select', 'value': c['rf433']['radio'],
             'options': [{'value': 'cc1101', 'label': 'CC1101 (SPI)'}, {'value': 'ook', 'label': 'OOK pair'}]},
            {'key': 'tx_pin', 'label': 'Send pin', 'type': 'number', 'value': c['rf433']['tx_pin'], 'min': -1, 'max': 48},
            {'key': 'rx_pin', 'label': 'Receive pin', 'type': 'number', 'value': c['rf433']['rx_pin'], 'min': -1, 'max': 48},
            {'key': 'codes', 'label': 'Learned codes', 'type': 'objects', 'max_items': 64, 'can_add': False,
             'item_label': 'code',
             'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 40},
                             {'key': 'kind', 'label': 'As', 'type': 'select',
                              'options': [{'value': 'button', 'label': 'Button'}, {'value': 'switch', 'label': 'Switch'},
                                          {'value': 'sensor', 'label': 'Sensor'}]},
                             {'key': 'hold_s', 'label': 'On for', 'type': 'number', 'min': 0, 'max': 600, 'unit': 's'},
                             {'key': 'code', 'label': 'Code', 'type': 'text', 'readonly': True}],
             'value': c['rf433']['codes']}]})
        return out

    def config_sections(self):
        return mockesp.FakeGateway.config_sections(self) + self.mod_sections()

    def mod_check(self, sid, values):
        sec = next(s for s in self.mod_sections() if s['id'] == sid)
        fields = {f['key']: f for f in sec['fields']}
        errors, keep = {}, {}
        for k, v in values.items():
            f = fields.get(k)
            if f is None:
                errors[k] = 'unknown setting'
                continue
            if f['type'] == 'bool' and not isinstance(v, bool):
                errors[k] = 'true or false'
            elif f['type'] == 'number' and (not isinstance(v, (int, float)) or isinstance(v, bool)
                                            or not f.get('min', -1e9) <= v <= f.get('max', 1e9)):
                errors[k] = 'out of range'
            elif f['type'] == 'objects':
                if not isinstance(v, list) or len(v) > f.get('max_items', 64):
                    errors[k] = 'a list of items'
                    continue
                for i, it in enumerate(v):
                    if not isinstance(it, dict) or not str(it.get('name') or '').strip():
                        errors[k] = 'item %d needs a name' % (i + 1)
                        break
                    bad = [x for x in it if x not in {g['key'] for g in f['item_fields']}]
                    if bad:
                        errors[k] = 'item %d: unknown %s' % (i + 1, bad[0])
                        break
                    if k == 'devices' and not re.match(r'^([0-9a-f]{2}:){5}[0-9a-f]{2}$', str(it.get('mac') or '')):
                        errors[k] = 'item %d: not a MAC address' % (i + 1)
                        break
                if k not in errors and not f.get('can_add', True):
                    known = {x.get('code') for x in f['value']}
                    if any(it.get('code') not in known for it in v):
                        errors[k] = 'new codes are learned, not typed'
            if k not in errors:
                keep[k] = v
        return errors, keep

    # -- answering: the modules' paths, the rest to the base gateway --
    def handle(self, h, method):
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        try:
            body = json.loads(raw) if raw and what != 'firmware/chunk' else {}
        except ValueError:
            body = {}
        body = body if isinstance(body, dict) else {}
        mine = (what == 'describe' and method == 'GET') or \
               (what == 'config' and method == 'POST' and body.get('section') in MOD_INFO) or \
               (what == 'command' and method == 'POST' and str(body.get('entity') or '').split('.')[0] in MOD_INFO)
        if not mine:
            return mockesp.FakeGateway.handle(self, h, method)
        self.requests.append((method, h.path))
        nonce = self._check(h, method, raw)
        if nonce is None:
            return None
        if what == 'describe':
            return self.answer(h, 200, {'v': 1, 'modules': self.describe_modules()}, nonce)
        if what == 'config':
            return self.mod_config(h, body, nonce)
        return self.mod_command(h, body, nonce)

    def _check(self, h, method, raw):
        ts, nonce, sig = (h.headers.get('X-Zigmon-Ts') or ''), (h.headers.get('X-Zigmon-Nonce') or ''), \
            (h.headers.get('X-Zigmon-Sig') or '')
        with self.lock:
            if self.key is None:
                self.answer(h, 401, {'ok': False, 'error': 'not paired'}, sign=False)
                return None
            want = hmac.new(self.key, ('%s\n%s\n%s\n%s\n%s' % (method, h.path, ts, nonce, mockesp.sha(raw))).encode(),
                            hashlib.sha256).hexdigest()
            now = time.time()
            if not hmac.compare_digest(want, sig) or not ts.isdigit() or abs(int(ts) - now) > 120 \
                    or any(x == nonce and now - t < 300 for x, t in self.nonces):
                self.answer(h, 401, {'ok': False, 'error': 'bad signature'}, sign=False)
                return None
            self.nonces.append((nonce, now))
            self.seen_nonces.append(nonce)
        return nonce

    def describe_modules(self):
        mods = []
        seen = set()
        names = {'yeelock': 'Yeelock locks', 'led': 'Status LED'}
        for e in self.entities:
            if e['module'] in MOD_INFO or e['module'] in seen:
                continue
            seen.add(e['module'])
            mods.append({'id': e['module'], 'name': names.get(e['module'], e['module'].capitalize()), 'version': '1.0.0',
                         'enabled': True, 'entities': [x for x in self.entities if x['module'] == e['module']]})
        for m, (name, desc, _ble) in MOD_INFO.items():
            mods.append({'id': m, 'name': name, 'version': '1.1.0', 'description': desc,
                         'enabled': self.modules_on[m], 'entities': self.mod_entities(m)})
        return mods

    def mod_config(self, h, body, nonce):
        sid, values = body.get('section'), body.get('values')
        if not isinstance(values, dict):
            return self.answer(h, 400, {'ok': False, 'error': 'values', 'errors': {}}, nonce)
        errors, keep = self.mod_check(sid, values)
        if errors:
            return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': errors}, nonce)
        self.module_posts.append((sid, json.loads(json.dumps(values))))
        reboot = False
        if 'enabled' in keep and keep['enabled'] != self.modules_on[sid]:
            reboot = MOD_INFO[sid][2]            # the BLE modules start the radio: a restart
        on = keep.pop('enabled', self.modules_on[sid])
        self.mods[sid].update(keep)
        applied = dict(keep, enabled=on)
        if reboot:
            self.answer(h, 200, {'ok': True, 'applied': applied, 'pending': None, 'reboot': True}, nonce)

            def later():
                time.sleep(0.3)
                self.stop()
                time.sleep(self.fw_reboot_s)
                self.modules_on[sid] = on
                self.mod_states = {}
                self._mod_sync()
                self.booted_at = time.time()
                self.reboots += 1
                self.reboot()
                self.start()
            threading.Thread(target=later, daemon=True).start()
            return None
        self.modules_on[sid] = on
        self.mod_states = {k: v for k, v in self.mod_states.items() if k.split('.')[0] != sid}
        self._mod_sync()
        with self.cond:
            self.seq += 1
            self.events.append({'seq': self.seq, 'what': 'added' if on else 'removed', 'at': int(time.time())})
            self.cond.notify_all()
        return self.answer(h, 200, {'ok': True, 'applied': applied, 'pending': None}, nonce)

    def mod_command(self, h, body, nonce):
        ent = next((e for e in self.entities if e['id'] == body.get('entity')), None)
        if ent is None:
            return self.answer(h, 404, {'ok': False, 'error': 'unknown entity'}, nonce)
        action, args = body.get('action'), body.get('args') if isinstance(body.get('args'), dict) else {}
        if action not in ent['actions']:
            return self.answer(h, 400, {'ok': False, 'error': 'unknown action'}, nonce)
        st = self.mod_states[ent['id']]
        msg = action
        if ent['type'] == 'climate':
            self.climate_cmds.append((ent['id'], action, json.loads(json.dumps(args))))
            a = dict(st['attrs'])
            if action == 'set':
                vals = dict(args.get('values') or {})
                if 'attr' in args:
                    vals[args['attr']] = args.get('value')
                for k, v in vals.items():
                    if k == 'mode' and v not in MODES or k == 'fan' and v not in FANS or k == 'swing' and v not in SWINGS:
                        return self.answer(h, 400, {'ok': False, 'error': '%s: not one of its options' % k}, nonce)
                    if k == 'target' and (not isinstance(v, (int, float)) or not 16 <= v <= 30):
                        return self.answer(h, 400, {'ok': False, 'error': 'target: 16 to 30'}, nonce)
                    if k not in ('mode', 'target', 'fan', 'swing'):
                        return self.answer(h, 400, {'ok': False, 'error': 'unknown attr %s' % k}, nonce)
                a.update(vals)
                msg = ', '.join('%s %s' % kv for kv in sorted(vals.items()))
            elif action == 'on':
                a['mode'] = self.last_on.get(ent['id']) or 'cool'
            else:
                a['mode'] = 'off'
            if a['mode'] != 'off':
                self.last_on[ent['id']] = a['mode']
            st['attrs'] = a
            st['value'] = a['mode']
        elif ent['type'] == 'switch':
            st['value'] = action
        st['last'] = {'action': action, 'ok': True, 'at': int(time.time()), 'msg': msg}
        job = secrets.token_hex(4)
        threading.Timer(0.05, lambda: self.push(ent['id'], 'result')).start()
        return self.answer(h, 202, {'ok': True, 'job': job}, nonce)
