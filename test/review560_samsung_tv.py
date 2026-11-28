#!/usr/bin/env python3
"""Samsung TVs (Tizen, 2016 and later) over the local network, against a fake TV (test/mocktv.py).

  * discovery by address: the /api/v2/ probe (name, model, MAC, PowerState, token support);
    a wrong address and a thing that is not a TV refused;
  * pairing: the TV's Allow prompt waited for, the token kept as a secret ("set", the last two),
    the certificate pinned; Deny and nobody answering said as such; pairing again with the token
    let in without a prompt;
  * control: keys (Click), a long press (Press, Release), text, an app by its name over
    ed.apps.launch, the installed apps (ed.installedApp.get) and the favourites, power off with
    KEY_POWER and on with Wake-on-LAN (the MAC from the API, repeated), the power polled
    (on, standby, off) into the device's history, the app in front;
  * the websocket: one per TV, opened again after the TV drops it (with backoff), a TV that
    changed its certificate refused - a crit security event, nothing sent until it is paired again;
  * rules, scenes and scripts: tv:<id> with key:, app:, power:, volume:; valid_action;
  * the Stream Deck: the TV an item under cap "tv", off by default, granted by name, its actions
    key / app / power / volume with values checked, the hold, the apps in the extended catalogue;
  * permissions: Settings is an administrator's, the remote an operator's, a viewer neither;
  * nothing secret anywhere: the token not in the log, the events, the status, the answers, a deck.

    python3 test/review560_samsung_tv.py < /dev/null

Ports 20420 (the API), 20421 (the TV's wss), 20422 (its http) and 20423 (its Wake-on-LAN, UDP).
"""
import json
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-tv-'))
API_PORT, WS_PORT, HTTP_PORT, WOL_PORT = 20420, 20421, 20422, 20423
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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


for p in (API_PORT, WS_PORT, HTTP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)
if not port_free(WOL_PORT, udp=True):
    print('port %d (udp) stays busy' % WOL_PORT)
    sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mocktv                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

# ---- 1. the small pieces -------------------------------------------------------------------
print('the small pieces')
V = zigmon.SamsungTVs.tv_valid_do
for given, want in (('power:on', 'power:on'), ('POWER:Toggle', 'power:toggle'), ('key:KEY_VOLUP', 'key:KEY_VOLUP'),
                    ('key:key_enter', 'key:KEY_ENTER'), ('key:KEY_POWER@2', 'key:KEY_POWER@2'),
                    ('app:Netflix', 'app:Netflix'), ('volume:mute', 'volume:mute'), ('channel:down', 'channel:down'),
                    ('power:maybe', None), ('key:VOLUP', None), ('key:KEY_UP@99', None), ('volume:loud', None),
                    ('app:', None), ('on', None)):
    check(V(given) == want, 'tv_valid_do(%r) = %r' % (given, V(given)))
check(zigmon.valid_action('key:KEY_MUTE') == 'key:KEY_MUTE' and zigmon.valid_action('app:YouTube') == 'app:YouTube'
      and zigmon.valid_action('power:off') == 'power:off' and zigmon.valid_action('volume:up') == 'volume:up'
      and zigmon.valid_action('key:nothing') is None and zigmon.valid_action('toggle') == 'toggle', 'valid_action')
check(zigmon.tv_mac('A4-30-7A-5E-91-C2') == 'a4:30:7a:5e:91:c2' and zigmon.tv_mac('nope') == ''
      and zigmon.tv_mac('00:00:00:00:00:00') == '', 'tv_mac')
for wrong in ('', 'a b', '-x-.lan', 'http://'):
    try:
        zigmon.tv_address(wrong)
        check(False, 'the address %r was taken' % wrong)
    except ValueError:
        pass
check(zigmon.tv_address('http://192.168.1.50:8001/') == '192.168.1.50' and zigmon.tv_address('TV.LAN') == 'tv.lan',
      'tv_address')

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.TV_POLL_S = 0.5
d.TV_BACKOFF_S = (0.3, 1.0)
d.TV_PAIR_WAIT_S = 3.0
d.TV_WS_TIMEOUT_S = 2.0
d.TV_WAKE_S = 6.0
tv = mocktv.FakeTV(WS_PORT, HTTP_PORT, WOL_PORT).start()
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
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        raw = e.read() or b'{}'
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {'error': raw.decode('utf-8', 'replace')[:300]}


ANSWERS = []


def say(path, body=None, session=None):
    code, out = call(path, body, session)
    ANSWERS.append(json.dumps(out))
    return code, out


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def admin_tv(session):
    code, out = say('/api/tv', session=session)
    return next(iter(out.get('tvs') or []), None)


def rt():
    return d._tv_rt_of(TVID)


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')

    # ---- 2. permissions ----------------------------------------------------------------------
    print('permissions')
    for who in (SO, SV, None):
        code, _ = call('/api/tv', session=who)
        check(code == 403, 'GET /api/tv for %s: %s' % (who and who[:4], code))
        code, _ = call('/api/tv', {'action': 'probe', 'address': '127.0.0.1', 'http_port': HTTP_PORT}, session=who)
        check(code == 403, 'probe for %s: %s' % (who and who[:4], code))
    check(tv.connects == [], 'the TV was asked by somebody refused')
    check('/api/tv' in zigmon.ApiServer.ALWAYS_LOCKED if hasattr(zigmon.ApiServer, 'ALWAYS_LOCKED') else True,
          '/api/tv is not always locked')
    check('/api/tv/command' in zigmon.OPERATOR_ROADS, 'the remote is not an operator\'s road')

    # ---- 3. discovery, adding ---------------------------------------------------------------
    print('discovery and adding')
    code, out = say('/api/tv', {'action': 'probe', 'address': '127.0.0.1', 'http_port': HTTP_PORT}, S)
    info = out.get('info') or {}
    check(code == 200 and info.get('name') == 'Samsung Q80 Series (55)' and info.get('model') == 'QE55Q80TATXXH'
          and info.get('mac') == tv.mac and info.get('power') == 'on' and info.get('token_auth') is True,
          'probe: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'probe', 'address': '127.0.0.1', 'http_port': 1}, S)
    check(code == 502 and 'refuses' in out.get('error', ''), 'a probe of nothing: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'probe', 'address': 'not an address'}, S)
    check(code == 400, 'a bad address: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'discover', 'seconds': 0.6}, S)
    check(code == 200 and isinstance(out.get('found'), list), 'discover: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'add', 'address': '127.0.0.1', 'name': 'Living room TV', 'ws_port': WS_PORT,
                                'http_port': HTTP_PORT, 'wol_address': '127.0.0.1', 'wol_port': WOL_PORT}, S)
    TVID = out.get('id') or ''
    check(code == 200 and TVID == 'a4307a5e91c2' and out.get('name') == 'Living room TV', 'add: %s %r' % (code, out))
    DEV = 'tv:' + TVID
    t = admin_tv(S)
    check(t and t['paired'] is False and t['token_set'] is False and t['mac'] == tv.mac and t['model'] == 'QE55Q80TATXXH',
          'the admin view before pairing: %r' % t)
    check((d.store.device(DEV) or {}).get('source') == 'tv', 'the TV is no device of the house: %r' % d.store.device(DEV))
    check(until(lambda: rt().get('power') == 'on', 5), 'its power not polled')
    check(tv.connects == [], 'a websocket opened before pairing: %r' % tv.connects)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(code == 409 and 'not paired' in out.get('error', ''), 'a key before pairing: %s %r' % (code, out))

    # ---- 4. pairing ---------------------------------------------------------------------------
    print('pairing')
    tv.prompt = 'deny'
    code, out = say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(code == 200 and (out.get('pair') or {}).get('state') == 'waiting', 'pair started: %s %r' % (code, out))
    check(until(lambda: (rt().get('pair') or {}).get('state') == 'denied', 6), 'Deny not said: %r' % rt().get('pair'))
    check(not (d.tv_row(TVID) or {}).get('token') and not (d.tv_row(TVID) or {}).get('paired_at'), 'kept after Deny')
    tv.prompt = 'ignore'
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (rt().get('pair') or {}).get('state') == 'timeout', 8), 'nobody answering: %r' % rt().get('pair'))
    tv.prompt = 'allow'
    asked = tv.asked
    code, out = say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(code == 200 and 'Allow' in (out.get('pair') or {}).get('words', ''), 'the Allow words: %r' % out)
    check(until(lambda: (rt().get('pair') or {}).get('state') == 'ok', 6), 'not paired: %r' % rt().get('pair'))
    check(tv.asked == asked + 1, 'the TV did not ask')
    row = d.tv_row(TVID)
    TOKEN = row.get('token') or ''
    check(TOKEN in tv.tokens and row.get('fingerprint') == tv.fingerprint, 'the token and the pin: %r' % {k: row.get(k) for k in ('fingerprint',)})
    check(tv.connects[-1]['name'] == 'ZIGMon', 'the name the TV was told: %r' % tv.connects[-1])
    t = admin_tv(S)
    check(t['token_set'] is True and t['token_hint'] == TOKEN[-2:] and 'token' not in t and t['paired'] is True
          and t['fingerprint'] == tv.fingerprint, 'the admin view: %r' % t)
    check(until(lambda: (admin_tv(S) or {}).get('connected') is True, 5), 'no websocket after pairing')
    check(until(lambda: len((d.tv_row(TVID) or {}).get('apps') or []) == len(mocktv.APPS), 6), 'the apps not read')
    favs = (d.tv_row(TVID) or {}).get('favourites') or []
    check('3201907018807' in favs and '111299001912' in favs, 'the first favourites: %r' % favs)
    check(any('Samsung TV Living room TV paired' in e for e in events()), 'the pairing event: %r' % events()[-3:])
    # paired again: the token goes along, the TV lets it in without asking
    asked = tv.asked
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (rt().get('pair') or {}).get('state') == 'ok', 6), 'paired again')
    check(tv.asked == asked and tv.connects[-1]['token'] == TOKEN, 'the token variant: asked %d, %r' % (tv.asked - asked,
                                                                                                         tv.connects[-1]))

    # ---- 5. control ---------------------------------------------------------------------------
    print('control')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_VOLUP'}, SV)
    check(code == 403, 'a viewer pressing a key: %s' % code)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_VOLUP'}, SO)
    check(code == 200 and out.get('ok'), 'a key: %s %r' % (code, out))
    check(until(lambda: 'KEY_VOLUP' in tv.keys, 3), 'the key not at the TV: %r' % tv.keys)
    check(tv.unmasked == 0, 'a frame sent unmasked')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': 'mute'}, SO)
    check(code == 200 and until(lambda: 'KEY_MUTE' in tv.keys, 3), 'mute: %s %r' % (code, out))
    say('/api/tv/command', {'id': DEV, 'action': 'channel', 'value': 'up'}, SO)
    check(until(lambda: 'KEY_CHUP' in tv.keys, 3), 'channel up')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_RETURN@0.4'}, SO)
    check(code == 200 and until(lambda: ('Press', 'KEY_RETURN') in tv.presses and ('Release', 'KEY_RETURN') in tv.presses, 3),
          'a long press: %s %r' % (code, tv.presses[-3:]))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'VOLUP'}, SO)
    check(code == 409 and 'KEY_' in out.get('error', ''), 'a key that is none: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'text', 'value': 'Příliš žluťoučký'}, SO)
    check(code == 200 and until(lambda: 'Příliš žluťoučký' in tv.texts, 3), 'text: %s %r' % (code, tv.texts))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'netflix'}, SO)
    check(code == 200 and until(lambda: tv.front == '3201907018807', 3), 'an app by its name: %s %r' % (code, out))
    check(tv.launched and tv.launched[-1] == ('ws', '3201907018807', 'DEEP_LINK'), 'ed.apps.launch: %r' % tv.launched)
    check(until(lambda: rt().get('app') == 'Netflix', 4), 'the app in front: %r' % rt().get('app'))
    say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'Internet'}, SO)
    check(until(lambda: tv.launched[-1] == ('ws', 'org.tizen.browser', 'NATIVE_LAUNCH'), 3), 'a native app: %r' % tv.launched)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'Nothing such'}, SO)
    check(code == 409, 'an app that is not there: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'favourites', 'id': TVID, 'favourites': ['111299001912', 'bogus', '3201606009684']}, S)
    check(code == 200 and (d.tv_row(TVID) or {}).get('favourites') == ['111299001912', '3201606009684'],
          'favourites: %s %r' % (code, (d.tv_row(TVID) or {}).get('favourites')))
    dash = d.status()['tv']['tvs'][0]
    check(dash['power'] == 'on' and [f['name'] for f in dash['favourites']] == ['YouTube', 'Spotify - Music and Podcasts']
          and 'host' not in dash and 'token' not in json.dumps(dash).lower().replace('token_', ''), 'the dashboard: %r' % dash)
    check(any(x['value'] == DEV and x['kind'] == 'tv' for x in d.status()['switch_targets']), 'not among the targets')
    # power off, then on over Wake-on-LAN
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'off'}, SO)
    check(code == 200 and until(lambda: tv.power == 'standby', 3), 'power off: %s %r' % (code, out))
    check(until(lambda: rt().get('power') == 'standby', 5), 'standby not seen: %r' % rt().get('power'))
    check(until(lambda: rt().get('ws') is None, 3), 'the websocket kept in standby')
    tv.standby_answers = False
    tv.set_power('off')
    check(until(lambda: rt().get('power') == 'off', 5), 'off not seen: %r' % rt().get('power'))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(code == 409 and 'off' in out.get('error', ''), 'a key while off: %s %r' % (code, out))
    n = len(tv.wol)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'on'}, SO)
    check(code == 200 and 'waking' in out.get('message', ''), 'power on: %s %r' % (code, out))
    check(until(lambda: len(tv.wol) >= n + 3 and all(tv.wol[n:]), 3), 'the magic packets: %r' % tv.wol[n:])
    check(until(lambda: tv.power == 'on', 3) and until(lambda: rt().get('power') == 'on', 6), 'woken: %r' % rt().get('power'))
    check(until(lambda: rt().get('ws') is not None, 6), 'the websocket not opened again after waking')
    d.store.flush(10)
    hist = d.store.keys_for(DEV)
    check('state' in hist or 'power' in hist, 'no history of its power: %r' % hist)
    check(any('Samsung TV Living room TV is in standby' in e for e in events())
          and any('Samsung TV Living room TV is on' in e for e in events()), 'the power events: %r' % events()[-8:])
    check(any('woken over the network' in e for e in events()), 'the wake event')
    # toggle
    say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'toggle'}, SO)
    check(until(lambda: tv.power != 'on', 3), 'toggle off')
    tv.standby_answers = True
    check(until(lambda: rt().get('power') in ('standby', 'off'), 5), 'toggled off seen')
    say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'toggle'}, SO)
    check(until(lambda: tv.power == 'on', 4) and until(lambda: rt().get('power') == 'on', 6), 'toggle on')

    # ---- 6. reconnect, the certificate --------------------------------------------------------
    print('the websocket: reconnect and the certificate')
    check(until(lambda: rt().get('ws') is not None, 6), 'connected')
    before = len(tv.connects)
    tv.drop()
    check(until(lambda: len(tv.connects) > before and rt().get('ws') is not None, 8), 'not connected again after a drop')
    check(tv.asked == asked, 'the TV asked again on a reconnect')
    say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_INFO'}, SO)
    check(until(lambda: 'KEY_INFO' in tv.keys, 3), 'a key after the reconnect')
    tv.drop()
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_GUIDE'}, SO)
    check(code == 200 and until(lambda: 'KEY_GUIDE' in tv.keys, 3), 'a key right after a drop: %s %r' % (code, out))
    old_fp = tv.fingerprint
    tv.new_cert()
    tv.restart_ws()
    check(until(lambda: rt().get('kind') == 'cert', 8), 'another certificate not noticed: %r' % rt())
    check(any('Samsung TV Living room TV: its certificate is not the one paired with' in e for e in events()),
          'the crit event: %r' % events()[-3:])
    with d.store.lock:
        lv = d.store.db.execute("SELECT level FROM events WHERE detail LIKE '%certificate is not the one paired%'").fetchone()
    check(lv and lv[0] == 'crit', 'the certificate event is not crit: %r' % (lv,))
    n_keys, n_conn = len(tv.keys), len(tv.connects)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(code == 409 and 'certificate' in out.get('error', ''), 'a key with another certificate: %s %r' % (code, out))
    time.sleep(1.5)
    check(len(tv.keys) == n_keys and all(not c['token'] or c['token'] != TOKEN for c in tv.connects[n_conn:]),
          'something sent to a TV with another certificate')
    check(sum(1 for e in events() if 'its certificate is not the one paired with' in e) == 1, 'the crit event said more than once')
    check((admin_tv(S) or {}).get('cert_bad') is True and d.status()['tv']['tvs'][0]['cert_bad'] is True, 'cert_bad not shown')
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (rt().get('pair') or {}).get('state') == 'ok', 6), 'paired again after the new certificate')
    row = d.tv_row(TVID)
    check(row.get('fingerprint') == tv.fingerprint != old_fp and rt().get('kind') == '', 'the new pin: %r' % rt().get('kind'))
    say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(until(lambda: 'KEY_HOME' in tv.keys, 3), 'a key after pairing again')
    TOKEN2 = (d.tv_row(TVID) or {}).get('token') or TOKEN

    # ---- 7. rules, scenes, scripts ----------------------------------------------------------
    print('rules, scenes and scripts')
    check(d._valid_target(DEV) == DEV and d._valid_target('tv:000000000000') is None, 'the target checked')
    check(d.target_label(DEV) == 'Living room TV', 'the target\'s name: %r' % d.target_label(DEV))
    code, out = say('/api/scenes', {'scenes': [{'name': 'Film night', 'actions': [
        {'target': DEV, 'do': 'app:YouTube'}, {'target': DEV, 'do': 'key:KEY_VOLDOWN'}]}]}, S)
    check(code == 200, 'a scene with the TV: %s %r' % (code, out))
    sid = (d.scenes() or [{}])[0].get('id')
    tv.front = None
    code, out = say('/api/scene/run', {'id': sid}, SO)
    check(code == 200 and until(lambda: tv.front == '111299001912' and 'KEY_VOLDOWN' in tv.keys, 6),
          'the scene: %s %r %r' % (code, tv.front, tv.keys[-3:]))
    try:
        rules = d._validate_rules([{'device': DEV, 'key': 'state', 'op': '==', 'value': 1, 'plug': DEV, 'do': 'volume:down'}])
        check(rules and rules[0]['do'] == 'volume:down' and rules[0]['plug'] == DEV, 'a rule: %r' % rules)
    except ValueError as e:
        check(False, 'a rule with the TV refused: %s' % e)
    d._fire_spec(DEV, 'key:KEY_MENU', 'rule: the menu test')
    check(until(lambda: 'KEY_MENU' in tv.keys, 4), 'a rule\'s fire')
    out = d.object_call('Living room TV', 'key', 'KEY_TOOLS', 'a script')
    check('Tools' in out and until(lambda: 'KEY_TOOLS' in tv.keys, 3), 'Living room TV.key(): %r' % out)
    try:
        d.object_call('Living room TV', 'launch', 'Spotify', 'a script')
    except ValueError as e:
        check(False, 'launch(): %s' % e)
    check(until(lambda: tv.front == '3201606009684', 3), 'launch() by the start of its name')
    check(d.object_target('Living room TV') == DEV, 'a script\'s target: %r' % d.object_target('Living room TV'))

    # ---- 8. the Stream Deck -------------------------------------------------------------------
    print('the Stream Deck')
    caps = zigmon.Daemon.deck_default_caps()
    check(caps.get('tv') == {'on': False, 'all': False, 'targets': [], 'hold': False}, 'the default tv cap: %r' % caps.get('tv'))
    check('tv' in zigmon.Daemon.DECK_CAP_WORDS, 'no words for the tv cap')
    items = {it['id']: it for it in d.deck_items(fresh=True)}
    it = items.get(DEV) or {}
    check(it.get('cap') == 'tv' and it.get('kind') == 'tv' and it['state']['on'] is True
          and {'key', 'app', 'power', 'volume'} <= set(it.get('actions') or []), 'the TV item: %r' % it)
    XL = {'id': 'C0FFEE00XL09', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}
    inst = lambda c: {'id': 'b1' * 16, 'name': 'DESK', 'decks': [XL], 'caps': c}

    def deck(c, body):
        d._deck_setup()
        d._deck_rates.clear()
        return d.deck_do(inst(c), dict(body, deck=XL['id']))
    hello = d.deck_hello(inst(caps))
    check('tv' in hello['features'], 'the hello does not say tv: %r' % hello['features'])
    cat = {x['id']: x for x in d.deck_catalog(inst(caps), True)['items']}
    check(cat.get(DEV, {}).get('allowed') is False, 'the TV allowed by default (seen, under view): %r' % cat.get(DEV))
    code, out = deck(caps, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 403 and out.get('cap') == 'tv', 'a TV not granted: %s %r' % (code, out))
    noview = dict(caps, view={'on': False, 'all': False, 'targets': []})
    cat = {x['id']: x for x in d.deck_catalog(inst(noview), True)['items']}
    check(DEV not in cat, 'the TV shown without view or tv: %r' % cat.get(DEV))
    try:
        d._deck_clean_caps({'tv': {'on': True, 'all': False, 'targets': ['tv:000000000000']}})
        check(False, 'a TV that is not there granted')
    except ValueError:
        pass
    granted = d._deck_clean_caps({'tv': {'on': True, 'all': False, 'targets': [DEV], 'hold': False}})
    check(granted['tv']['targets'] == [DEV], 'granted by name: %r' % granted['tv'])
    cat = {x['id']: x for x in d.deck_catalog(inst(granted), True)['items']}
    ci = cat.get(DEV) or {}
    check(ci.get('allowed') is True and ci.get('hold') is False and [a['name'] for a in (ci.get('tv') or {}).get('apps', [])][:2]
          == ['YouTube', 'Spotify - Music and Podcasts'], 'the TV in the extended catalogue: %r' % ci)
    plain = {x['id'] for x in d.deck_catalog(inst(granted), False)['items']}
    check(DEV not in plain, 'the TV in the catalogue of an old plugin')
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_DOWN'})
    check(code == 200 and out.get('ok') and until(lambda: 'KEY_DOWN' in tv.keys, 3), 'a deck key: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'rm -rf'})
    check(code == 400, 'a deck key that is none: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'volume', 'value': 'up'})
    check(code == 200 and until(lambda: tv.keys[-1] == 'KEY_VOLUP', 3), 'a deck volume: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'volume', 'value': 'loud'})
    check(code == 400, 'a deck volume that is none: %s' % code)
    code, out = deck(granted, {'id': DEV, 'action': 'app', 'value': '3201907018807'})
    check(code == 200 and until(lambda: tv.front == '3201907018807', 3), 'a deck app: %s %r' % (code, out))
    check(until(lambda: "Stream Deck 'DESK' (XL) Living room TV: Netflix" in events(), 3), 'the deck app event: %r' % events()[-3:])
    held = d._deck_clean_caps({'tv': {'on': True, 'all': True, 'targets': [], 'hold': True}})
    code, out = deck(held, {'id': DEV, 'action': 'power', 'value': 'off'})
    check(code == 409 and out.get('hold') is True, 'the hold: %s %r' % (code, out))
    code, out = deck(held, {'id': DEV, 'action': 'power', 'value': 'off', 'held_ms': 1600})
    check(code == 200 and until(lambda: tv.power != 'on', 3), 'a held power off: %s %r' % (code, out))
    check(until(lambda: d.deck_items(fresh=True) and next(x for x in d.deck_items(fresh=True) if x['id'] == DEV)['state']['on'] is False, 6),
          'the deck state off')
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 409 and out.get('tv') is True, 'a key while off, to the deck: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'power', 'value': 'on'})
    check(code == 200 and until(lambda: tv.power == 'on', 4), 'a deck power on: %s %r' % (code, out))
    check(until(lambda: rt().get('power') == 'on', 6), 'on again, seen')
    code, out = deck(granted, {'id': DEV, 'action': 'toggle'})
    check(code == 200, 'a deck toggle (as a Control key of 1.3.1 sends it): %s %r' % (code, out))
    check(until(lambda: tv.power != 'on', 6), 'the toggle switched it off')

    # ---- 9. Settings: rename, switch off, remove ------------------------------------------------
    print('rename, switch off, remove')
    code, out = say('/api/tv', {'action': 'rename', 'id': TVID, 'name': 'Obývák TV'}, S)
    check(code == 200 and (d.tv_row(TVID) or {}).get('name') == 'Obývák TV', 'rename: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'rename', 'id': TVID, 'name': 'x'}, SO)
    check(code == 403, 'an operator renaming: %s' % code)
    code, out = say('/api/tv', {'action': 'wol', 'id': TVID, 'wol_address': 'nonsense'}, S)
    check(code == 400, 'a WoL address that is none: %s' % code)
    code, out = say('/api/tv', {'action': 'disable', 'id': TVID}, S)
    check(code == 200 and (d.tv_row(TVID) or {}).get('enabled') is False, 'disable: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(code == 409 and 'switched off' in out.get('error', ''), 'a key while switched off: %s %r' % (code, out))
    say('/api/tv', {'action': 'enable', 'id': TVID}, S)

    # ---- 10. nothing secret ---------------------------------------------------------------------
    print('no secret anywhere')
    d.store.flush(10)
    texts = {'the log': '\n'.join(LOG), 'the events': '\n'.join(events()), 'the status': json.dumps(d.status()),
             '/api/tv': json.dumps(call('/api/tv', session=S)[1]), 'the answers': '\n'.join(ANSWERS),
             'the export': json.dumps(d.export_settings(secrets=False)),
             'the deck catalogue': json.dumps(d.deck_catalog(inst(granted), True)),
             'the deck state': json.dumps(d.deck_items(fresh=True))}
    for name, text in texts.items():
        for k in {TOKEN, TOKEN2}:
            check(k and ('"%s"' % k) not in text and ('token=%s' % k) not in text and (': %s' % k) not in text,
                  'the TV\'s token in %s' % name)
    check(not any('token=' in line for line in LOG), 'a websocket address with its token in the log')

    code, out = say('/api/tv', {'action': 'remove', 'id': TVID}, S)
    check(code == 200 and d.tv_row(TVID) is None, 'remove: %s %r' % (code, out))
    check(d.store.device(DEV) is None or d.store.device(DEV).get('removed'), 'its device kept')
    check(not any(x['value'] == DEV for x in d.status()['switch_targets']), 'its target kept')
    check(DEV not in {x['id'] for x in d.deck_items(fresh=True)}, 'its deck item kept')
finally:
    try:
        tv.stop()
    except Exception:                                      # noqa: BLE001
        pass
    try:
        d.store.flush(5)
    except Exception:                                      # noqa: BLE001
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
