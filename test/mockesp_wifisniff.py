#!/usr/bin/env python3
"""The wifisniff module (esp32/PROTOCOL.md section 15) faked for ZIGMon's side: an SLZB-06Mg26U gateway on Ethernet
whose Wi-Fi mode is Sniffer - a subclass of mockesp_modules.ModuleGateway.

    wifisniff.aps        sensor: access points heard; attrs hidden, open, wpa3          ("category": "diagnostic")
    wifisniff.stations   sensor: stations heard; attrs randomised - and macs, probes ONLY with share_macs (as the
                         firmware's Db::stationSummary does)                            ("category": "diagnostic")
    wifisniff.busiest / wifisniff.quietest / wifisniff.own_util / wifisniff.alerts      ("category": "diagnostic")

Off by default. What the tests turn: ws_on, ws (the settings), ws_push() (a state event for each entity),
ws_alert(kind, level, ...) (a gateway event "wifi_alert", PROTOCOL.md 15.4). Every address and name is made up.
"""
import io
import json
import time
from urllib.parse import urlsplit

import mockesp_modules

MID = 'wifisniff'
STATIONS = [('DA:01:02:03:04:05', ['Train Wi-Fi', 'Hotel Lobby']), ('A4:5E:60:01:02:03', ['Office'])]


class SniffGateway(mockesp_modules.ModuleGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.3.0')
        kw.setdefault('board', 'slzb-06mg26u')
        self.ws_on = False
        self.ws = {'share_macs': False, 'alerts_zigmon': True, 'hop': 'all', 'dwell_ms': 250}
        mockesp_modules.ModuleGateway.__init__(self, port, **kw)

    def ws_entities(self):
        if not self.ws_on:
            return []
        d = {'actions': [], 'confirm': [], 'category': 'diagnostic', 'module': MID, 'type': 'sensor'}
        sta = [{'key': 'randomised', 'label': 'Randomised addresses', 'type': 'number'}]
        if self.ws['share_macs']:
            sta += [{'key': 'macs', 'label': 'Station addresses', 'type': 'text'}, {'key': 'probes', 'label': 'Networks searched for', 'type': 'text'}]
        return [dict(d, id=MID + '.aps', name='Wi-Fi access points seen', attrs=[{'key': 'hidden', 'label': 'Hidden networks', 'type': 'number'}]),
                dict(d, id=MID + '.stations', name='Wi-Fi stations seen', attrs=sta),
                dict(d, id=MID + '.busiest', name='Busiest Wi-Fi channel', attrs=[{'key': 'util', 'label': 'Utilisation', 'type': 'number', 'unit': '%'}]),
                dict(d, id=MID + '.quietest', name='Quietest Wi-Fi channel', attrs=[{'key': 'util', 'label': 'Utilisation', 'type': 'number', 'unit': '%'}]),
                dict(d, id=MID + '.own_util', name='Own Wi-Fi channel utilisation', unit='%', attrs=[{'key': 'channel', 'label': 'Channel', 'type': 'number'}]),
                dict(d, id=MID + '.alerts', name='Wi-Fi security alerts', attrs=[{'key': 'last_kind', 'label': 'Last alert', 'type': 'text'}])]

    def ws_states(self):
        st = lambda v, a: {'available': True, 'value': v, 'busy': False, 'attrs': a, 'last': None}
        sa = {'randomised': 1}
        if self.ws['share_macs']:
            sa.update(macs=','.join(m for m, _ in STATIONS), probes=','.join(p for _, ps in STATIONS for p in ps))
        return {MID + '.aps': st(11, {'hidden': 1}), MID + '.stations': st(len(STATIONS), sa), MID + '.busiest': st(6, {'util': 46.0}),
                MID + '.quietest': st(13, {'util': 4.5}), MID + '.own_util': st(46.0, {'channel': 6}),
                MID + '.alerts': st(0, {'last_kind': None})}

    def _mod_sync(self):
        mockesp_modules.ModuleGateway._mod_sync(self)
        with self.lock:
            self.entities = [e for e in self.entities if e.get('module') != MID]
            for k in list(self.states):
                if k.startswith(MID + '.'):
                    del self.states[k]
            st = self.ws_states()
            for e in self.ws_entities():
                self.entities.append(e)
                self.states[e['id']] = st[e['id']]

    def ws_push(self):
        self._mod_sync()
        for e in self.ws_entities():
            self.push(e['id'], 'state')

    def ws_alert(self, kind, level, mac='', text='', **more):
        data = dict({'kind': kind, 'level': level, 'channel': 6, 'count': 120}, **more)
        if mac:
            data['mac'] = mac
        if text:
            data['text'] = text
        if self.ws['alerts_zigmon']:
            self.push_gateway('wifi_alert', data)

    def describe_modules(self):
        mods = [m for m in mockesp_modules.ModuleGateway.describe_modules(self) if m['id'] != MID]
        mods.append({'id': MID, 'name': 'Wi-Fi sniffer', 'version': '1.0.0', 'enabled': self.ws_on, 'entities': self.ws_entities(),
                     'description': 'The Wi-Fi radio as a monitor while Ethernet carries the network: access points, stations, '
                                    'channel load, attack alerts (deauth floods, evil twins), a pcap of headers.'})
        return mods

    def config_sections(self):
        return mockesp_modules.ModuleGateway.config_sections(self) + [{'id': MID, 'title': 'Wi-Fi sniffer', 'fields': [
            {'key': 'enabled', 'label': 'Sniffer (Wi-Fi mode)', 'type': 'bool', 'value': self.ws_on},
            {'key': 'share_macs', 'label': 'Send station MACs to ZIGMon', 'type': 'bool', 'value': self.ws['share_macs']},
            {'key': 'alerts_zigmon', 'label': 'Security alerts to ZIGMon', 'type': 'bool', 'value': self.ws['alerts_zigmon']},
            {'key': 'dwell_ms', 'label': 'Time per channel', 'type': 'number', 'unit': 'ms', 'min': 100, 'max': 2000, 'value': self.ws['dwell_ms']}]}]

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
        if 'dwell_ms' in vals and not (isinstance(vals['dwell_ms'], int) and 100 <= vals['dwell_ms'] <= 2000):
            return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': {'dwell_ms': 'dwell_ms: 100 to 2000'}}, nonce)
        on = vals.pop('enabled', self.ws_on)
        for k in self.ws:
            if k in vals:
                self.ws[k] = vals[k]
        changed = on != self.ws_on or 'share_macs' in vals
        self.ws_on = on
        self._mod_sync()
        if changed:
            with self.cond:
                self.seq += 1
                self.events.append({'seq': self.seq, 'what': 'added' if on else 'removed', 'at': int(time.time())})
                self.cond.notify_all()
        return self.answer(h, 200, {'ok': True, 'applied': dict(vals, enabled=on), 'pending': None}, nonce)
