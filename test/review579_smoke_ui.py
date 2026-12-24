#!/usr/bin/env python3
"""(5.79) Smoke detectors on the Sensors page, in a browser: a section of their own above the cards (every detector,
alarm first, a summary, Test all), and each detector's card - its state large (Clear / SMOKE pulsing red), the density,
the last self-test, the power outages, Self-test and Mute siren (only during an alarm), the green blink and the linkage
alarm as switches. Pressed, each goes to Zigbee2MQTT as the detector's own words ({"selftest": "selftest"},
{"buzzer": "mute"}, {"heartbeat_indicator": true}). A door's card stays a door's.

    python3 test/review579_smoke_ui.py < /dev/null
    SHOTS=/some/dir python3 test/review579_smoke_ui.py < /dev/null

Ports 20414 (the daemon), 20416 (php -S). Every name here is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-smokeui-'))
API_PORT, PHP_PORT = 20414, 20416
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.notifier_alert = lambda one: None
d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
SENT = []
d.connected, d.client = True, object()
d.say = lambda topic, payload, **k: SENT.append((topic.rsplit('/', 2)[-2], json.loads(payload)))
AQARA = {'smoke': {'access': 5, 'type': 'binary'}, 'smoke_density': {'access': 5, 'type': 'numeric'},
         'smoke_density_dbm': {'access': 5, 'type': 'numeric', 'unit': 'dB/m'},
         'selftest': {'access': 2, 'type': 'enum', 'values': ['selftest']}, 'test': {'access': 1, 'type': 'binary'},
         'buzzer': {'access': 2, 'type': 'enum', 'values': ['mute', 'alarm']},
         'buzzer_manual_mute': {'access': 5, 'type': 'binary'},
         'heartbeat_indicator': {'access': 7, 'type': 'binary'}, 'linkage_alarm': {'access': 7, 'type': 'binary'},
         'battery': {'access': 1, 'type': 'numeric'}, 'voltage': {'access': 1, 'type': 'numeric'},
         'power_outage_count': {'access': 1, 'type': 'numeric'}}
DEVS = (('0x54ef441000000001', 'Smoke-Satna', AQARA), ('0x54ef441000000002', 'Smoke-Kuchyne', AQARA),
        ('0x54ef441000000003', 'Plyn-Kotel', {'gas': {'access': 1, 'type': 'binary'}, 'gas_density': {'access': 1, 'type': 'numeric'}}),
        ('0x00158d0003000103', 'Dvere-Vchod', {'contact': {'access': 1, 'type': 'binary'}}))
for ident, name, exposes in DEVS:
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': exposes})
    d.names[name] = ident


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())


AQ = {'smoke': False, 'smoke_density': 0, 'smoke_density_dbm': 0, 'test': False, 'battery': 100, 'voltage': 3073,
      'power_outage_count': 10, 'heartbeat_indicator': False, 'linkage_alarm': True, 'buzzer_manual_mute': False,
      'linkquality': 172}
report('Smoke-Satna', AQ)
report('Smoke-Kuchyne', dict(AQ, battery=64, power_outage_count=2))
report('Plyn-Kotel', {'gas': False, 'gas_density': 0, 'linkquality': 120})
report('Dvere-Vchod', {'contact': True, 'battery': 90})
d.store.set_meta('rooms', json.dumps([{'id': 'r1', 'name': 'Šatna'}, {'id': 'r2', 'name': 'Kuchyně'}]))
d.store.set_meta('room_of', json.dumps({'0x54ef441000000001': 'r1', '0x54ef441000000002': 'r2'}))
d.reload_devices()
d.smoke_tested('0x54ef441000000002', None)
d.store.flush()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
php = None


def page(phase):
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    shots = os.environ.get('SHOTS') or str(W / 'shots')
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'phase': phase}
    got = subprocess.run(['node', str(HERE / 'test' / 'review579_smoke_ui.js')], capture_output=True, text=True,
                         timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b in res.get('bad') or []:
        check(False, phase + ': page: ' + b)
    check(res.get('checked', 0) >= 20, phase + ': the page checked too little: %r' % res.get('checked'))
    print('  %s: %d page checks' % (phase, res.get('checked', 0)))


try:
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
    end = time.time() + 10
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    print('clear')
    page('clear')
    time.sleep(1.5)
    check(('Smoke-Satna', {'selftest': 'selftest'}) in SENT, 'Self-test sent as the detector\'s words: %r' % SENT)
    check(('Smoke-Satna', {'heartbeat_indicator': True}) in SENT, 'the green blink sent as true: %r' % SENT)
    check(('Smoke-Kuchyne', {'selftest': 'selftest'}) not in SENT, '(5.88) no Test all band any more: only the pressed one tested: %r' % SENT)
    check(not any(n == 'Plyn-Kotel' for n, _ in SENT), 'nothing to the gas detector (it has no self-test)')
    check(d.smoke_tested_at('0x54ef441000000001') is not None, 'the self-test time kept')
    print('alarm')
    SENT.clear()
    report('Smoke-Kuchyne', {'smoke': True, 'smoke_density_dbm': 0.31})
    page('alarm')
    time.sleep(1.5)
    check(('Smoke-Kuchyne', {'buzzer': 'mute'}) in SENT, 'Mute siren sent: %r' % SENT)
finally:
    if php:
        php.terminate()
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass
if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
