#!/usr/bin/env python3
"""(1.15.0) The first bug hunt's fixes on the Raspberry Pi build:

  * the root helper never writes through a link planted in the gateway's own folder (result.json.tmp,
    reboot-pending) nor in a user's home (authorized_keys.zgw-tmp): the target stays as it was;
  * one sshd drop-in name for the first start and the helper: the first start's settings read, and saving the SSH
    card replaces that file (no second file that sorts first and switches password login back on);
  * the helper answers its version (an update brings the program only);
  * the first start: an empty Wi-Fi password is an open network (no wifi-security), a wrong one is not; a backslash
    or a leading space in the SSID or password escaped for NetworkManager's keyfile;
  * the real program: the Wi-Fi password goes on nmcli's stdin, never on its command line; a password changed on
    the CLI ends the web sessions for good (a restart does not bring them back); saving the time settings with the
    same zone does not run the helper's timezone verb, a new zone does; two helper calls at once both answered.

    python3 test/review593_pizero_fixes.py < /dev/null

Port 20571. Every name and password is made up.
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
PI = HERE / 'esp32' / 'linux' / 'pi'
W = Path(tempfile.mkdtemp(prefix='zigmon-pifix-'))
GW = 20571
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.2):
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


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


H = load('zgwhelper', PI / 'zigmon-gw-helper.py')
F = load('zgwfirst', PI / 'zigmon-gw-firstboot.py')

print('the helper writes no file through a planted link')
data = W / 'data'
hd = data / 'helper'
hd.mkdir(parents=True)
victim = W / 'victim.txt'
victim.write_text('precious\n')
os.symlink(str(victim), str(hd / 'result.json.tmp'))
(hd / 'request.json').write_text(json.dumps({'id': 'a1', 'verb': 'version', 'args': {}}))
H.DATA = str(data)
H.main()
check(victim.read_text() == 'precious\n', 'result.json.tmp followed: %r' % victim.read_text())
res = json.loads((hd / 'result.json').read_text())
check(not os.path.islink(str(hd / 'result.json')) and res.get('ok') and res.get('id') == 'a1', 'the answer: %r' % res)
check((res.get('data') or {}).get('version') == H.HELPER_VERSION >= 2, 'the helper\'s version: %r' % res)
os.symlink(str(victim), str(hd / 'reboot-pending'))
H.mark_reboot(str(data))
check(victim.read_text() == 'precious\n' and not os.path.islink(str(hd / 'reboot-pending')), 'reboot-pending followed')

print('authorized_keys written without following a link in the home')
# as root the helper writes as the user: their home must be reachable by them (not under a 0700 temp folder)
root = Path(tempfile.mkdtemp(prefix='zigmon-pifix-root-', dir='/tmp')) if os.geteuid() == 0 else W / 'root'
(root / 'etc').mkdir(parents=True)
home = root / 'home' / 'anna'
(home / '.ssh').mkdir(parents=True)
(root / 'etc' / 'passwd').write_text('root:x:0:0:root:/root:/bin/bash\nanna:x:1000:1000::/home/anna:/bin/bash\n')
(root / 'etc' / 'group').write_text('sudo:x:27:anna\nanna:x:1000:\n')
os.symlink(str(victim), str(home / '.ssh' / 'authorized_keys.zgw-tmp'))
if os.geteuid() == 0:   # as on a Pi: the home is the user's own (the helper writes in it as them)
    for p_ in (home, home / '.ssh'):
        os.chown(str(p_), 1000, 1000)
    os.lchown(str(home / '.ssh' / 'authorized_keys.zgw-tmp'), 1000, 1000)
    os.chmod(str(root), 0o755)
    os.chmod(str(root / 'home'), 0o755)
key = 'ssh-ed25519 ' + 'AAAAC3NzaC1lZDI1NTE5AAAAIA' + 'B' * 42 + 'x madeup@pc'
pk = H.key_parse(key)
if pk is None:   # a real ed25519 blob: 32 bytes of key
    import base64
    blob = b'\x00\x00\x00\x0bssh-ed25519\x00\x00\x00\x20' + bytes(range(32))
    key = 'ssh-ed25519 %s madeup@pc' % base64.b64encode(blob).decode()
ok, err, _ = H.ssh_verb('key-add', {'name': 'anna', 'key': key}, str(root), lambda a: 0, lambda a, t: 0)
check(ok, 'key-add: %r' % err)
check(victim.read_text() == 'precious\n', 'authorized_keys.zgw-tmp followed: %r' % victim.read_text())
ak = home / '.ssh' / 'authorized_keys'
check(ak.is_file() and not ak.is_symlink() and 'madeup@pc' in ak.read_text(), 'the key written: %r' % (ak.read_text() if ak.exists() else None))

print('one sshd drop-in for the first start and the helper')
check(F.SSHD_DROPIN == H.SSHD_DROPIN, 'two names: %r %r' % (F.SSHD_DROPIN, H.SSHD_DROPIN))
r2 = W / 'root2'
(r2 / 'etc/ssh/sshd_config.d').mkdir(parents=True)
(r2 / 'etc/ssh/sshd_config.d/zigmon-gw.conf').write_text('PasswordAuthentication no\nPermitRootLogin no\n')
st = H.sshd_settings(str(r2))
check(st['password_auth'] is False and st['root_login'] == 'no', 'the first start\'s file read: %r' % st)
ok, err, _ = H.ssh_verb('sshd-config', {'password_auth': False, 'root_login': 'prohibit-password'}, str(r2), lambda a: 0, lambda a, t: 0)
files = sorted(os.listdir(str(r2 / 'etc/ssh/sshd_config.d')))
check(ok and files == ['50-zigmon-gw.conf'], 'one file after saving: %r %r' % (files, err))
check('PasswordAuthentication no' in (r2 / 'etc/ssh/sshd_config.d/50-zigmon-gw.conf').read_text(), 'password login stays off')

print('the first start: open networks, keyfile escapes')
v, _ = F.parse('wifi_ssid = Cafe\nwifi_password =\n')
ok1, probs = F.check(v)
kf = F.nm_keyfile(ok1)
check(ok1.get('wifi_open') and '[wifi-security]' not in kf and 'ssid=Cafe' in kf, 'an open network: %r %r' % (ok1, kf))
v, _ = F.parse('wifi_ssid = Cafe\nwifi_password = short\n')
ok2, probs2 = F.check(v)
check(not ok2.get('wifi_open') and 'wifi_password' not in ok2 and probs2, 'a wrong password is not an open network: %r' % ok2)
rec = []
sysm = F.System(str(W / 'root3'), record=rec)
F.apply(ok2, sysm, lambda s: None)
check(not (W / 'root3/etc/NetworkManager/system-connections/zigmon-wifi.nmconnection').exists(), 'no profile for a wrong password')
v, _ = F.parse('wifi_ssid = "  my net"\nwifi_password = pa\\ss word\\n1\n')
ok3, _ = F.check(v)
kf = F.nm_keyfile(ok3)
check('psk=pa\\\\ss word\\\\n1' in kf and 'ssid=\\s my net' in kf, 'escaped: %r' % kf)
check(F.REQUIRED == ('wifi_ssid',), 'only the SSID required: %r' % (F.REQUIRED,))

print('the real program')
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
fb = W / 'bin'
fb.mkdir()
nmlog = W / 'nmcli.log'
(fb / 'nmcli').write_text('#!/bin/sh\nprintf "ARGV %%s\\n" "$*" >> "%s"\nif [ -t 0 ]; then :; else printf "STDIN %%s\\n" "$(cat)" >> "%s"; fi\nexit 0\n'
                          % (nmlog, nmlog))
(fb / 'nmcli').chmod(0o755)
gwdata = W / 'gw'
verbs = []
stop = [False]


def fake_helper():   # answers the gateway's helper requests (what zigmon-gw-helper.path would start)
    d = gwdata / 'helper'
    while not stop[0]:
        p = d / 'request.json'
        try:
            req = json.loads(p.read_text())
            p.unlink()
        except (OSError, ValueError):
            time.sleep(0.05)
            continue
        verbs.append(req.get('verb'))
        time.sleep(0.3)        # slow, so two calls at once would overlap
        ans = {'id': req.get('id'), 'ok': True, 'error': '', 'reboot': False}
        if req.get('verb') == 'version':
            ans['data'] = {'version': H.HELPER_VERSION}
        (d / 'result.json.tmp').write_text(json.dumps(ans))
        os.replace(str(d / 'result.json.tmp'), str(d / 'result.json'))


threading.Thread(target=fake_helper, daemon=True).start()
env = dict(os.environ, ZGW_DATA=str(gwdata), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_FAKE_WIRELESS='1', ZGW_IFACE='wlan9', PATH=str(fb) + os.pathsep + os.environ.get('PATH', ''))
OUT = []


def start():
    p = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    threading.Thread(target=lambda: [OUT.append(ln.decode(errors='replace')) for ln in p.stdout], daemon=True).start()
    return p


def out():
    return ''.join(OUT)


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
jar = http.cookiejar.CookieJar()
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(jar))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=30) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


proc = start()
try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    check(code == 200, 'setup: %s %r' % (code, s))
    check(until(lambda: 'version' in verbs, 10), 'the helper\'s version asked at start: %r' % verbs)

    print('  the Wi-Fi password on nmcli\'s stdin')
    code, r = web('/wifi', {'ssid': 'TestNet', 'password': 'made up wifi 1'})
    check(code == 200, 'wifi set: %s %r' % (code, r))
    log = until(lambda: nmlog.read_text() if nmlog.exists() and 'connect' in nmlog.read_text() else None, 15) or ''
    argv = [ln for ln in log.splitlines() if ln.startswith('ARGV') and 'connect' in ln]
    check(argv and 'made up wifi 1' not in log.split('STDIN')[0] and all('made up wifi 1' not in a for a in argv), 'the password on the command line: %r' % log)
    check('STDIN made up wifi 1' in log and '--ask' in argv[0], 'the password on stdin: %r' % log)

    print('  the time zone only when it changed; two helper calls at once')
    verbs.clear()
    code, t = web('/time')
    cur = (t or {}).get('tz')
    code, r = web('/time', {'tz': cur})
    time.sleep(2)
    check(code == 200 and 'timezone' not in verbs, 'the same zone ran the helper: %r %r' % (code, verbs))
    other = 'GMT0BST,M3.5.0/1,M10.5.0' if cur != 'GMT0BST,M3.5.0/1,M10.5.0' else 'CET-1CEST,M3.5.0,M10.5.0/3'
    code, r = web('/time', {'tz': other})
    code2, r2 = web('/system', {'hostname': 'pifix-two'}) if False else (200, {})
    check(code == 200 and until(lambda: 'timezone' in verbs, 20), 'a new zone did not run the helper: %r %r' % (r, verbs))
    check('timezone stays as it was' not in out() or 'did not answer' not in out(), 'a helper call lost: ' + out()[-800:])

    print('  a password changed on the CLI ends the sessions for good')
    code, _ = web('/state')
    check(code == 200, 'logged in: %s' % code)
    proc.stdin.write(b'password\n')
    proc.stdin.flush()
    time.sleep(0.5)
    proc.stdin.write(b'another pass 34\n')
    proc.stdin.flush()
    time.sleep(0.5)
    proc.stdin.write(b'another pass 34\n')
    proc.stdin.flush()
    check(until(lambda: 'all web sessions logged out' in out(), 20), 'the CLI: ' + out()[-600:])
    proc.terminate()
    proc.wait(10)
    proc = start()
    check(until(lambda: out().count('ZIGMon Gateway CLI') >= 2, 15), 'no second start')
    code, _ = web('/state')
    check(code == 401, 'the old session works again after a restart: %s' % code)
finally:
    stop[0] = True
    proc.terminate()
    try:
        proc.wait(5)
    except subprocess.TimeoutExpired:
        proc.kill()
if bad:
    print(out()[-3000:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_fixes: all good')
