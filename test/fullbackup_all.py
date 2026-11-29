#!/usr/bin/env python3
"""5.62: a backup of the whole installation holds everything a new machine needs to be the
house again - proved by putting each thing into a test installation, backing it up with root's
helper (deploy/zigmon_root.py, run as systemd runs it), wiping the machine down to a fresh
installation and putting the backup back, then reading each thing back through zigmon itself:

  * in the database: the accounts and their passkeys (signing in with the old password), the
    Shelly device backups (every version, their bytes) and their schedule, the TVs and their
    pairing secrets (Samsung, LG, Apple TV), the contacts, the Notifier and Stream Deck keys,
    the ESP32 gateways, the ACME account and its key, where the backups go with their
    passwords, the addresses kept out - and every table and every row of meta, a table this
    version does not know of yet included, and an ESP32 gateway's backup (beside the Shelly ones);
  * beside it: the ESP32 firmware repository's .bin files, byte for byte, owned by the service
    and 0640 at most, served by zigmon again (its SHA-256 checked); every Zigbee2MQTT backup
    kept, not the newest alone; a certificate request's waiting key; the copies of the broker's
    ACL; root's own certificate from before ACME and its firewalld rules; the console switch;
    the configuration with the password of the backups;
  * --full-inspect and the dashboard's list say what a backup holds, item by item;
  * a fresh installation's first administrator gives way to the house's accounts, and a
    database from another machine forgets what it says that machine did to itself (chrony's
    servers put in, a network change half way);
  * from the page, a backup made elsewhere gives back its database, configuration, Zigbee
    backups, firmware and zigmon's own files, and not root's;
  * a backup made by an older zigmon (no new parts, no item list) still goes back;
  * the table of what a backup holds is the same in RESTORE.txt (both copies) and README.md,
    and the dashboard names every part.

    python3 test/fullbackup_all.py

Root (it sets owners, as the helper does). Port 21101 (php -S, for the page). Every name is made up.
"""
import base64
import hashlib
import io
import json
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
HELPER = HERE / 'deploy' / 'zigmon_root.py'
# Each daemon lives in a process of its own (--phase): one daemon's threads still at work on a
# database the next machine has replaced is not a thing to test
PHASE = sys.argv[2:] if sys.argv[1:2] == ['--phase'] else None
W = Path(os.environ['FULLALL_W']) if PHASE else Path(tempfile.mkdtemp(prefix='zigmon-fullall-'))
import atexit                                                # noqa: E402
if not PHASE and not os.environ.get('KEEP'):
    atexit.register(shutil.rmtree, W, True)
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


if os.geteuid() != 0:
    print('root only: the helper sets owners')
    sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / 'test'))
import zigmon                                                # noqa: E402
import mockesp                                               # noqa: E402

zigmon.log = lambda *a, **k: None

STATE = W / 'var' / 'lib' / 'zigmon'
OWN = W / 'var' / 'lib' / 'zigmon-root'
FULL = W / 'var' / 'backups' / 'zigmon'
ETC = W / 'etc'
CONF = ETC / 'zigmon' / 'config.json'
FLAG = ETC / 'zigmon-console-login'
DB = STATE / 'history.db'
KEEP = W / 'kept'
KEEP.mkdir(exist_ok=True)
FACTS = W / 'facts.json'
TVS = [{'id': 'a00000000001', 'brand': 'samsung', 'name': 'Living room', 'host': '10.9.0.20', 'token': 'samsung-token-1'},
       {'id': 'a00000000002', 'brand': 'lg', 'name': 'Bedroom', 'host': '10.9.0.21', 'token': 'lg-client-key-2'},
       {'id': 'a00000000003', 'brand': 'apple', 'name': 'Kitchen', 'host': '10.9.0.22',
        'creds': {'client_id': 'ab' * 16, 'ltsk': 'cd' * 32, 'atv_id': 'ef' * 8, 'atv_ltpk': '01' * 32}}]
PENDING = b'-----BEGIN PRIVATE KEY-----\nwaiting\n-----END PRIVATE KEY-----\n'
ACME_BEFORE = {'cert': '-----BEGIN CERTIFICATE-----\nold\n-----END CERTIFICATE-----\n', 'key': 'k', 'at': 1}
fw_dir = STATE / 'esp-firmware'
SERVICE = 'daemon'                       # a user and a group of the same name on any Linux
SVC_UID, SVC_GID = 1, 1
import pwd                                                   # noqa: E402
import grp                                                   # noqa: E402
SVC_UID, SVC_GID = pwd.getpwnam(SERVICE).pw_uid, grp.getgrnam(SERVICE).gr_gid

ENV = dict(os.environ, ZIGMON_STATE=str(STATE), ZIGMON_ROOT_OWN=str(OWN), ZIGMON_FULL_DIR=str(FULL),
           ZIGMON_CONFIG=str(CONF), ZIGMON_NO_SERVICES='1', ZIGMON_SERVICE_LOG=str(W / 'services.log'),
           ZIGMON_FS_ROOT=str(W), ZIGMON_USER=SERVICE, ZIGMON_NGINX_TEST='true',
           ZIGMON_NGINX_CONF=str(ETC / 'nginx' / 'conf.d' / 'zigmon.conf'),
           ZIGMON_CERT_DIR=str(ETC / 'nginx' / 'certs'), ZIGMON_MOSQ_DIR=str(ETC / 'mosquitto'),
           ZIGMON_FW_FILE4=str(ETC / 'sysconfig' / 'iptables'), ZIGMON_FW_FILE6=str(ETC / 'sysconfig' / 'ip6tables'),
           ZIGMON_FIREWALL_CMD=str(W / 'no-firewall-cmd'), ZIGMON_CONSOLE_FLAG=str(FLAG))


def helper(req=None, args=()):
    """A request laid down and the helper run as systemd runs it - or its command line."""
    if req is not None:
        (STATE / 'root' / 'request.json').write_text(json.dumps(req))
    got = subprocess.run([sys.executable, '-I', str(HELPER)] + list(args), env=ENV,
                         capture_output=True, text=True, stdin=subprocess.DEVNULL)
    if args:
        return got
    try:
        return json.loads((STATE / 'root' / 'status.json').read_text())
    except (OSError, ValueError):
        print(got.stdout, got.stderr)
        return {}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def fresh_machine():
    """What ./install.sh leaves: the folders, a config.json, and nothing of the house."""
    for p in (STATE, OWN, FULL, ETC):
        shutil.rmtree(str(p), ignore_errors=True)
    for p in (STATE / 'root', OWN, ETC / 'zigmon'):
        p.mkdir(parents=True, exist_ok=True)
    os.chown(str(STATE), SVC_UID, SVC_GID)
    CONF.write_text(json.dumps({'db_file': str(DB), 'pin': ''}))


def daemon():
    zigmon.CONFIG.update({
        'db_file': str(DB), 'api_port': 21100, 'api_host': '127.0.0.1', 'token_file': str(W / 'run' / 'token'),
        'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(STATE),
        'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
        'notifier_dir': str(W / 'nonotifier'), 'heating_enforce': 'never'})
    d = zigmon.Daemon()
    d.notify = lambda *a, **k: None
    return d


def phase(*args):
    """One of the phases below in a process of its own: what it found wrong counted here."""
    got = subprocess.run([sys.executable, str(Path(__file__).resolve()), '--phase'] + list(args),
                         env=dict(os.environ, FULLALL_W=str(W)), capture_output=True, text=True,
                         stdin=subprocess.DEVNULL, timeout=600)
    for line in got.stdout.splitlines():
        print(line)
        if line.startswith('  FAILED: '):
            bad.append(line[10:])
    if got.returncode not in (0, 1):
        check(False, 'the phase %s broke: %s' % (args[0], got.stderr[-1500:]))
    try:
        return json.loads(got.stdout.splitlines()[-1]) if got.stdout.strip() else None
    except ValueError:
        return None


def tables_of(path, leave=()):
    con = sqlite3.connect(str(path))
    try:
        out = {}
        for (t,) in con.execute("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%'"):
            if t in leave:
                continue
            rows = con.execute('SELECT * FROM "%s"' % t).fetchall()
            if t == 'meta':
                rows = [r for r in rows if r[0] not in ('ntp:applied', 'net:job', 'net:want')]
            out[t] = sorted(repr(r) for r in rows)
        return out
    finally:
        con.close()


# ---- the house, everything in it ------------------------------------------------------------
def phase_fill():
    d = daemon()
    ADMIN_PW = d.accounts['admin']['pw']
    d.account_add('jana', 'admin', 'Jana-long-password-1', must_change=False, quiet=True)
    d.account_add('petr', 'operator', 'Petr-long-password-2', must_change=False, quiet=True)
    with d.store.lock:
        d.store.db.execute("INSERT INTO passkeys (id, name, label, pem, alg, count, created) "
                           "VALUES ('cred-jana-1', 'jana', 'Jana''s phone', '-----BEGIN PUBLIC KEY-----x', -7, 3, 1764000000)")
        d.store.db.execute("INSERT INTO blocked (ip, since, why, by) VALUES ('203.0.113.9', 1764000000, 'guessing', 'test')")
        # a table this version does not know: what another part of zigmon may keep in the database
        # tomorrow comes back as surely as the ones of today
        d.store.db.execute('CREATE TABLE later_things (id INTEGER PRIMARY KEY, gw TEXT, data BLOB, key TEXT)')
        d.store.db.execute("INSERT INTO later_things (gw, data, key) VALUES ('a1b2c3d4e5f6', x'00ff10', 'k-sealed')")
        d.store.db.commit()
    # the Shelly device backups: three versions of one box, two of another, and their schedule
    d.store.set_meta('sbk:settings', json.dumps({'on': True, 'at': '04:10', 'keep': 7}))
    SBK = []
    for i, (dev, host) in enumerate([('shellyplugsg3-aabbccddeeff', '10.9.0.5')] * 3 + [('shelly1pmg4-112233445566', '10.9.0.6')] * 2):
        raw = b'PK\x03\x04' + os.urandom(300) + bytes([i])
        zigmon.sbk_store(d, {'dev': dev, 'host': host, 'label': 'Box %d' % i}, {'id': dev, 'model': 'S3PL', 'fw': '1.%d' % i},
                         raw, {'v': i}, 1764000000 + i, 'test', 'by hand')
        SBK.append(sha(raw))
    # (5.62) an ESP32 gateway's backup: the same table, app 'esp32', dev 'esp:<gateway id>'
    raw = json.dumps({'format': 'zgw-backup', 'gateway': {'id': 'a1b2c3d4e5f6'}, 'sealed': {'ct': 'x'}}).encode()
    zigmon.sbk_store(d, {'dev': 'esp:a1b2c3d4e5f6', 'host': '10.9.0.7', 'label': 'Hall gateway'},
                     {'id': 'esp:a1b2c3d4e5f6', 'model': 'generic', 'app': 'esp32', 'fw': '1.3.0'},
                     raw, {'kind': 'esp32'}, 1764000100, 'test', 'by hand')
    SBK.append(sha(raw))
    # the TVs and their pairing secrets
    d.store.set_meta('samsung_tvs', json.dumps(TVS))
    d._contacts_keep([{'id': 'c1', 'name': 'Babička', 'numbers': [{'label': 'mobile', 'number': '+420600000001'}]},
                      {'id': 'c2', 'name': 'Plumber', 'numbers': [{'label': 'work', 'number': '+420600000002'}]}])
    d.store.set_meta('notifier_keys', json.dumps([{'id': 'n1', 'name': 'laptop', 'hash': 'h' * 64}]))
    d.store.set_meta('deck_installs', json.dumps([{'id': 'k1', 'name': 'desk', 'hash': 'g' * 64}]))
    d.store.set_meta('tap_keys', json.dumps([{'id': 't1', 'hash': 'f' * 64}]))
    d.store.set_meta('esp_gateways', json.dumps([{'id': 'a1b2c3d4e5f6', 'name': 'Hall gateway', 'key': 'gw-secret'}]))
    d.store.set_meta('acme_account', json.dumps({'key': '-----BEGIN EC PRIVATE KEY-----acct', 'kid': 'https://ca/acct/1',
                                                 'directory': 'https://ca/dir', 'kind': 'ec'}))
    d.store.set_meta('rbackup:targets', json.dumps([{'id': 'syn1', 'kind': 'smb', 'host': 'nas.home', 'user': 'zigmon',
                                                    'password': 'smb-secret-pw'}]))
    d.store.set_meta('ntp:applied', json.dumps({'hash': 'x', 'at': 1764000000, 'ok': True}))
    d.store.set_meta('net:job', json.dumps({'id': 'j1', 'state': 'trial'}))
    # the firmware repository: two images, uploaded the way the page uploads them
    FW = {}
    for v, chip in (('1.2.0', 'esp32s3'), ('1.1.9', 'esp32c3')):
        img = mockesp.fw_image(version=v, chip=chip, size=50000)
        got = d.esp_fw_upload(1, 1, base64.b64encode(img).decode(), 'up' + v.replace('.', ''), 'notes ' + v, 'jana')
        FW[got['firmware']['file']] = img
    # (5.62) and a radio image of the second radio (a ZIGMon radio .gbl), uploaded the same way
    gbl = sorted((HERE / 'efr32' / 'dist').glob('zigmon-radio-*.gbl'))[-1].read_bytes()
    got = d.esp_fw_upload(1, 1, base64.b64encode(gbl).decode(), 'upradio', 'the radio', 'jana')
    FW[got['firmware']['file']] = gbl
    # (esp32 PROTOCOL.md 14.8) and a radio mode's third-party image (the shipped Zigbee coordinator), kept the way
    # "Get latest from GitHub" keeps it (zgr-<target>-<mode>-<ver>-<sha>.gbl)
    man = json.loads((HERE / 'esp32' / 'dist' / 'firmware.json').read_text())
    ncp = next(e for e in zigmon.esp_gh_rimages(man) if e['mode'] == 'zigbee_ncp')
    ncp_data = (HERE / 'esp32' / 'dist' / ncp['name']).read_bytes()
    with d._esp_lock:
        img = d.esp_rimg_add(ncp_data, ncp, 'jana', signed_by='test', source='https://example.invalid/dist/')
    check(img and img['file'].startswith('zgr-efr32mg26-zigbee_ncp-'), 'the radio mode image was not kept: %r' % img)
    FW[img['file']] = ncp_data
    check(sorted(p.name for p in fw_dir.iterdir()) == sorted(FW) and any(n.endswith('.gbl') for n in FW),
          'the test house has not the firmware files it should')
    FACTS.write_text(json.dumps({'admin_pw': ADMIN_PW, 'sbk': SBK,
                                 'fw': {k: base64.b64encode(v).decode() for k, v in FW.items()}}))


zigmon.load_config()


def facts():
    f = json.loads(FACTS.read_text())
    return f['admin_pw'], f['sbk'], {k: base64.b64decode(v) for k, v in f['fw'].items()}


def phase_copy():
    print(json.dumps(daemon().db_backup_now('-whole')['file']))


def phase_first():
    daemon()                    # its first start: the first administrator and first-login.txt
    check((STATE / 'first-login.txt').exists(), 'the fresh installation has no first password')


def phase_check(what, how):
    admin_pw, SBK, FW = facts()
    d = daemon()
    print('  %s: read back through zigmon' % what)
    tok, _w = d.login('jana', 'Jana-long-password-1', '192.168.40.10')
    check(bool(tok), '%s: the house\'s administrator cannot sign in with her password' % what)
    check(bool(d.login('petr', 'Petr-long-password-2', '192.168.40.10')[0]), '%s: an account did not come back' % what)
    check('cred-jana-1' in d.passkeys, '%s: the passkey did not come back' % what)
    # the house's own admin is the one back - not the fresh installation's first one
    check('admin' in d.accounts and d.accounts['admin']['pw'] == admin_pw,
          '%s: the fresh installation\'s first administrator was kept in place of the house\'s own' % what)
    rows = zigmon.sbk_rows(d, with_data=True)
    check(sorted(sha(bytes(r['data'])) for r in rows) == sorted(SBK), '%s: the Shelly device backups are not all back' % what)
    check(zigmon.sbk_settings(d) == {'on': True, 'at': '04:10', 'keep': 7}, '%s: the Shelly backups\' schedule is not back' % what)
    check(d.tv_rows() == TVS, '%s: the TVs and their pairing secrets are not back' % what)
    check([c['name'] for c in d.contacts()] == ['Babička', 'Plumber'], '%s: the contacts are not back' % what)
    check(len(d.notifier_keys()) == 1 and len(d.deck_installs()) == 1, '%s: the Notifier or Stream Deck keys are not back' % what)
    check((zigmon._acme_meta(d, 'acme_account') or {}).get('kid') == 'https://ca/acct/1', '%s: the ACME account is not back' % what)
    check([t.get('password') for t in zigmon.rb_targets(d)] == ['smb-secret-pw'],
          '%s: where the backups go is not back with its password' % what)
    repo = d.esp_fw_repo() + d.esp_rfw_repo() + d.esp_rimg_repo()   # (5.62) the radio images too, (14.8) the modes' images
    check(sorted(r['file'] for r in repo) == sorted(FW), '%s: the firmware repository\'s list is not back' % what)
    for r in repo:
        f = d._esp_rimg_file(r) if r.get('mode') else d._esp_rfw_file(r) if r.get('kind') == 'radio' else d._esp_fw_file(r)
        data = f.read_bytes() if f.exists() else b''
        # what zigmon itself checks before it sends one to a gateway
        check(data == FW.get(r['file']) and sha(data) == r['sha256'], '%s: %s is not back byte for byte' % (what, r['file']))


def phase_old():
    d = daemon()
    check(bool(d.login('jana', 'Jana-long-password-1', '192.168.40.10')[0]) and len(zigmon.sbk_rows(d)) == 6,
          'an older backup\'s database did not come back')


def files_back(what, A_TABLES, FW, page=False):
    """What came back as files, looked at before any daemon starts on it."""
    for name, img in FW.items():
        f = fw_dir / name
        check(f.is_file() and f.read_bytes() == img, '%s: %s is not back byte for byte' % (what, name))
        if f.is_file():
            s = f.stat()
            check((s.st_uid, s.st_gid) == (SVC_UID, SVC_GID) and (s.st_mode & 0o777) & ~0o640 == 0,
                  '%s: %s is %d:%d %o, not the service\'s and 0640 at most' % (
                      what, name, s.st_uid, s.st_gid, s.st_mode & 0o777))
    if fw_dir.is_dir():
        s = fw_dir.stat()
        check((s.st_uid, s.st_gid) == (SVC_UID, SVC_GID), '%s: the firmware folder is not the service\'s' % what)
    for day in ('2026-11-01', '2026-11-02', '2026-11-03'):
        z = STATE / 'backups' / ('zigbee2mqtt-%s.zip' % day)
        check(z.is_file() and day.encode() in z.read_bytes(), '%s: the Zigbee2MQTT backup of %s is not back' % (what, day))
    pk = STATE / 'tls' / 'pending.key'
    check(pk.is_file() and pk.read_bytes() == PENDING and (pk.stat().st_mode & 0o777) == 0o600
          and pk.stat().st_uid == SVC_UID, '%s: the waiting key of the certificate request is not back as it was' % what)
    check((STATE / 'acl-backups' / 'acl-20261101-120000').is_file(), '%s: the broker ACL\'s copy is not back' % what)
    check(json.loads(CONF.read_text()).get('rbackup_password') == 'backups-password-1',
          '%s: the configuration did not bring the password of the backups' % what)
    left = tables_of(DB, leave=('accounts', 'signins', 'passkeys'))
    want = {k: v for k, v in A_TABLES.items() if k not in ('accounts', 'signins', 'passkeys')}
    for t in sorted(set(want) | set(left)):
        check(left.get(t) == want.get(t), '%s: the table %s did not come back whole' % (what, t))
    con = sqlite3.connect(str(DB))
    gone = [r[0] for r in con.execute("SELECT key FROM meta WHERE key IN ('ntp:applied', 'net:job')")]
    con.close()
    check(not gone, '%s: the database still says the old machine had done %r to itself' % (what, gone))
    check(not (STATE / 'first-login.txt').exists(), '%s: the first password of the fresh installation is left behind' % what)
    if not page:
        check(FLAG.is_file() and FLAG.read_text() == 'on\n', '%s: the console switch is not back' % what)
        check((OWN / 'acme-before.json').is_file() and json.loads((OWN / 'acme-before.json').read_text()) == ACME_BEFORE
              and (os.stat(OWN / 'acme-before.json').st_mode & 0o777) == 0o600,
              '%s: the certificate from before ACME is not back in root\'s folder' % what)
        check((OWN / 'firewalld-rules.json').is_file(), '%s: root\'s firewalld rules are not back' % what)


PAGE_JS = r'''
const { chromium } = require('playwright');
const cfg = JSON.parse(require('fs').readFileSync(process.env.H_CFG, 'utf8'));
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage({viewport: {width: 1400, height: 1000}});
  const errs = [];
  p.on('pageerror', e => errs.push(String(e)));
  await p.route(/\?api=/, route => route.fulfill({status: 200, contentType: 'application/json', body: '{"ok": true}'}));
  await p.goto(cfg.url);
  await p.waitForTimeout(1000);
  const T = s => (s && s.textContent || '').replace(/\s+/g, ' ').trim();
  const r = await p.evaluate((cfg) => {
    const T = s => (s && s.textContent || '').replace(/\s+/g, ' ').trim();
    try { showTab('control'); showControlSection('sys-backup'); } catch (e) {}
    drawFull({ok: true, helper: true, list: [cfg.newest], dir: '/var/backups/zigmon'});
    const box = document.querySelector('#full-list .full-holds');
    const out = {title: box ? T(box.querySelector('h3')) : null,
                 rows: box ? Array.from(box.querySelectorAll('tbody tr')).map(tr => Array.from(tr.children).map(T)) : []};
    fullRestoreAsk(cfg.inspected);
    return out;
  }, cfg);
  await p.waitForTimeout(400);
  r.dialog = await p.evaluate(() => {
    const T = s => (s && s.textContent || '').replace(/\s+/g, ' ').trim();
    const m = Array.from(document.querySelectorAll('.full-holds')).pop();
    return {text: T(document.body), holds: m ? Array.from(m.querySelectorAll('tbody tr')).length : 0};
  });
  r.errs = errs;
  console.log(JSON.stringify(r));
  await b.close();
})().catch(e => { console.log(JSON.stringify({error: String(e)})); });
'''
PHP_PORT = 21101


def page_shows(newest, inspected):
    """The dashboard's Backup page: what the newest backup holds under the list, item by item,
    and in the dialog that puts one back - drawn by the real page in Chromium."""
    print('the dashboard shows what the newest backup holds, item by item')
    node_root = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip() \
        if shutil.which('npm') else ''
    if not shutil.which('php') or not node_root or not (Path(node_root) / 'playwright').exists():
        print('  SKIPPED (no php or no playwright here)')
        return
    (W / 'page.js').write_text(PAGE_JS)
    (W / 'page.json').write_text(json.dumps({'url': 'http://127.0.0.1:%d/index.php#control/sys-backup' % PHP_PORT,
                                             'newest': newest, 'inspected': inspected}))
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(HERE / 'web')],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    try:
        import socket
        import time
        for _ in range(50):
            try:
                socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=180, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_root, H_CFG=str(W / 'page.json')))
    finally:
        php.kill()
        php.wait()
    try:
        r = json.loads(got.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        r = {'error': (got.stdout + got.stderr)[-400:]}
    if not check(not r.get('error') and not r.get('errs'), 'the page broke: %r' % (r.get('error') or r.get('errs'))):
        return
    rows = {x[0]: x for x in r.get('rows') or [] if len(x) == 3}
    check(r.get('title') == 'What the newest backup holds', 'the page does not say what the newest backup holds: %r' % r.get('title'))
    check(rows.get('ESP32 gateway firmware files', [None, None, None])[1:] == ['ESP32 firmware', '4'],
          'the page does not list the firmware files: %r' % rows.get('ESP32 gateway firmware files'))
    check(any(k.startswith('Shelly device backups: 5') for k in rows), 'the page does not list the Shelly device backups')
    check(len(rows) == len(newest.get('holds') or []), 'the page lists %d items, the backup %d' % (
        len(rows), len(newest.get('holds') or [])))
    dt = (r.get('dialog') or {}).get('text') or ''
    check('ESP32 firmware · 4 file(s)' in dt and 'Root’s own' in dt and (r.get('dialog') or {}).get('holds') == len(rows),
          'the dialog that puts a backup back does not show its parts and what it holds')


def main():
    fresh_machine()
    (STATE / 'backups').mkdir()
    print('a house with everything in it')
    phase('fill')
    for day in ('2026-11-01', '2026-11-02', '2026-11-03'):
        (STATE / 'backups' / ('zigbee2mqtt-%s.zip' % day)).write_bytes(b'PK\x05\x06' + day.encode() + b'\0' * 10)
    (STATE / 'backups' / 'zigmon-settings-2026-11-03.json').write_text('{}')
    (STATE / 'tls').mkdir(mode=0o700)
    (STATE / 'tls' / 'pending.key').write_bytes(PENDING)
    os.chmod(STATE / 'tls' / 'pending.key', 0o600)
    (STATE / 'acl-backups').mkdir()
    (STATE / 'acl-backups' / 'acl-20261101-120000').write_text('user zigmon\ntopic readwrite #\n')
    (STATE / 'rbackup').mkdir()
    (STATE / 'rbackup' / 'half-sent.part').write_text('x')
    (OWN / 'acme-before.json').write_text(json.dumps(ACME_BEFORE))
    (OWN / 'firewalld-rules.json').write_text(json.dumps([['public', 'rule family="ipv4" accept']]))
    FLAG.write_text('on\n')
    CONF.write_text(json.dumps({'db_file': str(DB), 'pin': '', 'rbackup_password': 'backups-password-1'}))
    A_TABLES = tables_of(DB)
    _admin_pw, _sbk, FW = facts()

    # ---- the backup ------------------------------------------------------------------------
    print('the backup of the whole installation')
    copy = phase('copy')
    st = helper({'kind': 'full_make', 'id': 'm1', 'why': 'by hand', 'db': copy, 'keep': 5})
    made = (st.get('made') or {}).get('file', '')
    if not check(st.get('state') == 'done' and made, 'no backup made: %r' % st):
        return
    parts = set((st.get('made') or {}).get('parts') or [])
    check({'database', 'config', 'zigbee', 'esp_firmware', 'state', 'helper', 'system'} <= parts,
          'the backup lacks a part: %r' % sorted(parts))
    with tarfile.open(str(FULL / made)) as t:
        man = json.loads(t.extractfile([m for m in t.getmembers() if m.name.endswith('/MANIFEST.json')][0]).read())
        restore_txt = t.extractfile([m for m in t.getmembers() if m.name.endswith('/RESTORE.txt')][0]).read().decode()
    paths = {f['path'] for f in man['files']}
    check(all(str(fw_dir / n) in paths for n in FW), 'the firmware files are not in the backup')
    check(sum(1 for p in paths if 'zigbee2mqtt-' in p) == 3, 'not every Zigbee2MQTT backup kept is in it')
    check(str(STATE / 'tls' / 'pending.key') in paths and str(STATE / 'acl-backups' / 'acl-20261101-120000') in paths,
          'zigmon\'s own files beside the database are not in it')
    check(str(OWN / 'acme-before.json') in paths and str(OWN / 'firewalld-rules.json') in paths,
          'root\'s own files are not in it')
    check(str(FLAG) in paths, 'the console switch is not in it')
    check(not any('backup.key' in p for p in paths), 'the key that seals the backups went into one')
    check(not any(x in p for p in paths for x in ('zigmon-settings-', 'rbackup', 'first-login', 'zigmon-db-')),
          'something derived or half done went into the backup: %r' % sorted(paths))
    holds = {h['item']: h for h in man.get('holds') or []}
    for item, n in (('accounts', 3), ('passkeys', 1), ('shelly_backups', 5), ('tvs', 3), ('contacts', 2),
                    ('notifier_keys', 1), ('deck_installs', 1), ('esp_firmware', 4), ('esp_firmware_list', 2),
                    ('esp_gateways', 1), ('esp_gateway_backups', 1), ('acme_account', 1), ('rbackup_targets', 1),
                    ('blocked', 1), ('zigbee', 3), ('tls_pending', 1), ('acl_copies', 1), ('acme_before', 1),
                    ('firewalld_rules', 1), ('shelly_backup_settings', 1)):
        check((holds.get(item) or {}).get('count') == n, 'the backup says it holds %r of %s, not %d' % (
            (holds.get(item) or {}).get('count'), item, n))
    check('2 device' in (holds.get('shelly_backups') or {}).get('words', ''), 'the Shelly backups are not said per device')
    check('1 apple, 1 lg, 1 samsung' in (holds.get('tvs') or {}).get('words', ''), 'the TVs are not said per brand')
    check('password of the backups' in (holds.get('config') or {}).get('words', ''),
          'the item list does not say the password of the backups is in it')
    check(not any(x in json.dumps(man.get('holds')) for x in ('smb-secret-pw', 'samsung-token-1', 'Jana-long', 'gw-secret')),
          'the item list carries a secret')

    # what --full-inspect and the dashboard's list say
    got = helper(args=['--inspect', str(FULL / made)])
    try:
        ins = json.loads(got.stdout)
    except ValueError:
        ins = {}
        print(got.stdout, got.stderr)
    ip = {p['part']: p for p in ins.get('parts') or []}
    check(ip.get('esp_firmware', {}).get('files') == len(FW) == 4 and all(str(fw_dir / n) in ip['esp_firmware']['paths'] for n in FW),
          '--full-inspect does not list the firmware files: %r' % ip.get('esp_firmware'))
    check({h['item'] for h in ins.get('holds') or []} >= {'shelly_backups', 'esp_firmware', 'tvs', 'accounts'},
          '--full-inspect does not say what it holds item by item')
    look = json.loads((STATE / 'root' / 'look.json').read_text())
    newest = (look.get('full') or [{}])[0]
    check(newest.get('file') == made and {h['item'] for h in newest.get('holds') or []} >= {'esp_firmware', 'shelly_backups'},
          'the dashboard\'s list does not say what the newest backup holds: %r' % newest)
    shutil.copy(str(FULL / made), str(KEEP / made))
    page_shows(newest, dict(ins, file=made))

    # ---- a new machine, put back from the command line -------------------------------------
    print('a new machine: everything put back by root on the command line')
    fresh_machine()
    phase('first')
    got = helper(args=['--restore', str(KEEP / made), '--yes'])
    check(got.returncode == 0, 'the backup did not go back on the new machine: %s %s' % (got.stdout[-800:], got.stderr[-800:]))
    files_back('the command line', A_TABLES, FW)
    phase('check', 'the command line', 'cli')

    # ---- a new machine, put back from the dashboard ----------------------------------------
    print('a new machine: put back from the dashboard (a backup made elsewhere)')
    fresh_machine()
    phase('first')
    (STATE / 'root' / 'in').mkdir()
    shutil.copy(str(KEEP / made), str(STATE / 'root' / 'in' / 'upload-p1.bin'))
    st = helper({'kind': 'full_put', 'id': 'p1', 'file': 'upload-p1.bin'})
    info = st.get('inspected') or {}
    check(info.get('trusted') is False, 'a backup from the old machine is taken as this one\'s own')
    check(set(info.get('from_page') or []) == {'database', 'config', 'zigbee', 'esp_firmware', 'state'},
          'from the page a backup made elsewhere gives back the wrong parts: %r' % info.get('from_page'))
    st = helper({'kind': 'full_restore', 'id': 'p2', 'file': info.get('file'), 'parts': ['helper']})
    check(st.get('state') == 'failed' and not (OWN / 'acme-before.json').exists(),
          'root\'s own files were put back from an uploaded backup')
    st = helper({'kind': 'full_restore', 'id': 'p3', 'file': info.get('file'), 'parts': info.get('from_page') or []})
    check(st.get('state') == 'done', 'the parts the page may put back did not go back: %r' % st.get('said'))
    files_back('the dashboard', A_TABLES, FW, page=True)
    phase('check', 'the dashboard', 'page')

    # ---- a backup of an older zigmon --------------------------------------------------------
    print('a backup made by an older zigmon still goes back')
    old_parts = ('database', 'config', 'web', 'tls', 'broker', 'firewall', 'system', 'zigbee')
    old = KEEP / made.replace('.tar.gz', '-old.tar.gz')
    with tarfile.open(str(KEEP / made)) as t, tarfile.open(str(old), 'w:gz') as out:
        m = json.loads(t.extractfile([x for x in t.getmembers() if x.name.endswith('/MANIFEST.json')][0]).read())
        zips = sorted(f['path'] for f in m['files'] if f['part'] == 'zigbee')
        m['files'] = [f for f in m['files'] if f['part'] in old_parts and f['path'] != str(FLAG)
                      and (f['part'] != 'zigbee' or f['path'] == zips[-1])]
        m.pop('holds', None)
        keep_arcs = {f['archive'] for f in m['files']}
        for x in t.getmembers():
            if x.name.endswith('/MANIFEST.json'):
                body = json.dumps(m, indent=1, sort_keys=True).encode()
                x.size = len(body)
                out.addfile(x, io.BytesIO(body))
            elif x.name.endswith('/MANIFEST.mac'):
                continue
            elif x.name in keep_arcs or x.name.endswith('/RESTORE.txt'):
                out.addfile(x, t.extractfile(x))
    fresh_machine()
    phase('first')
    got = helper(args=['--inspect', str(old)])
    ins = json.loads(got.stdout) if got.returncode == 0 else {}
    check(ins.get('holds') == [] and 'esp_firmware' not in {p['part'] for p in ins.get('parts') or []},
          'an older backup was not read as one: %s' % got.stderr[-300:])
    got = helper(args=['--restore', str(old), '--yes'])
    check(got.returncode == 0, 'an older backup did not go back: %s %s' % (got.stdout[-500:], got.stderr[-500:]))
    phase('old')

    # ---- the same words everywhere ----------------------------------------------------------
    print('what a backup holds: the same words in RESTORE.txt, README.md and the page')
    src = HELPER.read_text()
    table = re.search(r'FULL_TABLE = """(.*?)"""', src, re.S).group(1)
    check(table == zigmon.FULL_TABLE, 'the table in zigmon.py\'s RESTORE.txt is not the one in root\'s helper')
    check(table in restore_txt, 'the RESTORE.txt in the backup has not the table')
    check(table in zigmon.rb_restore_txt('zigmon-full-h-1.tar.gz.enc'),
          'the RESTORE.txt beside a backup sent away has not the table')
    readme = (HERE / 'README.md').read_text()
    sect = readme[readme.index('#### What a full backup holds'):]
    sect = sect[:sect.index('\n## ')] if '\n## ' in sect else sect
    spec_parts = re.findall(r"'([a-z_]+)'", re.search(r"^PARTS = \((.*?)\)", src, re.S | re.M).group(1))
    page = (HERE / 'web' / 'index.php').read_text()
    fp = re.search(r'var FULL_PARTS = \{(.*?)\};', page, re.S).group(1)
    for part in spec_parts:
        check('| `%s` |' % part in sect, 'README.md\'s table has no row for the part %s' % part)
        check('\n  %s ' % part in table, 'RESTORE.txt\'s table has no line for the part %s' % part)
        check(re.search(r'\b%s:' % part, fp), 'the page has no name for the part %s' % part)
    for word in ('backup.key', 'SELinux', 'install.sh', 'zigmon-db-', 'Zigbee2MQTT\'s data folder'):
        check(word in sect, 'README.md does not say why %s is left out' % word)
    check('function fullHolds(' in page and 'fullHolds(newest.holds' in page and 'fullHolds(info.holds' in page,
          'the page does not show what a backup holds')
    check("'esp_firmware', 'state', 'helper']}" in (HERE / 'zigmon.py').read_text(),
          'the daemon does not offer every part to the page')


if PHASE:
    {'fill': phase_fill, 'copy': phase_copy, 'first': phase_first, 'check': phase_check,
     'old': phase_old}[PHASE[0]](*PHASE[1:])
    sys.exit(1 if bad else 0)
try:
    main()
except Exception:                                            # noqa: BLE001
    import traceback
    traceback.print_exc()
    check(False, 'the check broke')
if bad:
    print('\n%d check(s) failed' % len(bad))
    sys.exit(1)
print('a backup of the whole installation holds the whole house, and gives it back')
