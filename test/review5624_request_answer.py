#!/usr/bin/env python3
"""ZIGMon 5.63 (gateway 1.3.3): an install request asked on a gateway's own page is answered to the gateway, and one that is
not allowed waits for an administrator (esp32/PROTOCOL.md 10.2 / 14.7 / 14.8 "request_answer").

The report: on the EFR32 page of a gateway (firmware 1.3.2, ZIGMon 5.62.2) Switch… on "EmberZNet router 8.0.3.0 (64 children)"
under Images from ZIGMon showed "asked · waiting for ZIGMon to send it" forever: "Allow install requests from gateways" was off,
ZIGMon only wrote an event, the gateway never learnt it. Checked here against the daemon with a recording gateway (its
signed calls replaced: every offer it is pushed kept, the image switch / firmware update recorded, nothing sent anywhere):

  * not allowed: never run; the gateway answered in its offer (mode_request_answer / request_answer: refused, not_allowed,
    pending) - for a radio mode's image, a radio firmware and the gateway's own firmware; the event says "ignored" as before;
    the request kept as pending (the gateway's card, the Firmware section's list, Needs attention), the latest per gateway;
  * allowed: run as before, answered "sending" (or "queued" behind another update); not in the repository, another image
    (another SHA-256) now, the gateway busy, an error - each refused / failed with its code and reason, nothing run;
  * Send now (an administrator's, over /api/esp: an operator refused, nothing run) runs exactly what an allowed request runs
    (the same image, the SHA-256 checked: another image now is refused); Ignore lets it go and tells the gateway (ignored);
  * pending expires after 24 hours (not shown, Send now refused) and goes when the gateway no longer asks (cancelled there);
  * an older gateway (no request_answers in its hello) gets no extra offer; a failure after ZIGMon accepted is told (failed).

Fails on 5.62.2 (no answer, nothing kept, no req_send / req_ignore).

    python3 test/review5624_request_answer.py < /dev/null

The page (Playwright, test/review5624_request_answer_ui.js; NO_PAGE=1 leaves it out): the notice on Settings → Devices, the
tile's badge in Needs attention, the sheet; Send now in one click - screenshots into $SHOTS.

Ports 22480 (the API), 22481 (php -S). Every name and address is made up.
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
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
SRC = Path(os.environ.get('ZIGMON_SRC') or HERE)          # (fail-on-old) another zigmon.py to check
W = Path(tempfile.mkdtemp(prefix='zigmon-reqans-'))
API_PORT, PHP_PORT = 22480, 22481
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


for _ in range(60):                                         # the port free (a run before may still hold it)
    s_ = socket.socket()
    try:
        s_.bind(('127.0.0.1', API_PORT))
        s_.close()
        break
    except OSError:
        s_.close()
        time.sleep(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(SRC))
import zigmon                                               # noqa: E402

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

GW, OLD, GEN = 'c0ffee562401', 'c0ffee562402', 'c0ffee562403'
HELLO = {'fw': '1.3.3', 'model': 'esp32s3', 'board': 'slzb-06mg26u', 'radio_fw': True, 'radio_target': 'efr32mg26', 'radio_modes': True,
         'radio_mode_images': True, 'radio_mode_variants': True, 'request_answers': True}
SHA64 = 'ea' * 32
IMGS = [{'id': 'rimg-r64', 'kind': 'zigbee_router', 'mode': 'zigbee_router', 'variant': '64children', 'variant_label': '64 children',
         'product': 'EmberZNet router', 'version': '8.0.3.0', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 311692,
         'sha256': SHA64},
        {'id': 'rimg-r', 'kind': 'zigbee_router', 'mode': 'zigbee_router', 'variant': '', 'variant_label': '', 'product': 'EmberZNet router',
         'version': '8.0.3.0', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 311296, 'sha256': 'ef' * 32}]
FWS = [{'id': 'fw-133', 'version': '1.3.3', 'chip': 'esp32s3', 'board': 'slzb-06mg26u', 'build': 1795959098, 'notes': '', 'size': 46000,
        'sha256': 'aa' * 32}]
RFWS = [{'id': 'rfw-102', 'version': '1.0.2', 'target': 'efr32mg26', 'board': 'slzb-06mg26u', 'size': 84400, 'sha256': 'ab' * 32, 'notes': ''}]
d.esp_rimg_repo = lambda: [dict(x) for x in IMGS]
d.esp_fw_repo = lambda: [dict(x) for x in FWS]
d.esp_rfw_repo = lambda: [dict(x) for x in RFWS]
CALLS, RUNS = [], []


def fake_call(row, method, path, body=None, **kw):
    CALLS.append((row['id'], method, path, json.loads(json.dumps(body)) if body is not None else None))
    return 200, {'ok': True}


d._esp_call = fake_call
BUSY = {'on': False, 'fail': None}


def fake_rmode(gwid, mode, source, confirm, by='', variant=''):
    if BUSY['on']:
        raise zigmon.EspRefusal('Stick is switching its radio already', 409)
    if BUSY['fail']:
        raise ValueError(BUSY['fail'])
    RUNS.append(('rmode', gwid, mode, source, confirm, variant, by))
    return {'ok': True, 'message': 'sent'}


def fake_start(gwids, fid, origin, downgrade=False, kind='update'):
    if kind == 'rmode':
        # (5.67) a radio mode asked on the gateway's page goes through the update queue, as the dashboard's switch
        if BUSY['on']:
            raise zigmon.EspRefusal('Stick is switching its radio already', 409)
        if BUSY['fail']:
            raise ValueError(BUSY['fail'])
        RUNS.append(('rmode', tuple(gwids), fid, origin))
        return {'ok': True, 'batch': {'id': 'b%d' % len(RUNS)}, 'message': 'started'}
    if BUSY['on']:
        raise zigmon.EspRefusal('Stick is being updated already', 409)
    RUNS.append(('fw', tuple(gwids), fid, origin, downgrade))
    return {'ok': True, 'batch': {'id': 'b%d' % len(RUNS)}, 'message': 'started'}


d.esp_radio_mode = fake_rmode
d.esp_fw_start = fake_start
d._esp_put([{'id': GW, 'name': 'ZigmonSLZB-GW', 'address': '192.0.2.40:8443', 'key': 'k' * 64, 'enabled': True, 'hello': dict(HELLO)},
            {'id': OLD, 'name': 'Old stick', 'address': '192.0.2.41:8443', 'key': 'k' * 64, 'enabled': True,
             'hello': {k: v for k, v in HELLO.items() if k != 'request_answers'}},
            {'id': GEN, 'name': 'Hall', 'address': '192.0.2.42:8443', 'key': 'k' * 64, 'enabled': True,
             'hello': dict(HELLO, board='slzb-06mg26u')}])
row = lambda g=GW: d.esp_row(g)
AT = [int(time.time()) - 100]


def mreq(at=None, sha=SHA64, variant='64children'):
    AT[0] += 1
    return {'mode': 'zigbee_router', 'variant': variant, 'sha256': sha, 'version': '8.0.3.0', 'at': at or AT[0]}


def offers(gid=GW, since=0, path='/radio-firmware/offer'):
    return [c[3] for c in CALLS[since:] if c[0] == gid and c[2] == path]


def events():
    return [e.get('detail') or '' for e in d.store.events(500)]


def had(text, secs=4.0):
    end = time.time() + secs
    while time.time() < end:
        if any(text in e for e in events()):
            return True
        time.sleep(0.1)
    return False


def allow(on):
    d.esp_fw_set_settings({'allow_requests': on}, 'the test')


api = None
try:
    print('not allowed: never run, the gateway answered, the request kept for an administrator')
    allow(False)
    n, r0 = len(CALLS), len(RUNS)
    rq = mreq()
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(rq))
    check(len(RUNS) == r0, 'run although install requests from gateways are not allowed: %r' % RUNS[r0:])
    o = offers(GW, n)
    a = (o[-1] if o else {}).get('mode_request_answer') or {}
    check(a.get('state') == 'refused' and a.get('code') == 'not_allowed' and a.get('pending') is True and a.get('at') == rq['at']
          and a.get('mode') == 'zigbee_router' and a.get('variant') == '64children' and 'Settings' in a.get('reason', '')
          and 'Send now' in a.get('reason', ''), 'the answer in the offer: %r' % a)
    check(had('asked for Zigbee router (EmberZNet) 8.0.3.0 (64 children) from its own page - ignored: install requests from gateways are not allowed'),
          'the event, with the label: %r' % events()[:2])
    pend = d.esp_req_view(row())
    check(pend and pend['kind'] == 'rmode' and pend['words'] == 'Zigbee router (EmberZNet) 8.0.3.0 (64 children)', 'pending: %r' % pend)
    fv = d.esp_fw_view()
    check([(x['gw'], x['name'], x['words']) for x in fv.get('requests') or []] ==
          [(GW, 'ZigmonSLZB-GW', 'Zigbee router (EmberZNet) 8.0.3.0 (64 children)')], 'the Firmware section\'s list: %r' % fv.get('requests'))
    # ZIGMon restarted: the next offer still carries it (from the pending request)
    d._esp_rt_of(GW).pop('req_answers', None)
    n = len(CALLS)
    d._esp_rfw_offer(row())
    a2 = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(a2.get('code') == 'not_allowed' and a2.get('pending') is True and a2.get('at') == rq['at'], 'after a restart: %r' % a2)
    # the same request read again: once
    n = len(CALLS)
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(rq))
    check(not offers(GW, n) and len(RUNS) == r0, 'one request answered twice')

    print('a radio firmware and the gateway\'s own firmware, not allowed: answered too')
    n = len(CALLS)
    AT[0] += 1
    rr = {'version': '1.0.2', 'at': AT[0], 'by': 'web'}
    d._esp_rfw_requested(row(), rr)
    a = (offers(GW, n) or [{}])[-1].get('request_answer') or {}
    check(a.get('state') == 'refused' and a.get('code') == 'not_allowed' and a.get('version') == '1.0.2' and a.get('at') == rr['at'],
          'the radio firmware\'s answer: %r' % a)
    check(had('asked to install radio firmware 1.0.2 from its own page - ignored'), 'its event')
    check(d.esp_req_view(row())['kind'] == 'radio', 'the latest request kept (one per gateway): %r' % d.esp_req_view(row()))
    n = len(CALLS)
    AT[0] += 1
    fr = {'version': '1.3.3', 'at': AT[0], 'by': 'web'}
    d._esp_fw_requested(row(), fr)
    a = (offers(GW, n, '/firmware/offer') or [{}])[-1].get('request_answer') or {}
    check(a.get('state') == 'refused' and a.get('code') == 'not_allowed' and a.get('version') == '1.3.3', 'the gateway firmware\'s answer: %r' % a)
    check(len(RUNS) == r0, 'something ran: %r' % RUNS[r0:])
    check(any(g.get('id') == GW and (g.get('req_pending') or {}).get('kind') == 'fw' for g in d.esp_admin_view()['gateways']), 'the card')
    # an older gateway: kept and said, but no extra offer pushed
    n = len(CALLS)
    d._esp_rmode_requested(row(OLD), zigmon.esp_rmode_request_clean(mreq()))
    check(not offers(OLD, n) and d.esp_req_view(row(OLD)), 'an older gateway pushed an offer: %r' % CALLS[n:])

    print('Send now and Ignore: an administrator\'s, over /api/esp')
    api = zigmon.ApiServer(d)
    api.start()
    time.sleep(0.3)
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('op', 'operator', 'operator pass 12', must_change=False, quiet=True)

    def call(path, body=None, session=None):
        headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
        if session:
            headers['X-Zigmon-Session'] = session
        req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                     data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                return r.status, json.loads(r.read() or b'{}')
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b'{}')
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    OP = call('/api/auth/login', {'name': 'op', 'password': 'operator pass 12'})[1].get('token') or ''
    check(S and OP, 'the sign-ins')
    # the gateway's card and the list, as the page reads them
    code, out = call('/api/esp', session=S)
    g = next((x for x in out.get('gateways') or [] if x['id'] == GW), {})
    check(code == 200 and (g.get('req_pending') or {}).get('kind') == 'fw' and (g['req_pending'].get('until') or 0) > time.time() + 23 * 3600,
          'the card: %s %r' % (code, g.get('req_pending')))
    check(len((out.get('firmware') or {}).get('requests') or []) == 2, 'the list: %r' % (out.get('firmware') or {}).get('requests'))
    # the radio mode's image again (the user's request), then Send now
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(rq := mreq()))
    r0 = len(RUNS)
    code, out = call('/api/esp', {'action': 'req_send', 'id': GW}, OP)
    check(code == 403 and len(RUNS) == r0 and d.esp_req_view(row()), 'an operator\'s Send now: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'req_send', 'id': GW})
    check(code in (401, 403) and len(RUNS) == r0, 'Send now without a session: %s' % code)
    n = len(CALLS)
    code, out = call('/api/esp', {'action': 'req_send', 'id': GW}, S)
    check(code == 200 and out.get('ok') and len(RUNS) == r0 + 1, 'Send now: %s %r' % (code, out))
    run = RUNS[-1] if len(RUNS) > r0 else ()
    check(run[:3] == ('rmode', (GW,), 'rimg-r64') and 'approving the request of the gateway ZigmonSLZB-GW' in run[3],
          'what Send now ran - a task of the update queue: %r' % (run,))
    a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(a.get('state') == 'sending' and a.get('at') == rq['at'], 'the gateway told it is sent: %r' % a)
    check(d.esp_req_view(row()) is None, 'still pending after Send now')
    code, out = call('/api/esp', {'action': 'req_send', 'id': GW}, S)
    check(code == 409 and len(RUNS) == r0 + 1, 'Send now twice: %s %r' % (code, out))
    # Send now of a request whose image the repository no longer holds as offered: refused, nothing run
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(rq := mreq(sha='cd' * 32)))
    n, r0 = len(CALLS), len(RUNS)
    code, out = call('/api/esp', {'action': 'req_send', 'id': GW}, S)
    a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(code == 409 and len(RUNS) == r0 and a.get('state') == 'refused' and a.get('code') == 'another_image', 'another image: %s %r %r' % (code, out, a))
    # Ignore
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(rq := mreq()))
    code, out = call('/api/esp', {'action': 'req_ignore', 'id': GW}, OP)
    check(code == 403 and d.esp_req_view(row()), 'an operator\'s Ignore: %s' % code)
    n, r0 = len(CALLS), len(RUNS)
    code, out = call('/api/esp', {'action': 'req_ignore', 'id': GW}, S)
    a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(code == 200 and len(RUNS) == r0 and d.esp_req_view(row()) is None and a.get('state') == 'refused' and a.get('code') == 'ignored'
          and a.get('pending') is False, 'Ignore: %s %r %r' % (code, out, a))
    # Send now of the gateway's own firmware request
    d._esp_fw_requested(row(GEN), {'version': '1.3.3', 'at': AT[0] + 50, 'by': 'web'})
    n, r0 = len(CALLS), len(RUNS)
    code, out = call('/api/esp', {'action': 'req_send', 'id': GEN}, S)
    check(code == 200 and RUNS[r0:] and RUNS[r0][:3] == ('fw', (GEN,), 'fw-133') and RUNS[r0][4] is True, 'Send now of firmware: %s %r %r' % (code, out, RUNS[r0:]))
    a = (offers(GEN, n, '/firmware/offer') or [{}])[-1].get('request_answer') or {}
    check(a.get('state') == 'sending' and a.get('version') == '1.3.3', 'its answer: %r' % a)

    print('expiry, and a request cancelled on the gateway')
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(mreq()))
    p = dict(row()['req_pending'], at=int(time.time()) - 24 * 3600 - 5)
    d._esp_change(GW, req_pending=p)
    r0 = len(RUNS)
    check(d.esp_req_view(row()) is None and not any(x['gw'] == GW for x in d.esp_fw_view().get('requests') or []), 'an expired request shown')
    code, out = call('/api/esp', {'action': 'req_send', 'id': GW}, S)
    check(code == 409 and len(RUNS) == r0, 'Send now of an expired request: %s %r' % (code, out))
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(mreq()))
    check(d.esp_req_view(row()), 'kept')
    d._esp_req_gone(row(), 'radio')                          # another kind: stays
    check(d.esp_req_view(row()), 'let go for another kind')
    d._esp_req_gone(row(), 'rmode')
    check(d.esp_req_view(row()) is None and had('no longer asks for Zigbee router'), 'cancelled on the gateway')

    print('allowed: run as before, answered sending / queued; each refusal answered with its reason')
    allow(True)
    n, r0 = len(CALLS), len(RUNS)
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(rq := mreq()))
    a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(len(RUNS) == r0 + 1 and a.get('state') == 'sending' and d.esp_req_view(row()) is None, 'allowed: %r %r' % (RUNS[r0:], a))
    check(had('from its own page - sent'), 'the sent event')
    for kw, code_, state in ((dict(sha='cd' * 32), 'another_image', 'refused'), (dict(variant='256children'), 'not_in_repository', 'refused')):
        n, r0 = len(CALLS), len(RUNS)
        x = mreq(**kw)
        if kw.get('variant'):
            x = dict(zigmon.esp_rmode_request_clean(dict(x, variant='64children')), variant='256children')
        else:
            x = zigmon.esp_rmode_request_clean(x)
        d._esp_rmode_requested(row(), x)
        a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
        check(len(RUNS) == r0 and a.get('state') == state and a.get('code') == code_ and a.get('reason'), '%s: %r' % (code_, a))
    BUSY['on'] = True
    n, r0 = len(CALLS), len(RUNS)
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(mreq()))
    a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(len(RUNS) == r0 and a.get('state') == 'refused' and a.get('code') == 'busy' and 'already' in a.get('reason', ''), 'busy: %r' % a)
    BUSY['on'], BUSY['fail'] = False, 'its file in the repository is not the one fetched'
    n = len(CALLS)
    d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(mreq()))
    a = (offers(GW, n) or [{}])[-1].get('mode_request_answer') or {}
    check(a.get('state') == 'failed' and a.get('code') == 'error' and 'not the one fetched' in a.get('reason', ''), 'an error: %r' % a)
    BUSY['fail'] = None
    # radio firmware not in the repository
    n = len(CALLS)
    d._esp_rfw_requested(row(), {'version': '9.9.9', 'at': AT[0] + 90, 'by': 'web'})
    a = (offers(GW, n) or [{}])[-1].get('request_answer') or {}
    check(a.get('state') == 'refused' and a.get('code') == 'not_in_repository', 'radio firmware not there: %r' % a)
    # the gateway's own firmware: queued behind another update
    d.esp_fw_busy = lambda: True
    n = len(CALLS)
    d._esp_fw_requested(row(GEN), {'version': '1.3.3', 'at': AT[0] + 91, 'by': 'web'})
    a = (offers(GEN, n, '/firmware/offer') or [{}])[-1].get('request_answer') or {}
    check(a.get('state') == 'queued', 'queued: %r' % a)
    # what ZIGMon accepted failed before it reached the gateway: told
    n = len(CALLS)
    d._esp_req_failed(GEN, 'fw', 'failed: it did not answer')
    a = (offers(GEN, n, '/firmware/offer') or [{}])[-1].get('request_answer') or {}
    check(a.get('state') == 'failed' and 'did not answer' in a.get('reason', ''), 'a failure told: %r' % a)
    allow(False)

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        print('the page: the notice, the badge, the sheet, Send now')
        d.esp_fw_busy = lambda: False
        d._esp_change(GEN, req_pending=None)
        d._esp_change(OLD, req_pending=None)
        d._esp_rmode_requested(row(), zigmon.esp_rmode_request_clean(mreq()))
        r0 = len(RUNS)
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
            time.sleep(1.0)
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review5624_request_answer_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 16, 'the page checked too little: %r' % res.get('checked'))
            check(len(RUNS) == r0 + 1 and RUNS[-1][0] == 'rmode', 'Send now on the page ran: %r' % RUNS[r0:])
            print('  %d page checks' % res.get('checked', 0))
        finally:
            php.terminate()
finally:
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
