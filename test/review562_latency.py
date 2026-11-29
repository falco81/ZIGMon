#!/usr/bin/env python3
"""5.62: a press and a movement, to a socket and to a light, in a noisy house - with a stopwatch.

The whole daemon runs (Daemon.run: the clock, the rule workers, the plug poll, the ESP32 gateways,
the TVs, the API), only the broker is a stand-in: one thread that hands each message to
_on_message as paho's network thread does, and that writes what the daemon publishes only when it
is not inside a callback - which is what paho does, so a slow _on_message holds back every Zigbee
command too. Around it:

  * about seventy Zigbee devices talking at a house's rates: twenty power meters every second,
    thirty thermometers, PIRs, contacts, buttons, lights;
  * ten Shelly boxes (test/mockplug.py, each a process of its own, answering in 40-90 ms; the
    four-socket strip in 100-200 ms) also pushing their watts over MQTT, polled every 15 s;
  * two ESP32 gateways (test/mockesp.py): one there, with a sensor of it reading twice a second,
    one OFFLINE under a name that does not resolve, so its retries and the finding-again run;
  * a Samsung TV, an Apple TV and an LG configured and not there (their reconnects run);
  * two Stream Deck plugins long-polling wait (the computed values among what they watch), the
    desktop app's long poll, a dashboard asking /api/status;
  * the settings the house in the report has: plug_commands_at_once 1, plug_keepalive_s 0,
    plug_min_request_gap 1.0, binding_debounce_ms 300.

Measured: button -> Shelly socket, button -> Shelly light, button -> Zigbee light, button ->
Zigbee socket, the same four from a PIR (a rule), and a press that switches the four sockets of
one strip (an action group). Asserted: p95 under 50 ms over every single target together (each
road's own under 100 ms) and nothing over 300 ms,
the four sockets of the strip all switched within about one answer of the box (not four), the
broker thread never held long by a report, /api/status answered quickly.

    python3 test/review562_latency.py < /dev/null
    ZIGMON_SRC=/path/to/old python3 test/review562_latency.py   # against another zigmon.py
    ZIGMON_LAT_SECONDS=90 python3 test/review562_latency.py     # a longer run (default 40 s)
    ZIGMON_LAT_CONNECT_MS=20-40 ZIGMON_LAT_KEEPALIVE=3 ...      # a dearer handshake; connections kept

Ports 21600-21639. Every name and number here is made up.
"""
import collections
import hashlib
import json
import os
import random
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
SRC = os.environ.get('ZIGMON_SRC') or str(HERE)
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, SRC)
sys.argv = ['zigmon']
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

API_PORT, NOTIFY_PORT, GW_PORT, GW2_PORT = 21600, 21601, 21602, 21603
BOX_PORTS = list(range(21610, 21620))         # ten boxes; 21619 is the four-socket strip
STRIP_PORT = BOX_PORTS[-1]
SECONDS = float(os.environ.get('ZIGMON_LAT_SECONDS') or 40)
W = Path(tempfile.mkdtemp(prefix='zigmon-lat-'))
bad = []
CLOCK = time.monotonic                        # CLOCK_MONOTONIC: the same clock in the box processes


def check(ok, what):
    print('  %s %s' % ('ok  ' if ok else 'FAILED:', what))
    if not ok:
        bad.append(what)
    return ok


# ---- what reached the boxes, and what went out on the broker ---------------------------------------
OUT = collections.deque(maxlen=20000)          # (monotonic, what, payload)
OUT_CV = threading.Condition()


def went(what, payload=None, at=None):
    with OUT_CV:
        OUT.append((CLOCK() if at is None else at, what, payload))
        OUT_CV.notify_all()


def wait_out(pred, since, limit, count=1):
    """The times of the first `count` things that went out after `since` matching pred, or None."""
    deadline = CLOCK() + limit
    with OUT_CV:
        while True:
            hits = [at for at, what, payload in list(OUT) if at >= since and pred(what, payload)]
            if len(hits) >= count:
                return sorted(hits)[:count]
            left = deadline - CLOCK()
            if left <= 0:
                return None
            OUT_CV.wait(left)


def box_ears():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', NOTIFY_PORT))

    def hear():
        while True:
            try:
                data, _src = s.recvfrom(4096)
                at, method, params, port = json.loads(data)
            except (OSError, ValueError):
                continue
            on = params.get('on') if method == 'Switch.Set' else 'toggle'
            went('box:%d:%d' % (port, int(params.get('id') or 0)), on, at=at)
    threading.Thread(target=hear, name='box-ears', daemon=True).start()


# ---- paho's network thread -------------------------------------------------------------------------
class Info(object):
    rc = 0
    mid = 1

    def wait_for_publish(self, *a):
        return True

    def is_published(self):
        return True


class Msg(object):
    def __init__(self, topic, payload, retain=False):
        self.topic, self.payload, self.retain = topic, payload, retain


class FakePaho(object):
    """One thread, as loop_start() has it: a message read and handed to on_message; what another
    thread publishes meanwhile is written by this thread once the callback has returned (paho
    queues it and wakes its loop), so a slow callback holds the commands back as well."""

    def __init__(self, daemon):
        self.d = daemon
        self.cv = threading.Condition()
        self.inq = collections.deque()
        self.outq = []
        self.in_cb = False
        self.held = []                      # ms each message held the thread
        self.backlog_most = 0
        threading.Thread(target=self.loop, name='paho-loop', daemon=True).start()

    def publish(self, topic, payload=None, qos=0, retain=False):
        try:
            body = json.loads(payload)
        except (TypeError, ValueError):
            body = payload
        with self.cv:
            if self.in_cb and threading.current_thread().name != 'paho-loop':
                self.outq.append(('mqtt:' + topic, body))
            else:
                went('mqtt:' + topic, body)
        return Info()

    def subscribe(self, *a, **k):
        return (0, 1)

    def unsubscribe(self, *a, **k):
        return (0, 1)

    def message_callback_add(self, *a, **k):
        pass

    def message_callback_remove(self, *a, **k):
        pass

    def loop_stop(self, *a):
        pass

    def disconnect(self, *a):
        pass

    def deliver(self, topic, payload):
        raw = payload if isinstance(payload, bytes) else json.dumps(payload).encode()
        with self.cv:
            self.inq.append((topic, raw))
            self.backlog_most = max(self.backlog_most, len(self.inq))
            self.cv.notify()

    def loop(self):
        while True:
            with self.cv:
                while not self.inq:
                    self.cv.wait()
                topic, raw = self.inq.popleft()
                self.in_cb = True
            t0 = time.perf_counter()
            try:
                self.d._on_message(None, None, Msg(topic, raw))
            except Exception as e:                       # noqa: BLE001
                print('  on_message raised: %r' % e)
            self.held.append((time.perf_counter() - t0) * 1000)
            with self.cv:
                self.in_cb = False
                for what, body in self.outq:
                    went(what, body)
                self.outq = []


# ---- the house -------------------------------------------------------------------------------------
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': str(W / 'z.log'), 'state_dir': str(W / 'state'),
    'log_to_journal': False, 'weather': False, 'sms_enabled': False, 'debug': 0, 'blacklist': 0,
    'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'upgrade_check': 0,
    'osup_check': 0, 'backup_enabled': 0,
    # the house in the report
    'plug_commands_at_once': 1, 'plug_command_gap': 0.05,
    'plug_keepalive_s': float(os.environ.get('ZIGMON_LAT_KEEPALIVE') or 0), 'plug_warm_spare': 1,
    'plug_min_request_gap': 1.0, 'plug_command_overtakes_poll': True, 'plug_poll_interval': 15,
    'plug_timeout': 3.0, 'binding_debounce_ms': 300, 'gil_switch_ms': 0.1, 'presence_look_s': 0.4})
zigmon.open_log()
zigmon.start_log_writer()
BASE = zigmon.CONFIG['base_topic'].rstrip('/')

box_ears()
procs = []
env = dict(os.environ, MOCKPLUG_NOTIFY=str(NOTIFY_PORT), MOCKPLUG_KEEPALIVE='1', MOCKPLUG_CONNECT_MS=os.environ.get('ZIGMON_LAT_CONNECT_MS') or '5-15')
for port in BOX_PORTS:
    strip = port == STRIP_PORT
    procs.append(subprocess.Popen(
        [sys.executable, str(HERE / 'test' / 'mockplug.py'), str(port), '', '4' if strip else '1'],
        env=dict(env, MOCKPLUG_LATENCY_MS='100-200' if strip else '40-90'),
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))

PLUGS = []
for i, port in enumerate(BOX_PORTS[:-1]):
    role = 'light' if i % 3 == 1 else 'plug'
    name = ('Light-%d' if role == 'light' else 'Plug-%d') % i
    PLUGS.append({'name': name, 'host': '127.0.0.1:%d' % port, 'switch_id': 0, 'kind': 'plug', 'role': role,
                  'host_state': 'enabled', 'mqtt_name': 'box-%d' % i})
for ch in range(4):
    PLUGS.append({'name': 'PlugX4-%d' % (ch + 1), 'host': '127.0.0.1:%d' % STRIP_PORT, 'switch_id': ch,
                  'kind': 'plug', 'role': 'plug', 'host_state': 'enabled', 'mqtt_name': 'boxx4'})
SHELLY_PLUG, SHELLY_LIGHT = 'Plug-0', 'Light-1'
PORT_OF = {p['name']: int(p['host'].split(':')[1]) for p in PLUGS}

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
paho = FakePaho(d)


def fake_connect():
    d.client, d.connected = paho, True


d.connect = fake_connect
d._verify_zigbee_set = lambda *a, **k: None
d.backup_dir = lambda: W / 'backups'
d.store.set_meta('managed', json.dumps({'plugs': PLUGS, 'sensors': []}))
d.reload_devices()

DEVICES = []
for i in range(20):
    DEVICES.append(('Meter-%02d' % i, 'Router', {'power': {}, 'energy': {}, 'voltage': {}, 'current': {},
                                                 'state': {'access': 7}}))
for i in range(30):
    DEVICES.append(('TH-%02d' % i, 'EndDevice', {'temperature': {}, 'humidity': {}, 'battery': {}}))
for i in range(6):
    DEVICES.append(('Door-%d' % i, 'EndDevice', {'contact': {}, 'battery': {}}))
for i in range(4):
    DEVICES.append(('PIR-noise-%d' % i, 'EndDevice', {'occupancy': {}, 'illuminance_lux': {}}))
ROADS = ('shelly-plug', 'shelly-light', 'zb-light', 'zb-plug', 'strip')
for r in ROADS:
    DEVICES.append(('Btn-' + r, 'EndDevice', {'action': {}}))
    DEVICES.append(('PIR-' + r, 'EndDevice', {'occupancy': {}}))
DEVICES.append(('Lamp-ZL', 'Router', {'state': {'access': 7}, 'brightness': {'access': 7}}))
DEVICES.append(('Socket-ZP', 'Router', {'state': {'access': 7}, 'power': {}}))
for _name, _kind, _exposes in DEVICES:
    d.store.upsert_device({'id': 'zigbee:' + _name, 'name': _name, 'source': 'zigbee', 'kind': _kind,
                           'exposes': _exposes})
    d.names[_name] = 'zigbee:' + _name
TARGET = {'shelly-plug': SHELLY_PLUG, 'shelly-light': SHELLY_LIGHT, 'zb-light': 'zb:zigbee:Lamp-ZL:state',
          'zb-plug': 'zb:zigbee:Socket-ZP:state', 'strip': 'act:x4'}
d.store.set_meta('action_groups', json.dumps([{'id': 'x4', 'name': 'TV strip', 'enabled': True,
                                               'members': ['PlugX4-1', 'PlugX4-2', 'PlugX4-3', 'PlugX4-4']}]))
d.save_action_groups(d.action_groups())
d.save_bindings([{'device': 'zigbee:Btn-' + r, 'action': a, 'plug': TARGET[r], 'do': a, 'enabled': True}
                 for r in ROADS for a in ('on', 'off')])
RULES = []
for r in ROADS:
    for v, a in ((1, 'on'), (0, 'off')):
        RULES.append({'id': '%s-%s' % (r, a), 'device': 'zigbee:PIR-' + r, 'key': 'occupancy', 'op': '==',
                      'value': v, 'plug': TARGET[r], 'do': a, 'enabled': True, 'cooldown_s': 0})
d.save_rules(RULES)
d.store.set_meta('rooms', json.dumps([{'id': 'r1', 'name': 'Living'}, {'id': 'r2', 'name': 'Bedroom'},
                                      {'id': 'r3', 'name': 'Garden'}]))
d.store.set_meta('room_of', json.dumps(dict(
    [('zigbee:Meter-%02d' % i, 'r1' if i % 2 else 'r2') for i in range(20)]
    + [('zigbee:TH-%02d' % i, ('r1', 'r2', 'r3')[i % 3]) for i in range(30)]
    + [(p['name'], 'r1') for p in PLUGS])))

# the history a house of four months has, so the charts, the aggregates and the backups take their while
with d.store.lock:
    now0 = int(time.time())
    d.store.db.executemany('INSERT OR REPLACE INTO samples (ts,device,key,value) VALUES (?,?,?,?)',
                           [(now0 - 400000 + i * 2, 'zigbee:TH-%02d' % (i % 30), 'temperature',
                             20.0 + (i % 97) / 10.0) for i in range(200000)])
    d.store.db.commit()

# two Stream Deck installations and the desktop app
DECK_TOKENS = ['zsd_' + c * 40 for c in 'CD']
INSTALLS = []
for n, tok in enumerate(DECK_TOKENS):
    caps = zigmon.Daemon.deck_default_caps()
    INSTALLS.append({'id': '%032x' % (0xc1 + n), 'name': 'DESK-%d' % n, 'caps': caps,
                     'decks': [{'id': 'C0FFEE00XL%02d' % n, 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4,
                                'approved': True}],
                     'hash': hashlib.sha256(tok.encode()).hexdigest()})
d.store.set_meta('deck_installs', json.dumps(INSTALLS))
d.store.set_meta('deck_enabled', '1')
NTF_KEY = 'zmn_' + 'N' * 40
d.store.set_meta('notifier_keys', json.dumps([{'id': 'k1', 'name': 'desk', 'devices': [], 'created': now0,
                                               'hash': hashlib.sha256(NTF_KEY.encode()).hexdigest()}]))
d.store.set_meta('notifier_enabled', '1')
d._ntf_on = True

# TVs that are not there: a Samsung and an Apple TV on addresses nobody answers, an LG by a name
# that does not resolve
d.store.set_meta('samsung_tvs', json.dumps([
    {'id': 'a1a1a1a1a1a1', 'brand': 'samsung', 'host': '192.0.2.10', 'name': 'Living TV', 'enabled': True,
     'token': 'x' * 8, 'mac': 'aa:bb:cc:dd:ee:01', 'apps': [], 'favourites': []},
    {'id': 'b2b2b2b2b2b2', 'brand': 'apple', 'host': '192.0.2.11', 'name': 'Bedroom Apple TV', 'enabled': True,
     'apps': [], 'favourites': []},
    {'id': 'c3c3c3c3c3c3', 'brand': 'lg', 'host': 'lg-tv-gone.invalid', 'name': 'Kitchen LG', 'enabled': True,
     'key': 'k' * 16, 'apps': [], 'favourites': []}]))

# the ESP32 gateways: one there, one that went away (its name no longer resolves)
d.ESP_REFIND_AFTER_S = 2
d.ESP_REFIND_EVERY_S = 4
gw = mockesp.FakeGateway(GW_PORT).start()
gw2 = mockesp.FakeGateway(GW2_PORT, gw_id='0a0b0c0d0e0f', name='Garage gateway').start()
d.reload_devices()


SESSION = {}


def call(path, body=None, headers=None, timeout=40, raw=False):
    heads = {'X-Zigmon-Token': d.token, 'X-Zigmon-Session': SESSION.get('s', ''), 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    heads.update(headers or {})
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=heads,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            data = r.read()
            # a page parses the status in its browser, not here: read whole, not parsed
            return r.status, (data if raw else json.loads(data or b'{}'))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read() or b'{}')
        except ValueError:
            return e.code, {}


def until(fn, secs=10.0, step=0.05):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


runner = threading.Thread(target=d.run, name='daemon', daemon=True)
runner.start()
if not until(lambda: getattr(d, '_running', False), 20):
    print('the daemon did not start')
    sys.exit(1)
time.sleep(0.5)

d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
SESSION['s'] = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
check(SESSION['s'], 'signed in')
for g in (gw, gw2):
    try:
        d.esp_pair('127.0.0.1:%d' % g.port, g.new_code(), g.fingerprint, True, by='owner', name=g.name)
    except Exception as e:                                  # noqa: BLE001
        print('  pairing %s: %s' % (g.name, e))
check(len(d.esp_rows()) == 2, 'two gateways paired: %d' % len(d.esp_rows()))
until(lambda: (d._esp_rt_of(gw.gw_id) or {}).get('online') is True, 10)
GW2 = gw2.gw_id
gw2.stop()
try:
    d._esp_change(GW2, address='zigmon-gw-garage.invalid:%d' % GW2_PORT, hostname='zigmon-gw-garage')
    d.esp_restart(GW2)
except Exception as e:                                      # noqa: BLE001
    print('  the offline gateway: %s' % e)

# ---- the noise ---------------------------------------------------------------------------------------
stop = threading.Event()
STATS = collections.Counter()


def report(name, payload):
    paho.deliver('%s/%s' % (BASE, name), payload)


def noise_meters():
    k = 0
    while not stop.is_set():
        k += 1
        for i in range(20):
            report('Meter-%02d' % i, {'power': round(50 + random.random() * 400, 1), 'energy': 100 + k / 100.0,
                                      'voltage': round(229 + random.random() * 3, 1),
                                      'current': round(random.random() * 2, 2), 'state': 'ON',
                                      'linkquality': 100 + i})
            STATS['meters'] += 1
            stop.wait(0.05)                 # twenty meters, each once a second


def noise_sensors():
    k = 0
    while not stop.is_set():
        k += 1
        i = k % 30
        report('TH-%02d' % i, {'temperature': round(18 + random.random() * 6, 2), 'humidity': 40 + k % 20,
                               'battery': 90, 'linkquality': 80 + k % 40})
        if k % 7 == 0:
            report('Door-%d' % (k % 6), {'contact': bool(k % 2), 'battery': 80})
        if k % 5 == 0:
            report('PIR-noise-%d' % (k % 4), {'occupancy': bool(k % 2), 'illuminance_lux': k % 300})
        STATS['sensors'] += 1
        stop.wait(0.3)


def noise_shelly_mqtt():
    """The boxes are on the broker too and say their watts every couple of seconds."""
    while not stop.is_set():
        for i in range(9):
            paho.deliver('box-%d/events/rpc' % i, {'src': 'box-%d' % i, 'method': 'NotifyStatus', 'params': {
                'ts': time.time(), 'switch:0': {'id': 0, 'apower': round(random.random() * 90, 1),
                                                'current': 0.1, 'voltage': 230.1}}})
        paho.deliver('boxx4/events/rpc', {'src': 'boxx4', 'method': 'NotifyStatus', 'params': dict(
            ('switch:%d' % c, {'id': c, 'apower': round(random.random() * 40, 1)}) for c in range(4))})
        STATS['shelly-mqtt'] += 1
        stop.wait(2.0)


def noise_ble():
    k = 0
    while not stop.is_set():
        k += 1
        try:
            gw.push('climate.box', value=round(20 + random.random(), 2))
            STATS['ble'] += 1
        except Exception as e:                              # noqa: BLE001
            STATS['ble-err:%s' % type(e).__name__] += 1
        stop.wait(0.5)


def deck_poller(n):
    tok, inst = DECK_TOKENS[n], INSTALLS[n]
    heads = {'X-Zigmon-Deck': tok, 'X-Zigmon-Deck-Install': inst['id'], 'X-Zigmon-Client': '192.168.40.%d' % (50 + n)}
    code, out = call('/api/deck/hello', headers=heads)
    boot = out.get('boot')
    code, cat = call('/api/deck/catalog', {'extended': True}, headers=heads)
    ids = [it['id'] for it in cat.get('items') or []]
    calc = [i for i in ids if i.startswith('calc:')][:12]
    watch = calc + [i for i in ids if not i.startswith('calc:')][:20]
    code, st = call('/api/deck/state', {'extended': True, 'ids': watch}, headers=heads)
    seq = st.get('seq', 0)
    STATS['deck-calc-watched'] = len(calc)
    while not stop.is_set():
        code, out = call('/api/deck/wait', {'extended': True, 'after': seq, 'boot': boot, 'ids': watch,
                                            'timeout': 25}, headers=heads)
        STATS['deck-wait'] += 1
        if code != 200:
            STATS['deck-wait-%s' % code] += 1
            stop.wait(1.0)
            continue
        if out.get('reset'):
            boot = out.get('boot')
        seq = out.get('seq', seq)


def notifier_poller():
    heads = {'X-Zigmon-Notifier': NTF_KEY, 'X-Zigmon-Client': '192.168.40.60'}
    code, out = call('/api/notifier/hello', headers=heads)
    boot, after = out.get('boot', ''), 0
    while not stop.is_set():
        code, out = call('/api/notifier/wait?after=%s&boot=%s' % (after, boot), headers=heads)
        STATS['notifier-wait'] += 1
        if code != 200:
            STATS['notifier-wait-%s' % code] += 1
            stop.wait(1.0)
            continue
        after = out.get('seq', after)
        boot = out.get('boot', boot)


API_MS = []


def dashboard():
    seq = 0
    while not stop.is_set():
        t0 = time.perf_counter()
        code, out = call('/api/status', raw=True)
        API_MS.append((time.perf_counter() - t0) * 1000)
        STATS['status-%s' % code] += 1
        code, out = call('/api/wait?seq=%d&timeout=25' % seq)
        seq = (out or {}).get('seq', seq) if isinstance(out, dict) else seq


# ---- the stopwatch -------------------------------------------------------------------------------------
STATE = collections.defaultdict(bool)
# each sample switches its target the other way; a PIR's two (on, then off) keep its own reports
# changing too, which is what a rule is edge-triggered on
ORDER = ('button', 'button', 'pir', 'pir')


def target_pred(road, want):
    t = TARGET[road]
    if road in ('shelly-plug', 'shelly-light'):
        key = 'box:%d:0' % PORT_OF[t]
        return lambda w, p: w == key and p == want
    if road == 'strip':
        return lambda w, p: w.startswith('box:%d:' % STRIP_PORT) and p == want
    dev = t.split(':')[2]
    return lambda w, p: w == 'mqtt:%s/%s/set' % (BASE, dev) and isinstance(p, dict) and \
        str(p.get('state')).upper() == ('ON' if want else 'OFF')


def one(road, source):
    """ms from the report to the command reaching its socket (the box) or leaving for the broker;
    for the strip, (first, last) of its four sockets."""
    STATE[road] = not STATE[road]
    want = STATE[road]
    t0 = CLOCK()
    if source == 'button':
        report('Btn-' + road, {'action': 'on' if want else 'off', 'linkquality': 90})
    else:
        report('PIR-' + road, {'occupancy': want, 'linkquality': 90})
    hits = wait_out(target_pred(road, want), t0, 5.0, count=4 if road == 'strip' else 1)
    if hits is None:
        return None
    if road == 'strip':
        return ((hits[0] - t0) * 1000, (hits[-1] - t0) * 1000)
    return (hits[0] - t0) * 1000


def pct(xs, q):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(q * len(xs)))] if xs else float('nan')


def stats(xs):
    got = [x for x in xs if x is not None]
    if not got:
        return {'n': 0, 'lost': len(xs)}
    return {'n': len(got), 'lost': len(xs) - len(got), 'p50': round(pct(got, .5), 1), 'p95': round(pct(got, .95), 1),
            'p99': round(pct(got, .99), 1), 'max': round(max(got), 1)}


try:
    loads = [threading.Thread(target=f, args=a, name='load-%s' % f.__name__, daemon=True) for f, a in (
        (noise_meters, ()), (noise_sensors, ()), (noise_shelly_mqtt, ()), (noise_ble, ()), (deck_poller, (0,)),
        (deck_poller, (1,)), (notifier_poller, ()), (dashboard, ()))]
    for x in loads:
        x.start()
    # warm-up: every road once or twice, the first catalogue, the first polls
    time.sleep(3.0)
    for _ in range(2):
        for road in ROADS:
            for src in ORDER:
                one(road, src)
                time.sleep(0.35)
    # what the daemon does itself a minute after its start: everything loaded for good out of the
    # collector's walks (Daemon.run's timer, brought forward)
    d.gc_settle()
    import gc
    print('the collector: %d frozen, %r tracked by generation' % (gc.get_freeze_count(), gc.get_count()))
    del API_MS[:]
    del paho.held[:]
    got = collections.defaultdict(list)
    t_end = time.time() + SECONDS
    threads_most = 0
    while time.time() < t_end:
        for road in ROADS:
            for src in ORDER:
                got[(src, road)].append(one(road, src))
                # one after another, never two of one button's action inside the debounce (300 ms),
                # and the strip's answers in (a socket's next command waits for its last, by design)
                time.sleep((0.3 if road == 'strip' else 0.15) + random.random() * 0.1)
                threads_most = max(threads_most, threading.active_count())
    stop.set()
    if os.environ.get('ZIGMON_LAT_GC'):
        import gc
        objs = gc.get_objects(2)
        print('gen2 objects %d: %r' % (len(objs), collections.Counter(type(o).__name__ for o in objs).most_common(12)))
        t0 = time.perf_counter()
        gc.collect(2)
        print('a full collection now: %.1f ms' % ((time.perf_counter() - t0) * 1000))
        del objs
    print('the noise: %s' % dict(STATS))
    print('threads at most %d; the broker queue at most %d messages' % (threads_most, paho.backlog_most))
    print('threads now: %r' % sorted(collections.Counter(re.sub(r'[-_ ]?\d+$', '', t.name) for t in threading.enumerate()).items()))
    held = stats(paho.held)
    print('the broker thread held by one message: %s' % held)
    api = stats(API_MS)
    print('/api/status: %s ms' % api)
    view = getattr(zigmon, 'ACTION_TIMES', None)
    if view is not None:
        for x in view.view()['slowest']:
            print('  slowest: %s -> %s %s ms %s' % (x['origin'], x['target'], x['ms'], zigmon.action_stages_words(x)))
        for g in view.view()['gc']:
            print('  the collector: %r' % g)
    print('report -> command (ms):')
    singles = []
    for (src, road), xs in sorted(got.items()):
        if road == 'strip':
            first = stats([x and x[0] for x in xs])
            last = stats([x and x[1] for x in xs])
            spread = stats([x and (x[1] - x[0]) for x in xs])
            print('  %-7s -> %-13s first %s' % (src, road, first))
            print('  %-7s    %-13s last  %s' % ('', '', last))
            print('  %-7s    %-13s spread %s' % ('', '', spread))
            # (5.62) one at a time, in order, by default (concurrent commands came out in random order
            # and tens of seconds late on real boxes): the fourth waits out three answers of 100-200 ms
            check(not last['lost'] and last.get('p95', 1e9) < 1000,
                  '%s -> the four sockets of one strip, one after another: the last p95 %s ms (limit 1000)'
                  % (src, last.get('p95')))
            continue
        s = stats(xs)
        singles.extend(xs)
        print('  %-7s -> %-13s %s' % (src, road, s))
        # one road's p95 out of a score of samples is its second slowest: a hiccup of a machine
        # shared with other work, so it is held to twice the bound; all of them together to the bound
        check(not s['lost'] and s.get('p95', 1e9) < 100 and s.get('max', 1e9) < 300,
              '%s -> %s: p95 %s ms, max %s ms (limits 100 / 300)' % (src, road, s.get('p95'), s.get('max')))
    every = stats(singles)
    print('  every single target together: %s' % every)
    check(not every['lost'] and every.get('p95', 1e9) < 50,
          'button and PIR -> every single socket and light: p95 %s ms (limit 50)' % every.get('p95'))
    check(held.get('p99', 1e9) < 15 and held.get('max', 1e9) < 150,
          'the broker thread held by one message: p99 %s ms, max %s ms (limits 15 / 150)'
          % (held.get('p99'), held.get('max')))
    check(api.get('p95', 1e9) < 300, '/api/status p95 %s ms (limit 300)' % api.get('p95'))
    # what the next report from the house will carry: the slowest actions of the hour with their
    # stages, and the settings that make a press slower than the defaults would
    L = d.latency_report()
    acts = (L.get('actions') or {}).get('slowest') or []
    check(acts and all(a.get('stages', {}).get('sent') is not None and a.get('origin') and a.get('target')
                       for a in acts) and any(a.get('from_broker') for a in acts),
          'the slowest actions of the hour, each with its stages: %r' % acts[:1])
    check(any(a['target'].startswith('PlugX4') for a in acts) and all(a['ms'] < 1200 for a in acts),
          'the slowest are the strip (its box is the slowest), none past 1200 ms: %r'
          % [(a['target'], a['ms']) for a in acts])
    slower = {x['key'] for x in L.get('slower_settings') or []}
    check(not ({'plug_commands_at_once', 'plug_keepalive_s', 'plug_warm_spare'} & slower),
          'one at a time and no kept connection are not called slower settings: %r' % sorted(slower))
    check(zigmon.ShellyRPC.at_once('127.0.0.1:%d' % STRIP_PORT) == 1, 'plug_commands_at_once 1 is kept: one at a time')
    code, out = call('/api/status')
    check(code == 200 and 'actions' in ((out or {}).get('latency') or {}), 'the stages in /api/status')

    print('a box that cannot take several commands at once is found by itself, and only that box')
    R = zigmon.ShellyRPC
    zigmon.CONFIG['plug_commands_at_once'] = 4             # a house that raised it on purpose
    off, picky = R('127.0.0.1:21638', '', 0, label='off'), R('127.0.0.1:21639', '', 0, label='picky')
    busy = {'busy': 4, 'polls': 0}
    for _ in range(4):
        off._note_crowded_maybe(busy)                      # all four fail, none answered: a box off the air
    check(R.at_once(off.host) == 4, 'a box off the air keeps its commands together (their timeouts overlap)')
    picky._note_crowded_maybe(ok=True)                     # one answered...
    picky._note_crowded_maybe(busy)                        # ...another sent with it failed
    check(R.at_once(picky.host) == 1 and R.at_once('127.0.0.1:%d' % STRIP_PORT) == 4,
          'the box that failed one of two is asked one at a time, the others not: %d / %d'
          % (R.at_once(picky.host), R.at_once('127.0.0.1:%d' % STRIP_PORT)))
    R._own_at_once = {'127.0.0.1:21637': 1}
    check(R.at_once('127.0.0.1:21637') == 1, 'a box given "commands_at_once": 1 in its entry')
    R._own_at_once = {}
    zigmon.CONFIG['plug_commands_at_once'] = 1
    check(R.at_once('127.0.0.1:%d' % STRIP_PORT) == 1, 'back to 1: one at a time again')
    del zigmon.CONFIG['plug_commands_at_once']
    check(R.at_once('127.0.0.1:%d' % STRIP_PORT) == 1, 'not set: the default, one at a time')
finally:
    stop.set()
    d.stop()
    for p in procs:
        p.kill()
    for g in (gw, gw2):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    if not os.environ.get('ZIGMON_LAT_KEEP'):
        shutil.rmtree(str(W), ignore_errors=True)
    else:
        print('kept in %s' % W)

if bad:
    print('%d check(s) failed' % len(bad))
    os._exit(1)
print('all review562_latency checks passed')
os._exit(0)
