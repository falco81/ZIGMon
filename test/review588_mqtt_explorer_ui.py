#!/usr/bin/env python3
"""The MQTT tab on the page (5.88, Playwright) - against a daemon whose broker is test/mockbroker.py, with made-up
topics on it (retained Zigbee2MQTT-like states, a Shelly-like relay, a long JSON list, a binary snapshot) and a few
of them changing every half second.

  * off (as it comes): no MQTT tab; #mqtt says it is off and offers to switch it on; nothing is asked of the daemon
    and nothing connects to the broker;
  * on: the tab right after Public API, for an administrator only (a viewer has none); nothing asked while another
    tab is shown; on it, the rows with their count and R badges, coloured values, the JSON preview, a binary one;
    the search through payloads (and topics, and as a regular expression), the chips, the sort, the tree, the
    drawer with the pretty JSON and the earlier messages; a changed row glows; Pause;
  * leaving the tab or hiding the browser tab stops the asking, and the connection closes when the lease runs out;
  * (5.88.1) the filters as chips (x takes one away, three at most, a covered one narrows, # takes all in); the
    right-click menu on a level of a topic (in the list and the tree) with its path and counts, the + item, Replace,
    Esc, the keys; typing a filter: the next levels heard, the typed part marked, Tab completes a level, Enter
    subscribes, a bad filter said and never sent, used lately; the drawer's "Subscribe to" ladder;
  * desktop (1440) and phone (390): nothing wider than the window, no page error.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review588_mqtt_explorer_ui.py < /dev/null
    H_SHOTS=/some/dir python3 test/review588_mqtt_explorer_ui.py < /dev/null     # keeps the screenshots
    H_SHOTS2=/some/dir ...                       # only the menu, the suggestions, the chips and the ladder

Fails before 5.88 (no MQTT tab). Ports 25882 (the API), 25883 (php -S), 25884 (the broker). Every topic, name and
payload is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-mqxui-'))
API_PORT, PHP_PORT, MQ_PORT = 25882, 25883, 25884
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
from mockbroker import Broker                               # noqa: E402

if zigmon.mqtt is None:
    print('python3-paho-mqtt is not installed here (pip install paho-mqtt) - this test needs it')
    sys.exit(2)

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'mqtt_host': '127.0.0.1', 'mqtt_port': MQ_PORT, 'mqtt_username': 'zigtest', 'mqtt_password': 'fake broker pass'})
zigmon.CONFIG['mqtt_explorer'] = zigmon.DEFAULTS['mqtt_explorer']
zigmon.MQX_LEASE_S = 4.0
zigmon.MQX_REAP_S = 0.5

broker = Broker(MQ_PORT, user='zigtest', password='fake broker pass').start()
DEVICES = [{'ieee_address': '0x00158d00%08x' % i, 'friendly_name': 'Fake device %d' % i, 'type': 'EndDevice',
            'model_id': 'FAKE.%d' % (i % 5), 'power_source': 'Battery'} for i in range(40)]
RETAINED = {
    'zigbee2mqtt/bridge/state': '{"state":"online"}',
    'zigbee2mqtt/bridge/devices': json.dumps(DEVICES),
    'zigbee2mqtt/Fake lamp': '{"state":"ON","brightness":180,"color_temp":370,"linkquality":96,"update":{"state":"idle"}}',
    'zigbee2mqtt/Fake door': '{"contact":false,"battery":87,"voltage":2965,"linkquality":72,"tamper":false}',
    'zigbee2mqtt/Fake motion/availability': '{"state":"offline"}',
    'shellies/fakeplug-01/relay/0': 'on',
    'shellies/fakeplug-01/relay/0/power': '41.27',
    'shellies/fakeplug-01/online': 'true',
    'tele/fakesonoff/LWT': 'Offline',
    'fakehome/garage/note': 'Remember: the garage door closes by itself after 10 minutes',
}
for t, p in RETAINED.items():
    broker.publish(t, p, retain=True)
broker.publish('fakehome/camera/snapshot', bytes(range(200)) + b'\x00' * 50, retain=True)
LIVE = {'go': True, 'n': 0}


def feed():
    """A couple of topics that keep changing, as sensors do."""
    while LIVE['go']:
        LIVE['n'] += 1
        n = LIVE['n']
        broker.publish('zigbee2mqtt/Fake climate', json.dumps({'temperature': round(21 + (n % 7) * 0.1, 1),
                                                               'humidity': 40 + n % 5, 'battery': 100}))
        broker.publish('shellies/fakeplug-01/relay/0/power', '%.2f' % (40 + n % 9 * 0.37), retain=True)
        time.sleep(0.5)


d = zigmon.Daemon()
d.notify = lambda *a, **k: None
ASKED = []
_poll = d.mqx_poll


def counted(q):
    ASKED.append(time.time())
    return _poll(q)


d.mqx_poll = counted
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def ours():
    return [c for c in broker.clients() if c['id'].startswith('zigmon-explorer-')]


php = None
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
shots = os.environ.get('H_SHOTS', '')
if shots:
    Path(shots).mkdir(parents=True, exist_ok=True)


def page(stage, extra=None):
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'stage': stage}
    cfg.update(extra or {})
    got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                         stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg), H_SHOTS=shots,
                                  H_SHOTS2=os.environ.get('H_SHOTS2', ''),
                                  H_STATE=str(W / 'pagestate.json')))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b in res.get('bad') or []:
        check(False, '%s: %s' % (stage, b))
    for line in res.get('said') or []:
        print('  ' + line)
    print('  %s: %d checks' % (stage, res.get('checked') or 0))
    return res


feeder = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('vera', 'viewer', 'vera pass 1234', must_change=False, quiet=True)
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='16'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
        raise SystemExit
    (W / 'page.js').write_text((HERE / 'test' / 'review588_mqtt_explorer_ui.js').read_text())

    print('off, as it comes')
    page('off')
    check(not ASKED and not ours() and d.mqx_looks() == 0, 'off, but asked or connected: %d %r' % (len(ASKED), ours()))

    print('on')
    d.save_config_overrides({'mqtt_explorer': 1})
    check(d.mqx_enabled(), 'switched on')
    feeder = threading.Thread(target=feed, daemon=True)
    feeder.start()
    page('viewer')
    check(not ASKED and not ours(), 'a viewer\'s page asked: %d' % len(ASKED))
    page('on')
    check(ASKED, 'the page never asked')
    # the page has gone: the lease runs out and the connection closes
    check(until(lambda: d.mqx_looks() == 0 and not ours(), 12), 'still connected after the page went: %r' % ours())
finally:
    LIVE['go'] = False
    if php is not None:
        php.terminate()
    try:
        d.mqx_stop_all()
    except Exception:                                       # noqa: BLE001
        pass
    broker.stop()

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
