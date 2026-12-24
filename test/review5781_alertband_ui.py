#!/usr/bin/env python3
"""(5.78.1) Settings > Alerts > The band at the top, in a browser: a switch per kind of alert, grouped (your messages,
the Zigbee radio, Wi-Fi security, (5.87) Bluetooth security), how many stand of each, "changed" against the default; a
switch turned off takes its kind off the band at once; Back to the defaults; desktop and phone width with nothing wider than the window.

    python3 test/review5781_alertband_ui.py < /dev/null
    SHOTS=/some/dir python3 test/review5781_alertband_ui.py < /dev/null     # keeps the screenshots

Ports 20390 (the daemon), 20392 (php -S). Every name here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-bandui-'))
API_PORT, PHP_PORT = 20390, 20392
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
d.raise_alert('Hall: 2.4 GHz jamming: the whole band is raised at once', kind='rf_jamming')
d.raise_alert('The cellar is wet', message_id='m1')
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
    got = subprocess.run(['node', str(HERE / 'test' / 'review5781_alertband_ui.js')], capture_output=True, text=True,
                         timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b in res.get('bad') or []:
        check(False, 'page: ' + b)
    check(res.get('checked', 0) >= 14, 'the page checked too little: %r' % res.get('checked'))
    print('  %d page checks' % res.get('checked', 0))
    on = d.alert_band()
    check(on['messages'] is True and on['rf_jamming'] is True and on['zigbee_interference'] is False,
          'after the page (back to the defaults): %r' % on)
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
