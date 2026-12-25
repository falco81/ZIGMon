#!/usr/bin/env python3
"""(5.89) The one search box of every list, in a browser, on three pages: Events (searched by the daemon), the
contacts (SMS > Contacts) and Settings > Devices > The Sensors page (both searched on the page).

  * each box wears the funnel and the x inside its right edge; the funnel opens the suggestions under the box
    (as wide as it, the columns with their examples, the help at the foot), and so does Ctrl+Space in the box,
    and a first letter typed into an empty box; Esc closes it, and so does a click elsewhere;
  * a column's name and its colon: what that column holds in what is shown, most first, with how many - the
    typed part marked; arrow down and Tab or Enter take one (quoted when it has a space), and the list follows;
  * the words: "a OR b" shows both, "-x" leaves x out, field:a,b, a group - and a plain word as before;
  * a phone (420 wide, touch): the list fits the screen and the funnel opens it to a tap;
  * no page error.

    TMPDIR=/tmp/claude-0/esptmp python3 test/qsearch_ui.py < /dev/null
    SHOTS=/some/dir python3 test/qsearch_ui.py < /dev/null          # keeps the screenshots

Fails before 5.89 (no such box). Ports 25894 (the daemon), 25896 (php -S). Every name and number is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-qsui-'))
API_PORT, PHP_PORT = 25894, 25896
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
d.connected, d.client = True, object()
d.say = lambda *a, **k: None
DEVS = (('0x00158d0003000101', 'Fake door Hall', {'contact': {'access': 1, 'type': 'binary'}}),
        ('0x00158d0003000102', 'Fake door Garage', {'contact': {'access': 1, 'type': 'binary'}}),
        ('0x00158d0003000103', 'Fake climate Kitchen', {'temperature': {'access': 1, 'type': 'numeric', 'unit': '°C'},
                                                        'humidity': {'access': 1, 'type': 'numeric', 'unit': '%'}}),
        ('0x00158d0003000104', 'Fake motion Hall', {'occupancy': {'access': 1, 'type': 'binary'}}))
for ident, name, exposes in DEVS:
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': exposes})
    d.names[name] = ident
for name, payload in (('Fake door Hall', {'contact': True, 'battery': 90}), ('Fake door Garage', {'contact': False}),
                      ('Fake climate Kitchen', {'temperature': 21.5, 'humidity': 40}),
                      ('Fake motion Hall', {'occupancy': False})):
    d.handle_zigbee(name, json.dumps(payload).encode())
d.reload_devices()
for kind, level, detail in (('rule', 'info', 'Fake hall light turned on'), ('rule', 'warn', 'Fake hall light stuck'),
                            ('plug', 'info', 'Fake kettle turned off'), ('plug', 'info', 'Fake kettle turned on'),
                            ('alert', 'crit', 'Fake garage door open'), ('scene', 'info', 'Fake evening scene ran'),
                            ('rule', 'info', 'Fake porch light turned on')):
    d.store.add_event(kind, detail, level)
for c in ({'name': 'Jana Fakeová', 'numbers': [{'label': 'mobil', 'number': '+420 601 000 401'}], 'group': 'Rodina'},
          {'name': 'Petr Fake', 'numbers': [{'label': 'mobil', 'number': '+420 601 000 402'}], 'group': 'Rodina'},
          {'name': 'Eva Testová', 'numbers': [{'label': 'práce', 'number': '+420 601 000 403'}], 'group': 'Práce'},
          {'name': 'Karel Smyšlený', 'numbers': [{'label': 'mobil', 'number': '+420 601 000 404'}], 'group': ''}):
    d.contact_save(c, 'owner')
d.store.flush()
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
    got = subprocess.run(['node', str(HERE / 'test' / 'qsearch_ui.js')], capture_output=True, text=True,
                         timeout=400, cwd=str(W), stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b in res.get('bad') or []:
        check(False, 'page: ' + b)
    for s in res.get('said') or []:
        print('     ' + s)
    check(res.get('checked', 0) >= 60, 'the page checked %r things' % res.get('checked'))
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
