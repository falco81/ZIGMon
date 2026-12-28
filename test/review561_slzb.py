#!/usr/bin/env python3
"""5.61: the gateway firmware's board profiles (the SMLIGHT SLZB-06Mg26U next to the generic ESP32-S3) -
ZIGMon's side, against a fake GitHub (HTTPS, a CA of the test's own) and two fake gateways.

  * the marker's sixth field: an SLZB image is that board's, an image without one is the generic board's;
  * firmware.json: "builds" (the generic builds, one per chip - what ZIGMon 5.60 and the 1.1.0 firmware
    read) and "board_builds" (the other boards'); esp32/dist/firmware.json as tools/build-firmware.sh
    wrote it is read the same way, and as a 5.60 reader would (no "two builds for esp32s3");
  * Get latest from GitHub keeps one built-in entry per chip AND board;
  * each gateway is offered only the firmware of its chip and board; Update, the auto/bulk choice and an
    install request never pick another board's image; a repository entry of the other board is refused
    for a gateway (and the gateway itself refuses it too);
  * an upload of the same version for another board is not a duplicate;
  * the board in the gateway list (hello's "board"; none said = generic) and in the repository view;
  * the page (web/index.php): the marker read in the browser with its board, the board shown.

    python3 test/review561_slzb.py < /dev/null

Ports 20810 (the fake GitHub), 20811 (the API), 20812 / 20813 (the fake gateways). Every name is made up.
"""
import base64
import hashlib
import json
import os
import re
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-slzb-'))
GH_PORT, API_PORT, GW_PORT, SLZB_PORT = 20810, 20811, 20812, 20813
SLZB = 'slzb-06mg26u'
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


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


for p in (GH_PORT, API_PORT, GW_PORT, SLZB_PORT):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        s.bind(('127.0.0.1', p))
    except OSError:
        print('port %d is busy' % p)
        sys.exit(2)
    finally:
        s.close()

KEYS = W / 'release-keys'
KEYS.mkdir()
REL = W / 'rel.key'
sh(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', str(REL)])
sh(['openssl', 'pkey', '-in', str(REL), '-pubout', '-out', str(KEYS / 'zigmon-release-test.pub')])
CA_KEY, CA, SRV_KEY, SRV = W / 'ca.key', W / 'ca.pem', W / 'srv.key', W / 'srv.pem'
sh(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes', '-days', '2',
    '-subj', '/CN=fake GitHub test CA', '-addext', 'basicConstraints=critical,CA:TRUE',
    '-addext', 'keyUsage=critical,keyCertSign,cRLSign', '-keyout', str(CA_KEY), '-out', str(CA)])
sh(['openssl', 'req', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes', '-subj', '/CN=127.0.0.1',
    '-keyout', str(SRV_KEY), '-out', str(W / 'srv.csr')])
(W / 'ext').write_text('subjectAltName=IP:127.0.0.1,DNS:localhost\nbasicConstraints=critical,CA:FALSE\n'
                       'keyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\n'
                       'subjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid\n')
sh(['openssl', 'x509', '-req', '-in', str(W / 'srv.csr'), '-CA', str(CA), '-CAkey', str(CA_KEY), '-CAcreateserial',
    '-days', '2', '-extfile', str(W / 'ext'), '-out', str(SRV)])
os.environ.update(SSL_CERT_FILE=str(CA), ZIGMON_RELEASE_KEYS=str(KEYS))


def sign(data):
    (W / 'm').write_bytes(data)
    r = subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', str(REL), '-rawin', '-in', str(W / 'm'),
                        '-out', str(W / 's')], capture_output=True)
    assert r.returncode == 0, r.stderr
    return (W / 's').read_bytes()


FILES = {}


class Gh(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        got = FILES.get(self.path.split('?')[0])
        self.send_response(200 if got is not None else 404)
        got = got if got is not None else b'not found'
        self.send_header('Content-Length', str(len(got)))
        self.end_headers()
        self.wfile.write(got)


GH = ThreadingHTTPServer(('127.0.0.1', GH_PORT), Gh)
_ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
_ctx.load_cert_chain(str(SRV), str(SRV_KEY))
GH.socket = _ctx.wrap_socket(GH.socket, server_side=True)
threading.Thread(target=GH.serve_forever, daemon=True).start()
DIST = '/falco81/ZIGMon/esp32/dist/'

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402
import esp32_fw_dist                                        # noqa: E402


def release(version, slzb=True, slzb_marker=SLZB):
    """esp32/dist/ of a release as build-firmware.sh writes it: the generic esp32s3 and esp32c3 builds in
    "builds", the SLZB-06Mg26U's in "board_builds"."""
    for k in [k for k in FILES if k.startswith(DIST)]:
        del FILES[k]
    m = {'product': 'ZIGMon Gateway', 'name': 'ZigmonGateway', 'version': version, 'proto': 1, 'builds': []}
    for chip, size in (('esp32s3', 60000), ('esp32c3', 61000)):
        img = mockesp.fw_image(version, chip=chip, size=size)
        name = 'ZigmonGateway-%s-%s.bin' % (version, chip)
        m['builds'].append({'file': name, 'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(), 'chip': chip,
                            'board': 'generic', 'build': 1764400000, 'fqbn': 'x', 'ide': {}})
        FILES[DIST + name] = img
    if slzb:
        img = mockesp.fw_image(version, chip='esp32s3', size=62000, board=slzb_marker)
        name = 'ZigmonGateway-%s-esp32s3-%s.bin' % (version, SLZB)
        m['board_builds'] = [{'file': name, 'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(), 'chip': 'esp32s3',
                              'board': SLZB, 'build': 1764400001, 'fqbn': 'y', 'ide': {},
                              'factory': {'file': 'f.bin', 'size': 1, 'sha256': '0' * 64, 'offset': 0}}]
        FILES[DIST + name] = img
    m['built_with'] = {'core': 'esp32:esp32@3.3.13', 'arduino_cli': '1.6.0', 'libs': {}}
    raw = (json.dumps(m, indent=1) + '\n').encode()
    FILES[DIST + 'firmware.json'] = raw
    FILES[DIST + 'firmware.json.sig'] = sign(raw)
    return m


# ---- the pure parts -------------------------------------------------------------------------------------------
print('the marker: the board field')
g = zigmon.esp_fw_inspect(mockesp.fw_image('1.2.0', chip='esp32s3'))
s = zigmon.esp_fw_inspect(mockesp.fw_image('1.2.0', chip='esp32s3', board=SLZB))
check(g['board'] == 'generic' and s['board'] == SLZB and s['version'] == '1.2.0' and s['chip'] == 'esp32s3',
      'inspect: %r %r' % (g, s))
check(esp32_fw_dist.inspect_bin_board(mockesp.fw_image('1.2.0', board=SLZB))[4] == SLZB, 'esp32_fw_dist reads the board')
check(esp32_fw_dist.inspect_bin_board(mockesp.fw_image('1.2.0'))[4] == 'generic', 'esp32_fw_dist: no board = generic')
check(zigmon.esp_board(None) == 'generic' and zigmon.esp_board('') == 'generic' and zigmon.esp_board(SLZB) == SLZB
      and zigmon.esp_board('Bad Board') is None, 'esp_board')
check(zigmon.esp_fw_for({'chip': 'esp32s3', 'board': 'generic'}) == 'esp32s3'
      and zigmon.esp_fw_for({'chip': 'esp32s3', 'board': SLZB}) == 'esp32s3 (SMLIGHT SLZB-06Mg26U)', 'esp_fw_for')

# (5.80) the ESP32-C5: its image (chip id 23), the Waveshare kit's board, an S3 marker on a C5 image refused
WS = 'ws-c5-wifi6-kit'
c5 = zigmon.esp_fw_inspect(mockesp.fw_image('1.7.0', chip='esp32c5', board=WS))
check(c5['chip'] == 'esp32c5' and c5['board'] == WS, 'inspect a C5 image: %r' % c5)
check(zigmon.esp_fw_inspect(mockesp.fw_image('1.7.0', chip='esp32c5'))['board'] == 'generic', 'a generic C5 image')
try:
    zigmon.esp_fw_inspect(mockesp.fw_image('1.7.0', chip='esp32s3', chip_id=0x0017))
    check(False, 'an S3 marker on a C5 image is taken')
except ValueError as e:
    check('esp32c5' in str(e), 'the C5 header named: %s' % e)
check(zigmon.esp_fw_for({'chip': 'esp32c5', 'board': WS}) == 'esp32c5 (Waveshare ESP32-C5-WIFI6-KIT)', 'esp_fw_for, the kit')
check(esp32_fw_dist.inspect_bin_board(mockesp.fw_image('1.7.0', chip='esp32c5', board=WS))[1:5:3] == ('esp32c5', WS),
      'esp32_fw_dist reads the C5 kit')

print('firmware.json: builds and board_builds')
man = zigmon.esp_gh_manifest(json.dumps(release('1.2.0')).encode())
pairs = sorted((b['chip'], b['board']) for b in man['builds'])
check(pairs == [('esp32c3', 'generic'), ('esp32s3', 'generic'), ('esp32s3', SLZB)], 'the builds: %r' % pairs)
old = {'product': 'ZIGMon Gateway', 'name': 'ZigmonGateway', 'version': '1.1.0',
       'builds': [{'file': 'a.bin', 'size': 5, 'sha256': 'a' * 64, 'chip': 'esp32s3', 'board': {'board': 'ESP32S3 Dev Module'}}]}
check([b['board'] for b in zigmon.esp_gh_manifest(json.dumps(old).encode())['builds']] == ['generic'],
      'the 1.1.0 manifest (board = Arduino IDE words): generic')
two = release('1.2.0')
two['board_builds'][0]['board'] = 'generic'
try:
    zigmon.esp_gh_manifest(json.dumps(two).encode())
    check(False, 'two generic builds for esp32s3 taken')
except ValueError as e:
    check('two builds for esp32s3' in str(e), 'two builds: %s' % e)
# esp32/dist/firmware.json as committed: as this ZIGMon reads it, and as a 5.60 reader (builds only) would
dist = HERE / 'esp32' / 'dist' / 'firmware.json'
if dist.exists():
    m = json.loads(dist.read_text())
    gen = [b['chip'] for b in m['builds']]
    check(len(gen) == len(set(gen)) and all(b.get('board') == 'generic' for b in m['builds']),
          'esp32/dist: builds[] is one generic build per chip (a 5.60 reader refuses two): %r' % gen)
    # (5.80) and the Waveshare ESP32-C5-WIFI6-KIT's, and a generic ESP32-C5 build
    check(sorted(b['board'] for b in m.get('board_builds', [])) == [SLZB, 'slzb-06u', 'ws-c5-wifi6-kit'], 'esp32/dist: board_builds: %r'
          % [b['board'] for b in m.get('board_builds', [])])
    got = zigmon.esp_gh_manifest(dist.read_bytes())
    # (5.91) the ESP32-WROOM-32's gone
    check(sorted((b['chip'], b['board']) for b in got['builds']) == [('esp32c5', 'generic'), ('esp32c5', 'ws-c5-wifi6-kit'),
                                                                      ('esp32s3', 'generic'), ('esp32s3', SLZB), ('esp32s3', 'slzb-06u')]
          or sorted((b['chip'], b['board']) for b in got['builds']) == [('esp32', 'm5stack-core2'), ('esp32c5', 'generic'),
                                                                        ('esp32c5', 'ws-c5-wifi6-kit'), ('esp32s3', 'generic'),
                                                                        ('esp32s3', SLZB), ('esp32s3', 'slzb-06u')]   # (5.92) + Core2
          or sorted((b['chip'], b['board']) for b in got['builds']) == [('esp32', 'm5stack-core2'), ('esp32c5', 'generic'),
                                                                        ('esp32c5', 'ws-c5-wifi6-kit'), ('esp32s3', 'generic'),
                                                                        ('esp32s3', SLZB), ('esp32s3', 'slzb-06u'),
                                                                        ('linux', 'rpi-zero2w')]   # (5.93) + the Pi
          or sorted((b['chip'], b['board']) for b in got['builds']) == [('esp32', 'm5stack-core2'), ('esp32c5', 'generic'),
                                                                        ('esp32c5', 'ws-c5-wifi6-kit'), ('esp32s3', 'generic'),
                                                                        ('esp32s3', SLZB), ('esp32s3', 'slzb-06u'),
                                                                        ('linux', 'rpi-zero2w'), ('rp2350', 'rpi-pico2w')],   # (5.94) + the Pico 2 W
          'esp32/dist read: %r' % [(b['chip'], b['board']) for b in got['builds']])
    sb = next(b for b in m['board_builds'] if b['board'] == SLZB)
    wb = next(b for b in m['board_builds'] if b['board'] == 'ws-c5-wifi6-kit')
    check(wb['chip'] == 'esp32c5' and wb['file'].endswith('-esp32c5-ws-c5-wifi6-kit.bin') and 'CDCOnBoot=default' in wb['fqbn']
          and wb['factory']['offset'] == 0 and esp32_fw_dist.check_factory((HERE / 'esp32' / 'dist' / wb['factory']['file']).read_bytes(),
                                                                           (HERE / 'esp32' / 'dist' / wb['file']).read_bytes()) is None,
          'the Waveshare C5 build and its factory image (bootloader at 0x2000)')
    check(zigmon.esp_fw_inspect((HERE / 'esp32' / 'dist' / wb['file']).read_bytes())['chip'] == 'esp32c5', 'the C5 kit image is an esp32c5')
    check(sb['file'].endswith('-esp32s3-slzb-06mg26u.bin') and 'CDCOnBoot=cdc' in sb['fqbn'] and 'PSRAM=enabled' in sb['fqbn']
          and sb['factory']['offset'] == 0 and sb['factory']['file'].endswith('-factory.bin'), 'the SLZB build: %r' % sb)
    check(esp32_fw_dist.check() == [], 'esp32_fw_dist check: %r' % esp32_fw_dist.check())
    img = (HERE / 'esp32' / 'dist' / sb['file']).read_bytes()
    check(zigmon.esp_fw_inspect(img)['board'] == SLZB, 'the SLZB image carries its board')
    gimg = (HERE / 'esp32' / 'dist' / m['builds'][0]['file']).read_bytes()
    check(zigmon.esp_fw_inspect(gimg)['board'] == 'generic', 'the generic image carries no board')
    # a 5.60 / 1.1.0 reader's five-field pattern still finds both, with the right chip
    old_re = re.compile(rb'ZGWFW1\|([^|\x00]{1,24})\|([^|\x00]{1,16})\|([^|\x00]{1,8})\|([^|\x00]{1,16})\|')
    check(len({x.groups() for x in old_re.finditer(img)}) == 1, 'an old reader finds one marker in the SLZB image')
else:
    check(False, 'esp32/dist/firmware.json is missing')

# ---- the daemon --------------------------------------------------------------------------------------------------
LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'webproxy': 0, 'upgrade_url': 'https://127.0.0.1:%d/falco81/ZIGMon/release' % GH_PORT})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_FW_PAUSE_S = 0.5
d.ESP_FW_RATE_BPS = 0
d.ESP_FW_REBOOT_S = 15
d.ESP_FW_POLL_S = 0.2
HALL_ID, SLZB_ID = 'a1b2c3d4e5f6', 'b1c2d3e4f5a6'
hall = mockesp.FakeGateway(GW_PORT, name='Hall gateway', gw_id=HALL_ID, fw='1.1.0').start()
attic = mockesp.FakeGateway(SLZB_PORT, name='Attic gateway', gw_id=SLZB_ID, fw='1.1.0', board=SLZB).start()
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
        with urllib.request.urlopen(req, timeout=120) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body):
    return call('/api/esp', body, S)


def repo():
    return sorted((f['version'], f['chip'], f['board'], f.get('origin') or 'upload') for f in d.esp_fw_repo())


def upload(data):
    return call('/api/esp/firmware', {'part': 1, 'of': 1, 'upload_id': os.urandom(6).hex(), 'notes': '',
                                      'data': base64.b64encode(data).decode()}, S)


def batch_done(bid):
    b = next((x for x in d.esp_fw_view()['batches'] if x['id'] == bid), None)
    return b if b and b['done'] else None


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    for gw, port, name in ((hall, GW_PORT, 'Hall'), (attic, SLZB_PORT, 'Attic')):
        code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                         'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name})
        check(code == 200, 'pairing %s: %s %r' % (name, code, out))
    check(until(lambda: d._esp_board(d.esp_row(SLZB_ID)) == SLZB, 10), 'the SLZB gateway\'s board from its hello')
    check(d._esp_board(d.esp_row(HALL_ID)) == 'generic', 'a gateway that says no board is generic')

    print('Get latest from GitHub: one built-in entry per chip and board')
    release('1.2.0')
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and len(out.get('added') or []) == 3, 'fetched: %s %r' % (code, out))
    check(repo() == [('1.2.0', 'esp32c3', 'generic', 'github'), ('1.2.0', 'esp32s3', 'generic', 'github'),
                     ('1.2.0', 'esp32s3', SLZB, 'github')], 'the repository: %r' % repo())
    check('1.2.0 for esp32s3 (SMLIGHT SLZB-06Mg26U) fetched from GitHub' in out.get('message', ''), 'the message: %r' % out)
    v = out.get('firmware') or {}
    check(any(r['board'] == SLZB and r['board_name'] == 'SMLIGHT SLZB-06Mg26U' for r in v.get('repo') or [])
          and v.get('boards', {}).get(SLZB) == 'SMLIGHT SLZB-06Mg26U', 'the view: %r' % v.get('repo'))
    gen_s3 = next(f for f in d.esp_fw_repo() if f['chip'] == 'esp32s3' and f['board'] == 'generic')
    slzb_s3 = next(f for f in d.esp_fw_repo() if f['board'] == SLZB)
    print('  a marker that lies about the board: refused')
    release('1.2.1', slzb_marker=None)
    code, out = esp({'action': 'fw_github'})
    check(code == 400 and 'carries firmware 1.2.1 for esp32s3' in out.get('error', ''), 'a lying marker: %s %r' % (code, out))
    check(('1.2.0', 'esp32s3', SLZB, 'github') in repo(), 'kept after the refusal: %r' % repo())

    print('the offer: only the gateway\'s chip and board')
    check(until(lambda: hall.offers and attic.offers and hall.offers[-1] and attic.offers[-1], 10), 'not offered')
    ho = [(x['version'], x['chip'], x.get('board', 'generic')) for x in hall.offers[-1]]
    ao = [(x['version'], x['chip'], x.get('board')) for x in attic.offers[-1]]
    check(ho == [('1.2.0', 'esp32s3', 'generic')], 'the generic gateway is offered %r' % ho)
    check(ao == [('1.2.0', 'esp32s3', SLZB)], 'the SLZB gateway is offered %r' % ao)

    print('Update: never another board\'s image')
    code, out = esp({'action': 'fw_update', 'ids': [SLZB_ID], 'fw': gen_s3['id']})
    check(code == 400 and 'SMLIGHT SLZB-06Mg26U' in out.get('error', ''), 'generic image to the SLZB: %s %r' % (code, out))
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': slzb_s3['id']})
    check(code == 400 and 'a generic ESP32 board' in out.get('error', ''), 'SLZB image to a generic one: %s %r' % (code, out))
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID, SLZB_ID], 'fw': slzb_s3['id']})
    check(code == 400, 'a bulk update mixing boards: %s %r' % (code, out))
    check(d._esp_fw_newest('esp32s3', '1.1.0', SLZB)['id'] == slzb_s3['id']
          and d._esp_fw_newest('esp32s3', '1.1.0')['id'] == gen_s3['id'], 'the newest per board (the automatic updates)')
    gws = {g['id']: g for g in call('/api/esp', None, S)[1].get('gateways', [])}
    check(gws[SLZB_ID]['board'] == SLZB and gws[SLZB_ID]['board_name'] == 'SMLIGHT SLZB-06Mg26U'
          and gws[SLZB_ID]['fw']['board'] == SLZB and gws[SLZB_ID]['fw']['update'] == '1.2.0'
          and gws[SLZB_ID]['hello'].get('net') == 'eth', 'the SLZB gateway in the list: %r' % gws[SLZB_ID])
    check(gws[HALL_ID]['board'] == 'generic' and gws[HALL_ID]['fw']['update'] == '1.2.0', 'the hall in the list: %r' % gws[HALL_ID])
    code, out = esp({'action': 'fw_update', 'ids': [SLZB_ID], 'fw': slzb_s3['id']})
    check(code == 200, 'the SLZB image to the SLZB: %s %r' % (code, out))
    b = until(lambda: batch_done((out.get('batch') or {}).get('id')), 40, 0.2)
    check(b and b['items'][0]['state'] == 'done' and attic.fw == '1.2.0', 'the SLZB update: %r %s' % (b, attic.fw))
    check(b and b.get('board') == SLZB, 'the batch names the board: %r' % b)
    print('  the gateway refuses another board\'s image too (an older ZIGMon would send it)')
    hall_before = hall.fw
    os_ = upload(mockesp.fw_image('1.3.0', chip='esp32s3', size=47000, board=SLZB))
    check(os_[0] == 200 and os_[1]['firmware']['board'] == SLZB, 'the upload of an SLZB image: %r' % (os_,))
    f13 = os_[1]['firmware']
    it = {'gw': HALL_ID, 'name': 'Hall', 'state': 'queued', 'progress': 0, 'from': '', 'to': '1.3.0', 'error': '',
          'started': None, 'ended': None, 'sent': 0}
    bt = {'id': 'x1', 'kind': 'update', 'fw': f13['id'], 'version': '1.3.0', 'chip': 'esp32s3', 'board': SLZB,
          'origin': 'the test', 'at': int(time.time()), 'downgrade': False, 'items': [it], 'cancel': False, 'done': False}
    d._esp_fw_one(bt, it)
    check(it['state'] == 'failed' and 'a generic ESP32 board' in it['error'] and hall.fw == hall_before,
          'ZIGMon stops before sending: %r' % it)

    print('uploads: the same version for another board is not a duplicate')
    code, out = upload(mockesp.fw_image('1.3.0', chip='esp32s3', size=46000))
    check(code == 200 and out['firmware']['board'] == 'generic', 'the generic 1.3.0 next to the SLZB 1.3.0: %s %r' % (code, out))
    code, out = upload(mockesp.fw_image('1.3.0', chip='esp32s3', size=45000, board=SLZB))
    check(code == 409 and 'esp32s3 (SMLIGHT SLZB-06Mg26U)' in out.get('error', ''), 'the SLZB 1.3.0 twice: %s %r' % (code, out))

    print('an install request from the gateway\'s own page: its board\'s entry')
    code, out = esp({'action': 'fw_settings', 'allow_requests': True})
    req = {'version': '1.3.0', 'at': int(time.time()), 'by': 'web'}
    got = d._esp_fw_requested(d.esp_row(SLZB_ID), req)
    check(got and got.get('ok') and got['batch']['board'] == SLZB, 'the request picked %r' % got)
    if got and got.get('batch'):
        until(lambda: batch_done(got['batch']['id']), 40, 0.2)
    check(attic.fw == '1.3.0', 'the SLZB gateway runs %s' % attic.fw)

    print('the page: the board in the browser\'s marker reader')
    page = (HERE / 'web' / 'index.php').read_text()
    check("(?:([a-z][a-z0-9-]{2,15})\\|)?/g" in page and 'board: f[4] ||' in page, 'espFwParse reads the board')
    check('function espFwFor(' in page and "'Chip · board'" in page, 'the repository shows the board')
    if sh(['node', '--version']).returncode == 0:
        js = page[page.index('function espFwParse(buf)'):page.index('function espHex(buf)')]
        prog = ('var ESP_CHIP_IDS = {0: "esp32", 5: "esp32c3", 9: "esp32s3"};\nfunction espFwData(){return {most: 4194304};}\n'
                'function sizeText(n){return n + " B";}\n' + js + '\nvar fs = require("fs");'
                'var a = espFwParse(new Uint8Array(fs.readFileSync(process.argv[2])).buffer);'
                'var b = espFwParse(new Uint8Array(fs.readFileSync(process.argv[3])).buffer);'
                'console.log(JSON.stringify([a.board, b.board, a.version, a.error || ""]));')
        (W / 'p.js').write_text(prog)
        (W / 'a.bin').write_bytes(mockesp.fw_image('1.4.0', board=SLZB))
        (W / 'b.bin').write_bytes(mockesp.fw_image('1.4.0'))
        r = sh(['node', str(W / 'p.js'), str(W / 'a.bin'), str(W / 'b.bin')])
        check(r.stdout.strip() == json.dumps([SLZB, 'generic', '1.4.0', '']).replace(' ', ''), 'the page reads %r %r' % (r.stdout, r.stderr[-300:]))
finally:
    for gw in (hall, attic):
        try:
            gw.close()
        except Exception:                                   # noqa: BLE001
            pass
    GH.shutdown()
    try:
        d.store.flush(5)
    except Exception:                                       # noqa: BLE001
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
