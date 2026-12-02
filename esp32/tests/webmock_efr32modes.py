"""(radio modes, esp32/PROTOCOL.md 14.8) The EFR32's radio modes in the web mock (esp32/tests/webmock_efr32.py): the
"mode" call's answer, mode_set / mode_check / bridge_reset, the bridge's settings. States:

    efr32-ncp           the Zigbee coordinator (an EmberZNet NCP) runs, bridged to TCP 6638, Zigbee2MQTT connected
    efr32-ncp-nobody    the same, but the allow-list is empty: nobody is let in yet
    efr32-rcp           the Thread RCP (OpenThread) runs, bridged to TCP 6639, no client
    efr32-router        the Zigbee router image, its console answering (test/mockefr32.py's MockRouter): joined, two children
    efr32-router-assumed  the same image, its console silent: assumed running (the SLZB report: "nothing answers")
    efr32-router-64     (variants) the router as efr32-router, but ZIGMon's "64 children" build of it installed from its pin
    efr32-switching     a switch to the Zigbee coordinator going on (its pinned image fetched, 46 % written)
    (1.3.2) the router's 64-children build running, ZIGMon offering its radio modes' images (offer_images):
    efr32-router-64-file    the record lost the variant (as 1.3.1 kept an upload): only the file's name says 64 children
    efr32-router-64-sha     the record has no variant and the standard build's file name, but the 64-children pin's SHA-256
    efr32-router-unrecorded nothing recorded (installed by other means): which build runs is not known
    (1.3.3) the 64-children router asked of ZIGMon on this page (fw_mode_request), and ZIGMon's answer (core_reqanswer):
    efr32-req-waiting       asked just now, no answer yet
    efr32-req-noanswer      asked 3 minutes ago, no answer (an older ZIGMon, or offline)
    efr32-req-admin         refused: ZIGMon does not allow install requests from gateways (kept there for Send now)
    efr32-req-refused       refused: ZIGMon's repository holds another build of it now
    efr32-req-sending       accepted: ZIGMon is sending it

Made-up values only (documentation addresses: 192.0.2.x)."""
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'test'))
import mockefr32  # noqa: E402  (radio modes) the router's console

STATES = ('efr32-ncp', 'efr32-ncp-nobody', 'efr32-rcp', 'efr32-router', 'efr32-router-assumed', 'efr32-switching', 'efr32-router-64',
          'efr32-router-64-file', 'efr32-router-64-sha', 'efr32-router-unrecorded')
# (1.3.3) a request asked of ZIGMon and its answer
REQ_STATES = ('efr32-req-waiting', 'efr32-req-noanswer', 'efr32-req-admin', 'efr32-req-refused', 'efr32-req-sending')
STATES += REQ_STATES
ZIG_STATES = ('efr32-router-64-file', 'efr32-router-64-sha', 'efr32-router-unrecorded') + REQ_STATES
NO_ANSWER_S = 120          # core_reqanswer's NO_ANSWER_S
REQ_ANSWERS = {
    'efr32-req-admin': {'state': 'refused', 'code': 'not_allowed', 'pending': True,
                        'reason': 'ZIGMon ignores install requests from gateways - allow them in ZIGMon (Settings > Devices > Firmware) or '
                                  'press Send now there'},
    'efr32-req-refused': {'state': 'refused', 'code': 'another_image', 'pending': False,
                          'reason': 'ZIGMon\'s repository holds another image of Zigbee router (EmberZNet) (64 children) now - ask again '
                                    'from the list as it is now'},
    'efr32-req-sending': {'state': 'sending', 'code': '', 'reason': '', 'pending': False}}


def req_view(req):
    """(1.3.3) a request as core_reqanswer's toJson says it: its answer (or none), its view, how long it waited."""
    if not req:
        return None
    out = {k: v for k, v in req.items() if not k.startswith('_')}
    waited = int(time.time() - req.get('_mono', time.time()))
    ans = req.get('_answer')
    out['answer'] = dict(ans) if ans else None
    out['waited_s'] = waited
    out['view'] = (('awaiting_admin' if ans.get('pending') else 'refused') if ans['state'] == 'refused' else ans['state']) if ans \
        else 'no_answer' if waited >= NO_ANSWER_S else 'waiting'
    return out
ROUTERS = ('efr32-router', 'efr32-router-assumed')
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
PIN_ROUTER = {'mode': 'zigbee_router', 'product': 'EmberZNet router', 'version': '8.0.3.0', 'file': 'slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl',
              'size': 311296, 'sha256': 'ef' * 32, 'source': 'darkxst/silabs-firmware-builder',
              'license': 'Silicon Labs MSLA (binary redistribution); builder Apache-2.0'}
# (variants) ZIGMon's 64-children build of the router: a pin of its own beside the standard one
PIN_ROUTER64 = {'mode': 'zigbee_router', 'variant': '64children', 'variant_label': '64 children', 'product': 'EmberZNet router',
                'version': '8.0.3.0', 'file': 'slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl', 'size': 311692,
                'sha256': 'ea' * 32, 'source': 'darkxst/silabs-firmware-builder',
                'license': 'Silicon Labs MSLA (binary redistribution on Silicon Labs devices)'}
PINS = [PIN, PIN_ROUTER, PIN_ROUTER64]
GH = None          # (1.3.1) webmock's updates-from-GitHub state: enabled, url (the gateway's source), radio_url (the radio's own)
GH_DEFAULT = 'https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/'


def gh_source():
    """(1.3.1) what core_ghupdate's radioModeStatus says of the source: the radio's own, else the gateway's."""
    g = GH or {}
    gw = g.get('url') or GH_DEFAULT
    return {'enabled': g.get('enabled', True), 'url': g.get('radio_url') or gw, 'radio_url': g.get('radio_url') or '',
            'gateway_url': gw, 'default_url': GH_DEFAULT}
CHECKS = []        # (1.3.1) the sources a check read firmware.json from (the radio's: its own, else the gateway's)
IMAGES = {'zigbee_ncp': {'product': 'EmberZNet NCP', 'version': '8.0.2.0', 'file': PIN['file']},
          'zigbee_router': {'product': 'EmberZNet router', 'version': '8.0.3.0', 'file': PIN_ROUTER['file']},
          'thread_rcp': {'product': 'OpenThread RCP', 'version': '2.5.3.0',
                         'file': 'slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-1fceb225b_gsdk_2024.6.3_460800.gbl'}}


# (1.3.2) the radio modes' images in ZIGMon's repository, as its offer's "images" (GET fw "offer_images")
ZIG_IMAGES = [dict(mode=x['mode'], variant=x.get('variant', ''), **({'variant_label': x['variant_label']} if x.get('variant') else {}),
                   product=x['product'], version=x['version'], target='efr32mg26', board='slzb-06mg26u', size=x['size'], sha256=x['sha256'])
              for x in PINS] + [{'mode': 'thread_rcp', 'variant': '', 'product': 'OpenThread RCP', 'version': '2.5.3.0', 'target': 'efr32mg26',
                                 'board': 'slzb-06mg26u', 'size': 120692, 'sha256': 'b9' * 32}]


class RadioMode:
    def __init__(self, state):
        # (variants) efr32-router-64: the router, its image the 64-children pin
        self.image = dict(IMAGES['zigbee_router'], file=PIN_ROUTER64['file'], variant='64children', variant_label='64 children') \
            if state == 'efr32-router-64' else None
        # (1.3.2) the user's radio: the 64-children build, its record without the variant
        if state == 'efr32-router-64-file':
            self.image = {'product': 'EmberZNet router', 'file': PIN_ROUTER64['file'], 'variant': ''}
        if state == 'efr32-router-64-sha':
            self.image = {'product': 'EmberZNet router', 'version': '8.0.3.0', 'file': PIN_ROUTER['file'], 'variant': '', 'sha256': PIN_ROUTER64['sha256']}
        self.unrecorded = state == 'efr32-router-unrecorded'
        self.zig = state in ZIG_STATES
        self.mode_request = None
        if state in REQ_STATES:   # (1.3.3) the user's report: the 64-children router asked of ZIGMon on this page
            self.image = {'product': 'EmberZNet router', 'version': '8.0.3.0', 'file': PIN_ROUTER['file'], 'variant': ''}
            ago = 180 if state == 'efr32-req-noanswer' else 4
            self.mode_request = {'mode': 'zigbee_router', 'variant': '64children', 'variant_label': '64 children', 'version': '8.0.3.0',
                                 'sha256': PIN_ROUTER64['sha256'], 'at': int(time.time()) - ago, 'by': 'web', '_mono': time.time() - ago,
                                 '_answer': REQ_ANSWERS.get(state)}
        state = 'efr32-router' if state in ('efr32-router-64',) + ZIG_STATES else state
        self.posts = []                      # what mode_set was asked (the variant among it)
        self.state = state
        self.mode = {'efr32-ncp': 'zigbee_ncp', 'efr32-ncp-nobody': 'zigbee_ncp', 'efr32-rcp': 'thread_rcp',
                     'efr32-router': 'zigbee_router', 'efr32-router-assumed': 'zigbee_router', 'efr32-switching': 'zigmon'}.get(state, 'zigmon')
        self.router = mockefr32.MockRouter() if state == 'efr32-router' else None
        self.rt_action = None
        self.rt_console = None
        self.rt_at = time.time()
        self.allow = '' if state == 'efr32-ncp-nobody' else '192.0.2.10, 192.0.2.64/27' if state in STATES else ''
        self.eth_only = state == 'efr32-ncp'
        self.port, self.tport = 6638, 6639
        self.t0 = time.time()
        self.switch = {'to': 'zigbee_ncp', 'from': 'zigmon', 'phase': 'writing', 'progress': 46} if state == 'efr32-switching' else None
        self.resets = 0

    # what core_efr32's status says in this state
    def efr_state(self):
        return {'efr32-ncp': 'bridge', 'efr32-ncp-nobody': 'bridge', 'efr32-rcp': 'bridge', 'efr32-router': 'router',
                'efr32-router-assumed': 'router', 'efr32-switching': 'flashing'}.get(self.state)

    def firmware(self):
        return {'efr32-ncp': 'ezsp', 'efr32-ncp-nobody': 'ezsp', 'efr32-rcp': 'spinel', 'efr32-router': 'other',
                'efr32-router-assumed': 'none'}.get(self.state, 'zigmon')

    def label(self):
        return {'ezsp': 'Zigbee NCP (EmberZNet, EZSP/ASH)', 'spinel': 'a radio co-processor (Spinel/HDLC: OpenThread or multiprotocol RCP)',
                'other': 'an unknown firmware', 'none': 'nothing answers', 'zigmon': 'ZIGMon radio'}[self.firmware()]

    def note(self):
        return {'efr32-ncp': 'Zigbee coordinator (EmberZNet NCP) answers, ASH v2, reset code 0x0B: bridged to TCP',
                'efr32-ncp-nobody': 'Zigbee coordinator (EmberZNet NCP) answers, ASH v2, reset code 0x0B: bridged to TCP',
                'efr32-rcp': 'Thread RCP (OpenThread) answers, SL-OPENTHREAD/2.4.4.0_GitHub-mock; EFR32: bridged to TCP',
                'efr32-router': 'the Zigbee router answers on its console: EmberZNet 8.0.3.0 GA build 413',
                'efr32-router-assumed': 'the Zigbee router assumed running: its console did not answer',
                'efr32-switching': 'installing over XMODEM (Gecko bootloader 2.05.03)'}.get(self.state, '')

    def look(self, cur, client):
        """(1.3.6) the bridge's look: bytes per minute for the hour, frames each way, its log (made-up addresses)"""
        import math
        now = int(time.time())
        busy = client is not None
        tc = [int(max(0, 1400 + 900 * math.sin(i / 4.0) + (6000 if i in (12, 13, 41) else 0))) if busy and i >= 4 else 0 for i in range(60)]
        tr = [int(v * 0.45) for v in tc]
        ash = cur != 'thread_rcp'
        if ash:
            frames = {'kind': 'ash',
                      'from_radio': {'frames': 18422, 'cancelled': 0, 'data': 9130, 'ack': 9180, 'nak': 3, 'rst': 0, 'rstack': 3, 'error': 0, 'other': 109},
                      'to_radio': {'frames': 18390, 'cancelled': 1, 'data': 9174, 'ack': 9128, 'nak': 0, 'rst': 3, 'rstack': 0, 'error': 0, 'other': 85}}
        else:
            frames = {'kind': 'hdlc', 'from_radio': {'frames': 0, 'cancelled': 0}, 'to_radio': {'frames': 0, 'cancelled': 0}}
        log = [{'at': now - 7300, 'what': 'refused', 'ip': '198.51.100.7', 'why': 'refused: not on the allow-list'},
               {'at': now - 7260, 'what': 'connect', 'ip': '192.0.2.10'},
               {'at': now - 7230, 'what': 'reset'}]
        if busy:
            log += [{'at': now - 7210, 'what': 'leave', 'ip': '192.0.2.10', 'to_client': 18211, 'to_radio': 9025},
                    {'at': now - 7200, 'what': 'connect', 'ip': '192.0.2.10'},
                    {'at': now - 3200, 'what': 'handover', 'ip': '192.0.2.10'},
                    {'at': now - 900, 'what': 'refused', 'ip': '198.51.100.7', 'why': 'refused: not on the allow-list'}]
        return {'frames': frames, 'per_min': {'to_client': tc, 'to_radio': tr}, 'log': log, 'now': now}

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
        client = {'ip': '192.0.2.10', 'port': 51234, 'since': int(self.t0) - 7200} if self.state == 'efr32-ncp' else None
        n_allow = len([x for x in self.allow.replace(',', ' ').split() if x])
        ms = 'running' if self.state in ('efr32-ncp', 'efr32-ncp-nobody', 'efr32-rcp', 'efr32-router') else 'assumed' if self.state == 'efr32-router-assumed' \
            else 'starting' if self.switch else 'running'
        modes = []
        for mid, label, prod, tp, br, port, baud, flow in MODES:
            e = {'id': mid, 'label': label, 'product': prod, 'third_party': tp, 'bridge': br,
                 'image': 'builtin' if mid == 'zigmon' else 'pinned' if mid in ('zigbee_ncp', 'zigbee_router') else 'upload',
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
                           'efr32-rcp': 'SL-OPENTHREAD/2.4.4.0_GitHub-mock; EFR32', 'efr32-router': 'EmberZNet 8.0.3.0 GA build 413'}.get(self.state, ''),
                'note': self.note(), 'radio_resets': self.resets, 'zigmon_features': cur == 'zigmon', 'switch': self.switch,
                'last': {'ok': True, 'msg': {'zigbee_router': '304 KB written; Zigbee router (EmberZNet) ' + ('answers' if self.router else 'assumed running (its console did not answer)'),
                                             'thread_rcp': '352 KB written; Thread RCP (OpenThread) answers'}.get(cur, '384 KB written; Zigbee coordinator (EmberZNet NCP) answers'),
                         'at': int(self.t0) - 86400, 'restored': False},
                'chip': 'EFR32MG26', 'bootloader': '2.04.02',
                'image': None if self.unrecorded and cur == 'zigbee_router'
                else self.image if self.image and self.image['variant'] is not None and cur == 'zigbee_router'
                else dict(IMAGES[cur], variant='') if cur in IMAGES else None,
                'github': {**gh_source(), 'available': True, 'state': 'downloading' if self.switch else 'idle', 'known': True,
                           'checked_at': int(self.t0) - 600, 'images': [dict(x, variant=x.get('variant', '')) for x in PINS],
                           **({'mode': 'zigbee_ncp', 'progress': {'received': 393216, 'size': 393216}} if self.switch else {})},
                'modes': modes,
                'bridge': {'listening': bridged, 'mode': cur if bridged else None, 'port': (self.tport if cur == 'thread_rcp' else self.port) if bridged else 0,
                           'port_zigbee': self.port, 'port_thread': self.tport, 'allow': self.allow, 'allow_count': n_allow,
                           'eth_only': self.eth_only, 'client': client, 'running': bridged,
                           'stats': {'to_client': 1843 * up + 2_481_220 if client else 0, 'to_radio': 911 * up + 1_210_400 if client else 0,
                                     'overflow': 0, 'no_client': 46, 'flushed': 128, 'accepted': 3 if client else 0, 'handovers': 1 if client else 0,
                                     'refused': 2 if bridged else 0, 'disconnects': 2 if client else 0, 'xoffs': 14 if client else 0, 'xoff_timeouts': 0,
                                     **({'to_client_ago_ms': 400, 'to_radio_ago_ms': 900} if client else {})},
                           'ring': {'used': 0, 'size': 65536, 'peak': 2104 if client else 0},
                           'last_refused': {'ip': '198.51.100.7', 'why': 'refused: not on the allow-list'} if bridged else None,
                           **(self.look(cur, client) if bridged else {})},
                'upload': {'size': 0, 'got': 0}, 'confirm_word': 'REPLACE',
                # (1.3.2) ZIGMon radio's UART pins as last found, the image's (its manifest), what does not fit: the 26U's wiring
                # made up as the report's hypothesis has it (TX and RX swapped against the SLZB-06Mg26's manifests)
                **({'zigmon_pins': {'rx': 'PA05', 'tx': 'PA06', 'rts': 'PC01', 'cts': 'PC02', 'at': int(self.t0) - 7200},
                    'image_pins': {'rx': 'PA06', 'tx': 'PA05', 'source': 'the image\'s manifest (efr32/third_party_images.json)'},
                    'pins_hint': 'The image\'s UART is TX PA05, RX PA06, but this board wires the ESP32\'s RX to the EFR32\'s PA06 and its '
                                 'TX to PA05 (ZIGMon radio found them): TX and RX are swapped - the gateway opens its UART the other way round '
                                 'for this image.',
                    'uart': {'tx': 18, 'rx': 17, 'swapped': True, 'image_swapped': True,
                             'layout': 'image TX PA05 -> ESP GPIO 17, image RX PA06 <- ESP GPIO 18 (swapped for this board)'}}
                   if self.zig and cur == 'zigbee_router' else {})}

    # (radio modes) what core_efr32's routerJson says: read from the mock router's console (test/mockefr32.py) as the gateway reads it
    def router_view(self):
        r = self.router
        out = {'ok': True, 'running': self.state in ROUTERS, 'console': r is not None, 'busy': False, 'confirm_leave': 'LEAVE', 'events': []}
        if self.rt_console:
            out['console_last'] = self.rt_console
        if getattr(self, 'rt_raw', None):
            out['raw_last'] = self.rt_raw
        if not r:
            out['network'] = None
            return out
        import re
        info = r.run('info')
        st = int(re.search(r'network state \[([0-9A-F]+)\]', info).group(1), 16)
        name = {0: 'no_network', 1: 'joining', 2: 'joined', 3: 'joined_no_parent', 4: 'leaving'}[st]
        n = {'state': name, 'eui64': r.EUI, 'stack': r.EMBERZNET + ' GA build 413', 'node_type': 2, 'manufacturer': 'SMLIGHT', 'tx_power': 3}
        if name in ('joined', 'joined_no_parent'):
            n.update(node_id='0x4F21', pan_id='0x1A62', ext_pan_id='DD11223344556677', channel=15, parent_id='0x0000', parent_rssi=-48)
        out['network'] = n
        out['children'] = {'used': len(r.children), 'size': 32, 'list': [{'eui64': e, 'node_id': '0x%04X' % i, 'type': t.strip()} for t, i, e in r.children]}
        nb = r.neighbors if r.joined else []
        out['neighbors'] = {'used': len(nb), 'size': 26, 'list': [{'node_id': '0x%04X' % i, 'eui64': e, 'lqi': q, 'in_cost': a, 'out_cost': b, 'age': g}
                                                                  for i, q, a, b, g, e in nb]}
        out['counters'] = [{'name': k, 'value': v} for k, v in r.counters]
        out['refreshed_at'] = int(self.rt_at)
        out['refreshed_ago'] = int(time.time() - self.rt_at)
        if r.identify:
            out['events'] = ['Identify start: endpoint=1, time=10', 'Identify run: endpoint=1, time=10']
        if self.rt_action:
            out['last_action'] = self.rt_action
        return out

    def router_post(self, call, body):
        if self.state not in ROUTERS:
            return 409, {'ok': False, 'error': 'the EFR32 does not run the Zigbee router'}
        what = call[len('router_'):]
        if what == 'listen':   # (diagnostics) the raw UART listen, as core_efr32's routerListen says it
            if self.router:
                heard = (self.router.feed(b'') or b'') + b'\r\n> '
            else:   # the silent one: a little noise, as at a wrong speed
                heard = b'\x00\xf0\xff\x80' if body.get('reset') else b''
            if self.zig:   # (1.3.2) the report's radio: nothing on the ESP32's RX, its boot output on the ESP32's TX line
                heard = b''
            self.rt_raw = {'bytes': len(heard), 'shown': len(heard), 'reset': bool(body.get('reset')), 'ms': 5000,
                           'hex': ' '.join('%02X' % c for c in heard),
                           'text': ''.join(chr(c) if c == 10 or 32 <= c < 127 else '.' for c in heard), 'at': int(time.time())}
            if self.zig:
                self.rt_raw.update(
                    lines={'efr_tx_before': 'floating', 'efr_tx_after': 'floating', 'reset_before': 'high', 'reset_after': 'high', 'boot_after': 'high'},
                    hint='The EFR32\'s TX floats: nothing drives it - the image does not use this pin for its UART, or the chip does not run',
                    baud=115200,
                    watch={'esp_tx': {'gpio': 17, 'name': 'the ESP\'s TX line', 'before': 'floating', 'after': 'driven high', 'edges': 912, 'decoded': True, 'bytes': 37},
                           'esp_rts': {'gpio': 14, 'name': 'the ESP\'s RTS line', 'before': 'floating', 'after': 'floating', 'edges': 0, 'decoded': False, 'bytes': 0},
                           'esp_cts': {'gpio': 15, 'name': 'the ESP\'s CTS line', 'before': 'floating', 'after': 'floating', 'edges': 0, 'decoded': False, 'bytes': 0}},
                    watch_hint='Bytes on GPIO 17 (the ESP\'s TX line): the image\'s TX is on the EFR32 pin wired to the ESP32\'s TX (PA05 on '
                               'the SLZB-06Mg26U) - a swapped layout: the gateway opens its UART the other way round for such an image (1.3.2).')
            return 202, self.router_view()
        if not self.router:
            if what == 'console':   # with the console silent the line is still sent: nothing heard
                line = str(body.get('line', ''))
                if not line.strip() or len(line) > 120 or any(ord(c) < 32 or ord(c) > 126 for c in line):
                    return 409, {'ok': False, 'error': 'line: printable ASCII only, one line'}
                self.rt_console = {'line': line, 'answer': '(nothing heard in 4 s)', 'at': int(time.time())}
                return 202, self.router_view()
            return 409, {'ok': False, 'error': 'the router\'s console does not answer: Check again (it restarts the radio)'}
        r = self.router
        if what == 'leave' and body.get('confirm') != 'LEAVE':
            return 400, {'ok': False, 'error': 'confirm: type LEAVE (the router leaves its Zigbee network)'}
        cmd = {'join': 'plugin network-steering start 0', 'leave': 'network leave', 'identify': 'write 1 0x0003 0x0000 1 0x21 {0A00}'}.get(what)
        if what == 'console':
            line = str(body.get('line', ''))
            if not line.strip() or len(line) > 120 or any(ord(c) < 32 or ord(c) > 126 for c in line):
                return 409, {'ok': False, 'error': 'line: printable ASCII only, one line'}
            ans = r.feed(line.encode() + b'\r\n').decode('latin-1').replace('\r', '')
            self.rt_console = {'line': line, 'answer': ans, 'at': int(time.time())}
        elif cmd:
            ans = r.feed(cmd.encode() + b'\r\n').decode('latin-1').replace('\r', '').strip()
            if what == 'join':
                r.tick(10)
            self.rt_action = {'action': what, 'ok': True, 'msg': ans.split('\n')[0], 'at': int(time.time())}
        elif what != 'refresh':
            return 404, {'ok': False, 'error': 'not found'}
        self.rt_at = time.time()
        return 202, self.router_view()

    def zig_images(self):
        return [dict(x) for x in ZIG_IMAGES] if self.zig else []

    # (1.3.2) fw_mode_request: an image ZIGMon offers asked from the page (core_radiofw's requestMode)
    def mode_request_post(self, body, cancel, again=False):
        if cancel:
            self.mode_request = None
            return 200
        if again:   # (1.3.3) the request standing, asked once more: a later "at", the answer forgotten
            if not self.mode_request:
                return 409
            self.posts.append({'call': 'fw_mode_request_again'})
            self.mode_request.update(at=max(int(time.time()), self.mode_request['at'] + 1), _mono=time.time(), _answer=None)
            return 200
        if body.get('confirm') != 'REPLACE':
            return 400
        v = body.get('variant') or ''
        img = next((x for x in self.zig_images() if x['mode'] == body.get('mode') and x['variant'] == v), None)
        if img is None:
            return 404
        self.posts.append(dict(body, call='fw_mode_request'))
        self.mode_request = {'mode': img['mode'], 'variant': v, 'version': img['version'], 'sha256': img['sha256'], 'at': int(time.time()), 'by': 'web',
                             '_mono': time.time(), '_answer': None}
        if v:
            self.mode_request['variant_label'] = img.get('variant_label') or v
        return 200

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
            # (variants) a pinned image of that mode and variant ("" the standard build), as core_ghupdate takes it
            v = body.get('variant') or ''
            self.posts.append(dict(body))
            if body.get('source') == 'github' and not any(x['mode'] == m and x.get('variant', '') == v for x in PINS):
                return 409, {'ok': False, 'error': 'the signed firmware.json pins no image for %s%s on this board' % (m, ' (variant %s)' % v if v else '')}
            if body.get('source') == 'github' and m == 'zigbee_router':
                pin = next(x for x in PINS if x['mode'] == m and x.get('variant', '') == v)
                self.image = {'product': pin['product'], 'version': pin['version'], 'file': pin['file'], 'variant': v,
                              **({'variant_label': pin['variant_label']} if v else {})}
            self.switch = {'to': m, 'from': self.mode, 'phase': 'writing', 'progress': 3} if writes else None
            if not writes:
                self.mode = m
            return 202, self.view(on)
        if call == 'mode_check':
            CHECKS.append(gh_source()['url'])
            return 202, self.view(on)
        if call == 'bridge_reset':
            self.resets += 1
            return 202, self.view(on)
        return None
