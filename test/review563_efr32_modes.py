#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md 14.8 - the EFR32's radio modes on an SLZB-06Mg26U gateway (ZIGMon radio, a
Zigbee coordinator for Zigbee2MQTT / ZHA over the gateway's TCP bridge, a Zigbee router, a Thread RCP) - against
test/mockesp_efr32modes.py:

  * the gateway's card: "radio_mode" - the mode, what runs, the modes and where their images come from; for the
    coordinator the bridge's address (tcp://<gateway>:6638) and the Zigbee2MQTT settings (adapter ember), the client,
    the counters; for the RCP its port and the border router's lines (spinel+hdlc+uart through a socat PTY); none for a
    gateway without radio modes;
  * switching from ZIGMon: an administrator's only; refused without the typed REPLACE (the gateway not even asked), a
    switch away from the coordinator says what stops; the gateway's own refusal passed on; an unknown mode or source
    refused; the switch logged as an event, nothing secret logged;
  * the radio reset; "Allow ZIGMon's host" (an address added to the bridge's allow-list through remote configuration),
    a bad address refused;
  * what a broken or hostile gateway answers is cleaned (no markup, no unknown mode, numbers in range);
  * the card's script and the switch dialog parse (web/index.php's radio mode block); the page (Playwright, desktop and
    phone): the block with the address and the Zigbee2MQTT settings, the switch dialog asking REPLACE, Configure's block;
    screenshots into $SHOTS (NO_PAGE=1 leaves the page out);
  * (shipped images) the community builds the release ships in esp32/dist (Zigbee coordinator EmberZNet 8.0.3 NCP,
    router 8.0.3, OpenThread RCP 2.5.3.0): the dist check (tools/esp32_fw_dist.py) takes them and refuses a changed byte,
    a wrong size, a wrong kind, a missing licence note, a URL; "Get latest from GitHub" (a fake GitHub serving them,
    signed by a test key) keeps them in ZIGMon's repository as radio images of the SLZB-06Mg26U only (never offered as a
    ZIGMon radio update; a changed byte, an image of another kind, a manifest naming the wrong kind refused, nothing
    kept); the gateway's card offers them; switched "from ZIGMon's repository" they are sent to the gateway (begin with the
    mode and REPLACE, the chunks, finish), which runs them as test/mockefr32.py's personalities of those images and
    verifies them: the NCP answers the ASH reset at 115200 with software flow control, the RCP Spinel at 460800, the
    router is assumed running unless its console answers; a gateway whose firmware does not take them is not offered them.

    python3 test/review563_efr32_modes.py < /dev/null

Ports 21550 (the API), 21551 (the gateway with radio modes), 21552 (one without), 21553 (php -S), 21950 (the fake GitHub).
Every name and address is made up.
"""
import hashlib
import json
import os
import ssl
import shutil
import socket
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
W = Path(tempfile.mkdtemp(prefix='zigmon-efr32modes-'))
API_PORT, GW_PORT, OLD_PORT, PHP_PORT, GH_PORT = 21550, 21551, 21552, 21553, 21950
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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


for p in (API_PORT, GW_PORT, OLD_PORT, PHP_PORT, GH_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

# ---- (shipped images) the dist check -------------------------------------------------------------------------------
import esp32_fw_dist as dist                                # noqa: E402

DIST_DIR = HERE / 'esp32' / 'dist'
print('the dist check: the shipped third-party radio images')
PINS = dist.third_party_pins()
check(sorted((e['mode'], e.get('variant', ''), e['kind'], e['version']) for e in PINS) == [
    ('thread_rcp', '', 'openthread_rcp', '2.5.3.0'), ('zigbee_ncp', '', 'zigbee_ncp', '8.0.3.0'),
    ('zigbee_router', '', 'zigbee_router', '8.0.3.0'), ('zigbee_router', '64children', 'zigbee_router', '8.0.3.0')],
      'the pins: %r' % [(e['mode'], e.get('variant'), e['version']) for e in PINS])
check(all(e['board'] == 'slzb-06mg26u' and e['target'] == 'efr32mg26' and 'url' not in e and e['license'] and
          e['source'] == ('darkxst/silabs-firmware-builder' if e.get('variant') else 'darkxst/silabs-firmware-builder SiSDK, Simplicity SDK 2024.6.3')
          for e in PINS), 'the pins\' fields')
# (variants) ZIGMon's 64-children router: a pin of its own in firmware.json, with its words, after the standard ones
V64 = next(e for e in PINS if e.get('variant') == '64children')
check(V64['variant_label'] == '64 children' and V64['product'] == 'EmberZNet router' and PINS.index(V64) == 3 and
      V64['file'] == 'slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl', 'the 64-children pin: %r' % V64)
check(dist.third_party_dist_problems() == [] and dist.third_party_notice_problems() == [],
      'the shipped images refused: %r' % dist.third_party_dist_problems())
fw_json = json.loads((DIST_DIR / 'firmware.json').read_text())
check(fw_json.get('radio_third_party') == dist.third_party_images(), 'firmware.json does not carry the pins')
tp_bad = [b for b in dist.check() if 'slzb06' in b or 'third' in b or 'radio_third_party' in b or 'radio images' in b]
check(not tp_bad, 'the dist check complains of them: %r' % tp_bad)
for e in PINS:                                              # what the gateway checks, independently: the GBL and its type
    app = dist.gbl_walk((DIST_DIR / e['file']).read_bytes())
    check(app and app[0] & dist.THIRD_PARTY_MODES[e['mode']] and not app[2], '%s: its application %r' % (e['file'], app))
T, TE = W / 'dist', W / 'efr'
T.mkdir()
TE.mkdir()
for e in PINS:
    shutil.copy(str(DIST_DIR / e['file']), str(T / e['file']))
shutil.copy(str(DIST_DIR / dist.THIRD_PARTY_NOTICE), str(T / dist.THIRD_PARTY_NOTICE))


def probs(pins):
    """The dist check of the copies in T against these pins."""
    (TE / 'third_party_images.json').write_text(json.dumps({'images': pins, 'variants': []}))
    return dist.third_party_dist_problems(T, TE)


check(probs(PINS) == [], 'the copies refused: %r' % probs(PINS))
NCP_PIN = next(e for e in PINS if e['mode'] == 'zigbee_ncp')
RCP_PIN = next(e for e in PINS if e['mode'] == 'thread_rcp')
raw_ncp = bytearray((T / NCP_PIN['file']).read_bytes())
raw_ncp[len(raw_ncp) // 2] ^= 0x01
(T / NCP_PIN['file']).write_bytes(bytes(raw_ncp))
got = probs(PINS)
check(len(got) == 1 and 'SHA-256' in got[0] and NCP_PIN['file'] in got[0], 'a changed byte: %r' % got)
shutil.copy(str(DIST_DIR / NCP_PIN['file']), str(T / NCP_PIN['file']))
got = probs([dict(NCP_PIN, size=NCP_PIN['size'] + 1)] + [e for e in PINS if e is not NCP_PIN])
check(len(got) == 1 and 'pin says' in got[0], 'a wrong size: %r' % got)
check('kind' in (dist.third_party_problem(dict(RCP_PIN, kind='zigbee_ncp')) or ''), 'a wrong kind named')
got = probs([dict(RCP_PIN, kind='zigbee_ncp')] + [e for e in PINS if e is not RCP_PIN])
check(len(got) == 2 and any('kind' in g for g in got), 'a pin of the wrong kind in the list: %r' % got)
wrong = dict(RCP_PIN, mode='zigbee_ncp', kind='zigbee_ncp')    # the RCP's file pinned as the coordinator
check(dist.third_party_problem(wrong) is None, 'the wrong-kind pin is not well formed')
got = probs([wrong] + [e for e in PINS if e is not RCP_PIN and e is not NCP_PIN])
check(any('application type' in g and RCP_PIN['file'] in g for g in got), 'a Thread image taken for the coordinator: %r' % got)
check('URL' in (dist.third_party_problem(dict(NCP_PIN, url='http://example.invalid/x.gbl')) or ''), 'a pin with a plain http URL taken')
(T / dist.THIRD_PARTY_NOTICE).unlink()
check(any('licence note' in b for b in dist.third_party_notice_problems(T)), 'no licence note, not said')
(T / (NCP_PIN['file'])).unlink()
check(any('missing' in b for b in probs(PINS)), 'a missing image, not said')
import mockefr32                                            # noqa: E402
for e in PINS:                                              # the mock EFR32's personalities are those of the shipped images
    try:
        per = mockefr32.personality_for_image(e)
        check(per.BAUD == {'zigbee_ncp': 115200, 'zigbee_router': 115200, 'thread_rcp': 460800}[e['mode']]
              and per.SW_FLOW == (e['mode'] == 'zigbee_ncp'), '%s: the personality %r' % (e['file'], per))
    except ValueError as x:
        check(False, str(x))

# (variants) the writer: 'variants' of third_party_images.json into radio_third_party, checked
print('the dist writer: the variants of a mode')
RAW = json.loads((HERE / 'efr32' / 'third_party_images.json').read_text())
RAW_V = RAW['variants'][0]
TV = W / 'efr-v'
TV.mkdir()


def pins_of(images, variants):
    (TV / 'third_party_images.json').write_text(json.dumps({'images': images, 'variants': variants}))
    try:
        return dist.third_party_pins(TV)
    except ValueError as x:
        return str(x)


got = pins_of(RAW['images'], [RAW_V])
check(isinstance(got, list) and len(got) == 4 and got[3]['variant'] == '64children' and got[3]['variant_label'] == '64 children' and
      got[3]['product'] == 'EmberZNet router' and 'url' not in got[3] and 'manifest' not in got[3] and
      list(got[3])[:3] == ['mode', 'variant', 'variant_label'], 'the 64-children pin as firmware.json carries it: %r' % got)
got = pins_of(RAW['images'], [dict(RAW_V, url='https://example.org/x.gbl', variant_label='Big')])
check(isinstance(got, list) and got[3]['url'] == 'https://example.org/x.gbl' and got[3]['variant_label'] == 'Big', 'a URL elsewhere kept, a label: %r' % got)
got = pins_of(RAW['images'], [dict(RAW_V, variant='other', product='EmberZNet router (other)')])
check(isinstance(got, list) and got[3]['variant_label'] == 'other' and got[3]['product'] == 'EmberZNet router', 'a variant without a label: %r' % got)
for what, images, variants, words in (
        ('the same mode and variant twice', RAW['images'], [RAW_V, dict(RAW_V, sha256='0' * 64)], 'two images for zigbee_router, variant 64children'),
        ('a variant name with capitals', RAW['images'], [dict(RAW_V, variant='64Children')], 'variant'),
        ('a variant name with a space', RAW['images'], [dict(RAW_V, variant='64 children')], 'variant'),
        ('no variant name', RAW['images'], [dict(RAW_V, variant='')], 'variant'),
        ('a label too long', RAW['images'], [dict(RAW_V, variant_label='x' * 32)], 'variant_label'),
        ('a variant among the images', RAW['images'] + [RAW_V], [], 'variants'),
        ('more than the gateway keeps', RAW['images'], [dict(RAW_V, variant='v%d' % i) for i in range(6)], 'the gateway keeps 8')):
    got = pins_of(images, variants)
    check(isinstance(got, str) and words in got, '%s: %r' % (what, got))
# the dist check: the variant's file in esp32/dist exactly as pinned
v64probs = lambda: [x for x in probs(PINS) if V64['file'] in x]   # (the NCP's copy is gone by now)
check(v64probs() == [], 'the variant\'s copy refused: %r' % v64probs())
raw_v = bytearray((T / V64['file']).read_bytes())
(T / V64['file']).write_bytes(bytes(raw_v[:-1]))
got = v64probs()
check(len(got) == 1 and V64['file'] in got[0] and 'pin says' in got[0], 'a cut variant image: %r' % got)
(T / V64['file']).unlink()
got = v64probs()
check(len(got) == 1 and V64['file'] in got[0] and 'missing' in got[0], 'a missing variant image: %r' % got)
(T / V64['file']).write_bytes(bytes(raw_v))
# firmware.json of before (no variant in radio_third_party): the check says so
check(fw_json['radio_third_party'][:3] != dist.third_party_images() and len(dist.third_party_images()) == 4,
      'firmware.json without the variant taken for the pins')

# ---- (shipped images) the fake GitHub: esp32/dist/ of a release, signed by a test key ------------------------------


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, **kw)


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
FILES = {}
GH_DIST = '/falco81/ZIGMon/esp32/dist/'


class Gh(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        got = FILES.get(self.path.split('?')[0])
        self.send_response(200 if got is not None else 404)
        self.send_header('Content-Length', str(len(got if got is not None else b'not found')))
        self.end_headers()
        self.wfile.write(got if got is not None else b'not found')


GH = ThreadingHTTPServer(('127.0.0.1', GH_PORT), Gh)
_ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
_ctx.load_cert_chain(str(SRV), str(SRV_KEY))
GH.socket = _ctx.wrap_socket(GH.socket, server_side=True)
threading.Thread(target=GH.serve_forever, daemon=True).start()


def sign(data):
    (W / 'm').write_bytes(data)
    r = subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', str(REL), '-rawin', '-in', str(W / 'm'), '-out', str(W / 's')],
                       capture_output=True)
    assert r.returncode == 0, r.stderr
    return (W / 's').read_bytes()


def release(tp=None, serve=None):
    """esp32/dist/ of a release: one gateway image and (tp, default the real firmware.json's) radio_third_party, the
    shipped images served beside it (serve: {file: bytes} in place of the real ones)."""
    import mockesp
    for k in [k for k in FILES if k.startswith(GH_DIST)]:
        del FILES[k]
    img = mockesp.fw_image('1.3.0', chip='esp32s3', size=40000)
    m = {'product': 'ZIGMon Gateway', 'name': 'ZigmonGateway', 'version': '1.3.0', 'proto': 1,
         'builds': [{'file': 'ZigmonGateway-1.3.0-esp32s3.bin', 'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(),
                     'chip': 'esp32s3', 'board': 'generic', 'build': 1795959098}],
         'radio_third_party': fw_json['radio_third_party'] if tp is None else tp,
         'built_with': {'core': 'esp32:esp32@3.3.13', 'arduino_cli': '1.6.0', 'libs': {}}, 'sources_sha256': '0' * 64}
    FILES[GH_DIST + m['builds'][0]['file']] = img
    for e in fw_json['radio_third_party']:
        FILES[GH_DIST + e['file']] = (serve or {}).get(e['file'], (DIST_DIR / e['file']).read_bytes())
    raw = (json.dumps(m, indent=1) + '\n').encode()
    FILES[GH_DIST + 'firmware.json'] = raw
    FILES[GH_DIST + 'firmware.json.sig'] = sign(raw)
    return m

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_efr32                                        # noqa: E402
import mockesp_efr32modes                                   # noqa: E402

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
d.ESP_RESULT_S = 8
d.ESP_RMODE_MIN_S = 0
GW_ID, OLD_ID = 'c0ffee563001', 'c0ffee563002'
gw = mockesp_efr32modes.Efr32ModesGateway(GW_PORT, name='Stick', gw_id=GW_ID).start()
old = mockesp_efr32.Efr32Gateway(OLD_PORT, name='Old stick', gw_id=OLD_ID).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
PASSWORDS = ['owner pass 12', 'operator pass 12']


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def gwv(gid=GW_ID):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gid), None)


def rmode(read=True):
    if read:
        code, out = esp({'action': 'radio_mode_read', 'id': GW_ID})
        check(code == 200, 'radio_mode_read: %s %r' % (code, out))
    return (gwv() or {}).get('radio_mode') or {}


def pair(g, port):
    g.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': g.code[0], 'fingerprint': g.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (g, code, out))


try:
    d.account_add('owner', 'admin', PASSWORDS[0], must_change=False, quiet=True)
    d.account_add('op', 'operator', PASSWORDS[1], must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORDS[0]})[1].get('token') or ''
    OP = call('/api/auth/login', {'name': 'op', 'password': PASSWORDS[1]})[1].get('token') or ''
    check(S and OP, 'the sign-ins')

    print('a gateway with radio modes, and one without')
    pair(gw, GW_PORT)
    pair(old, OLD_PORT)
    check(until(lambda: (gwv() or {}).get('online') is True and (gwv(OLD_ID) or {}).get('online') is True, 8), 'not online')
    esp({'action': 'detect', 'id': GW_ID})
    code, out = esp({'action': 'module', 'id': GW_ID, 'module': 'efr32radio', 'on': True})
    check(code == 200 and gw.efr_on, 'efr32radio on: %s %r' % (code, out))
    r = until(lambda: rmode() if rmode(False).get('mode') else (rmode() or None), 8) or {}
    check(r.get('mode') == 'zigmon' and r.get('module_on') is True and r.get('zigmon_features') is True, 'ZIGMon radio: %r' % r)
    check([m['id'] for m in r.get('modes') or []] == ['zigmon', 'zigbee_ncp', 'zigbee_router', 'thread_rcp'], 'the modes: %r' % r.get('modes'))
    ncp = next((m for m in r.get('modes') or [] if m['id'] == 'zigbee_ncp'), {})
    check(ncp.get('port') == 6638 and ncp.get('bridge') and ncp.get('third_party') and ncp.get('image') == 'pinned' and ncp.get('flow') == 'software',
          'the coordinator mode: %r' % ncp)
    check(r.get('pins') and [(x['mode'], x['variant']) for x in r['pins']] == [('zigbee_ncp', ''), ('zigbee_router', ''), ('thread_rcp', ''),
                                                                               ('zigbee_router', '64children')] and
          r['pins'][3]['variant_label'] == '64 children' and
          all(x['source'].startswith('darkxst/silabs-firmware-builder') for x in r['pins']), 'the pinned images: %r' % r.get('pins'))
    check(all(m['image'] == 'pinned' for m in r.get('modes') or [] if m['id'] != 'zigmon'), 'every mode\'s image pinned: %r' % r.get('modes'))
    check(not r.get('bridge_url'), 'a bridge address as ZIGMon radio: %r' % r.get('bridge_url'))
    check((gwv(OLD_ID) or {}).get('radio_mode') is None, 'radio_mode for a gateway without radio modes')
    n_old = len(old.requests)
    code, out = esp({'action': 'radio_mode', 'id': OLD_ID, 'mode': 'zigbee_ncp', 'source': 'github', 'confirm': 'REPLACE'})
    check(code == 400 and 'no radio modes' in (out.get('error') or '') and not any('radio-mode' in p for _m, p in old.requests[n_old:]),
          'a switch on a gateway without radio modes: %s %r' % (code, out))

    print('the coordinator: its bridge, Zigbee2MQTT\'s settings')
    gw.rm_mode, gw.rm_state, gw.rm_client, gw.rm_allow = 'zigbee_ncp', 'running', '192.0.2.10', '192.0.2.10'
    r = rmode()
    check(r.get('mode') == 'zigbee_ncp' and r.get('mode_state') == 'running' and r.get('zigmon_features') is False, 'the coordinator: %r' % r)
    check(r.get('bridge_url') == 'tcp://127.0.0.1:6638', 'the address: %r' % r.get('bridge_url'))
    check(r.get('snippet') == 'serial:\n  port: tcp://127.0.0.1:6638\n  adapter: ember', 'the Zigbee2MQTT settings: %r' % r.get('snippet'))
    b = r.get('bridge') or {}
    check(b.get('client') and b['client']['ip'] == '192.0.2.10' and b.get('allow') == '192.0.2.10' and b.get('allow_count') == 1, 'the client: %r' % b)
    check((b.get('stats') or {}).get('to_client') == 1048576 and (b.get('last_refused') or {}).get('ip') == '198.51.100.7', 'the counters: %r' % b)
    check(r.get('detail') == 'ASH v2, reset code 0x0B', 'the NCP\'s detail: %r' % r.get('detail'))

    print('switching: an administrator\'s, typed REPLACE')
    n = len(gw.rm_posts)
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'builtin', 'confirm': 'replace'})
    check(code == 400 and out.get('confirm_required') is True and 'stops the Zigbee network' in (out.get('error') or ''),
          'no REPLACE: %s %r' % (code, out))
    check('back it up' in (out.get('warning') or '') or 'Zigbee' in (out.get('warning') or ''), 'the warning: %r' % out.get('warning'))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'none'})
    check(code == 400 and out.get('confirm_required') is True, 'leaving the coordinator with nothing written, unconfirmed: %s %r' % (code, out))
    check(len(gw.rm_posts) == n, 'the gateway was asked without REPLACE: %r' % gw.rm_posts[n:])
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'builtin', 'confirm': 'REPLACE'}, OP)
    check(code == 403 and len(gw.rm_posts) == n, 'an operator switched the radio: %s %r' % (code, out))
    code, out = esp({'action': 'radio_reset', 'id': GW_ID}, OP)
    check(code == 403 and gw.rm_resets == 0, 'an operator reset the radio: %s %r' % (code, out))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'matter', 'source': 'github', 'confirm': 'REPLACE'})
    check(code == 400 and len(gw.rm_posts) == n, 'an unknown mode: %s %r' % (code, out))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'thread_rcp', 'source': 'ftp', 'confirm': 'REPLACE'})
    check(code == 400 and len(gw.rm_posts) == n, 'an unknown source: %s %r' % (code, out))
    ev0 = len(d.store.events(500)) if hasattr(d.store, 'events') else 0
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'thread_rcp', 'source': 'upload', 'confirm': 'REPLACE'})
    check(code == 200 and gw.rm_posts[-1] == {'mode': 'thread_rcp', 'source': 'upload', 'confirm': 'REPLACE'}, 'the switch: %s %r %r' % (code, out, gw.rm_posts[-1:]))
    check(((out.get('radio_mode') or {}).get('switch') or {}).get('to') == 'thread_rcp', 'the switch going on: %r' % out.get('radio_mode'))
    gw.efr_on = False                                       # the gateway's own refusal, passed on
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'builtin', 'confirm': 'REPLACE'})
    check(code in (409, 502) and 'module on first' in (out.get('error') or ''), 'the gateway\'s refusal: %s %r' % (code, out))
    gw.efr_on = True
    gw.finish_switch()
    gw.rm_client = None
    r = rmode()
    check(r.get('mode') == 'thread_rcp' and r.get('bridge_url') == 'tcp://127.0.0.1:6639', 'the RCP: %r' % r.get('bridge_url'))
    check('spinel+hdlc+uart://' in (r.get('snippet') or '') and 'uart-baudrate=460800' in r['snippet'] and 'tcp:127.0.0.1:6639' in r['snippet'],
          'the border router\'s lines: %r' % r.get('snippet'))
    check((r.get('bridge') or {}).get('client') is None, 'a client of the RCP: %r' % r.get('bridge'))

    print('the radio reset, ZIGMon\'s host allowed')
    code, out = esp({'action': 'radio_reset', 'id': GW_ID})
    check(code == 200 and gw.rm_resets == 1, 'the reset: %s %r' % (code, out))
    code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': '192.0.2.77'})
    check(code == 200 and gw.rm_allow == '192.0.2.10, 192.0.2.77', 'allowed: %s %r %r' % (code, out, gw.rm_allow))
    code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': '192.0.2.77'})
    check(code == 200 and gw.rm_allow == '192.0.2.10, 192.0.2.77' and 'already' in (out.get('message') or ''), 'allowed twice: %s %r' % (code, out))
    for junk in ('192.0.2.300', '0.0.0.0/0', 'zigbee2mqtt.local', '', None, '192.0.2.1, 10.0.0.1'):
        code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': junk})
        check(code == 400 and gw.rm_allow == '192.0.2.10, 192.0.2.77', 'a bad address allowed: %r -> %s %r' % (junk, code, out))
    code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': '192.0.2.78'}, OP)
    check(code == 403, 'an operator allowed a client: %s %r' % (code, out))

    print('what a broken gateway answers, cleaned')
    gw.rm_junk = True
    r = rmode()
    blob = json.dumps(r)
    check('<' not in blob and 'matter' not in blob and 'onerror' not in blob, 'markup or an unknown mode kept: %s' % blob[:300])
    check(r.get('mode') == 'zigmon' and r.get('mode_state') == 'off' and len(r.get('detail') or '') <= 64, 'the junk mode: %r' % {k: r.get(k) for k in ('mode', 'mode_state')})
    bj = r.get('bridge') or {}
    check(bj.get('client') is None and bj.get('allow') == '' and bj.get('port') == 0 and (bj.get('stats') or {}).get('to_client') == 0,
          'the junk bridge: %r' % bj)
    check(all(len(m.get('warning') or '') <= 300 for m in r.get('modes') or []), 'a long warning kept')
    gw.rm_junk = False

    # ---- (shipped images) Get latest from GitHub; ZIGMon's repository; sent to the gateway ----------------------------
    print('Get latest from GitHub: the shipped radio mode images, refusals first')
    TP = fw_json['radio_third_party']
    since = len(d.store.events(500)) if hasattr(d.store, 'events') else 0
    ncp_e = next(e for e in TP if e['mode'] == 'zigbee_ncp')
    rcp_e = next(e for e in TP if e['mode'] == 'thread_rcp')
    changed = bytearray((DIST_DIR / ncp_e['file']).read_bytes())
    changed[1000] ^= 0x08
    for what, kw, words in (('a changed byte', {'serve': {ncp_e['file']: bytes(changed)}}, 'is not the file firmware.json describes'),
                            ('a Thread image as the coordinator', {'tp': [dict(rcp_e, mode='zigbee_ncp', kind='zigbee_ncp')]},
                             'is not a zigbee_ncp image'),
                            ('the wrong kind named', {'tp': [dict(rcp_e, kind='zigbee_ncp')]}, 'not well formed')):
        release(**kw)
        code, out = esp({'action': 'fw_github'})
        check(code == 400 and words in (out.get('error') or ''), '%s: %s %r' % (what, code, out))
        check(d.esp_rimg_repo() == [], '%s: something was kept: %r' % (what, d.esp_rimg_repo()))
    print('Get latest from GitHub: kept as radio images of the SLZB-06Mg26U only')
    release(tp=TP + [dict(ncp_e, board='generic')])
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and 'EmberZNet NCP 8.0.3.0 for EFR32MG26' in (out.get('message') or '') and
          'OpenThread RCP 2.5.3.0' in out['message'], 'fetched: %s %r' % (code, out))
    imgs = d.esp_rimg_repo()
    check(sorted((x['mode'], x['variant'], x['version'], x['board']) for x in imgs) == [
        ('thread_rcp', '', '2.5.3.0', 'slzb-06mg26u'), ('zigbee_ncp', '', '8.0.3.0', 'slzb-06mg26u'),
        ('zigbee_router', '', '8.0.3.0', 'slzb-06mg26u'), ('zigbee_router', '64children', '8.0.3.0', 'slzb-06mg26u')], 'the repository: %r' % imgs)
    for x in imgs:
        f = d._esp_rimg_file(x)
        e = next(y for y in TP if y['mode'] == x['mode'] and y.get('variant', '') == x['variant'])
        check(f.is_file() and f.read_bytes() == (DIST_DIR / e['file']).read_bytes() and x['sha256'] == e['sha256'] and
              x['signed_by'] == 'zigmon-release-test' and x['name'] == e['file'] and x['image_kind'] == e['kind'],
              '%s kept as %s: %r' % (e['file'], f.name, x))
        check(f.name.startswith('zgr-efr32mg26-%s-%s-' % (x['mode'], x['version'])), 'its file name: %s' % f.name)
    view = d.esp_fw_view()
    rows = [x for x in view['radio'] if x.get('third_party')]
    check(len(rows) == 4 and all(x['board'] == 'slzb-06mg26u' and x['kind'] == 'radio' and x['mode_label'] and x['license']
                                 for x in rows), 'the repository view: %r' % rows)
    check(sorted((x['mode'], x['variant'], x['variant_label']) for x in rows if x['mode'] == 'zigbee_router') ==
          [('zigbee_router', '', ''), ('zigbee_router', '64children', '64 children')], 'the router\'s builds in the view: %r' % rows)
    check(not [x for x in d.esp_rfw_repo() if x['version'] in ('8.0.3.0', '2.5.3.0')], 'a mode image among the ZIGMon radio images')
    check(sorted((x['mode'], x['version']) for x in view['github'].get('radio_images') or []) ==
          [('thread_rcp', '2.5.3.0'), ('zigbee_ncp', '8.0.3.0'), ('zigbee_router', '8.0.3.0'), ('zigbee_router', '8.0.3.0')],
          'the github state: %r' % view['github'])
    d._esp_fw_offer_all()
    offered = [v.get('version') for o in gw.rfw_offers for v in o]
    check('8.0.3.0' not in offered and '2.5.3.0' not in offered, 'offered as a ZIGMon radio update: %r' % offered)
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and 'in the repository already' in (out.get('message') or '') and len(d.esp_rimg_repo()) == 4,
          'the same release again: %s %r' % (code, out))
    path, name = d.esp_fw_download(next(x['id'] for x in imgs if x['mode'] == 'thread_rcp'))
    check(name == rcp_e['file'] and path.read_bytes() == (DIST_DIR / rcp_e['file']).read_bytes(), 'the download: %s' % name)

    print('the gateway\'s card offers them; sent by ZIGMon, then verified as the gateway verifies a switch')
    r = rmode()
    ri = r.get('repo_images') or {}
    check(sorted(ri) == ['thread_rcp', 'zigbee_ncp', 'zigbee_router'] and ri['zigbee_ncp']['version'] == '8.0.3.0' and
          ri['thread_rcp']['product'] == 'OpenThread RCP', 'the images offered: %r' % ri)
    check(d._esp_rimg_for(d.esp_row(OLD_ID), 'zigbee_ncp') is None, 'offered to a gateway without radio modes')
    n_req = len(gw.requests)
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_ncp', 'source': 'zigmon', 'confirm': 'no'})
    check(code == 400 and out.get('confirm_required') and not any('radio-firmware' in p_ for _m, p_ in gw.requests[n_req:]),
          'sent without REPLACE: %s %r' % (code, out))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_ncp', 'source': 'zigmon', 'confirm': 'REPLACE'}, OP)
    check(code == 403 and not gw.rm_received, 'an operator sent an image: %s %r' % (code, out))

    def switched(mode):
        rr = rmode()
        return rr if rr.get('mode') == mode and not rr.get('switch') and (rr.get('push') or {}).get('state') == 'sent' else None

    for mode, sha in (('zigbee_ncp', ncp_e['sha256']), ('thread_rcp', rcp_e['sha256']),
                      ('zigbee_router', next(e for e in TP if e['mode'] == 'zigbee_router')['sha256'])):
        code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': mode, 'source': 'zigmon', 'confirm': 'REPLACE'})
        check(code == 200 and 'ZIGMon sends' in (out.get('message') or ''), '%s: %s %r' % (mode, code, out))
        rr = until(lambda: switched(mode), 20) or rmode()
        check(gw.rm_received and gw.rm_received[-1][0] == mode and gw.rm_received[-1][1] == sha, '%s: received %r' % (mode, gw.rm_received[-1:]))
        if mode == 'zigbee_ncp':
            check(rr.get('mode_state') == 'running' and rr.get('detail') == 'ASH v2, reset code 0x0B' and
                  rr.get('bridge_url') == 'tcp://127.0.0.1:6638' and 'adapter: ember' in (rr.get('snippet') or ''),
                  'the coordinator after the switch: %r' % {k: rr.get(k) for k in ('mode', 'mode_state', 'detail', 'bridge_url', 'push')})
        elif mode == 'thread_rcp':
            check(rr.get('mode_state') == 'running' and '2.5.3.0' in (rr.get('detail') or '') and rr.get('bridge_url') == 'tcp://127.0.0.1:6639',
                  'the RCP after the switch: %r' % {k: rr.get(k) for k in ('mode', 'mode_state', 'detail', 'bridge_url', 'push')})
        else:
            check(rr.get('mode_state') == 'assumed' and not rr.get('bridge_url'), 'the router after the switch: %r' % rr.get('mode_state'))
    check([x[0] for x in gw.rm_received] == ['zigbee_ncp', 'thread_rcp', 'zigbee_router'], 'what the gateway took: %r' % gw.rm_received)
    check(not any(b'ZIGMon' in (DIST_DIR / e['file']).read_bytes()[:64] for e in TP), 'a header names ZIGMon')
    gw.rm_router_cli = True                                 # a router whose console answers: running
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': 'zigmon', 'confirm': 'REPLACE'})
    until(lambda: len(gw.rm_received) == 4, 10)
    rr = until(lambda: rmode() if rmode(False).get('mode_state') == 'running' else None, 10) or {}
    check(rr.get('mode') == 'zigbee_router' and rr.get('mode_state') == 'running', 'a router whose console answers: %r' % rr.get('mode_state'))
    evs = [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not evs or any('ZIGMon sends EmberZNet NCP 8.0.3.0' in e for e in evs), 'the send is not in the events')
    code, out = esp({'action': 'radio_mode', 'id': OLD_ID, 'mode': 'zigbee_ncp', 'source': 'zigmon', 'confirm': 'REPLACE'})
    check(code == 400, 'sent to a gateway without radio modes: %s %r' % (code, out))
    gw.rm_mode, gw.rm_state, gw.rm_detail, gw.rm_last = 'thread_rcp', 'running', None, None

    print('(variants) the 64-children router: offered beside the standard one, sent with its variant, recorded; '
          'an earlier build is not sent it')
    repo = d.esp_rimg_repo()
    id64 = next(x['id'] for x in repo if x['variant'] == '64children')
    id_std = next(x['id'] for x in repo if x['mode'] == 'zigbee_router' and not x['variant'])
    check(next(x for x in repo if x['id'] == id64)['file'].startswith('zgr-efr32mg26-zigbee_router-8.0.3.0-') and
          next(x for x in repo if x['id'] == id64)['file'] != next(x for x in repo if x['id'] == id_std)['file'],
          'the two builds kept apart: %r' % [x['file'] for x in repo])
    r = rmode()
    rv = (r.get('repo_variants') or {}).get('zigbee_router') or []
    check(r.get('variants_ok') is True and len(rv) == 1 and rv[0]['variant'] == '64children' and rv[0]['variant_label'] == '64 children'
          and rv[0]['id'] == id64 and not (r.get('repo_variants') or {}).get('zigbee_ncp'), 'the variants offered: %r' % r.get('repo_variants'))
    check(((r.get('repo_images') or {}).get('zigbee_router') or {}).get('id') == id_std, 'the standard router no longer the one offered: %r' % r.get('repo_images'))
    nb = len(gw.rm_begins)
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': 'zigmon', 'confirm': 'REPLACE', 'variant': '64children'})
    check(code == 200 and 'ZIGMon sends' in (out.get('message') or ''), 'the 64-children router sent: %s %r' % (code, out))
    until(lambda: len(gw.rm_received) == 5, 10)
    rr = until(lambda: switched('zigbee_router'), 20) or rmode()
    bg = gw.rm_begins[nb:]
    check(len(bg) == 1 and bg[0].get('variant') == '64children' and bg[0].get('variant_label') == '64 children' and bg[0]['sha256'] == V64['sha256'],
          'its begin: %r' % bg)
    check(gw.rm_received and gw.rm_received[-1][1] == V64['sha256'], 'the gateway took: %r' % gw.rm_received[-1:])
    check(((rr.get('image') or {}).get('variant'), (rr.get('image') or {}).get('variant_label')) == ('64children', '64 children'),
          'the image the gateway recorded: %r' % rr.get('image'))
    check((rr.get('push') or {}).get('variant') == '64children', 'the send: %r' % rr.get('push'))
    for bad_v, words in (('Bad Name', 'variant'), ('nosuch', 'no image')):
        nb = len(gw.rm_begins)
        code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': 'zigmon', 'confirm': 'REPLACE', 'variant': bad_v})
        check(code == 400 and words in (out.get('error') or '') and len(gw.rm_begins) == nb, 'the variant %r: %s %r' % (bad_v, code, out))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': 'upload', 'confirm': 'REPLACE', 'variant': '64children'})
    check(code == 400 and 'variant' in (out.get('error') or ''), 'a variant for an upload: %s %r' % (code, out))
    np_ = len(gw.rm_posts)
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': 'github', 'confirm': 'REPLACE', 'variant': '64children'})
    check(code == 200 and len(gw.rm_posts) == np_ + 1 and gw.rm_posts[-1].get('variant') == '64children' and gw.rm_posts[-1].get('source') == 'github',
          'the pinned 64-children build asked of the gateway: %s %r %r' % (code, out, gw.rm_posts[np_:]))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': 'github', 'confirm': 'REPLACE'})
    check(code == 200 and 'variant' not in gw.rm_posts[-1], 'the standard build asked with a variant: %r' % gw.rm_posts[-1:])
    gw.finish_switch()
    # an earlier 1.3.0 test build (its hello without radio_mode_variants): only the standard builds, nothing asked of it
    gw.rm_variants = False
    d._esp_rt_of(GW_ID).setdefault('hello', {}).pop('radio_mode_variants', None)
    if isinstance(d.esp_row(GW_ID).get('hello'), dict):
        d._esp_change(GW_ID, hello={k: v for k, v in d.esp_row(GW_ID)['hello'].items() if k != 'radio_mode_variants'})
    r = rmode()
    check(not r.get('repo_variants') and r.get('variants_ok') is False and 'zigbee_router' in (r.get('repo_images') or {}),
          'an earlier build offered the variants: %r' % {k: r.get(k) for k in ('repo_variants', 'variants_ok')})
    n_req = len(gw.requests)
    for src in ('zigmon', 'github'):
        code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigbee_router', 'source': src, 'confirm': 'REPLACE', 'variant': '64children'})
        check(code == 400 and 'variant' in (out.get('error') or '') and
              not any('radio-firmware' in p_ or ('radio-mode' in p_ and m_ == 'POST') for m_, p_ in gw.requests[n_req:]),
              'a variant asked of an earlier build (%s): %s %r' % (src, code, out))
    gw.rm_variants = True                                   # its firmware updated: the hello says so again
    d._esp_rt_of(GW_ID)['hello']['radio_mode_variants'] = True
    gw.rm_mode, gw.rm_state, gw.rm_detail, gw.rm_last, gw.rm_image, gw.rm_switch = 'thread_rcp', 'running', None, None, None, None

    print('(gateway 1.3.2) the radio modes\' images offered to the gateway\'s page, sent when asked there')
    n_off = len(getattr(gw, 'rfw_offer_images', []))
    d._esp_fw_offer_all()
    until(lambda: len(getattr(gw, 'rfw_offer_images', [])) > n_off, 10)
    oi = (getattr(gw, 'rfw_offer_images', []) or [None])[-1] or []
    repo = d.esp_rimg_repo()
    check(sorted((x['mode'], x['variant']) for x in oi) == sorted((x['mode'], x['variant']) for x in repo) and len(oi) == 4,
          'the images offered to the gateway: %r' % oi)
    check(all(x['sha256'] == next(r['sha256'] for r in repo if (r['mode'], r['variant']) == (x['mode'], x['variant'])) and
              x['target'] == 'efr32mg26' and x['board'] == 'slzb-06mg26u' and x['size'] > 0 for x in oi), 'their SHA-256, target, board: %r' % oi)
    o64 = next((x for x in oi if x['variant'] == '64children'), {})
    check(o64.get('variant_label') == '64 children' and o64.get('product') == 'EmberZNet router' and o64.get('version') == '8.0.3.0', 'the 64-children one: %r' % o64)
    check(d.esp_rimg_repo() and all(set(x) <= {'mode', 'variant', 'variant_label', 'product', 'version', 'target', 'board', 'size', 'sha256'} for x in oi),
          'nothing else (no file, no path) offered: %r' % oi)
    # Install… on the gateway's page: its event radio_mode_request; ZIGMon sends that image only if requests are allowed
    esp({'action': 'fw_settings', 'allow_requests': False})
    nb = len(gw.rm_begins)
    gw.push_gateway('radio_mode_request', {'request': {'mode': 'zigbee_router', 'variant': '64children', 'sha256': V64['sha256'],
                                                      'version': '8.0.3.0', 'at': int(time.time()), 'by': 'web'}})
    time.sleep(1.5)
    check(len(gw.rm_begins) == nb, 'sent although install requests from gateways are not allowed: %r' % gw.rm_begins[nb:])
    esp({'action': 'fw_settings', 'allow_requests': True})
    # a request for an image the repository no longer holds as offered (another SHA-256): refused, nothing sent
    gw.push_gateway('radio_mode_request', {'request': {'mode': 'zigbee_router', 'variant': '64children', 'sha256': 'ab' * 32,
                                                      'version': '8.0.3.0', 'at': int(time.time()) + 1, 'by': 'web'}})
    time.sleep(1.5)
    check(len(gw.rm_begins) == nb, 'sent an image of another SHA-256 than asked: %r' % gw.rm_begins[nb:])
    gw.push_gateway('radio_mode_request', {'request': {'mode': 'zigbee_router', 'variant': '<b>', 'at': int(time.time()) + 2}})
    gw.push_gateway('radio_mode_request', {'request': {'mode': 'zigmon', 'at': int(time.time()) + 3}})
    time.sleep(1.2)
    check(len(gw.rm_begins) == nb, 'sent for a junk request: %r' % gw.rm_begins[nb:])
    at_ok = int(time.time()) + 4
    gw.push_gateway('radio_mode_request', {'request': {'mode': 'zigbee_router', 'variant': '64children', 'sha256': V64['sha256'],
                                                      'version': '8.0.3.0', 'at': at_ok, 'by': 'web'}})
    until(lambda: len(gw.rm_begins) > nb, 10)
    bg = gw.rm_begins[nb:]
    check(len(bg) == 1 and bg[0].get('mode') == 'zigbee_router' and bg[0].get('variant') == '64children' and bg[0].get('confirm') == 'REPLACE'
          and bg[0]['sha256'] == V64['sha256'], 'the asked image sent (begin with its mode, variant, SHA-256): %r' % bg)
    until(lambda: len(gw.rm_received) and gw.rm_received[-1][1] == V64['sha256'], 15)
    rr = until(lambda: switched('zigbee_router'), 20) or rmode()
    check(((rr.get('image') or {}).get('variant')) == '64children', 'the gateway recorded the build: %r' % rr.get('image'))
    # the same request again (its event read twice): sent once
    nb = len(gw.rm_begins)
    gw.push_gateway('radio_mode_request', {'request': {'mode': 'zigbee_router', 'variant': '64children', 'sha256': V64['sha256'],
                                                      'version': '8.0.3.0', 'at': at_ok, 'by': 'web'}})
    time.sleep(1.5)
    check(len(gw.rm_begins) == nb, 'one request sent twice: %r' % gw.rm_begins[nb:])
    evs = [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not evs or any('from its own page - sent' in e for e in evs), 'the request is not in the events')
    esp({'action': 'fw_settings', 'allow_requests': False})
    # (5.67) the request runs as a task of the update queue, followed until the gateway runs the mode: done before the
    # gateway is made to run another one here (else the task waits for a mode that is gone, and the page's switch with it)
    check(until(lambda: all(b.get('done') for b in d._esp_fwq()['batches'] if b.get('kind') == 'rmode'), 30),
          'the request\'s task did not end: %r' % [b for b in d._esp_fwq()['batches'] if b.get('kind') == 'rmode'])
    gw.rm_mode, gw.rm_state, gw.rm_detail, gw.rm_last, gw.rm_image, gw.rm_switch = 'thread_rcp', 'running', None, None, None, None

    print('nothing secret logged')
    row = d.esp_row(GW_ID)
    secrets = [x for x in (row.get('key'), S, OP, d.token) + tuple(PASSWORDS) if x]
    texts = LOG + [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not any(s_ in t for s_ in secrets for t in texts), 'a secret in the log or the events')
    evs = [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not evs or any('radio switches from' in e for e in evs), 'the switch is not in the events')

    print('the card\'s script')
    page = (HERE / 'web' / 'index.php').read_text()
    a = page.index('/* ---- (esp32 PROTOCOL.md 14.8) the EFR32\'s radio mode')
    b_ = page.index('/* (esp32 PROTOCOL.md 14.8) end of the radio mode */', a)
    p = subprocess.run(['node', '--check', '-'], input=page[a:b_], capture_output=True, text=True)
    check(p.returncode == 0, 'the radio mode block does not parse: ' + p.stderr[-400:])
    check('espRmodeBlock(g)' in page and "s.id === 'efr32radio' && C.g.radio_mode" in page, 'the block is not in the card and in Configure')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        print('the page: the radio mode block, the switch dialog, Configure')
        gw.rm_mode, gw.rm_state, gw.rm_client, gw.rm_allow = 'zigbee_ncp', 'running', '192.0.2.10', '192.0.2.10, 192.0.2.77'
        rmode()
        web = W / 'web'
        shutil.copytree(str(HERE / 'web'), str(web))
        tx = (web / 'zigmon-api.php').read_text()
        tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
        tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
        (web / 'zigmon-api.php').write_text(tx)
        (W / 'token').write_text(d.token)
        php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
        try:
            until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review563_efr32_modes_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 16, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks' % res.get('checked', 0))
        finally:
            php.terminate()
finally:
    for g_ in (gw, old):
        g_.stop() if hasattr(g_, 'stop') else None

print('review563 EFR32 radio modes: %s' % ('OK' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
