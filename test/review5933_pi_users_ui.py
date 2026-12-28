#!/usr/bin/env python3
"""(1.15.3, Pi) System -> SSH and users as one compact list, and every new password typed twice:

  * the users: one "Users" card, one row per user (initial, name, sudo / keys badges, Edit, Delete) - eleven made-up
    users are eleven rows in one card, not eleven cards; a filter (the shared query-search box) once there are more
    than six; Edit opens the sheet (sudo, SSH keys, password); "Add a user" opens it to make one;
  * a new password twice (pwPair): a user's password, a new user's, root's - the button stays disabled while the two
    differ (nothing sent), and the same pair sends the very payload as before (action, args, the admin password);
  * the gateway's other new secrets use the same pair: the admin password change and a sealed backup's passphrase;
  * desktop and phone: no page error, nothing wider than the window.

Against the real Linux build and the real root helper (esp32/linux/pi/zigmon-gw-helper.py) on a fake root, as
test/review593_pizero_ssh.py runs it.

    python3 test/review5933_pi_users_ui.py < /dev/null

Port 20591. Every name, key and password is made up. Screenshots: $SHOTS (or a temporary folder).
"""
import http.cookiejar
import importlib.util
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-piusers-'))
GW = 20591
SHOTS = os.environ.get('SHOTS') or str(W / 'shots')
os.makedirs(SHOTS, exist_ok=True)
bad = []
NAMES = ['anna', 'bob', 'cyril', 'dana', 'emil', 'eva', 'filip', 'gita', 'hugo', 'ivan']


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


print('the sources')
appjs = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text()
check('function pwPair(' in appjs and appjs.count('pwPair({') >= 6, 'one shared new-password pair, used for every new secret')
check("for (const u of users) add(box, userCard(" not in appjs, 'no card per user')

spec = importlib.util.spec_from_file_location('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)
root = W / 'root'
(root / 'etc').mkdir(parents=True)
(root / 'root').mkdir(mode=0o700)   # (helper 4) root's home, for its keys
pw = ['root:x:0:0:root:/root:/bin/bash', 'zigmon-gw:x:999:985::/var/lib/zigmon-gw:/usr/sbin/nologin',
      'admin:x:1000:1000::/home/admin:/bin/bash']
for i, n in enumerate(NAMES):
    pw.append('%s:x:%d:%d::/home/%s:/bin/bash' % (n, 1001 + i, 1001 + i, n))
    (root / 'home' / n).mkdir(parents=True)
(root / 'home' / 'admin').mkdir(parents=True)
(root / 'etc/passwd').write_text('\n'.join(pw) + '\n')
(root / 'etc/group').write_text('sudo:x:27:admin,eva\nusers:x:100:\n')
(root / 'etc/shadow').write_text('root:*:19000:0:99999:7:::\n' + ''.join('%s:$y$fake:19000:0:99999:7:::\n' % n for n in ['admin'] + NAMES))
stdins = []


def run(argv):
    return 0


def run_in(argv, text):
    stdins.append((argv, text))
    return 0


def run_out(argv):
    return 'active\n'


print('the gateway')
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
data = W / 'gw'
env = dict(os.environ, ZGW_DATA=str(data), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'))
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()
bodies = []


def fake_helper():
    req = data / 'helper' / 'request.json'
    while proc.poll() is None:
        if req.exists():
            body = json.loads(req.read_text())
            req.unlink()
            if body.get('verb') != 'ssh-status':
                bodies.append(body)
            ans = H.handle(body, root=str(root), run=run, run_in=run_in, run_out=run_out)
            (data / 'helper' / 'result.json.tmp').write_text(json.dumps(ans))
            os.replace(data / 'helper' / 'result.json.tmp', data / 'helper' / 'result.json')
        time.sleep(0.05)


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': 'x'}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=40) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


try:
    t0 = time.time()
    while 'ZIGMon Gateway CLI' not in ''.join(OUT) and time.time() - t0 < 15:
        time.sleep(0.1)
    threading.Thread(target=fake_helper, daemon=True).start()
    code, s = web('/setup', {'password': 'admin pass 12'})
    check(code == 200, 'setup: %s %r' % (code, s))
    print('the page')
    got = subprocess.run(['node', str(HERE / 'test' / 'review5933_pi_users_ui.js')], capture_output=True, text=True, timeout=900,
                         env=dict(os.environ, H_CFG=json.dumps({'base': 'https://127.0.0.1:%d' % GW, 'password': 'admin pass 12',
                                                                'shots': SHOTS, 'names': NAMES})))
    try:
        res = json.loads(got.stdout.strip().splitlines()[-1])
    except Exception:                                       # noqa: BLE001
        res = {'bad': ['the page test: ' + (got.stdout + got.stderr)[-2000:]], 'checked': 0, 'posts': []}
    for x in res.get('bad', []):
        check(False, x)
    print('  page checks: %d' % res.get('checked', 0))
    posts = res.get('posts') or []
    acts = [(p.get('action'), p.get('args')) for p in posts]
    check(('user-password', {'name': 'eva', 'password': 'eva secret 123'}) in acts, 'the matching pair sent as before: %r' % acts)
    check(('root-password', {'password': 'root secret 456'}) in acts, 'root\'s matching pair sent as before: %r' % acts)
    check(not any('124' in json.dumps(p) for p in posts), 'nothing sent while the two differed: %r' % acts)
    check(all(p.get('password') == 'admin pass 12' for p in posts), 'each change with the admin password')
    check(any(b.get('verb') == 'user-password' for b in bodies) and any(b.get('verb') == 'root-password' for b in bodies),
          'the helper got both: %r' % [b.get('verb') for b in bodies])
    check((['chpasswd'], 'eva:eva secret 123\n') in stdins and (['chpasswd'], 'root:root secret 456\n') in stdins, 'chpasswd as before')
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(''.join(OUT)[-1200:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review5933_pi_users_ui: all good')
