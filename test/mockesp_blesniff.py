#!/usr/bin/env python3
"""The blesniff module (the Bluetooth sniffer, gateway firmware 1.11.0) faked for ZIGMon's side: an ESP32-S3 gateway -
a subclass of mockesp_modules.ModuleGateway, as mockesp_wifisniff.py is for the Wi-Fi sniffer.

    blesniff.devices   sensor: devices heard in the last 5 min; attrs randomised, public - and macs, names ONLY with
                       share_macs (as the firmware does)                                   ("category": "diagnostic")
    blesniff.trackers  sensor: trackers now; attrs airtags, separated                      ("category": "diagnostic")
    blesniff.busiest   sensor: adverts per second (unit adv/s)                             ("category": "diagnostic")
    blesniff.alerts    sensor: warn/crit alerts since boot; attrs last_kind, last_text     ("category": "diagnostic")

Off by default. What the tests turn: bs_on, bs (the settings), bs_push() (a state event for each entity),
bs_alert(kind, level, ...) (a gateway event "ble_alert"). Every address and name is made up.
"""
import io
import json
import time
from urllib.parse import urlsplit

import mockesp_modules

MID = 'blesniff'
DEVICES = [('C4:11:22:33:44:55', 'Fake Buds'), ('E2:66:77:88:99:AA', 'Tag 7')]


class BleSniffGateway(mockesp_modules.ModuleGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.11.0')
        self.bs_on = False
        self.bs = {'share_macs': False, 'alerts_zigmon': True, 'tracker_minutes': 20}
        mockesp_modules.ModuleGateway.__init__(self, port, **kw)

    def bs_entities(self):
        if not self.bs_on:
            return []
        d = {'actions': [], 'confirm': [], 'category': 'diagnostic', 'module': MID, 'type': 'sensor'}
        dev = [{'key': 'randomised', 'label': 'Randomised addresses', 'type': 'number'},
               {'key': 'public', 'label': 'Public addresses', 'type': 'number'}]
        if self.bs['share_macs']:
            dev += [{'key': 'macs', 'label': 'Device addresses', 'type': 'text'}, {'key': 'names', 'label': 'Device names', 'type': 'text'}]
        return [dict(d, id=MID + '.devices', name='Bluetooth devices seen', attrs=dev),
                dict(d, id=MID + '.trackers', name='Bluetooth trackers seen', attrs=[
                    {'key': 'airtags', 'label': 'AirTags', 'type': 'number'}, {'key': 'separated', 'label': 'Separated', 'type': 'number'}]),
                dict(d, id=MID + '.busiest', name='Bluetooth adverts per second', unit='adv/s', attrs=[]),
                dict(d, id=MID + '.alerts', name='Bluetooth security alerts', attrs=[
                    {'key': 'last_kind', 'label': 'Last alert', 'type': 'text'}, {'key': 'last_text', 'label': 'Last alert text', 'type': 'text'}])]

    def bs_states(self):
        st = lambda v, a: {'available': True, 'value': v, 'busy': False, 'attrs': a, 'last': None}
        da = {'randomised': 31, 'public': 6}
        if self.bs['share_macs']:
            da.update(macs=','.join(m for m, _ in DEVICES), names=','.join(n for _, n in DEVICES))
        return {MID + '.devices': st(57, da), MID + '.trackers': st(2, {'airtags': 1, 'separated': 1}),
                MID + '.busiest': st(41.5, {}), MID + '.alerts': st(3, {'last_kind': 'tracker_following', 'last_text': 'Unknown AirTag'})}

    def _mod_sync(self):
        mockesp_modules.ModuleGateway._mod_sync(self)
        with self.lock:
            self.entities = [e for e in self.entities if e.get('module') != MID]
            for k in list(self.states):
                if k.startswith(MID + '.'):
                    del self.states[k]
            st = self.bs_states()
            for e in self.bs_entities():
                self.entities.append(e)
                self.states[e['id']] = st[e['id']]

    def bs_push(self):
        self._mod_sync()
        for e in self.bs_entities():
            self.push(e['id'], 'state')

    def bs_alert(self, kind, level, mac='', text='', name='', count=1, **more):
        data = dict({'kind': kind, 'level': level, 'count': count}, **more)
        if mac:
            data['mac'] = mac
        if name:
            data['name'] = name
        if text:
            data['text'] = text
        if self.bs['alerts_zigmon']:
            self.push_gateway('ble_alert', data)

    def describe_modules(self):
        mods = [m for m in mockesp_modules.ModuleGateway.describe_modules(self) if m['id'] != MID]
        mods.append({'id': MID, 'name': 'Bluetooth sniffer', 'version': '1.0.0', 'enabled': self.bs_on, 'entities': self.bs_entities(),
                     'description': 'Listens to Bluetooth adverts: devices and trackers near, alerts for a tracker following, '
                                    'popup spam and your devices\' names used, a pcap of the adverts.'})
        return mods

    def config_sections(self):
        return mockesp_modules.ModuleGateway.config_sections(self) + [{'id': MID, 'title': 'Bluetooth sniffer', 'fields': [
            {'key': 'enabled', 'label': 'Bluetooth sniffer', 'type': 'bool', 'value': self.bs_on},
            {'key': 'share_macs', 'label': 'Send device addresses to ZIGMon', 'type': 'bool', 'value': self.bs['share_macs']},
            {'key': 'alerts_zigmon', 'label': 'Security alerts to ZIGMon', 'type': 'bool', 'value': self.bs['alerts_zigmon']},
            {'key': 'tracker_minutes', 'label': 'A tracker following after', 'type': 'number', 'unit': 'min', 'min': 5, 'max': 240,
             'value': self.bs['tracker_minutes']}]}]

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
        if 'tracker_minutes' in vals and not (isinstance(vals['tracker_minutes'], int) and 5 <= vals['tracker_minutes'] <= 240):
            return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': {'tracker_minutes': 'tracker_minutes: 5 to 240'}}, nonce)
        on = vals.pop('enabled', self.bs_on)
        for k in self.bs:
            if k in vals:
                self.bs[k] = vals[k]
        changed = on != self.bs_on or 'share_macs' in vals
        self.bs_on = on
        self._mod_sync()
        if changed:
            with self.cond:
                self.seq += 1
                self.events.append({'seq': self.seq, 'what': 'added' if on else 'removed', 'at': int(time.time())})
                self.cond.notify_all()
        return self.answer(h, 200, {'ok': True, 'applied': dict(vals, enabled=on), 'pending': None}, nonce)
