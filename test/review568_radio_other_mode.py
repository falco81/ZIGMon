#!/usr/bin/env python3
"""A gateway whose EFR32 runs another radio mode than ZIGMon radio (a Zigbee router of 64 children, its console silent:
"assumed running"), and the finished update jobs cleared - against three fake SLZB-06Mg26U gateways
(test/mockesp_efr32modes.py):

  * Running on (Settings -> Devices -> Firmware -> Radio mode images): a gateway is listed on the image its radio runs
    although its GET /radio-mode is only "assumed" and its image record names no version (a switch from a pin not yet
    looked at, or from the gateway's own page: the file's name only) - marked "assumed"; the standard router on the
    standard row (its file's name), nothing on the coordinator's, never a guess between two builds (no image record and
    two routers: on none); the ZIGMon radio 1.0.2 row on none (nobody runs it);
  * ZIGMon radio is not running there: its radio_fw offers no update (update None, other_mode says the mode and the
    build: "Zigbee router (EmberZNet) · 64 children", its version from the repository's image), the automatic update
    leaves it alone; a gateway running ZIGMon radio 1.0.1 is still offered 1.0.2;
  * fw_dismiss (an administrator's): a finished job cleared (dismissed in the view, kept so in the store across a
    reload), a running one refused (409), an unknown one 400, an operator 403; no firmware file removed;
  * the page (Playwright, NO_PAGE=1 leaves it out): the Running on pill marked assumed, the gateway's tile without a
    "Radio 1.0.2" badge, its sheet's Radio section saying the mode (not "nothing answers", no "Update available"), the
    "Update the gateways' radios" dialog listing it as "runs Zigbee router (EmberZNet) · 64 children — installing ZIGMon
    radio switches the mode" and never choosing it (All with an older version, or opened from its own row), the job
    panel's Clear (gone after a reload too).
Fails before: Running on said "none" for an assumed router without a version, the radio row said "nothing answers ·
Update available 1.0.2" and the dialog pre-chose it as an older version, there was no fw_dismiss and no Clear.

    python3 test/review568_radio_other_mode.py < /dev/null

Ports 21680 (the API), 21681-21683 (the gateways), 21686 (php -S). Every name, address and key is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-r568-'))
API_PORT, PHP_PORT = 21680, 21686
GW_PORTS = {'r64': 21681, 'rstd': 21682, 'zr': 21683}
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


for p_ in [API_PORT, PHP_PORT] + list(GW_PORTS.values()):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_efr32modes                                   # noqa: E402

FW_JSON = json.loads((HERE / 'esp32' / 'dist' / 'firmware.json').read_text())
LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
d.ESP_RMODE_MIN_S = 0

# the repository: the release's third-party radio images (their entries; the files are not needed for the view) and
# ZIGMon radio 1.0.2 for the SLZB's EFR32
RIMG = []
for k_, e in enumerate(FW_JSON.get('radio_third_party') or []):
    RIMG.append({'id': 'abcdef0000%02d' % k_, 'mode': e['mode'], 'variant': e.get('variant', ''), 'variant_label': e.get('variant_label', ''),
                 'image_kind': e['kind'], 'target': e['target'], 'board': e['board'], 'product': e['product'], 'version': e['version'],
                 'name': e['file'], 'size': e['size'], 'sha256': e['sha256'], 'built_by': e.get('source', ''), 'license': e.get('license', ''),
                 'notes': '', 'uploaded_at': int(time.time()) - 3600, 'uploaded_by': 'test', 'origin': 'github', 'signed_by': 'test key',
                 'file': 'zgr-%s-%s-%s-%s.gbl' % (e['target'], e['mode'], e['version'], e['sha256'][:12])})
d.store.set_meta('esp_radio_images', json.dumps(RIMG))
R64 = next(x for x in RIMG if x['mode'] == 'zigbee_router' and x['variant'] == '64children')
RSTD = next(x for x in RIMG if x['mode'] == 'zigbee_router' and not x['variant'])
RNCP = next(x for x in RIMG if x['mode'] == 'zigbee_ncp')
RFW = {'id': 'fedcba000102', 'version': '1.0.2', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'product': 'ZIGMon radio', 'size': 84368,
       'sha256': '1' * 64, 'notes': '', 'uploaded_at': int(time.time()) - 3600, 'uploaded_by': 'test',
       'file': 'zgr-efr32mg26-1.0.2-111111111111.gbl'}
d.store.set_meta('esp_radio_firmware', json.dumps([RFW]))
# a firmware file of the repository: a cleared job removes none
(d.esp_fw_dir()).mkdir(parents=True, exist_ok=True)
(d.esp_fw_dir() / RFW['file']).write_bytes(b'\0' * 64)

IDS = {'r64': 'c0ffee568001', 'rstd': 'c0ffee568002', 'zr': 'c0ffee568003'}
NAMES = {'r64': 'ZigmonSLZB-GW', 'rstd': 'Barn router', 'zr': 'Cellar radio'}
G = {k: mockesp_efr32modes.Efr32ModesGateway(GW_PORTS[k], name=NAMES[k], gw_id=IDS[k]).start() for k in GW_PORTS}


def as_router(g, image, state='assumed', detail=''):
    """Its EFR32 runs the router; ZIGMon radio does not run: its radio firmware reading says nothing answers."""
    g.rm_mode, g.rm_state, g.rm_detail, g.rm_image = 'zigbee_router', state, detail, image
    g.rfw_version = None
    base = g.rfw_status

    def rfw_status():
        st = base()
        st['running'] = {'firmware': 'none', 'label': 'nothing answers', 'version': None}
        return st
    g.rfw_status = rfw_status


# switched from a pin not yet looked at: the record names the build, no version, no file (mod_efr32radio modeSet)
as_router(G['r64'], {'product': 'EmberZNet router', 'variant': '64children', 'variant_label': '64 children'})
# the standard router uploaded on the gateway's own page: only the file's name says what it is; its console answers
as_router(G['rstd'], {'product': 'EmberZNet router', 'file': RSTD['name'], 'variant': ''}, 'running', 'EmberZNet 8.0.3.0 GA build 413')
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


def view():
    return call('/api/esp', session=S)[1]


def gwv(k, v=None):
    return next((g for g in (v or view()).get('gateways') or [] if g['id'] == IDS[k]), None)


def radio_row(fid, v=None):
    return next((x for x in ((v or view()).get('firmware') or {}).get('radio') or [] if x['id'] == fid), None)


try:
    d.account_add('owner', 'admin', PASSWORDS[0], must_change=False, quiet=True)
    d.account_add('op', 'operator', PASSWORDS[1], must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORDS[0]})[1].get('token') or ''
    OP = call('/api/auth/login', {'name': 'op', 'password': PASSWORDS[1]})[1].get('token') or ''
    check(S and OP, 'the sign-ins')
    print('three SLZB gateways: a 64-children router (assumed, no version said), a standard router (its file), ZIGMon radio 1.0.1')
    for k in G:
        G[k].new_code()
        code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORTS[k], 'code': G[k].code[0],
                         'fingerprint': G[k].fingerprint, 'confirmed': True})
        check(code == 200, 'pairing %s: %s %r' % (k, code, out))
    check(until(lambda: all((gwv(k) or {}).get('online') is True for k in G), 10), 'not online')
    for k in G:
        esp({'action': 'detect', 'id': IDS[k]})
        code, out = esp({'action': 'module', 'id': IDS[k], 'module': 'efr32radio', 'on': True})
        check(code == 200, 'efr32radio on %s: %s %r' % (k, code, out))
    for k in G:
        esp({'action': 'detect', 'id': IDS[k]})
        esp({'action': 'radio_mode_read', 'id': IDS[k]})
        row = d.esp_row(IDS[k])
        d._esp_rfw_read(row)
    check(until(lambda: all((gwv(k) or {}).get('radio_mode') for k in G), 10), 'a gateway says no radio mode')

    # ---- 1. Running on ----
    v = view()
    r64, rstd, rncp, rfw = radio_row(R64['id'], v), radio_row(RSTD['id'], v), radio_row(RNCP['id'], v), radio_row(RFW['id'], v)
    check((r64 or {}).get('running_on') == [NAMES['r64']], 'the 64-children router\'s Running on: %r' % (r64 or {}).get('running_on'))
    check((r64 or {}).get('running_assumed') == [NAMES['r64']], 'not marked assumed: %r' % (r64 or {}).get('running_assumed'))
    check((rstd or {}).get('running_on') == [NAMES['rstd']], 'the standard router\'s Running on (by its file name): %r' % (rstd or {}).get('running_on'))
    check((rncp or {}).get('running_on') == [], 'the coordinator\'s Running on: %r' % (rncp or {}).get('running_on'))
    check((rfw or {}).get('running_on') == [], 'ZIGMon radio 1.0.2 runs nowhere: %r' % (rfw or {}).get('running_on'))
    # the matching, case by case (what a gateway may say)
    row = d.esp_row(IDS['r64'])
    st0 = d._esp_rt_of(IDS['r64'])['rmode_state']
    mt = lambda **kw: (d._esp_rimg_match(row, dict(st0, **kw)) or {}).get('id')
    check(mt() == R64['id'], 'the build without a version')
    check(mt(image=None) is None, 'no image record and two routers: a guess')
    check(mt(image=None, mode='zigbee_ncp') == RNCP['id'], 'no image record, one coordinator image: not found')
    check(mt(image={'variant': '', 'version': '8.0.3.0'}) == RSTD['id'], 'the standard build with its version')
    check(mt(image={'variant': '64children', 'version': '7.4.1.0'}) is None, 'another version taken for the repository\'s')
    check(mt(image={'variant': '', 'file': 'my_router_64children_8.0.3.0_115200.gbl'}) == R64['id'], 'the variant named in the file\'s name')
    check(mt(image={'variant': '', 'file': RSTD['name'], 'version': '7.4.4.0'}) is None, 'the file\'s name over the version it says')
    check(mt(image={'variant': '', 'sha256': R64['sha256']}) == R64['id'], 'by its SHA-256')
    check(mt(image={'variant': '64children'}, mode_state='running', detail='EmberZNet 8.0.3 GA build 413') == R64['id'], 'the version of its console (8.0.3)')
    check(mt(mode_state='needs_image') is None and mt(mode_state='no_answer') is None, 'a radio that does not run the mode\'s firmware')
    check(mt(mode='zigmon') is None, 'ZIGMon radio on a mode image')
    # what the gateway gives is kept checked
    cl = zigmon.esp_rmode_clean({'mode': 'zigbee_router', 'image': {'sha256': '<x>', 'variant': '64children'}})
    check(cl['image']['sha256'] == '', 'a bad SHA-256 kept: %r' % cl['image'])

    # ---- 2. ZIGMon radio is not running there ----
    g64, gz = gwv('r64', v), gwv('zr', v)
    rf = (g64 or {}).get('radio_fw') or {}
    check(rf.get('update') is None and rf.get('update_id') is None, 'an update of ZIGMon radio offered to the router: %r' % rf.get('update'))
    om = rf.get('other_mode') or {}
    check(om.get('words') == 'Zigbee router (EmberZNet) · 64 children' and om.get('version') == '8.0.3.0' and om.get('mode_state') == 'assumed',
          'other_mode: %r' % om)
    check(((g64 or {}).get('radio_mode') or {}).get('running', {}).get('variant') == '64children', 'radio_mode.running: %r' % ((g64 or {}).get('radio_mode') or {}).get('running'))
    check(((gz or {}).get('radio_fw') or {}).get('update') == '1.0.2' and not ((gz or {}).get('radio_fw') or {}).get('other_mode'),
          'the ZIGMon radio gateway: %r' % (gz or {}).get('radio_fw'))
    # the automatic update: only the ZIGMon radio gateway
    d.store.set_meta('esp_fw_settings', json.dumps(dict(d.esp_fw_settings(), radio_auto=True, auto=False, auto_from='00:00', auto_to='00:00')))
    started = []
    real_start = d.esp_fw_start
    d.esp_fw_start = lambda gws, fid, origin, **kw: started.append((sorted(gws), fid)) or {'ok': True}
    try:
        d._esp_fw_auto_once({}, time.localtime())
    finally:
        d.esp_fw_start = real_start
    check(started == [([IDS['zr']], RFW['id'])], 'the automatic radio update: %r' % started)

    # ---- 3. fw_dismiss ----
    now = int(time.time())
    q = d._esp_fwq()
    item = lambda k, st: {'gw': IDS[k], 'name': NAMES[k], 'state': st, 'progress': 100 if st == 'done' else 10, 'from': '1.3.0', 'to': '1.3.1',
                          'error': '', 'started': now - 300, 'ended': now - 180 if st == 'done' else None, 'sent': 0}
    DONE = {'id': 'a1b2c3d4', 'kind': 'update', 'fw': None, 'version': '1.3.1', 'chip': 'esp32s3', 'target': '', 'board': 'slzb-06mg26u',
            'origin': 'pin', 'at': now - 300, 'downgrade': False, 'items': [item('r64', 'done'), item('zr', 'done')], 'cancel': False,
            'done': True, 'ended': now - 180}
    RUN = dict(DONE, id='e5f6a7b8', kind='radio', version='1.0.2', target='efr32mg26', items=[item('zr', 'sending')], done=False, ended=None)
    q['batches'].extend([DONE, RUN])
    files0 = sorted(p.name for p in d.esp_fw_dir().iterdir())
    code, out = esp({'action': 'fw_dismiss', 'batch': DONE['id']}, OP)
    check(code == 403, 'an operator cleared a job: %s %r' % (code, out))
    code, out = esp({'action': 'fw_dismiss', 'batch': RUN['id']})
    check(code == 409 and not RUN.get('dismissed'), 'a running job cleared: %s %r' % (code, out))
    code, out = esp({'action': 'fw_dismiss', 'batch': 'ffffffff'})
    check(code == 400, 'an unknown job: %s %r' % (code, out))
    code, out = esp({'action': 'fw_dismiss'})
    check(code == 400, 'no job named: %s %r' % (code, out))
    code, out = esp({'action': 'fw_dismiss', 'batch': DONE['id']})
    check(code == 200 and out.get('ok'), 'clearing the finished job: %s %r' % (code, out))
    bv = lambda: {b['id']: b for b in (view().get('firmware') or {}).get('batches') or []}
    check(bv().get(DONE['id'], {}).get('dismissed') is True and bv().get(RUN['id'], {}).get('dismissed') is False, 'the view: %r' % bv())
    DONE.pop('dismissed', None)                             # as from the store alone (its record rebuilt)
    check(bv().get(DONE['id'], {}).get('dismissed') is True, 'not kept in the store')
    check(DONE['id'] in json.loads(d.store.get_meta('esp_fw_dismissed') or '[]'), 'the store: %r' % d.store.get_meta('esp_fw_dismissed'))
    check(sorted(p.name for p in d.esp_fw_dir().iterdir()) == files0, 'a firmware file went with the job')
    check(not any('a1b2c3d4' in x and 'error' in x for x in LOG), 'logged as an error')
    RUN['done'], RUN['ended'], RUN['items'][0]['state'] = True, now, 'done'
    # a finished job for the page to clear: the radio update just ended
    PAGE_JOB = RUN['id']

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
        try:
            until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
            print('the page: Running on, the tile, the sheet\'s Radio, the radio update dialog, Clear')
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review568_radio_other_mode.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'names': NAMES, 'ids': IDS,
                                     'r64': R64['id'], 'rstd': RSTD['id'], 'rfw': RFW['id'], 'job': PAGE_JOB})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for s_ in res.get('said') or []:
                print('  ' + s_)
            check(res.get('checked', 0) >= 20, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
            check(RUN.get('dismissed') is True, 'Clear on the page did not reach ZIGMon')
        finally:
            php.terminate()
finally:
    for g_ in G.values():
        try:
            g_.stop()
        except Exception:                                   # noqa: BLE001
            pass
    shutil.rmtree(str(W), ignore_errors=True)

print('review568 another radio mode, Running on, Clear: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
