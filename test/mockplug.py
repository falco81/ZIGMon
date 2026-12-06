"""A Shelly Plug M Gen3 lookalike: /rpc with SHA-256 digest auth, a switch, counters."""
import json, hashlib, os, random, secrets, re, socket, sys, time, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PASSWORD = sys.argv[2] if len(sys.argv) > 2 else ''
MQTTCFG = {'enable': False, 'client_id': 'shellyplugsg3-48f6eeb664cc'}
STATE = {'output': False, 'apower': 0.0, 'voltage': 231.4, 'current': 0.0, 'pf': 1.0, 'freq': 50.0,
         'aenergy': {'total': 1234.567, 'by_minute': [0, 0, 0], 'minute_ts': 1}, 'temperature': {'tC': 41.2, 'tF': 106.2},
         'counts': {'on_time': 3600, 'switch_on': 12, 'on_above_thr': 100}}
CALLS = []
CONF = {'switch': {'name': None, 'auto_off': False, 'auto_off_delay': 60.0, 'power_limit': 2800, 'initial_state': 'restore_last'},
        'ble': {'enable': False, 'rpc': {'enable': False}}, 'matter': {'enable': True}}
NONCE = secrets.token_hex(8)

def ok_digest(header, method):
    if not PASSWORD: return True
    if not header.startswith('Digest '): return False
    f = dict(re.findall(r'(\w+)="?([^",]+)"?', header))
    h = lambda t: hashlib.sha256(t.encode()).hexdigest()
    ha1 = h('admin:%s:%s' % (f.get('realm'), PASSWORD)); ha2 = h('%s:%s' % (method, f.get('uri')))
    return f.get('response') == h('%s:%s:%s:%s:auth:%s' % (ha1, f.get('nonce'), f.get('nc'), f.get('cnonce'), ha2))

CHANNELS = int(sys.argv[3]) if len(sys.argv) > 3 else 1   # sockets on this box (argv[2] is the password)
# (5.62) each socket of a box its own relay; channel 0 is STATE itself, as it always was
CH = {0: STATE}
for _n in range(1, CHANNELS):
    CH[_n] = json.loads(json.dumps(STATE))
# (5.62) optional, from the environment (nothing changes without them):
#   MOCKPLUG_LATENCY_MS "100-200" - every answer takes that long (a busy ESP32 box over Wi-Fi);
#                                   requests in flight together overlap, as on a Gen2/Gen3 box
#   MOCKPLUG_NOTIFY     a UDP port on 127.0.0.1: every Switch.Set/Toggle is told there as it arrives,
#                       [monotonic time, method, params, this box's port]
#   MOCKPLUG_KEEPALIVE  "1": HTTP/1.1 keep-alive, as a Shelly answers
#   MOCKPLUG_CONNECT_MS "30-60": what a new connection costs before its first request is read (the
#                       handshake over Wi-Fi to a box in power save); a kept one pays nothing
_LAT = [float(x) for x in (os.environ.get('MOCKPLUG_LATENCY_MS') or '0').split('-')]
_NOTIFY = int(os.environ.get('MOCKPLUG_NOTIFY') or 0)
_CONNECT = [float(x) for x in (os.environ.get('MOCKPLUG_CONNECT_MS') or '0').split('-')]
_NOTIFY_SOCK = socket.socket(socket.AF_INET, socket.SOCK_DGRAM) if _NOTIFY else None
PORT_SELF = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 0
CALLS_AT = []              # (monotonic, method, params), for GET /calls_at
# (5.70) optional, from the environment (nothing changes without them):
#   MOCKPLUG_VER          the firmware it says it runs (1.7.1)
#   MOCKPLUG_SETMANY      "1": it knows Switch.SetMany and Switch.SetAll (firmware 2.2+)
#   MOCKPLUG_FAIL_RELAYS  "2" or "1,3": those relays refuse a Switch.SetMany as a box in overpower does
_VER = os.environ.get('MOCKPLUG_VER') or '1.7.1'
_SETMANY = os.environ.get('MOCKPLUG_SETMANY') == '1'
_FAILS = set(int(x) for x in (os.environ.get('MOCKPLUG_FAIL_RELAYS') or '').split(',') if x.strip())


def _told(m, p):
    CALLS_AT.append((time.monotonic(), m, p))
    if _NOTIFY_SOCK is not None and m in ('Switch.Set', 'Switch.Toggle', 'Switch.SetMany'):
        try:
            _NOTIFY_SOCK.sendto(json.dumps([time.monotonic(), m, p, PORT_SELF]).encode(), ('127.0.0.1', _NOTIFY))
        except OSError:
            pass


class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def setup(self):
        BaseHTTPRequestHandler.setup(self)
        if _CONNECT[0] > 0:
            time.sleep(random.uniform(_CONNECT[0], _CONNECT[-1]) / 1000.0)
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get('Content-Length') or 0)) or b'{}')
        if PASSWORD and not ok_digest(self.headers.get('Authorization', ''), 'POST'):
            self.send_response(401)
            self.send_header('WWW-Authenticate', 'Digest qop="auth", realm="shellyplugsg3-aabbcc", nonce="%s", algorithm=SHA-256' % NONCE)
            self.end_headers(); return
        m, p = body.get('method'), body.get('params') or {}
        CALLS.append((m, p))
        _told(m, p)
        if _LAT[0] > 0:
            time.sleep(random.uniform(_LAT[0], _LAT[-1]) / 1000.0)
        cs = CH.get(int(p.get('id') or 0), STATE)
        if m == 'Switch.GetStatus': r = dict(cs, id=int(p.get('id') or 0))
        elif m == 'Shelly.GetStatus':
            # a box may carry several sockets; CHANNELS says how many, so a
            # four-socket box can be tested the way a real one behaves
            r = {'switch:%d' % n: dict(CH[n], id=n) for n in range(CHANNELS)}
            r.update({'temperature:0': {'id': 0, 'tC': 22.5, 'tF': 72.5}, 'humidity:0': {'id': 0, 'rh': 48.0}, 'devicepower:0': {'id': 0, 'battery': {'V': 2.95, 'percent': 88}, 'external': {'present': False}}, 'wifi': {'rssi': -58, 'sta_ip': '172.16.16.12', 'ssid': 'iot'}, 'sys': {'uptime': 4242, 'ram_free': 100000}, 'cloud': {'connected': False}, 'mqtt': {'connected': True}})
        elif m == 'Shelly.ListMethods': r = {'methods': (['Switch.SetMany', 'Switch.SetAll'] if _SETMANY else []) + ['Shelly.GetStatus','Shelly.GetConfig','Shelly.GetDeviceInfo','Shelly.ListMethods','Shelly.Reboot','Switch.GetStatus','Switch.GetConfig','Switch.SetConfig','Switch.Set','Switch.Toggle','Switch.ResetCounters','BLE.GetConfig','BLE.SetConfig','BLE.GetStatus','Matter.GetConfig','Matter.SetConfig','Matter.GetStatus','Sys.GetStatus','Sys.GetConfig','Wifi.GetStatus','Wifi.GetConfig','Cloud.GetStatus','MQTT.GetStatus','Webhook.List']}
        elif m == 'MQTT.SetConfig':
            cfgin = (p.get('config') or {})
            # a real Shelly keeps the old client id while MQTT is enabled
            if 'client_id' in cfgin and (MQTTCFG.get('enable') and cfgin.get('enable', True)):
                cfgin = dict(cfgin); cfgin.pop('client_id')
            MQTTCFG.update(cfgin); r = {'restart_required': True}
        elif m == 'MQTT.GetConfig': r = dict(MQTTCFG)
        elif m == 'Shelly.Reboot': r = {}
        elif m == 'Shelly.GetConfig': r = {'switch:0': CONF['switch'], 'ble': CONF['ble'], 'matter': CONF['matter'], 'sys': {'device': {'name': 'Lednice'}}}
        elif m == 'Switch.GetConfig': r = dict(CONF['switch'], id=0)
        elif m == 'Switch.SetConfig':
            for k, v in (p.get('config') or {}).items():
                if k in CONF['switch']: CONF['switch'][k] = v
            r = {'restart_required': False}
        elif m == 'BLE.GetConfig': r = CONF['ble']
        elif m == 'BLE.SetConfig':
            c = p.get('config') or {}
            if 'enable' in c: CONF['ble']['enable'] = c['enable']
            if 'rpc' in c: CONF['ble']['rpc']['enable'] = c['rpc'].get('enable', CONF['ble']['rpc']['enable'])
            r = {'restart_required': True}
        elif m == 'BLE.GetStatus': r = {}
        elif m == 'Matter.GetConfig': r = CONF['matter']
        elif m == 'Matter.SetConfig': CONF['matter']['enable'] = (p.get('config') or {}).get('enable', CONF['matter']['enable']); r = {'restart_required': True}
        elif m == 'Matter.GetStatus': r = {'commissionable': True, 'num_fabrics': 0, 'setup_code': '3497-011-2332', 'qr_code': 'MT:XYZ'}
        elif m == 'Sys.GetStatus': r = {'uptime': 4242, 'ram_free': 100000, 'mac': 'AABBCC'}
        elif m == 'Wifi.GetStatus': r = {'sta_ip': '172.16.16.12', 'rssi': -58, 'ssid': 'iot'}
        elif m == 'Cloud.GetStatus': r = {'connected': False}
        elif m == 'MQTT.GetStatus': r = {'connected': True}
        elif m == 'Switch.Toggle':
            cs['output'] = not cs['output']; cs['apower'] = 85.2 if cs['output'] else 0.0; r = {'was_on': not cs['output']}
        elif m == 'Shelly.Reboot': r = {}
        elif m == 'Shelly.GetDeviceInfo': r = {'id': 'shellyplugsg3-aabbcc', 'model': 'S3PL-00112EU', 'app': 'PlugSG3', 'ver': _VER, 'gen': 3, 'name': 'Plug-TST'}
        elif m == 'Switch.SetMany' and _SETMANY:
            res = []
            for i in p.get('ids') or []:
                if i not in CH:
                    res.append({'code': -105, 'message': 'id %d not found' % i})
                elif i in _FAILS:
                    res.append({'code': -109, 'message': 'Precondition failed: Overpower condition present!'})
                else:
                    CH[i]['output'] = bool(p.get('on')); CH[i]['apower'] = 85.2 if CH[i]['output'] else 0.0
                    res.append(None)
            r = {'results': res}
        elif m == 'Switch.Set':
            was = cs['output']; cs['output'] = bool(p.get('on')); cs['apower'] = 85.2 if cs['output'] else 0.0
            r = {'was_on': was}
        elif m == 'Switch.ResetCounters':
            for t in p.get('type') or ['aenergy', 'on_time', 'switch_on', 'on_above_thr']:
                if t == 'aenergy': STATE['aenergy']['total'] = 0; STATE['aenergy']['total_rst_ts'] = int(time.time())
                elif t in STATE['counts']: STATE['counts'][t] = 0
            r = {}
        else:
            r = None
        out = json.dumps({'id': body.get('id'), 'src': 'shellyplugsg3-aabbcc', 'result': r} if r is not None else {'id': 1, 'error': {'code': 404, 'message': 'no such method'}}).encode()
        self.send_response(200); self.send_header('Content-Type', 'application/json'); self.send_header('Content-Length', str(len(out))); self.end_headers(); self.wfile.write(out)
    def do_GET(self):
        out = json.dumps(CALLS_AT if self.path.startswith('/calls_at') else CALLS).encode(); self.send_response(200); self.send_header('Content-Length', str(len(out))); self.end_headers(); self.wfile.write(out)

if os.environ.get('MOCKPLUG_KEEPALIVE') == '1':
    H.protocol_version = 'HTTP/1.1'
ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
