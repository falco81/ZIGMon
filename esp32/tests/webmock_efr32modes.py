"""(radio modes, esp32/PROTOCOL.md 14.8) The EFR32's radio modes in the web mock (esp32/tests/webmock_efr32.py): the
"mode" call's answer, mode_set / mode_check / bridge_reset, the bridge's settings. States:

    efr32-ncp           the Zigbee coordinator (an EmberZNet NCP) runs, bridged to TCP 6638, Zigbee2MQTT connected
    efr32-ncp-nobody    the same, but the allow-list is empty: nobody is let in yet
    efr32-rcp           the Thread RCP (OpenThread) runs, bridged to TCP 6639, no client
    efr32-router        the Zigbee router image, assumed running
    efr32-switching     a switch to the Zigbee coordinator going on (its pinned image fetched, 46 % written)

Made-up values only (documentation addresses: 192.0.2.x)."""
import time

STATES = ('efr32-ncp', 'efr32-ncp-nobody', 'efr32-rcp', 'efr32-router', 'efr32-switching')
MODES = [('zigmon', 'ZIGMon radio', 'ZIGMon radio', False, False, 0, 0, None),
         ('zigbee_ncp', 'Zigbee coordinator (EmberZNet NCP)', 'EmberZNet NCP', True, True, 6638, 115200, 'software'),
         ('zigbee_router', 'Zigbee router (EmberZNet)', 'EmberZNet router', True, False, 0, 115200, None),
         ('thread_rcp', 'Thread RCP (OpenThread)', 'OpenThread RCP', True, True, 6639, 460800, None)]
WARN = {'zigbee_ncp': 'This stops the Zigbee network the coordinator runs: Zigbee2MQTT / ZHA lose their adapter, and the network\'s '
                      'devices stay without a coordinator until it is back (its network keys are in the NCP\'s flash, which a switch '
                      'overwrites - back it up in Zigbee2MQTT first).',
        'zigbee_router': 'This takes the router out of its Zigbee network: devices routed through it look for another way.',
        'thread_rcp': 'This stops the Thread network the border router runs through this RCP.'}
PIN = {'mode': 'zigbee_ncp', 'product': 'EmberZNet NCP', 'version': '8.0.2.0', 'file': 'slzb06Mg26_zigbee_ncp_8.0.2.0_sw_flow_115200.gbl',
       'url': 'https://example.invalid/slzb06Mg26_zigbee_ncp_8.0.2.0_sw_flow_115200.gbl', 'size': 393216, 'sha256': 'cd' * 32,
       'source': 'darkxst/silabs-firmware-builder', 'license': 'Silicon Labs MSLA (binary redistribution); builder Apache-2.0'}


class RadioMode:
    def __init__(self, state):
        self.state = state
        self.mode = {'efr32-ncp': 'zigbee_ncp', 'efr32-ncp-nobody': 'zigbee_ncp', 'efr32-rcp': 'thread_rcp',
                     'efr32-router': 'zigbee_router', 'efr32-switching': 'zigmon'}.get(state, 'zigmon')
        self.allow = '' if state == 'efr32-ncp-nobody' else '192.0.2.10, 192.0.2.64/27' if state in STATES else ''
        self.eth_only = state == 'efr32-ncp'
        self.port, self.tport = 6638, 6639
        self.t0 = time.time()
        self.switch = {'to': 'zigbee_ncp', 'from': 'zigmon', 'phase': 'writing', 'progress': 46} if state == 'efr32-switching' else None
        self.resets = 0

    # what core_efr32's status says in this state
    def efr_state(self):
        return {'efr32-ncp': 'bridge', 'efr32-ncp-nobody': 'bridge', 'efr32-rcp': 'bridge', 'efr32-router': 'router',
                'efr32-switching': 'flashing'}.get(self.state)

    def firmware(self):
        return {'efr32-ncp': 'ezsp', 'efr32-ncp-nobody': 'ezsp', 'efr32-rcp': 'spinel', 'efr32-router': 'other'}.get(self.state, 'zigmon')

    def label(self):
        return {'ezsp': 'Zigbee NCP (EmberZNet, EZSP/ASH)', 'spinel': 'a radio co-processor (Spinel/HDLC: OpenThread or multiprotocol RCP)',
                'other': 'an unknown firmware', 'zigmon': 'ZIGMon radio'}[self.firmware()]

    def note(self):
        return {'efr32-ncp': 'Zigbee coordinator (EmberZNet NCP) answers, ASH v2, reset code 0x0B: bridged to TCP',
                'efr32-ncp-nobody': 'Zigbee coordinator (EmberZNet NCP) answers, ASH v2, reset code 0x0B: bridged to TCP',
                'efr32-rcp': 'Thread RCP (OpenThread) answers, SL-OPENTHREAD/2.4.4.0_GitHub-mock; EFR32: bridged to TCP',
                'efr32-router': 'unknown: the Zigbee router assumed running (it says nothing over the UART)',
                'efr32-switching': 'installing over XMODEM (Gecko bootloader 2.05.03)'}.get(self.state, '')

    def settings(self):
        return {'bridge_allow': self.allow, 'bridge_eth_only': self.eth_only, 'bridge_port': self.port, 'thread_port': self.tport}

    def schema(self):
        return [{'key': 'bridge_allow', 'label': 'Bridge: allowed clients', 'type': 'text', 'max_len': 127,
                 'help': 'Who may connect to the bridge: IPv4 addresses or networks (192.168.1.20, 10.0.0.0/24), comma-separated - your '
                         'Zigbee2MQTT / ZHA / border router host. Empty: nobody (the default).'},
                {'key': 'bridge_eth_only', 'label': 'Bridge: only over Ethernet', 'type': 'bool', 'help': 'Refuse bridge connections that come in over Wi-Fi.'},
                {'key': 'bridge_port', 'label': 'Bridge port (Zigbee coordinator)', 'type': 'number', 'min': 1024, 'max': 65535,
                 'help': 'TCP; 6638 is what SLZB OS and Zigbee2MQTT use.'},
                {'key': 'thread_port', 'label': 'Bridge port (Thread RCP)', 'type': 'number', 'min': 1024, 'max': 65535, 'help': 'TCP; 6639 by default.'}]

    def set(self, body):
        if 'bridge_allow' in body:
            self.allow = body['bridge_allow']
        if 'bridge_eth_only' in body:
            self.eth_only = bool(body['bridge_eth_only'])
        if 'bridge_port' in body:
            self.port = int(body['bridge_port'])
        if 'thread_port' in body:
            self.tport = int(body['thread_port'])

    def view(self, on):
        if self.switch:
            self.switch['progress'] = min(99, self.switch['progress'] + 1)
        cur = self.mode
        bridged = self.state in ('efr32-ncp', 'efr32-ncp-nobody', 'efr32-rcp')
        up = int(time.time() - self.t0)
        client = {'ip': '192.0.2.10', 'since': int(self.t0) - 7200} if self.state == 'efr32-ncp' else None
        n_allow = len([x for x in self.allow.replace(',', ' ').split() if x])
        ms = 'running' if self.state in ('efr32-ncp', 'efr32-ncp-nobody', 'efr32-rcp') else 'assumed' if self.state == 'efr32-router' \
            else 'starting' if self.switch else 'running'
        modes = []
        for mid, label, prod, tp, br, port, baud, flow in MODES:
            e = {'id': mid, 'label': label, 'product': prod, 'third_party': tp, 'bridge': br,
                 'image': 'builtin' if mid == 'zigmon' else 'pinned' if mid == 'zigbee_ncp' else 'upload',
                 'warning': WARN.get(cur, '') if mid != cur else ''}
            if br:
                e['port'] = self.tport if mid == 'thread_rcp' else self.port
            if baud and mid != 'zigmon':
                e['baud'] = baud
            if flow:
                e['flow'] = flow
            modes.append(e)
        return {'ok': True, 'available': True, 'module_on': on, 'mode': cur, 'label': dict((m[0], m[1]) for m in MODES)[cur],
                'state': self.efr_state() or 'ready', 'mode_state': ms, 'firmware': self.firmware(), 'firmware_label': self.label(),
                'detail': {'efr32-ncp': 'ASH v2, reset code 0x0B', 'efr32-ncp-nobody': 'ASH v2, reset code 0x0B',
                           'efr32-rcp': 'SL-OPENTHREAD/2.4.4.0_GitHub-mock; EFR32'}.get(self.state, ''),
                'note': self.note(), 'radio_resets': self.resets, 'zigmon_features': cur == 'zigmon', 'switch': self.switch,
                'last': {'ok': True, 'msg': '384 KB written; Zigbee NCP (EmberZNet, EZSP/ASH) answers', 'at': int(self.t0) - 86400, 'restored': False},
                'github': {'enabled': True, 'available': True, 'state': 'downloading' if self.switch else 'idle', 'known': True,
                           'checked_at': int(self.t0) - 600, 'images': [PIN],
                           **({'mode': 'zigbee_ncp', 'progress': {'received': 393216, 'size': 393216}} if self.switch else {})},
                'modes': modes,
                'bridge': {'listening': bridged, 'mode': cur if bridged else None, 'port': (self.tport if cur == 'thread_rcp' else self.port) if bridged else 0,
                           'port_zigbee': self.port, 'port_thread': self.tport, 'allow': self.allow, 'allow_count': n_allow,
                           'eth_only': self.eth_only, 'client': client, 'running': bridged,
                           'stats': {'to_client': 1843 * up + 2_481_220 if client else 0, 'to_radio': 911 * up + 1_210_400 if client else 0,
                                     'overflow': 0, 'no_client': 46, 'flushed': 128, 'accepted': 3 if client else 0, 'handovers': 1 if client else 0,
                                     'refused': 2 if bridged else 0, 'disconnects': 2 if client else 0, 'xoffs': 14 if client else 0, 'xoff_timeouts': 0},
                           'ring': {'used': 0, 'size': 65536, 'peak': 2104 if client else 0},
                           'last_refused': {'ip': '198.51.100.7', 'why': 'refused: not on the allow-list'} if bridged else None},
                'upload': {'size': 0, 'got': 0}, 'confirm_word': 'REPLACE'}

    def post(self, call, body, on):
        if call == 'mode_set':
            if not on:
                return 409, {'ok': False, 'error': 'switch the EFR32 radio module on first'}
            m = body.get('mode')
            if m not in [x[0] for x in MODES]:
                return 400, {'ok': False, 'error': 'mode: zigmon, zigbee_ncp, zigbee_router or thread_rcp'}
            writes = body.get('source') != 'none'
            if (writes or WARN.get(self.mode)) and body.get('confirm') != 'REPLACE' and m != self.mode:
                return 400, {'ok': False, 'error': 'confirm: type REPLACE', 'warning': WARN.get(self.mode, '')}
            self.switch = {'to': m, 'from': self.mode, 'phase': 'writing', 'progress': 3} if writes else None
            if not writes:
                self.mode = m
            return 202, self.view(on)
        if call == 'mode_check':
            return 202, self.view(on)
        if call == 'bridge_reset':
            self.resets += 1
            return 202, self.view(on)
        return None
