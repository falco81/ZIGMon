#!/usr/bin/env python3
"""A fake ESP32 gateway with fallback rules (esp32/PROTOCOL.md 20): a subclass of mockesp.FakeGateway whose hello says
"fallback": 1 with the hash of the set it holds and how far its log is, that takes POST /zigmon/v1/fallback-rules
(checked as the firmware checks it: at most 32, a press or a cond, on/off/toggle, an entity or a Shelly plug) and
answers GET /zigmon/v1/fallback-rules?after=. Its entities: a BLE button, a BLE motion sensor, a BLE door sensor, an
I2C sensor, a GPIO relay, a GPIO button, a lamp and a lock. Every name and number is made up."""
import io
import json
import time
from urllib.parse import parse_qs, urlsplit

import mockesp
import mockesp_modules

ENTS = [
    {'id': 'blesense.hall_button', 'module': 'blesense', 'type': 'button', 'name': 'Hall button', 'input': True,
     'presses': ['press', 'double_press', 'long_press', 'hold_press'], 'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'blesense.hall_motion', 'module': 'blesense', 'type': 'binary_sensor', 'name': 'Hall motion',
     'device_class': 'motion', 'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'blesense.front_door', 'module': 'blesense', 'type': 'binary_sensor', 'name': 'Front door',
     'device_class': 'door', 'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'i2c.study', 'module': 'i2c', 'type': 'sensor', 'name': 'Study climate', 'value_attr': 'temperature', 'unit': '°C',
     'actions': [], 'attrs': [{'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'},
                              {'key': 'humidity', 'label': 'Humidity', 'type': 'number', 'unit': '%'}], 'confirm': []},
    {'id': 'gpio.relay', 'module': 'gpio', 'type': 'switch', 'name': 'Porch relay', 'actions': ['on', 'off', 'toggle'],
     'attrs': [], 'confirm': []},
    {'id': 'gpio.doorbell', 'module': 'gpio', 'type': 'binary_sensor', 'name': 'Doorbell', 'device_class': 'button',
     'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'lightremote.desk', 'module': 'lightremote', 'type': 'light', 'name': 'Desk lamp',
     'actions': ['on', 'off', 'toggle'], 'attrs': [], 'confirm': []},
]
STATES = {
    'blesense.hall_button': {'available': True, 'value': None, 'busy': False, 'attrs': {'presses': 0}, 'last': None},
    'blesense.hall_motion': {'available': True, 'value': False, 'busy': False, 'attrs': {}, 'last': None},
    'blesense.front_door': {'available': True, 'value': False, 'busy': False, 'attrs': {}, 'last': None},
    'i2c.study': {'available': True, 'value': 21.4, 'busy': False, 'attrs': {'temperature': 21.4, 'humidity': 48}, 'last': None},
    'gpio.relay': {'available': True, 'value': 'off', 'busy': False, 'attrs': {}, 'last': None},
    'gpio.doorbell': {'available': True, 'value': False, 'busy': False, 'attrs': {}, 'last': None},
    'lightremote.desk': {'available': True, 'value': 'off', 'busy': False, 'attrs': {}, 'last': None},
}


class FallbackGateway(mockesp.FakeGateway):
    def __init__(self, port, takes=True, **kw):
        kw.setdefault('fw', '1.3.3')
        mockesp.FakeGateway.__init__(self, port, **kw)
        self.entities = [e for e in self.entities if e['module'] in ('yeelock', 'led')][:1] + json.loads(json.dumps(ENTS))
        self.states.update(json.loads(json.dumps(STATES)))
        self.takes = takes                   # False: a firmware from before (no "fallback" in hello, 404)
        self.fb = {'hash': '', 'rules': [], 'grace_s': 60}
        self.fb_posts = []
        self.fb_fired = []                   # [{'seq', ...}] what its rules did

    def handle(self, h, method):
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        if what not in ('hello', 'fallback-rules'):
            return mockesp.FakeGateway.handle(self, h, method)
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        if what == 'fallback-rules' and not self.takes:
            return mockesp.FakeGateway.handle(self, h, method)
        if what == 'hello' and method == 'GET':
            if not self.takes:
                return mockesp.FakeGateway.handle(self, h, method)
            self.requests.append((method, h.path))
            nonce = mockesp_modules.ModuleGateway._check(self, h, method, raw)
            if nonce is None:
                return None
            up = 1234 if self.booted_at is None else int(time.time() - self.booted_at)
            return self.answer(h, 200, {
                'v': 1, 'id': self.gw_id, 'name': self.name, 'fw': self.fw, 'model': self.model, 'mac_tail': self.gw_id[-6:],
                'time_set': True, 'uptime': up, 'rssi': -55, 'boot': self.boot, 'fw_update': True, 'config': True,
                'fw_build': 1764300000, 'identify': True, 'hostname': self.config['system']['hostname'],
                'fallback': 1, 'fallback_hash': self.fb['hash'], 'fallback_seq': len(self.fb_fired)}, nonce)
        self.requests.append((method, h.path))
        nonce = mockesp_modules.ModuleGateway._check(self, h, method, raw)
        if nonce is None:
            return None
        if method == 'GET':
            after = int((parse_qs(url.query).get('after') or ['0'])[0] or 0)
            return self.answer(h, 200, {'v': 1, 'hash': self.fb['hash'], 'rules': len(self.fb['rules']),
                                        'fired': [f for f in self.fb_fired if f['seq'] > after]}, nonce)
        try:
            body = json.loads(raw)
        except ValueError:
            return self.answer(h, 400, {'ok': False, 'error': 'bad JSON'}, nonce)
        rules = body.get('rules') if isinstance(body, dict) else None
        if not isinstance(rules, list) or len(rules) > 32:
            return self.answer(h, 400, {'ok': False, 'error': 'rules: at most 32'}, nonce)
        for i, r in enumerate(rules):
            ok = isinstance(r, dict) and r.get('on') in ('press', 'cond') and r.get('do') in ('on', 'off', 'toggle') \
                and isinstance(r.get('target'), dict) and (r['target'].get('entity') or r['target'].get('shelly')) \
                and not str(r['target'].get('entity') or '').startswith('yeelock.')
            if not ok:
                return self.answer(h, 400, {'ok': False, 'error': 'rules: item %d' % (i + 1)}, nonce)
        self.fb_posts.append(body)
        self.fb = {'hash': body.get('hash') or '', 'rules': rules, 'grace_s': body.get('grace_s')}
        return self.answer(h, 200, {'ok': True, 'rules': len(rules), 'hash': self.fb['hash'], 'stored': True, 'max': 32}, nonce)
