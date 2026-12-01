#!/usr/bin/env python3
"""5.62: the TV remote in the desktop app (ZIGMon Notifier 1.4.4) - GET /api/notifier/tv and POST /api/notifier/tv/do,
against a fake gateway with the Bluetooth remote (test/mockesp_blehid.py) and a fake Samsung TV (test/mocktv.py).

  * a key's "tv" block - control, text, devices - off on every key until an administrator grants it (an operator
    cannot); hello says it ("tv": control, text, ready); the keys' view and the dialog's list of TVs and remotes;
  * refused without it: the list and every press 403, typing 403 without "text" even with "control";
  * the list: the TVs switched on in ZIGMon and the gateways' hosts that are no TV's, each with what it can do (keys,
    apps, text, typing as you go, backspace) by its brand and its way (network, ble, fallback); "devices" narrows it,
    and a TV or remote left out is refused (404) as one that is not there;
  * the network way: a key, the volume, the channel, power, an app, text (Samsung's input string) and Enter after it;
  * the Bluetooth way (a TV linked "ble"): keys, text over the gateway, the keyboard's own keys (backspace), spaces at
    the end of a text as the space key; a host that is no TV's: keys and text, not apps;
  * what is typed is written nowhere: not the log, not the events, not an answer - only how long it was;
  * the rate limits: keys, texts and characters, each 429;
  * values checked (400), GET for tv/do refused (405), a wrong key (401), the master switch off (403);
  * the relay: api=notifier&do=tv and do=tv-do (POST only);
  * the page in Chromium (Playwright), desktop and 390 px: a key's row with its TV switches (one switched there is
    saved), the key's dialog with the "TV remote" and "TV remote: type text" cards, narrowed to one TV and saved.
    Screenshots into $ZIGMON_SHOTS (or a temporary folder, kept).

    python3 test/review562_tvremote_app.py < /dev/null

Ports 21960 (the API), 21961 (the fake gateway), 21962 (the TV's wss), 21963 (its http), 21964 (its Wake-on-LAN,
UDP), 21965 (php). Every name, key and address here is made up.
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
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-tvremote-'))
SHOTS = Path(os.environ.get('ZIGMON_SHOTS') or tempfile.mkdtemp(prefix='zigmon-tvremote-shots-'))
API_PORT, GW_PORT, WS_PORT, HTTP_PORT, WOL_PORT, PHP_PORT = 21960, 21961, 21962, 21963, 21964, 21965
bad = []
PROCS = []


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


def port_free(port, udp=False):
    for _ in range(60):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if udp else socket.SOCK_STREAM)
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


for p in (API_PORT, GW_PORT, WS_PORT, HTTP_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)
if not port_free(WOL_PORT, udp=True):
    print('port %d (udp) stays busy' % WOL_PORT)
    sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_blehid                                       # noqa: E402
import mocktv                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 1, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'notifier_dir': str(W / 'noapp'),
    'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
d.TV_POLL_S = 0.5
d.TV_BACKOFF_S = (0.3, 1.0)
d.TV_PAIR_WAIT_S = 3.0
d.TV_WS_TIMEOUT_S = 2.0
d.TV_WAKE_S = 3.0
d.TV_WOL_ROUNDS = 1
GW_ID = 'c0ffee654321'
gw = mockesp_blehid.HidGateway(GW_PORT, name='Hall', gw_id=GW_ID).start()
tv = mocktv.FakeTV(WS_PORT, HTTP_PORT, WOL_PORT).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, key=None, method=None, client='192.168.40.10'):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': client}
    if session:
        headers['X-Zigmon-Session'] = session
        if body is not None:
            body = dict(body, session=session)
    if key is not None:
        headers['X-Zigmon-Notifier'] = key
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method=method or ('GET' if body is None else 'POST'))
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        raw = e.read() or b'{}'
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {'error': raw.decode('utf-8', 'replace')[:300]}


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def press(key, body):
    d.__dict__.get('_ntf_tv_rates', {}).clear()
    return call('/api/notifier/tv/do', body, key=key)


TV_HOST, PC_HOST = '6a1f20', 'c3d901'
REM_PC = 'remote:%s:%s' % (GW_ID, PC_HOST)
REM_TV = 'remote:%s:%s' % (GW_ID, TV_HOST)
SECRET = 'Hunter2-pass!word'           # what is typed: it must turn up nowhere
ANSWERS = []

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'the sign-ins')

    # ---- the gateway, its hosts and the TV ---------------------------------------------------------------------
    print('the gateway, its hosts and the TV')
    gw.new_code()
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.code[0],
                                  'fingerprint': gw.fingerprint, 'confirmed': True}, S)
    check(code == 200, 'pairing the gateway: %s %r' % (code, out))
    check(until(lambda: d._esp_rt_of(GW_ID).get('online') is True, 8), 'the gateway not online')
    call('/api/esp', {'action': 'detect', 'id': GW_ID}, S)
    check(until(lambda: len(d.remote_hosts()) == 2, 8), 'the hosts: %r' % d.remote_hosts())
    code, out = call('/api/tv', {'action': 'add', 'address': '127.0.0.1', 'name': 'Living room TV', 'ws_port': WS_PORT,
                                 'http_port': HTTP_PORT, 'wol_address': '127.0.0.1', 'wol_port': WOL_PORT}, S)
    TVID = out.get('id') or ''
    check(code == 200 and TVID, 'the TV added: %s %r' % (code, out))
    tv.prompt = 'allow'
    call('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (d._tv_rt_of(TVID).get('pair') or {}).get('state') == 'ok', 8), 'the TV paired')
    check(until(lambda: d._tv_rt_of(TVID).get('power') == 'on', 6), 'its power read')
    DEV = 'tv:' + TVID

    # ---- a key: the TV remote off until granted ---------------------------------------------------------------
    print('a key: off until granted')
    call('/api/notifier/keys', {'action': 'enable'}, S)
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC'}, S)
    KEY, KID = out.get('key') or '', out.get('id') or ''
    check(code == 200 and KEY.startswith('zmn_'), 'the key made: %s %r' % (code, out))
    row = next((r for r in d.notifier_keys() if r['id'] == KID), {})
    check('tv' not in row, 'a new key carries a tv block: %r' % row.get('tv'))
    code, out = call('/api/notifier/hello', key=KEY)
    check(code == 200 and out.get('tv') == {'control': False, 'text': False, 'ready': False}, 'hello before: %s %r'
          % (code, out.get('tv')))
    code, out = call('/api/notifier/tv', key=KEY)
    check(code == 403 and out.get('allowed') is False and 'Desktop app' in out.get('error', ''), 'the list before: %s %r'
          % (code, out))
    code, out = press(KEY, {'id': DEV, 'action': 'key', 'value': 'KEY_VOLUP'})
    check(code == 403, 'a press before: %s %r' % (code, out))
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': SECRET})
    check(code == 403, 'typing before: %s %r' % (code, out))
    ANSWERS.append(out)
    check(not tv.keys and not tv.texts and not gw.sent, 'something reached the TV or the gateway: %r %r %r'
          % (tv.keys, tv.texts, gw.sent))
    # the keys as an administrator sees them: the flags, off; the TVs and remotes it could be given
    code, out = call('/api/notifier/keys', session=S)
    kv = next((x for x in out.get('keys') or [] if x['id'] == KID), {})
    check(kv and 'tv' not in kv, 'the keys view says tv before it is granted: %r' % kv)
    cands = {x['id']: x for x in out.get('tv_devices') or []}
    check(set(cands) == {DEV, REM_TV, REM_PC} and cands[DEV]['kind'] == 'tv' and cands[REM_PC]['kind'] == 'remote',
          'the TVs and remotes offered: %r' % cands)
    # an operator cannot grant it
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': {'control': True}}, SO)
    check(code == 403 and not d.notifier_tv_flags(d.notifier_key_by_id(KID))['control'], 'granted by an operator: %s %r'
          % (code, out))
    for wrong in ({'control': 'yes'}, {'remote': True}, {'devices': 'tv:1'}, {'devices': ['rm -rf']}, 'everything'):
        code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': wrong}, S)
        check(code == 400, 'a tv block that is none %r: %s %r' % (wrong, code, out))

    # ---- control granted ---------------------------------------------------------------------------------------
    print('control granted')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': {'control': True}}, S)
    check(code == 200, 'granted: %s %r' % (code, out))
    check(any("TV remote: control" in e for e in events()), 'the event says so: %r' % events()[-2:])
    code, out = call('/api/notifier/keys', session=S)
    kv = next((x for x in out.get('keys') or [] if x['id'] == KID), {})
    check(kv.get('tv') == {'control': True, 'text': False, 'devices': []}, 'the keys view once granted: %r' % kv.get('tv'))
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('tv') == {'control': True, 'text': False, 'ready': True}, 'hello now: %r' % out.get('tv'))
    code, out = call('/api/notifier/tv', key=KEY)
    devs = {x['id']: x for x in out.get('devices') or []}
    check(code == 200 and out.get('allowed') == {'control': True, 'text': False} and set(devs) == {DEV, REM_TV, REM_PC},
          'the list: %s %r' % (code, sorted(devs)))
    t = devs.get(DEV) or {}
    check(t.get('kind') == 'tv' and t.get('brand') == 'samsung' and t.get('power') == 'on' and t.get('on') is True
          and t.get('route') == 'network' and t.get('bluetooth') is None, 'the TV: %r' % t)
    c = t.get('caps') or {}
    check('KEY_VOLUP' in c.get('keys', []) and c.get('apps') is True and c.get('text') is True
          and c.get('text_live') is False and c.get('text_ascii') is False and c.get('backspace') is False,
          'a Samsung over the network: %r' % c)
    pc = devs.get(REM_PC) or {}
    check(pc.get('kind') == 'remote' and pc['caps'].get('apps') is False and pc['caps'].get('text_live') is True
          and pc['caps'].get('backspace') is True and 'KEY_BACKSPACE' in pc['caps']['keys'] and pc.get('connected') is False,
          'the PC host: %r' % pc)
    check('KEY_' + 'X' not in json.dumps(out) and (d.esp_row(GW_ID) or {}).get('key', 'x' * 64) not in json.dumps(out),
          'a secret in the list')
    # the network way
    k = len(tv.keys)
    code, out = press(KEY, {'id': DEV, 'action': 'key', 'value': 'KEY_VOLUP'})
    check(code == 200 and out.get('ok') and until(lambda: len(tv.keys) > k, 3) and tv.keys[-1] == 'KEY_VOLUP',
          'a key over the network: %s %r %r' % (code, out, tv.keys[k:]))
    for body, want in (({'action': 'volume', 'value': 'down'}, 'KEY_VOLDOWN'), ({'action': 'channel', 'value': 'up'}, 'KEY_CHUP'),
                       ({'action': 'media', 'value': 'KEY_PLAY'}, 'KEY_PLAY'), ({'action': 'key', 'value': 'key_enter'}, 'KEY_ENTER')):
        k = len(tv.keys)
        code, out = press(KEY, dict(body, id=DEV))
        check(code == 200 and until(lambda: tv.keys[k:] == [want], 3), '%r: %s %r %r' % (body, code, out, tv.keys[k:]))
    code, out = press(KEY, {'id': DEV, 'action': 'app', 'value': '3201907018807'})
    check(code == 200 and until(lambda: tv.front == '3201907018807', 3), 'an app: %s %r' % (code, out))
    check(any("the desktop app 'Office PC'" in e for e in events()), 'the app\'s start named: %r' % events()[-3:])
    # typing needs its own grant
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': SECRET})
    ANSWERS.append(out)
    check(code == 403 and out.get('text') is False and 'type text' in out.get('error', ''), 'typing with control only: %s %r'
          % (code, out))
    check(not tv.texts, 'typed with control only')
    # values checked
    for body, word in (({'action': 'key', 'value': 'rm -rf'}, 'key code'), ({'action': 'volume', 'value': 'loud'}, 'volume'),
                       ({'action': 'power', 'value': 'maybe'}, 'power'), ({'action': 'channel', 'value': 'sideways'}, 'channel'),
                       ({'action': 'app', 'value': 'a b'}, 'app'), ({'action': 'dance'}, 'action is'),
                       ({'action': 'key', 'value': 7}, 'key code')):
        code, out = press(KEY, dict(body, id=DEV))
        check(code == 400 and word in out.get('error', ''), 'refused %r: %s %r' % (body, code, out))
    code, out = press(KEY, {'id': 'tv:0123456789ab', 'action': 'key', 'value': 'KEY_UP'})
    check(code == 404, 'a TV that is not there: %s %r' % (code, out))
    code, out = press(KEY, {'id': REM_PC, 'action': 'app', 'value': 'netflix'})
    check(code == 400 and 'not apps' in out.get('error', ''), 'an app on a Bluetooth remote: %s %r' % (code, out))
    code, out = call('/api/notifier/tv/do', key=KEY)
    check(code == 405, 'tv/do by GET: %s %r' % (code, out))
    code, out = call('/api/notifier/tv', {'id': DEV}, key=KEY)
    check(code == 405, 'tv by POST: %s %r' % (code, out))
    code, out = press('zmn_' + 'x' * 40, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 401, 'a wrong key: %s %r' % (code, out))
    d._tap_tries = {}

    # ---- text granted: the network way -------------------------------------------------------------------------
    print('typing over the network')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': {'text': True}}, S)
    check(code == 200 and d.notifier_tv_flags(d.notifier_key_by_id(KID)) == {'control': True, 'text': True, 'devices': []},
          'text granted (and so control): %s %r %r' % (code, out, d.notifier_key_by_id(KID).get('tv')))
    LOG.clear()
    k = len(tv.keys)
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': SECRET, 'enter': True})
    ANSWERS.append(out)
    check(code == 200 and out.get('ok') and until(lambda: SECRET in tv.texts, 3), 'typed over the network: %s %r %r'
          % (code, out, tv.texts))
    check(until(lambda: 'KEY_ENTER' in tv.keys[k:], 3), 'Enter after it: %r' % tv.keys[k:])
    check(any('typed %d characters on Living room TV' % len(SECRET) in x for x in LOG), 'its length in the log: %r' % LOG)
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': 'x' * 201})
    check(code == 400 and '1 to 200' in out.get('error', ''), 'a text too long: %s %r' % (code, out))
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': '\x00\x07'})
    check(code == 400, 'a text of control characters only: %s %r' % (code, out))
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': '   '})
    check(code == 409 and 'Bluetooth' in out.get('error', ''), 'spaces alone over the network: %s %r' % (code, out))
    n = len(tv.texts)
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': 'Příliš žluťoučký kůň'})
    check(code == 200 and until(lambda: tv.texts[n:] == ['Příliš žluťoučký kůň'], 3), 'any letters over the network: %r'
          % tv.texts[n:])

    # ---- the rate limits ---------------------------------------------------------------------------------------
    print('the rate limits')
    # a second's worth used up (the presses themselves are slower than the limit), then one more over HTTP
    d.__dict__.get('_ntf_tv_rates', {}).clear()
    oks = [d._ntf_tv_rate_ok(KID) for _ in range(d.NOTIFIER_TV_RATE_S + 2)]
    check(oks.count(True) == d.NOTIFIER_TV_RATE_S and oks[-1] is False, 'keys a second: %r' % oks)
    code, out = call('/api/notifier/tv/do', {'id': DEV, 'action': 'volume', 'value': 'up'}, key=KEY)
    check(code == 429 and 'too many keys' in out.get('error', ''), 'the words: %s %r' % (code, out))
    d.__dict__.get('_ntf_tv_rates', {}).clear()
    oks = [d._ntf_tv_rate_ok(KID, 3) for _ in range(d.NOTIFIER_TV_TEXT_S + 2)]
    check(oks.count(True) == d.NOTIFIER_TV_TEXT_S and oks[-1] is False, 'texts a second: %r' % oks)
    code, out = call('/api/notifier/tv/do', {'id': DEV, 'action': 'text', 'value': 'abc'}, key=KEY)
    check(code == 429 and 'too much typed' in out.get('error', ''), 'a text past the limit: %s %r' % (code, out))
    check(call('/api/notifier/tv/do', {'id': DEV, 'action': 'key', 'value': 'KEY_UP'}, key=KEY)[0] == 200,
          'a key while texts were limited')
    d._ntf_tv_rates['k:' + KID] = [(time.time() - 30, 0)] * d.NOTIFIER_TV_RATE_MIN
    check(not d._ntf_tv_rate_ok(KID), 'keys a minute')
    d.__dict__.get('_ntf_tv_rates', {}).clear()
    was = d.NOTIFIER_TV_TEXT_CHARS_MIN
    d.NOTIFIER_TV_TEXT_CHARS_MIN = 250
    a = call('/api/notifier/tv/do', {'id': DEV, 'action': 'text', 'value': 'y' * 200}, key=KEY)[0]
    b, out = call('/api/notifier/tv/do', {'id': DEV, 'action': 'text', 'value': 'y' * 100}, key=KEY)
    check(a == 200 and b == 429 and 'characters a minute' in out.get('error', ''), 'characters a minute: %s %s %r' % (a, b, out))
    d.NOTIFIER_TV_TEXT_CHARS_MIN = was
    d.__dict__.get('_ntf_tv_rates', {}).clear()
    check(call('/api/notifier/tv/do', {'id': DEV, 'action': 'key', 'value': 'KEY_UP'}, key=KEY)[0] == 200,
          'a key while texts were limited')

    # ---- the Bluetooth way --------------------------------------------------------------------------------------
    print('the Bluetooth way')
    code, out = call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'ble'}, S)
    check(code == 200, 'the TV linked: %s %r' % (code, out))
    code, out = call('/api/notifier/tv', key=KEY)
    devs = {x['id']: x for x in out.get('devices') or []}
    check(set(devs) == {DEV, REM_PC}, 'a linked host is the TV\'s, not an item of its own: %r' % sorted(devs))
    t = devs.get(DEV) or {}
    c = t.get('caps') or {}
    check(t.get('route') == 'ble' and (t.get('bluetooth') or {}).get('connected') is True and c.get('text_live') is True
          and c.get('text_ascii') is True and c.get('backspace') is True and 'KEY_BACKSPACE' in c.get('keys', []),
          'the linked TV: %r' % t)
    n, k = len(gw.sent), len(tv.keys)
    code, out = press(KEY, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 200 and ('blehid.' + TV_HOST, 'key', {'key': 'up'}) in gw.sent[n:], 'a key over Bluetooth: %s %r %r'
          % (code, out, gw.sent[n:]))
    n = len(gw.sent)
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': SECRET + '  '})
    ANSWERS.append(out)
    check(code == 200 and gw.sent[n:] == [('blehid.' + TV_HOST, 'text', {'text': SECRET}),
                                          ('blehid.' + TV_HOST, 'key', {'key': 'space'}),
                                          ('blehid.' + TV_HOST, 'key', {'key': 'space'})],
          'text over Bluetooth, its spaces at the end as the space key: %s %r %r' % (code, out, gw.sent[n:]))
    n = len(gw.sent)
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': ' '})
    check(code == 200 and gw.sent[n:] == [('blehid.' + TV_HOST, 'key', {'key': 'space'})], 'a space alone: %s %r %r'
          % (code, out, gw.sent[n:]))
    n = len(gw.sent)
    code, out = press(KEY, {'id': DEV, 'action': 'key', 'value': 'KEY_BACKSPACE'})
    check(code == 200 and gw.sent[n:] == [('blehid.' + TV_HOST, 'key', {'key': 'backspace'})], 'backspace: %s %r %r'
          % (code, out, gw.sent[n:]))
    code, out = press(KEY, {'id': DEV, 'action': 'text', 'value': 'café'})
    check(code == 409 and 'ASCII' in out.get('error', ''), 'a letter a US keyboard has not: %s %r' % (code, out))
    check(len(tv.keys) == k, 'a key went over the network too: %r' % tv.keys[k:])
    # the app still goes over the network
    code, out = press(KEY, {'id': DEV, 'action': 'app', 'value': '111299001912'})
    check(code == 200 and until(lambda: tv.front == '111299001912', 3), 'an app on a TV over Bluetooth: %s %r' % (code, out))
    # back to the network: the keyboard's keys are refused in words
    call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': ''}, S)
    code, out = press(KEY, {'id': DEV, 'action': 'key', 'value': 'KEY_BACKSPACE'})
    check(code == 409 and 'Bluetooth remote' in out.get('error', ''), 'backspace without Bluetooth: %s %r' % (code, out))

    # ---- a host that is no TV's ---------------------------------------------------------------------------------
    print('a host that is no TV\'s')
    code, out = press(KEY, {'id': REM_PC, 'action': 'key', 'value': 'KEY_DOWN'})
    check(code == 409 and 'another host is connected' in out.get('error', '') and out.get('state', {}).get('connected') is False,
          'the PC while the TV holds the link: %s %r' % (code, out))
    gw.connected = PC_HOST
    gw.hid_push()
    check(until(lambda: d.remote_host(GW_ID, PC_HOST)['connected'], 6), 'the PC connected')
    n = len(gw.sent)
    for body, want in (({'action': 'key', 'value': 'KEY_DOWN'}, ('key', {'key': 'down'})),
                       ({'action': 'volume', 'value': 'mute'}, ('key', {'key': 'mute'})),
                       ({'action': 'power', 'value': 'toggle'}, ('key', {'key': 'power'})),
                       ({'action': 'key', 'value': 'KEY_TAB'}, ('key', {'key': 'tab'})),
                       ({'action': 'text', 'value': 'hello world', 'enter': True}, ('text', {'text': 'hello world'}))):
        code, out = press(KEY, dict(body, id=REM_PC))
        check(code == 200 and ('blehid.' + PC_HOST,) + want in gw.sent[n:], 'the PC %r: %s %r %r' % (body, code, out, gw.sent[n:]))
    check(gw.sent[-1] == ('blehid.' + PC_HOST, 'key', {'key': 'ok'}), 'Enter after the PC\'s text: %r' % gw.sent[-2:])

    # ---- some TVs only -----------------------------------------------------------------------------------------
    print('some TVs only')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID,
                                            'tv': {'control': True, 'text': True, 'devices': [DEV, 'tv:0123456789ab']}}, S)
    check(code == 200 and d.notifier_tv_flags(d.notifier_key_by_id(KID))['devices'] == [DEV],
          'a TV that is gone left out: %s %r %r' % (code, out, d.notifier_key_by_id(KID).get('tv')))
    code, out = call('/api/notifier/tv', key=KEY)
    check([x['id'] for x in out.get('devices') or []] == [DEV], 'the list narrowed: %r' % out.get('devices'))
    code, out = press(KEY, {'id': REM_PC, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 404, 'a remote left out: %s %r' % (code, out))
    check(any('TV remote: control, text (1)' in e for e in events()), 'the event: %r' % events()[-2:])

    # ---- the brands: what each can do --------------------------------------------------------------------------
    print('the brands')
    rows = d.tv_rows()
    d._tv_put(rows + [dict(rows[0], id='0a0a0a0a0a0a', name='Bedroom LG', brand='lg', ble=None),
                      dict(rows[0], id='0b0b0b0b0b0b', name='Den Apple TV', brand='apple', ble=None),
                      dict(rows[0], id='0c0c0c0c0c0c', name='Off TV', enabled=False, ble=None)])
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': {'control': True, 'text': True}}, S)
    code, out = call('/api/notifier/tv', key=KEY)
    devs = {x['name']: x for x in out.get('devices') or []}
    check('Off TV' not in devs, 'a TV switched off in ZIGMon listed')
    lg, atv = (devs.get('Bedroom LG') or {}).get('caps') or {}, (devs.get('Den Apple TV') or {}).get('caps') or {}
    check(lg.get('text') is True and lg.get('text_live') is True and lg.get('volume_level') is True, 'an LG: %r' % lg)
    check(atv.get('text') is False and 'Bluetooth' in devs['Den Apple TV'].get('note', '') and atv.get('mute') is False,
          'an Apple TV: %r' % devs.get('Den Apple TV'))
    code, out = press(KEY, {'id': 'tv:0c0c0c0c0c0c', 'action': 'key', 'value': 'KEY_UP'})
    check(code == 404, 'a TV switched off in ZIGMon: %s %r' % (code, out))
    d._tv_put(rows)

    # ---- the relay ---------------------------------------------------------------------------------------------
    print('the relay')
    shutil.copytree(HERE / 'web', W / 'web')
    api_php = (W / 'web' / 'zigmon-api.php').read_text()
    api_php = api_php.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    api_php = api_php.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (W / 'web' / 'zigmon-api.php').write_text(api_php)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(W / 'web' / 'index.php')], cwd=str(W / 'web'),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
    PROCS.append(php)
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 5)

    def relay(query, key=None, body=None, method=None):
        h = {'User-Agent': 'ZigmonNotifier/1.4.4 (Windows)', 'Content-Type': 'application/json'}
        if key is not None:
            h['X-Zigmon-Notifier'] = key
        req = urllib.request.Request('http://127.0.0.1:%d/index.php?%s' % (PHP_PORT, query), headers=h,
                                     data=None if body is None else (body if isinstance(body, bytes) else json.dumps(body).encode()),
                                     method=method or ('GET' if body is None else 'POST'))
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                return r.status, json.loads(r.read() or b'{}')
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b'{}')

    code, out = relay('api=notifier&do=tv', key=KEY)
    check(code == 200 and any(x['id'] == DEV for x in out.get('devices') or []), 'the list through the relay: %s %r' % (code, out))
    d.__dict__.get('_ntf_tv_rates', {}).clear()
    k = len(tv.keys)
    code, out = relay('api=notifier&do=tv-do', key=KEY, body={'id': DEV, 'action': 'key', 'value': 'KEY_MUTE'})
    check(code == 200 and until(lambda: tv.keys[k:] == ['KEY_MUTE'], 3), 'a press through the relay: %s %r' % (code, out))
    n = len(tv.texts)
    code, out = relay('api=notifier&do=tv-do', key=KEY, body={'id': DEV, 'action': 'text', 'value': SECRET})
    ANSWERS.append(out)
    check(code == 200 and until(lambda: tv.texts[n:] == [SECRET], 3), 'typed through the relay: %s %r' % (code, out))
    code, out = relay('api=notifier&do=tv-do', key=KEY)
    check(code == 405, 'tv-do by GET through the relay: %s %r' % (code, out))
    code, out = relay('api=notifier&do=tv-do', key=KEY, body=b'not json')
    check(code == 400, 'a body that is not JSON: %s %r' % (code, out))
    code, out = relay('api=notifier&do=tv-do', key=KEY, body=b'{"value":"' + b'x' * 17000 + b'"}')
    check(code == 413, 'a body far too big: %s %r' % (code, out))

    # ---- the page: Settings - Messages - Desktop app, in Chromium ----------------------------------------------
    print('the page (Playwright)')
    SHOTS.mkdir(parents=True, exist_ok=True)
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': {'control': True, 'text': True}}, S)
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Kitchen PC'}, S)
    KID2 = out.get('id') or ''
    js = r'''
const { chromium } = require('playwright');
const job = %(job)s;
(async () => {
  const b = await chromium.launch();
  const r = {errors: []};
  for (const shot of [{n: 'desktop', w: 1400, h: 1100}, {n: 'phone', w: 390, h: 1500}]) {
    const ctx = await b.newContext({viewport: {width: shot.w, height: shot.h}, colorScheme: 'dark'});
    await ctx.addCookies([{name: 'zigmon_session', value: job.s, url: 'http://127.0.0.1:' + job.port + '/'}]);
    const p = await ctx.newPage();
    p.on('pageerror', e => r.errors.push(String(e)));
    p.setDefaultTimeout(10000);
    const x = r[shot.n] = {};
    await p.goto('http://127.0.0.1:' + job.port + '/#control/msg-desktop');
    await p.waitForTimeout(1500);
    try { await p.evaluate(() => showControlSection('msg-desktop')); } catch (e) {}
    await p.waitForSelector('#ntf-host .ntf-key .ntf-tvrow', {timeout: 15000});
    await p.waitForTimeout(300);
    x.rows = await p.evaluate(() => Array.from(document.querySelectorAll('#ntf-host .ntf-key')).map(k => ({
      id: k.dataset.id, tv: k.querySelector('.ntf-tvrow').textContent,
      on: Array.from(k.querySelectorAll('.ntf-tvrow input[data-tv]')).filter(i => i.checked).map(i => i.dataset.tv)})));
    await (await p.$('#ntf-list')).screenshot({path: job.dir + '/tv-keys-' + shot.n + '.png'});
    await p.click('#ntf-host .ntf-key[data-id="' + job.kid + '"] .ntf-edit');
    await p.waitForSelector('#zmodal:not([hidden]) .ntf-caps', {timeout: 5000});
    await p.waitForTimeout(300);
    x.dlg = await p.evaluate(() => ({
      cards: Array.from(document.querySelectorAll('#zmodal .dk-cap')).map(c => c.dataset.cap),
      on: Array.from(document.querySelectorAll('#zmodal .dk-cap.on')).map(c => c.dataset.cap),
      tvs: Array.from(document.querySelectorAll('#zmodal #ntf-tvopts .dk-opt')).map(o => o.dataset.id),
      summary: document.querySelector('#ntf-summary').textContent,
      wide: document.documentElement.scrollWidth, view: window.innerWidth}));
    const tc = await p.$('#zmodal .dk-cap[data-cap="tv-control"]');
    if (tc) await tc.scrollIntoViewIfNeeded();
    await p.screenshot({path: job.dir + '/tv-dialog-' + shot.n + '.png', fullPage: shot.n === 'phone'});
    if (shot.n === 'desktop') {
      // typing off, the remote for the living room TV only - and saved
      await p.evaluate(() => document.querySelector('#zmodal .dk-cap[data-cap="tv-text"] .dk-cap-sw input').click());
      await p.evaluate(() => document.querySelector('#zmodal input[name="ntf-tvmode"][value="some"]').click());
      await p.evaluate((dev) => document.querySelector('#zmodal #ntf-tvopts .dk-opt[data-id="' + dev + '"] input').click(), job.dev);
      await p.waitForTimeout(200);
      x.summary2 = await p.evaluate(() => document.querySelector('#ntf-summary').textContent);
      if (tc) await (await p.$('#zmodal .dk-cap[data-cap="tv-control"]')).screenshot({path: job.dir + '/tv-card-some.png'});
      await p.click('#zmodal-foot button:has-text("Save")');
      await p.waitForTimeout(900);
      // a key without: its row's switch turns the remote on
      await p.evaluate((kid) => document.querySelector('#ntf-host .ntf-key[data-id="' + kid + '"] .ntf-tvrow input[data-tv="control"]').click(), job.kid2);
      await p.waitForTimeout(900);
    }
    await ctx.close();
  }
  console.log(JSON.stringify(r));
  await b.close();
})().catch(e => { console.log(JSON.stringify({error: String(e && e.stack || e)})); });
'''
    npm_root = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout.strip()
    (W / 'page.js').write_text(js % {'job': json.dumps({'s': S, 'port': PHP_PORT, 'dir': str(SHOTS), 'kid': KID, 'kid2': KID2,
                                                        'dev': DEV})})
    try:
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=300,
                             env=dict(os.environ, NODE_PATH=npm_root))
    except subprocess.TimeoutExpired:
        got = subprocess.CompletedProcess([], 1, '', 'timed out')
    try:
        r = json.loads(got.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        r = {'error': (got.stdout + got.stderr)[-600:]}
    if r.get('error') and ('Executable doesn' in r['error'] or 'Cannot find module' in r['error']):
        print('  SKIPPED (no browser here): %s' % r['error'][:200])
    else:
        check(not r.get('error'), 'the page: %r' % r.get('error'))
        check(not r.get('errors'), 'the page threw: %r' % r.get('errors'))
        for n in ('desktop', 'phone'):
            x = r.get(n) or {}
            rows = {k['id']: k for k in x.get('rows') or []}
            if n == 'desktop':
                check(rows.get(KID, {}).get('on') == ['control', 'text'] and 'every TV and remote' in rows[KID]['tv']
                      and rows.get(KID2, {}).get('on') == [] and 'no TV remote' in rows[KID2]['tv'], '%s: the rows: %r' % (n, rows))
            dl = x.get('dlg') or {}
            # the phone opens it after the desktop narrowed it: typing off, one TV
            on, words = ({'tv-control', 'tv-text'}, 'controls and types on the TVs') if n == 'desktop' else ({'tv-control'}, 'controls 1 TV')
            # (5.63) the overview's card sits between the TV's and the decks': the TV's two in order, the decks last
            cards = dl.get('cards', [])
            check('tv-control' in cards and 'tv-text' in cards and cards.index('tv-text') == cards.index('tv-control') + 1
                  and cards[-1:] == ['decks'] and on <= set(dl.get('on') or [])
                  and (n == 'desktop' or 'tv-text' not in dl.get('on'))
                  and set(dl.get('tvs') or []) == {DEV, REM_TV, REM_PC} and words in dl.get('summary', ''),
                  '%s: the dialog: %r' % (n, dl))
            check(dl.get('wide', 0) <= dl.get('view', 0), '%s: the page is wider than the screen: %r' % (n, dl))
        x = r.get('desktop') or {}
        check('controls 1 TV' in x.get('summary2', ''), 'the summary once narrowed: %r' % x.get('summary2'))
        check(d.notifier_tv_flags(d.notifier_key_by_id(KID)) == {'control': True, 'text': False, 'devices': [DEV]},
              'saved from the dialog: %r' % d.notifier_key_by_id(KID).get('tv'))
        check(d.notifier_tv_flags(d.notifier_key_by_id(KID2)) == {'control': True, 'text': False, 'devices': []},
              'switched on in the row: %r' % d.notifier_key_by_id(KID2).get('tv'))
        print('  screenshots: %s' % SHOTS)
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'tv': {'control': True, 'text': True}}, S)

    # ---- the master switch ---------------------------------------------------------------------------------------
    print('the master switch')
    call('/api/notifier/keys', {'action': 'disable'}, S)
    code, out = press(KEY, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 403 and out.get('off') is True, 'the desktop app switched off: %s %r' % (code, out))
    code, out = call('/api/notifier/tv', key=KEY)
    check(code == 403 and out.get('off') is True, 'the list with the desktop app switched off: %s %r' % (code, out))
    call('/api/notifier/keys', {'action': 'enable'}, S)

    # ---- what was typed is nowhere -------------------------------------------------------------------------------
    print('what was typed is nowhere')
    flat = '\n'.join(LOG + events()) + json.dumps(ANSWERS) + json.dumps(d.notifier_keys())
    check(SECRET not in flat and 'Hunter2' not in flat, 'what was typed was written down')
    with d.store.lock:
        meta = repr([tuple(r) for r in d.store.db.execute('SELECT * FROM meta').fetchall()])
    check(SECRET not in meta, 'what was typed is in the database')
finally:
    for proc in PROCS:
        proc.terminate()
    try:
        api.stop() if hasattr(api, 'stop') else None
    except Exception:                                       # noqa: BLE001
        pass
    gw.stop()
    tv.stop()

if bad:
    print('%d FAILED' % len(bad))
    sys.exit(1)
print('all good')
