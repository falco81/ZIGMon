#!/usr/bin/env python3
"""The efr32radio module (esp32/PROTOCOL.md section 14) faked for ZIGMon's side: an SLZB-06Mg26U gateway
(board "slzb-06mg26u") whose EFR32 runs ZIGMon radio - a subclass of mockesp_modules.ModuleGateway.

    efr32radio.status       sensor: ready|foreign|...; attrs firmware, version, temperature, tx_power,
                            adverts, best_zigbee, best_wifi                         ("category": "diagnostic")
    efr32radio.temperature  sensor, °C                                               ("category": "diagnostic")
    efr32radio.noise_11..26 sensors, dBm, while the spectrum runs                    ("category": "diagnostic")

Off by default, switched at once. What the tests turn: efr_on, efr (the settings), efr_state ('ready' or
'foreign'), efr_noise (16 dBm values), efr_push() (a state event for each of its entities).
"""
import io
import json
import time
from urllib.parse import urlsplit

import mockesp_modules

MID = 'efr32radio'


class Efr32Gateway(mockesp_modules.ModuleGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.3.0')
        kw.setdefault('board', 'slzb-06mg26u')
        self.efr_on = False
        self.efr_state = 'ready'
        self.efr = {'ble_rx': True, 'esp_scan': False, 'spectrum': True, 'tx_power': 10, 'sweep_ms': 1000}
        self.efr_noise = [-61, -59, -60, -62, -95, -88, -75, -70, -66, -97, -74, -60, -63, -64, -96, -97]
        mockesp_modules.ModuleGateway.__init__(self, port, **kw)

    def efr_entities(self):
        if not self.efr_on:
            return []
        diag = {'actions': [], 'confirm': [], 'category': 'diagnostic', 'module': MID}
        out = [dict(diag, id=MID + '.status', type='sensor', name='EFR32 radio', attrs=[
            {'key': 'firmware', 'label': 'Firmware', 'type': 'string'}, {'key': 'version', 'label': 'Version', 'type': 'string'},
            {'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'},
            {'key': 'tx_power', 'label': 'TX power', 'type': 'number', 'unit': 'dBm'},
            {'key': 'adverts', 'label': 'BLE adverts', 'type': 'number'},
            {'key': 'best_zigbee', 'label': 'Quietest Zigbee channel', 'type': 'number'},
            {'key': 'best_wifi', 'label': 'Quietest Wi-Fi channel', 'type': 'number'}]),
            dict(diag, id=MID + '.temperature', type='sensor', name='EFR32 temperature', unit='°C', attrs=[])]
        if self.efr['spectrum']:
            out += [dict(diag, id='%s.noise_%d' % (MID, ch), type='sensor', name='Zigbee channel %d noise' % ch, unit='dBm', attrs=[])
                    for ch in range(11, 27)]
        return out

    def efr_states(self):
        ready = self.efr_state == 'ready'
        out = {MID + '.status': {'available': True, 'value': self.efr_state, 'busy': False, 'last': None,
                                 'attrs': dict({'firmware': 'zigmon' if ready else 'ezsp'},
                                               **({'version': '1.0.0', 'temperature': 31.8, 'tx_power': 10.0, 'adverts': 4821,
                                                   'best_zigbee': 15, 'best_wifi': 6} if ready else {}))},
               MID + '.temperature': {'available': ready, 'value': 31.8 if ready else None, 'busy': False, 'attrs': {}, 'last': None}}
        for ch, v in zip(range(11, 27), self.efr_noise):
            out['%s.noise_%d' % (MID, ch)] = {'available': ready, 'value': v if ready else None, 'busy': False, 'attrs': {}, 'last': None}
        return out

    def _mod_sync(self):
        mockesp_modules.ModuleGateway._mod_sync(self)
        with self.lock:
            self.entities = [e for e in self.entities if e.get('module') != MID]
            for k in list(self.states):
                if k.startswith(MID + '.'):
                    del self.states[k]
            st = self.efr_states()
            for e in self.efr_entities():
                self.entities.append(e)
                self.states[e['id']] = st[e['id']]

    def efr_push(self):
        self._mod_sync()
        for e in self.efr_entities():
            self.push(e['id'], 'state')

    def describe_modules(self):
        mods = [m for m in mockesp_modules.ModuleGateway.describe_modules(self) if m['id'] != MID]
        mods.append({'id': MID, 'name': 'EFR32 radio', 'version': '1.0.0',
                     'description': 'The board\'s EFR32 as a second 2.4 GHz radio (instead of Zigbee): BLE receive and send, '
                                    'Mi-Light/XN297 for Light remotes, a spectrum view', 'enabled': self.efr_on,
                     'entities': self.efr_entities()})
        return mods

    def config_sections(self):
        return mockesp_modules.ModuleGateway.config_sections(self) + [{'id': MID, 'title': 'EFR32 radio', 'fields': [
            {'key': 'enabled', 'label': 'Enabled', 'type': 'bool', 'value': self.efr_on},
            {'key': 'ble_rx', 'label': 'BLE receiver', 'type': 'bool', 'value': self.efr['ble_rx']},
            {'key': 'esp_scan', 'label': 'Keep the ESP32\'s own BLE scan', 'type': 'bool', 'value': self.efr['esp_scan']},
            {'key': 'spectrum', 'label': 'Spectrum', 'type': 'bool', 'value': self.efr['spectrum']},
            {'key': 'sweep_ms', 'label': 'A sweep every', 'type': 'number', 'unit': 'ms', 'min': 250, 'max': 10000, 'value': self.efr['sweep_ms']},
            {'key': 'tx_power', 'label': 'TX power', 'type': 'number', 'unit': 'dBm', 'min': -30, 'max': 20, 'value': self.efr['tx_power']}]}]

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
        mine = (what == 'config' and method == 'POST' and body.get('section') == MID) or \
               (what == 'command' and method == 'POST' and str(body.get('entity') or '').startswith(MID + '.'))
        if not mine:
            return mockesp_modules.ModuleGateway.handle(self, h, method)
        self.requests.append((method, h.path))
        nonce = self._check(h, method, raw)
        if nonce is None:
            return None
        if what == 'command':
            return self.answer(h, 400, {'ok': False, 'error': 'a sensor has no actions'}, nonce)
        vals = body.get('values') if isinstance(body.get('values'), dict) else {}
        self.module_posts.append((MID, json.loads(json.dumps(vals))))
        if 'tx_power' in vals and not (isinstance(vals['tx_power'], int) and -30 <= vals['tx_power'] <= 20):
            return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': {'tx_power': 'tx_power: -30 to 20'}}, nonce)
        on = vals.pop('enabled', self.efr_on)
        for k in self.efr:
            if k in vals:
                self.efr[k] = vals[k]
        changed = on != self.efr_on or 'spectrum' in vals
        self.efr_on = on
        self._mod_sync()
        if changed:
            with self.cond:
                self.seq += 1
                self.events.append({'seq': self.seq, 'what': 'added' if on else 'removed', 'at': int(time.time())})
                self.cond.notify_all()
        return self.answer(h, 200, {'ok': True, 'applied': dict(vals, enabled=on), 'pending': None}, nonce)
