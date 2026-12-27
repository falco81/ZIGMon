#!/usr/bin/env python3
"""(5.93.3, gateway 1.15.3) Air between the windows: on a Raspberry Pi gateway's System page the users' card sat right on
the SSH / Add a user grid above it, its borders touching ("nejsou mezery mezi okny"), and the Root login list was the
browser's bare box. Checks every page (test/review5933_gaps.js): two cards, grids or banners one under the other are at
least 8 px apart, a button is not glued to the next field's label, no list box or text area keeps the browser's look -

  * a gateway's web page, every page in its menu: esp32/tests/webmock.py "app" (an ESP32-S3) and "slzb" (an
    SLZB-06Mg26U), and the real Linux build of a Raspberry Pi Zero 2 W (ZGW_PI_FAKE: its HAT faked), whose System page
    has the root helper and the SSH and users cards;
  * ZIGMon: every tab, every Settings section, every section of a Pi's and an ESP32-S3's sheet (test/mockesp.py).

    TMPDIR=/tmp/claude-0/esptmp python3 test/review5933_gaps.py < /dev/null
    SHOTS=/some/dir ...                                     # keeps the screenshots

Fails before 5.93.3. Ports 25970-25976. Every name and address is made up.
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
import urllib.error
import urllib.request
import ssl
import http.cookiejar
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-gaps-'))
MOCK, PI, API_PORT, GW1_PORT, GW2_PORT, PHP_PORT = 25970, 25971, 25972, 25973, 25974, 25975
GW1, GW2 = 'c0c0c0c0c3e1', 'c0c0c0c0c3e2'
SHOTS = os.environ.get('SHOTS') or ''
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)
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


def port_up(port):
    return until(lambda: socket.create_connection(('127.0.0.1', port), 0.2).close() or True, 20)


node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
if not node_path or not (Path(node_path) / 'playwright').exists():
    print('no playwright here')
    sys.exit(1)


def walk(cfg, least):
    got = subprocess.run(['node', str(HERE / 'test' / 'review5933_gaps.js')], capture_output=True, text=True, timeout=1500,
                         cwd=str(W), stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b_ in res.get('bad') or []:
        check(False, b_)
    check(res.get('checked', 0) >= least, '%s: pages looked at: %r' % (cfg.get('label') or cfg['kind'], res.get('checked')))
    print('  %s: %d checks, %d boxes and fields' % (cfg.get('label') or cfg['kind'], res.get('checked', 0), res.get('seen', 0)))


procs = []
try:
    # -- a gateway's own pages: the web mock (an ESP32-S3, an SLZB) -------------------------------------------------------
    web = W / 'gwweb'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for mode in ('app', 'slzb'):
        p = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(MOCK), mode],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                             env=dict(os.environ, WEB_DIR=str(web)))
        procs.append(p)
        port_up(MOCK)
        walk({'kind': 'gw', 'label': mode, 'base': 'http://127.0.0.1:%d' % MOCK, 'shots': SHOTS}, 8)
        p.terminate()
        p.wait(5)
        procs.remove(p)
        time.sleep(0.5)

    # -- a Raspberry Pi Zero 2 W: the real Linux build ------------------------------------------------------------------
    r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                       env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-gaps')))
    if check(r.returncode == 0, 'the Linux build: ' + (r.stdout + r.stderr)[-800:]):
        fake = W / 'hat'
        fake.mkdir()
        (fake / 'asound-cards').write_text(' 0 [sndrpihifiberry]: RPi-simple - snd_rpi_hifiberry_dac\n')
        (fake / 'buttons').write_text('')
        env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(PI), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
                   ZGW_PI_FAKE=str(fake), ZGW_AUDIO_SINK=str(W / 'sink'))
        (W / 'sink').mkdir()
        pi = subprocess.Popen([r.stdout.strip().splitlines()[-1]], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, env=env)
        procs.append(pi)
        # the root helper on a made-up root (as test/review593_pizero_ssh.py): the System page draws the SSH and users cards
        import importlib.util
        spec = importlib.util.spec_from_file_location('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
        H = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(H)
        root = W / 'root'
        (root / 'etc').mkdir(parents=True)
        (root / 'home' / 'pat').mkdir(parents=True)
        (root / 'etc/passwd').write_text('root:x:0:0:root:/root:/bin/bash\npat:x:1000:1000::/home/pat:/bin/bash\n')
        (root / 'etc/group').write_text('sudo:x:27:pat\nusers:x:100:\n')
        (root / 'etc/shadow').write_text('root:*:19000:0:99999:7:::\npat:$y$fake:19000:0:99999:7:::\n')

        def fake_helper():
            req = W / 'gw' / 'helper' / 'request.json'
            while pi.poll() is None:
                if req.exists():
                    try:
                        body = json.loads(req.read_text())
                        req.unlink()
                        ans = H.handle(body, root=str(root), run=lambda a: 0, run_in=lambda a, t: 0, run_out=lambda a: 'active\n')
                    except Exception as e:                  # noqa: BLE001
                        ans = {'ok': False, 'error': str(e)}
                    (W / 'gw' / 'helper' / 'result.json.tmp').write_text(json.dumps(ans))
                    os.replace(W / 'gw' / 'helper' / 'result.json.tmp', W / 'gw' / 'helper' / 'result.json')
                time.sleep(0.05)
        threading.Thread(target=fake_helper, daemon=True).start()
        port_up(PI)
        ctx = ssl.create_default_context()
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx),
                                         urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
        q = urllib.request.Request('https://127.0.0.1:%d/api/setup' % PI, data=json.dumps({'password': 'admin pass 12'}).encode(),
                                   headers={'Content-Type': 'application/json', 'X-Gw-Csrf': 'x'}, method='POST')
        until(lambda: op.open(q, timeout=10).status == 200, 15)
        walk({'kind': 'gw', 'label': 'pi', 'base': 'https://127.0.0.1:%d' % PI, 'password': 'admin pass 12', 'shots': SHOTS}, 8)

    # -- ZIGMon: every tab, Settings section and gateway sheet section ---------------------------------------------------
    sys.argv = ['zigmon']
    sys.path.insert(0, str(HERE))
    import zigmon                                           # noqa: E402
    import mockesp                                          # noqa: E402
    zigmon.log = lambda *a, **k: None
    zigmon.load_config()
    (W / 'state').mkdir()
    zigmon.CONFIG.update({
        'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
        'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
        'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
        'heating_enforce': 'never'})
    d = zigmon.Daemon()
    d.notify = lambda *a, **k: None
    api = zigmon.ApiServer(d)
    api.start()
    time.sleep(0.3)
    g1 = mockesp.FakeGateway(GW1_PORT, name='Shelf Pi', gw_id=GW1, fw='1.15.2', model='linux', board='rpi-zero2w').start()
    g2 = mockesp.FakeGateway(GW2_PORT, name='Hall S3', gw_id=GW2, fw='1.15.2').start()

    def call(path, body=None, session=None):
        h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
        if session:
            h['X-Zigmon-Session'] = session
        req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                     data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
        try:
            with urllib.request.urlopen(req, timeout=60) as rr:
                return rr.status, json.loads(rr.read() or b'{}')
        except urllib.error.HTTPError as e:
            return e.code, {}

    PASSWORD = 'owner pass 12'
    d.account_add('owner', 'admin', PASSWORD, must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORD})[1].get('token') or ''
    for gw, port, name in ((g1, GW1_PORT, 'Shelf Pi'), (g2, GW2_PORT, 'Hall S3')):
        call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                          'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: d._esp_rt_of(GW1).get('online') and d._esp_rt_of(GW2).get('online'), 15), 'both gateways online')
    zweb = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(zweb))
    tx = (zweb / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (zweb / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(zweb)], cwd=str(zweb), stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    procs.append(php)
    port_up(PHP_PORT)
    walk({'kind': 'zigmon', 'base': 'http://127.0.0.1:%d' % PHP_PORT, 'password': PASSWORD, 'gws': [GW1, GW2], 'shots': SHOTS}, 40)
    for g in (g1, g2):
        g.stop()
finally:
    for p in procs:
        try:
            p.terminate()
            p.wait(5)
        except Exception:                                   # noqa: BLE001
            p.kill()
    shutil.rmtree(W, ignore_errors=True)

print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('review5933_gaps: all good')
