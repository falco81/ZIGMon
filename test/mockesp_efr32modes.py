#!/usr/bin/env python3
"""(esp32 PROTOCOL.md 14.8) The EFR32's radio modes faked for ZIGMon's side: an SLZB-06Mg26U gateway (a subclass of
mockesp_efr32.Efr32Gateway) whose hello says "radio_modes": true and that answers

    GET  /zigmon/v1/radio-mode          the mode, what runs, the modes and their images, the TCP bridge
    POST /zigmon/v1/radio-mode          {mode, source, confirm}: refused without REPLACE when it writes or leaves a coordinator
    POST /zigmon/v1/radio-mode/reset    the radio reset
    POST /zigmon/v1/radio-mode/check    the pinned images looked at

as the gateway firmware does (mod_efr32radio.cpp modeJson / modeSet). The efr32radio section of its remote
configuration carries the bridge's settings (bridge_allow, bridge_eth_only, bridge_port, thread_port), checked as the
firmware checks them. What the tests turn: rm_mode, rm_state ('running', 'needs_image', ...), rm_client (an IPv4 or
None), rm_junk (answers with hostile values), rm_allow. What they read: rm_posts (the POST bodies), rm_resets.
Documentation addresses only (192.0.2.x, 198.51.100.x)."""
import ipaddress
import json
import time

import mockesp_efr32

LABELS = {'zigmon': 'ZIGMon radio', 'zigbee_ncp': 'Zigbee coordinator (EmberZNet NCP)', 'zigbee_router': 'Zigbee router (EmberZNet)',
          'thread_rcp': 'Thread RCP (OpenThread)'}
WARN = {'zigbee_ncp': 'This stops the Zigbee network the coordinator runs.', 'zigbee_router': 'This takes the router out of its Zigbee network.',
        'thread_rcp': 'This stops the Thread network the border router runs through this RCP.'}


class Efr32ModesGateway(mockesp_efr32.Efr32Gateway):
    def __init__(self, port, **kw):
        self.rm_mode, self.rm_state, self.rm_client, self.rm_junk = 'zigmon', 'running', None, False
        self.rm_allow, self.rm_eth_only, self.rm_port, self.rm_tport = '', False, 6638, 6639
        self.rm_posts, self.rm_resets, self.rm_checks, self.rm_switch = [], 0, 0, None
        mockesp_efr32.Efr32Gateway.__init__(self, port, **kw)

    def answer(self, h, status, obj, nonce=None, sign=True):
        if isinstance(obj, dict) and 'mac_tail' in obj and 'fw' in obj and 'model' in obj:
            obj = dict(obj, radio_modes=True)
        return mockesp_efr32.Efr32Gateway.answer(self, h, status, obj, nonce, sign)

    def rm_view(self):
        bridged = self.rm_mode in ('zigbee_ncp', 'thread_rcp') and self.rm_state == 'running'
        modes = []
        for mid, label in LABELS.items():
            e = {'id': mid, 'label': label, 'product': label, 'third_party': mid != 'zigmon', 'bridge': mid in ('zigbee_ncp', 'thread_rcp'),
                 'image': 'builtin' if mid == 'zigmon' else 'pinned' if mid == 'zigbee_ncp' else 'upload',
                 'warning': WARN.get(self.rm_mode, '') if mid != self.rm_mode else ''}
            if e['bridge']:
                e['port'] = self.rm_tport if mid == 'thread_rcp' else self.rm_port
                e['baud'] = 460800 if mid == 'thread_rcp' else 115200
            if mid == 'zigbee_ncp':
                e['flow'] = 'software'
            modes.append(e)
        n = len([x for x in self.rm_allow.replace(',', ' ').split() if x])
        v = {'available': True, 'module_on': self.efr_on, 'mode': self.rm_mode, 'label': LABELS[self.rm_mode], 'state': 'bridge' if bridged else 'ready',
             'mode_state': self.rm_state, 'firmware': 'ezsp' if self.rm_mode == 'zigbee_ncp' else 'zigmon',
             'firmware_label': 'Zigbee NCP (EmberZNet, EZSP/ASH)' if self.rm_mode == 'zigbee_ncp' else 'ZIGMon radio',
             'detail': 'ASH v2, reset code 0x0B' if self.rm_mode == 'zigbee_ncp' else '', 'note': '', 'radio_resets': self.rm_resets,
             'zigmon_features': self.rm_mode == 'zigmon', 'switch': self.rm_switch,
             'last': {'ok': True, 'msg': '384 KB written; Zigbee NCP (EmberZNet, EZSP/ASH) answers', 'at': int(time.time()) - 60, 'restored': False},
             'github': {'enabled': True, 'state': 'idle', 'known': True, 'images': [
                 {'mode': 'zigbee_ncp', 'product': 'EmberZNet NCP', 'version': '8.0.2.0', 'file': 'ncp.gbl', 'url': 'https://example.invalid/ncp.gbl',
                  'size': 393216, 'sha256': 'cd' * 32, 'source': 'darkxst/silabs-firmware-builder', 'license': 'Silicon Labs MSLA'}]},
             'modes': modes,
             'bridge': {'listening': bridged, 'running': bridged, 'mode': self.rm_mode if bridged else None,
                        'port': (self.rm_tport if self.rm_mode == 'thread_rcp' else self.rm_port) if bridged else 0,
                        'allow': self.rm_allow, 'allow_count': n, 'eth_only': self.rm_eth_only,
                        'client': {'ip': self.rm_client, 'since': int(time.time()) - 3600} if self.rm_client and bridged else None,
                        'stats': {'to_client': 1048576, 'to_radio': 524288, 'overflow': 0, 'accepted': 2, 'handovers': 1, 'refused': 1,
                                  'disconnects': 1, 'xoffs': 3},
                        'last_refused': {'ip': '198.51.100.7', 'why': 'refused: not on the allow-list'}},
             'confirm_word': 'REPLACE'}
        if self.rm_junk:   # what a broken (or hostile) gateway might say: ZIGMon must keep none of it as it is
            v.update(mode='<script>', mode_state='<b>x</b>', detail='x' * 500)
            v['bridge'].update(allow='<img src=x onerror=alert(1)>', client={'ip': '<script>alert(1)</script>', 'since': 'now'},
                               stats={'to_client': -5, 'to_radio': 'lots'}, port=99999999)
            v['modes'] = [{'id': 'matter', 'label': 'x'}, {'id': 'zigbee_ncp', 'port': 'x', 'image': '<x>', 'warning': 'w' * 900}]
        return v

    def config_sections(self):
        secs = mockesp_efr32.Efr32Gateway.config_sections(self)
        for s in secs:
            if s['id'] == mockesp_efr32.MID:
                s['fields'] += [
                    {'key': 'bridge_allow', 'label': 'Bridge: allowed clients', 'type': 'text', 'max_len': 127, 'value': self.rm_allow},
                    {'key': 'bridge_eth_only', 'label': 'Bridge: only over Ethernet', 'type': 'bool', 'value': self.rm_eth_only},
                    {'key': 'bridge_port', 'label': 'Bridge port (Zigbee coordinator)', 'type': 'number', 'min': 1024, 'max': 65535, 'value': self.rm_port},
                    {'key': 'thread_port', 'label': 'Bridge port (Thread RCP)', 'type': 'number', 'min': 1024, 'max': 65535, 'value': self.rm_tport}]
        return secs

    def handle(self, h, method):
        from urllib.parse import urlsplit
        import io
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        try:
            body = json.loads(raw) if raw else {}
        except ValueError:
            body = {}
        body = body if isinstance(body, dict) else {}
        if what == 'config' and method == 'POST' and body.get('section') == mockesp_efr32.MID and \
                any(k in (body.get('values') or {}) for k in ('bridge_allow', 'bridge_eth_only', 'bridge_port', 'thread_port')):
            self.requests.append((method, h.path))
            nonce = self._check(h, method, raw)
            if nonce is None:
                return None
            vals = body.get('values') or {}
            al = vals.get('bridge_allow', self.rm_allow)
            try:
                nets = [ipaddress.ip_network(x, strict=False) for x in str(al).replace(',', ' ').split() if x]
                if any(nw.version != 4 or nw.prefixlen < 8 for nw in nets) or len(nets) > 8:
                    raise ValueError
            except ValueError:
                return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': {'bridge_allow': 'bridge_allow: IPv4 addresses and networks'}}, nonce)
            self.rm_allow = ', '.join(str(nw.network_address) if nw.prefixlen == 32 else str(nw) for nw in nets)
            self.rm_eth_only = bool(vals.get('bridge_eth_only', self.rm_eth_only))
            self.module_posts.append((mockesp_efr32.MID, json.loads(json.dumps(vals))))
            return self.answer(h, 200, {'ok': True, 'applied': vals, 'pending': None}, nonce)
        if not what.startswith('radio-mode'):
            return mockesp_efr32.Efr32Gateway.handle(self, h, method)
        self.requests.append((method, h.path))
        nonce = self._check(h, method, raw)
        if nonce is None:
            return None
        if what == 'radio-mode' and method == 'GET':
            return self.answer(h, 200, dict(self.rm_view(), ok=True), nonce)
        if what == 'radio-mode' and method == 'POST':
            self.rm_posts.append(dict(body))
            m, src = body.get('mode'), body.get('source')
            if not self.efr_on:
                return self.answer(h, 409, {'ok': False, 'error': 'switch the EFR32 radio module on first'}, nonce)
            if m not in LABELS:
                return self.answer(h, 400, {'ok': False, 'error': 'mode: zigmon, zigbee_ncp, zigbee_router or thread_rcp'}, nonce)
            leaves = m != self.rm_mode and self.rm_mode in WARN
            if (src != 'none' or leaves) and body.get('confirm') != 'REPLACE':
                return self.answer(h, 400, {'ok': False, 'error': 'confirm: type REPLACE', 'warning': WARN.get(self.rm_mode, '')}, nonce)
            if src == 'none':
                self.rm_mode, self.rm_state = m, 'running'
            else:
                self.rm_switch = {'to': m, 'from': self.rm_mode, 'phase': 'writing', 'progress': 5}
            return self.answer(h, 202, dict(self.rm_view(), ok=True), nonce)
        if what == 'radio-mode/reset' and method == 'POST':
            self.rm_resets += 1
            return self.answer(h, 202, dict(self.rm_view(), ok=True), nonce)
        if what == 'radio-mode/check' and method == 'POST':
            self.rm_checks += 1
            return self.answer(h, 202, dict(self.rm_view(), ok=True), nonce)
        return self.answer(h, 404, {'ok': False, 'error': 'not found'}, nonce)

    def finish_switch(self):
        """The switch going on ends: the mode it went to runs."""
        if self.rm_switch:
            self.rm_mode, self.rm_state, self.rm_switch = self.rm_switch['to'], 'running', None
