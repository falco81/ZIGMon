#!/usr/bin/env python3
"""A mock of the gateway's web UI API (/api/*) serving esp32/ZigmonGateway/web/, for looking at
the UI in a browser and for the screenshots. Every name, serial number and key here is made up.

    python3 esp32/tests/webmock.py 8099 [state]

state: "app" (logged in, default), "login", "setup", "empty" (logged in, no locks), "pairing",
"lowmem" (the memory warning), "nettest-ok" (a passed test as the last result), "led2" (the
Status LED in manual mode and a second LED on GPIO 2), "generic" (a demo module with a switch, a
select and a number entity, to see the generic entity cards).
Plain HTTP on 127.0.0.1 only; the real gateway serves the same files over HTTPS.
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import os
import re
WEB = Path(os.environ.get('WEB_DIR') or Path(__file__).resolve().parent.parent / 'ZigmonGateway' / 'web').resolve()
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
MODE = sys.argv[2] if len(sys.argv) > 2 else 'app'
# With WEB_DIR (the unpacked web_assets.h), index.html carries its script inline: send the CSP the
# firmware sends (WEB_INDEX_CSP), so a wrong script hash shows up as a blank page here too.
CSP = "default-src 'self'; style-src 'self' 'unsafe-inline'"
if os.environ.get('WEB_DIR'):
    _h = (Path(__file__).resolve().parent.parent / 'ZigmonGateway' / 'web_assets.h').read_text()
    CSP = re.search(r'#define WEB_INDEX_CSP "(.*)"', _h).group(1)
TZ_OFF = 3600
ZONES = [['UTC', 'UTC0'], ['Europe/London', 'GMT0BST,M3.5.0/1,M10.5.0'], ['Europe/Prague', 'CET-1CEST,M3.5.0,M10.5.0/3'],
         ['Europe/Berlin', 'CET-1CEST,M3.5.0,M10.5.0/3'], ['Europe/Helsinki', 'EET-2EEST,M3.5.0/3,M10.5.0/4'],
         ['Asia/Tokyo', 'JST-9'], ['America/New_York', 'EST5EDT,M3.2.0,M11.1.0'], ['America/Los_Angeles', 'PST8PDT,M3.2.0,M11.1.0']]
NET = {'mode': 'dhcp', 'ip': '', 'mask': '', 'gw': '', 'dns_mode': 'manual', 'dns1': '1.1.1.1', 'dns2': '9.9.9.9',
       'hostname': 'zigmon-gw-d4e5f6', 'tx_power': 'auto', 'power_save': True, 'http_redirect': True}
TIME = {'ntp': ['pool.ntp.org', 'time.cloudflare.com', 'time.google.com'], 'ntp_interval': 60,
        'tz': 'CET-1CEST,M3.5.0,M10.5.0/3', 'tz_name': 'Europe/Prague', 'date': 'dmy', 'h12': False}
PENDING = {'until': 0, 'outcome': ''}
TEST = {'running': False, 'seq': 3, 'kind': 'https', 'target': 'https://api.yeeloc.com/', 'ok': False, 'ms': 412, 'age': 40,
        'summary': 'no memory for the TLS session (mbedTLS -0x7F00)',
        'details': [['esp_tls', 'ESP_ERR_MBEDTLS_SSL_SETUP_FAILED'], ['mbedTLS', '-0x7F00 SSL_ALLOC_FAILED (out of memory)'],
                    ['Verify flags', '0x0 '], ['Internal RAM', '38 KB free, largest 14 KB'], ['Retry', 'after closing the web server\'s TLS sessions']]}
if MODE == 'nettest-ok':
    TEST.update({'kind': 'dns', 'target': 'api.yeeloc.com', 'ok': True, 'ms': 23, 'summary': 'api.yeeloc.com resolves (23 ms)',
                 'details': [['DNS servers', '1.1.1.1, 9.9.9.9 (manual)'], ['IPv4', '47.88.12.34'], ['', '47.88.12.35']]})
RESULTS = {
    'dns': (True, 'api.yeeloc.com resolves (23 ms)', [['DNS servers', '1.1.1.1, 9.9.9.9 (manual)'], ['IPv4', '47.88.12.34']]),
    'tcp': (True, 'api.yeeloc.com:443 accepts connections (61 ms)', [['Address', '47.88.12.34:443'], ['Connect', '38 ms']]),
    'https': (True, 'HTTPS works: HTTP 404, certificate verified', [['HTTP status', '404'], ['Body', '0 B announced, 0 B read'], ['Certificate', 'verified against the ESP-IDF bundle']]),
    'ntp': (True, 'the clock is synchronised (184 ms)', [['Servers', 'pool.ntp.org, time.cloudflare.com, time.google.com'], ['Correction', '+0 s'], ['Zone', 'CET-1CEST,M3.5.0,M10.5.0/3']]),
    'ping': (False, '192.168.1.1 answers, 1 of 4 lost', [['Replies', '3 of 4'], ['Round trip', 'min 3 / avg 6 / max 11 ms']]),
}
MEM = {'int_total': 327680, 'int_free': 96256, 'int_largest': 45056, 'int_min': 61440, 'psram_free': 8102912, 'psram_total': 8388608,
       'psram_largest': 8060928, 'heap_min': 7900000, 'tls_psram': True, 'tls_alloc': 'PSRAM first, then internal',
       'warning': '', 'worker': 'one task, stack in PSRAM',
       'tasks': [{'name': 'gw_ble', 'free': 3420}, {'name': 'gw_poll', 'free': 3804}, {'name': 'gw_net', 'free': 5120},
                 {'name': 'loopTask', 'free': 4688}, {'name': 'httpd', 'free': 4100}, {'name': 'nimble_host', 'free': 1920}]}
if MODE == 'lowmem':
    MEM.update({'int_free': 30720, 'int_largest': 12288, 'int_min': 18432, 'tls_psram': False,
                'tls_alloc': "internal (this core's mbedTLS has no MBEDTLS_PLATFORM_MEMORY)",
                'warning': 'low internal RAM after NimBLE started: 30 KB free, largest block 12 KB (TLS: internal RAM)',
                'worker': 'a task per job, stack in internal RAM'})
NOW = lambda: int(time.time())

LOCKS = [
    {'id': 'front', 'name': 'Front drawer', 'sn': 'TEST0001', 'key': 'set (..3f)', 'entity': 'yeelock.front', 'problem': '', 'in_range': True},
    {'id': 'cabinet', 'name': 'Medicine cabinet', 'sn': 'TEST0002', 'key': 'set (..a1)', 'entity': 'yeelock.cabinet', 'problem': 'wrong_key', 'in_range': True},
    {'id': 'garage', 'name': 'Garage tool box', 'sn': 'TEST0003', 'key': 'set (..07)', 'entity': 'yeelock.garage', 'problem': '', 'in_range': False},
]
if MODE == 'empty':
    LOCKS = []


def entity(l):
    return {'id': l['entity'], 'module': 'yeelock', 'type': 'lock', 'name': l['name'],
            'actions': ['open', 'unlock', 'lock', 'refresh'],
            'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100},
                      {'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}],
            'confirm': ['open', 'unlock']}


STATES = {
    'yeelock.front': {'available': True, 'value': 'locked', 'busy': False, 'attrs': {'battery': 87, 'rssi': -61},
                      'last': {'action': 'open', 'ok': True, 'at': NOW() - 240, 'msg': 'opened, locked again [UNLOCK_START UNLOCK_CMP LOCK_CMP]'}},
    'yeelock.cabinet': {'available': True, 'value': 'unknown', 'busy': False, 'problem': 'wrong_key', 'attrs': {'battery': 34, 'rssi': -72},
                        'last': {'action': 'check', 'ok': False, 'at': NOW() - 60, 'msg': 'reachable, but the sign key is WRONG (TX_SIGN_INVALID)', 'problem': 'wrong_key'}},
    'yeelock.garage': {'available': False, 'value': 'unknown', 'busy': False, 'attrs': {'battery': 12},
                       'last': {'action': 'refresh', 'ok': False, 'at': NOW() - 5400, 'msg': 'lock not found (in range? right serial number?)', 'problem': 'not_found'}},
}
JOBS = [
    {'id': 'j1a2b3c4', 'entity': 'yeelock.cabinet', 'action': 'check', 'status': 'done', 'ok': False, 'msg': 'reachable, but the sign key is WRONG (TX_SIGN_INVALID)', 'at': NOW() - 60},
    {'id': 'j5d6e7f8', 'entity': 'yeelock.front', 'action': 'open', 'status': 'done', 'ok': True, 'msg': 'opened, locked again', 'at': NOW() - 240},
    {'id': 'j9a0b1c2', 'entity': 'yeelock.garage', 'action': 'refresh', 'status': 'done', 'ok': False, 'msg': 'lock not found (in range? right serial number?)', 'at': NOW() - 5400},
]

SCHEMA = {
    'settings': [
        {'key': 'scan_s', 'label': 'Scan time', 'type': 'number', 'help': 'How long to look for a lock whose address is not known yet.', 'min': 2, 'max': 30, 'unit': 's'},
        {'key': 'conn_s', 'label': 'Connect timeout', 'type': 'number', 'help': 'Give up connecting after this long.', 'min': 3, 'max': 30, 'unit': 's'},
        {'key': 'battery_h', 'label': 'Battery check', 'type': 'number', 'help': "Read every lock's battery this often when idle (0 = never).", 'min': 0, 'max': 168, 'unit': 'h'}],
    'collection': {
        'key': 'locks', 'title': 'Locks', 'item': 'lock', 'max': 10, 'entity_prefix': 'yeelock.',
        'fields': [
            {'key': 'name', 'label': 'Name', 'type': 'text', 'required': True, 'max': 40, 'placeholder': 'Front drawer'},
            {'key': 'id', 'label': 'ID', 'type': 'slug', 'max': 20, 'create_only': True, 'help': 'Part of the entity id yeelock.<id>. Leave empty to derive it from the name.'},
            {'key': 'sn', 'label': 'Serial number', 'type': 'text', 'required': True, 'max': 20, 'pattern': '^(EL_)?[A-Za-z0-9]{4,20}$', 'help': "As on the lock's label, or the BLE name EL_<SN> without EL_."},
            {'key': 'key', 'label': 'BLE sign key', 'type': 'secret', 'required': True, 'max': 100, 'pattern': '^[0-9A-Fa-f :-]{16,100}$', 'help': 'ble_sign_key in hex (8-32 bytes), from yeehack fetch. Leave empty to keep the stored key.'}],
        'discover': {'label': 'Scan for locks', 'hint': 'Nearby Yeelocks (EL_...) appear here; pick one to fill the serial number.'},
        'check': {'call': 'check', 'label': 'Check', 'hint': 'Connects, reads the battery and sends only a time sync: never unlocks.'},
        'import': {'call': 'cloud', 'label': 'Import from my Yeelock account',
                   'help': 'The gateway asks the Yeelock cloud (api.yeeloc.com, verified HTTPS) once for your locks and their sign keys. Your password is used for this one request and never stored. Adding a lock by hand (S/N + key) works without it.',
                   'fields': [
                       {'key': 'zone', 'label': 'Country code', 'type': 'text', 'required': True, 'max': 4, 'pattern': '^[0-9]{1,4}$', 'placeholder': '420', 'help': "Your phone's country calling code without +."},
                       {'key': 'username', 'label': 'Phone number', 'type': 'text', 'required': True, 'max': 64, 'placeholder': '123456789', 'help': 'Without the country code.'},
                       {'key': 'password', 'label': 'Yeelock password', 'type': 'password', 'required': True, 'max': 128}]}},
}
FOUND = [
    {'sn': 'TEST0001', 'label': 'EL_TEST0001', 'detail': '-61 dBm', 'rssi': -61, 'known': True, 'known_as': 'Front drawer'},
    {'sn': 'TEST0004', 'label': 'EL_TEST0004', 'detail': '-58 dBm', 'rssi': -58, 'known': False, 'in_account': 'Bedside table'},
    {'sn': 'TEST0005', 'label': 'EL_TEST0005', 'detail': '-83 dBm', 'rssi': -83, 'known': False},
]
CLOUD = [
    {'sn': 'TEST0004', 'name': 'Bedside table', 'key': 'set (..9c)', 'has_key': True, 'known': False, 'in_range': True, 'rssi': -58},
    {'sn': 'TEST0006', 'name': 'Office desk', 'key': 'set (..e2)', 'has_key': True, 'known': False, 'in_range': False},
    {'sn': 'TEST0001', 'name': 'Front drawer', 'key': 'set (..3f)', 'has_key': True, 'known': True, 'in_range': True, 'rssi': -61},
]
LOG = ['     2.1 I boot: ZIGMon Gateway 1.0.2 on esp32s3 (PSRAM found)', '     2.4 I cert: certificate loaded',
       '     2.9 I modules: yeelock 1.0.0 started', '     3.0 I ble: NimBLE ready', '     4.8 I wifi: connected to "Home Wi-Fi", IP 192.168.1.50, RSSI -58 dBm',
       '     4.9 I mdns: zigmon-gw-d4e5f6.local', '    12.3 I auth: web login', '   340.2 I job: j5d6e7f8 yeelock.front open: ok - opened, locked again',
       '   902.7 W job: j1a2b3c4 yeelock.cabinet check: FAILED - reachable, but the sign key is WRONG (TX_SIGN_INVALID)',
       '   950.0 E yeelock: lock garage not found']


LED_MOD = {'id': 'led', 'name': 'Status LED', 'version': '1.0.0', 'icon': 'bolt',
           'overview': {'text': 'Off, GPIO 48', 'level': 'info'}}
COLOURS = ['off', 'white', 'red', 'green', 'blue', 'yellow', 'cyan', 'magenta', 'orange']
LED2 = {'pin': 2 if MODE == 'led2' else -1, 'low': False, 'mode': 'status' if MODE == 'led2' else 'off'}
LED = {'mode': 'manual' if MODE == 'led2' else 'off', 'color': 'cyan' if MODE == 'led2' else 'white', 'brightness': 48 if MODE == 'led2' else 32, 'pin': 48}
FIND = {'start': 0.0, 'stopped': True, 'step': 2.0}   # step: seconds per GPIO (the screenshots shorten it)
FIND_PINS = [1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47]
LED_ENTS = [
    {'id': 'led.status', 'module': 'led', 'type': 'switch', 'name': 'Status LED', 'actions': ['on', 'off'],
     'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'string'}, {'key': 'color', 'label': 'Colour', 'type': 'string'},
               {'key': 'brightness', 'label': 'Brightness', 'type': 'number'}, {'key': 'pin', 'label': 'GPIO', 'type': 'number'},
               {'key': 'identify', 'label': 'Identify', 'type': 'number', 'unit': 's'}]},
    {'id': 'led.mode', 'module': 'led', 'type': 'select', 'name': 'LED mode', 'actions': ['set'], 'options': ['off', 'status', 'manual']},
    {'id': 'led.color', 'module': 'led', 'type': 'select', 'name': 'LED colour', 'actions': ['set'], 'options': COLOURS},
    {'id': 'led.brightness', 'module': 'led', 'type': 'number', 'name': 'LED brightness', 'actions': ['set'], 'min': 1, 'max': 255, 'step': 1},
    {'id': 'led.red', 'module': 'led', 'type': 'switch', 'name': 'Second LED', 'actions': ['on', 'off'],
     'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'string'}, {'key': 'pin', 'label': 'GPIO', 'type': 'number'},
               {'key': 'active_low', 'label': 'Active low', 'type': 'bool'}]},
    {'id': 'led.red_mode', 'module': 'led', 'type': 'select', 'name': 'Second LED mode', 'actions': ['set'], 'options': ['off', 'on', 'status', 'identify']}]
IDENT = {'until': 0}


def led_states():
    ok, ok2 = LED['pin'] >= 0, LED2['pin'] >= 0
    return {
        'led.status': {'available': ok, 'value': 'off' if LED['mode'] == 'off' else 'on', 'busy': False, 'last': None,
                       'attrs': {'mode': LED['mode'], 'color': LED['color'], 'brightness': LED['brightness'], 'pin': LED['pin'],
                                 'identify': max(0, IDENT['until'] - NOW())}},
        'led.mode': {'available': ok, 'value': LED['mode'], 'busy': False, 'last': None},
        'led.color': {'available': ok, 'value': LED['color'] if LED['mode'] == 'manual' else 'off', 'busy': False, 'last': None},
        'led.brightness': {'available': ok, 'value': LED['brightness'], 'busy': False, 'last': None},
        'led.red': {'available': ok2, 'value': 'off' if LED2['mode'] == 'off' else 'on', 'busy': False, 'last': None,
                    'attrs': {'mode': LED2['mode'], 'pin': LED2['pin'], 'active_low': LED2['low']}},
        'led.red_mode': {'available': ok2, 'value': LED2['mode'], 'busy': False, 'last': None}}


def led_command(eid, action, args):
    v = (args or {}).get('value')
    if eid == 'led.status':
        LED['mode'] = 'manual' if action == 'on' else 'off'
    elif eid == 'led.mode':
        LED['mode'] = v
    elif eid == 'led.color':
        if v == 'off':
            LED['mode'] = 'off'
        else:
            LED['color'], LED['mode'] = v, 'manual'
    elif eid == 'led.brightness':
        LED['brightness'] = int(v)
    elif eid == 'led.red':
        LED2['mode'] = 'on' if action == 'on' else 'off'
    elif eid == 'led.red_mode':
        LED2['mode'] = v
    elif eid in DEMO_STATES:
        DEMO_STATES[eid]['value'] = v if v is not None else action


def find_state():
    i = int((time.time() - FIND['start']) / FIND['step']) if not FIND['stopped'] else -1
    if i >= len(FIND_PINS):
        i = -1
    left = max(0, int((FIND['start'] + FIND['step'] * len(FIND_PINS) - time.time()) * 1000)) if i >= 0 else 0
    return {'running': i >= 0, 'pin': FIND_PINS[i] if i >= 0 else -1, 'index': i, 'count': len(FIND_PINS),
            'step_ms': 2000, 'left_ms': left, 'pins': FIND_PINS}


# "generic": a demo module whose entities use the generic cards (switch, select, number, sensor)
DEMO_MOD = {'id': 'demo', 'name': 'Demo relays', 'version': '0.1.0', 'icon': 'switch', 'overview': {'text': '2 outputs', 'level': 'ok'}}
DEMO_ENTS = [
    {'id': 'demo.pump', 'module': 'demo', 'type': 'switch', 'name': 'Garden pump', 'actions': ['on', 'off']},
    {'id': 'demo.fan', 'module': 'demo', 'type': 'select', 'name': 'Fan speed', 'actions': ['set'], 'options': ['off', 'low', 'high']},
    {'id': 'demo.scene', 'module': 'demo', 'type': 'select', 'name': 'Scene', 'actions': ['set'],
     'options': [{'value': 'day', 'label': 'Day'}, {'value': 'evening', 'label': 'Evening'}, {'value': 'night', 'label': 'Night'},
                 {'value': 'away', 'label': 'Away'}, {'value': 'party', 'label': 'Party lights'}]},
    {'id': 'demo.level', 'module': 'demo', 'type': 'number', 'name': 'Dimmer', 'actions': ['set'], 'min': 0, 'max': 100, 'step': 5},
    {'id': 'demo.temp', 'module': 'demo', 'type': 'sensor', 'name': 'Water temperature', 'actions': []}]
DEMO_STATES = {
    'demo.pump': {'available': True, 'value': 'on', 'busy': False, 'last': None},
    'demo.fan': {'available': True, 'value': 'low', 'busy': False, 'last': None},
    'demo.scene': {'available': True, 'value': 'evening', 'busy': False, 'last': None},
    'demo.level': {'available': True, 'value': 40, 'busy': False, 'last': None},
    'demo.temp': {'available': True, 'value': '18.5 °C', 'busy': False, 'last': None}}
LED_SCHEMA = {'settings': [
    {'key': 'pin', 'label': 'GPIO', 'type': 'number', 'min': -1, 'max': 48,
     'help': "The LED's data pin: 48 on the ESP32-S3-DevKitC-1 and most N16R8 boards, 38 on some revisions and clones. -1 = no LED."},
    {'key': 'mode', 'label': 'Mode', 'type': 'select', 'options': [{'value': 'off', 'label': 'Off'}, {'value': 'status', 'label': 'Status'},
                                                                   {'value': 'manual', 'label': 'Manual'}]},
    {'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'min': 1, 'max': 255},
    {'key': 'color', 'label': 'Manual colour', 'type': 'select', 'options': [{'value': c, 'label': c} for c in COLOURS[1:]]},
    {'key': 'test', 'label': 'Test colour', 'type': 'select', 'help': 'Shown for 3 s when you save, to check the pin. If nothing lights, try GPIO 38 (or 48).',
     'options': [{'value': '', 'label': '(none)'}] + [{'value': c, 'label': c} for c in COLOURS[1:]]},
    {'key': 'pin2', 'label': 'Second LED GPIO', 'type': 'number', 'min': -1, 'max': 48,
     'help': 'A plain (single-colour) LED on a GPIO, -1 = none. On most ESP32-S3 N16R8 boards the red LED is the power LED and no GPIO switches it.'},
    {'key': 'pin2_active_low', 'label': 'Second LED is active low', 'type': 'bool'},
    {'key': 'mode2', 'label': 'Second LED mode', 'type': 'select', 'options': [{'value': 'off', 'label': 'Off'}, {'value': 'on', 'label': 'On'},
                                                                               {'value': 'status', 'label': 'Status'}, {'value': 'identify', 'label': 'Identify'}]}]}


def pend():
    left = max(0, PENDING['until'] - NOW())
    if PENDING['until'] and not left:
        PENDING['until'], PENDING['outcome'] = 0, 'kept'
    return {'active': left > 0, 'left': left, 'timeout': 60, 'outcome': PENDING['outcome'], 'source': 'web UI'}


def overview():
    n = len(LOCKS)
    return {'text': '%d locks, wrong sign key' % n if n else 'No locks yet', 'level': 'crit' if n else 'info', 'count': n}


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def send(self, code, body, ctype='application/json'):
        b = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(b)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Security-Policy', CSP)
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        p = self.path.split('?')[0]
        if not p.startswith('/api/'):
            f = WEB / ('index.html' if p == '/' else p.lstrip('/'))
            if f.is_file() and WEB in f.resolve().parents:
                t = {'.html': 'text/html; charset=utf-8', '.js': 'application/javascript', '.css': 'text/css', '.svg': 'image/svg+xml'}[f.suffix]
                return self.send(200, f.read_bytes(), t)
            return self.send(404, b'nope', 'text/plain')
        return self.api(p[4:], None)

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = json.loads(self.rfile.read(n) or b'{}')
        return self.api(self.path[4:].split('?')[0], body)

    def api(self, p, body):
        if p == '/session':
            return self.send(200, {'ok': True, 'v': 1, 'password_set': MODE != 'setup', 'setup_open': True, 'setup_left': 540,
                                   'logged_in': MODE not in ('login', 'setup'), 'csrf': 'c' * 32, 'lockout': 0,
                                   'name': 'Hall gateway', 'fw': '1.0.2', 'fmt': {'date': TIME['date'], 'h12': TIME['h12'], 'tz_off': TZ_OFF}})
        if p in ('/login', '/setup'):
            return self.send(200, {'ok': True, 'csrf': 'c' * 32})
        if p == '/modules':
            return self.send(200, {'ok': True, 'modules': [{'id': 'yeelock', 'name': 'Yeelock locks', 'version': '1.0.0', 'icon': 'lock', 'overview': overview()}, LED_MOD]
                                   + ([DEMO_MOD] if MODE == 'generic' else [])})
        if p == '/overview':
            return self.send(200, {'ok': True, 'gateway': {'name': 'Hall gateway', 'id': 'a1b2c3d4e5f6', 'fw': '1.0.2', 'model': 'esp32s3', 'uptime': 93784, 'heap': 187392, 'psram': True},
                                   'wifi': {'configured': True, 'ssid': 'Home Wi-Fi', 'connected': True, 'ip': '192.168.1.50', 'rssi': -58, 'hostname': 'zigmon-gw-d4e5f6', 'dhcp': True},
                                   'time': {'set': True, 'now': NOW()}, 'zigmon': {'paired': MODE != 'pairing', 'name': 'ZIGMon (home)'},
                                   'modules': [{'id': 'yeelock', 'name': 'Yeelock locks', 'version': '1.0.0', 'icon': 'lock', 'overview': overview()}, LED_MOD]
                                   + ([DEMO_MOD] if MODE == 'generic' else []),
                                   'jobs': JOBS if LOCKS else []})
        if p == '/state':
            ents = {k: v for k, v in STATES.items() if any(l['entity'] == k for l in LOCKS)}
            ents.update(led_states())
            ents.update(DEMO_STATES)
            return self.send(200, {'ok': True, 'seq': 42, 'entities': ents, 'jobs': JOBS})
        if p == '/command' and body is not None:
            led_command(body.get('entity', ''), body.get('action', ''), body.get('args'))
            return self.send(202, {'ok': True, 'job': 'jdeadbeef'})
        if p == '/system/identify' and body is not None:
            IDENT['until'] = NOW() + int(body.get('seconds', 10))
            return self.send(200, {'ok': True, 'seconds': int(body.get('seconds', 10))})
        if p == '/m/demo':
            return self.send(200, {'ok': True, 'module': {k: DEMO_MOD[k] for k in ('id', 'name', 'version', 'icon')}, 'schema': {'settings': []},
                                   'settings': {}, 'items': [], 'entities': DEMO_ENTS, 'states': DEMO_STATES, 'discover': {}})
        if p == '/m/led/settings' and body is not None:
            if 'pin2' in body:
                if body['pin2'] in (0, 3, 19, 20, 43, 44, 45, 46) or 26 <= body['pin2'] <= 37:
                    return self.send(400, {'ok': False, 'error': 'pin2 %d: refused (strapping, flash/PSRAM, USB or console pin)' % body['pin2']})
                LED2['pin'] = int(body['pin2'])
            if 'pin2_active_low' in body:
                LED2['low'] = bool(body['pin2_active_low'])
            if 'mode2' in body:
                LED2['mode'] = body['mode2']
            for k in ('mode', 'color'):
                if body.get(k):
                    LED[k] = body[k]
            if 'brightness' in body:
                LED['brightness'] = int(body['brightness'])
            if 'pin' in body:
                LED['pin'] = int(body['pin'])
            return self.send(200, {'ok': True})
        if p == '/m/led/x/find':
            if body is not None:
                FIND['stopped'] = bool(body.get('stop'))
                FIND['start'] = time.time()
                FIND['step'] = float(body.get('step') or 2.0)
            return self.send(200, {'ok': True, **find_state()})
        if p == '/m/led/x/test2':
            return self.send(200, {'ok': True, 'seconds': 3})
        if p == '/m/yeelock':
            return self.send(200, {'ok': True, 'module': {'id': 'yeelock', 'name': 'Yeelock locks', 'version': '1.0.0', 'icon': 'lock'},
                                   'schema': SCHEMA, 'settings': {'scan_s': 5, 'conn_s': 10, 'battery_h': 12}, 'items': LOCKS,
                                   'entities': [entity(l) for l in LOCKS], 'states': {l['entity']: STATES[l['entity']] for l in LOCKS},
                                   'discover': {'running': False, 'at': 0, 'results': []}})
        if p == '/m/led':
            return self.send(200, {'ok': True, 'module': {k: LED_MOD[k] for k in ('id', 'name', 'version', 'icon')},
                                   'schema': LED_SCHEMA, 'settings': {'pin': LED['pin'], 'mode': LED['mode'], 'brightness': LED['brightness'], 'color': LED['color'],
                                                                      'test': '', 'pin2': LED2['pin'], 'pin2_active_low': LED2['low'], 'mode2': LED2['mode']},
                                   'items': [], 'entities': LED_ENTS, 'states': led_states(), 'discover': {}})
        if p == '/m/yeelock/discover':
            return self.send(200, {'ok': True, 'running': False, 'at': NOW(), 'results': FOUND})
        if p == '/m/yeelock/x/cloud':
            return self.send(200 if body is None else 202, {'ok': True, 'running': False, 'age': 3, 'keep': 600, 'results': CLOUD})
        if p == '/wifi':
            if body is not None:
                PENDING['until'] = NOW() + 60
                return self.send(200, {'ok': True, 'pending': pend()})
            return self.send(200, {'ok': True, 'configured': True, 'ssid': 'Home Wi-Fi', 'connected': True, 'ip': '192.168.1.50', 'rssi': -58,
                                   'hostname': 'zigmon-gw-d4e5f6', 'dhcp': True, 'password': 'set (..42)', 'pending': pend(),
                                   'static': {'ip': '0.0.0.0', 'mask': '0.0.0.0', 'gw': '0.0.0.0', 'dns': '0.0.0.0'}})
        if p == '/wifi/scan':
            return self.send(200, {'ok': True, 'running': False, 'networks': [
                {'ssid': 'Home Wi-Fi', 'rssi': -58, 'secure': True, 'ch': 6}, {'ssid': 'Home Wi-Fi 5G-less IoT', 'rssi': -63, 'secure': True, 'ch': 11},
                {'ssid': 'Neighbour', 'rssi': -81, 'secure': True, 'ch': 1}, {'ssid': 'Cafe guest', 'rssi': -88, 'secure': False, 'ch': 3}]})
        fp = 'ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89'.upper()
        if p.startswith('/zigmon'):
            active = MODE == 'pairing'
            return self.send(200, {'ok': True, 'paired': not active, 'zigmon': 'ZIGMon (home)', 'fingerprint': fp.replace(':', '').lower(), 'fingerprint_pretty': fp,
                                   'id': 'a1b2c3d4e5f6', 'ip': '192.168.1.50', 'hostname': 'zigmon-gw-d4e5f6',
                                   'pairing': {'active': active, 'code': '482913', 'expires_in': 512, 'locked_for': 0} if active else {'active': False, 'locked_for': 0}})
        if p == '/system':
            return self.send(200, {'ok': True, 'fw': '1.0.2', 'model': 'esp32s3', 'cores': 2, 'revision': 2, 'flash': 16777216, 'psram': 8388608,
                                   'heap': 187392, 'heap_min': 151000, 'uptime': 93784, 'hostname': 'zigmon-gw-d4e5f6', 'name': 'Hall gateway', 'id': 'a1b2c3d4e5f6',
                                   'fingerprint': fp.replace(':', '').lower(), 'fingerprint_pretty': fp, 'time_set': True, 'now': NOW(), 'log_level': 'info',
                                   'sdk': 'v5.3.2', 'log': LOG, 'identify': True, 'mem': MEM})
        if p == '/net':
            if body is not None:
                changed = any(body.get(k) != NET.get(k) for k in ('mode', 'ip', 'mask', 'gw', 'dns_mode', 'dns1', 'dns2', 'tx_power') if k in body)
                NET.update(body)
                if changed:
                    PENDING['until'] = NOW() + 60
                return self.send(200, {'ok': True, 'pending': pend()})
            st = {'connected': True, 'ssid': 'Home Wi-Fi', 'hostname': NET['hostname'], 'mac': 'A1:B2:C3:D4:E5:F6', 'ip': '192.168.1.50',
                  'mask': '255.255.255.0', 'gw': '192.168.1.1', 'dns1': NET['dns1'] if NET['dns_mode'] == 'manual' else '192.168.1.1',
                  'dns2': NET['dns2'] if NET['dns_mode'] == 'manual' else '', 'rssi': -58, 'channel': 6, 'bssid': '3C:84:6A:12:34:56',
                  'tx_dbm': 19.5, 'sleep': True}
            return self.send(200, {'ok': True, 'settings': NET, 'status': st, 'pending': pend(), 'test': TEST,
                                   'tx_steps': ['19.5', '19', '18.5', '17', '15', '13', '11', '8.5', '7', '5', '2'],
                                   'sleep_forced': True, 'redirect_running': NET['http_redirect']})
        if p == '/net/test':
            if body is not None:
                k = body.get('kind', 'dns')
                ok, summ, det = RESULTS.get(k, RESULTS['dns'])
                tgt = body.get('url') or (body.get('host', '') + (':' + body['port'] if body.get('port') else '')) or ('the router' if k == 'ping' else 'pool.ntp.org')
                TEST.clear()
                TEST.update({'running': True, 'kind': k, 'target': tgt, 'elapsed': 0, 'seq': 4, '_done': time.time() + 1.2,
                             '_r': {'ok': ok, 'summary': summ, 'details': det, 'ms': 184}})
                return self.send(202, {'ok': True, **{a: b for a, b in TEST.items() if not a.startswith('_')}})
            if TEST.get('running') and time.time() >= TEST['_done']:
                TEST.update(TEST.pop('_r'))
                TEST['running'] = False
                TEST['age'] = 0
                TEST.pop('_done', None)
            elif TEST.get('running'):
                TEST['elapsed'] = int((1.2 - (TEST['_done'] - time.time())) * 1000)
            return self.send(200, {'ok': True, **{a: b for a, b in TEST.items() if not a.startswith('_')}})
        if p == '/time':
            if body is not None:
                for k in ('ntp', 'ntp_interval', 'date', 'h12'):
                    if k in body:
                        TIME[k] = body[k]
                if 'tz' in body:
                    hit = [z for z in ZONES if z[0] == body['tz']]
                    TIME['tz'], TIME['tz_name'] = (hit[0][1], hit[0][0]) if hit else (body['tz'], '')
            return self.send(200, {'ok': True, 'settings': TIME, 'now': NOW(), 'set': True, 'local': '', 'tz_off': TZ_OFF,
                                   'last_sync': NOW() - 1260, 'syncs': 23, 'zones': ZONES})
        if body is not None:
            return self.send(200 if '/x/check' not in p and p != '/command' else 202, {'ok': True, 'job': 'jdeadbeef', 'added': 1, 'id': 'new'})
        return self.send(404, {'ok': False, 'error': 'not found'})


if __name__ == '__main__':
    print('web UI mock on http://127.0.0.1:%d (%s)' % (PORT, MODE), flush=True)
    ThreadingHTTPServer(('127.0.0.1', PORT), H).serve_forever()
