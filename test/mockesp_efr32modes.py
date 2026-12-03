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

(shipped images) Its GitHub pins are the images the release ships (efr32/third_party_images.json, no URL: fetched beside
firmware.json). Its hello says "radio_mode_images": true (rm_images): POST /radio-firmware/begin with "mode" (and
confirm REPLACE) takes a mode's image from ZIGMon, as core_radiofw.cpp does - refused unless REPLACE, a third-party mode,
the stack's version; finish checks the SHA-256, the GBL (tools/esp32_fw_dist.py's walk: the gateway's rules) and that its
application type is the mode's, then switches: the image "runs" as test/mockefr32.py's personality of that shipped image
(personality_for_image: its UART speed and flow control) and is verified as the gateway verifies it - the NCP must answer
the ASH reset at 115200 (RSTACK), the RCP the Spinel version request at 460800; a router is "assumed" running unless its
console answers (rm_router_cli). What the tests read: rm_received (mode, sha256, size) of each image taken.
(variants) Its pins are those of firmware.json's radio_third_party (tools/esp32_fw_dist.py: the standard images and
ZIGMon's variants, the 64-children router), and its hello says "radio_mode_variants": true (rm_variants; False: an earlier
1.3.0 test build): begin and POST /radio-mode take "variant"; what the tests read: rm_begins (every begin's body), and
rm_image (the image the last switch installed, with its variant, as GET /radio-mode's "image").
Documentation addresses only (192.0.2.x, 198.51.100.x)."""
import hashlib
import ipaddress
import json
import sys
import threading
import time
from pathlib import Path

import mockesp_efr32
import mockefr32

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import esp32_fw_dist as _dist                                # noqa: E402  the gateway's GBL rules, written independently of ZIGMon

PINS = _dist.third_party_pins()        # (variants) the standard images and ZIGMon's variants, as firmware.json lists them
VARIANT_RE = __import__('re').compile(r'^[a-z0-9][a-z0-9_-]{0,22}$')

LABELS = {'zigmon': 'ZIGMon radio', 'zigbee_ncp': 'Zigbee coordinator (EmberZNet NCP)', 'zigbee_router': 'Zigbee router (EmberZNet)',
          'thread_rcp': 'Thread RCP (OpenThread)'}
WARN = {'zigbee_ncp': 'This stops the Zigbee network the coordinator runs.', 'zigbee_router': 'This takes the router out of its Zigbee network.',
        'thread_rcp': 'This stops the Thread network the border router runs through this RCP.'}


class Efr32ModesGateway(mockesp_efr32.Efr32Gateway):
    def __init__(self, port, **kw):
        self.rm_mode, self.rm_state, self.rm_client, self.rm_junk = 'zigmon', 'running', None, False
        self.rm_allow, self.rm_eth_only, self.rm_port, self.rm_tport = '', False, 6638, 6639
        self.rm_posts, self.rm_resets, self.rm_checks, self.rm_switch = [], 0, 0, None
        self.rm_images, self.rm_received, self.rm_router_cli, self.rm_detail, self.rm_last = True, [], False, None, None
        self.rm_install_s = 0.3
        self.rm_variants, self.rm_begins, self.rm_image = True, [], None   # (variants)
        # (1.3.8, PROTOCOL.md 14.9) GET /radio-router: off unless a test says the firmware has it; rm_router is its answer
        self.rm_router_api, self.rm_router, self.rm_router_reads = False, None, 0
        mockesp_efr32.Efr32Gateway.__init__(self, port, **kw)

    def answer(self, h, status, obj, nonce=None, sign=True):
        if isinstance(obj, dict) and 'mac_tail' in obj and 'fw' in obj and 'model' in obj:
            obj = dict(obj, radio_modes=True, **({'radio_mode_images': True} if self.rm_images else {}),
                       **({'radio_mode_variants': True} if self.rm_variants else {}),
                       **({'radio_router': True} if self.rm_router_api else {}))
        return mockesp_efr32.Efr32Gateway.answer(self, h, status, obj, nonce, sign)

    # -- (shipped images) a mode's image sent by ZIGMon --
    def rfw_handle(self, h, method, what, url, raw, body, nonce):
        import re
        if what == 'radio-firmware/begin' and method == 'POST' and 'mode' in body and self.rm_images:
            m = body.get('mode')
            self.rm_begins.append(dict(body))
            v = body.get('variant') or ''
            if self.rm_variants and (not isinstance(v, str) or (v and not VARIANT_RE.match(v))):
                return self.answer(h, 400, {'ok': False, 'error': 'variant: 1-23 of a-z 0-9 _ -'}, nonce)
            if not self.rm_variants:
                v = ''                                       # an earlier build: the key not read
            if not self.efr_on:
                return self.answer(h, 409, {'ok': False, 'error': 'the EFR32 radio module is off: switch it on first'}, nonce)
            if m not in WARN:
                return self.answer(h, 400, {'ok': False, 'error': 'mode: zigbee_ncp, zigbee_router or thread_rcp'}, nonce)
            if body.get('confirm') != 'REPLACE':
                return self.answer(h, 400, {'ok': False, 'error': 'confirm: type REPLACE (this replaces the EFR32\'s firmware)'}, nonce)
            size, digest, version = body.get('size'), str(body.get('sha256') or ''), str(body.get('version') or '')
            if not isinstance(size, int) or not 64 <= size <= 1048576 or len(digest) != 64 or not re.match(r'^[0-9.]{1,11}$', version) \
                    or body.get('target', 'efr32mg26') != 'efr32mg26':
                return self.answer(h, 400, {'ok': False, 'error': 'the size, SHA-256, version or target is wrong'}, nonce)
            with self.lock:
                if self.rfw_job is not None or self.rm_switch:
                    return self.answer(h, 409, {'ok': False, 'error': 'an upload is already in progress'}, nonce)
                self.rfw_job = {'size': size, 'sha256': digest, 'version': version, 'buf': bytearray(), 'mode': m, 'variant': v,
                                'variant_label': str(body.get('variant_label') or '')[:31] if v else ''}
                self.rfw_state = 'receiving'
            return self.answer(h, 200, {'ok': True, 'chunk': 16384}, nonce)
        if what == 'radio-firmware/finish' and method == 'POST' and (self.rfw_job or {}).get('mode'):
            with self.lock:
                job, self.rfw_job, self.rfw_state = self.rfw_job, None, 'idle'
            data, m = bytes(job['buf']), job['mode']
            why = None
            if len(data) != job['size']:
                why = 'the image is short'
            elif hashlib.sha256(data).hexdigest() != job['sha256']:
                why = 'the SHA-256 does not match'
            else:
                try:
                    app = _dist.gbl_walk(data)
                    if not app or not app[0] & _dist.THIRD_PARTY_MODES[m]:
                        why = 'this is no image of %s' % m
                except ValueError as e:
                    why = str(e)
            if why:
                self.rm_last = {'ok': False, 'msg': why, 'at': int(time.time()), 'restored': False}
                return self.answer(h, 400, {'ok': False, 'error': why}, nonce)
            self.rm_received.append((m, job['sha256'], len(data)))
            self.rm_switch = {'to': m, 'from': self.rm_mode, 'phase': 'writing', 'progress': 5}
            sent = next((x for x in PINS if x['sha256'] == job['sha256']), None)
            self.rm_image = {'product': sent['product'] if sent else LABELS[m],
                             'version': job['version'], 'variant': job['variant'],
                             **({'variant_label': job['variant_label'] or job['variant']} if job['variant'] else {})}
            threading.Thread(target=self._rm_install, args=(m, data), daemon=True).start()
            return self.answer(h, 200, {'ok': True, 'installing': True}, nonce)
        return mockesp_efr32.Efr32Gateway.rfw_handle(self, h, method, what, url, raw, body, nonce)

    def _rm_install(self, m, data):
        """Written; then the EFR32 runs it - verified as the gateway verifies a switch (core_efr32 doBoot / efr::decide)."""
        time.sleep(self.rm_install_s)
        sha = hashlib.sha256(data).hexdigest()
        pin = next((x for x in PINS if x['sha256'] == sha), None)
        state, detail, ok, msg = 'no_answer', '', False, ''
        try:
            per = mockefr32.personality_for_image(pin) if pin else None
        except ValueError:
            per = None
        if per is not None and per.name != m:
            per = None
        if m == 'zigbee_ncp' and per is not None and per.BAUD == 115200 and per.SW_FLOW:
            back = per.feed(bytes.fromhex('1ac038bc7e'))           # the ASH reset, at 115200
            code = mockefr32.ash_frame([0xC1, 0x02, 0x0B])
            if back == code:
                state, detail, ok = 'running', 'ASH v2, reset code 0x0B', True
        elif m == 'thread_rcp' and per is not None and per.BAUD == 460800 and not per.SW_FLOW:
            for f in mockefr32.hdlc_frames(per.feed(mockefr32.hdlc_frame([0x81, 0x02, 0x02]))):   # Spinel GET(NCP_VERSION)
                if f[1:3] == bytes([0x06, 0x02]):
                    state, detail, ok = 'running', f[3:].split(b'\0')[0].decode()[:63], True
        elif m == 'zigbee_router' and per is not None:
            cli = self.rm_router_cli and bool(per.feed(b'info\r\n'))   # the console answers a command (an empty line: nothing)
            state, ok = ('running' if cli else 'assumed'), True
        label = LABELS[m]
        if ok:
            msg = '%d KB written; %s %s' % ((len(data) + 1023) // 1024, label, 'answers' if state == 'running' else 'assumed running')
            self.rm_mode, self.rm_state, self.rm_detail = m, state, detail
        else:
            msg = '%d KB written; %s did not answer: ZIGMon radio put back' % ((len(data) + 1023) // 1024, label)
            self.rm_mode, self.rm_state, self.rm_detail = 'zigmon', 'running', ''
        self.rm_last = {'ok': ok, 'msg': msg, 'at': int(time.time()), 'restored': not ok}
        self.rm_switch = None

    def rm_view(self):
        bridged = self.rm_mode in ('zigbee_ncp', 'thread_rcp') and self.rm_state == 'running'
        modes = []
        for mid, label in LABELS.items():
            e = {'id': mid, 'label': label, 'product': label, 'third_party': mid != 'zigmon', 'bridge': mid in ('zigbee_ncp', 'thread_rcp'),
                 'image': 'builtin' if mid == 'zigmon' else 'pinned',
                 'warning': WARN.get(self.rm_mode, '') if mid != self.rm_mode else ''}
            if e['bridge']:
                e['port'] = self.rm_tport if mid == 'thread_rcp' else self.rm_port
                e['baud'] = 460800 if mid == 'thread_rcp' else 115200
            if mid == 'zigbee_ncp':
                e['flow'] = 'software'
            modes.append(e)
        n = len([x for x in self.rm_allow.replace(',', ' ').split() if x])
        v = {'available': True, 'module_on': self.efr_on, 'mode': self.rm_mode, 'label': LABELS[self.rm_mode], 'state': 'bridge' if bridged else 'ready',
             'mode_state': self.rm_state, 'firmware': {'zigbee_ncp': 'ezsp', 'thread_rcp': 'spinel', 'zigbee_router': 'unknown'}.get(self.rm_mode, 'zigmon'),
             'firmware_label': {'zigbee_ncp': 'Zigbee NCP (EmberZNet, EZSP/ASH)', 'thread_rcp': 'OpenThread RCP (Spinel)',
                                'zigbee_router': 'unknown'}.get(self.rm_mode, 'ZIGMon radio'),
             'detail': self.rm_detail if self.rm_detail is not None else 'ASH v2, reset code 0x0B' if self.rm_mode == 'zigbee_ncp' else '',
             'note': '', 'radio_resets': self.rm_resets,
             'zigmon_features': self.rm_mode == 'zigmon', 'switch': self.rm_switch,
             'last': self.rm_last or {'ok': True, 'msg': '264 KB written; Zigbee NCP (EmberZNet, EZSP/ASH) answers', 'at': int(time.time()) - 60,
                                      'restored': False},
             # the shipped images, as the signed firmware.json pins them (no url: beside firmware.json, from its source)
             'github': {'enabled': True, 'state': 'idle', 'known': True, 'url': 'https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/',
                        'images': [dict({k: x[k] for k in ('mode', 'kind', 'product', 'version', 'file', 'size', 'sha256', 'source', 'license')},
                                        variant=x.get('variant', ''), **({'variant_label': x['variant_label']} if x.get('variant') else {}))
                                   for x in PINS if self.rm_variants or not x.get('variant')]},
             'image': self.rm_image,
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
        if what == 'radio-router' and self.rm_router_api:
            self.requests.append((method, h.path))
            nonce = self._check(h, method, raw)
            if nonce is None:
                return None
            if method != 'GET':
                return self.answer(h, 404, {'ok': False, 'error': 'not found'}, nonce)
            self.rm_router_reads += 1
            here = self.rm_mode == 'zigbee_router'
            out = dict(self.rm_router or {}, running=here) if here else {'running': False, 'console': False, 'busy': False}
            return self.answer(h, 200, dict(out, ok=True), nonce)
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
            v = body.get('variant') or ''
            if self.rm_variants and v and not any(x['mode'] == m and x.get('variant') == v for x in PINS):
                return self.answer(h, 409, {'ok': False, 'error': 'the signed firmware.json pins no image for %s (variant %s)' % (m, v)}, nonce)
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
                if src == 'github':
                    pin = next((x for x in PINS if x['mode'] == m and x.get('variant', '') == (v if self.rm_variants else '')), None)
                    if pin:
                        self.rm_image = {'product': pin['product'], 'version': pin['version'], 'file': pin['file'],
                                         'variant': pin.get('variant', ''), **({'variant_label': pin['variant_label']} if pin.get('variant') else {})}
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
