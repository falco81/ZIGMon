#!/usr/bin/env python3
"""Firmware 1.3.0 (esp32/PROTOCOL.md 5.2 and 11.10), faked for ZIGMon's side: a subclass of mockesp.FakeGateway with

    button.boot                 the board button: type button, "input": true, no actions; presses are "press" events
    blesense.hall_motion        a Shelly BLU Motion: a sensor (illuminance, battery) and its binary sensor
    blesense.hall_motion_motion   binary_sensor, device_class motion
    blesense.front_door_window  a Door/Window's binary sensor, device_class window
    blesense.wall_button2       a Wall Switch 4's second button: input button
    blepresence.jan_phone       a tag with its identity ("tag": "mac:..."), the same on every gateway that sees it
    store-and-forward           hello's "store_forward"/"stored", GET /zigmon/v1/stored?after=&max= (kept events with
                                "replayed": true and their own "at"; everything up to `after` acknowledged)
    the section "blesense"      GET/POST /config: its devices as objects with a write-only "key" item field

What the tests turn: keep(entity, what, at, **state) - an event kept while ZIGMon was away; press(entity, word) - a
live press; seen(tag rssi, here) - the tag's signal here; stored_calls (every GET /stored), config_posts.
"""
import collections
import hashlib
import hmac
import json
import time
from urllib.parse import parse_qs, urlsplit

import mockesp

TAG = 'mac:7C:C6:B6:61:44:9A'
ENTS = [
    {'id': 'button.boot', 'module': 'button', 'type': 'button', 'input': True, 'name': 'Gateway button', 'actions': [],
     'presses': ['press', 'double_press', 'triple_press', 'long_press'],
     'attrs': [{'key': 'press', 'label': 'Last press', 'type': 'string'}, {'key': 'presses', 'label': 'Presses', 'type': 'number'},
               {'key': 'at', 'label': 'Pressed at', 'type': 'number', 'unit': 's'}], 'confirm': []},
    {'id': 'blesense.hall_motion', 'module': 'blesense', 'type': 'sensor', 'name': 'Hall motion', 'actions': [],
     'attrs': [{'key': 'illuminance', 'label': 'Illuminance', 'type': 'number', 'unit': 'lx'},
               {'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%'},
               {'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}], 'confirm': []},
    {'id': 'blesense.hall_motion_motion', 'module': 'blesense', 'type': 'binary_sensor', 'name': 'Hall motion Motion',
     'device_class': 'motion', 'parent': 'blesense.hall_motion', 'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'blesense.front_door_window', 'module': 'blesense', 'type': 'binary_sensor', 'name': 'Front door Window',
     'device_class': 'window', 'parent': 'blesense.front_door', 'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'blesense.wall_button2', 'module': 'blesense', 'type': 'button', 'input': True, 'name': 'Wall switch button 2',
     'actions': [], 'presses': ['press', 'double_press', 'triple_press', 'long_press', 'hold_press'],
     'attrs': [{'key': 'press', 'label': 'Last press', 'type': 'string'}, {'key': 'presses', 'label': 'Presses', 'type': 'number'}],
     'confirm': []},
    {'id': 'blepresence.jan_phone', 'module': 'blepresence', 'type': 'binary_sensor', 'name': "Jan's phone",
     'device_class': 'presence', 'tag': TAG, 'actions': [],
     'attrs': [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'},
               {'key': 'last_seen', 'label': 'Last seen', 'type': 'number', 'unit': 's'}], 'confirm': []},
]


class Gateway130(mockesp.FakeGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.3.0')
        kw.setdefault('led', False)
        mockesp.FakeGateway.__init__(self, port, **kw)
        self.entities = [e for e in self.entities if e['module'] != 'yeelock' and e['module'] != 'climate'] + \
            json.loads(json.dumps(ENTS))
        now = int(time.time())
        self.states = {
            'button.boot': {'available': True, 'value': None, 'busy': False, 'last': None, 'attrs': {'press': None, 'presses': 0, 'at': None}},
            'blesense.hall_motion': {'available': True, 'value': None, 'busy': False, 'last': None,
                                     'attrs': {'illuminance': 120, 'battery': 97, 'rssi': -66}},
            'blesense.hall_motion_motion': {'available': True, 'value': False, 'busy': False, 'last': None, 'attrs': {}},
            'blesense.front_door_window': {'available': True, 'value': False, 'busy': False, 'last': None, 'attrs': {}},
            'blesense.wall_button2': {'available': True, 'value': None, 'busy': False, 'last': None, 'attrs': {'press': None, 'presses': 0}},
            'blepresence.jan_phone': {'available': True, 'value': False, 'busy': False, 'last': None,
                                      'attrs': {'rssi': None, 'last_seen': now}},
        }
        self.kept = []                       # (rid, event) the gateway kept while ZIGMon was away
        self.rid = 1000
        self.stored_calls = []
        self.store_forward = True
        self.sensors = [{'name': 'Hall motion', 'mac': '7C:C6:B6:61:2B:0E', 'format': 'bthome', 'id': 'hall_motion', 'key': ''},
                        {'name': 'Hall H&T', 'mac': '7C:C6:B6:61:2A:51', 'format': 'bthome', 'id': 'hall_ht', 'key': '231d39c1d7cc1ab1aee224cd096db932'}]
        self.config['blesense'] = {}

    # -- what the tests turn --
    def keep(self, entity, what='state', at=None, press=None, **state):
        with self.lock:
            st = json.loads(json.dumps(self.states[entity]))
            st.update(state)
            self.rid += 1
            ev = {'seq': self.rid - 900, 'boot': 'deadbeef', 'entity': entity, 'state': st, 'what': what,
                  'at': int(at or time.time()), 'replayed': True}
            if press:
                ev['press'] = press
            self.kept.append((self.rid, ev))
            return self.rid

    def press(self, entity, word):
        with self.cond:
            st = self.states[entity]
            st['value'] = word
            st['attrs']['press'] = word
            st['attrs']['presses'] = (st['attrs'].get('presses') or 0) + 1
            self.seq += 1
            self.events.append({'seq': self.seq, 'entity': entity, 'state': json.loads(json.dumps(st)), 'what': 'press',
                                'press': word, 'at': int(time.time())})
            self.cond.notify_all()

    def seen(self, rssi, here=True):
        self.push('blepresence.jan_phone', 'state', value=here,
                  attrs={'rssi': rssi, 'last_seen': int(time.time())})

    # -- the config section of the BLE sensors: a write-only key per item --
    def config_sections(self):
        secs = mockesp.FakeGateway.config_sections(self)
        items = []
        for s_ in self.sensors:
            one = {k: s_[k] for k in ('name', 'mac', 'format', 'id')}
            one['key_set'] = bool(s_['key'])
            if s_['key']:
                one['key_hint'] = s_['key'][-2:]
            items.append(one)
        secs.insert(1, {'id': 'blesense', 'title': 'BLE sensors', 'fields': [
            {'key': 'scan_window', 'label': 'Scan for', 'type': 'number', 'value': 30, 'min': 5, 'max': 600},
            {'key': 'devices', 'label': 'Sensors', 'type': 'objects', 'item_label': 'sensor', 'max_items': 20, 'can_add': True,
             'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                             {'key': 'mac', 'label': 'Address', 'type': 'text', 'max_len': 17},
                             {'key': 'format', 'label': 'Format', 'type': 'select', 'default': 'auto',
                              'options': [{'value': 'auto', 'label': 'Any'}, {'value': 'bthome', 'label': 'BTHome v2'}]},
                             {'key': 'key', 'label': 'Encryption key', 'type': 'secret', 'max_len': 32},
                             {'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True}],
             'value': items}]})
        return secs

    def config_check(self, sid, values):
        if sid != 'blesense':
            return mockesp.FakeGateway.config_check(self, sid, values)
        devs = values.get('devices')
        if not isinstance(devs, list):
            return {'devices': 'a list'}, {}
        nxt = []
        for i, it in enumerate(devs):
            old = next((s for s in self.sensors if it.get('id') and s['id'] == it.get('id')), None)
            key = it.get('key')
            if key not in (None, '', '-') and not (isinstance(key, str) and len(key) == 32):
                return {'devices': 'item %d: key: 32 hex digits' % (i + 1)}, {}
            one = {'name': it.get('name'), 'mac': it.get('mac'), 'format': it.get('format', 'auto'), 'id': (old or {}).get('id') or 'new%d' % i,
                   'key': (old or {}).get('key', '') if key in (None, '') else '' if key == '-' else key}
            nxt.append(one)
        self.sensors = nxt
        return {}, {}

    # -- the routes --
    def handle(self, h, method):
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        if what not in ('stored', 'hello'):
            return mockesp.FakeGateway.handle(self, h, method)
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        self.requests.append((method, h.path))
        ts, nonce, sig = (h.headers.get('X-Zigmon-Ts') or ''), (h.headers.get('X-Zigmon-Nonce') or ''), (h.headers.get('X-Zigmon-Sig') or '')
        with self.lock:
            if self.key is None:
                return self.answer(h, 401, {'ok': False, 'error': 'not paired'}, sign=False)
            want = hmac.new(self.key, ('%s\n%s\n%s\n%s\n%s' % (method, h.path, ts, nonce, mockesp.sha(raw))).encode(),
                            hashlib.sha256).hexdigest()
            if not hmac.compare_digest(want, sig) or not ts.isdigit() or abs(int(ts) - time.time()) > 120:
                return self.answer(h, 401, {'ok': False, 'error': 'bad signature'}, sign=False)
            self.nonces.append((nonce, time.time()))
        if what == 'hello':
            hello = {'v': 1, 'id': self.gw_id, 'name': self.name, 'fw': self.fw, 'model': self.model, 'mac_tail': self.gw_id[-6:],
                     'time_set': True, 'uptime': 1234, 'rssi': -58, 'fw_update': True, 'config': True, 'fw_build': 1764300000,
                     'board': 'slzb-06mg26u', 'net': 'eth'}
            if self.store_forward:
                hello.update(store_forward=True, stored=len(self.kept))
            return self.answer(h, 200, hello, nonce)
        q = parse_qs(url.query)
        after = int((q.get('after') or ['0'])[0])
        most = min(20, int((q.get('max') or ['20'])[0]))
        with self.lock:
            self.stored_calls.append((after, most))
            self.kept = [(r, e) for r, e in self.kept if r > after]
            out = [dict(e, rid=r) for r, e in self.kept[:most]] if most else []
            more = len(self.kept) > len(out)
        return self.answer(h, 200, {'v': 1, 'events': out, 'more': more, 'count': len(self.kept), 'enabled': True}, nonce)
