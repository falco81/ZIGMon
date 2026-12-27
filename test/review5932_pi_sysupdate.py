#!/usr/bin/env python3
"""(Pi, helper 3, ZIGMon 5.93.2) An update over the air brings the root helper and the system files too: the program
carries them (esp32/linux/pi/sysbundle.py, compiled in by esp32/linux/build.sh) and the root helper puts them in place
(verb system-update) - but only from a program root has checked itself:

  * the helper (a fake root, a made-up release key): a program in an update slot is taken only when firmware.json kept
    beside the slots names its SHA-256 and size and is signed by a release key; the installed program
    (/opt/zigmon-gw/zigmon-gw) only when root owns it and nobody else may write it; refused: a bad signature, a
    manifest naming another image, none at all, a bundle changed after it was made, a file name not on the helper's
    list (../ and the like), a lower helper version, a slot that is not app0/app1/base, a slot that is a link; every
    file to its fixed place with its mode, written beside it and renamed over it, the helper itself last, the units
    reloaded only when one changed, a second run changes nothing; the version verb reports what it put in;
  * the build: the real program carries the bundle, the same files as esp32/linux/pi (and the gateway's unit), the
    helper version the firmware expects (GW_PI_HELPER_VERSION);
  * the gateway (the real program on a fake root, the real helper's handle() as the path unit would start it): at start
    it has the helper put its files in (System page: /api/system/helper "updated", then "current"); an old helper
    ("not something the helper does") gets "old" and the one command to put the new helper in by hand; the signed
    firmware.json sent with an image (ZIGMon's begin: manifest, manifest_sig) is kept beside the slots, a tampered one
    is not;
  * ZIGMon: a Raspberry Pi build fetched from GitHub keeps its signed firmware.json (never in the page's view) and
    sends it with the image's begin; an ESP image's begin carries none.

Fails before: the helper had no system-update, the program no bundle, nothing kept the signed manifest.

    python3 test/review5932_pi_sysupdate.py < /dev/null

Port 20593. Every key, name and address is made up; the release's private key is never used.
"""
import base64
import hashlib
import http.cookiejar
import importlib.util
import json
import os
import shutil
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
W = Path(tempfile.mkdtemp(prefix='zigmon-pisys-'))
GW = 20593
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


H = load('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
SB = load('zgwsysbundle', HERE / 'esp32' / 'linux' / 'pi' / 'sysbundle.py')

# two throwaway Ed25519 keys: one "release key" the helper trusts here, one it does not
keys = W / 'keys'
keys.mkdir()
for k in ('good', 'other'):
    subprocess.run(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', str(keys / (k + '.pem'))], check=True, capture_output=True)
    subprocess.run(['openssl', 'pkey', '-in', str(keys / (k + '.pem')), '-pubout', '-out', str(keys / (k + '.pub'))],
                   check=True, capture_output=True)
TRUST = {'test-release': (keys / 'good.pub').read_text()}


def sign(key, data):
    m = keys / 'msg'
    m.write_bytes(data)
    r = subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', str(keys / (key + '.pem')), '-rawin', '-in', str(m)],
                       check=True, capture_output=True)
    return r.stdout


def repo_files():
    return {n: Path(p).read_bytes() for n, p in SB.sources().items()}


def program(bundle, head=b'\x7fELF' + b'\x02' * 60, tail=b'\x00' * 300):
    return head + os.urandom(2000) + bundle + tail


def manifest(sha, size, version='9.9.9'):
    return json.dumps({'product': 'ZIGMon Gateway', 'version': version, 'builds': [],
                       'large_builds': [{'file': 'x.bin', 'chip': 'linux', 'board': 'rpi-zero2w', 'size': size, 'sha256': sha}]}).encode()


calls = []


def run(argv):
    calls.append(list(argv))
    return 0


def fresh_root(name):
    root = W / name
    (root / 'var/lib/zigmon-gw/fw').mkdir(parents=True)
    (root / 'opt/zigmon-gw').mkdir(parents=True)
    return root


def put_slot(root, blob, slot='app1', man=None, sig=None):
    fw = root / 'var/lib/zigmon-gw/fw'
    (fw / slot).write_bytes(blob)
    sha = hashlib.sha256(blob).hexdigest()
    if man is not None:
        (fw / ('signed-%s.json' % sha)).write_bytes(man)
        (fw / ('signed-%s.json.sig' % sha)).write_bytes(sig)
    return sha


def update(root, slot='app1'):
    return H.system_update({'slot': slot}, root=str(root), run=run, keys=TRUST)


try:
    files = repo_files()
    bundle = H.bundle_make(files, H.HELPER_VERSION)

    print('the helper: a signed update slot')
    root = fresh_root('r1')
    blob = program(bundle)
    sha = hashlib.sha256(blob).hexdigest()
    man = manifest(sha, len(blob))
    put_slot(root, blob, man=man, sig=sign('good', man))
    order = []
    real_put = H.put_root_file
    H.put_root_file = lambda r, rel, data, mode: (order.append(rel), real_put(r, rel, data, mode))[1]
    calls.clear()
    ok, err, data = update(root)
    H.put_root_file = real_put
    check(ok and not err, 'a signed program refused: %r' % err)
    for name, (rel, mode) in H.SYSTEM_FILES.items():
        p = root / rel
        check(p.is_file() and p.read_bytes() == files[name] and stat.S_IMODE(p.stat().st_mode) == mode,
              '%s not put in place (or its mode) at %s' % (name, rel))
    order = [o for o in order if not o.startswith('var/lib/zigmon-gw-helper/')]   # its own record of what it did comes after
    check(order and order[-1] == 'opt/zigmon-gw/zigmon-gw-helper.py', 'the helper itself not written last: %r' % order)
    check(['systemctl', 'daemon-reload'] in calls and ['systemctl', 'reload', 'dbus'] in calls
          and calls[-1] == ['systemctl', 'restart', 'zigmon-gw-helper.path'], 'the units not reloaded (the path unit last): %r' % calls)
    check(data and 'test-release' in data.get('from', '') and '9.9.9' in data.get('from', '') and sorted(data['changed']) == sorted(files),
          'what it says it did: %r' % data)
    check(not list(root.rglob('*.zgw-new')), 'a half-written file left behind')
    calls.clear()
    ok, err, data = update(root)
    check(ok and data['changed'] == [] and calls == [], 'a second run changed something: %r %r' % (data, calls))
    v = H.handle({'id': '1', 'verb': 'version', 'args': {}}, root=str(root), run=run)
    check(v['ok'] and v['data']['version'] == H.HELPER_VERSION and v['data']['bundle'] == data['bundle'] and len(data['bundle']) == 64,
          'the version verb does not report the bundle put in: %r' % v)
    a = H.handle({'id': '2', 'verb': 'system-update', 'args': {'slot': 'app1'}}, root=str(root), run=run)
    check(not a['ok'] and 'release key' in a['error'], 'handle() took a program without the real release key: %r' % a)

    print('the helper: refused')
    def refused(root, why, slot='app1'):
        before = {p: p.read_bytes() for p in root.rglob('*') if p.is_file() and 'var/lib/zigmon-gw' not in str(p)}
        ok, err, _ = update(root, slot)
        after = {p: p.read_bytes() for p in root.rglob('*') if p.is_file() and 'var/lib/zigmon-gw' not in str(p)}
        check(not ok and after == before, '%s: taken (%r) or a file written' % (why, err))
        return err

    r = fresh_root('bad-sig')
    put_slot(r, blob, man=man, sig=sign('other', man))
    check('not signed' in refused(r, 'a manifest signed by another key'), 'its words')
    r = fresh_root('other-image')
    other = manifest(hashlib.sha256(b'another program').hexdigest(), len(blob))
    put_slot(r, blob, man=other, sig=sign('good', other))
    check('does not name this program' in refused(r, 'a manifest naming another image'), 'its words')
    r = fresh_root('no-manifest')
    put_slot(r, blob)
    check('no signed firmware.json' in refused(r, 'no manifest'), 'its words')
    # (1.15.3) the page: a current helper whose program merely came without the signed list is "Helper in place",
    # a calm note that the other files come with the next update - not a warning
    appjs = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text()
    check("'Helper in place', 'ok'" in appjs and 'st.helper >= st.bundled' in appjs and 'no signed firmware' in appjs
          and "banner('info', 'info', h('b', 'Nothing to do. ')" in appjs, 'the page calms a current helper without the signed list')
    r = fresh_root('tampered')
    i = blob.find(H.BUNDLE_MAGIC) + len(H.BUNDLE_MAGIC) + 36 + 100
    t = bytearray(blob)
    t[i] ^= 1
    t = bytes(t)
    tm = manifest(hashlib.sha256(t).hexdigest(), len(t))
    put_slot(r, t, man=tm, sig=sign('good', tm))           # signed as it is now: the bundle's own digest still refuses it
    check('no system bundle' in refused(r, 'a bundle changed after it was made'), 'its words')
    # a name off the list, with every digest made right
    idx = json.dumps({'format': 1, 'helper_version': H.HELPER_VERSION,
                      'files': [{'name': '../../etc/evil', 'size': 3, 'sha256': hashlib.sha256(b'bad').hexdigest()}]}).encode()
    payload = len(idx).to_bytes(4, 'big') + idx + b'bad'
    evil = H.BUNDLE_MAGIC + len(payload).to_bytes(4, 'big') + hashlib.sha256(payload).digest() + payload
    try:
        H.bundle_find(program(evil))
        check(False, 'a file name off the list read')
    except ValueError as e:
        check('does not put anywhere' in str(e), 'its words: %s' % e)
    try:
        H.bundle_make({'../x': b'1'}, 3)
        check(False, 'bundle_make took a name off the list')
    except ValueError:
        pass
    r = fresh_root('down')
    low = program(H.bundle_make(files, H.HELPER_VERSION - 1))
    lm = manifest(hashlib.sha256(low).hexdigest(), len(low))
    put_slot(r, low, man=lm, sig=sign('good', lm))
    check('no downgrade' in refused(r, 'a lower helper version'), 'its words')
    for s in ('../app1', 'app2', '', None, 'fw/app1'):
        ok, err, _ = H.system_update({'slot': s}, root=str(root), run=run, keys=TRUST)
        check(not ok and 'slot' in err, 'a slot %r taken' % s)
    r = fresh_root('link')
    target = W / 'elsewhere.bin'
    target.write_bytes(blob)
    (r / 'var/lib/zigmon-gw/fw/app1').symlink_to(target)
    (r / ('var/lib/zigmon-gw/fw/signed-%s.json' % sha)).write_bytes(man)
    (r / ('var/lib/zigmon-gw/fw/signed-%s.json.sig' % sha)).write_bytes(sign('good', man))
    refused(r, 'a slot that is a link')

    print('the helper: the installed program')
    r = fresh_root('base')
    (r / 'opt/zigmon-gw/zigmon-gw').write_bytes(blob)
    os.chmod(r / 'opt/zigmon-gw/zigmon-gw', 0o755)
    if os.geteuid() == 0:
        ok, err, data = update(r, 'base')
        check(ok and 'installed by root' in data['from'] and (r / 'opt/zigmon-gw/zigmon-gw-helper.py').is_file(),
              'the installed program not taken: %r' % err)
        r2 = fresh_root('base-open')
        (r2 / 'opt/zigmon-gw/zigmon-gw').write_bytes(blob)
        os.chmod(r2 / 'opt/zigmon-gw/zigmon-gw', 0o777)
        check('root\'s own' in refused(r2, 'an installed program anyone may write', 'base'), 'its words')

    print('the build')
    r_ = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                        env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
    if not check(r_.returncode == 0, 'build: ' + (r_.stdout + r_.stderr)[-1500:]):
        sys.exit(1)
    BIN = r_.stdout.strip().splitlines()[-1]
    real = Path(BIN).read_bytes()
    idx, got = H.bundle_find(real)
    check(idx['helper_version'] == H.HELPER_VERSION and got == files, 'the program does not carry the system files of this tree')
    hdr = (HERE / 'esp32/linux/include/linux_platform.h').read_text()
    check('#define GW_PI_HELPER_VERSION %d' % H.HELPER_VERSION in hdr, 'the firmware expects another helper version')
    gid = hashlib.sha256(json.dumps(idx, sort_keys=True).encode()).hexdigest()
    sys.path.insert(0, str(HERE / 'tools'))
    import esp32_fw_dist                                    # noqa: E402
    check(esp32_fw_dist.pi_bundle_problems(Path(BIN)) == [], 'the dist check refuses the program just built')
    plain = W / 'plain.bin'
    plain.write_bytes(b'\x7fELF' + b'\x00' * 4000)
    check(esp32_fw_dist.pi_bundle_problems(plain), 'the dist check takes a Raspberry Pi program without the bundle')

    print('the gateway')
    groot = fresh_root('gw')
    base = groot / 'opt/zigmon-gw/zigmon-gw'
    shutil.copy(BIN, base)
    os.chmod(base, 0o755)
    data_dir = groot / 'var/lib/zigmon-gw'
    mode = {'old': False}
    gcalls = []

    def grun(argv):
        gcalls.append(list(argv))
        return 0

    env = dict(os.environ, ZGW_DATA=str(data_dir), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
               ZGW_BASE=str(base), ZGW_SYSSYNC_DELAY='1')
    proc = subprocess.Popen([str(base)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    OUT = []
    threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()

    def fake_helper():
        req = data_dir / 'helper' / 'request.json'
        while proc.poll() is None:
            if req.exists():
                try:
                    body = json.loads(req.read_text())
                except ValueError:
                    time.sleep(0.02)
                    continue
                req.unlink()
                if mode['old'] and body.get('verb') not in ('ssh-status',):
                    ans = {'id': body.get('id'), 'ok': False, 'error': 'not something the helper does', 'reboot': False}
                elif body.get('verb') == 'system-update':
                    ok, err, dd = H.system_update(body.get('args') or {}, root=str(groot), run=grun, keys=TRUST)
                    ans = {'id': body.get('id'), 'ok': ok, 'error': err, 'reboot': False}
                    if dd is not None:
                        ans['data'] = dd
                else:
                    ans = H.handle(body, root=str(groot), run=grun)
                (data_dir / 'helper' / 'result.json.tmp').write_text(json.dumps(ans))
                os.replace(data_dir / 'helper' / 'result.json.tmp', data_dir / 'helper' / 'result.json')
            time.sleep(0.05)

    threading.Thread(target=fake_helper, daemon=True).start()
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
    CSRF = ['x']

    def web(path, body=None):
        q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                                   headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
        try:
            with op.open(q, timeout=90) as x:
                return x.status, json.loads(x.read() or b'{}')
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b'{}')
        except OSError:
            return 0, {}

    def until(fn, secs=30.0):
        end = time.time() + secs
        while time.time() < end:
            try:
                got = fn()
            except Exception:                               # noqa: BLE001
                got = None
            if got:
                return got
            time.sleep(0.3)
        return None

    try:
        check(until(lambda: 'ZIGMon Gateway CLI' in ''.join(OUT), 20), 'no start: ' + ''.join(OUT)[-500:])
        code, s = web('/setup', {'password': 'admin pass 12'})
        CSRF[0] = s.get('csrf') or 'x'
        st = until(lambda: (lambda c, b: b if b.get('state') == 'updated' else None)(*web('/system/helper')), 40)
        check(st is not None, 'the start did not put the system files in: %r' % (web('/system/helper'),))
        if st:
            check(st['slot'] == 'base' and st['bundled'] == H.HELPER_VERSION and st['bundle_id'] == gid and st['installed'] == gid
                  and st['helper'] == H.HELPER_VERSION, 'what the page is told: %r' % st)
        for name, (rel, _m) in H.SYSTEM_FILES.items():
            check((groot / rel).is_file() and (groot / rel).read_bytes() == files[name], '%s not in the fake root' % name)
        check('the root helper put in the system files' in ''.join(OUT), 'not in the log')
        code, st = web('/system/helper', {})
        check(code == 200 and st.get('state') == 'current' and not st.get('command'), 'checked again: %r' % st)
        mode['old'] = True
        code, st = web('/system/helper', {})
        cmd = st.get('command') or ''
        check(code == 200 and st.get('state') == 'old' and st.get('helper') == 1, 'an old helper: %r' % st)
        check(cmd.startswith('sudo curl -fsSL -o /opt/zigmon-gw/zigmon-gw-helper.py https://')
              and cmd.endswith('/esp32/linux/pi/zigmon-gw-helper.py && sudo systemctl restart zigmon-gw'), 'the command: %r' % cmd)
        mode['old'] = False

        print('the gateway: the signed firmware.json sent with an image')
        dman, dsig = HERE / 'esp32/dist/firmware.json', HERE / 'esp32/dist/firmware.json.sig'
        if dman.is_file() and dsig.is_file():
            mb = dman.read_bytes()
            pi = [b for b in json.loads(mb).get('large_builds', []) if b.get('chip') == 'linux' and b.get('board') == 'rpi-zero2w']
            if check(pi, 'the release manifest lists no Raspberry Pi build'):
                b = pi[0]
                kept = data_dir / 'fw' / ('signed-%s.json' % b['sha256'])
                tampered = mb.replace(b'"version"', b'"version" ', 1)
                code, r = web('/fw/begin', {'size': b['size'], 'sha256': b['sha256'], 'version': '9.9.9', 'chip': 'linux',
                                            'manifest': base64.b64encode(tampered).decode(), 'manifest_sig': base64.b64encode(dsig.read_bytes()).decode()})
                check(code == 200, 'begin: %s %r' % (code, r))
                check(not kept.exists(), 'a tampered firmware.json kept')
                web('/fw/abort', {})
                code, r = web('/fw/begin', {'size': b['size'], 'sha256': b['sha256'], 'version': '9.9.9', 'chip': 'linux',
                                            'manifest': base64.b64encode(mb).decode(), 'manifest_sig': base64.b64encode(dsig.read_bytes()).decode()})
                check(code == 200, 'begin: %s %r' % (code, r))
                check(kept.is_file() and kept.read_bytes() == mb and Path(str(kept) + '.sig').read_bytes() == dsig.read_bytes(),
                      'the signed firmware.json not kept beside the slots')
                web('/fw/abort', {})
        else:
            print('  (no signed esp32/dist/firmware.json here: that part left out)')
    finally:
        proc.terminate()
        try:
            proc.wait(10)
        except subprocess.TimeoutExpired:
            proc.kill()

    print('ZIGMon: the signed firmware.json of a Raspberry Pi build')
    sys.path.insert(0, str(HERE))
    sys.argv = ['zigmon']
    import zigmon                                           # noqa: E402
    zigmon.log = lambda *a, **k: None
    zigmon.load_config()
    zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'state_dir': str(W), 'token_file': str(W / 'token'), 'mqtt_host': '',
                          'log_file': '', 'sensors': [], 'plugs': [], 'debug': 0, 'webproxy': 0})
    d = zigmon.Daemon()
    d.notify = lambda *a, **k: None
    img = bytearray(b'\x7fELF\x02\x01\x01' + b'\x00' * 9 + b'\x02\x00\xb7\x00' + b'\x00' * 44)
    img += b'made-up program ' * 64 + b'ZGWFW1|9.9.9|linux|1|1700000000|rpi-zero2w|' + b'\x00' * 64
    img = bytes(img)
    rman = json.loads((HERE / 'esp32/dist/firmware.json').read_text())
    for k in ('builds', 'board_builds', 'radio_builds', 'radio_third_party', 'radio_ti'):
        if k in rman:
            rman[k] = []
    rman['version'] = '9.9.9'
    rman['large_builds'] = [{'file': 'ZigmonGateway-9.9.9-linux-rpi-zero2w.bin', 'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(),
                             'chip': 'linux', 'board': 'rpi-zero2w', 'build': 1700000000, 'fqbn': 'linux-arm64', 'ide': {}}]
    raw_man = json.dumps(rman).encode()
    raw_sig = b'\x01' * 64
    base_url = zigmon.esp_gh_base()
    serve = {base_url + 'firmware.json': raw_man, base_url + 'firmware.json.sig': raw_sig,
             base_url + 'ZigmonGateway-9.9.9-linux-rpi-zero2w.bin': img}

    def fake_get(url, limit, into=None):
        if url not in serve:
            raise OSError('404')
        if into is not None:
            Path(into).write_bytes(serve[url])
            return None
        return serve[url]

    zigmon.esp_gh_get = fake_get
    d.upgrade_helper = lambda: type('U', (), {'signed_by': staticmethod(lambda a, b: 'test-release')})
    try:
        r = d.esp_fw_github(by='test')
        check(r.get('ok'), 'GitHub fetch: %r' % r)
    except Exception as e:                                  # noqa: BLE001
        check(False, 'GitHub fetch: %s' % e)
    pi = [f for f in d.esp_fw_repo() if f['chip'] == 'linux']
    check(pi and base64.b64decode(pi[0].get('signed_manifest') or '') == raw_man
          and base64.b64decode(pi[0].get('signed_manifest_sig') or '') == raw_sig, 'the Pi entry has no signed firmware.json')
    view = json.dumps(d.esp_fw_view())
    check('signed_manifest' not in view, 'the signed firmware.json in the page\'s view')
    if pi:
        sent = []
        row = {'id': 'a1b2c3d4e5f6', 'name': 'Pi', 'enabled': True}
        d.esp_row = lambda gid: row
        rt = {}
        d._esp_rt_of = lambda gid: rt

        def call(row_, method, path, obj=None, **kw):
            if path == '/hello':
                return 200, {'fw': '1.15.0', 'model': 'linux', 'board': 'rpi-zero2w'}
            if path == '/firmware/begin':
                sent.append(obj)
                raise zigmon.EspError('http', 'stop here', 409)
            return 200, {}

        d._esp_call = call
        batch = {'id': 'b1', 'kind': 'update', 'fw': pi[0]['id'], 'version': '9.9.9', 'chip': 'linux', 'target': '',
                 'board': 'rpi-zero2w', 'origin': 'test', 'at': int(time.time()), 'downgrade': False, 'items': [],
                 'cancel': False, 'done': False, 'parallel': False}
        it = {'gw': row['id'], 'name': 'Pi', 'to': '9.9.9', 'state': 'waiting'}
        try:
            d._esp_fw_one(batch, it)
        except Exception as e:                              # noqa: BLE001
            check(False, '_esp_fw_one: %r' % e)
        check(sent and base64.b64decode(sent[0].get('manifest') or '') == raw_man
              and base64.b64decode(sent[0].get('manifest_sig') or '') == raw_sig, 'the begin carries no signed firmware.json: %r'
              % ([{k: v for k, v in s.items() if 'manifest' not in k} for s in sent],))
finally:
    shutil.rmtree(W, ignore_errors=True)
print('review5932_pi_sysupdate: ' + ('all good' if not bad else '%d FAILED' % len(bad)))
sys.exit(1 if bad else 0)
