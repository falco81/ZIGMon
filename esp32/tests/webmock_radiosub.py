"""(1.5.0) The EFR32 radio's submodules in the web UI mock (webmock.py, an SLZB mode): their modules (with their parent),
schemas and settings as the firmware gives them, the switch (only while EFR32 radio is on), and each one's x/ calls with
made-up data - every address, PAN and key here is invented."""
import base64
import time

ENABLED_PARENT_MSG = 'switch on EFR32 radio first: %s runs on it'

ZB_SCHEMA = {'settings': [
    {'key': 'channel', 'label': 'Channel', 'type': 'select', 'help': 'Your Zigbee network\'s channel. Auto: each channel is listened on in turn.',
     'options': [{'value': '0', 'label': 'Auto (find it)'}] + [{'value': str(c), 'label': '%d (%d MHz)' % (c, 2405 + 5 * (c - 11))} for c in range(11, 27)]},
    {'key': 'share', 'label': 'Radio time', 'type': 'select', 'help': 'How much of the EFR32\'s time goes to Zigbee.',
     'options': [{'value': '0', 'label': 'Light (40 ms a turn)'}, {'value': '1', 'label': 'Balanced (120 ms a turn)'}, {'value': '2', 'label': 'Zigbee first (400 ms a turn)'}]},
    {'key': 'my_pan', 'label': 'Your network\'s PAN ID', 'type': 'text', 'placeholder': 'auto', 'help': 'As 0x1a62, or empty.'},
    {'key': 'alert_new', 'label': 'Alert: a device not seen before', 'type': 'bool'},
    {'key': 'alert_join', 'label': 'Alert: join attempts', 'type': 'bool'},
    {'key': 'alert_permit', 'label': 'Alert: network open for joining', 'type': 'bool'},
    {'key': 'alert_storm', 'label': 'Alert: joining again and again', 'type': 'bool'},
    {'key': 'silent_h', 'label': 'Alert: silent for', 'type': 'number', 'min': 0, 'max': 720, 'unit': 'h'},
    {'key': 'alert_foreign', 'label': 'Alert: other networks', 'type': 'bool'},
    {'key': 'alert_scan', 'label': 'Alert: beacon requests', 'type': 'bool'},
    {'key': 'events', 'label': 'Alerts to ZIGMon', 'type': 'bool'},
    {'key': 'bad_fcs', 'label': 'Keep damaged frames', 'type': 'bool'},
]}


def _dev(addr, ieee, role, rssi, lqi, frames, ackreq, acked, retries, ago, known=True, name='', mine=True, joins=0, pan='0x1a62'):
    return {'addr': addr, 'pan': pan, 'mine': mine, 'ieee': ieee, 'known': known, 'role': role, 'frames': frames, 'rssi': rssi,
            'rssi_min': rssi - 6, 'rssi_max': rssi + 4, 'lqi': lqi, 'retries': retries, 'ack_req': ackreq, 'acked': acked, 'joins': joins,
            'ago': ago, 'first': int(time.time()) - 7200, **({'name': name} if name else {})}


class Subs:
    def __init__(self, efr, mode):
        self.efr = efr
        self.on = {k: mode == 'efr32-subs' for k in ('zbmon', 'rfguard', 'gpower', 'blelr', 'radiohist', 'rangetest')}
        self.lr_set = {'coded': True, 'rssi_min': -110}
        self.rh_set = {}
        self.rt_set = {'channel': '0', 'answer': False}
        self.rt = {'mode': 'idle', 'rows': [], 'sent': 0, 't0': 0, 'count': 0, 'iv': 200, 'peer': ''}
        self.gp_set = {'channel': '0', 'events': True}
        self.gp_pair = 0
        self.gp_sw = [{'srcid': '0151a2b3', 'entity': 'gpower.0151a2b3', 'name': 'Hall switch', 'kind': 'on/off switch', 'security': 'encrypted', 'key': 'ok', 'key_end': '3f',
                       'mic_fail': False, 'presses': 41, 'last': 'press_a0', 'ago': 75, 'rssi': -66, 'lqi': 180},
                      {'srcid': '00c0ffee', 'entity': 'gpower.00c0ffee', 'name': 'Hue Tap', 'kind': 'Green Power device', 'security': 'none', 'key': 'none',
                       'mic_fail': False, 'presses': 9, 'last': 'scene_2', 'ago': 3600, 'rssi': -71, 'lqi': 150},
                      {'srcid': '01510a2b', 'entity': 'gpower.01510a2b', 'name': 'Garage', 'kind': 'generic switch', 'security': 'encrypted', 'key': 'none',
                       'mic_fail': True, 'presses': 0}]
        self.rg_set = {'channel': '0', 'rise_db': 10, 'busy_pct': 40, 'hold_s': 30, 'jam': True, 'jam_db': 15, 'busy_dbm': -85, 'events': True}
        self.zb_set = {'channel': '0', 'share': '1', 'my_pan': '', 'alert_new': True, 'alert_join': True, 'alert_permit': True,
                       'alert_storm': True, 'silent_h': 24, 'alert_foreign': True, 'alert_scan': False, 'events': True, 'bad_fcs': False}
        now = int(time.time())
        self.zb_known = True
        self.devs = [
            _dev('0x0000', '00:12:4b:00:2a:00:00:01', 'coordinator', -48, 236, 1840, 900, 897, 3, 2, name='Coordinator'),
            _dev('0x5c21', '00:15:8d:00:0b:00:00:21', 'router', -63, 198, 612, 300, 291, 9, 4, name='Hall plug'),
            _dev('0x8f0a', '00:15:8d:00:0b:00:00:0a', 'end device', -77, 120, 88, 80, 69, 14, 35, name='Bedroom sensor'),
            _dev('0x41b7', 'a4:c1:38:00:00:00:41:b7', 'end device', -86, 64, 41, 40, 27, 18, 120),
            _dev('0x77e3', '00:17:88:01:00:00:77:e3', 'router', -70, 170, 230, 200, 196, 2, 12, known=False),
            _dev('joining', '00:0d:6f:00:00:00:99:01', 'unknown', -79, 0, 3, 0, 0, 0, 300, known=False, joins=6),
            _dev('0x0001', None, 'router', -91, 40, 12, 0, 0, 0, 900, known=False, mine=False, pan='0x7f20'),
            # (1.5.6) a neighbour's network on channel 20, found by the survey
            _dev('0x0000', None, 'coordinator', -82, 90, 30, 0, 0, 0, 120, known=False, mine=False, pan='0x5a5a'),
            _dev('0x6b01', None, 'end device', -88, 60, 9, 0, 0, 0, 130, known=False, mine=False, pan='0x5a5a'),
            # (1.7.0) a Thread device, heard by its long address only
            _dev('long', 'a2:b3:c4:d5:e6:f7:08:19', 'unknown', -86, 70, 9, 0, 0, 0, 17, known=False, mine=False, pan='0xf920'),
            # (1.5.4) named by ZIGMon: one by the IEEE address heard, one by its short address (no IEEE heard yet)
            dict(_dev('0x2d4e', '00:15:8d:00:0b:00:2d:4e', 'end device', -68, 172, 140, 60, 58, 2, 8, name='PIR-Chodba'),
                 name_from='zigmon', zigmon=True, zigmon_type='end device'),
            dict(_dev('0x6a10', None, 'end device', -74, 150, 22, 10, 9, 1, 40, known=False, name='Temp-Venek'),
                 name_from='zigmon', zigmon=True, zigmon_ieee='a4:c1:38:00:00:00:6a:10', zigmon_type='end device'),
        ]
        for d in self.devs[:3]:
            d.update(name_from='gateway' if d['name'] != 'Coordinator' else 'zigmon', zigmon=d['name'] == 'Coordinator')
        self.alerts = [
            {'kind': 'new_device', 'warn': True, 'text': 'A device not seen before: 00:17:88:01:00:00:77:e3 (0x77e3) on PAN 0x1a62',
             'at': now - 420, 'ieee': '00:17:88:01:00:00:77:e3'},
            {'kind': 'storm', 'warn': True, 'text': '00:0d:6f:00:00:00:99:01 / 0xfffe asked to join 6 times in 10 min: a weak link, a flat battery or a fault',
             'at': now - 300, 'ieee': '00:0d:6f:00:00:00:99:01'},
            {'kind': 'permit_join', 'warn': True, 'text': 'PAN 0x1a62 is open for joining (a router or the coordinator permits joins)', 'at': now - 900},
            {'kind': 'foreign_network', 'warn': False, 'text': 'Another Zigbee network on channel 15: PAN 0x7f20', 'at': now - 3600},
        ]
        self.searching = 0

    # ---- the modules list and each module's answer ----
    def entries(self):
        out = []
        ready = self.efr.on and self.efr.state == 'ready'
        on = self.on['zbmon']
        ov = {'text': 'Switched off', 'level': 'off'} if not on else (
            {'text': 'Waiting: EFR32 radio is off', 'level': 'warn'} if not ready else
            {'text': 'Channel 15, PAN 0x1a62: 6 devices, 214 frames/min, some not known', 'level': 'warn'})
        out.append({'id': 'zbmon', 'name': 'Zigbee monitor', 'version': '1.0.0', 'icon': 'mesh', 'parent': 'efr32radio', 'enabled': on, 'overview': ov})
        on = self.on['gpower']
        ov = {'text': 'Switched off', 'level': 'off'} if not on else {'text': '3 switches on channel 15', 'level': 'ok', 'count': 3}
        out.append({'id': 'gpower', 'name': 'Green Power switches', 'version': '1.0.0', 'icon': 'leaf', 'parent': 'efr32radio', 'enabled': on, 'overview': ov})
        for mid, name, icon, text in (('blelr', 'Bluetooth long range', 'longrange', '7 Bluetooth 5 advertisers (some on long range)'),
                                      ('radiohist', 'Radio history', 'history', 'Recording for 6 h 12 min'),
                                      ('rangetest', 'Range test', 'target', 'Ready: this gateway is 5a3c91e0')):
            on = self.on[mid]
            out.append({'id': mid, 'name': name, 'version': '1.0.0', 'icon': icon, 'parent': 'efr32radio', 'enabled': on,
                        'overview': {'text': text, 'level': 'ok'} if on else {'text': 'Switched off', 'level': 'off'}})
        on = self.on['rfguard']
        ov = {'text': 'Switched off', 'level': 'off'} if not on else ({'text': 'Waiting: EFR32 radio is off', 'level': 'warn'} if not ready else
                                                                       {'text': 'Interference on channel 15: -74 dBm', 'level': 'warn'})
        out.append({'id': 'rfguard', 'name': 'Interference guard', 'version': '1.0.0', 'icon': 'shield', 'parent': 'efr32radio', 'enabled': on, 'overview': ov})
        # (1.5.4, radio_clash.h) Bluetooth long range and the 802.15.4 listeners cannot run together
        names = {e['id']: e['name'] for e in out}
        for e in out:
            other = self.clash(e['id'])
            if other:
                e.update(clash=other, clash_name=names[other], waits=bool(self.on[e['id']] and e['id'] == 'blelr'))
        return out

    PAIRS = (('blelr', 'zbmon'), ('blelr', 'gpower'))

    def clash(self, mid):
        for a, b in self.PAIRS:
            other = b if a == mid else a if b == mid else None
            if other and self.on[other]:
                return other
        return None

    def why(self):
        if not self.efr.on:
            return 'EFR32 radio is off'
        if self.efr.state != 'ready':
            return 'the EFR32 runs another radio mode (Zigbee or Thread), not ZIGMon radio'
        return ''

    def module(self, mid, enabled_field):
        m = next(e for e in self.entries() if e['id'] == mid)
        schema, settings = {'zbmon': (ZB_SCHEMA, self.zb_set), 'rfguard': (RG_SCHEMA, self.rg_set), 'gpower': (GP_SCHEMA, self.gp_set), 'blelr': (LR_SCHEMA, self.lr_set),
                            'radiohist': ({'settings': []}, self.rh_set), 'rangetest': (RT_SCHEMA, self.rt_set)}[mid]
        return 200, {'ok': True, 'module': dict(m, parent_name='EFR32 radio', parent_on=self.efr.on,
                                                  description='Listens to your Zigbee network.'),
                     'schema': dict(schema, settings=[enabled_field] + schema['settings']), 'settings': dict(settings, enabled=self.on[mid]),
                     'items': [], 'entities': [], 'states': {}, 'discover': {}}

    def api(self, p, body, enabled_field):
        mid = p.split('/')[2]
        if mid not in self.on:
            return None
        if p == '/m/' + mid:
            return self.module(mid, enabled_field)
        if p == '/m/%s/enabled' % mid and body is not None:
            want = bool(body.get('enabled'))
            if want and not self.efr.on:
                return 409, {'ok': False, 'error': ENABLED_PARENT_MSG % next(e['name'] for e in self.entries() if e['id'] == mid)}
            other = self.clash(mid)
            if want and not self.on[mid] and other:
                names = {e['id']: e['name'] for e in self.entries()}
                return 409, {'ok': False, 'error': '%s and %s cannot run together: both need the EFR32\'s receiver nearly all the time. '
                             'Switch %s off first.' % (names[mid], names[other], names[other])}
            self.on[mid] = want
            return 200, {'ok': True, 'enabled': want, 'reboot': False}
        if p == '/m/%s/settings' % mid and body is not None:
            if 'enabled' in body:
                self.on[mid] = bool(body.pop('enabled'))
            st = {'zbmon': self.zb_set, 'rfguard': self.rg_set, 'gpower': self.gp_set, 'blelr': self.lr_set, 'radiohist': self.rh_set,
                  'rangetest': self.rt_set}[mid]
            st.update({k: v for k, v in body.items() if k in st})
            return 200, {'ok': True}
        if mid == 'zbmon':
            return self.zbmon(p[len('/m/zbmon/x/'):], body)
        if mid == 'rfguard':
            return self.rfguard(p[len('/m/rfguard/x/'):], body)
        if mid == 'gpower':
            return self.gpower(p[len('/m/gpower/x/'):], body)
        if mid in ('blelr', 'radiohist', 'rangetest'):
            return getattr(self, mid)(p[len('/m/%s/x/' % mid):], body)
        return 404, {'ok': False, 'error': 'not found'}

    def zb_detail(self, body):
        """(1.5.4) one device: everything heard of it"""
        pan = '0x%04x' % int(body.get('pan', -1)) if isinstance(body.get('pan'), int) else ''
        addr = 'joining' if body.get('addr') == 0xFFFE else '0x%04x' % int(body.get('addr', -1)) if isinstance(body.get('addr'), int) else ''
        d = next((x for x in self.devs if x['pan'] == pan and x['addr'] == addr), None)
        if not d:
            return 404, {'ok': False, 'error': 'not heard (any more)'}
        end = d['role'] == 'end device'
        fr = [0 if (i * 7) % 5 == 0 else (2 + (i * 3) % 6 if end else 9 + (i * 5) % 11) for i in range(30)]
        rs = [None if not f else d['rssi'] + ((i * 7) % 9) - 4 for i, f in enumerate(fr)]
        out = dict(d, channel=15, age=7200, bytes=d['frames'] * 31, avg_bytes=31, gap_s=12 if end else 3,
                   types={'data': int(d['frames'] * .55), 'command': int(d['frames'] * .4), 'beacon': 0 if end else 14,
                          'poll': int(d['frames'] * .38) if end else 0, 'broadcast': 3 if end else 41},
                   nwk={'secured': int(d['frames'] * .5), 'plain': 2, 'relayed': 0 if end else 118,
                        **({'counter': 48213, 'key_seq': 0} if d.get('ieee') else {})},
                   hops=[{'addr': '0x0000', 'frames': int(d['frames'] * .6), 'name': 'Coordinator', 'name_from': 'zigmon', 'zigmon': True, 'role': 'coordinator'}]
                   + ([] if end else [{'addr': '0x8f0a', 'frames': 37, 'name': 'Bedroom sensor', 'name_from': 'gateway', 'zigmon': False, 'role': 'end device'}]),
                   minutes_frames=fr, minutes_rssi=rs, alerts=[a for a in self.alerts if a.get('ieee') and a.get('ieee') == d.get('ieee')])
        if end:
            out['parent'] = {'addr': '0x5c21', 'name': 'Hall plug', 'name_from': 'gateway', 'zigmon': False, 'role': 'router'}
            out['joined_as'] = {'router': False, 'mains': False, 'rx_idle': False, 'secure': False}
        else:
            out['beacon'] = {'router_room': True, 'end_room': True, 'depth': 1}
        return 200, dict(out, ok=True)

    def zbmon(self, call, body):
        if call == 'device':
            return self.zb_detail(body or {})
        if call == 'status':
            why = self.why()
            searching = bool(self.searching) and not why
            if self.searching:
                self.searching -= 1
            mine = [d for d in self.devs if d['mine']]
            return 200, {'ok': True, 'why': why, 'channel': 0 if searching else 15, 'channel_set': int(self.zb_set['channel']),
                         'searching': searching, 'search_ch': 19, 'now': int(time.time()), 'pan': '0x1a62', 'learning': False,
                         'known': sum(1 for d in self.devs if d['known']),
                         'counters': {'frames': 48211, 'fcs_bad': 37, 'per_min': 214, 'airtime': 4, 'beacons': 120, 'data': 30100,
                                      'acks': 17000, 'commands': 990, 'green_power': 12, 'lost': 0, 'captured': 400},
                         'networks': [{'pan': '0x1a62', 'ext_pan': 'dd:dd:dd:dd:dd:dd:dd:01', 'channel': 15, 'frames': 47000, 'beacons': 110, 'ago': 1,
                                       'permit_join': True, 'coordinator': True, 'mine': True, 'devices': len(mine), 'rssi': -40},
                                      {'pan': '0x7f20', 'channel': 15, 'frames': 12, 'beacons': 0, 'ago': 900, 'permit_join': False, 'coordinator': False, 'mine': False,
                                       'devices': 1, 'rssi': -91},
                                      {'pan': '0x5a5a', 'channel': 20, 'frames': 39, 'beacons': 2, 'ago': 120, 'permit_join': False, 'coordinator': True, 'mine': False,
                                       'devices': 2, 'rssi': -82, 'kind': 'zigbee'},
                                      {'pan': '0xf920', 'channel': 25, 'frames': 9, 'beacons': 0, 'ago': 17, 'permit_join': False, 'coordinator': False, 'mine': False,
                                       'devices': 1, 'rssi': -86, 'kind': 'thread'}],
                         'survey': {'on': bool(self.zb_set.get('survey')), 'every_min': 15, 'now': 0, 'ago': 125},
                         'devices': self.devs if not why else mine[:0], 'alerts': self.alerts if not why else []}
        if body is None:
            return 405, {'ok': False, 'error': 'POST'}
        if call == 'learn':
            for d in self.devs:
                if d['ieee']:
                    d['known'] = True
            return 200, {'ok': True, 'known': sum(1 for d in self.devs if d['known'])}
        if call == 'known':
            for d in self.devs:
                if d['ieee'] == body.get('ieee'):
                    d['known'] = bool(body.get('known', True))
            return 200, {'ok': True}
        if call == 'name':
            for d in self.devs:
                if d['ieee'] == body.get('ieee'):
                    if body.get('name'):
                        d['name'] = body['name']
                    else:
                        d.pop('name', None)
            return 200, {'ok': True}
        if call == 'clear_alerts':
            self.alerts = []
            return 200, {'ok': True}
        if call == 'forget':
            return 200, {'ok': True}
        if call == 'search':
            self.searching = 3
            return 200, {'ok': True}
        if call == 'survey':
            return 200, {'ok': True, 'now': 11}
        if call == 'pcap':
            pcap = bytes.fromhex('d4c3b2a1020004000000000000000000800000' + 'c3000000') + bytes(16) + bytes(20)
            off = int(body.get('offset', 0))
            return 200, {'ok': True, 'total': len(pcap), 'offset': off, 'frames': 1, 'data': base64.b64encode(pcap[off:off + 4500]).decode()}
        return 404, {'ok': False, 'error': 'unknown call'}


RG_SCHEMA = {'settings': [
    {'key': 'channel', 'label': 'Zigbee channel watched', 'type': 'select', 'options': [{'value': '0', 'label': "The Zigbee monitor's (else 15)"}] +
     [{'value': str(c), 'label': str(c)} for c in range(11, 27)]},
    {'key': 'rise_db', 'label': 'Interference: louder by', 'type': 'number', 'min': 3, 'max': 40, 'unit': 'dB'},
    {'key': 'busy_pct', 'label': '... or busy', 'type': 'number', 'min': 5, 'max': 100, 'unit': '%'},
    {'key': 'hold_s', 'label': 'For at least', 'type': 'number', 'min': 5, 'max': 600, 'unit': 's'},
    {'key': 'jam', 'label': 'Watch for jamming', 'type': 'bool'},
    {'key': 'jam_db', 'label': 'Jamming: floor up by', 'type': 'number', 'min': 6, 'max': 40, 'unit': 'dB'},
    {'key': 'busy_dbm', 'label': 'Busy from', 'type': 'number', 'min': -100, 'max': -40, 'unit': 'dBm'},
    {'key': 'events', 'label': 'Alarms to ZIGMon', 'type': 'bool'},
]}


def _rg_status(why):
    import math
    now = int(time.time())
    t0 = now // 60 * 60 - 119 * 60
    pts = []
    for i in range(120):
        burst = 70 <= i < 92
        n = -94 + int(2 * math.sin(i / 7)) + (19 if burst else 0)
        pts.append([t0 + 60 * i, n, n + 4, 55 if burst else 6 + i % 4, -97, -95, 1 if burst and i >= 71 else 0])
    chans = []
    for c in range(11, 27):
        n = -70 if 17 <= c <= 19 else -99 if c == 25 else -95
        chans.append({'ch': c, 'noise': -76 if c == 15 else n, 'busy': 48 if 17 <= c <= 19 else 52 if c == 15 else 2})
    return {'ok': True, 'why': why, 'channel': 15, 'channel_from': 'zbmon', 'sweeps': 7200, 'interference': True, 'jamming': False,
            'since': now - 1330, 'now': now, 'noise': -74, 'baseline': -95, 'busy': 52, 'floor': -97, 'floor_baseline': -97,
            'rise_db': 10, 'busy_pct': 40, 'jam_db': 15, 'best': 25, 'gain': 23, 'channels': chans, 'points': pts,
            'log': [{'at': now - 1330, 'kind': 'interference', 'on': True, 'noise': -75, 'baseline': -95, 'channel': 15},
                    {'at': now - 20000, 'kind': 'interference', 'on': False, 'noise': -94, 'baseline': -95, 'channel': 15},
                    {'at': now - 20400, 'kind': 'interference', 'on': True, 'noise': -80, 'baseline': -95, 'channel': 15}]}


def _rfguard(self, call, body):
    if call == 'status':
        return 200, _rg_status(self.why())
    if body is not None and call == 'reset':
        return 200, {'ok': True}
    return 404, {'ok': False, 'error': 'unknown call'}


Subs.rfguard = _rfguard


GP_SCHEMA = {'settings': [
    {'key': 'channel', 'label': 'Channel', 'type': 'select', 'options': [{'value': '0', 'label': "The Zigbee monitor's (else 11)"}] +
     [{'value': str(c), 'label': str(c)} for c in range(11, 27)]},
    {'key': 'events', 'label': 'Presses to ZIGMon', 'type': 'bool'},
]}


def _gpower(self, call, body):
    def st():
        left = max(0, int(self.gp_pair - time.time())) if self.gp_pair else 0
        return {'ok': True, 'why': self.why(), 'channel': 15, 'channel_from': 'zbmon', 'pairing': left, 'switches': self.gp_sw,
                'heard': [{'srcid': '0172beef', 'frames': 6, 'ago': 40, 'rssi': -80, 'security': 'encrypted', 'last': 'encrypted', 'commissioning': True}]}
    if call == 'status':
        return 200, st()
    if body is None:
        return 405, {'ok': False, 'error': 'POST'}
    if call == 'pair':
        self.gp_pair = time.time() + 120 if body.get('on', True) else 0
        return 200, st()
    if call == 'add':
        sid = (body.get('srcid') or '').lower()
        if len(sid) != 8 or any(c not in '0123456789abcdef' for c in sid) or sid == '00000000':
            return 400, {'ok': False, 'error': 'srcid: 8 hex digits, as on the switch\'s label (not 00000000)'}
        if body.get('key') and len(body['key'].replace(':', '').replace(' ', '')) != 32:
            return 400, {'ok': False, 'error': 'key: 32 hex digits'}
        self.gp_sw.append({'srcid': sid, 'entity': 'gpower.' + sid, 'name': body.get('name') or 'Switch ' + sid[4:], 'kind': 'Green Power device',
                           'security': 'none', 'key': 'unconfirmed' if body.get('key') else 'none', 'mic_fail': False, 'presses': 0})
        self.gp_added = body
        return 200, st()
    d = next((x for x in self.gp_sw if x['srcid'] == body.get('srcid')), None)
    if d is None:
        return 404, {'ok': False, 'error': 'no such switch'}
    if call == 'remove':
        self.gp_sw.remove(d)
    elif call == 'rename':
        d['name'] = body.get('name')
    elif call == 'key':
        d['key'] = 'unconfirmed' if body.get('key') else 'none'
        self.gp_keyed = body
    return 200, st()


Subs.gpower = _gpower


LR_SCHEMA = {'settings': [{'key': 'coded', 'label': 'Long range (coded PHY)', 'type': 'bool'},
                          {'key': 'rssi_min', 'label': 'Weakest listed', 'type': 'number', 'min': -120, 'max': -30, 'unit': 'dBm'}]}
RT_SCHEMA = {'settings': [{'key': 'channel', 'label': 'Channel', 'type': 'select',
                           'options': [{'value': '0', 'label': "The Zigbee monitor's (else 15)"}] + [{'value': str(c), 'label': str(c)} for c in range(11, 27)]},
                          {'key': 'answer', 'label': 'Always answer', 'type': 'bool'}]}


def _blelr(self, call, body):
    if call != 'status':
        return 200, {'ok': True}
    advs = [
        {'mac': 'D4:1A:00:00:00:21', 'random': True, 'name': 'Thermo LR', 'primary': 'coded', 'secondary': 'coded', 'rssi': -97, 'rssi_max': -91, 'tx_power': 8,
         'connectable': False, 'scannable': False, 'bytes': 48, 'count': 211, 'cut': 0, 'partial': 2, 'ago': 12, 'sid': 1,
         'data': '0201060f0954686572'.ljust(64, '0')},
        {'mac': 'C2:45:00:00:00:9A', 'random': True, 'name': 'Watch 5', 'primary': '1M', 'secondary': '2M', 'rssi': -71, 'rssi_max': -60,
         'connectable': True, 'scannable': False, 'bytes': 31, 'count': 820, 'cut': 0, 'partial': 0, 'ago': 2, 'sid': 3, 'data': '1eff4c00'.ljust(62, 'a')},
        {'mac': 'A4:C1:38:00:00:07', 'random': False, 'primary': '1M', 'secondary': '1M', 'rssi': -84, 'rssi_max': -80, 'tx_power': 0,
         'connectable': False, 'scannable': False, 'bytes': 229, 'count': 40, 'cut': 3, 'partial': 0, 'ago': 340, 'data': 'ff'.ljust(64, 'b')},
    ]
    return 200, {'ok': True, 'why': self.why(), 'coded_on': True, 'coded_can': True, 'total': 9120, 'coded_total': 211, 'per_min': 64,
                 'aux_followed': 1080, 'aux_missed': 71, 'ext_partial': 9, 'phy_now': '1M', 'advertisers': advs}


def _radiohist(self, call, body):
    import math
    if call != 'series':
        return 200, {'ok': True}
    rng = (body or {}).get('range', '1h')
    span = {'1h': 3600, '6h': 6 * 3600, '24h': 86400, '7d': 7 * 86400, '30d': 30 * 86400}.get(rng, 3600)
    now = int(time.time())
    n = 120 if span <= 3600 else 240
    pts = []
    for i in range(n):
        t = now - span + span * i // n
        hour = (t // 3600) % 24
        noise = ''
        busy = ''
        for k in range(16):
            ch = 11 + k
            v = -70 if 17 <= ch <= 19 else -95
            if ch == 15 and 12 <= hour < 18:
                v = -76
            v += int(2 * math.sin(i / 9 + k))
            noise += '%02x' % (v + 128) if ch != 26 else 'ff'
            busy += '%02x' % (48 if 17 <= ch <= 19 else 40 if (ch == 15 and 12 <= hour < 18) else 3) if ch != 26 else 'ff'
        pts.append([t, 412 + int(15 * math.sin(i / 30)), -97, 580 + int(60 * math.sin(i / 11)), 210 + int(40 * math.cos(i / 7)), 60, noise, busy])
    return 200, {'ok': True, 'why': self.why(), 'from': now - span, 'to': now, 'oldest': now - 6 * 3600 - 720, 'points': pts}


def _rangetest(self, call, body):
    rt = self.rt
    if call == 'start' and body is not None:
        rt.update(mode=body.get('mode', 'send'), rows=[], sent=0, t0=time.time(), count=int(body.get('count', 100)), iv=int(body.get('interval_ms', 200)),
                  peer=body.get('peer') or '')
    elif call == 'stop' and body is not None:
        rt['mode'] = 'idle'
    if rt['mode'] in ('send', 'walk'):
        due = int((time.time() - rt['t0']) * 1000 / max(20, rt['iv']))
        due = min(due, rt['count'] if rt['mode'] == 'send' else 10 ** 9)
        while rt['sent'] < due:
            k = rt['sent']
            if k % 9 == 4:
                rt['rows'].append([k])
            else:
                rt['rows'].append([k, -68 - (k % 13), 190 - k % 30, -71 - (k % 11), 185 - k % 25])
            rt['sent'] += 1
        if rt['mode'] == 'send' and rt['sent'] >= rt['count']:
            rt['mode'] = 'idle'
    rows = rt['rows'][-200:]
    ok = [r for r in rows if len(r) > 1]
    st = {'ok': True, 'why': self.why(), 'me': '5a3c91e0', 'channel': 15, 'mode': rt['mode'], 'answer_always': self.rt_set['answer'],
          'count': rt['count'], 'interval_ms': rt['iv'], 'sent': rt['sent'], 'answered': sum(1 for r in rt['rows'] if len(r) > 1), 'rows': rows,
          'heard': [{'id': '7b20aa01', 'probes': 340, 'rssi': -72, 'rssi_min': -88, 'rssi_max': -61, 'lqi': 170, 'ago': 30}]}
    if rt['peer']:
        st['peer'] = rt['peer']
    if ok:
        st.update(rssi_there=sum(r[1] for r in ok) // len(ok), rssi_here=sum(r[3] for r in ok) // len(ok), lqi_there=180, lqi_here=176)
    return 200, st


Subs.blelr = _blelr
Subs.radiohist = _radiohist
Subs.rangetest = _rangetest
