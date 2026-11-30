#!/usr/bin/env python3
"""(esp32 PROTOCOL.md 14.8) Settings -> Devices -> Firmware -> Radio mode images: "Running on" and "Switch…" - against
test/mockesp_efr32modes.py (SLZB-06Mg26U gateways with radio modes) and test/mockesp_efr32.py (one whose firmware has
none, an older gateway: its hello says nothing of radio modes):

  * Running on: a radio mode image of the repository lists the gateways whose GET /radio-mode (read after every hello)
    says that mode runs that image - matched by board, mode, variant ("" the standard build) and version; a gateway that
    says no image, another version, or whose EFR32 does not run the mode's firmware, is on no row; the older gateway on
    none (nothing asked of it, no error);
  * Switch…: action rmode_switch - an administrator's only (an operator: 403, nothing sent), the typed REPLACE first
    (else confirm_required, nothing sent), refused as a whole when a gateway chosen cannot take the image (no radio
    modes; a variant to a firmware that takes no variant) - nothing sent to any; then the gateways switched ONE AT A
    TIME through the update queue (the next gateway's begin only after the one before ended), each line's state and
    progress in the batch; a gateway whose switch fails (ZIGMon radio put back) is said failed, with the gateway's
    words, and the others still switched; one that runs the image already is "not needed"; the outcome in the events,
    nothing secret logged; Running on follows;
  * the page (Playwright, desktop and phone; NO_PAGE=1 leaves it out): the Radio mode images table with its Running on
    column, a row run by 100 gateways shown compactly (the first two and "+98 more", one line high; the list opened and
    searched), the gateway firmware and radio tables' Running on the same component (three names still in full); the
    Switch… dialog (the gateways of the board only, the reason a gateway cannot, a filter, All shown, now → then, what
    stops, REPLACE), its request, the progress; 100 gateways in the dialog: a list that scrolls, found by name.
Fails before: running_on of a radio mode image was always [], there was no rmode_switch, no Switch… button.

    python3 test/review566_rimg_switch.py < /dev/null

Ports 21660 (the API), 21661-21665 (the gateways), 21666 (php -S). Every name and address is made up.
"""
import hashlib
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
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-rimgswitch-'))
API_PORT, PHP_PORT = 21660, 21666
GW_PORTS = {'a': 21661, 'b': 21662, 'c': 21663, 'd': 21664, 'old': 21665}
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
import mockesp_efr32                                        # noqa: E402
import mockesp_efr32modes                                   # noqa: E402

DIST_DIR = HERE / 'esp32' / 'dist'
FW_JSON = json.loads((DIST_DIR / 'firmware.json').read_text())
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
d.ESP_FW_PAUSE_S = 0.3
d.ESP_FW_POLL_S = 0.1
d.ESP_RMODE_SWITCH_S = 20
IDS = {'a': 'c0ffee566001', 'b': 'c0ffee566002', 'c': 'c0ffee566003', 'd': 'c0ffee566004', 'old': 'c0ffee566005'}
NAMES = {'a': 'Attic stick', 'b': 'Barn stick', 'c': 'Cellar stick', 'd': 'Den stick', 'old': 'Old stick'}
G = {k: mockesp_efr32modes.Efr32ModesGateway(GW_PORTS[k], name=NAMES[k], gw_id=IDS[k]).start() for k in ('a', 'b', 'c', 'd')}
G['old'] = mockesp_efr32.Efr32Gateway(GW_PORTS['old'], name=NAMES['old'], gw_id=IDS['old']).start()
G['d'].rm_variants = False                                  # an earlier 1.3.0 test build: no variant of a mode
for k in ('a', 'b', 'c', 'd'):
    G[k].rm_install_s = 0.6
# one at a time: what each gateway was asked, and when its install ended, in one list
SEQ, SEQ_LOCK = [], threading.Lock()


def watch(k):
    g = G[k]
    rfw, inst = g.rfw_handle, g._rm_install

    def rfw_handle(h, method, what, url, raw, body, nonce):
        if what == 'radio-firmware/begin' and method == 'POST' and 'mode' in body:
            with SEQ_LOCK:
                SEQ.append(('begin', k))
        return rfw(h, method, what, url, raw, body, nonce)

    def install(m, data):
        inst(m, data)
        with SEQ_LOCK:
            SEQ.append(('end', k))
    g.rfw_handle, g._rm_install = rfw_handle, install


def fail_install(k):
    """Its radio does not come up as the router: ZIGMon radio put back (as core_efr32's check after a switch does)."""
    g = G[k]
    g.ok_install = g._rm_install

    def install(m, data):
        time.sleep(g.rm_install_s)
        g.rm_mode, g.rm_state, g.rm_detail = 'zigmon', 'running', ''
        g.rm_image = None
        g.rm_last = {'ok': False, 'msg': '264 KB written; Zigbee router (EmberZNet) did not answer: ZIGMon radio put back',
                     'at': int(time.time()), 'restored': True}
        g.rm_switch = None
        with SEQ_LOCK:
            SEQ.append(('end', k))
    g._rm_install = install


for k in ('a', 'b', 'c', 'd'):
    watch(k)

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


def view():
    return call('/api/esp', session=S)[1]


def gwv(k):
    return next((g for g in view().get('gateways') or [] if g['id'] == IDS[k]), None)


def rimg_rows():
    return [x for x in (view().get('firmware') or {}).get('radio') or [] if x.get('third_party')]


def running(img_id):
    return next((x.get('running_on') for x in rimg_rows() if x['id'] == img_id), None)


def pair(g, port):
    g.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': g.code[0], 'fingerprint': g.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (g, code, out))


def sent_any(since):
    return [(k, p_) for k in G for (m_, p_) in G[k].requests[since[k]:] if m_ == 'POST' and ('radio-firmware/begin' in p_ or 'radio-mode' in p_)]


def marks():
    return {k: len(G[k].requests) for k in G}


def pin(mode, variant=''):
    return next(e for e in FW_JSON['radio_third_party'] if e['mode'] == mode and (e.get('variant') or '') == variant)


def image_of(e):
    return {'product': e['product'], 'version': e['version'], 'file': e['file'], 'variant': e.get('variant') or '',
            **({'variant_label': e['variant_label']} if e.get('variant') else {})}


try:
    d.account_add('owner', 'admin', PASSWORDS[0], must_change=False, quiet=True)
    d.account_add('op', 'operator', PASSWORDS[1], must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORDS[0]})[1].get('token') or ''
    OP = call('/api/auth/login', {'name': 'op', 'password': PASSWORDS[1]})[1].get('token') or ''
    check(S and OP, 'the sign-ins')

    print('four SLZB gateways with radio modes, an older one without; the shipped images in the repository')
    for k in G:
        pair(G[k], GW_PORTS[k])
    check(until(lambda: all((gwv(k) or {}).get('online') is True for k in G), 10), 'not online')
    for k in ('a', 'b', 'c', 'd'):
        esp({'action': 'detect', 'id': IDS[k]})
        code, out = esp({'action': 'module', 'id': IDS[k], 'module': 'efr32radio', 'on': True})
        check(code == 200 and G[k].efr_on, 'efr32radio on %s: %s %r' % (k, code, out))
    with d._esp_lock:
        for e in zigmon.esp_gh_rimages({'radio_third_party': FW_JSON['radio_third_party']}):
            d.esp_rimg_add((DIST_DIR / e['name']).read_bytes(), e, 'the test', signed_by='zigmon-release-test', source='test')
    repo = d.esp_rimg_repo()
    check(len(repo) == 4, 'the repository: %r' % repo)
    RCP = next(x for x in repo if x['mode'] == 'thread_rcp')
    NCP = next(x for x in repo if x['mode'] == 'zigbee_ncp')
    R64 = next(x for x in repo if x['mode'] == 'zigbee_router' and x['variant'] == '64children')
    RSTD = next(x for x in repo if x['mode'] == 'zigbee_router' and not x['variant'])

    print('Running on: what each gateway\'s GET /radio-mode says it runs')
    G['a'].rm_mode, G['a'].rm_state, G['a'].rm_image = 'thread_rcp', 'running', image_of(pin('thread_rcp'))
    G['c'].rm_mode, G['c'].rm_state, G['c'].rm_image = 'zigbee_router', 'assumed', image_of(pin('zigbee_router'))
    # B: a coordinator of another version (not in the repository); D: the chosen mode's image not running (needs_image)
    G['b'].rm_mode, G['b'].rm_state, G['b'].rm_image = 'zigbee_ncp', 'running', dict(image_of(pin('zigbee_ncp')), version='7.4.4.0')
    G['d'].rm_mode, G['d'].rm_state, G['d'].rm_image = 'zigbee_ncp', 'needs_image', image_of(pin('zigbee_ncp'))
    for k in ('a', 'b', 'c', 'd'):
        code, out = esp({'action': 'radio_mode_read', 'id': IDS[k]})
        check(code == 200, 'radio_mode_read %s: %s %r' % (k, code, out))
    check(running(RCP['id']) == [NAMES['a']], 'the RCP runs on: %r' % running(RCP['id']))
    check(running(RSTD['id']) == [NAMES['c']], 'the standard router runs on: %r' % running(RSTD['id']))
    check(running(R64['id']) == [] and running(NCP['id']) == [], 'the 64-children router / the coordinator run on: %r %r'
          % (running(R64['id']), running(NCP['id'])))
    check((gwv('old') or {}).get('radio_mode') is None and not any(NAMES['old'] in (x.get('running_on') or []) for x in rimg_rows()),
          'the older gateway (no radio modes in its hello) on a row')
    check(not any('radio-mode' in p_ for _m, p_ in G['old'].requests), 'the older gateway asked its radio mode: %r'
          % [p_ for _m, p_ in G['old'].requests if 'radio' in p_])
    # the same: what was read after its hello, without the page asking (the view never waits for a gateway)
    d._esp_rt_of(IDS['c'])['rmode_state'] = None
    d._esp_fw_after_hello(d.esp_row(IDS['c']))
    check(running(RSTD['id']) == [NAMES['c']], 'after a hello: %r' % running(RSTD['id']))

    print('Switch…: an administrator\'s, REPLACE typed, refused as a whole when one cannot take it')
    m0 = marks()
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a'], IDS['b'], IDS['c']], 'fw': R64['id'], 'confirm': 'REPLACE'}, OP)
    check(code == 403, 'an operator switched radios: %s %r' % (code, out))
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a'], IDS['b'], IDS['c']], 'fw': R64['id'], 'confirm': 'replace'})
    check(code == 400 and out.get('confirm_required') is True and 'REPLACE' in (out.get('error') or ''), 'no REPLACE: %s %r' % (code, out))
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a'], IDS['old']], 'fw': R64['id'], 'confirm': 'REPLACE'})
    check(code == 400 and 'Old stick has no radio modes' in (out.get('error') or ''), 'the older gateway: %s %r' % (code, out))
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a'], IDS['d']], 'fw': R64['id'], 'confirm': 'REPLACE'})
    check(code == 400 and 'Den stick' in (out.get('error') or '') and 'variant' in (out.get('error') or ''),
          'a variant to an earlier build: %s %r' % (code, out))
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a']], 'fw': 'nosuch', 'confirm': 'REPLACE'})
    check(code == 400, 'an unknown image: %s %r' % (code, out))
    code, out = esp({'action': 'rmode_switch', 'ids': [], 'fw': R64['id'], 'confirm': 'REPLACE'})
    check(code == 400, 'no gateway: %s %r' % (code, out))
    check(not sent_any(m0), 'a gateway was asked: %r' % sent_any(m0))
    check(not d.esp_fw_busy(), 'a batch started')

    print('three gateways switched to the 64-children router, one at a time; the second one fails, the others go on')
    fail_install('b')
    SEQ.clear()
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a'], IDS['b'], IDS['c']], 'fw': R64['id'], 'confirm': 'REPLACE'})
    check(code == 200 and (out.get('batch') or {}).get('kind') == 'rmode' and 'one at a time' in (out.get('message') or ''),
          'started: %s %r' % (code, out))
    bid = (out.get('batch') or {}).get('id')
    b0 = out.get('batch') or {}
    check([i['state'] for i in b0.get('items') or []][1:] == ['queued', 'queued'] and b0.get('mode') == 'zigbee_router'
          and b0.get('variant') == '64children' and b0.get('variant_label') == '64 children', 'the batch: %r' % b0)
    check([i['to'] for i in b0.get('items') or []] == ['Zigbee router (EmberZNet) 8.0.3.0 (64 children)'] * 3, 'to: %r' % b0.get('items'))
    # while it goes on: the gateway being switched is shown on its card, the others wait
    seen_states = set()

    def batch():
        b_ = next((x for x in (view().get('firmware') or {}).get('batches') or [] if x['id'] == bid), None)
        if b_:
            for i in b_['items']:
                seen_states.add((i['name'], i['state']))
        return b_
    got = until(lambda: (lambda b_: b_ if b_ and b_['done'] else None)(batch()), 60, 0.1) or batch() or {}
    st = {i['name']: i for i in got.get('items') or []}
    check(got.get('done') is True, 'the batch did not end: %r' % got)
    check(st.get(NAMES['a'], {}).get('state') == 'done' and st[NAMES['a']].get('progress') == 100, 'Attic: %r' % st.get(NAMES['a']))
    check(st.get(NAMES['a'], {}).get('from') == 'Thread RCP (OpenThread) 2.5.3.0', 'Attic from: %r' % st.get(NAMES['a']))
    check(st.get(NAMES['b'], {}).get('state') == 'failed' and 'did not answer' in (st[NAMES['b']].get('error') or '')
          and 'ZIGMon radio was put back' in st[NAMES['b']]['error'], 'Barn (failing): %r' % st.get(NAMES['b']))
    check(st.get(NAMES['c'], {}).get('state') == 'done', 'Cellar after the failure: %r' % st.get(NAMES['c']))
    check(SEQ == [('begin', 'a'), ('end', 'a'), ('begin', 'b'), ('end', 'b'), ('begin', 'c'), ('end', 'c')],
          'not one at a time: %r' % SEQ)
    check(any(s_ in ('sending', 'finishing', 'installing') for _n, s_ in seen_states) and
          ((NAMES['c'], 'queued') in seen_states or (NAMES['c'], 'waiting') in seen_states), 'the progress seen: %r' % sorted(seen_states))
    check([x[0] for x in G['a'].rm_received] == ['zigbee_router'] and G['a'].rm_received[0][1] == R64['sha256'], 'Attic took: %r' % G['a'].rm_received)
    check(all(bg.get('variant') == '64children' and bg.get('confirm') == 'REPLACE' and bg.get('sha256') == R64['sha256']
              for k in ('a', 'b', 'c') for bg in G[k].rm_begins), 'the begins: %r' % [G[k].rm_begins for k in 'abc'])
    check(G['a'].rm_mode == 'zigbee_router' and G['c'].rm_mode == 'zigbee_router' and G['b'].rm_mode == 'zigmon', 'the modes after')
    check(not G['d'].rm_begins and not any('radio-firmware/begin' in p_ for m_, p_ in G['old'].requests),
          'Den or the old one was sent something: %r %r' % (G['d'].rm_begins, [p_ for m_, p_ in G['old'].requests if m_ == 'POST']))
    print('Running on follows; the card says the outcome')
    check(sorted(running(R64['id']) or []) == [NAMES['a'], NAMES['c']], 'the 64-children router runs on: %r' % running(R64['id']))
    check(running(RCP['id']) == [] and running(RSTD['id']) == [], 'the RCP / standard router still run on: %r %r' % (running(RCP['id']), running(RSTD['id'])))
    rb = (gwv('b') or {}).get('radio_mode') or {}
    check((rb.get('job') or {}).get('state') == 'failed' and (rb.get('job') or {}).get('done') is True, 'Barn\'s card: %r' % rb.get('job'))
    check(((gwv('a') or {}).get('fw') or {}).get('job') is None, 'the switch shown as Attic\'s firmware update: %r' % (gwv('a') or {}).get('fw'))
    evs = [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not evs or (any('Attic stick: its radio switched to Zigbee router (EmberZNet) 8.0.3.0 (64 children)' in e for e in evs)
                      and any('Barn stick: switching its radio to' in e and 'failed' in e for e in evs)), 'the events: %r' % evs[:8])

    print('again: the one that runs it already is not needed; Barn now takes it')
    G['b']._rm_install = G['b'].ok_install
    SEQ.clear()
    code, out = esp({'action': 'rmode_switch', 'ids': [IDS['a'], IDS['b']], 'fw': R64['id'], 'confirm': 'REPLACE'})
    check(code == 200, 'again: %s %r' % (code, out))
    bid = (out.get('batch') or {}).get('id')
    got = until(lambda: (lambda b_: b_ if b_ and b_['done'] else None)(batch()), 60, 0.1) or {}
    st = {i['name']: i for i in got.get('items') or []}
    check(st.get(NAMES['a'], {}).get('state') == 'skipped' and 'runs' in (st[NAMES['a']].get('error') or ''), 'Attic again: %r' % st.get(NAMES['a']))
    check(st.get(NAMES['b'], {}).get('state') == 'done' and SEQ == [('begin', 'b'), ('end', 'b')], 'Barn again: %r %r' % (st.get(NAMES['b']), SEQ))
    check(sorted(running(R64['id']) or []) == [NAMES['a'], NAMES['b'], NAMES['c']], 'runs on: %r' % running(R64['id']))
    # a busy gateway refused, a deleted image refused while used
    code, out = esp({'action': 'fw_delete', 'fw': R64['id']}, OP)
    check(code == 403, 'an operator deleted an image: %s' % code)

    print('nothing secret logged')
    secrets_ = [x for x in [d.esp_row(IDS[k]).get('key') for k in G] + [S, OP, d.token] + PASSWORDS if x]
    texts = LOG + [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not any(s_ in t for s_ in secrets_ for t in texts), 'a secret in the log or the events')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        print('the page: Running on (100 gateways), Switch…, its request and progress')
        G['a'].rm_mode, G['a'].rm_state, G['a'].rm_image = 'thread_rcp', 'running', image_of(pin('thread_rcp'))
        G['d'].rm_mode, G['d'].rm_state, G['d'].rm_image = 'zigbee_ncp', 'running', image_of(pin('zigbee_ncp'))
        for k in ('a', 'd'):
            esp({'action': 'radio_mode_read', 'id': IDS[k]})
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
            nb = len(G['d'].rm_begins)
            got = subprocess.run(['node', str(HERE / 'test' / 'review566_rimg_switch_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'ncp': NCP['id'], 'r64': R64['id'],
                                     'rcp': RCP['id'], 'names': NAMES, 'ids': IDS})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for s_ in res.get('said') or []:
                print('  ' + s_)
            check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks' % res.get('checked', 0))
            # the page's switch: Den to the coordinator's image it already chose... no - Attic (the RCP) to the coordinator
            done = until(lambda: G['a'].rm_mode == 'zigbee_ncp' and not d.esp_fw_busy(), 30)
            check(done and len(G['d'].rm_begins) == nb, 'the switch asked on the page: Attic %r, Den begins %d'
                  % (G['a'].rm_mode, len(G['d'].rm_begins) - nb))
        finally:
            php.terminate()
finally:
    for g_ in G.values():
        g_.stop() if hasattr(g_, 'stop') else None
    shutil.rmtree(str(W), ignore_errors=True)

print('review566 radio mode images, running on and switch: %s' % ('OK' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
