#!/usr/bin/env python3
"""5.60: the ESP32 gateway firmware from GitHub - ZIGMon's side, against a fake GitHub (HTTPS, a CA of
the test's own) serving esp32/dist/ as tools/build-firmware.sh writes it, signed by a release key of
the test's own (tools/make-release.sh signs it with the real one).

  * where it is looked for: esp32/dist/ of the repository upgrade_url names (GitHub's tree address
    -> raw.githubusercontent.com; any other address -> esp32/dist/ beside its release folder);
  * refused, with nothing kept: no signature, a signature by another key, a firmware.json changed
    after it was signed, an image that is not the one it describes, an image whose marker says another
    version, a redirect to another host; each refusal said in an event, the page's state carrying it;
  * Get latest from GitHub: every build of a known chip checked (size, SHA-256, the marker, the chip)
    and kept as the built-in entry (origin "github", signed by the key named) - the previous built-in
    entry of that chip replaced and its file deleted; an uploaded file never touched, also when it
    is the same version; the same release again changes nothing;
  * the built-in entry works as any other: offered to the gateway, installed by Update (a fake gateway);
  * Download source for Arduino IDE: the zip checked against the signed SHA-256, handed over as
    ZigmonGateway.zip; a changed zip refused;
  * the daily look: off by default, once a day when on;
  * permissions: an administrator's (an operator, a viewer, nobody signed in: 403); no token or key in
    the log, the events or meta;
  * tools/make-release.sh refuses a build older than the sources (in a copy of the repository, with a
    throwaway key);
  * the page (Playwright, desktop and phone): the two buttons in the Firmware card, Get latest, the
    "from GitHub, signed" tag, the source download named ZigmonGateway.zip; screenshots.

    python3 test/review560_fw_github.py < /dev/null
    SHOTS=/some/dir python3 test/review560_fw_github.py < /dev/null     # keeps the screenshots
    NO_PAGE=1 / NO_RELEASE=1 leave out the page / the make-release check

Ports 20601 (the fake GitHub), 20602 (another host it redirects to), 20603 (the API), 20604 (a fake
gateway), 20605 (php -S). Every name is made up.
"""
import base64
import hashlib
import io
import json
import os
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
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-fwgh-'))
GH_PORT, OTHER_PORT, API_PORT, GW_PORT, PHP_PORT = 20601, 20602, 20603, 20604, 20605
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


for p in (GH_PORT, OTHER_PORT, API_PORT, GW_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

# ---- keys: a release key of the test's own (trusted), another one (not), a CA for the fake GitHub ----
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
# (Python 3.13 checks strictly: the key identifiers, the usages)
(W / 'ext').write_text('subjectAltName=IP:127.0.0.1,DNS:localhost\nbasicConstraints=critical,CA:FALSE\n'
                       'keyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\n'
                       'subjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid\n')
sh(['openssl', 'x509', '-req', '-in', str(W / 'srv.csr'), '-CA', str(CA), '-CAkey', str(CA_KEY), '-CAcreateserial',
    '-days', '2', '-extfile', str(W / 'ext'), '-out', str(SRV)])
# the daemon trusts this CA (ssl.create_default_context reads SSL_CERT_FILE), and these release keys
os.environ.update(SSL_CERT_FILE=str(CA), ZIGMON_RELEASE_KEYS=str(KEYS))


def sign(data, key=REL):
    (W / 'm').write_bytes(data)
    r = subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', str(key), '-rawin', '-in', str(W / 'm'),
                        '-out', str(W / 's')], capture_output=True)
    assert r.returncode == 0, r.stderr
    return (W / 's').read_bytes()


# ---- the fake GitHub: FILES[path] = bytes, or ('redirect', url) -----------------------------------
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
        if isinstance(got, tuple):
            self.send_response(302)
            self.send_header('Location', got[1])
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        self.send_response(200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Length', str(len(got)))
        self.end_headers()
        self.wfile.write(got)


def serve(port):
    srv = ThreadingHTTPServer(('127.0.0.1', port), Gh)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(str(SRV), str(SRV_KEY))
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


GH_SRV, OTHER_SRV = serve(GH_PORT), serve(OTHER_PORT)
DIST = '/falco81/ZIGMon/esp32/dist/'

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402
import esp32_fw_dist                                        # noqa: E402

# the source package exactly as the build makes it
SRC_ZIP = W / 'ZigmonGateway-src.zip'
esp32_fw_dist.make_src_zip(esp32_fw_dist.SKETCH, SRC_ZIP)


def factory_of(img, chip):
    """(5.81) a factory image as tools/esp32_fw_dist.py makes it: the bootloader (at 0x2000 on the C5, 0xFF
    before it), the partition table at 0x8000, the app at 0x10000."""
    head = bytearray(b'\xff' * 0x10000)
    boot = 0x2000 if chip == 'esp32c5' else 0
    head[boot:boot + 4] = b'\xe9\x03\x02\x4f'
    head[0x8000:0x8002] = b'\xaa\x50'
    return bytes(head) + img


def release(version, chips=('esp32s3', 'esp32c3'), key=REL, tamper=None, size=60000, marker_version=None,
            src=True, sig=True, factory=False):
    """esp32/dist/ of a release on the fake GitHub; tamper: 'manifest' (changed after it was signed),
    'bin' (another image than described), 'zip' (another source package than described)."""
    for k in [k for k in FILES if k.startswith(DIST)]:
        del FILES[k]
    m = {'product': 'ZIGMon Gateway', 'name': 'ZigmonGateway', 'version': version, 'proto': 1, 'builds': []}
    for chip in chips:
        img = mockesp.fw_image(marker_version or version, chip=chip, size=size + len(m['builds']) * 1000)
        name = 'ZigmonGateway-%s-%s.bin' % (version, chip)
        m['builds'].append({'file': name, 'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(), 'chip': chip,
                            'build': 1764400000, 'fqbn': 'esp32:esp32:%s' % chip, 'board': {}})
        FILES[DIST + name] = img if tamper != 'bin' else img[:-1] + b'\x01'
        if factory:
            fac = factory_of(img, chip) if factory != 'wrong_chip' else factory_of(mockesp.fw_image(version, chip='esp32c5'), chip)
            fname = 'ZigmonGateway-%s-%s-factory.bin' % (version, chip)
            m['builds'][-1]['factory'] = {'file': fname, 'size': len(fac), 'sha256': hashlib.sha256(fac).hexdigest(), 'offset': 0}
            FILES[DIST + fname] = fac if tamper != 'factory' else fac[:-1] + b'\x02'
    zdata = SRC_ZIP.read_bytes()
    if src:
        m['source'] = {'file': 'ZigmonGateway-%s.zip' % version, 'size': len(zdata),
                       'sha256': hashlib.sha256(zdata).hexdigest(), 'download_as': 'ZigmonGateway.zip'}
        FILES[DIST + m['source']['file']] = zdata if tamper != 'zip' else zdata[:-2] + b'\x00\x01'
    m['built_with'] = {'core': 'esp32:esp32@3.3.13', 'arduino_cli': '1.6.0', 'libs': {'NimBLE-Arduino': '2.6.0'}}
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

print('where the firmware is looked for')
check(zigmon.esp_gh_base('https://github.com/falco81/ZIGMon/tree/main/release')
      == 'https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/', 'the default upgrade_url')
check(zigmon.esp_gh_base('https://github.com/someone/fork') == 'https://raw.githubusercontent.com/someone/fork/HEAD/esp32/dist/',
      'a repository without a branch')
check(zigmon.esp_gh_base('https://raw.githubusercontent.com/a/b/dev/release/') == 'https://raw.githubusercontent.com/a/b/dev/esp32/dist/',
      'a raw address')
check(zigmon.esp_gh_base('https://dl.example.org/zigmon/release/') == 'https://dl.example.org/zigmon/esp32/dist/', 'another host')
check(zigmon.esp_gh_base('https://dl.example.org/zigmon/zigmon-5.60.0.tar.gz') == 'https://dl.example.org/zigmon/esp32/dist/',
      'one package')
for u in ('http://github.com/a/b', 'https://user:pw@github.com/a/b', ''):
    try:
        zigmon.esp_gh_base(u)
        check(False, 'taken: %r' % u)
    except ValueError:
        pass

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
HALL_ID = 'a1b2c3d4e5f6'
hall = mockesp.FakeGateway(GW_PORT, name='Hall gateway', gw_id=HALL_ID, fw='1.0.3').start()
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


def esp(body, session=None):
    return call('/api/esp', body, session if session is not None else S)


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def repo():
    return sorted((f['version'], f['chip'], f.get('origin') or 'upload') for f in d.esp_fw_repo())


def upload(data, session=None):
    return call('/api/esp/firmware', {'part': 1, 'of': 1, 'upload_id': os.urandom(6).hex(), 'notes': 'by hand',
                                      'data': base64.b64encode(data).decode()}, session or S)


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('olga', 'operator', 'olga pass 1234', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'olga', 'password': 'olga pass 1234'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': hall.new_code(),
                     'fingerprint': hall.fingerprint, 'confirmed': True, 'name': 'Hall'})
    check(code == 200, 'pairing: %s %r' % (code, out))

    print('a manual upload first')
    HAND = mockesp.fw_image('1.0.5', chip='esp32s3', size=45000)
    code, out = upload(HAND)
    check(code == 200, 'the upload: %s %r' % (code, out))
    hand_id = out.get('firmware', {}).get('id')

    print('permissions')
    release('1.0.4')
    for who, words in ((SO, 'operator'), (SV, 'viewer'), ('', 'nobody')):
        for act in ('fw_github', 'fw_source', 'fw_flash_builds', 'fw_factory'):
            code, out = esp({'action': act}, who)
            check(code == 403, '%s by %s: %s %r' % (act, words, code, out))
    check(not any(p.startswith(DIST) for p in ASKED), 'GitHub asked on a refused request: %r' % ASKED)

    print('refused, nothing kept')
    since = len(events())
    for what, kw, words in (
            ('no signature', {'sig': False}, 'HTTP 404'),
            ('another key', {'key': OTHER}, 'not signed by a ZIGMon release key'),
            ('firmware.json changed after signing', {'tamper': 'manifest'}, 'not signed by a ZIGMon release key'),
            ('an image not as described', {'tamper': 'bin'}, 'is not the file firmware.json describes'),
            ('a marker with another version', {'marker_version': '1.0.9'}, 'carries firmware 1.0.9')):
        release('1.0.4', **kw)
        code, out = esp({'action': 'fw_github'})
        check(code == 400 and words in out.get('error', ''), '%s: %s %r' % (what, code, out))
        check(repo() == [('1.0.5', 'esp32s3', 'upload')], '%s: the repository %r' % (what, repo()))
    check(sum('ESP32 gateway firmware from GitHub refused' in e for e in events()[since:]) == 5,
          'the refusals in the events: %r' % events()[since:])
    st = d.esp_fw_view()['github']
    check(st['ok'] is False and 'carries firmware 1.0.9' in st['error'] and st['base'].endswith(DIST),
          'the state after a refusal: %r' % st)
    check(not [f for f in (W / 'esp-firmware').iterdir() if f.name.startswith('.')], 'a part file left behind')

    print('a redirect: to the same host followed, to another host not')
    m = release('1.0.4')
    FILES[DIST + 'firmware.json.sig'], sig_ok = ('redirect', 'https://127.0.0.1:%d/elsewhere/sig' % GH_PORT), \
        FILES[DIST + 'firmware.json.sig']
    FILES['/elsewhere/sig'] = sig_ok
    code, out = esp({'action': 'fw_github'})
    check(code == 200, 'a redirect on the same host: %s %r' % (code, out))
    # the built-in entries now there; drop them to try the other host
    for f in d.esp_fw_repo():
        if f.get('origin') == 'github':
            esp({'action': 'fw_delete', 'fw': f['id']})
    FILES[DIST + 'firmware.json.sig'] = ('redirect', 'https://localhost:%d%sfirmware.json.sig' % (OTHER_PORT, DIST))
    n = len(ASKED)
    code, out = esp({'action': 'fw_github'})
    check(code == 400 and 'not followed' in out.get('error', ''), 'a redirect off the host: %s %r' % (code, out))
    check(repo() == [('1.0.5', 'esp32s3', 'upload')], 'kept after a redirect off the host: %r' % repo())

    print('Get latest from GitHub')
    since = len(events())
    release('1.0.4')
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and len(out.get('added') or []) == 2, 'fetched: %s %r' % (code, out))
    check(repo() == [('1.0.4', 'esp32c3', 'github'), ('1.0.4', 'esp32s3', 'github'), ('1.0.5', 'esp32s3', 'upload')],
          'the repository: %r' % repo())
    gh = [f for f in d.esp_fw_repo() if f.get('origin') == 'github']
    check(all(f['signed_by'] == 'zigmon-release-test' for f in gh), 'signed by: %r' % gh)
    s3 = next(f for f in gh if f['chip'] == 'esp32s3')
    check((W / 'esp-firmware' / s3['file']).read_bytes() == FILES[DIST + 'ZigmonGateway-1.0.4-esp32s3.bin'], 'the file kept')
    v = out.get('firmware') or {}
    tags = {(r['version'], r['chip']): (r['origin'], r['signed_by']) for r in v.get('repo') or []}
    check(tags.get(('1.0.4', 'esp32s3')) == ('github', 'zigmon-release-test') and tags.get(('1.0.5', 'esp32s3')) == ('upload', None),
          'the view: %r' % tags)
    check(v.get('github', {}).get('ok') is True and v['github'].get('version') == '1.0.4'
          and v['github'].get('core') == 'esp32:esp32@3.3.13', 'the state: %r' % v.get('github'))
    check(any('ESP32 gateway firmware 1.0.4 for esp32s3 fetched from GitHub (signed by zigmon-release-test) by owner' in e
              for e in events()[since:]), 'the event: %r' % events()[since:])
    print('  the built-in entry offered, and installed by Update')
    check(until(lambda: hall.offers and '1.0.4' in [x['version'] for x in hall.offers[-1]], 8), 'not offered: %r' % hall.offers[-1:])
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': s3['id']})
    check(code == 200, 'Update with the built-in entry: %s %r' % (code, out))
    bid = (out.get('batch') or {}).get('id')

    def done():
        b = next((x for x in d.esp_fw_view()['batches'] if x['id'] == bid), None)
        return b if b and b['done'] else None
    b = until(done, 40, 0.2)
    check(b and b['items'][0]['state'] == 'done' and hall.fw == '1.0.4', 'the update: %r %s' % (b, hall.fw))

    print('the same release again: nothing changes')
    before = [f['id'] for f in d.esp_fw_repo()]
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and out.get('added') == [] and 'built-in one already' in out.get('message', ''), 'again: %s %r' % (code, out))
    check([f['id'] for f in d.esp_fw_repo()] == before, 'the repository changed')

    print('a newer release replaces the built-in entry, the upload stays')
    old_file = W / 'esp-firmware' / s3['file']
    release('1.0.6')
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and len(out.get('added') or []) == 2, 'fetched 1.0.6: %s %r' % (code, out))
    check(repo() == [('1.0.5', 'esp32s3', 'upload'), ('1.0.6', 'esp32c3', 'github'), ('1.0.6', 'esp32s3', 'github')],
          'the repository after 1.0.6: %r' % repo())
    check(not old_file.exists(), 'the old built-in file is still there')
    check(any(f['id'] == hand_id for f in d.esp_fw_repo()), 'the upload went')
    check(any('fetched from GitHub' in e and 'in place of 1.0.4' in e for e in events()), 'the replacement not said')
    print('  a release of the version uploaded by hand: the upload kept as it is')
    release('1.0.5', chips=('esp32s3',))
    code, out = esp({'action': 'fw_github'})
    check(code == 200 and out.get('added') == [] and 'uploaded by hand' in out.get('message', ''), 'same as the upload: %r' % out)
    check(any(f['id'] == hand_id and f.get('sha256') == hashlib.sha256(HAND).hexdigest() for f in d.esp_fw_repo()),
          'the upload touched')
    check(('1.0.6', 'esp32s3', 'github') in repo(), 'the built-in entry dropped for a version it did not take')

    print('Download source for Arduino IDE')
    release('1.0.6')
    code, out = esp({'action': 'fw_source'})
    data = base64.b64decode(out.get('data') or '')
    check(code == 200 and out.get('file') == 'ZigmonGateway.zip' and data == SRC_ZIP.read_bytes()
          and out.get('sha256') == hashlib.sha256(data).hexdigest(), 'the source: %s %r' % (code, {k: v for k, v in out.items() if k != 'data'}))
    names = zipfile.ZipFile(io.BytesIO(data)).namelist()
    # (5.80) README.txt and a folder per board, each with the sketch folder ZigmonGateway/
    check(names[0] == 'README.txt' and 'ESP32-S3-N16R8/ZigmonGateway/ZigmonGateway.ino' in names
          and 'Waveshare-ESP32-C5-WIFI6-KIT/ZigmonGateway/ZigmonGateway.ino' in names
          and all(n == 'README.txt' or n.split('/')[0] in [v[0] for v in esp32_fw_dist.VARIANTS] + [esp32_fw_dist.WEB_FOLDER] for n in names)
          and 'web-sources/app.js' in names and not any('/ZigmonGateway/web/' in n for n in names), 'the zip: %r' % names[:5])
    release('1.0.6', tamper='zip')
    # (5.94.3) the zip fetched before is kept in ZIGMon and served from there (checked again as it is read); GitHub's
    # changed copy is asked only once that is gone - and refused
    code, out = esp({'action': 'fw_source'})
    check(code == 200 and base64.b64decode(out.get('data') or '') == SRC_ZIP.read_bytes(), 'the zip kept in ZIGMon: %s' % code)
    # (5.94.3) Clear all: every finished card at once; nothing finished - said so
    code, out = esp({'action': 'fw_dismiss_all'})
    check(code == 200 and out.get('ok') and 'firmware' in out, 'clear all: %s %r' % (code, {k: v for k, v in out.items() if k != 'firmware'}))
    check(not any(b.get('done') and not b.get('dismissed') for b in out['firmware'].get('batches') or []), 'a finished card left after Clear all')
    # (5.94.3) Downloads from: GitHub - the release file's own address, found in the signed firmware.json by its SHA-256
    code, out = esp({'action': 'fw_gh_link', 'kind': 'source'})
    check(code == 200 and out.get('url', '').startswith('https://') and out['url'].endswith('.zip') and out.get('sha256'),
          'the source zip on GitHub: %s %r' % (code, out))
    code, out = esp({'action': 'fw_gh_link', 'id': 'nope'})
    check(code == 400 and 'no such file' in out.get('error', ''), 'a link for no file: %s %r' % (code, out))
    shutil.rmtree(str(W / 'esp-firmware' / 'files'), ignore_errors=True)
    code, out = esp({'action': 'fw_source'})
    check(code == 400 and 'is not the file firmware.json describes' in out.get('error', ''), 'a changed zip: %s %r' % (code, out))
    release('1.0.6', src=False)
    code, out = esp({'action': 'fw_source'})
    check(code == 400 and 'no source package' in out.get('error', ''), 'no source: %s %r' % (code, out))
    release('1.0.6', key=OTHER)
    code, out = esp({'action': 'fw_source'})
    check(code == 400 and 'not signed' in out.get('error', ''), 'the source of an unsigned release: %s %r' % (code, out))

    print('Flash a new ESP over USB (5.81): the factory images')
    m = release('1.0.6', chips=('esp32s3', 'esp32c5'), factory=True)
    code, out = esp({'action': 'fw_flash_builds'})
    check(code == 200 and out.get('version') == '1.0.6' and sorted((b['chip'], b['board']) for b in out.get('builds', []))
          == [('esp32c5', 'generic'), ('esp32s3', 'generic')] and all(b.get('board_name') for b in out['builds']),
          'the builds to flash: %s %r' % (code, out))
    since = len(events())
    code, out = esp({'action': 'fw_factory', 'chip': 'esp32c5', 'board': 'generic'})
    data = base64.b64decode(out.get('data') or '')
    want = FILES[DIST + 'ZigmonGateway-1.0.6-esp32c5-factory.bin']
    check(code == 200 and data == want and out.get('sha256') == hashlib.sha256(want).hexdigest()
          and out.get('version') == '1.0.6' and out.get('chip') == 'esp32c5', 'the C5 factory image: %s %r'
          % (code, {k: v for k, v in out.items() if k != 'data'}))
    check(any('fetched from GitHub by owner to flash an ESP over USB' in e for e in events()[since:]), 'the fetch in the events')
    for body, words in (({'chip': 'esp32c3', 'board': 'generic'}, 'has no build for esp32c3'),
                        ({'chip': 'esp32s3', 'board': 'slzb-06mg26u'}, 'has no build for esp32s3, board slzb-06mg26u'),
                        ({'chip': 'esp9000', 'board': 'generic'}, 'which chip and board'),
                        ({'chip': 'esp32s3', 'board': '../x'}, 'which chip and board')):
        code, out = esp(dict(body, action='fw_factory'))
        check(code == 400 and words in out.get('error', ''), 'fw_factory %r: %s %r' % (body, code, out))
    release('1.0.6', chips=('esp32s3',), factory=True, tamper='factory')
    code, out = esp({'action': 'fw_factory', 'chip': 'esp32s3', 'board': 'generic'})
    check(code == 400 and 'is not the file firmware.json describes' in out.get('error', '') and 'data' not in out,
          'a changed factory image: %s %r' % (code, out))
    release('1.0.6', chips=('esp32s3',), factory='wrong_chip')
    code, out = esp({'action': 'fw_factory', 'chip': 'esp32s3', 'board': 'generic'})
    check(code == 400 and 'built for another chip' in out.get('error', ''), 'a C5 app in the S3 factory image: %s %r' % (code, out))
    release('1.0.6', chips=('esp32s3',))
    code, out = esp({'action': 'fw_factory', 'chip': 'esp32s3', 'board': 'generic'})
    check(code == 400 and 'carries no factory image' in out.get('error', ''), 'a release without factory images: %s %r' % (code, out))
    code, out = esp({'action': 'fw_flash_builds'})
    check(code == 200 and out.get('builds') == [], 'nothing to flash in a release without factory images: %r' % out)
    release('1.0.6', chips=('esp32s3',), factory=True, key=OTHER)
    code, out = esp({'action': 'fw_factory', 'chip': 'esp32s3', 'board': 'generic'})
    check(code == 400 and 'not signed' in out.get('error', ''), 'the factory image of an unsigned release: %s %r' % (code, out))
    for img, chip, words in ((factory_of(mockesp.fw_image('1', chip='esp32s3'), 'esp32s3'), 'esp32s3', None),
                             (factory_of(mockesp.fw_image('1', chip='esp32c5'), 'esp32c5'), 'esp32c5', None),
                             (factory_of(mockesp.fw_image('1', chip='esp32c5'), 'esp32s3'), 'esp32c5', 'no bootloader'),
                             (mockesp.fw_image('1', chip='esp32s3'), 'esp32s3', 'too short'),
                             (factory_of(mockesp.fw_image('1', chip='esp32s3'), 'esp32s3').replace(b'\xaa\x50', b'\x00\x00', 1),
                              'esp32s3', 'no partition table')):
        why = zigmon.esp_factory_problem(img, chip)
        check((why is None) if words is None else (words in (why or '')), 'esp_factory_problem %s: %r' % (chip, why))

    print('the daily look')
    release('1.0.7')
    check(d.esp_fw_settings()['github_auto'] is False, 'the daily look is on by default')
    check(d._esp_fw_github_daily() is None and ('1.0.7', 'esp32s3', 'github') not in repo(), 'looked while off')
    code, out = esp({'action': 'fw_settings', 'github_auto': True})
    check(code == 200 and out['settings']['github_auto'] is True, 'switched on: %s %r' % (code, out))
    d._esp_gh_said(at=int(time.time()) - 3600)
    check(d._esp_fw_github_daily() is None, 'looked again within the day')
    d._esp_gh_said(at=int(time.time()) - 90000)
    got = d._esp_fw_github_daily()
    check(got and ('1.0.7', 'esp32s3', 'github') in repo(), 'the daily look: %r %r' % (got, repo()))
    esp({'action': 'fw_settings', 'github_auto': False})

    print('nothing secret anywhere')
    d.store.flush(10)
    with d.store.lock:
        meta = json.dumps([list(r) for r in d.store.db.execute('SELECT key, value FROM meta').fetchall()])
    blob = '\n'.join(LOG + events()) + meta
    for secret, what in ((d.token, 'the API token'), (S, 'a session'), (REL.read_text().split('\n')[1], 'the release key')):
        check(secret not in blob, '%s in the log, the events or meta' % what)

    # ---- tools/make-release.sh refuses a stale build ------------------------------------------------
    if os.environ.get('NO_RELEASE'):
        print('(make-release left out: NO_RELEASE)')
    elif not (HERE / 'esp32' / 'dist' / 'firmware.json').is_file():
        check(False, 'esp32/dist/firmware.json is not in the repository')
    else:
        print('make-release.sh and esp32/dist')
        R = W / 'repo'
        files = sh(['git', 'ls-files'], cwd=str(HERE)).stdout.split('\n')
        for f in files:
            if f and (HERE / f).is_file():
                (R / f).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(str(HERE / f), str(R / f))
        for x in (R / 'release').glob('zigmon-*'):
            x.unlink()
        for x in (R / 'deploy' / 'release-keys').glob('*.pub'):
            x.unlink()
        shutil.copy2(str(KEYS / 'zigmon-release-test.pub'), str(R / 'deploy' / 'release-keys' / 'zigmon-release-test.pub'))
        for x in ('windows/dist/notifier.json.sig', 'streamdeck/dist/plugin.json.sig', 'esp32/dist/firmware.json.sig'):
            if (R / x).exists():
                (R / x).unlink()
        g = lambda *a: sh(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.org', '-c', 'commit.gpgsign=false'] + list(a),
                          cwd=str(R))
        g('init', '-q')
        g('add', '-A')
        g('commit', '-qm', 'copy')
        check(sh([sys.executable, '-I', 'tools/esp32_fw_dist.py', 'check'], cwd=str(R)).returncode == 0,
              'esp32/dist of the repository is not the build of its sources: run tools/build-firmware.sh')
        # a sketch file changed and committed: the build is older than the sources
        with open(R / 'esp32' / 'ZigmonGateway' / 'gw_config.h', 'a') as fh:
            fh.write('\n// changed after the build\n')
        g('commit', '-qam', 'a change')
        r = sh(['bash', 'tools/make-release.sh', str(REL)], cwd=str(R), timeout=600)
        said = r.stdout + r.stderr
        check(r.returncode != 0 and 'run tools/build-firmware.sh' in said and 'other sources' in said,
              'make-release took a stale build: %s %s' % (r.returncode, said[-600:]))
        check(not list((R / 'release').glob('zigmon-*.tar.gz')), 'a package made from a stale build')
        # a damaged image: refused too
        g('revert', '--no-edit', 'HEAD')
        binf = next((R / 'esp32' / 'dist').glob('*.bin'))
        raw = bytearray(binf.read_bytes())
        raw[100] ^= 1
        binf.write_bytes(bytes(raw))
        g('commit', '-qam', 'a damaged image')
        r = sh(['bash', 'tools/make-release.sh', str(REL)], cwd=str(R), timeout=600)
        said = r.stdout + r.stderr
        check(r.returncode != 0 and 'is not the file firmware.json describes' in said, 'a damaged image: %s' % said[-600:])
        # the zip holds exactly the sketch's files
        zp = next((HERE / 'esp32' / 'dist').glob('ZigmonGateway-*.zip'))
        check(sorted(zipfile.ZipFile(str(zp)).namelist()) == esp32_fw_dist.expected_zip_names(),
              'esp32/dist/%s does not hold exactly esp32/ZigmonGateway/' % zp.name)

    # ---- the page -------------------------------------------------------------------------------------
    print('the page')
    for f in [f for f in d.esp_fw_repo() if f.get('origin') == 'github']:
        if not f.get('running_on'):
            esp({'action': 'fw_delete', 'fw': f['id']})
    release('1.0.8')
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    node_path = sh(['npm', 'root', '-g']).stdout.strip()
    if os.environ.get('NO_PAGE'):
        print('  (the page left out: NO_PAGE)')
    elif not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'zip': SRC_ZIP.stat().st_size}
        got = subprocess.run(['node', str(HERE / 'test' / 'review560_fw_github_ui.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 8, 'the page checked too little: %r' % res.get('checked'))
finally:
    try:
        hall.close()
    except Exception:
        pass
    if php is not None:
        php.terminate()
    for s_ in (GH_SRV, OTHER_SRV):
        s_.shutdown()
    try:
        d.store.flush(5)
    except Exception:
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
