#!/usr/bin/env python3
"""5.62: the firmware of a gateway's second radio (the SLZB-06Mg26U's EFR32, ZIGMon radio .gbl; esp32/PROTOCOL.md 14.7)
updated exactly as the gateway firmware is - ZIGMon's side, against test/mockesp_efr32.py (a fake SLZB gateway) and a
fake GitHub (HTTPS, a CA of the test's own) serving esp32/dist/ with radio_builds, signed by a release key of the test's
own (tools/make-release.sh signs with the real one).

  * the GBL check (esp_gbl_inspect): the real image of efr32/dist taken; a damaged CRC, a bootloader upgrade, an image
    that is not ZIGMon radio (Zigbee), something that is no .gbl refused;
  * older readers of firmware.json: ZIGMon 5.61's esp_gh_manifest (from git) and the gateway firmware 1.2.0's
    parseManifest (from git, compiled) take a manifest with radio_builds exactly as without it;
  * the repository holds radio images (kind radio): an upload (same version again refused, a Zigbee .gbl refused);
    Get latest from GitHub also fetches radio_builds (tampered, unsigned, another key, an image not as described
    refused; the built-in radio entry replaced by a newer one; an upload never touched); download per version;
  * offered only to a gateway whose board has the radio and that says radio_fw (a generic gateway: never);
  * Update: a radio image to the fake SLZB gateway - begin, chunks, finish, the install followed to its end; one that
    does not come up: "rolled back" (the one before is back); a downgrade only confirmed; several gateways in one batch;
    the automatic window (its own switch, off by default); an install request from the gateway's page (honoured only when
    allowed); deleting the image a gateway runs refused;
  * permissions: an administrator's (an operator, a viewer, nobody: 403); nothing secret in the log, events or meta;
  * the full backup's esp_firmware part takes the .gbl files (deploy/zigmon_root.py's name pattern);
  * tools/make-release.sh refuses a radio build older than efr32/ (a copy of the repository, a throwaway key);
  * the page's Firmware card script parses.

    python3 test/review562_radio_fw.py < /dev/null
    NO_RELEASE=1 / NO_PAGE=1 leave out the make-release check / the page
    SHOTS=/some/dir keeps the screenshots

Ports 21200 (the fake GitHub), 21201 (the API), 21202-21204 (fake gateways), 21205 (php -S). Every name is made up.
"""
import base64
import hashlib
import json
import os
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-rfw-'))
GH_PORT, API_PORT, GW1, GW2, GW3, PHP_PORT = 21200, 21201, 21202, 21203, 21204, 21205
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


def port_free(port):
    for _ in range(30):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


for p in (GH_PORT, API_PORT, GW1, GW2, GW3, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)


def make_gbl(version, product=b'ZIGMon radio', n=5000, bootloader=False, addr=0x08006000, app_type=4):
    """A GBL as tools build it: HEADER, APPLICATION (version major<<16|minor<<8|patch), PROG, END (CRC-32)."""
    a, b, c = (int(x) for x in version.split('.'))
    g = struct.pack('<IIII', 0x03A617EB, 8, 0x03000000, 0)
    g += struct.pack('<IIIII', 0xF40A0AF4, 28, app_type, a << 16 | b << 8 | c, 0) + product.ljust(16, b'\0')
    if bootloader:
        g += struct.pack('<IIIII', 0xF50909F5, 12, 1, 0, 0)
    body = bytes((i * 13 + 7 + a + b + c) & 0xFF for i in range(n))
    g += struct.pack('<III', 0xFE0101FE, 4 + n, addr) + body
    g += struct.pack('<II', 0xFC0404FC, 4)
    return g + struct.pack('<I', zlib.crc32(g) & 0xFFFFFFFF)


# ---- keys and the fake GitHub -----------------------------------------------------------------------------------
KEYS = W / 'release-keys'
KEYS.mkdir()
REL, OTHER = W / 'rel.key', W / 'other.key'
for k in (REL, OTHER):
    sh(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', str(k)])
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


def sign(data, key=REL):
    (W / 'm').write_bytes(data)
    r = subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', str(key), '-rawin', '-in', str(W / 'm'), '-out', str(W / 's')],
                       capture_output=True)
    assert r.returncode == 0, r.stderr
    return (W / 's').read_bytes()


FILES, ASKED = {}, []


class Gh(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        ASKED.append(self.path)
        got = FILES.get(self.path.split('?')[0])
        if got is None:
            self.send_response(404)
            self.send_header('Content-Length', '9')
            self.end_headers()
            self.wfile.write(b'not found')
            return
        self.send_response(200)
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
import mockesp_efr32                                        # noqa: E402


def release(version='1.3.1', radio='1.0.2', key=REL, tamper=None, sig=True, radio_image=None, radio_target='efr32mg26'):
    """esp32/dist/ of a release: an esp32s3 image and (radio) a ZIGMon radio image in radio_builds. tamper: 'manifest'
    (changed after signing), 'gbl' (another radio image than described)."""
    for k in [k for k in FILES if k.startswith(DIST)]:
        del FILES[k]
    img = mockesp.fw_image(version, chip='esp32s3', size=40000)
    m = {'product': 'ZIGMon Gateway', 'name': 'ZigmonGateway', 'version': version, 'proto': 1,
         'builds': [{'file': 'ZigmonGateway-%s-esp32s3.bin' % version, 'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(),
                     'chip': 'esp32s3', 'board': 'generic', 'build': 1795959098}]}
    FILES[DIST + m['builds'][0]['file']] = img
    if radio:
        g = radio_image if radio_image is not None else make_gbl(radio)
        name = 'zigmon-radio-%s.gbl' % radio
        m['radio_builds'] = [{'target': radio_target, 'board': 'slzb-06mg26u', 'product': 'ZIGMon radio', 'file': name,
                              'version': radio, 'size': len(g), 'sha256': hashlib.sha256(g).hexdigest(), 'sources_sha256': '2' * 64}]
        FILES[DIST + name] = g if tamper != 'gbl' else g[:-5] + b'\x00\x01\x02\x03\x04'
    m['built_with'] = {'core': 'esp32:esp32@3.3.13', 'arduino_cli': '1.6.0', 'libs': {}}
    m['sources_sha256'] = '0' * 64
    raw = (json.dumps(m, indent=1) + '\n').encode()
    FILES[DIST + 'firmware.json'] = raw if tamper != 'manifest' else raw.replace(b'"proto": 1', b'"proto": 2')
    if sig:
        FILES[DIST + 'firmware.json.sig'] = sign(raw, key)
    return m


LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'webproxy': 0, 'upgrade_url': 'https://127.0.0.1:%d/falco81/ZIGMon/release' % GH_PORT})

print('the GBL check')
REAL = sorted((HERE / 'efr32' / 'dist').glob('zigmon-radio-*.gbl'))[-1]
REAL_DATA = REAL.read_bytes()
info = zigmon.esp_gbl_inspect(REAL_DATA)
check(info['version'] == REAL.name[len('zigmon-radio-'):-4] and info['size'] == len(REAL_DATA), 'the real image: %r' % info)
for what, data, words in (('a damaged CRC', REAL_DATA[:300] + bytes([REAL_DATA[300] ^ 1]) + REAL_DATA[301:], 'CRC'),
                          ('a bootloader upgrade', make_gbl('1.0.5', bootloader=True), 'bootloader upgrade'),
                          ('below the application', make_gbl('1.0.5', addr=0x08000000), 'below the application'),
                          ('Zigbee', make_gbl('7.4.4', product=b'', app_type=1), 'not ZIGMon radio'),
                          ('no .gbl', b'\xe9' + b'x' * 200, 'not a .gbl')):
    try:
        zigmon.esp_gbl_inspect(data)
        check(False, '%s taken' % what)
    except ValueError as e:
        check(words in str(e), '%s: %s' % (what, e))

print('older readers of firmware.json: radio_builds skipped')
man_new = release('1.3.1', '1.0.2')
raw_new = FILES[DIST + 'firmware.json']
old_src = sh(['git', 'show', 'b7a8213:zigmon.py'], cwd=str(HERE)).stdout
if check('def esp_gh_manifest' in old_src, 'ZIGMon 5.61 is not in git (b7a8213)'):
    ns = dict(esp_words=zigmon.esp_words, CONFIG={}, __version__='5.61.0', web_opener=None, ssl=ssl, _webproxy_error=str)
    start = old_src.index('ESP_FW_MAGIC = 0xE9')
    end = old_src.index('def _esp_cfg_options')
    exec(compile('import re, json, hashlib\nfrom urllib.parse import urlsplit\n' + old_src[start:end], 'zigmon-5.61', 'exec'), ns)
    old_m = ns['esp_gh_manifest'](raw_new)
    no_radio = dict(man_new)
    del no_radio['radio_builds']
    check(old_m == ns['esp_gh_manifest'](json.dumps(no_radio).encode()) and len(old_m['builds']) == 1,
          'ZIGMon 5.61 reads a manifest with radio_builds differently: %r' % old_m)
# the gateway firmware 1.2.0 (in 5.61.0): its parseManifest skips radio_builds
old = W / 'fw120'
old.mkdir()
arch = subprocess.run(['git', 'archive', 'b7a8213', 'esp32/ZigmonGateway'], cwd=str(HERE), capture_output=True)
if check(arch.returncode == 0, 'git archive of firmware 1.2.0: %s' % arch.stderr[:200]):
    subprocess.run(['tar', '-x', '-C', str(old)], input=arch.stdout, check=True)
    S = old / 'esp32' / 'ZigmonGateway'
    (W / 'm.json').write_bytes(raw_new)
    (W / 'main.cpp').write_text('''#include <stdio.h>
#include <stdlib.h>
#include "core_ghlogic.h"
int main(int c, char** v) {
  static char b[20000]; FILE* f = fopen(v[1], "rb"); size_t n = fread(b, 1, sizeof b, f); fclose(f);
  gw::gh::Manifest m; char why[96] = {0};
  bool ok = gw::gh::parseManifest(b, n, "esp32s3", &m, why, sizeof why);
  printf("%d %s %d %s %u\\n", ok, m.version, m.hasBuild, m.build.file, (unsigned)m.builds);
  return ok ? 0 : 1;
}
''')
    r = sh(['g++', '-std=gnu++17', '-O1', '-I' + str(S), str(W / 'main.cpp'), str(S / 'core_ghlogic.cpp'), str(S / 'core_otalogic.cpp'),
            str(S / 'core_board.cpp'), str(S / 'core_util.cpp'), str(S / 'led_logic.cpp'), '-o', str(W / 'old120')])
    if check(r.returncode == 0, 'the firmware 1.2.0 reader did not compile: %s' % r.stderr[-500:]):
        r = sh([str(W / 'old120'), str(W / 'm.json')])
        check(r.returncode == 0 and r.stdout.split() == ['1', '1.3.1', '1', 'ZigmonGateway-1.3.1-esp32s3.bin', '1'],
              'firmware 1.2.0 reads a manifest with radio_builds: %r %r' % (r.stdout, r.stderr))
        dist_json = HERE / 'esp32' / 'dist' / 'firmware.json'
        if dist_json.is_file() and b'radio_builds' in dist_json.read_bytes():
            r = sh([str(W / 'old120'), str(dist_json)])
            check(r.returncode == 0 and r.stdout.split()[2] == '1', 'firmware 1.2.0 reads esp32/dist/firmware.json: %r' % r.stdout)
            check(ns.get('esp_gh_manifest') is None or ns['esp_gh_manifest'](dist_json.read_bytes())['builds'],
                  'ZIGMon 5.61 does not read esp32/dist/firmware.json')

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_FW_PAUSE_S = 0.3
d.ESP_FW_RATE_BPS = 0
d.ESP_FW_POLL_S = 0.2
d.ESP_RFW_INSTALL_S = 20
ID1, ID2, ID3 = 'c0ffee000001', 'c0ffee000002', 'c0ffee000003'
stick = mockesp_efr32.Efr32Gateway(GW1, name='Stick', gw_id=ID1).start()
stick2 = mockesp_efr32.Efr32Gateway(GW2, name='Garage stick', gw_id=ID2).start()
plain = mockesp.FakeGateway(GW3, name='Hall', gw_id=ID3, fw='1.3.0').start()
for g in (stick, stick2):
    g.efr_on = True
    g._mod_sync()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, raw=False):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=120) as r:
            data = r.read()
            return r.status, (data if raw else json.loads(data or b'{}')), dict(r.headers)
    except urllib.error.HTTPError as e:
        data = e.read()
        try:
            return e.code, json.loads(data or b'{}'), {}
        except ValueError:
            return e.code, {}, {}


def esp(body, session=None):
    return call('/api/esp', body, session if session is not None else S)[:2]


def upload(data, session=None, notes='by hand'):
    return call('/api/esp/firmware', {'part': 1, 'of': 1, 'upload_id': os.urandom(6).hex(), 'notes': notes,
                                      'data': base64.b64encode(data).decode()}, session or S)[:2]


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def rrepo():
    return sorted((f['version'], f['target'], f.get('origin') or 'upload') for f in d.esp_rfw_repo())


def gwv(gid):
    return next((g for g in d.esp_admin_view()['gateways'] if g['id'] == gid), None)


def batch_done(bid, secs=40):
    def done():
        b = next((x for x in d.esp_fw_view()['batches'] if x['id'] == bid), None)
        return b if b and b['done'] else None
    return until(done, secs, 0.2)


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('olga', 'operator', 'olga pass 1234', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'olga', 'password': 'olga pass 1234'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')
    for g, gid, nm in ((stick, ID1, 'Stick'), (stick2, ID2, 'Garage stick'), (plain, ID3, 'Hall')):
        code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % g.port, 'code': g.new_code(), 'fingerprint': g.fingerprint,
                         'confirmed': True, 'name': nm})
        check(code == 200, 'pairing %s: %s %r' % (nm, code, out))
    check(until(lambda: all((gwv(i) or {}).get('online') for i in (ID1, ID2, ID3)), 10), 'the gateways are not online')
    check(until(lambda: (gwv(ID1) or {}).get('radio_fw') and (gwv(ID1)['radio_fw'] or {}).get('version') == '1.0.1', 10),
          'the stick\'s radio firmware is not read: %r' % (gwv(ID1) or {}).get('radio_fw'))
    check((gwv(ID3) or {}).get('radio_fw') is None, 'a generic gateway has a radio firmware block')

    print('upload a .gbl')
    HAND = make_gbl('1.0.3')
    code, out = upload(HAND)
    check(code == 200 and out.get('firmware', {}).get('kind') == 'radio', 'the upload: %s %r' % (code, out))
    hand_id = out.get('firmware', {}).get('id')
    check(rrepo() == [('1.0.3', 'efr32mg26', 'upload')] and d.esp_fw_repo() == [], 'the repository: %r' % rrepo())
    code, out = upload(HAND)
    check(code == 409 and 'in the repository already' in out.get('error', ''), 'the same again: %s %r' % (code, out))
    code, out = upload(make_gbl('7.4.4', product=b'', app_type=1))
    check(code == 400 and 'not ZIGMon radio' in out.get('error', ''), 'a Zigbee .gbl: %s %r' % (code, out))
    v = d.esp_fw_view()
    check([r['version'] for r in v['radio']] == ['1.0.3'] and v['radio'][0]['origin'] == 'upload'
          and v['radio'][0]['target_name'] == 'EFR32MG26', 'the view: %r' % v['radio'])

    print('offered to the stick only')
    check(until(lambda: stick.rfw_offers and '1.0.3' in [x['version'] for x in stick.rfw_offers[-1]], 8), 'not offered: %r' % stick.rfw_offers[-1:])
    check(not any('radio-firmware' in p for _m, p in plain.requests), 'the generic gateway was asked about a radio')

    print('permissions')
    for who, words in ((SO, 'operator'), (SV, 'viewer'), ('', 'nobody')):
        code, _o = upload(make_gbl('1.0.9'), who or 'x')
        check(code == 403, 'an upload by %s: %s' % (words, code))
        code, _o = esp({'action': 'fw_update', 'ids': [ID1], 'fw': hand_id}, who or 'x')
        check(code == 403, 'Update by %s: %s' % (words, code))
        code, _o = esp({'action': 'fw_github'}, who or 'x')
        check(code == 403, 'Get latest by %s: %s' % (words, code))
        code, _o, _h = call('/api/esp/firmware/file?id=' + hand_id, None, who or 'x', raw=True)
        check(code == 403, 'a download by %s: %s' % (words, code))
    code, data, heads = call('/api/esp/firmware/file?id=' + hand_id, None, S, raw=True)
    check(code == 200 and data == HAND and 'zigmon-radio-1.0.3-efr32mg26.gbl' in heads.get('Content-Disposition', ''),
          'the download: %s %r' % (code, heads.get('Content-Disposition')))

    print('Update: the stick from 1.0.1 to 1.0.3')
    code, out = esp({'action': 'fw_update', 'ids': [ID3], 'fw': hand_id})
    check(code == 400 and 'has no second radio' in out.get('error', ''), 'to a generic gateway: %s %r' % (code, str(out)[:300]))
    code, out = esp({'action': 'fw_update', 'ids': [ID1], 'fw': hand_id})
    check(code == 200 and out['batch']['kind'] == 'radio', 'Update: %s %r' % (code, out))
    b = batch_done(out['batch']['id'])
    check(b and b['items'][0]['state'] == 'done' and stick.rfw_version == '1.0.3' and stick.rfw_installed == ['1.0.3'],
          'the update: %r %s' % (b, stick.rfw_version))
    check(sum(n for _o, n in stick.rfw_chunks) == len(HAND), 'the chunks: %r' % stick.rfw_chunks)
    check(any('radio firmware (ZIGMon radio) 1.0.3 installed (was 1.0.1)' in e for e in events()), 'the event: %r' % events()[-3:])
    code, out = esp({'action': 'fw_delete', 'fw': hand_id})
    check(code == 409 and 'kept while a gateway runs it' in out.get('error', ''), 'deleting what runs: %s %r' % (code, out))

    print('one that does not come up: the one before is back')
    BAD = make_gbl('1.0.4')
    bad_id = upload(BAD)[1].get('firmware', {}).get('id')
    stick.rfw_crash = {'1.0.4'}
    out = esp({'action': 'fw_update', 'ids': [ID1], 'fw': bad_id})[1]
    b = batch_done(out['batch']['id'])
    check(b and b['items'][0]['state'] == 'rolled_back' and stick.rfw_version == '1.0.3', 'not rolled back: %r %s' % (b, stick.rfw_version))
    check(any('radio firmware 1.0.4 did not come up - the one before is back' in e for e in events()), 'the event: %r' % events()[-2:])

    print('a downgrade only confirmed')
    OLD = make_gbl('1.0.2')
    old_id = upload(OLD)[1].get('firmware', {}).get('id')
    code, out = esp({'action': 'fw_update', 'ids': [ID1], 'fw': old_id})
    check(code == 409 and out.get('downgrade'), 'a downgrade without confirming: %s %r' % (code, out))
    out = esp({'action': 'fw_update', 'ids': [ID1], 'fw': old_id, 'downgrade': True})[1]
    b = batch_done(out['batch']['id'])
    check(b and b['items'][0]['state'] == 'done' and stick.rfw_version == '1.0.2', 'the downgrade: %r' % b)

    print('several gateways in one batch')
    out = esp({'action': 'fw_update', 'ids': [ID1, ID2], 'fw': hand_id})[1]
    b = batch_done(out['batch']['id'], 60)
    check(b and [i['state'] for i in b['items']] == ['done', 'done'] and stick.rfw_version == stick2.rfw_version == '1.0.3',
          'the batch: %r' % b)

    print('(5.68.1) an install request as gateway firmware 1.3.6 says it: its event\'s name cut at 15 characters')
    n_ev = len(events())
    d.ESP_HELLO_S = 600                                      # as in a house: not read again in time by the next hello (300 s)
    time.sleep(2.5)                                          # (a hello asked at 2 s now done)
    stick.rfw_request_install('1.0.2', cut=True)
    check(until(lambda: any('asked to install radio firmware 1.0.2 from its own page - ignored' in e for e in events()[n_ev:]), 10),
          'the cut request was not heard: %r' % events()[-3:])
    pend = (d.esp_row(ID1) or {}).get('req_pending') or {}
    check(pend.get('kind') == 'radio' and (pend.get('req') or {}).get('at') == stick.rfw_request['at'],
          'not kept for an administrator with the gateway\'s own request: %r' % pend)
    d.ESP_HELLO_S = 2
    time.sleep(1.1)

    print('an install request from the gateway\'s page')
    stick.rfw_request_install('1.0.2')
    check(until(lambda: any('asked to install radio firmware 1.0.2 from its own page - ignored' in e for e in events()), 10),
          'a request while not allowed: %r' % events()[-3:])
    esp({'action': 'fw_settings', 'allow_requests': True})
    time.sleep(1.1)                                          # another request (another "at")
    stick.rfw_request_install('1.0.2')
    check(until(lambda: stick.rfw_version == '1.0.2', 20), 'the request was not honoured: %s' % stick.rfw_version)
    esp({'action': 'fw_settings', 'allow_requests': False})

    print('the automatic window: off by default, then the newest for each stick')
    check(d.esp_fw_settings()['radio_auto'] is False, 'radio_auto is on by default')
    stick.rfw_crash = set()
    check(esp({'action': 'fw_delete', 'fw': bad_id})[0] == 200, 'the image that did not come up could not be deleted')
    until(lambda: d._esp_fw_read(d.esp_row(ID1)) or True, 1)
    d._esp_rfw_read(d.esp_row(ID1))
    d._esp_rfw_read(d.esp_row(ID2))
    check(d._esp_fw_auto_once({}, now=time.localtime()) in (None, []), 'automatic updates while off')
    esp({'action': 'fw_settings', 'radio_auto': True, 'auto_from': '00:00', 'auto_to': '23:59'})
    until(lambda: not d.esp_fw_busy(), 20)
    got = d._esp_fw_auto_once({})
    check(got and got[0]['batch']['kind'] == 'radio' and [i['gw'] for i in got[0]['batch']['items']] == [ID1],
          'the automatic update: %s' % str(got)[:300])
    if got:
        batch_done(got[0]['batch']['id'])
    check(stick.rfw_version == '1.0.3', 'the automatic update did not install 1.0.3: %s' % stick.rfw_version)
    esp({'action': 'fw_settings', 'radio_auto': False})

    print('Get latest from GitHub: refusals')
    since = len(events())
    for what, kw, words in (('no signature', {'sig': False}, 'HTTP 404'),
                            ('another key', {'key': OTHER}, 'not signed by a ZIGMon release key'),
                            ('changed after signing', {'tamper': 'manifest'}, 'not signed by a ZIGMon release key'),
                            ('a radio image not as described', {'tamper': 'gbl'}, 'is not the file firmware.json describes'),
                            ('a radio image of another version', {'radio_image': make_gbl('1.0.9')}, 'carries ZIGMon radio 1.0.9'),
                            ('a radio image that is not ZIGMon radio', {'radio_image': make_gbl('1.0.2', product=b'', app_type=1)},
                             'not ZIGMon radio')):
        before = rrepo()
        release('1.3.1', '1.0.2', **kw)
        code, out = esp({'action': 'fw_github'})
        check(code == 400 and words in out.get('error', ''), '%s: %s %r' % (what, code, out))
        check(rrepo() == before, '%s: the repository changed %r' % (what, rrepo()))
    check(sum('ESP32 gateway firmware from GitHub refused' in e for e in events()[since:]) == 6, 'the refusals said')

    print('Get latest from GitHub: the built-in radio entry, an upload untouched')
    release('1.3.1', '1.0.5')
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and 'radio firmware 1.0.5 for EFR32MG26' in out.get('message', ''), 'fetched: %s %r' % (code, out))
    gh = [f for f in d.esp_rfw_repo() if f.get('origin') == 'github']
    check(len(gh) == 1 and gh[0]['version'] == '1.0.5' and gh[0]['signed_by'] == 'zigmon-release-test', 'the built-in entry: %r' % gh)
    check(d.esp_fw_view()['github'].get('radio') == [{'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'version': '1.0.5'}],
          'the github state: %r' % d.esp_fw_view()['github'])
    old_file = d._esp_rfw_file(gh[0])
    release('1.3.2', '1.0.6')
    code, out = esp({'action': 'fw_github'})
    gh2 = [f for f in d.esp_rfw_repo() if f.get('origin') == 'github']
    check(code == 200 and [f['version'] for f in gh2] == ['1.0.6'] and not old_file.exists(), 'the replacement: %r' % gh2)
    check(any('in place of 1.0.5' in e for e in events()), 'the replacement not said')
    check(any(f['id'] == hand_id for f in d.esp_rfw_repo()), 'the upload went')
    release('1.3.2', '1.0.3')
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and 'uploaded by hand' in out.get('message', ''), 'the same as an upload: %r' % out)
    check(next(f for f in d.esp_rfw_repo() if f['id'] == hand_id)['sha256'] == hashlib.sha256(HAND).hexdigest(), 'the upload touched')
    print('  the built-in entry installs as any other')
    gid = gh2[0]['id']
    out = esp({'action': 'fw_update', 'ids': [ID1], 'fw': gid})[1]
    b = batch_done(out['batch']['id'])
    check(b and b['items'][0]['state'] == 'done' and stick.rfw_version == '1.0.6', 'the GitHub radio image: %r' % b)

    print('nothing secret anywhere')
    d.store.flush(10)
    with d.store.lock:
        meta = json.dumps([list(r) for r in d.store.db.execute('SELECT key, value FROM meta').fetchall()])
    blob = '\n'.join(LOG + events())
    for secret, what in ((d.token, 'the API token'), (S, 'a session'), (REL.read_text().split('\n')[1], 'the release key')):
        check(secret not in blob and secret not in meta, '%s in the log, the events or meta' % what)

    print('the full backup takes the .gbl files')
    sys.path.insert(0, str(HERE / 'deploy'))
    import zigmon_root                                      # noqa: E402
    check(zigmon_root.ESP_FW_RE.match(d.esp_rfw_repo()[0]['file']) and zigmon_root.ESP_FW_RE.match('zgw-esp32s3-1.3.0-0123456789ab.bin')
          and not zigmon_root.ESP_FW_RE.match('zgr-efr32mg26-1.0.3-0123456789ab.bin.part'), 'the backup name pattern')
    check(zigmon_root.esp_fw_ok(HAND, 'zgr-x.gbl') and not zigmon_root.esp_fw_ok(b'\xe9ZGWFW1|', 'zgr-x.gbl')
          and zigmon_root.esp_fw_ok(mockesp.fw_image('1.0.3'), 'zgw-x.bin'), 'the backup content check')

    print('the page\'s Firmware card')
    js = (HERE / 'web' / 'index.php').read_text()
    check('espRfwTable' in js and 'Radio firmware' in js and 'radio_auto' in js, 'the radio part of the Firmware card')
    r = sh(['node', '-e', '''
const src = require("fs").readFileSync(process.argv[1], "utf8");
const a = src.indexOf("/* (5.62) the radio firmware"), b = src.indexOf("/* (5.62) end of the radio firmware */");
if (a < 0 || b < 0) { console.log("no block"); process.exit(1); }
new Function(src.slice(a, b)); console.log("ok");''', str(HERE / 'web' / 'index.php')])
    check(r.returncode == 0 and 'ok' in r.stdout, 'the radio block does not parse: %s %s' % (r.stdout, r.stderr[-300:]))

    # ---- the page (Playwright, desktop and phone): the Radio firmware table, Update radios…, screenshots ----------------
    node_path = sh(['npm', 'root', '-g']).stdout.strip()
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        print('the page: the Radio firmware table, Update radios…')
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
            got = subprocess.run(['node', str(HERE / 'test' / 'review562_radio_fw_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 10, 'the page checked too little: %r' % res.get('checked'))
        finally:
            php.terminate()

    # ---- tools/make-release.sh refuses a stale radio build --------------------------------------------------------------
    if os.environ.get('NO_RELEASE'):
        print('(make-release left out: NO_RELEASE)')
    else:
        print('make-release.sh and the radio build')
        R = W / 'repo'
        for f in sh(['git', 'ls-files'], cwd=str(HERE)).stdout.split('\n'):
            if f and (HERE / f).is_file():
                (R / f).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(str(HERE / f), str(R / f))
        for f in ('efr32/dist', 'esp32/dist'):            # what is built, as it is now (not yet committed, perhaps)
            for x in (HERE / f).iterdir():
                if x.is_file():
                    shutil.copy2(str(x), str(R / f / x.name))
        for x in (R / 'release').glob('zigmon-*'):
            x.unlink()
        for x in (R / 'deploy' / 'release-keys').glob('*.pub'):
            x.unlink()
        shutil.copy2(str(KEYS / 'zigmon-release-test.pub'), str(R / 'deploy' / 'release-keys' / 'zigmon-release-test.pub'))
        for x in ('windows/dist/notifier.json.sig', 'streamdeck/dist/plugin.json.sig', 'esp32/dist/firmware.json.sig'):
            if (R / x).exists():
                (R / x).unlink()
        g = lambda *a: sh(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.org', '-c', 'commit.gpgsign=false'] + list(a), cwd=str(R))
        g('init', '-q')
        g('add', '-A')
        g('commit', '-qm', 'copy')
        r = sh([sys.executable, '-I', 'tools/esp32_fw_dist.py', 'check'], cwd=str(R))
        check(r.returncode == 0, 'esp32/dist is not the build of its sources (run tools/build-firmware.sh): %s' % r.stdout[-500:])
        with open(R / 'efr32' / 'src' / 'zr_app.c', 'a') as fh:
            fh.write('\n/* changed after the build */\n')
        g('commit', '-qam', 'a radio change')
        r = sh(['bash', 'tools/make-release.sh', str(REL)], cwd=str(R), timeout=600)
        said = r.stdout + r.stderr
        check(r.returncode != 0 and 'other sources than efr32/' in said and 'run tools/build-firmware.sh' in said,
              'make-release took a stale radio build: %s %s' % (r.returncode, said[-600:]))
        check(not list((R / 'release').glob('zigmon-*.tar.gz')), 'a package made from a stale radio build')
        g('revert', '--no-edit', 'HEAD')
        gbl = next((R / 'esp32' / 'dist').glob('zigmon-radio-*.gbl'))
        raw = bytearray(gbl.read_bytes())
        raw[400] ^= 1
        gbl.write_bytes(bytes(raw))
        g('commit', '-qam', 'a damaged radio image')
        r = sh(['bash', 'tools/make-release.sh', str(REL)], cwd=str(R), timeout=600)
        said = r.stdout + r.stderr
        check(r.returncode != 0 and 'is not the file firmware.json describes' in said, 'a damaged radio image: %s' % said[-600:])
finally:
    for g in (stick, stick2, plain):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass
    GH.shutdown()

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall good')
shutil.rmtree(str(W), ignore_errors=True)
