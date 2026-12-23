"""(EFR32) The efr32radio module in the web mock (esp32/tests/webmock.py): the SLZB-06Mg26U's EFR32 as a
second radio. States: "efr32" (on, ZIGMon radio running, the spectrum on), "efr32-zigbee" (on, SMLIGHT's
Zigbee firmware found: install offered), "efr32-flashing" (installing ZIGMon radio, 43 %), "efr32-dupoffer" (as "efr32",
and ZIGMon offers the very image built into the firmware - the same SHA-256 - besides a newer one); in the other
SLZB states the module is off. The spectrum comes from test/mockefr32.py's sweeps. Made-up values only."""
import os
import random
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'test'))
import mockefr32  # noqa: E402
import webmock_efr32modes  # noqa: E402  (radio modes) the coordinator, router and RCP states

MODES = ('efr32', 'efr32-zigbee', 'efr32-flashing', 'efr32-dupoffer', 'efr32-subs') + webmock_efr32modes.STATES
MOD = {'id': 'efr32radio', 'name': 'EFR32 radio', 'version': '1.0.0', 'icon': 'radio',
       'description': 'The board\'s EFR32 as a second 2.4 GHz radio (instead of Zigbee): BLE receive and send, Mi-Light/XN297 '
                      'for Light remotes, a spectrum view'}
CONFIRM = 'REPLACE'


class Efr:
    def __init__(self, mode):
        self.mode = mode
        self.on = mode in MODES
        self.rm = webmock_efr32modes.RadioMode(mode)
        self.state = {'efr32': 'ready', 'efr32-subs': 'ready', 'efr32-dupoffer': 'ready', 'efr32-zigbee': 'foreign', 'efr32-flashing': 'flashing'}.get(mode, self.rm.efr_state() or 'off')
        self.firmware = 'zigmon' if self.state == 'ready' else self.rm.firmware() if mode in webmock_efr32modes.STATES else 'ezsp' if self.on else 'unknown'
        if mode == 'efr32-switching':
            self.firmware = 'zigmon'
        self.settings = {'ble_rx': True, 'esp_scan': False, 'rssi_min': -100, 'dedup_ms': 0, 'filters': '', 'ble_tx': True, 'gfsk': True,
                         'spectrum': mode in ('efr32', 'efr32-subs'), 'sweep_ms': 1000, 'sweep_step': '1', 'tx_power': 10, 'beacon': 'bthome',
                         'beacon_ms': 1000, 'ibeacon_uuid': '', 'ibeacon_major': 0, 'ibeacon_minor': 0}
        self.rnd = random.Random(5)
        self.rows = []
        self.level = [None] * 84
        self.peak = [-110] * 84
        self.sweeps = 0
        self.t0 = time.time()
        self.flash = {'running': self.state == 'flashing', 'total': 81924, 'sent': 35227 if self.state == 'flashing' else 0,
                      'kind': 'zigmon', 'ok': False, 'result': '', 'at': 0}
        self.upload = None
        for _ in range(40):
            self.sweep()

    def sweep(self):
        bins = mockefr32.spectrum_sweep(rnd=self.rnd)
        for i, (a, p) in enumerate(bins):
            self.level[i] = a if self.level[i] is None else self.level[i] + (a - self.level[i]) / 4
            self.peak[i] = max(self.peak[i] - 1, p)
        self.rows.insert(0, ''.join('%02x' % (a + 128) for a, _ in bins))
        del self.rows[48:]
        self.sweeps += 1

    def zigbee(self):
        out = []
        for ch in range(11, 27):
            c = 5 + 5 * (ch - 11)
            out.append(int(round(max(self.level[b] for b in (c - 1, c, c + 1) if 0 <= b < 84))))
        return out

    def best_zigbee(self):
        z = self.zigbee()
        lo = min(z)
        for p in (15, 20, 25, 11):
            if z[p - 11] <= lo + 3:
                return p
        return 11 + z.index(lo)

    def wifi(self, ch):
        import math
        c = 12 + 5 * (ch - 1)
        vals = [10 ** (self.level[b] / 10) for b in range(c - 10, c + 11) if 0 <= b < 84]
        return int(round(10 * math.log10(sum(vals) / len(vals))))

    def status(self):
        st = self._status()
        if self.mode in webmock_efr32modes.STATES:   # (radio modes)
            st.update(firmware=self.firmware, firmware_label=self.rm.label(), note=self.rm.note() or st['note'], mode=self.rm.mode)
            if self.firmware != 'zigmon':
                st['have_info'] = False
                st.pop('info', None)
        return st

    def _status(self):
        ready = self.state == 'ready'
        st = {'state': self.state, 'firmware': self.firmware,
              'firmware_label': {'zigmon': 'ZIGMon radio', 'ezsp': 'Zigbee NCP (EmberZNet, EZSP/ASH)'}.get(self.firmware, 'not checked yet'),
              'note': {'ready': 'ZIGMon radio 1.0.0 answers', 'foreign': 'Zigbee NCP (EmberZNet, EZSP/ASH) is installed on the EFR32 - kept in reset, as this mode doesn\'t use it. Install ZIGMon radio to use the chip.',
                       'flashing': 'installing over XMODEM (Gecko bootloader 2.04.02)', 'off': 'off'}.get(self.state, ''),
              'bootloader': '2.04.02' if self.state != 'off' else '', 'on': self.on,
              'counters': {'adverts': 48213 if ready else 0, 'gfsk': 0, 'sweeps': self.sweeps if ready else 0, 'lost': 3 if ready else 0,
                           'requests': 912 if ready else 4, 'timeouts': 1 if ready else 3, 'resets': 1},
              'drove': [True, True, True, True],
              'install': dict(self.flash),
              'builtin': {'version': '1.0.0', 'size': 81924, 'sha256': '87b505bf5e63f392dd414ffc1447390a45438d3a3eaef62097b7dca9f0998efd'},
              'upload': {'size': 0, 'got': 0},
              'scanner': {'esp_scan': self.settings['esp_scan'] or not self.settings['ble_rx'], 'external': 48213 if ready else 0,
                          'adverts': 51060, 'listeners': 2},
              'confirm_word': CONFIRM}
        st['have_info'] = ready
        st['rf_path'] = 0
        st['link_test'] = {'running': False, 'sent': 50, 'answered': 50, 'retried': 0, 'min_us': 1180, 'avg_us': 1420, 'max_us': 2310,
                           'at': int(self.t0)} if ready else {'running': False, 'sent': 0, 'answered': 0, 'retried': 0, 'at': 0}
        st['self_test'] = {'running': False, 'at': int(self.t0), 'verdict': '', 'rx_status': 0, 'radio_state': 'rx', 'rssi_valid': 4012,
                           'rssi_invalid': 2, 'rssi_min': -97, 'rssi_max': -38, 'rssi_avg': -86, 'tx_status': 0, 'tx_done': 'sent', 'tx_ms': 1,
                           'rail_events': 14, 'rx_packets': 37, 'rf_path': 0} if ready else {'running': False, 'at': 0}
        st['counters'].update(boot_requests=6 if ready else 0, boot_timeouts=2 if ready else 0)
        if ready:
            st['info'] = {'version': '1.0.1', 'uptime': int(time.time() - self.t0) + 86400 + 4000, 'temperature': 31.8, 'tx_power': 10.0,
                          'rx_adv': 48213, 'rx_gfsk': 0, 'tx': 3120, 'dropped': 0, 'bad_frames': 0, 'radio_error': 0, 'flow': False,
                          'part': '0x1A0004', 'flash_kb': 3200, 'caps': ['ble_rx', 'ble_tx', 'gfsk', 'energy', '250k', '2m', 'temp'],
                          'pins': {'rx': 'PA05', 'tx': 'PA06', 'rts': 'PB00', 'cts': 'PB01'},
                          'radio': {'rail_init': 0, 'cal_status': 0, 'pa_status': 0, 'power_status': 0, 'ant_status': 0, 'rf_path': 0,
                                    'rx_status': 0, 'state': 'rx', 'hfxo_ready': True, 'hfxo_sysclk': True, 'dcdc': True, 'cpu_mhz': 39,
                                    'boot_basepri': 0, 'boot_primask': 0, 'tx_actual': 10.0},
                          'rx': {'starts': 91234, 'packets': 50311, 'crc_failed': 1840, 'queue_lost': 0, 'filtered': 1720, 'duplicates': 0,
                                 'not_adverts': 378, 'forwarded': 48213, 'rssi_samples': 120400, 'rail_events': 143022}}
        return st

    def fw(self):
        ready = self.state == 'ready'
        return {'available': True, 'module_on': self.on, 'target': 'efr32mg26', 'board': 'slzb-06mg26u',
                'running': {'firmware': self.firmware, 'label': 'ZIGMon radio' if ready else 'Zigbee NCP (EmberZNet, EZSP/ASH)',
                            'version': '1.0.1' if ready else None},
                'builtin': {'version': '1.0.1', 'size': 84368, 'sha256': 'fd0155d212cf539f6661743ec59a2215a2775e7748c1cd598e58d9e4f5e3be27'},
                'kept': {'version': '1.0.1', 'size': 84368, 'data_partition': True} if ready else None,
                'chunk': 16384, 'max_size': 1048576, 'verify_s': 6, 'state': 'flashing' if self.flash['running'] else 'idle',
                'efr32_state': self.state, 'progress': 100 * self.flash['sent'] // max(1, self.flash['total']) if self.flash['running'] else 0,
                'update': None, 'last': {'ok': True, 'msg': 'ZIGMon radio 1.0.1 installed and answering', 'at': int(self.t0), 'restored': False,
                                         'by': 'github', 'version': '1.0.1', 'from': '1.0.0'} if ready else None,
                'offer': [{'version': '1.0.2', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 84400, 'notes': 'Faster BLE hopping',
                           'sha256': 'ab' * 32}, {'version': '1.0.0', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 81924,
                                                  'sha256': '87b505bf5e63f392dd414ffc1447390a45438d3a3eaef62097b7dca9f0998efd'}],
                'request': webmock_efr32modes.req_view(getattr(self, 'request', None)),
                **({'offer': [{'version': '1.0.2', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 84400, 'notes': 'Faster BLE hopping',
                               'sha256': 'ab' * 32},
                              {'version': '1.0.1', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 84368,
                               'sha256': 'FD0155D212CF539F6661743EC59A2215A2775E7748C1CD598E58D9E4F5E3BE27'}]} if self.mode == 'efr32-dupoffer' else {}),
                'offer_images': self.rm.zig_images(), 'mode_request': webmock_efr32modes.req_view(self.rm.mode_request),   # (1.3.2)
                'github': {**webmock_efr32modes.gh_source(), 'available': True,
                           'state': 'idle', 'busy': False, 'target': 'efr32mg26', 'board': 'slzb-06mg26u',
                           'latest': {'release': '1.3.0', 'for_this_board': True, 'version': '1.0.1', 'size': 84368,
                                      'sha256': 'fd0155d212cf539f6661743ec59a2215a2775e7748c1cd598e58d9e4f5e3be27',
                                      'file': 'zigmon-radio-1.0.1.gbl', 'checked_at': int(getattr(self, 'gh_at', time.time() - 300)),
                                      'checked_ago': int(time.time() - getattr(self, 'gh_at', time.time() - 300))}},
                'checks': list(webmock_efr32modes.CHECKS)}

    def spectrum(self):
        if self.state == 'ready' and self.settings['spectrum']:
            self.sweep()
        return {'start_mhz': 2400, 'step_mhz': 1, 'sweeps': self.sweeps, 'at': int(time.time()),
                'level': [int(round(v)) for v in self.level], 'peak': self.peak, 'now': [int(round(v)) for v in self.level],
                'zigbee': self.zigbee(), 'wifi': [self.wifi(c) for c in range(1, 14)], 'best_zigbee': self.best_zigbee(),
                'best_wifi': min((1, 6, 11), key=self.wifi), 'floor': -110, 'waterfall': self.rows, 'on': self.settings['spectrum']}

    def schema(self):
        b = lambda k, l, h: {'key': k, 'label': l, 'type': 'bool', 'help': h}
        n = lambda k, l, h, a, z, u: dict({'key': k, 'label': l, 'type': 'number', 'min': a, 'max': z}, **({'help': h} if h else {}), **({'unit': u} if u else {}))
        return {'settings': [
            b('ble_rx', 'BLE receiver', 'The EFR32 hears BLE advertisements for BLE sensors, BLE presence, Find nearby and the Light remotes (more sensitive than the ESP32\'s radio).'),
            b('esp_scan', 'Keep the ESP32\'s own BLE scan', 'Off: the ESP32\'s radio is left to Wi-Fi and the Yeelock locks (Find nearby still uses it for the names). Always on while the BLE receiver is off.'),
            n('rssi_min', 'Weakest advert passed', 'dBm; weaker ones are dropped on the EFR32.', -110, -20, 'dBm'),
            n('dedup_ms', 'Drop repeats within', 'The same address and data again within this time is dropped on the EFR32 (0: off; BLE presence counts every packet).', 0, 5000, 'ms'),
            {'key': 'filters', 'label': 'Only these addresses', 'type': 'text', 'max_len': 95, 'help': 'Address prefixes, comma-separated (A4:C1:38, E2:15): only adverts of these pass. Empty: all.'},
            b('ble_tx', 'BLE transmitter', 'The Light remotes\' BLE lamp commands go out on the EFR32 (the ESP32\'s radio stays free).'),
            b('gfsk', '2.4 GHz remotes', 'The EFR32\'s raw GFSK radio as the Light remotes\' 2.4 GHz radio (Mi-Light, XN297-style, the sniffer): no nRF24L01+ needed. Pick it in the Light remotes settings.'),
            b('spectrum', 'Spectrum', 'Sweep 2400-2483 MHz: the spectrum page, and each Zigbee channel\'s noise as a sensor.'),
            n('sweep_ms', 'A sweep every', '', 250, 10000, 'ms'),
            {'key': 'sweep_step', 'label': 'Sweep step', 'type': 'select', 'help': '1 MHz: finer, 2 MHz: twice as fast.',
             'options': [{'value': '1', 'label': '1 MHz'}, {'value': '2', 'label': '2 MHz'}]},
            n('tx_power', 'TX power', 'The EFR32\'s transmit power (it may give less at the band\'s top).', -30, 20, 'dBm'),
            {'key': 'beacon', 'label': 'Beacon', 'type': 'select', 'help': 'A BLE beacon sent by the EFR32: iBeacon, or BTHome with its temperature (Home Assistant and others pick that up).',
             'options': [{'value': 'off', 'label': 'Off'}, {'value': 'ibeacon', 'label': 'iBeacon'}, {'value': 'bthome', 'label': 'BTHome (temperature)'}]},
            n('beacon_ms', 'Beacon interval', '', 100, 10240, 'ms'),
            {'key': 'ibeacon_uuid', 'label': 'iBeacon UUID', 'type': 'text', 'max_len': 36, 'help': '32 hex digits (dashes allowed).'},
            n('ibeacon_major', 'iBeacon major', '', 0, 65535, ''), n('ibeacon_minor', 'iBeacon minor', '', 0, 65535, '')] + self.rm.schema()}

    def entities(self):
        if not self.on:
            return []
        e = [{'id': 'efr32radio.status', 'module': 'efr32radio', 'type': 'sensor', 'name': 'EFR32 radio', 'actions': [], 'category': 'diagnostic',
              'attrs': [{'key': 'firmware', 'label': 'Firmware', 'type': 'string'}, {'key': 'version', 'label': 'Version', 'type': 'string'},
                        {'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'},
                        {'key': 'tx_power', 'label': 'TX power', 'type': 'number', 'unit': 'dBm'},
                        {'key': 'adverts', 'label': 'BLE adverts', 'type': 'number'},
                        {'key': 'best_zigbee', 'label': 'Quietest Zigbee channel', 'type': 'number'},
                        {'key': 'best_wifi', 'label': 'Quietest Wi-Fi channel', 'type': 'number'}], 'confirm': []},
             {'id': 'efr32radio.temperature', 'module': 'efr32radio', 'type': 'sensor', 'name': 'EFR32 temperature', 'actions': [], 'unit': '°C',
              'category': 'diagnostic', 'attrs': [], 'confirm': []}]
        if self.settings['spectrum']:
            e += [{'id': 'efr32radio.noise_%d' % ch, 'module': 'efr32radio', 'type': 'sensor', 'name': 'Zigbee channel %d noise' % ch,
                   'actions': [], 'unit': 'dBm', 'category': 'diagnostic', 'attrs': [], 'confirm': []} for ch in range(11, 27)]
        return e

    def states(self):
        if not self.on:
            return {}
        ready = self.state == 'ready'
        a = {'firmware': self.firmware}
        if ready:
            a.update(version='1.0.0', temperature=31.8, tx_power=10.0, adverts=48213)
            if self.settings['spectrum']:
                a.update(best_zigbee=self.best_zigbee(), best_wifi=min((1, 6, 11), key=self.wifi))
        out = {'efr32radio.status': {'available': True, 'value': self.state, 'busy': self.state == 'flashing', 'attrs': a, 'last': None},
               'efr32radio.temperature': {'available': ready, 'value': 31.8 if ready else None, 'busy': False, 'attrs': {}, 'last': None}}
        if self.settings['spectrum']:
            for ch, v in zip(range(11, 27), self.zigbee()):
                out['efr32radio.noise_%d' % ch] = {'available': ready, 'value': v if ready else None, 'busy': False, 'attrs': {}, 'last': None}
        return out

    def module_entry(self):
        if not self.on:
            ov = {'text': 'Switched off', 'level': 'off'}
        elif self.state == 'ready':
            ov = {'text': 'ZIGMon radio 1.0.0 · BLE receiver' + (' · spectrum' if self.settings['spectrum'] else ''), 'level': 'ok'}
        elif self.state == 'flashing':
            ov = {'text': 'Installing: %d %%' % (100 * self.flash['sent'] // self.flash['total']), 'level': 'ok'}
        elif self.state == 'bridge':
            ov = {'text': '%s · TCP %d · %s' % ('Zigbee coordinator (EmberZNet NCP)' if self.rm.mode == 'zigbee_ncp' else 'Thread RCP (OpenThread)',
                                                self.rm.port if self.rm.mode == 'zigbee_ncp' else self.rm.tport,
                                                'client 192.0.2.10' if self.mode == 'efr32-ncp' else 'no client' if self.rm.allow else 'nobody allowed yet'),
                  'level': 'ok' if self.rm.allow else 'warn'}
        elif self.state == 'router':
            ov = {'text': 'Zigbee router (EmberZNet) · ' + ('joined, 2 children' if self.rm.router else 'assumed running'), 'level': 'ok'}
        else:
            ov = {'text': 'Zigbee NCP (EmberZNet, EZSP/ASH): install ZIGMon radio', 'level': 'warn'}
        return dict(MOD, enabled=self.on, overview=ov)

    def api(self, p, body, enabled_field):
        if p == '/m/efr32radio':
            if self.flash['running']:
                self.flash['sent'] = min(self.flash['total'], self.flash['sent'] + 3000)
                if self.flash['sent'] >= self.flash['total']:
                    self.flash.update(running=False, ok=True, result='80 KB written', at=int(time.time()))
                    self.state, self.firmware = 'ready', 'zigmon'
            s = dict(self.settings, enabled=self.on, **self.rm.settings())
            return 200, {'ok': True, 'module': dict(MOD, enabled=self.on),
                         'schema': dict(self.schema(), settings=[enabled_field] + self.schema()['settings']),
                         'settings': s, 'items': [], 'entities': self.entities(), 'states': self.states(), 'discover': {}}
        if p == '/m/efr32radio/enabled' and body is not None:
            self.on = bool(body.get('enabled'))
            self.state = ('ready' if self.firmware == 'zigmon' else 'foreign') if self.on else 'off'
            return 200, {'ok': True, 'enabled': self.on, 'reboot': False}
        if p == '/m/efr32radio/settings' and body is not None:
            if 'enabled' in body:
                self.on = bool(body.pop('enabled'))
            for k, v in body.items():
                if k in self.settings:
                    self.settings[k] = v
            self.rm.set(body)
            return 200, {'ok': True, 'enabled': self.on, 'reboot': False}
        if p == '/m/efr32radio/x/status':
            if self.flash['running']:
                self.flash['sent'] = min(self.flash['total'], self.flash['sent'] + 1500)
            return 200, dict(self.status(), ok=True)
        if p == '/m/efr32radio/x/mode':          # (radio modes)
            return 200, self.rm.view(self.on)
        if p.startswith('/m/efr32radio/x/') and p[16:] in ('mode_set', 'mode_check', 'bridge_reset') and body is not None:
            return self.rm.post(p[16:], body, self.on)
        if p == '/m/efr32radio/x/around':        # (1.10.0) ZIGMon's map around the coordinator: none told here
            return 200, {'ok': True, 'from': 'zigmon', 'names': 0, 'gen': 0, 'children': {'used': 0, 'list': []}, 'neighbors': {'used': 0, 'list': []}, 'known': False}
        if p == '/m/efr32radio/x/router':        # (radio modes) the Zigbee router's console
            return 200, self.rm.router_view()
        if p.startswith('/m/efr32radio/x/router_') and body is not None:
            return self.rm.router_post(p[16:], body)
        if p == '/m/efr32radio/x/fw':            # (1.3.0) the Radio firmware card
            return 200, dict(self.fw(), ok=True)
        if p == '/m/efr32radio/x/fw_github_check':   # (1.3.1) one check: ZIGMon radio's build and every pinned image, from the radio's source
            if not webmock_efr32modes.gh_source()['enabled']:
                return 409, {'ok': False, 'error': 'updates from GitHub are off: switch them on first (Firmware, Updates from GitHub)'}
            webmock_efr32modes.CHECKS.append(webmock_efr32modes.gh_source()['url'])
            self.gh_at = time.time()
            return 202, dict(self.fw(), ok=True)
        if p in ('/m/efr32radio/x/fw_mode_request', '/m/efr32radio/x/fw_mode_request_cancel', '/m/efr32radio/x/fw_mode_request_again'):   # (1.3.2)
            st = self.rm.mode_request_post(body or {}, p.endswith('_cancel'), p.endswith('_again'))
            if st != 200:
                return st, {'ok': False, 'error': {400: 'confirm: type REPLACE', 404: 'ZIGMon does not offer that radio mode\'s image for this board',
                                                   409: 'nothing is asked of ZIGMon now'}[st]}
            return 200, dict(self.fw(), ok=True)
        if p in ('/m/efr32radio/x/fw_request', '/m/efr32radio/x/fw_request_cancel'):
            self.request = {'version': body.get('version'), 'at': int(time.time()), 'by': 'web', '_mono': time.time()} if p.endswith('fw_request') else None
            if p.endswith('_cancel'):
                self.rm.mode_request = None
            return 200, dict(self.fw(), ok=True)
        if p == '/m/efr32radio/x/fw_request_again':   # (1.3.3)
            if not getattr(self, 'request', None):
                return 409, {'ok': False, 'error': 'nothing is asked of ZIGMon now'}
            self.request.update(at=max(int(time.time()), self.request['at'] + 1), _mono=time.time(), _answer=None)
            return 200, dict(self.fw(), ok=True)
        if p in ('/m/efr32radio/x/link_test', '/m/efr32radio/x/self_test'):
            self.tested = True
            return 202, dict(self.status(), ok=True)
        if p == '/m/efr32radio/x/spectrum':
            return 200, dict(self.spectrum(), ok=True)
        if p in ('/m/efr32radio/x/check', '/m/efr32radio/x/bootloader'):
            return 202, dict(self.status(), ok=True)
        if p == '/m/efr32radio/x/upload_begin':
            self.upload = {'size': int(body.get('size', 0)), 'got': 0}
            return 200, {'ok': True, 'chunk': 4096}
        if p == '/m/efr32radio/x/upload_chunk':
            if not self.upload or body.get('offset') != self.upload['got']:
                return 400, {'ok': False, 'error': 'offset: the next byte expected'}
            import base64
            self.upload['got'] += len(base64.b64decode(body.get('data', '')))
            return 200, {'ok': True, 'got': self.upload['got']}
        if p == '/m/efr32radio/x/upload_cancel':
            self.upload = None
            return 200, {'ok': True}
        if p == '/m/efr32radio/x/install':
            if self.firmware != 'zigmon' and body.get('confirm') != CONFIRM:
                return 400, {'ok': False, 'error': 'confirm: type REPLACE (this replaces the EFR32\'s firmware)'}
            self.state = 'flashing'
            self.flash.update(running=True, sent=0, total=self.upload['size'] if body.get('source') == 'upload' and self.upload else 81924,
                              kind='zigbee' if body.get('source') == 'upload' else 'zigmon')
            return 202, dict(self.status(), ok=True)
        return 404, {'ok': False, 'error': 'not found'}
