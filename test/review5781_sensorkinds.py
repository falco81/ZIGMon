#!/usr/bin/env python3
"""(5.78.1) Settings > Devices > The Sensors page, in a browser and in the daemon: a switch per kind of card - a
gateway's things by module and entity (the sixteen "Zigbee channel N noise" one kind), the gateways, other sources -
grouped, with how many cards each and a few names; a kind switched off leaves the Sensors page at once (a note there
says how many and links back), a group's switch takes all its kinds, Find narrows the list, Show every kind brings
them back. The daemon keeps the list (an administrator's), checks it, and says each change in the events.

    python3 test/review5781_sensorkinds.py < /dev/null
    SHOTS=/some/dir python3 test/review5781_sensorkinds.py < /dev/null

Ports 20394 (the daemon), 20396 (php -S). Every name here is made up.
(5.78.1) Settings > Devices > The Sensors page, in a browser and in the daemon: a switch per kind of card - a
gateway's things by module and entity (the sixteen "Zigbee channel N noise" one kind), the gateways, other sources -
grouped, with how many cards each and a few names; a kind switched off leaves the Sensors page at once (a note there
says how many and links back), a group's switch takes all its kinds, Find narrows the list, Show every kind brings
them back. The daemon keeps the list (an administrator's), checks it, and says each change in the events.

    python3 test/review5781_sensorkinds.py < /dev/null
    SHOTS=/some/dir python3 test/review5781_sensorkinds.py < /dev/null

Ports 20394 (the daemon), 20396 (php -S). Every name here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-kindsui-'))
API_PORT, PHP_PORT = 20394, 20396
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
GW = 'aa11bb22cc33'
ents = [{'id': 'efr32radio.noise_ch%d' % c, 'type': 'sensor', 'name': 'Zigbee channel %d noise' % c, 'module': 'efr32radio',
         'unit': 'dBm'} for c in range(11, 27)]
ents.append({'id': 'zbmon.heard', 'type': 'sensor', 'name': 'Zigbee devices heard', 'module': 'zbmon'})
ents.append({'id': 'zbmon.traffic', 'type': 'sensor', 'name': 'Zigbee traffic', 'module': 'zbmon'})
d.store.set_meta('esp_gateways', json.dumps([{'id': GW, 'name': 'Hall-GW', 'enabled': True, 'described': {'at': 1, 'modules': [
    {'id': 'efr32radio', 'name': 'EFR32 radio', 'enabled': True, 'entities': ents[:16]},
    {'id': 'zbmon', 'name': 'Zigbee monitor', 'enabled': True, 'entities': ents[16:]}]}}]))
for e in ents:
    d.store.upsert_device({'id': 'esp:%s:%s' % (GW, e['id']), 'name': e['name'], 'source': 'esp', 'kind': None, 'exposes': {}})
d.store.upsert_device({'id': 'esp:%s' % GW, 'name': 'Hall-GW', 'source': 'esp', 'kind': None, 'exposes': {}})
d.store.flush()
print('the daemon: the list, checked, said')
check(d.sensors_hidden() == [] and d.status().get('sensors_hidden') == [], 'none hidden at first, in the status')
check(d.set_sensors_hidden(['esp:zbmon:heard', 'src:zigbee']) == ['esp:zbmon:heard', 'src:zigbee'], 'kept')
for wrong in ('esp:zbmon:heard', ['x'], ['esp:<script>'], ['src:' + 'a' * 90], ['esp:a'] * 401):
    try:
        d.set_sensors_hidden(wrong)
        check(False, 'refused: %r' % (wrong,)[:60])
    except ValueError:
        check(True, 'refused: %r' % (str(wrong)[:40],))
d.set_sensors_hidden([])
d.store.flush()
evs = [r[0] for r in d.store.db.execute("SELECT detail FROM events WHERE detail LIKE 'the Sensors page%'").fetchall()]
check(len(evs) == 2, 'each change in the events: %r' % evs)
src = (HERE / 'zigmon.py').read_text()
check("'/api/sensors/hidden'" not in src.split('OPERATOR_ROADS = frozenset((')[1].split('))')[0], 'an administrator\'s')
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
php = None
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
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    shots = os.environ.get('SHOTS') or str(W / 'shots')
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots}
    got = subprocess.run(['node', str(HERE / 'test' / 'review5781_sensorkinds.js')], capture_output=True, text=True,
                         timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b in res.get('bad') or []:
        check(False, 'page: ' + b)
    check(res.get('checked', 0) >= 16, 'the page checked too little: %r' % res.get('checked'))
    print('  %d page checks' % res.get('checked', 0))
    check(d.sensors_hidden() == [], 'after the page (Show every kind): %r' % d.sensors_hidden())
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
