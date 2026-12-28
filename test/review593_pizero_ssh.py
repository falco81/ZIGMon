#!/usr/bin/env python3
"""(Pi) SSH and the Pi's own users through the root helper (esp32/linux/pi/zigmon-gw-helper.py), against a fake root:

  * the status: SSH on/off, password and root login (the drop-in, Raspberry Pi OS's defaults without it), the people's
    accounts (UID 1000+ with a shell) with sudo and their keys' SHA-256 fingerprints, root's password set or not;
  * users: added with useradd and the password through chpasswd's stdin (never on a command line), sudo on/off, a
    password, deleted; root, zigmon-gw, system accounts and bad names refused; the last sudo user can neither lose sudo
    nor be deleted; an existing name refused;
  * keys: one OpenSSH public key line checked (type, base64, the blob's own type), added once (a duplicate refused),
    removed by fingerprint; authorized_keys 0600 in a 0700 .ssh;
  * sshd: PasswordAuthentication and PermitRootLogin written to the drop-in, checked by sshd -t; refused, the old file
    comes back; a bad value refused;
  * the gateway: GET /api/system/ssh reaches the helper's status; a change without the admin password is 403; the
    request file the helper reads is 0600 and holds the password only until it is read; the journal never sees it.

    python3 test/review593_pizero_ssh.py < /dev/null

Port 20581. Every name, key and password is made up.
"""
import base64
import hashlib
import http.cookiejar
import importlib.util
import json
import os
import ssl
import stat
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pissh-'))
GW = 20581
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


spec = importlib.util.spec_from_file_location('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)

root = W / 'root'
(root / 'etc').mkdir(parents=True)
(root / 'home' / 'admin').mkdir(parents=True)
(root / 'etc/passwd').write_text('root:x:0:0:root:/root:/bin/bash\nzigmon-gw:x:999:985::/var/lib/zigmon-gw:/usr/sbin/nologin\n'
                                 'admin:x:1000:1000::/home/admin:/bin/bash\nsshd:x:110:65534::/run/sshd:/usr/sbin/nologin\n')
(root / 'etc/group').write_text('sudo:x:27:admin\nusers:x:100:\n')
(root / 'etc/shadow').write_text('root:*:19000:0:99999:7:::\nadmin:$y$fake:19000:0:99999:7:::\n')


def fake_key(kind='ssh-ed25519', comment='test@pc', seed=b'1'):
    blob = len(kind).to_bytes(4, 'big') + kind.encode() + (32).to_bytes(4, 'big') + hashlib.sha256(seed).digest()
    return '%s %s %s' % (kind, base64.b64encode(blob).decode(), comment), \
        'SHA256:' + base64.b64encode(hashlib.sha256(blob).digest()).decode().rstrip('=')


calls, stdins = [], []
sshd_ok = [True]


def run(argv):
    calls.append(argv)
    if argv[0] == 'useradd':                 # the fake root follows what the commands would do
        name = argv[-1]
        grp = argv[argv.index('-G') + 1]
        with open(root / 'etc/passwd', 'a') as f:
            f.write('%s:x:%d:%d::/home/%s:/bin/bash\n' % (name, 1001 + len(calls), 1001 + len(calls), name))
        (root / 'home' / name).mkdir(exist_ok=True)
        if grp == 'sudo':
            t = (root / 'etc/group').read_text().replace('sudo:x:27:admin', 'sudo:x:27:admin,' + name)
            (root / 'etc/group').write_text(t)
    if argv[0] == 'userdel':
        name = argv[-1]
        rows = [r for r in (root / 'etc/passwd').read_text().splitlines() if not r.startswith(name + ':')]
        (root / 'etc/passwd').write_text('\n'.join(rows) + '\n')
        t = (root / 'etc/group').read_text().replace(',' + name, '').replace(':' + name + ',', ':').replace(':' + name + '\n', ':\n')
        (root / 'etc/group').write_text(t)
    if argv[:2] == ['usermod', '-aG']:
        t = (root / 'etc/group').read_text()
        (root / 'etc/group').write_text(t.replace('sudo:x:27:', 'sudo:x:27:' + argv[-1] + ',').replace(',\n', '\n'))
    if argv[0] == 'gpasswd':
        name = argv[2]
        t = (root / 'etc/group').read_text().replace(',' + name, '').replace(':' + name + ',', ':').replace(':' + name + '\n', ':\n')
        (root / 'etc/group').write_text(t)
    if argv == ['sshd', '-t']:
        return 0 if sshd_ok[0] else 255
    return 0


def run_in(argv, text):
    stdins.append((argv, text))
    return 0


def run_out(argv):
    return 'active\n'


def h(verb, **args):
    return H.handle({'id': 'x', 'verb': verb, 'args': args}, root=str(root), run=run, run_in=run_in, run_out=run_out)


print('the status')
a = h('ssh-status')
st = a.get('data') or {}
check(a['ok'] and st.get('enabled') is True and st.get('password_auth') is True and st.get('root_login') == 'prohibit-password'
      and [u['name'] for u in st.get('users', [])] == ['admin'] and st['users'][0]['sudo'] is True and st.get('root_password') is False,
      'the status: %r' % st)

print('users')
a = h('user-add', name='jan', password='a long secret 1', sudo=False)
check(a['ok'] and ['useradd', '-m', '-s', '/bin/bash', '-G', 'users', 'jan'] in calls and stdins[-1] == (['chpasswd'], 'jan:a long secret 1\n')
      and not any('a long secret 1' in ' '.join(c) for c in calls), 'jan added (the password only on stdin): %r' % a)
check('jan' in [u['name'] for u in a['data']['users']], 'jan in the status')
for nm in ('root', 'zigmon-gw', 'sshd', 'Jan', 'a b', '../x', ''):
    check(not h('user-add', name=nm, password='a long secret 1', sudo=False)['ok'], 'a bad name taken: %r' % nm)
check(not h('user-add', name='jan', password='a long secret 1', sudo=False)['ok'], 'an existing name taken')
check(not h('user-add', name='eva', password='short', sudo=False)['ok'], 'a short password taken')
check(not h('user-add', name='eva', password='with:colon 123', sudo=False)['ok'], 'a password with ":" taken (chpasswd)')
check(not h('user-del', name='admin')['ok'], 'the last sudo user deleted')
check(not h('user-sudo', name='admin', on=False)['ok'], 'the last sudo user lost sudo')
check(h('user-sudo', name='jan', on=True)['ok'] and h('user-sudo', name='admin', on=False)['ok'], 'sudo moved to jan')
check(h('user-password', name='jan', password='another secret 2')['ok'] and stdins[-1] == (['chpasswd'], 'jan:another secret 2\n'), 'a password')
check(h('user-sudo', name='admin', on=True)['ok'] and h('user-del', name='jan')['ok'] and ['userdel', '-r', 'jan'] in calls, 'jan deleted')
check(not h('user-del', name='nobody')['ok'], 'an unknown user deleted')

print('keys')
k1, fp1 = fake_key()
k2, fp2 = fake_key('ssh-rsa', 'other', b'2')
a = h('key-add', name='admin', key=k1)
ak = root / 'home/admin/.ssh/authorized_keys'
check(a['ok'] and ak.read_text().strip() == k1 and stat.S_IMODE(ak.stat().st_mode) == 0o600
      and stat.S_IMODE((root / 'home/admin/.ssh').stat().st_mode) == 0o700, 'a key added (0600 in 0700)')
check([k['fp'] for k in a['data']['users'][0]['keys']] == [fp1], 'its fingerprint: %r' % a['data']['users'][0]['keys'])
check(not h('key-add', name='admin', key=k1)['ok'], 'a duplicate key taken')
check(h('key-add', name='admin', key=k2)['ok'] and len(ak.read_text().splitlines()) == 2, 'a second key')
blob_lie = 'ssh-ed25519 ' + k2.split()[1]
for bad_key in ('ssh-ed25519 notbase64!!', 'ssh-dss AAAAB3NzaC1kc3M= x', blob_lie, 'x' * 20000, ''):
    check(not h('key-add', name='admin', key=bad_key)['ok'], 'a bad key taken: %r' % bad_key[:40])
check(h('key-del', name='admin', fp=fp1)['ok'] and fp1 not in json.dumps(h('ssh-status')['data']), 'a key removed by fingerprint')
check(not h('key-del', name='admin', fp='SHA256:nope')['ok'], 'an unknown fingerprint removed')

print('root\'s keys')   # (helper 4)
rk = root / 'root/.ssh/authorized_keys'
check(not h('root-key-add', key=k1)['ok'], 'a key for root without a /root')   # said, not a crash
(root / 'root').mkdir(mode=0o700, exist_ok=True)
check(h('ssh-status')['data'].get('root_keys_edit') is True, 'the status says root\'s keys can be edited')
a = h('root-key-add', key=k1)
check(a['ok'] and rk.read_text().strip() == k1 and stat.S_IMODE(rk.stat().st_mode) == 0o600
      and stat.S_IMODE((root / 'root/.ssh').stat().st_mode) == 0o700, 'a key for root (0600 in 0700): %r' % a)
check([k['fp'] for k in a['data']['root_keys']] == [fp1], 'root\'s key in the status: %r' % a['data'].get('root_keys'))
check(not h('root-key-add', key=k1)['ok'], 'a duplicate root key taken')
check(not h('root-key-add', key='ssh-ed25519 notbase64!!')['ok'], 'a bad root key taken')
rk.write_text('# kept\n' + rk.read_text())
check(h('root-key-add', key=k2)['ok'] and h('root-key-del', fp=fp1)['ok'], 'a second root key, the first removed')
check(rk.read_text().splitlines() == ['# kept', k2], 'root\'s file after: %r' % rk.read_text())
check(not h('root-key-del', fp='SHA256:nope')['ok'], 'an unknown root fingerprint removed')
# a link where root's .ssh or its file would be: never followed
evil = root / 'etc/evil'
evil.write_text('x\n')
rk.unlink()
rk.symlink_to(evil)
check(not h('root-key-add', key=k1)['ok'] and evil.read_text() == 'x\n', 'root\'s authorized_keys followed through a link')
rk.unlink()
(root / 'root/.ssh').rmdir()
(root / 'root/.ssh').symlink_to(root / 'etc')
check(not h('root-key-add', key=k1)['ok'] and evil.read_text() == 'x\n', 'root\'s .ssh followed through a link')
(root / 'root/.ssh').unlink()

print('sshd')
a = h('sshd-config', password_auth=False, root_login='no')
drop = root / H.SSHD_DROPIN
check(a['ok'] and 'PasswordAuthentication no' in drop.read_text() and 'PermitRootLogin no' in drop.read_text()
      and ['sshd', '-t'] in calls and ['systemctl', 'reload', 'ssh'] in calls, 'keys only, no root')
check(a['data']['password_auth'] is False and a['data']['root_login'] == 'no', 'the status after')
before = drop.read_text()
sshd_ok[0] = False
a = h('sshd-config', password_auth=True, root_login='yes')
check(not a['ok'] and 'sshd -t' in a['error'] and drop.read_text() == before, 'refused by sshd -t: the old file back')
sshd_ok[0] = True
check(not h('sshd-config', password_auth=True, root_login='maybe')['ok'], 'a bad root_login taken')
check(h('root-password', password='root secret 99')['ok'] and stdins[-1] == (['chpasswd'], 'root:root secret 99\n'), 'root\'s password')
check(h('ssh-enable', on=False)['ok'] and ['systemctl', 'disable', '--now', 'ssh'] in calls, 'SSH off')
check(not h('ssh-enable', on='yes')['ok'], 'SSH on with a wrong value')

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
seen = {}


def fake_helper():
    """the root helper, as the path unit would start it: the request read, answered by the real handle() on the fake root"""
    req = data / 'helper' / 'request.json'
    while proc.poll() is None:
        if req.exists():
            seen['mode'] = stat.S_IMODE(req.stat().st_mode)
            body = json.loads(req.read_text())
            seen.setdefault('bodies', []).append(body)
            req.unlink()
            ans = H.handle(body, root=str(root), run=run, run_in=run_in, run_out=run_out)
            (data / 'helper' / 'result.json.tmp').write_text(json.dumps(ans))
            os.replace(data / 'helper' / 'result.json.tmp', data / 'helper' / 'result.json')
        time.sleep(0.05)


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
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
    CSRF[0] = s.get('csrf') or 'x'
    code, st = web('/system/ssh')
    check(code == 200 and [u['name'] for u in st.get('users', [])] == ['admin'], 'GET /system/ssh: %s %r' % (code, st))
    code, r = web('/system/ssh', {'action': 'user-add', 'args': {'name': 'eva', 'password': 'eva secret 123', 'sudo': False}, 'password': 'wrong'})
    check(code == 403, 'a change with a wrong admin password: %s' % code)
    code, r = web('/system/ssh', {'action': 'user-add', 'args': {'name': 'eva', 'password': 'eva secret 123', 'sudo': False}, 'password': 'admin pass 12'})
    check(code == 200 and 'eva' in [u['name'] for u in r.get('users', [])], 'a user added through the gateway: %s %r' % (code, r))
    check(seen.get('mode') == 0o600, 'the request file is 0600: %r' % seen.get('mode'))
    check(not (data / 'helper' / 'request.json').exists(), 'the request (with the password) is gone')
    code, r = web('/system/ssh', {'action': 'rm-rf', 'args': {}, 'password': 'admin pass 12'})
    check(code == 400, 'an action the gateway does not pass on: %s' % code)
    check('eva secret 123' not in ''.join(OUT) and 'admin pass 12' not in ''.join(OUT), 'no password in the log')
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
print('review593_pizero_ssh: all good')
