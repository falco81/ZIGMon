#!/usr/bin/env python3
"""The blehid module (esp32/PROTOCOL.md section 19, the gateway as a Bluetooth LE remote) faked for ZIGMon's side - a
subclass of mockesp_modules.ModuleGateway.

    blehid.pair        switch: the pairing window (on / off)
    blehid.<host>      remote: one per paired host - actions key, media, text, connect, disconnect; its key names
                       in "keys"; value connected / advertising / idle; attrs connected, address, last_key, last_seen

What the tests turn: hid_on, hosts (id, name, address), connected (the host holding the link), sent (every command
taken: (entity, action, args)), refuse (a (status, error) every command answers with instead), hid_push() (a state
event for each entity). A key to a host that is not connected answers 409, as the firmware does. Every name and
address here is made up.
"""
import io
import json
import secrets
import threading
import time
from urllib.parse import urlsplit

import mockesp_modules

MID = 'blehid'
KEYS = ['up', 'down', 'left', 'right', 'ok', 'back', 'home', 'menu', 'esc', 'context', 'search', 'info', 'guide', 'pageup',
        'pagedown', 'volup', 'voldown', 'mute', 'playpause', 'play', 'pause', 'stop', 'next', 'prev', 'ff', 'rewind',
        'record', 'chup', 'chdown', 'power', 'sleep'] + [str(i) for i in range(1, 10)] + ['0', 'backspace', 'delete', 'tab',
                                                                                              'space'] + ['f%d' % i for i in range(1, 13)]
MEDIA = ['volup', 'voldown', 'mute', 'playpause', 'play', 'pause', 'stop', 'next', 'prev', 'ff', 'rewind', 'record', 'chup',
         'chdown', 'power', 'sleep']


class HidGateway(mockesp_modules.ModuleGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.3.0')
        self.hid_on = True
        self.hosts = [{'id': '6a1f20', 'name': 'Living room TV', 'address': 'F4:7B:09:6A:1F:20'},
                      {'id': 'c3d901', 'name': 'Office PC', 'address': 'D8:3B:BF:C3:D9:01'}]
        self.connected = '6a1f20'
        self.pairing = False
        self.sent = []
        self.refuse = None
        mockesp_modules.ModuleGateway.__init__(self, port, **kw)

    def hid_entities(self):
        if not self.hid_on:
            return []
        out = [{'id': MID + '.pair', 'module': MID, 'type': 'switch', 'name': 'Bluetooth remote: pairing', 'actions': ['on', 'off'],
                'confirm': [], 'attrs': [{'key': 'left', 'label': 'Pairing time left', 'type': 'number', 'unit': 's'},
                                         {'key': 'hosts', 'label': 'Hosts paired', 'type': 'number'},
                                         {'key': 'advertising', 'label': 'Advertising', 'type': 'string'}]}]
        for h in self.hosts:
            out.append({'id': MID + '.' + h['id'], 'module': MID, 'type': 'remote', 'name': h['name'],
                        'actions': ['key', 'media', 'text', 'connect', 'disconnect'], 'confirm': [],
                        'attrs': [{'key': 'connected', 'label': 'Connected', 'type': 'bool'},
                                  {'key': 'address', 'label': 'Address', 'type': 'string'},
                                  {'key': 'last_key', 'label': 'Last key', 'type': 'string'},
                                  {'key': 'last_seen', 'label': 'Last connected', 'type': 'number', 'unit': 's'}],
                        'keys': list(KEYS)})
        return out

    def hid_states(self):
        out = {MID + '.pair': {'available': True, 'value': 'on' if self.pairing else 'off', 'busy': False,
                               'attrs': {'left': 100 if self.pairing else 0, 'hosts': len(self.hosts),
                                         'advertising': 'pairing' if self.pairing else 'connected' if self.connected else 'reconnecting'},
                               'last': None}}
        for h in self.hosts:
            c = h['id'] == self.connected
            last = next((args.get('key') for eid, _a, args in reversed(self.sent) if eid == MID + '.' + h['id']), None)
            out[MID + '.' + h['id']] = {'available': True, 'busy': False,
                                         'value': 'connected' if c else 'advertising' if not self.connected else 'idle',
                                         'attrs': {'connected': c, 'address': h['address'], 'last_key': last,
                                                   'last_seen': int(time.time())}, 'last': None}
        return out

    def _mod_sync(self):
        mockesp_modules.ModuleGateway._mod_sync(self)
        with self.lock:
            self.entities = [e for e in self.entities if e.get('module') != MID]
            for k in list(self.states):
                if k.startswith(MID + '.'):
                    del self.states[k]
            st = self.hid_states()
            for e in self.hid_entities():
                self.entities.append(e)
                self.states[e['id']] = st[e['id']]

    def hid_push(self):
        self._mod_sync()
        for e in self.hid_entities():
            self.push(e['id'], 'state')

    # -- the commands to blehid.*: the firmware's answers --
    def handle(self, h, method):
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        if what != 'command' or method != 'POST':
            return mockesp_modules.ModuleGateway.handle(self, h, method)
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        try:
            body = json.loads(raw) if raw else {}
        except ValueError:
            body = {}
        if not isinstance(body, dict) or not str(body.get('entity') or '').startswith(MID + '.'):
            return mockesp_modules.ModuleGateway.handle(self, h, method)
        self.requests.append((method, h.path))
        nonce = self._check(h, method, raw)
        if nonce is None:
            return None
        eid, action = body.get('entity'), body.get('action')
        args = body.get('args') if isinstance(body.get('args'), dict) else {}
        ent = next((e for e in self.hid_entities() if e['id'] == eid), None)
        if ent is None:
            return self.answer(h, 404, {'ok': False, 'error': 'unknown entity'}, nonce)
        if action not in ent['actions']:
            return self.answer(h, 400, {'ok': False, 'error': 'action: key, media, text, connect or disconnect'}, nonce)
        if self.refuse:
            return self.answer(h, self.refuse[0], {'ok': False, 'error': self.refuse[1]}, nonce)
        host = eid[len(MID) + 1:]
        if eid == MID + '.pair':
            self.pairing = action == 'on'
        elif action == 'connect':
            self.connected = host
        elif action == 'disconnect':
            if self.connected == host:
                self.connected = None
        else:
            if action in ('key', 'media'):
                k = args.get('key')
                if k not in KEYS or (action == 'media' and k not in MEDIA):
                    return self.answer(h, 400, {'ok': False, 'error': 'key: an unknown key name (blehid keys)'}, nonce)
                if args.get('mode', 'press') not in ('press', 'hold', 'down', 'up'):
                    return self.answer(h, 400, {'ok': False, 'error': 'mode: press, hold, down or up'}, nonce)
            elif action == 'text':
                t = args.get('text')
                if not isinstance(t, str) or not 1 <= len(t) <= 200 or any(not 0x20 <= ord(c) < 0x7f for c in t):
                    return self.answer(h, 400, {'ok': False, 'error': 'text: ASCII letters, digits, space and punctuation only'}, nonce)
            if self.connected != host:
                if self.connected:
                    return self.answer(h, 409, {'ok': False, 'error': 'another host is connected (one link at a time): connect this one first'}, nonce)
                return self.answer(h, 409, {'ok': False, 'error': 'not connected: the gateway advertises for it - is it on and in range?'}, nonce)
        self.sent.append((eid, action, json.loads(json.dumps(args))))
        self._mod_sync()
        threading.Timer(0.05, lambda: self.push(eid, 'result')).start()
        return self.answer(h, 202, {'ok': True, 'job': 'j' + secrets.token_hex(4)}, nonce)
