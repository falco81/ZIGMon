#!/usr/bin/env python3
"""5.59.6: ESP32 gateways - firmware updates and remote configuration (esp32/PROTOCOL.md section 10),
ZIGMon's side, against three fake gateways (test/mockesp.py).

  * the repository: an upload checked (the app-image magic 0xE9, the one ZGWFW1 marker, a known
    chip that agrees with the image header, at most 4 MB, no second copy of a version and chip),
    kept as a .bin beside the backups with its metadata in meta; deleted only when no gateway runs it;
  * the offer: the repository's versions for its chip sent to each gateway after its hello and
    whenever the repository changes - not to a firmware without the API;
  * an update end to end: begin, the chunks signed and in order, finish (the SHA-256 checked by the
    gateway), its reboot and the signed hello with the new version; said as "firmware 1.0.4
    installed (was 1.0.3) by jana"; several gateways one after the other with a pause between them;
    a downgrade refused unless confirmed; another chip refused; cancel (the one being sent aborted,
    the queued ones not done); a failed update leaves the gateway as it was; a rollback by the
    gateway itself reported; a roll back asked from here;
  * install requests from the gateway's own page: ignored while not allowed (said so), honoured
    when allowed; the "update available" badge; the automatic updates in their window only;
  * remote configuration: GET /config drawn as sections of fields by type, a secret never with its
    value; a POST checked here and by the gateway, the errors field by field, the safe apply's
    countdown; a section to several gateways; templates without secrets or identity, exported and
    imported; reboot, the clock, the log, the web password reset (made by the gateway, shown once,
    kept nowhere), a factory reset confirmed by the gateway's name;
  * permissions: an administrator's, every one of them; and no secret anywhere - the log, the
    events, meta, the answers;
  * the page (Playwright, desktop and phone): the Firmware section, the upload preview, the Update
    dialog and its live progress, the gateway's firmware row and badge, the Configuration dialog
    drawn from GET /config with an error under its field, the actions; screenshots of each.

    python3 test/review5596_esp32_fw.py < /dev/null
    SHOTS=/some/dir python3 test/review5596_esp32_fw.py < /dev/null     # keeps the screenshots

Ports 20385 (the API), 20386-20388 (the fake gateways) and 20389 (php -S). Every name is made up.
"""
import base64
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
W = Path(tempfile.mkdtemp(prefix='zigmon-espfw-'))
API_PORT, HALL_PORT, GAR_PORT, ATT_PORT, PHP_PORT = 20385, 20386, 20387, 20388, 20389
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


for p in (API_PORT, HALL_PORT, GAR_PORT, ATT_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_FW_PAUSE_S = 1.0
d.ESP_FW_RATE_BPS = 0
d.ESP_FW_REBOOT_S = 15
d.ESP_FW_POLL_S = 0.2
HALL_ID, GAR_ID, ATT_ID = 'a1b2c3d4e5f6', 'b1b2c3d4e5f7', 'c1b2c3d4e5f8'
hall = mockesp.FakeGateway(HALL_PORT, name='Hall gateway', gw_id=HALL_ID, fw='1.0.3').start()
gar = mockesp.FakeGateway(GAR_PORT, name='Garage gateway', gw_id=GAR_ID, fw='1.0.3').start()
# an older one: a C3 whose firmware 1.0.2 has no update API (its answers are 404)
att = mockesp.FakeGateway(ATT_PORT, name='Attic gateway', gw_id=ATT_ID, fw='1.0.2', model='esp32c3').start()
GWS = {HALL_ID: hall, GAR_ID: gar, ATT_ID: att}
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
ANSWERS = []


def call(path, body=None, session=None, keep=True):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            code, out = r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        code, out = e.code, json.loads(e.read() or b'{}')
    if keep:
        ANSWERS.append(json.dumps(out))
    return code, out


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def upload(data, session=None, notes='', piece=None):
    piece = piece or len(data) or 1
    parts = max(1, (len(data) + piece - 1) // piece)
    uid = os.urandom(6).hex()
    out = (0, {})
    for i in range(parts):
        out = call('/api/esp/firmware', {'part': i + 1, 'of': parts, 'upload_id': uid, 'notes': notes,
                                         'data': base64.b64encode(data[i * piece:(i + 1) * piece]).decode()},
                   session or S)
        if out[0] != 200:
            return out
    return out


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def meta_dump():
    d.store.flush(10)
    with d.store.lock:
        return {r[0]: r[1] for r in d.store.db.execute('SELECT key, value FROM meta').fetchall()}


def view():
    return call('/api/esp', session=S, keep=False)[1]


def gwv(gwid):
    return next((g for g in view().get('gateways') or [] if g['id'] == gwid), None)


def fw_id(version, chip='esp32s3'):
    return next((f['id'] for f in d.esp_fw_repo() if f['version'] == version and f['chip'] == chip), None)


def batch_done(bid, secs=40):
    def got():
        b = next((x for x in view().get('firmware', {}).get('batches') or [] if x['id'] == bid), None)
        return b if b and b['done'] else None
    return until(got, secs, 0.2)


def had(text, since=0):
    return any(text in e for e in events()[since:])


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'admin', 'jana pass 1234', must_change=False, quiet=True)
    d.account_add('olga', 'operator', 'olga pass 1234', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SJ = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 1234'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'olga', 'password': 'olga pass 1234'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SJ and SO and SV, 'the sign-ins')

    print('pairing three gateways')
    for gwid, g, label in ((HALL_ID, hall, 'Hall'), (GAR_ID, gar, 'Garage'), (ATT_ID, att, 'Attic')):
        code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % g.port, 'code': g.new_code(),
                         'fingerprint': g.fingerprint, 'confirmed': True, 'name': label})
        check(code == 200 and out.get('id') == gwid, 'pairing %s: %s %r' % (label, code, out))
    KEYS = [(d.esp_row(x) or {}).get('key') or '' for x in GWS]
    check(all(len(k) == 64 for k in KEYS), 'the keys')
    check(until(lambda: all((gwv(x) or {}).get('online') for x in GWS), 10), 'not all online')
    check(until(lambda: (gwv(ATT_ID) or {}).get('fw', {}).get('api') is False, 8),
          'the old firmware not seen as one without the API: %r' % (gwv(ATT_ID) or {}).get('fw'))
    check(until(lambda: (gwv(HALL_ID) or {}).get('fw', {}).get('api') is True, 8), 'the API of 1.0.3 not seen')

    # ---- 1. the repository ---------------------------------------------------------------------
    print('the repository: uploads checked')
    for data, words, what in (
            (mockesp.fw_image('1.0.4', magic=0x7F), 'magic 0xE9', 'a bad magic'),
            (mockesp.fw_image('1.0.4', marker=False), 'no ZGWFW1 marker', 'no marker'),
            (mockesp.fw_image('1.0.4', chip='esp32s2'), 'names the chip', 'an unknown chip'),
            (mockesp.fw_image('1.0.4', chip='esp32s3', chip_id=0x0005), 'built for esp32c3', 'a marker that lies'),
            (b'ZGWFW1|1.0.4|esp32s3|1|1|' + b'\xe9' * 100, 'magic 0xE9', 'the marker at the start'),
            (mockesp.fw_image('1.0.4', size=6 * 1024 * 1024 + 10), 'larger than 6 MB', 'too big')):
        code, out = upload(data, piece=2 * 1024 * 1024)
        check(code == 400 and words in out.get('error', ''), '%s: %s %r' % (what, code, out))
    check(d.esp_fw_repo() == [], 'something kept from a refused upload: %r' % d.esp_fw_repo())
    two = mockesp.fw_image('1.0.4', size=30000) + mockesp.fw_image('1.0.9', size=200)[30:]
    code, out = upload(two)
    check(code == 400 and 'different ZGWFW1 markers' in out.get('error', ''), 'two markers: %s %r' % (code, out))
    for who in (SO, SV):
        code, out = upload(mockesp.fw_image('1.0.4'), session=who)
        check(code == 403, 'an upload by %s: %s' % (who[:4], code))
    IMG = {}
    for v, chip, size in (('1.0.4', 'esp32s3', 70000), ('1.0.5', 'esp32s3', 50000), ('1.0.3', 'esp32s3', 40000),
                          ('1.0.4', 'esp32c3', 30000)):
        IMG[(v, chip)] = mockesp.fw_image(v, chip=chip, size=size)
        code, out = upload(IMG[(v, chip)], notes='notes for %s' % v, piece=25000)
        check(code == 200 and out.get('firmware', {}).get('version') == v and out['firmware']['chip'] == chip
              and out['firmware']['sha256'] == mockesp.sha(IMG[(v, chip)]) and out['firmware']['size'] == size
              and out['firmware']['uploaded_by'] == 'owner', 'the upload of %s %s: %s %r' % (v, chip, code, out))
    code, out = upload(IMG[('1.0.4', 'esp32s3')])
    check(code == 409 and 'in the repository already' in out.get('error', ''), 'a duplicate: %s %r' % (code, out))
    repo = d.esp_fw_repo()
    check([(f['version'], f['chip']) for f in repo] == [('1.0.5', 'esp32s3'), ('1.0.4', 'esp32s3'), ('1.0.3', 'esp32s3'),
                                                         ('1.0.4', 'esp32c3')], 'the repository: %r' % repo)
    fdir = W / 'esp-firmware'
    files = sorted(x.name for x in fdir.iterdir())
    check(len(files) == 4 and all(x.startswith('zgw-') and x.endswith('.bin') for x in files), 'the files: %r' % files)
    one = next(f for f in repo if f['version'] == '1.0.4' and f['chip'] == 'esp32s3')
    check((fdir / one['file']).read_bytes() == IMG[('1.0.4', 'esp32s3')], 'the file is not the one uploaded')
    check(all(k in one for k in ('version', 'chip', 'build', 'size', 'sha256', 'notes', 'uploaded_at', 'uploaded_by'))
          and one['build'] == 1764400000 and one['notes'] == 'notes for 1.0.4', 'the metadata: %r' % one)
    check(had('ESP32 gateway firmware 1.0.4 for esp32s3 added to the repository by owner'), 'the upload not said')
    v = view().get('firmware') or {}
    check(len(v.get('repo') or []) == 4 and v['settings'] == {'allow_requests': False, 'auto': False,
                                                               'auto_from': '02:00', 'auto_to': '05:00',
                                                               'github_auto': False, 'radio_auto': False},   # (5.60, 5.62) off by default
          'the view and its defaults: %r' % v)
    check([r['running_on'] for r in v['repo'] if r['version'] == '1.0.3'] == [['Hall', 'Garage']],
          'who runs 1.0.3: %r' % v['repo'])

    print('the offer')
    want_s3 = ['1.0.5', '1.0.4', '1.0.3']
    for g in (hall, gar):
        check(until(lambda: g.offers and [x['version'] for x in g.offers[-1]] == want_s3, 8),
              'the offer to %s: %r' % (g.name, g.offers[-1:]))
    o = hall.offers[-1][0]
    check(set(o) == {'version', 'chip', 'build', 'notes', 'size', 'sha256'} and o['chip'] == 'esp32s3', 'an offer: %r' % o)
    check(att.offers == [] and not any(p.startswith('/zigmon/v1/firmware/offer') for _m, p in att.requests[-3:]),
          'an offer to the firmware without the API, again and again')
    n = len(hall.offers)
    check(until(lambda: len(hall.offers) > n, 6), 'no offer after the next hello')

    print('the badge')
    check(until(lambda: (gwv(HALL_ID) or {}).get('fw', {}).get('update') == '1.0.5', 6), 'the update available: %r'
          % (gwv(HALL_ID) or {}).get('fw'))
    dash = {g['id']: g for g in d.esp_dashboard()['gateways']}
    check(dash[HALL_ID].get('fw_update') == '1.0.5' and dash[ATT_ID].get('fw_update') is None,
          'the badge in the status: %r' % {k: g.get('fw_update') for k, g in dash.items()})

    # ---- 2. one update, end to end ---------------------------------------------------------------
    print('an update, end to end')
    since = len(events())
    for who in (SO, SV):
        code, _ = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.4')}, who)
        check(code == 403, 'an update by %s: %s' % (who[:4], code))
    conns0, reqs0 = hall.conns, len(hall.requests)
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.4')}, SJ)
    check(code == 200 and out.get('batch', {}).get('items', [{}])[0].get('state') == 'queued', 'started: %s %r' % (code, out))
    b = batch_done(out['batch']['id'])
    # (5.85.0) the chunks on one kept connection: every other request (hello, begin, finish, the restart's) its own
    sent = hall.requests[reqs0:]
    nchunk = len([1 for _m, p_ in sent if '/firmware/chunk' in p_])
    check(nchunk >= 3 and hall.conns - conns0 <= len(sent) - nchunk + 1,
          'the chunks not on one connection: %d chunks, %d requests, %d connections' % (nchunk, len(sent), hall.conns - conns0))
    it = (b or {}).get('items', [{}])[0]
    check(it.get('state') == 'done' and it.get('from') == '1.0.3' and it.get('to') == '1.0.4', 'the outcome: %r' % b)
    check(hall.fw == '1.0.4' and hall.reboots == 1 and hall.fw_other == {'version': '1.0.3', 'build': 1764300000, 'valid': True},
          'the gateway: %s %s %r' % (hall.fw, hall.reboots, hall.fw_other))
    size = len(IMG[('1.0.4', 'esp32s3')])
    offs = [o for o, _n in hall.chunks]
    check(offs == list(range(0, size, 16384)) and sum(n for _o, n in hall.chunks) == size, 'the chunks: %r' % hall.chunks)
    paths = [p for _m, p in hall.requests if p.startswith('/zigmon/v1/firmware/')]
    check('/zigmon/v1/firmware/begin' in paths and '/zigmon/v1/firmware/finish' in paths
          and paths.index('/zigmon/v1/firmware/begin') < paths.index('/zigmon/v1/firmware/chunk?offset=0')
          < paths.index('/zigmon/v1/firmware/finish'), 'the order: %r' % paths)
    check(had('ESP32 gateway Hall: firmware 1.0.4 installed (was 1.0.3) by jana', since), 'the event: %r' % events()[since:])
    check(not had('Hall is offline', since) and not had('Hall restarted', since), 'its reboot said as offline: %r'
          % events()[since:])
    check(until(lambda: (gwv(HALL_ID) or {}).get('fw', {}).get('version') == '1.0.4', 6), 'the view after: %r'
          % (gwv(HALL_ID) or {}).get('fw'))
    check(until(lambda: hall.offers and [x['version'] for x in hall.offers[-1]] == want_s3, 6), 'no offer after its reboot')
    g = gwv(HALL_ID)
    check(g['fw'].get('last', {}).get('state') == 'done' and g['fw'].get('other', {}).get('version') == '1.0.3',
          'its last update and the other partition: %r' % g['fw'])

    print('(5.82.0) a dropped connection: the same piece again, not a failed update')
    d.ESP_FW_NET_RETRIES, d.ESP_FW_NET_PAUSE_S = 3, 0.2
    hall.chunks = []
    hall.fw_drop = {16384: 'before', 49152: 'after'}
    hall.begins = []
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.5'), 'gentle': True}, SJ)
    check(out.get('batch', {}).get('gentle') is True, '(5.95.1) the batch keeps Gentle start: %r' % out.get('batch', {}).get('gentle'))
    b = batch_done(out['batch']['id'])
    it = (b or {}).get('items', [{}])[0]
    size5 = len(IMG[('1.0.5', 'esp32s3')])
    check(it.get('state') == 'done' and it.get('to') == '1.0.5', 'two dropped connections, still done: %r' % it)
    check(hall.begins and all(x.get('gentle') is True for x in hall.begins), '(5.95.1) begin asked a gentle start: %r'
          % [x.get('gentle') for x in hall.begins])
    hall.begins = []
    check([o for o, _n in hall.chunks] == list(range(0, size5, 16384)) and len(hall.fw_drop) == 0,
          'each piece written once, in order: %r' % hall.chunks)
    # (5.85.0) a drop on the kept connection is sent again at once on a new one, so single drops no longer fail an
    # update: a piece that keeps being dropped does, after the retries, the old firmware kept
    hall.fw_drop = {16384: ('before', 12)}
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.4'), 'downgrade': True}, SJ)
    b = batch_done(out['batch']['id'])
    it = (b or {}).get('items', [{}])[0]
    check(not any('gentle' in x for x in hall.begins), '(5.95.1) gentle sent without being asked: %r' % hall.begins)
    check(it.get('state') == 'failed' and 'was refused' in (it.get('error') or '') and hall.fw == '1.0.5',
          'more drops than retries: failed, the old firmware kept: %r' % it)
    hall.fw_drop = {}
    d.ESP_FW_NET_RETRIES = 6
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.4'), 'downgrade': True}, SJ)
    b = batch_done(out['batch']['id'])
    check(((b or {}).get('items', [{}])[0]).get('state') == 'done' and hall.fw == '1.0.4', 'back on 1.0.4 for the rest: %r' % b)

    print('a downgrade, another chip')
    n = len(hall.requests)
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.3')})
    check(code == 409 and out.get('downgrade') == ['Hall (1.0.4)'] and 'confirm' in out.get('error', ''),
          'a downgrade not confirmed: %s %r' % (code, out))
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID, ATT_ID], 'fw': fw_id('1.0.5')})
    check(code == 400 and 'Attic is an esp32c3' in out.get('error', ''), 'another chip: %s %r' % (code, out))
    time.sleep(0.3)
    check(not any('/firmware/begin' in p for _m, p in hall.requests[n:]), 'something sent on a refusal')

    print('several, one after the other')
    since = len(events())
    hall.chunks, gar.chunks = [], []
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID, GAR_ID], 'fw': fw_id('1.0.5')})
    check(code == 200 and [i['name'] for i in out['batch']['items']] == ['Hall', 'Garage'], 'bulk: %s %r' % (code, out))
    seen_wait = until(lambda: any(i.get('state') == 'waiting' for b in view()['firmware']['batches'] for i in b['items']), 20, 0.1)
    check(seen_wait, 'the pause between the two not seen')
    b = batch_done(out['batch']['id'])
    items = (b or {}).get('items') or [{}, {}]
    check([i.get('state') for i in items] == ['done', 'done'] and hall.fw == '1.0.5' and gar.fw == '1.0.5',
          'bulk outcome: %r' % b)
    check(items[1].get('started', 0) >= items[0].get('ended', 1e12), 'not one after the other: %r' % items)
    check(had('ESP32 gateway Hall: firmware 1.0.5 installed (was 1.0.4) by owner', since)
          and had('ESP32 gateway Garage: firmware 1.0.5 installed (was 1.0.3) by owner', since), 'bulk events')

    print('a failed update, a rollback')
    since = len(events())
    gar.fw_fail = 'finish'
    code, out = esp({'action': 'fw_update', 'ids': [GAR_ID], 'fw': fw_id('1.0.4'), 'downgrade': True})
    check(code == 200 and out['batch']['downgrade'] is True, 'a confirmed downgrade: %s %r' % (code, out))
    b = batch_done(out['batch']['id'])
    it = (b or {}).get('items', [{}])[0]
    check(it.get('state') == 'failed' and 'SHA-256' in it.get('error', ''), 'failed: %r' % it)
    check(gar.fw == '1.0.5' and gar.fw_state == 'idle' and gar.fw_job is None, 'the gateway not as it was: %s %s'
          % (gar.fw, gar.fw_state))
    check(had('ESP32 gateway Garage: firmware 1.0.4 failed: it did not take the image: the SHA-256 does not match', since),
          'the failure said: %r' % events()[since:])
    gar.fw_fail = None
    gar.fw_rollback = True
    code, out = esp({'action': 'fw_update', 'ids': [GAR_ID], 'fw': fw_id('1.0.4'), 'downgrade': True})
    b = batch_done(out['batch']['id'])
    it = (b or {}).get('items', [{}])[0]
    check(it.get('state') == 'rolled_back' and gar.fw == '1.0.5', 'a rollback: %r %s' % (it, gar.fw))
    check(had('ESP32 gateway Garage: firmware 1.0.4 rolled back to 1.0.5', since), 'the rollback said: %r' % events()[since:])
    gar.fw_rollback = False
    print('a roll back from here')
    check(until(lambda: ((gwv(HALL_ID) or {}).get('fw', {}).get('other') or {}).get('version') == '1.0.4', 6),
          'the other partition: %r' % (gwv(HALL_ID) or {}).get('fw'))
    code, out = esp({'action': 'fw_rollback', 'id': HALL_ID})
    check(code == 200 and out['batch']['kind'] == 'rollback', 'roll back: %s %r' % (code, out))
    b = batch_done(out['batch']['id'])
    check(((b or {}).get('items') or [{}])[0].get('state') == 'done' and hall.fw == '1.0.4', 'rolled back: %r' % b)
    check(had('ESP32 gateway Hall: firmware rolled back to 1.0.4 (was 1.0.5) by owner', since), 'said: %r' % events()[since:])

    print('cancel')
    d.ESP_FW_RATE_BPS = 40000
    big = mockesp.fw_image('1.0.6', size=320000)
    code, out = upload(big, piece=200000)
    check(code == 200, 'the big one: %s %r' % (code, out))
    since = len(events())
    code, out = esp({'action': 'fw_update', 'ids': [HALL_ID], 'fw': fw_id('1.0.6')})
    check(until(lambda: hall.fw_job is not None and len(hall.fw_job['buf']) > 30000, 10), 'not sending')
    g = gwv(HALL_ID)
    check(g['fw']['job']['state'] == 'sending' and 0 < g['fw']['job']['progress'] < 100, 'the live progress: %r' % g['fw']['job'])
    code, c = esp({'action': 'fw_cancel', 'batch': out['batch']['id']})
    check(code == 200 and 'Hall' in c.get('message', ''), 'cancel: %s %r' % (code, c))
    b = batch_done(out['batch']['id'])
    check(((b or {}).get('items') or [{}])[0].get('state') == 'cancelled' and hall.fw == '1.0.4' and hall.fw_job is None,
          'cancelled: %r %s %r' % (b, hall.fw, hall.fw_job and len(hall.fw_job['buf'])))
    check(had('ESP32 gateway Hall: firmware 1.0.6 cancelled by owner - it runs 1.0.4 as before', since), 'said: %r'
          % events()[since:])
    nh = len(hall.requests)
    code, out = esp({'action': 'fw_update', 'ids': [GAR_ID, HALL_ID], 'fw': fw_id('1.0.6')})
    check(until(lambda: gar.fw_job is not None and len(gar.fw_job['buf']) > 20000, 10), 'not sending to the garage')
    esp({'action': 'fw_cancel', 'batch': out['batch']['id']})
    b = batch_done(out['batch']['id'])
    check([i['state'] for i in (b or {}).get('items') or []] == ['cancelled', 'cancelled'] and gar.fw == '1.0.5'
          and not any('/firmware/begin' in p for _m, p in hall.requests[nh:]), 'the bulk cancelled: %r' % b)
    d.ESP_FW_RATE_BPS = 0

    # (5.86) Update all: each gateway the newest firmware for its own hardware - the plan, an administrator's only
    print('update all: each its own newest')
    for who in (SO, SV):
        code, _ = esp({'action': 'fw_update_all_plan'}, who)
        check(code == 403, 'the plan by %s: %s' % (who[:4], code))
    code, plan = esp({'action': 'fw_update_all_plan'})
    rows = {g['id']: g for g in (plan or {}).get('plan') or []}
    check(code == 200 and rows.get(HALL_ID, {}).get('to') == '1.0.6' and rows[HALL_ID].get('from') == '1.0.4'
          and rows.get(GAR_ID, {}).get('to') == '1.0.6' and rows[GAR_ID].get('from') == '1.0.5'
          and not rows.get(ATT_ID, {}).get('fw') and 'remotely' in rows.get(ATT_ID, {}).get('why', '')
          and plan.get('count') == 2, 'the plan: %s %r' % (code, plan))
    check(not d.esp_fw_busy(), 'the plan started something')
    code, plan = esp({'action': 'fw_update_all_plan', 'radio': True})
    check(code == 200 and plan.get('count') == 0, 'no radio to update: %s %r' % (code, plan))
    code, out = esp({'action': 'fw_update_all', 'radio': True})
    check(code == 409 and 'nothing to update' in json.dumps(out), 'update all with nothing to do: %s %r' % (code, out))

    # (5.86.1) Update all, all at once: every gateway of the batches asked so at the same time, the batches ended together
    print('update all: all at once')
    real_one = d._esp_fw_one
    spans = {}

    def slow_one(b, it):
        spans[it['gw']] = [time.time()]
        time.sleep(0.6)
        spans[it['gw']].append(time.time())
        it['state'] = 'done'
    d._esp_fw_one = slow_one
    try:
        q = d._esp_fwq()
        mk = lambda gw: {'gw': gw, 'name': gw, 'state': 'queued', 'progress': 0, 'from': '', 'to': '', 'error': ''}
        bs = [{'id': 'p1', 'kind': 'update', 'items': [mk('g1'), mk('g2')], 'cancel': False, 'done': False, 'parallel': True,
               'origin': 'test', 'version': ''},
              {'id': 'p2', 'kind': 'update', 'items': [mk('g3')], 'cancel': False, 'done': False, 'parallel': True,
               'origin': 'test', 'version': ''}]
        q['batches'].extend(bs)
        d._esp_fw_parallel()
        starts = [v[0] for v in spans.values()]
        ends = [v[1] for v in spans.values()]
        check(len(spans) == 3 and max(starts) < min(ends), 'all three at the same time: %r' % spans)
        check(all(b['done'] for b in bs) and all(it['state'] == 'done' for b in bs for it in b['items']), 'the batches ended')
        for b in bs:
            q['batches'].remove(b)
    finally:
        d._esp_fw_one = real_one
    src = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
    check("parallel: together" in src and "parallel=body.get('parallel') is True" in (HERE / 'zigmon.py').read_text(encoding='utf-8'),
          'the switch reaches the daemon')
    check("var ESP_GWT_ROWS" not in src and 'grid-auto-rows:1fr' not in src.split('.esp-gwgrid.tiles{', 1)[1].split('}', 1)[0] and "' more'" not in src[src.index('function espGwTile('):src.index('function espGwRow(')],
          'a tile shows every line whole, as tall as they need (its row as its tallest), never how many more')

    print('install requests from the gateway')
    since = len(events())
    hall.fw_request_install('1.0.5')
    check(until(lambda: had('ESP32 gateway Hall asked to install firmware 1.0.5 from its own page - ignored', since), 8),
          'an ignored request not said: %r' % events()[since:])
    time.sleep(1.5)
    check(hall.fw == '1.0.4' and not d.esp_fw_busy(), 'a request honoured while not allowed')
    for who in (SO, SV):
        code, _ = esp({'action': 'fw_settings', 'allow_requests': True}, who)
        check(code == 403, 'the settings by %s: %s' % (who[:4], code))
    code, out = esp({'action': 'fw_settings', 'allow_requests': True})
    check(code == 200 and out['settings']['allow_requests'] is True, 'allowed: %s %r' % (code, out))
    time.sleep(1.1)
    hall.fw_request_install('1.0.5')
    check(until(lambda: hall.fw == '1.0.5' and not d.esp_fw_busy(), 25), 'the request not honoured: %s' % hall.fw)
    check(had('ESP32 gateway Hall asked to install firmware 1.0.5 from its own page - started', since)
          and had('ESP32 gateway Hall: firmware 1.0.5 installed (was 1.0.4) from the gateway Hall itself', since),
          'the honoured request said: %r' % events()[since:])

    print('delete')
    code, out = esp({'action': 'fw_delete', 'fw': fw_id('1.0.5')})
    check(code == 409 and 'Hall, Garage run firmware 1.0.5' in out.get('error', ''), 'a running one deleted: %s %r'
          % (code, out))
    f6 = next(f for f in d.esp_fw_repo() if f['version'] == '1.0.6')
    code, out = esp({'action': 'fw_delete', 'fw': f6['id']})
    check(code == 200 and not (fdir / f6['file']).exists() and fw_id('1.0.6') is None, 'deleted: %s %r' % (code, out))
    check(until(lambda: [x['version'] for x in hall.offers[-1]] == want_s3, 6), 'the offer after a delete: %r' % hall.offers[-1:])

    print('the automatic updates')
    code, out = upload(mockesp.fw_image('1.0.7', size=20000))
    check(code == 200, 'upload 1.0.7')
    check(d._esp_fw_auto_once({}) is None, 'automatic while off')
    now = time.localtime()
    hm = lambda m: '%02d:%02d' % (((now.tm_hour * 60 + now.tm_min + m) // 60) % 24, (now.tm_min + m) % 60)
    code, out = esp({'action': 'fw_settings', 'auto': True, 'auto_from': hm(60), 'auto_to': hm(120)})
    check(code == 200 and d._esp_fw_auto_once({}) is None, 'automatic out of its window')
    code, out = esp({'action': 'fw_settings', 'auto': True, 'auto_from': hm(-30), 'auto_to': hm(30)})
    since = len(events())
    got = d._esp_fw_auto_once({})
    check(got and len(got) == 1 and [i['name'] for i in got[0]['batch']['items']] == ['Hall', 'Garage'],
          'the automatic update: %r' % got)
    b = batch_done(got[0]['batch']['id'])
    check(hall.fw == '1.0.7' and gar.fw == '1.0.7' and att.fw == '1.0.2', 'after the automatic update: %s %s %s'
          % (hall.fw, gar.fw, att.fw))
    check(had('ESP32 gateway Hall: firmware 1.0.7 installed (was 1.0.5) from the automatic update', since),
          'the automatic one said: %r' % events()[since:])
    esp({'action': 'fw_settings', 'auto': False, 'allow_requests': False})

    # ---- 3. remote configuration -----------------------------------------------------------------
    print('remote configuration')
    for who in (SO, SV):
        for body in ({'action': 'config_get', 'id': HALL_ID}, {'action': 'config_set', 'id': HALL_ID, 'section': 'time',
                                                                'values': {'interval_h': 3}},
                     {'action': 'password', 'id': HALL_ID, 'generate': True}, {'action': 'log', 'id': HALL_ID},
                     {'action': 'reboot', 'id': HALL_ID}, {'action': 'factory_reset', 'id': GAR_ID, 'confirm_name': 'Garage'},
                     {'action': 'template_save', 'id': HALL_ID, 'name': 'x'}):
            code, _ = esp(body, who)
            check(code == 403, '%s by %s: %s' % (body['action'], who[:4], code))
    check(not gar.factory_reset_done and hall.web_password is None, 'something done for a refused caller')
    code, out = esp({'action': 'config_get', 'id': HALL_ID})
    secs = {s['id']: s for s in out.get('sections') or []}
    check(code == 200 and list(secs) == ['net', 'time', 'led', 'yeelock', 'system'], 'config_get: %s %r' % (code, list(secs)))
    fields = {f['key']: f for f in secs['net']['fields']}
    pw = fields.get('wifi_password') or {}
    check(pw.get('type') == 'secret' and 'value' not in pw and pw.get('secret_set') is True and pw.get('secret_hint') == 'ab',
          'the secret: %r' % pw)
    check(fields['tx_power']['type'] == 'number' and fields['tx_power']['max'] == 19.5 and fields['dhcp']['value'] is True
          and fields['dns1']['type'] == 'ip', 'the fields: %r' % fields)
    tf = {f['key']: f for f in secs['time']['fields']}
    check(tf['ntp']['type'] == 'list' and tf['ntp']['value'] == ['pool.ntp.org'] and tf['clock']['type'] == 'select'
          and [o['value'] for o in tf['clock']['options']] == ['24h', '12h'], 'the time fields: %r' % tf)
    check([o['label'] for o in {f['key']: f for f in secs['led']['fields']}['mode']['options']] == ['Off', 'Status', 'Manual'],
          'options with labels')
    # checked here first, field by field
    n = len(hall.config_posts)
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'net', 'values': {'dns1': 'nope', 'tx_power': 50,
                                                                                          'bogus': 1}})
    check(code == 400 and set(out.get('errors') or {}) == {'dns1', 'tx_power', 'bogus'} and 'at most 19.5' in out['errors']['tx_power'],
          'errors here: %s %r' % (code, out))
    check(len(hall.config_posts) == n, 'sent although wrong')
    # then by the gateway's own validators
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'system', 'values': {'hostname': 'bad host!'}})
    check(code == 400 and 'letters, digits' in (out.get('errors') or {}).get('hostname', ''), 'the gateway\'s errors: %s %r'
          % (code, out))
    since = len(events())
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'net',
                     'values': {'dns1': '1.1.1.1', 'power_save': True, 'wifi_password': 'n3w-s3cret-pw', 'ssid': 'HomeNet'}})
    check(code == 200 and out.get('pending') == {'revert_in': 60}, 'the network saved: %s %r' % (code, out))
    check(hall.config['net']['dns1'] == '1.1.1.1' and hall.config['net']['wifi_password'] == 'n3w-s3cret-pw'
          and hall.config_posts[-1][2] is True, 'on the gateway: %r' % hall.config_posts[-1:])
    ev = [e for e in events()[since:] if 'settings Network' in e]
    check(ev and 'DNS 1' in ev[0] and 'a secret (Wi-Fi password)' in ev[0] and 'by owner' in ev[0] and '60 s' in ev[0]
          and '1.1.1.1' not in ev[0], 'the event: %r' % ev)
    # an empty secret leaves it as it is
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'net', 'values': {'wifi_password': '', 'dns2': '9.9.9.9'}})
    check(code == 200 and 'wifi_password' not in hall.config_posts[-1][1], 'an empty secret sent: %r' % hall.config_posts[-1:])
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'time', 'values': {'ntp': 'a.ntp, b.ntp', 'clock': '12h'}})
    check(code == 200 and hall.config['time']['ntp'] == ['a.ntp', 'b.ntp'] and out.get('pending') is None,
          'a list and a select: %s %r %r' % (code, out, hall.config['time']))

    print('a section to several gateways')
    code, out = esp({'action': 'config_bulk', 'ids': [HALL_ID, GAR_ID, ATT_ID], 'section': 'time',
                     'values': {'interval_h': 12, 'tz': 'UTC0'}})
    res = {r['id']: r for r in out.get('results') or []}
    check(code == 200 and res[HALL_ID]['ok'] and res[GAR_ID]['ok'] and not res[ATT_ID]['ok']
          and hall.config['time']['interval_h'] == 12 and gar.config['time']['interval_h'] == 12
          and gar.config['time']['tz'] == 'UTC0', 'bulk: %s %r' % (code, out))
    code, out = esp({'action': 'config_bulk', 'ids': [HALL_ID, GAR_ID], 'section': 'time', 'values': {'interval_h': 99}})
    check(code == 200 and all(not r['ok'] and r['errors'].get('interval_h') for r in out['results']), 'bulk errors: %r' % out)

    print('templates')
    code, out = esp({'action': 'template_save', 'id': HALL_ID, 'name': 'Standard'})
    t = out.get('template') or {}
    check(code == 200 and t.get('name') == 'Standard' and t['sections'].get('time', {}).get('interval_h') == 12,
          'saved: %s %r' % (code, out))
    flat = json.dumps(t)
    check('wifi_password' not in flat and 'n3w-s3cret-pw' not in flat and 'hostname' not in flat
          and '"name"' not in json.dumps(t['sections']), 'a secret or the identity in a template: %s' % flat)
    code, ex = esp({'action': 'template_export', 'template': t['id']})
    file = ex.get('file') or {}
    check(code == 200 and file.get('zigmon_esp_template') == 1 and file['sections'] == t['sections'], 'export: %r' % ex)
    file = json.loads(json.dumps(file))
    file['name'] = 'Imported one'
    file['sections']['net']['wifi_password'] = 'leak-me-123'
    file['sections']['net']['api_key'] = 'leak-me-456'
    file['sections']['system'] = {'hostname': 'same-for-all', 'log_level': 'debug'}
    code, out = esp({'action': 'template_import', 'file': file})
    it = out.get('template') or {}
    check(code == 200 and 'leak-me' not in json.dumps(it) and 'hostname' not in json.dumps(it)
          and it['sections']['system'] == {'log_level': 'debug'}, 'import: %s %r' % (code, out))
    code, out = esp({'action': 'template_import', 'file': {'sections': {}}})
    check(code == 400, 'not a template taken: %s' % code)
    n = len(gar.config_posts)
    code, out = esp({'action': 'template_apply', 'template': it['id'], 'ids': [GAR_ID]})
    posted = {s: v for s, v, _safe in gar.config_posts[n:]}
    check(code == 200 and out['results'][0]['ok'] and posted.get('system') == {'log_level': 'debug'}
          and gar.config['system']['log_level'] == 'debug' and gar.config['time']['tz'] == 'UTC0'
          and not any('wifi_password' in v or 'api_key' in v for v in posted.values()), 'apply: %s %r %r' % (code, out, posted))
    check(had('settings template Imported one applied by owner'), 'apply not said')
    check(len(view().get('templates') or []) == 2, 'the templates in the view')
    code, out = esp({'action': 'template_delete', 'template': t['id']})
    check(code == 200 and len(d.esp_templates()) == 1, 'delete a template: %s %r' % (code, out))

    print('the web password, the system')
    since = len(events())
    code, out = esp({'action': 'password', 'id': HALL_ID, 'generate': True})
    GEN = out.get('password') or ''
    check(code == 200 and len(GEN) >= 8 and GEN == hall.web_password, 'generated: %s %r' % (code, out))
    check(had('ESP32 gateway Hall: its web password was reset by owner (a new one made by the gateway, shown once)', since),
          'said: %r' % events()[since:])
    code, out = esp({'action': 'password', 'id': HALL_ID, 'password': 'short'})
    check(code == 400 and hall.web_password == GEN, 'a short one: %s %r' % (code, out))
    TYPED = 'Typed-Pass-4242'
    code, out = esp({'action': 'password', 'id': HALL_ID, 'password': TYPED})
    check(code == 200 and hall.web_password == TYPED and 'password' not in out, 'typed: %s %r' % (code, out))
    code, out = esp({'action': 'ntp_sync', 'id': HALL_ID})
    check(code == 200 and had('ESP32 gateway Hall asked to set its clock from NTP by owner', since), 'ntp: %s %r' % (code, out))
    code, out = esp({'action': 'log', 'id': HALL_ID, 'lines': 50})
    check(code == 200 and any('ntp: sync asked by ZIGMon' in x for x in out.get('lines') or []), 'the log: %r' % out)
    r0 = hall.reboots
    code, out = esp({'action': 'reboot', 'id': HALL_ID})
    check(code == 200 and until(lambda: hall.reboots == r0 + 1, 6), 'reboot: %s %r' % (code, out))
    check(until(lambda: (gwv(HALL_ID) or {}).get('online') is True and hall.server is not None, 10), 'back after the reboot')
    time.sleep(1.5)
    check(had('ESP32 gateway Hall restarted by owner', since) and not had('Hall is offline', since), 'the reboot said: %r'
          % events()[since:])

    print('a factory reset')
    code, out = esp({'action': 'factory_reset', 'id': GAR_ID, 'confirm_name': 'Hall'})
    check(code == 400 and out.get('confirm') is True and not gar.factory_reset_done, 'the wrong name: %s %r' % (code, out))
    code, out = esp({'action': 'factory_reset', 'id': GAR_ID})
    check(code == 400 and not gar.factory_reset_done, 'no name: %s' % code)
    code, out = esp({'action': 'factory_reset', 'id': GAR_ID, 'confirm_name': 'garage'})
    check(code == 200 and gar.factory_reset_done and d.esp_row(GAR_ID) is None, 'the reset: %s %r' % (code, out))
    check(had('ESP32 gateway Garage: factory reset by owner'), 'said')

    # ---- 4. the page ---------------------------------------------------------------------------
    print('the page')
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
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    # a new version for the page to offer, a gateway to show the badge on
    upload(mockesp.fw_image('1.0.8', size=60000), notes='Faster BLE reconnects; the LED keeps its colour across a reboot')
    (W / 'fw.bin').write_bytes(mockesp.fw_image('1.0.9', size=45000))
    (W / 'bad.bin').write_bytes(b'not a firmware at all' * 20)
    d.ESP_FW_RATE_BPS = 15000
    if os.environ.get('NO_PAGE'):
        print('  (the page left out: NO_PAGE)')
    elif not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 'page.js').write_text((HERE / 'test' / 'review5596_esp32_fw_ui.js').read_text())
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'hall': HALL_ID, 'att': ATT_ID, 'shots': shots,
               'bin': str(W / 'fw.bin'), 'bad': str(W / 'bad.bin'), 'keys': KEYS}
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=900, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) > 20, 'the page checked too little: %r' % res.get('checked'))
        check(fw_id('1.0.9') is not None, 'the upload from the page not kept')
    d.ESP_FW_RATE_BPS = 0
    until(lambda: not d.esp_fw_busy(), 60)

    # ---- 5. nothing secret anywhere --------------------------------------------------------------
    print('no secret anywhere')
    m = meta_dump()
    kept = {k: v for k, v in m.items() if k != 'esp_gateways'}        # the device keys live there, as before
    texts = {'the log': '\n'.join(LOG), 'the events': '\n'.join(events()), 'meta': json.dumps(kept),
             'the answers': '\n'.join(a for a in ANSWERS if '"password": "%s"' % GEN not in a),
             'the view': json.dumps(view()), 'the status': json.dumps(d.status()),
             'the export': json.dumps(call('/api/export', session=S, keep=False)[1])}
    for name, text in texts.items():
        for secret in KEYS + ['hunter22ab', 'n3w-s3cret-pw', 'leak-me-123', 'leak-me-456', GEN, TYPED]:
            check(secret and secret not in text, 'a secret (%s…) in %s' % (secret[:4], name))
    check(sum(1 for a in ANSWERS if GEN in a) == 1, 'the generated password answered more than once')
    for k in ('esp_firmware', 'esp_fw_settings', 'esp_templates'):
        check(k in m, 'meta %s missing' % k)
finally:
    for g in GWS.values():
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

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
