#!/usr/bin/env python3
"""(5.94.0, gateway 1.15.5, esp32/PROTOCOL.md 27) The gateway's own web page opened from ZIGMon signed in, against the
real Linux gateway (esp32/linux/build.sh, as test/review593_pizero.py runs it), ZIGMon's real daemon and its page
(php -S), in a real browser:

  * before pairing: POST /api/sso is refused (409, not paired); hello says "sso": 1 once paired;
  * ZIGMon's /api/esp {"action": "sso"} for an administrator: https://<address>/#sso=<43 base64url>, logged at info
    "ESP32 gateway X: web page opened signed in by owner" - the token never in ZIGMon's log, its events or the
    gateway's log; a viewer (and an operator) refused with 403, no token asked;
  * the URL in a browser lands signed in on the page asked for (to=), the fragment gone from the address bar; the
    gateway's log says "web login via ZIGMon";
  * the same URL again: the password login with "The sign-in from ZIGMon expired; log in with the password";
  * a token 31 s old: refused the same way;
  * the gateway's address typed directly: the password login, no note;
  * ZIGMon's page: "Web page" on the gateway's tile and in its sheet opens a tab that lands signed in; a gateway that
    cannot (its firmware too old: the signed call answers 404) gets the plain address and a toast says why;
  * five wrong tokens lock sign-ins like five wrong passwords (429 after, the password login too); unpairing drops the
    tokens not yet used.

    python3 test/review594_gw_sso.py < /dev/null
    SHOTS=/some/dir python3 test/review594_gw_sso.py < /dev/null

Ports 21940 (ZIGMon's API), 21941 (the gateway), 21946 (php -S). Every name, address and password here is made up.
"""
import http.cookiejar
import json
import os
import re
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-gwsso-'))
API_PORT, GW_PORT, PHP_PORT = 21940, 21941, 21946
GW_PASSWORD, OWNER_PASSWORD = 'admin pass 12', 'owner pass 12'
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.1):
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


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


for p_ in (API_PORT, GW_PORT, PHP_PORT):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

# ---- the gateway ---------------------------------------------------------------------------------------------------
print('the Linux build')
env = dict(os.environ, OUT=os.environ.get('GW_OUT') or str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-sso'))
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True, env=env)
if not check(r.returncode == 0, 'esp32/linux/build.sh: %s' % (r.stdout[-2000:] + r.stderr[-2000:])):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]

(W / 'gw').mkdir()
(W / 'gw' / 'firstboot.json').write_text(json.dumps({'name': 'Hall Pi', 'hostname': 'hall-pi', 'admin_password': GW_PASSWORD}))
(W / 'gw' / 'firstboot.json').chmod(0o600)
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        env=dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW_PORT), ZGW_HTTP_PORT='0',
                                 ZGW_MAC_SALT='review594'))
OUT = []
threading.Thread(target=lambda: [OUT.append(x.decode(errors='replace')) for x in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


def cli(line):
    proc.stdin.write((line + '\n').encode())
    proc.stdin.flush()


CTX = ssl.create_default_context()
CTX.check_hostname = False
CTX.verify_mode = ssl.CERT_NONE
GW = 'https://127.0.0.1:%d' % GW_PORT


def gw_post(path, body, jar=None):
    """The gateway's web API as its page calls it (the X-Gw-Csrf header), with a cookie jar."""
    op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=CTX),
                                     urllib.request.HTTPCookieProcessor(jar if jar is not None else http.cookiejar.CookieJar()))
    req = urllib.request.Request(GW + '/api' + path, data=json.dumps(body).encode(), method='POST',
                                 headers={'Content-Type': 'application/json', 'X-Gw-Csrf': '1'})
    try:
        with op.open(req, timeout=15) as rr:
            return rr.status, json.loads(rr.read() or b'{}'), rr.headers.get('Set-Cookie') or ''
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}'), e.headers.get('Set-Cookie') or ''


check(until(lambda: 'listening on :443' in out(), 20), 'the gateway did not start: %s' % out()[-1500:])
check(until(lambda: 'the admin password set from the SD card' in out(), 5), 'the admin password: %s' % out()[-800:])

print('before pairing')
code, j, ck = gw_post('/sso', {'token': 'A' * 43})
check(code == 409 and 'not paired' in (j.get('error') or '') and not ck, 'an unpaired gateway takes no sign-in: %s %r' % (code, j))

# ---- ZIGMon ---------------------------------------------------------------------------------------------------------
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as rr:
            return rr.status, json.loads(rr.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def events():
    d.store.flush(10)
    with d.store.lock:
        return [x[0] for x in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


TOKENS = []
URL_RE = re.compile(r'^https://127\.0\.0\.1:%d/#sso=([A-Za-z0-9_-]{43})$' % GW_PORT)
php = None
try:
    d.account_add('owner', 'admin', OWNER_PASSWORD, must_change=False, quiet=True)
    d.account_add('watcher', 'viewer', 'watcher pass 12', must_change=False, quiet=True)
    d.account_add('helper', 'operator', 'helper pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': OWNER_PASSWORD})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'watcher', 'password': 'watcher pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'helper', 'password': 'helper pass 12'})[1].get('token') or ''
    check(S and SV and SO, 'the sign-ins')

    print('pairing')
    cli('pair')
    m = until(lambda: re.search(r'Pairing code:\s+(\d{6})', out()), 5)
    fpm = re.search(r'Fingerprint:\s+([0-9A-F:]{95})', out())
    CODE, FP = (m.group(1) if m else ''), (fpm.group(1).replace(':', '').lower() if fpm else '')
    ADDR = '127.0.0.1:%d' % GW_PORT
    code, po = call('/api/esp', {'action': 'pair', 'address': ADDR, 'code': CODE, 'fingerprint': FP,
                                 'confirmed': True, 'name': 'Hall Pi'}, S)
    GWID = po.get('id') or ''
    check(code == 200 and re.fullmatch(r'[0-9a-f]{12}', GWID), 'pairing: %s %r' % (code, po))

    def gwrow():
        return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == GWID), None)

    check(until(lambda: (gwrow() or {}).get('online') is True, 20), 'not online after pairing: %r' % gwrow())
    hello = (d._esp_rt_of(GWID).get('hello') or {})
    check(hello.get('sso') == 1, 'hello says sso: %r' % {k: hello.get(k) for k in ('fw', 'sso')})

    print('who may ask')
    for who, tok in (('a viewer', SV), ('an operator', SO)):
        code, j = call('/api/esp', {'action': 'sso', 'id': GWID}, tok)
        check(code == 403 and 'url' not in j, '%s refused: %s %r' % (who, code, j))
    check(not [x for x in LOG if 'signed in by' in x], 'a refused user got a sign-in logged: %r' % LOG[-3:])

    def sso_url():
        code, j = call('/api/esp', {'action': 'sso', 'id': GWID}, S)
        mm = URL_RE.match(j.get('url') or '')
        check(code == 200 and j.get('signed_in') is True and mm and 'gateways' not in j, 'the URL: %s %r' % (code, j))
        if mm:
            TOKENS.append(mm.group(1))
        return j.get('url') or ''

    URL1 = sso_url()
    check(any(x == 'info ESP32 gateway Hall Pi: web page opened signed in by owner' for x in LOG),
          'logged at info: %r' % LOG[-4:])
    check(any('web page opened signed in by owner' in e for e in events()), 'in the events: %r' % events()[-3:])

    # the browser's part: the same URL twice, an expired one, the address typed directly
    URL_TO = sso_url() + '&to=/system'
    URL_OLD = sso_url()
    t_old = time.time()
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright: the page part was not run')
    else:
        # ZIGMon's own page, for its "Web page" buttons
        web = W / 'web'
        shutil.copytree(str(HERE / 'web'), str(web))
        tx = (web / 'zigmon-api.php').read_text()
        tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
        tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
        (web / 'zigmon-api.php').write_text(tx)
        (W / 'token').write_text(d.token)
        php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
        until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
        wait_old = max(0.0, 31.5 - (time.time() - t_old))
        print('the page (the expired sign-in after %.0f s)' % wait_old)
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        got = subprocess.run(['node', str(HERE / 'test' / 'review594_gw_sso.js')], capture_output=True, text=True, timeout=600,
                             cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                 'gw': GW, 'url1': URL1, 'url_to': URL_TO, 'url_old': URL_OLD, 'old_at': t_old,
                                 'zigmon': 'http://127.0.0.1:%d' % PHP_PORT, 'gwid': GWID, 'owner': OWNER_PASSWORD,
                                 'shots': shots, 'name': 'Hall Pi'})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2000:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for s_ in res.get('said') or []:
            print('  ' + s_)
        check(res.get('checked', 0) >= 20, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
        check(out().count('auth: web login via ZIGMon') >= 3, 'the gateway\'s log: %r' %
              [x for x in OUT if 'auth' in x][-8:])
        check('failed login via ZIGMon' in out(), 'a used or expired sign-in in the gateway\'s log')

    print('a gateway whose firmware has no sign-in (the call answers 404)')
    real = d._esp_call

    def no_sso(row, method, path, *a, **k):
        if path == '/sso':
            raise zigmon.EspError('http', 'not found', 404)
        return real(row, method, path, *a, **k)

    d._esp_call = no_sso
    code, j = call('/api/esp', {'action': 'sso', 'id': GWID}, S)
    check(code == 200 and j.get('signed_in') is False and j.get('url') == 'https://%s/' % ADDR and '1.15.5' in (j.get('why') or ''),
          'too old: the password page, and why: %s %r' % (code, j))
    d._esp_call = real

    print('wrong tokens count as wrong passwords')
    jar = http.cookiejar.CookieJar()
    codes = [gw_post('/sso', {'token': 'B' * 42 + str(i)}, jar)[0] for i in range(5)]
    c6, j6, _ = gw_post('/sso', {'token': 'C' * 43}, jar)
    cpw, jpw, _ = gw_post('/login', {'password': GW_PASSWORD}, jar)
    check(codes[:4] == [401] * 4 and codes[4] in (401, 429) and c6 == 429 and (j6.get('wait') or 0) > 0,
          'the lockout: %r then %s %r' % (codes, c6, j6))
    check(cpw == 429, 'the password login is locked too: %s %r' % (cpw, jpw))
    check(not [c for c in jar if c.name == 'gws'], 'a cookie for a wrong token')

    print('unpairing drops the sign-ins not yet used')
    left = sso_url()
    code, j = call('/api/esp', {'action': 'unpair', 'id': GWID}, S)
    check(code == 200, 'unpair: %s %r' % (code, j))
    # (the lockout above still runs: not paired is said first)
    tok = URL_RE.match(left).group(1) if URL_RE.match(left) else ''
    code, j, ck = gw_post('/sso', {'token': tok})
    check(code == 409 and not ck, 'a sign-in from before the unpairing: %s %r' % (code, j))

    # never the token anywhere it would stay
    for t in TOKENS:
        check(t not in ''.join(LOG), 'a token in ZIGMon\'s log')
        check(not any(t in e for e in events()), 'a token in ZIGMon\'s events')
        check(t not in out(), 'a token in the gateway\'s log')
finally:
    if php:
        php.terminate()
    try:
        proc.terminate()
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()
    api.stop() if hasattr(api, 'stop') else None
    shutil.rmtree(str(W), ignore_errors=True)

if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review594_gw_sso: all good')
