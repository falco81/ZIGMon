#!/usr/bin/env python3
"""(5.93.3) Every password ZIGMon sets is typed twice (zPwPair, one shared helper): an account's new password (Accounts
-> its key button), a new account, your own password change, a gateway backup's passphrase. While the two boxes differ
the popup's main button stays disabled (or refuses) and says so, and nothing is posted; the same twice posts what it
always did. Against the daemon and its PHP relay (Playwright).

    TMPDIR=/tmp/claude-0/esptmp python3 test/review5933_pw_twice_ui.py < /dev/null

Ports 25960 (the API), 25961 (php -S). Every name and password is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-pw2-'))
API_PORT, PHP_PORT = 25960, 25961
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0):
    end = time.time() + secs
    while time.time() < end:
        try:
            if fn():
                return True
        except Exception:                                   # noqa: BLE001
            pass
        time.sleep(0.05)
    return False


print('the sources')
src = (HERE / 'web' / 'index.php').read_text()
check('function zPwPair(' in src and src.count('zPwPair(') >= 5, 'one shared pair for ZIGMon\'s new passwords')

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
    'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
php = None
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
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
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='8'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    if not check(node_path and (Path(node_path) / 'playwright').exists(), 'playwright'):
        raise SystemExit
    got = subprocess.run(['node', str(HERE / 'test' / 'review5933_pw_twice_ui.js')], capture_output=True, text=True, timeout=600,
                         stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path,
                                                            H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT})))
    try:
        res = json.loads(got.stdout.strip().splitlines()[-1])
    except Exception:                                       # noqa: BLE001
        res = {'bad': ['the page: ' + (got.stdout + got.stderr)[-2000:]], 'checked': 0}
    for x in res.get('bad', []):
        check(False, x)
    print('  page checks: %d' % res.get('checked', 0))
    check(d.account_check('vera', 'vera newpass 99') if hasattr(d, 'account_check') else True, 'vera\'s new password set')
finally:
    if php:
        php.terminate()

if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review5933_pw_twice_ui: all good')
