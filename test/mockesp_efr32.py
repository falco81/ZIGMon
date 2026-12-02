#!/usr/bin/env python3
"""The efr32radio module (esp32/PROTOCOL.md section 14) faked for ZIGMon's side: an SLZB-06Mg26U gateway
(board "slzb-06mg26u") whose EFR32 runs ZIGMon radio - a subclass of mockesp_modules.ModuleGateway.

    efr32radio.status       sensor: ready|foreign|...; attrs firmware, version, temperature, tx_power,
                            adverts, best_zigbee, best_wifi                         ("category": "diagnostic")
    efr32radio.temperature  sensor, °C                                               ("category": "diagnostic")
    efr32radio.noise_11..26 sensors, dBm, while the spectrum runs                    ("category": "diagnostic")

Off by default, switched at once. What the tests turn: efr_on, efr (the settings), efr_state ('ready' or
'foreign'), efr_noise (16 dBm values), efr_push() (a state event for each of its entities).

(5.62, PROTOCOL.md 14.7) The radio's firmware, as the gateway takes it: hello says "radio_fw": true; GET
/radio-firmware, POST /radio-firmware/begin, /chunk?offset=N (raw), /finish (the SHA-256, a ZIGMon radio .gbl of
the version announced), /abort, /offer. After finish the "EFR32" installs it in rfw_install_s, then answers with it -
unless its version is in rfw_crash: then the one before is put back ("restored"). What the tests turn: rfw_version
(running; None for Zigbee), rfw_crash, rfw_fail ('begin'|'finish'), rfw_request_install(version) (Install pressed on
its EFR32 radio page). What they read: rfw_offers, rfw_chunks, rfw_installed (each version written).
"""
import hashlib
import io
import json
import threading
import time
from urllib.parse import urlsplit

import mockesp
import mockesp_modules

try:
    import zigmon as _z                       # the GBL check as ZIGMon makes it (the same rules as the gateway's)
except Exception:                             # noqa: BLE001
    _z = None

MID = 'efr32radio'


class Efr32Gateway(mockesp_modules.ModuleGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.3.0')
        kw.setdefault('board', 'slzb-06mg26u')
        self.efr_on = False
        self.efr_state = 'ready'
        self.efr = {'ble_rx': True, 'esp_scan': False, 'spectrum': True, 'tx_power': 10, 'sweep_ms': 1000}
        self.efr_noise = [-61, -59, -60, -62, -95, -88, -75, -70, -66, -97, -74, -60, -63, -64, -96, -97]
        # (5.62) the radio's firmware
        self.rfw_version, self.rfw_builtin, self.rfw_kept = '1.0.1', '1.0.1', None
        self.rfw_crash, self.rfw_fail, self.rfw_install_s = set(), None, 0.6
        self.rfw_offers, self.rfw_chunks, self.rfw_installed = [], [], []
        self.rfw_job, self.rfw_last, self.rfw_request, self.rfw_state = None, None, None, 'idle'
        mockesp_modules.ModuleGateway.__init__(self, port, **kw)

    def answer(self, h, status, obj, nonce=None, sign=True):
        if isinstance(obj, dict) and 'mac_tail' in obj and 'fw' in obj and 'model' in obj:
            obj = dict(obj, radio_fw=True, radio_target='efr32mg26')     # hello: a second radio it updates
        return mockesp_modules.ModuleGateway.answer(self, h, status, obj, nonce, sign)

    def rfw_request_install(self, version, cut=False):
        """Install... on the radio page. cut: the event as gateway firmware 1.3.2 - 1.3.6 really emitted it - its name cut
        at 15 characters, so not "request" but the request's keys beside seq and what, its "at" the event's."""
        with self.cond:
            self.rfw_request = {'version': version, 'at': int(time.time()), 'by': 'web'}
            self.seq += 1
            if cut:
                self.events.append(dict(self.rfw_request, seq=self.seq, what='radio_fw_request'[:15], at=int(time.time()) + 1))
            else:
                self.events.append({'seq': self.seq, 'what': 'radio_fw_request', 'request': dict(self.rfw_request), 'at': int(time.time())})
            self.cond.notify_all()

    def rfw_status(self):
        st = {'available': True, 'module_on': self.efr_on, 'target': 'efr32mg26', 'board': 'slzb-06mg26u',
              'running': {'firmware': 'zigmon' if self.rfw_version else 'ezsp',
                          'label': 'ZIGMon radio' if self.rfw_version else 'Zigbee NCP (EmberZNet, EZSP/ASH)', 'version': self.rfw_version},
              'builtin': {'version': self.rfw_builtin, 'size': 84368, 'sha256': '0' * 64},
              'kept': {'version': self.rfw_kept, 'size': 84368, 'data_partition': False} if self.rfw_kept else None,
              'chunk': 16384, 'max_size': 1048576, 'verify_s': 6, 'state': self.rfw_state,
              'progress': int(len(self.rfw_job['buf']) * 99 / max(1, self.rfw_job['size'])) if self.rfw_job else 0,
              'update': None, 'last': self.rfw_last, 'offer': self.rfw_offers[-1] if self.rfw_offers else [],
              'request': self.rfw_request}
        return st

    def _rfw_install(self, version):
        time.sleep(self.rfw_install_s)
        with self.lock:
            before = self.rfw_version
            self.rfw_installed.append(version)
            if version in self.rfw_crash:
                self.rfw_last = {'ok': False, 'restored': True, 'by': 'zigmon', 'version': version, 'from': before or '',
                                 'msg': 'ZIGMon radio %s did not answer within 6 s: ZIGMon radio %s (the one that ran before) installed again'
                                        % (version, before or self.rfw_builtin), 'at': int(time.time())}
                self.rfw_version = before or self.rfw_builtin
            else:
                self.rfw_kept = version
                self.rfw_version = version
                self.rfw_last = {'ok': True, 'restored': False, 'by': 'zigmon', 'version': version, 'from': before or '',
                                 'msg': 'ZIGMon radio %s installed and answering' % version, 'at': int(time.time())}
            self.rfw_state = 'idle'

    def rfw_handle(self, h, method, what, url, raw, body, nonce):
        if what == 'radio-firmware' and method == 'GET':
            with self.lock:
                return self.answer(h, 200, self.rfw_status(), nonce)
        if what == 'radio-firmware/offer' and method == 'POST':
            vs = body.get('versions')
            if not isinstance(vs, list) or len(vs) > 20 or any(v.get('target') != 'efr32mg26' for v in vs if isinstance(v, dict)):
                return self.answer(h, 400, {'ok': False, 'error': 'versions: at most 20, for efr32mg26'}, nonce)
            self.rfw_offers.append(vs)
            # (gateway 1.3.2) the radio modes' images of ZIGMon's repository, beside the versions (None: not sent)
            self.rfw_offer_images = getattr(self, 'rfw_offer_images', []) + [body.get('images')]
            if self.rfw_request and self.rfw_request['version'] not in [v.get('version') for v in vs]:
                self.rfw_request = None
            return self.answer(h, 200, {'ok': True, 'kept': len(vs)}, nonce)
        if what == 'radio-firmware/begin' and method == 'POST':
            if not self.efr_on:
                return self.answer(h, 409, {'ok': False, 'error': 'the EFR32 radio module is off: switch it on first'}, nonce)
            if self.rfw_job is not None or self.rfw_state != 'idle' or self.rfw_fail == 'begin':
                return self.answer(h, 409, {'ok': False, 'error': 'busy'}, nonce)
            size, digest, version = body.get('size'), str(body.get('sha256') or ''), str(body.get('version') or '')
            if not isinstance(size, int) or not 64 <= size <= 1048576 or len(digest) != 64 or body.get('target', 'efr32mg26') != 'efr32mg26':
                return self.answer(h, 400, {'ok': False, 'error': 'the size or target is wrong'}, nonce)
            if self.rfw_version and mockesp.vkey(version) < mockesp.vkey(self.rfw_version) and body.get('downgrade') is not True:
                return self.answer(h, 400, {'ok': False, 'error': 'a downgrade must be confirmed', 'downgrade_required': True}, nonce)
            with self.lock:
                self.rfw_job = {'size': size, 'sha256': digest, 'version': version, 'buf': bytearray()}
                self.rfw_state, self.rfw_request = 'receiving', None
            return self.answer(h, 200, {'ok': True, 'chunk': 16384}, nonce)
        if what == 'radio-firmware/chunk' and method == 'POST':
            from urllib.parse import parse_qs
            off = int((parse_qs(url.query).get('offset') or ['-1'])[0])
            with self.lock:
                job = self.rfw_job
                if job is None:
                    return self.answer(h, 409, {'ok': False, 'error': 'no radio update is in progress'}, nonce)
                if off != len(job['buf']):
                    return self.answer(h, 409, {'ok': False, 'error': 'wrong offset', 'expect': len(job['buf'])}, nonce)
                if len(raw) > 16384 or len(job['buf']) + len(raw) > job['size']:
                    return self.answer(h, 400, {'ok': False, 'error': 'too much'}, nonce)
                job['buf'] += raw
                self.rfw_chunks.append((off, len(raw)))
                return self.answer(h, 200, {'ok': True, 'received': len(job['buf'])}, nonce)
        if what == 'radio-firmware/finish' and method == 'POST':
            with self.lock:
                job = self.rfw_job
                if job is None:
                    return self.answer(h, 409, {'ok': False, 'error': 'no update is in progress'}, nonce)
                data = bytes(job['buf'])
                why = None
                if len(data) != job['size']:
                    why = 'the image is short'
                elif self.rfw_fail == 'finish' or hashlib.sha256(data).hexdigest() != job['sha256']:
                    why = 'the SHA-256 does not match'
                elif _z is not None:
                    try:
                        if _z.esp_gbl_inspect(data)['version'] != job['version']:
                            why = 'the image carries another version than announced'
                    except ValueError as e:
                        why = str(e)
                self.rfw_job = None
                if why:
                    self.rfw_state = 'idle'
                    self.rfw_last = {'ok': False, 'restored': False, 'by': 'zigmon', 'version': job['version'], 'msg': why,
                                     'at': int(time.time())}
                    return self.answer(h, 400, {'ok': False, 'error': why}, nonce)
                self.rfw_state = 'flashing'
            threading.Thread(target=self._rfw_install, args=(job['version'],), daemon=True).start()
            return self.answer(h, 200, {'ok': True, 'installing': True}, nonce)
        if what == 'radio-firmware/abort' and method == 'POST':
            with self.lock:
                self.rfw_job = None
                if self.rfw_state == 'receiving':
                    self.rfw_state = 'idle'
            return self.answer(h, 200, {'ok': True}, nonce)
        return self.answer(h, 404, {'ok': False, 'error': 'unknown'}, nonce)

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
            body = json.loads(raw) if raw and what not in ('firmware/chunk', 'radio-firmware/chunk') else {}
        except ValueError:
            body = {}
        body = body if isinstance(body, dict) else {}
        if what.startswith('radio-firmware'):               # (5.62) the radio's firmware
            self.requests.append((method, h.path))
            nonce = self._check(h, method, raw)
            if nonce is None:
                return None
            return self.rfw_handle(h, method, what, url, raw, body, nonce)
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
