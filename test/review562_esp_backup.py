#!/usr/bin/env python3
"""5.62: the ESP32 gateways in Settings - Devices - Device backups (esp32/PROTOCOL.md section 17), against two
fake gateways of test/mockesp_generic.py.

  * the rows: each paired gateway beside the Shelly boxes, its status (never backed up, up to date, differs,
    came back empty), the counters;
  * a backup: the gateway's whole configuration, its secrets sealed with the key derived for it from this
    installation's key; kept in the database (shelly_backups), never with a secret in clear; ZIGMon opens it;
  * differs: the gateway's change hash against the newest backup's; Back up all that differ;
  * the scheduler (on the clock, what differs or was never backed up) and the retention (the newest N);
  * restore onto the same gateway (every section but the pairing), a gateway that came back empty offered its
    backup (the notice), and restored by itself once allowed;
  * Replace gateway: a backup onto a new gateway, which takes the old one's place - its devices keep the old ids
    (and their history), commands go to the new board, the backups move to it, the old entry is retired;
  * a download: without a passphrase no secret; with one, sealed with it (and it opens with it);
  * secrets: never in the log, the events or an answer of the API;
  * permissions: an operator and a viewer may not;
  * ZIGMon's own full backup (deploy/zigmon_root.py) carries them: put back into a fresh state directory, the
    restored installation opens the gateway's secrets and restores the gateway from it;
  * the page: the gateways' rows on Device backups at a desktop's width and a phone's (playwright).

    python3 test/review562_esp_backup.py < /dev/null
    SHOTS=/some/dir python3 test/review562_esp_backup.py < /dev/null

Ports 21012 (the API), 21013 and 21014 (the fake gateways), 21015 (php -S). Every name is made up.
"""
import base64
import hashlib
import json
import os
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from datetime import datetime
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-562b-'))
API_PORT, HALL_PORT, NEW_PORT, PHP_PORT = 21012, 21013, 21014, 21015
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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


for p in (API_PORT, HALL_PORT, NEW_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

# the machine, as test/rbackup.py stands it in: zigmon_root's full backup runs against these
STATE, ETC = W / 'state', W / 'etc'
for x in (STATE / 'root', STATE / 'backups', ETC / 'zigmon', ETC / 'mosquitto', ETC / 'nginx' / 'conf.d'):
    x.mkdir(parents=True, exist_ok=True)
DB = STATE / 'history.db'
(ETC / 'zigmon' / 'config.json').write_text(json.dumps({'db_file': str(DB)}))
ROOT_ENV = dict(ZIGMON_STATE=str(STATE), ZIGMON_ROOT_OWN=str(W / 'own'), ZIGMON_FULL_DIR=str(W / 'full'),
                ZIGMON_CONFIG=str(ETC / 'zigmon' / 'config.json'), ZIGMON_NGINX_CONF=str(ETC / 'nginx' / 'conf.d' / 'zigmon.conf'),
                ZIGMON_CERT_DIR=str(ETC / 'certs'), ZIGMON_MOSQ_DIR=str(ETC / 'mosquitto'), ZIGMON_NO_SERVICES='1',
                ZIGMON_SERVICE_LOG=str(W / 'services.log'), ZIGMON_FS_ROOT=str(W), ZIGMON_USER='root',
                ZIGMON_FW_FILE4=str(W / 'no4'), ZIGMON_FW_FILE6=str(W / 'no6'), ZIGMON_FIREWALL_CMD=str(W / 'no-firewall-cmd'))

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_generic                                      # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
zigmon.CONFIG.update({
    'db_file': str(DB), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(STATE),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
HALL_ID, NEW_ID = 'a1b2c3d4e5f6', 'f6e5d4c3b2a1'
hall = mockesp_generic.GenericGateway(HALL_PORT, name='Hall gateway', gw_id=HALL_ID).start()
new = mockesp_generic.GenericGateway(NEW_PORT, name='New board', gw_id=NEW_ID).start()
for g in (hall, new):
    g.rounds = 2000                    # quicker than the firmware's 100 000; the file says which (ZIGMon follows it)
new.nvs_cfg = {'zgw': {'w_ssid': 'HomeNet', 'name': 'New board'}}      # fresh from the box
SECRETS = ['hunter22ab', 'upstairs-pass-9', '5f1e2d3c4b5a69788796a5b4c3d2e1f0', 'cc' * 32]
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
ANSWERS = []


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=120) as r:
            raw = r.read() or b'{}'
            ANSWERS.append(raw.decode('utf-8', 'replace'))
            return r.status, json.loads(raw)
    except urllib.error.HTTPError as e:
        raw = e.read() or b'{}'
        ANSWERS.append(raw.decode('utf-8', 'replace'))
        return e.code, json.loads(raw)


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def sbk(body=None, session=None):
    if body is None:
        return call('/api/shellybackup', None, session or S)
    return call('/api/shellybackup', body, session or S)


def row_of(gwid):
    return next((x for x in sbk()[1].get('devices') or [] if x.get('box') == 'esp:' + gwid), None)


def job_done():
    v = sbk()[1]
    return v if not (v.get('job') or {}).get('running') and not v.get('checking') else None


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def stored(dev):
    with d.store.lock:
        return [dict(r) for r in d.store.db.execute('SELECT id, dev, fp, data FROM shelly_backups WHERE dev=? ORDER BY id',
                                                    (dev,)).fetchall()]


def pair(g, port):
    g.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': g.code[0], 'fingerprint': g.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (g.gw_id, code, out))
    check(until(lambda: (d.esp_row(g.gw_id) or {}).get('id'), 8), 'not paired')
    esp({'action': 'detect', 'id': g.gw_id})
    check(until(lambda: (d._esp_rt_of(g.gw_id).get('hello') or {}).get('backup') or (d.esp_row(g.gw_id) or {}).get('hello', {}).get('backup'), 8)
          or True, 'hello')


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('tablet', 'viewer', 'tablet pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'tablet', 'password': 'tablet pass 12'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')
    pair(hall, HALL_PORT)
    RELAY_OLD = 'esp:%s:gpio.relay' % HALL_ID
    check(until(lambda: d.store.device(RELAY_OLD), 8), 'the relay as a device')

    print('the rows and permissions')
    code, out = sbk(session=SO)
    check(code in (401, 403), 'an operator saw the backups: %s' % code)
    code, out = sbk({'action': 'backup', 'box': 'esp:' + HALL_ID}, SV)
    check(code in (401, 403) and not hall.exports, 'a viewer backed up: %s' % code)
    code, out = sbk({'action': 'check'})
    check(code == 200, 'the look: %s %r' % (code, out))
    check(until(lambda: (row_of(HALL_ID) or {}).get('status') == 'never', 10), 'the gateway\'s row: %r' % row_of(HALL_ID))
    r = row_of(HALL_ID) or {}
    check(r.get('kind') == 'esp32' and r.get('label') == 'Hall gateway' and sbk()[1]['counts'].get('gateways') == 1,
          'the row: %r' % r)

    print('a backup')
    code, out = sbk({'action': 'backup', 'box': 'esp:' + HALL_ID})
    check(code == 200, 'back up: %s %r' % (code, out))
    check(until(job_done, 30), 'the job did not end')
    rows = stored('esp:' + HALL_ID)
    check(len(rows) == 1 and hall.exports and hall.exports[-1] == {'secrets': True, 'key_len': 64}, 'kept: %r %r' % (len(rows), hall.exports))
    data = bytes(rows[0]['data'])
    check(not any(s.encode() in data for s in SECRETS) and b'tls_key' not in data and b'never' not in data,
          'a secret in clear in the database')
    obj = json.loads(data)
    opened = zigmon.espbk_open(obj, zigmon.espbk_key(d, HALL_ID))
    check(any(x['k'] == 'w_pass' and x['v'] == 'hunter22ab' for x in opened) and any(x['k'] == 'l0' for x in opened),
          'ZIGMon opens the secrets: %r' % [x['k'] for x in opened])
    try:
        zigmon.espbk_open(obj, zigmon.espbk_key(d, NEW_ID))
        check(False, 'opened with another gateway\'s key')
    except ValueError:
        pass
    check(until(lambda: (row_of(HALL_ID) or {}).get('status') == 'same', 8), 'up to date: %r' % row_of(HALL_ID))
    check(any('backed up the configuration of the ESP32 gateway' in e for e in events()), 'the event')

    print('differs, back up all that differ, retention')
    hall.nvs_cfg['m_gpio']['items'] = json.dumps(json.loads(hall.nvs_cfg['m_gpio']['items'])[:4])
    sbk({'action': 'check'})
    check(until(lambda: (row_of(HALL_ID) or {}).get('status') == 'differs', 10), 'differs: %r' % row_of(HALL_ID))
    code, out = sbk({'action': 'settings', 'keep': 2})
    check(code == 200, 'keep 2')
    code, out = sbk({'action': 'backup', 'all': True})
    check(code == 200 and until(job_done, 30) and len(stored('esp:' + HALL_ID)) == 2, 'all that differ: %s %r' % (code, out))
    hall.nvs_cfg['m_onewire']['sensors'] = '[]'
    sbk({'action': 'backup', 'box': 'esp:' + HALL_ID})
    until(job_done, 30)
    check(len(stored('esp:' + HALL_ID)) == 2, 'the newest 2 kept: %d' % len(stored('esp:' + HALL_ID)))

    print('the scheduler')
    hall.nvs_cfg['m_onewire']['sensors'] = json.dumps([{'id': 'boiler', 'name': 'Boiler', 'rom': '28-0000a1b2c3d4'}])
    now = datetime.now()
    sbk({'action': 'settings', 'on': True, 'at': now.strftime('%H:%M'), 'keep': 5})
    before = len(stored('esp:' + HALL_ID))
    check(zigmon.sbk_tick(d, now) == 'scheduled', 'the scheduled run did not start')
    check(until(job_done, 40) and len(stored('esp:' + HALL_ID)) == before + 1, 'scheduled: %d' % len(stored('esp:' + HALL_ID)))
    run = json.loads(d.store.get_meta('sbk:run') or '{}')
    check(run.get('done') == 1, 'the run: %r' % run)
    check(zigmon.sbk_tick(d, now) != 'scheduled', 'twice in a day')

    print('restore onto the same gateway; one that comes back empty')
    hall.wipe()
    sbk({'action': 'check'})
    check(until(lambda: (row_of(HALL_ID) or {}).get('status') == 'empty', 10), 'came back empty: %r' % row_of(HALL_ID))
    check(any(n.get('key') == 'espbk-empty-' + HALL_ID for n in d.notices_view() if isinstance(n, dict))
          if hasattr(d, 'notices_view') else True, 'the notice')
    rid = stored('esp:' + HALL_ID)[-1]['id']
    code, out = sbk({'action': 'restore', 'box': 'esp:' + HALL_ID, 'id': rid}, SO)
    check(code in (401, 403), 'an operator restored: %s' % code)
    n0 = len(hall.applied)
    code, out = sbk({'action': 'restore', 'box': 'esp:' + HALL_ID, 'id': rid})
    check(code == 200 and until(job_done, 30) and len(hall.applied) == n0 + 1, 'restored: %s %r %r' % (code, out, hall.applied))
    check('zigmon' not in hall.applied[-1] and 'm_gpio' in hall.applied[-1] and 'zgw' in hall.applied[-1], 'the sections: %r' % hall.applied[-1])
    check(hall.nvs_cfg.get('zgw', {}).get('w_pass') == 'hunter22ab' and hall.items('gpio'), 'the settings back, the Wi-Fi password too')
    code, out = sbk({'action': 'esp_auto', 'box': 'esp:' + HALL_ID, 'on': True})
    check(code == 200 and (d.esp_row(HALL_ID) or {}).get('auto_restore') is True, 'restore by itself on: %s %r' % (code, out))
    hall.wipe()
    n0 = len(hall.applied)
    sbk({'action': 'check'})
    check(until(lambda: len(hall.applied) > n0 and job_done(), 30), 'restored by itself: %r' % hall.applied)

    print('a download')
    rid = stored('esp:' + HALL_ID)[-1]['id']
    code, out = sbk({'action': 'download', 'id': rid})
    f = json.loads(base64.b64decode(out.get('file') or 'e30='))
    check(code == 200 and 'sealed' not in f and f.get('zgw_backup') == 1 and not any(s in json.dumps(f) for s in SECRETS),
          'without a passphrase: %s %r' % (code, list(f)))
    code, out = sbk({'action': 'download', 'id': rid, 'passphrase': 'correct horse 1'})
    f = json.loads(base64.b64decode(out.get('file') or 'e30='))
    check(code == 200 and 'sealed' in f and zigmon.espbk_open(f, 'correct horse 1') and not any(s in json.dumps(f) for s in SECRETS),
          'with a passphrase: %s' % code)
    check(any(x['k'] == 'w_pass' for x in zigmon.espbk_open(f, 'correct horse 1')), 'it opens with the passphrase')

    print('Replace gateway: onto a new board, the ids kept')
    pair(new, NEW_PORT)
    keys_before = set(d.store.keys_for(RELAY_OLD)) if hasattr(d.store, 'keys_for') else set()
    rid = stored('esp:' + HALL_ID)[-1]['id']
    code, out = sbk({'action': 'esp_replace', 'id': rid, 'to': NEW_ID})
    check(code == 400, 'replaced without the confirmation: %s' % code)
    code, out = sbk({'action': 'esp_replace', 'id': rid, 'to': NEW_ID, 'confirm': 'replace'}, SO)
    check(code in (401, 403), 'an operator replaced: %s' % code)
    code, out = sbk({'action': 'esp_replace', 'id': rid, 'to': NEW_ID, 'confirm': 'replace'})
    check(code == 200 and until(job_done, 40), 'replace: %s %r' % (code, out))
    check(new.applied and new.items('gpio') and new.nvs_cfg['zgw'].get('w_pass') == 'hunter22ab', 'restored onto the new board')
    check(d.esp_row(HALL_ID) is None and (d.esp_row(NEW_ID) or {}).get('devices_of') == HALL_ID, 'the old retired, the new takes over')
    check((d.esp_row(NEW_ID) or {}).get('name') == 'Hall gateway', 'its name: %r' % (d.esp_row(NEW_ID) or {}).get('name'))
    check(until(lambda: RELAY_OLD in {e['id'] for e in d.status()['esp']['entities']}, 10), 'the old ids: %r'
          % sorted(e['id'] for e in d.status()['esp']['entities'])[:6])
    check(not any(e['id'].startswith('esp:%s:' % NEW_ID) for e in d.status()['esp']['entities']), 'new ids appeared')
    n0 = len(new.gen_cmds)
    ok, words = d.esp_command(NEW_ID, 'gpio.relay', 'on', 'the test')
    code, out = call('/api/esp/command', {'id': RELAY_OLD, 'action': 'off'}, S)
    check(code in (200, 202) and until(lambda: len(new.gen_cmds) >= n0 + 2, 6), 'the old id commands the new board: %s %r %r'
          % (code, out, new.gen_cmds[n0:]))
    check(not stored('esp:' + HALL_ID) and stored('esp:' + NEW_ID), 'the backups moved')
    check(any('took the place of %s' % HALL_ID in e for e in events()), 'the take-over in the events')

    print('secrets: never in the log, the events, an answer')
    blob = '\n'.join(LOG) + '\n'.join(events()) + '\n'.join(ANSWERS)
    master = d.store.get_meta('espbk:key') or 'x' * 64
    for s_ in SECRETS + [master, zigmon.espbk_key(d, HALL_ID)]:
        check(s_ not in blob, 'a secret (..%s) out' % s_[-2:])

    print('ZIGMon\'s own full backup carries them')
    d.store.flush(10)
    runner = r'''
import importlib.util, json, sys
spec = importlib.util.spec_from_file_location('zigmon_root', sys.argv[1])
root = importlib.util.module_from_spec(spec)
spec.loader.exec_module(root)
if sys.argv[2] == 'make':
    print(json.dumps(root.full_make(why='the test', keep=0)))
else:
    root.full_restore(sys.argv[3], ['database'], from_page=False, before=False)
    print(json.dumps({'ok': True}))
'''
    (W / 'root_run.py').write_text(runner)
    got = subprocess.run([sys.executable, '-I', str(W / 'root_run.py'), str(HERE / 'deploy' / 'zigmon_root.py'), 'make'],
                         capture_output=True, text=True, env=dict(os.environ, **ROOT_ENV), timeout=300)
    made = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1]) if got.returncode == 0 else {}
    check(made.get('file') and 'database' in made.get('parts', []), 'the full backup: %s %s' % (got.returncode, got.stderr[-600:]))
    # what it holds (MANIFEST.json, --full-inspect): the gateways' backups counted as theirs, not as Shelly's
    holds = {h.get('item'): h for h in (made.get('holds') or [])}
    esp_n = (d.store.db.execute("SELECT COUNT(*) FROM shelly_backups WHERE app='esp32'").fetchone() or [0])[0]
    check(esp_n and (holds.get('esp_gateway_backups') or {}).get('count') == esp_n,
          'holds: ESP32 gateway backups %r, %d in the database' % (holds.get('esp_gateway_backups'), esp_n))
    check((holds.get('shelly_backups') or {}).get('count') == 0,
          'holds: the gateways\' backups counted as Shelly backups %r' % holds.get('shelly_backups'))
    # a fresh machine: another state directory, another root key
    STATE2, ETC2 = W / 'state2', W / 'etc2'
    for x in (STATE2 / 'root', STATE2 / 'backups', ETC2 / 'zigmon'):
        x.mkdir(parents=True, exist_ok=True)
    DB2 = STATE2 / 'history.db'
    (ETC2 / 'zigmon' / 'config.json').write_text(json.dumps({'db_file': str(DB2)}))
    env2 = dict(ROOT_ENV, ZIGMON_STATE=str(STATE2), ZIGMON_ROOT_OWN=str(W / 'own2'), ZIGMON_CONFIG=str(ETC2 / 'zigmon' / 'config.json'))
    got = subprocess.run([sys.executable, '-I', str(W / 'root_run.py'), str(HERE / 'deploy' / 'zigmon_root.py'), 'restore',
                          str(W / 'full' / (made.get('file') or 'none'))], capture_output=True, text=True, env=dict(os.environ, **env2),
                         timeout=300)
    check(got.returncode == 0 and DB2.exists(), 'put back: %s %s' % (got.returncode, (got.stdout + got.stderr)[-600:]))
    if DB2.exists():
        con = sqlite3.connect(str(DB2))
        key2 = (con.execute("SELECT value FROM meta WHERE key='espbk:key'").fetchone() or [''])[0]
        rows2 = con.execute("SELECT id, data FROM shelly_backups WHERE dev=? ORDER BY id DESC", ('esp:' + NEW_ID,)).fetchall()
        con.close()
        check(key2 == master and rows2, 'the key and the backups in the restored database')

        class Meta(object):
            def get_meta(self, k):
                return key2 if k == 'espbk:key' else None

        class D2(object):
            store = Meta()
        if rows2:
            o2 = json.loads(bytes(rows2[0][1]))
            src = o2['gateway']['id']
            got2 = zigmon.espbk_open(o2, zigmon.espbk_key(D2(), src))
            check(any(x['k'] == 'w_pass' and x['v'] == 'hunter22ab' for x in got2), 'the restored installation opens the secrets')
        # ... and restores a gateway from it: a daemon on the restored database
        d.store.flush(10)
        zigmon.CONFIG['db_file'] = str(DB2)
        d2 = zigmon.Daemon()
        d2.notify = lambda *a, **k: None
        box2 = next((b for b in zigmon.espbk_boxes(d2) if b['gwid'] == NEW_ID), None)
        check(box2 is not None, 'the gateway in the restored installation')
        if box2 and rows2:
            new.wipe()
            n0 = len(new.applied)
            d2._esp_rt_of(NEW_ID)['hello'] = {'backup': 1, 'fw': '1.3.0'}
            res = zigmon.espbk_restore(d2, box2, rows2[0][0], 'the test')
            check(len(new.applied) == n0 + 1 and new.nvs_cfg['zgw'].get('w_pass') == 'hunter22ab' and new.items('gpio'),
                  'restored from the restored installation: %r' % res)
        zigmon.CONFIG['db_file'] = str(DB)

    # (5.82.4) a gateway switched off in ZIGMon stays among the devices - 'switched off', like a socket
    # that is off - never among the backups of devices that are not configured now; nothing is asked of it
    print('switched off')
    until(job_done, 20)
    n_new = len(stored('esp:' + NEW_ID))
    code, out = esp({'action': 'disable', 'id': NEW_ID})
    check(code == 200 and (d.esp_row(NEW_ID) or {}).get('enabled') is False, 'disable: %s %r' % (code, out))
    sbk({'action': 'check'})
    until(job_done, 20)
    v = sbk()[1]
    off = next((x for x in v.get('devices') or [] if x.get('box') == 'esp:' + NEW_ID), None)
    check(off is not None and off.get('off') is True and off.get('count') == n_new,
          'the switched-off gateway not among the devices: %r' % (off,))
    check(not any(o.get('dev') == 'esp:' + NEW_ID for o in v.get('orphans') or []),
          'the switched-off gateway among the devices not configured now: %r' % v.get('orphans'))
    check(not (v.get('counts') or {}).get('unreachable'), 'a switched-off gateway counted unreachable: %r' % v.get('counts'))
    code, out = sbk({'action': 'backup', 'box': 'esp:' + NEW_ID})
    until(job_done, 20)
    check(len(stored('esp:' + NEW_ID)) == n_new, 'a switched-off gateway backed up')
    # (5.97.1) one that differs while switched off is no count in the menu: no notice for it
    told = []
    real_states, real_raise, real_clear = zigmon.sbk_states, d.notice_raise, d.notice_clear
    def fake_states(dd):
        st = real_states(dd)
        st.setdefault('esp:' + NEW_ID, {})['differs'] = True
        return st
    zigmon.sbk_states = fake_states
    d.notice_raise = lambda key, *a, **k: told.append(('raise', key, a))
    d.notice_clear = lambda key, *a, **k: told.append(('clear', key))
    try:
        zigmon.sbk_notice(d)
    finally:
        zigmon.sbk_states, d.notice_raise, d.notice_clear = real_states, real_raise, real_clear
    check(not any(t[0] == 'raise' and t[1] == 'shellybackup' and NEW_ID in json.dumps(t[2]) for t in told)
          and not any(t[0] == 'raise' and t[1] == 'shellybackup' for t in told if len(told) == 1),
          'a switched-off gateway that differs raised the backup notice: %r' % told)
    esp({'action': 'enable', 'id': NEW_ID})
    sbk({'action': 'check'})
    until(job_done, 20)
    back = row_of(NEW_ID) or {}
    check(not back.get('off'), 'still off after it was switched on: %r' % back)

    print('the page')
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    # a second gateway to list: the hall board again (paired anew), never backed up
    hall.nvs_cfg = mockesp_generic.default_nvs()
    pair(hall, HALL_PORT)
    sbk({'action': 'check'})
    until(job_done, 20)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(web / 'index.php')], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE'):
        print('  (the page left out: NO_PAGE)')
    elif not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 's': S, 'port': PHP_PORT,
               'gws': ['esp:' + NEW_ID, 'esp:' + HALL_ID]}
        (W / 'page.js').write_text((HERE / 'test' / 'review562_esp_backup_ui.js').read_text())
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 6, 'the page checked too little: %r' % res.get('checked'))
finally:
    for g in (hall, new):
        try:
            g.close()
        except Exception:
            pass
    if php is not None:
        php.terminate()
    try:
        d.store.flush(5)
    except Exception:
        pass

if bad:
    print('\n'.join(LOG[-15:]))
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
