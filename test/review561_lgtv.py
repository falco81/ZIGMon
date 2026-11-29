#!/usr/bin/env python3
"""LG TVs (webOS, SSAP over the TV's websocket), against a fake LG TV (test/mocklgtv.py).

  * discovery over SSDP (urn:lge-com:service:webos-second-screen:1, the UPnP description's name and
    model); adding by address (hello: webOS); wss on 3001 first, plain ws on 3000 for an older one;
  * pairing: register with the manifest, the TV's prompt allowed, denied, not answered; a newer
    firmware that refuses the signed manifest asked unsigned; the client-key kept as a secret
    ("set" and its last two), the certificate pinned - another one a crit security event, nothing
    sent until it is paired again; a TV that forgot ZIGMon: "pair it again";
  * control: the remote's keys over the pointer socket the TV names (on its own host only), the
    apps (listLaunchPoints, launch by id or name), the app in front (getForegroundAppInfo,
    subscribed), the volume (up, down, a level, mute - its state into the history), the channel,
    the inputs (listed, switched by id or label), text, a message on the screen (toast: off until
    allowed per TV), power off (system/turnOff) and on (Wake-on-LAN, the MAC read from the TV);
  * the connection opened again after a drop; rules, scenes, scripts (input(), toast()); the
    Stream Deck: the item under cap "tv", its keys and brand, presses; permissions; no secret.

    python3 test/review561_lgtv.py < /dev/null

Ports 20860 (the API), 20861 (the fake's wss), 20862 (its ws), 20863 (its Wake-on-LAN, UDP),
20864 (its SSDP, UDP), 20865 (its UPnP description) and 20866 (nobody: a wss port closed).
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
W = Path(tempfile.mkdtemp(prefix='zigmon-lg-'))
API_PORT, WSS, WS, WOL, SSDP, HTTP, NOBODY = 20860, 20861, 20862, 20863, 20864, 20865, 20866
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


for p in (API_PORT, WSS, WS, HTTP, NOBODY):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)
for p in (WOL, SSDP):
    if not port_free(p, udp=True):
        print('port %d (udp) stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mocklgtv                                             # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

# ---- 1. the small pieces ------------------------------------------------------------------------
print('the small pieces')
V = zigmon.SamsungTVs.tv_valid_do
for given, want in (('volume:30', 'volume:30'), ('volume:101', None), ('input:HDMI_1', 'input:HDMI_1'), ('input:a b', None),
                    ('toast:Washing done', 'toast:Washing done'), ('toast:', None), ('toast:' + 'x' * 201, None),
                    ('toast:bad\x07', None), ('key:KEY_RECENT', 'key:KEY_RECENT')):
    check(V(given) == want, 'tv_valid_do(%r) = %r' % (given, V(given)))
check(zigmon.valid_action('toast:Hello') == 'toast:Hello' and zigmon.valid_action('input:HDMI_2') == 'input:HDMI_2', 'valid_action')
reg = zigmon.lg_register_msg('', signed=True)
check(reg['type'] == 'register' and reg['payload']['pairingType'] == 'PROMPT' and 'signatures' in reg['payload']['manifest']
      and 'client-key' not in reg['payload'], 'the register message, signed')
un = zigmon.lg_register_msg('abc', signed=False)['payload']
check('signatures' not in un['manifest'] and 'CONTROL_POWER' in un['manifest']['permissions'] and un['client-key'] == 'abc'
      and 'WRITE_NOTIFICATION_TOAST' in un['manifest']['permissions'], 'the register message, unsigned')
check([zigmon.lg_power_word(x) for x in ('Active', 'Screen Off', 'Active Standby', 'Suspend', '')] ==
      ['on', 'on', 'standby', 'standby', 'on'], 'the power words')

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.TV_POLL_S = 0.5
d.TV_BACKOFF_S = (0.3, 1.0)
d.TV_PAIR_WAIT_S = 3.0
d.TV_WS_TIMEOUT_S = 2.0
d.TV_WAKE_S = 6.0
d.LG_SSDP_TO = ('127.0.0.1', SSDP)
tv = mocklgtv.FakeLgTV(WSS, WS, WOL, SSDP, HTTP).start()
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
    return next((t for t in out.get('tvs') or [] if t.get('brand') == 'lg'), None)


def rt():
    return d._tv_rt_of(TVID)


def pair_state():
    return (rt().get('pair') or {}).get('state')


def connected():
    return rt().get('ws') is not None and not rt()['ws'].closed


KEYS = []
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')

    # ---- 2. permissions -------------------------------------------------------------------------
    print('permissions')
    for who in (SO, SV, None):
        code, _ = call('/api/tv', {'action': 'probe', 'brand': 'lg', 'address': '127.0.0.1', 'port': WSS}, session=who)
        check(code == 403, 'probe for %s: %s' % (who and who[:4], code))
    check(tv.connects == [], 'the TV was asked by somebody refused')

    # ---- 3. discovery, adding -------------------------------------------------------------------
    print('discovery and adding')
    code, out = say('/api/tv', {'action': 'discover', 'brand': 'lg', 'seconds': 0.8}, S)
    f = (out.get('found') or [{}])[0]
    check(code == 200 and f.get('name') == 'LG OLED55C3' and f.get('model') == 'OLED55C34LA' and f.get('brand') == 'lg',
          'discover: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'probe', 'brand': 'lg', 'address': '127.0.0.1', 'port': NOBODY, 'plain_port': NOBODY}, S)
    check(code == 502 and 'does not answer as an LG TV' in out.get('error', ''), 'nobody there: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'probe', 'brand': 'lg', 'address': '127.0.0.1', 'port': WSS, 'plain_port': WS}, S)
    check(code == 200 and out['info']['os'] == 'webOS 4.1.0' and out['info']['secure'] is True, 'probe: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'add', 'brand': 'lg', 'address': '127.0.0.1', 'port': WSS, 'plain_port': WS,
                                'wol_port': WOL, 'wol_address': '127.0.0.1', 'name': 'Bedroom LG'}, S)
    TVID = out.get('id') or ''
    DEV = 'tv:' + TVID
    t = admin_tv(S) or {}
    check(code == 200 and t.get('brand') == 'lg' and t.get('secure') is True and t.get('lg_ports') == [WSS, WS]
          and t.get('paired') is False and t.get('toast') is False and 'KEY_RECENT' in t.get('keys', []) and t['caps']['inputs'],
          'added: %s %r' % (code, t))
    check((d.store.device(DEV) or {}).get('vendor') == 'LG', 'the device of the house')

    # ---- 4. pairing -----------------------------------------------------------------------------
    print('pairing')
    tv.prompt = 'deny'
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'denied', 5) and tv.asked == 1, 'denied: %r' % rt().get('pair'))
    tv.prompt = 'ignore'
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (rt().get('pair') or {}).get('asked') is True, 3), 'the prompt seen while waiting')
    check(until(lambda: pair_state() == 'timeout', 6), 'not answered: %r' % rt().get('pair'))
    tv.prompt = 'allow'
    tv.reject_signed = True
    code, out = say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(code == 200 and until(lambda: pair_state() == 'ok', 6), 'allowed: %r' % rt().get('pair'))
    check([r['signed'] for r in tv.registers[-2:]] == [True, False], 'the signed manifest refused, unsigned asked: %r' % tv.registers[-2:])
    row = d.tv_row(TVID)
    KEY = row.get('token') or ''
    KEYS.append(KEY)
    check(KEY in tv.keys and row.get('fingerprint') == tv.fingerprint and row.get('unsigned') is True and row.get('secure') is True,
          'the client-key and the certificate kept: %r' % {k: row.get(k) for k in ('fingerprint', 'unsigned', 'secure')})
    t = admin_tv(S) or {}
    check(t.get('token_set') and t.get('token_hint') == KEY[-2:] and 'token' not in t, 'the client-key shown as set and two')
    check(any('LG TV Bedroom LG paired' in e and 'its certificate pinned' in e for e in events()), 'the paired event')
    check(until(connected, 3), 'connected')
    check(until(lambda: d.tv_row(TVID).get('mac') == tv.mac and d.tv_row(TVID).get('model') == 'OLED55C34LA', 4),
          'the MAC and the model read from the TV: %r' % {k: d.tv_row(TVID).get(k) for k in ('mac', 'model')})
    check(until(lambda: len(d.tv_row(TVID).get('apps') or []) == 8 and len(d.tv_row(TVID).get('inputs') or []) == 3, 6),
          'the apps and the inputs read')
    favs = d.tv_row(TVID)['favourites']
    check(favs[:3] == ['netflix', 'youtube.leanback.v4', 'amazon'], 'the first favourites: %r' % favs)
    check(until(lambda: rt().get('power') == 'on' and rt().get('app') == 'Live TV' and rt().get('volume') == 12, 4),
          'the power, the app in front and the volume: %r' % {k: rt().get(k) for k in ('power', 'app', 'volume')})

    # ---- 5. control -----------------------------------------------------------------------------
    print('control')
    for key, button in (('KEY_UP', 'UP'), ('KEY_ENTER', 'ENTER'), ('KEY_RETURN', 'BACK'), ('KEY_HOME', 'HOME'), ('KEY_5', '5'),
                        ('KEY_RED', 'RED'), ('KEY_SOURCE', 'INPUT_HUB'), ('KEY_PLAYPAUSE', 'PLAY')):
        code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': key}, SO)
        check(code == 200 and until(lambda: tv.buttons and tv.buttons[-1] == button, 3), '%s: %s %r %r' % (key, code, out, tv.buttons[-1:]))
    n = len(tv.buttons)
    say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_DOWN@1'}, SO)
    check(until(lambda: tv.buttons[n:].count('DOWN') >= 3, 3), 'a held key repeats: %r' % tv.buttons[n:])
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_APP_SWITCHER'}, SO)
    check(code == 409 and 'no KEY_APP_SWITCHER' in out.get('error', ''), 'a key it has not: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': 'up'}, SO)
    check(code == 200 and until(lambda: rt().get('volume') == 13, 3), 'volume up, pushed back: %r' % rt().get('volume'))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': '25'}, SO)
    check(code == 200 and tv.volume == 25 and until(lambda: rt().get('volume') == 25, 3), 'a volume level: %s %r' % (code, out))
    say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': 'mute'}, SO)
    check(until(lambda: rt().get('muted') is True, 3) and tv.muted, 'muted')
    say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': 'mute'}, SO)
    check(until(lambda: rt().get('muted') is False, 3), 'the sound on again')
    entry = d.live.get(DEV) or {}
    check((entry.get('payload') or {}).get('volume') == 25, 'the volume in the house\'s state: %r' % entry.get('payload'))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'channel', 'value': 'up'}, SO)
    check(code == 200 and tv.buttons[-1] == 'tv/channelUp', 'channel up: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'YouTube'}, SO)
    check(code == 200 and tv.launched[-1] == 'youtube.leanback.v4' and until(lambda: rt().get('app') == 'YouTube', 3),
          'an app by its name, the app in front pushed: %s %r' % (code, rt().get('app')))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'cz.o2.tv'}, SO)
    check(code == 200 and tv.launched[-1] == 'cz.o2.tv', 'an app by its id')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'input', 'value': 'PlayStation'}, SO)
    check(code == 200 and tv.inputs_set[-1] == 'HDMI_2', 'an input by its label: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'input', 'value': 'HDMI_3'}, SO)
    check(code == 200 and tv.inputs_set[-1] == 'HDMI_3', 'an input by its id')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'text', 'value': 'Příliš žluťoučký'}, SO)
    check(code == 200 and tv.texts[-1] == 'Příliš žluťoučký', 'text: %s %r' % (code, out))
    # the message on the screen: off until an administrator allows it
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'toast', 'value': 'Somebody is at the door'}, SO)
    check(code == 409 and 'switched off' in out.get('error', '') and not tv.toasts, 'a message while not allowed: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'toast_opt', 'id': TVID, 'on': True}, SO)
    check(code == 403, 'an operator allowing messages: %s' % code)
    code, out = say('/api/tv', {'action': 'toast_opt', 'id': TVID, 'on': True}, S)
    check(code == 200 and (admin_tv(S) or {}).get('toast') is True, 'messages allowed: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'toast', 'value': 'Somebody is at the door'}, SO)
    check(code == 200 and tv.toasts == ['Somebody is at the door'], 'a message: %s %r' % (code, out))
    # the power
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'off'}, SO)
    check(code == 200 and 'system/turnOff' in tv.requests and until(lambda: rt().get('power') in ('off', 'standby'), 4),
          'turned off: %s %r' % (code, rt().get('power')))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_UP'}, SO)
    check(code == 409, 'a key while off: %s' % code)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'on'}, SO)
    check(code == 200 and until(lambda: tv.wol and tv.power == 'on', 4), 'Wake-on-LAN: %s %r %r' % (code, out, tv.wol))
    check(until(lambda: rt().get('power') == 'on' and connected(), 8), 'on and connected again')
    check(any('Bedroom LG: woken over the network' in e for e in events()), 'the wake event')

    # ---- 6. the connection ----------------------------------------------------------------------
    print('the connection: reconnect, the certificate, forgotten')
    n_conn = len(tv.connects)
    tv.drop()
    check(until(lambda: len(tv.connects) > n_conn and connected(), 6), 'connected again after a drop')
    say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_LEFT'}, SO)
    check(until(lambda: tv.buttons[-1] == 'LEFT', 3), 'a key after the drop (a new pointer socket)')
    old_fp = tv.fingerprint
    tv.new_cert()
    tv.restart()
    check(until(lambda: rt().get('kind') == 'cert', 8), 'another certificate not noticed: %r' % rt().get('kind'))
    until(lambda: any('certificate is not the one paired' in e for e in events()), 4)
    with d.store.lock:
        lv = d.store.db.execute("SELECT level FROM events WHERE detail LIKE '%LG TV Bedroom LG: its certificate is not the one%'").fetchall()
    check(len(lv) == 1 and lv[0][0] == 'crit', 'the crit event, once: %r' % lv)
    n_b = len(tv.buttons)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(code == 409 and 'certificate' in out.get('error', ''), 'a key with another certificate: %s %r' % (code, out))
    time.sleep(1.0)
    check(len(tv.buttons) == n_b, 'something sent to a TV with another certificate')
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'ok', 6), 'paired again')
    check(d.tv_row(TVID).get('fingerprint') == tv.fingerprint != old_fp and rt().get('kind') == '', 'the new certificate pinned')
    KEYS.append(d.tv_row(TVID).get('token') or '')
    tv.keys.clear()
    tv.drop()
    check(until(lambda: rt().get('kind') == 'denied', 6), 'forgotten by the TV: %r' % rt().get('error'))
    check('Pair it again' in (rt().get('error') or ''), 'said to pair again: %r' % rt().get('error'))
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'ok' and connected(), 6), 'paired a third time')
    KEYS.append(d.tv_row(TVID).get('token') or '')

    # ---- 7. rules, scenes, scripts -----------------------------------------------------------
    print('rules, scenes and scripts')
    check(d._valid_target(DEV) == DEV and d.target_label(DEV) == 'Bedroom LG', 'the target')
    tgt = next((x for x in d.status()['switch_targets'] if x['value'] == DEV), {})
    check(tgt['tv']['brand'] == 'lg' and tgt['tv']['toast'] is True and len(tgt['tv']['inputs']) == 3, 'the editors\' target: %r' % tgt['tv'])
    code, out = say('/api/scenes', {'scenes': [{'name': 'Console', 'actions': [
        {'target': DEV, 'do': 'input:HDMI_2'}, {'target': DEV, 'do': 'volume:18'}, {'target': DEV, 'do': 'toast:Have fun'}]}]}, S)
    check(code == 200, 'a scene with the LG: %s %r' % (code, out))
    sid = (d.scenes() or [{}])[0].get('id')
    code, out = say('/api/scene/run', {'id': sid}, SO)
    check(code == 200 and until(lambda: tv.inputs_set[-1] == 'HDMI_2' and tv.volume == 18 and tv.toasts[-1] == 'Have fun', 6),
          'the scene ran: %r %r %r' % (tv.inputs_set[-1:], tv.volume, tv.toasts[-1:]))
    rules = d._validate_rules([{'device': DEV, 'key': 'state', 'op': '==', 'value': 1, 'plug': DEV, 'do': 'toast:The washing is done'}])
    check(rules and rules[0]['do'] == 'toast:The washing is done', 'a rule that shows a message: %r' % rules)
    d._fire_spec(DEV, 'toast:The washing is done', 'rule: washing')
    check(until(lambda: tv.toasts[-1] == 'The washing is done', 4), 'the rule\'s message shown')
    out = d.object_call('Bedroom LG', 'input', 'HDMI_1', 'a script')
    check(until(lambda: tv.inputs_set[-1] == 'HDMI_1', 3), 'a script\'s input(): %r' % out)
    d.object_call('Bedroom LG', 'toast', 'From a script', 'a script')
    check(until(lambda: tv.toasts[-1] == 'From a script', 3), 'a script\'s toast()')
    d.object_call('Bedroom LG', 'volume', '40', 'a script')
    check(until(lambda: tv.volume == 40, 3), 'a script\'s volume(40)')
    say('/api/tv', {'action': 'toast_opt', 'id': TVID, 'on': False}, S)
    n_t = len(tv.toasts)
    d._fire_spec(DEV, 'toast:Not now', 'rule: off')
    time.sleep(0.8)
    check(len(tv.toasts) == n_t, 'a message shown while switched off again')

    # ---- 8. the Stream Deck -----------------------------------------------------------------
    print('the Stream Deck')
    XL = {'id': 'C0FFEE00XL09', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}
    inst = lambda c: {'id': 'b1' * 16, 'name': 'DESK', 'decks': [XL], 'caps': c}

    def deck(c, body):
        d._deck_setup()
        d._deck_rates.clear()
        return d.deck_do(inst(c), dict(body, deck=XL['id']))
    code, out = deck(zigmon.Daemon.deck_default_caps(), {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 403 and out.get('cap') == 'tv', 'not granted: %s' % code)
    granted = d._deck_clean_caps({'tv': {'on': True, 'all': False, 'targets': [DEV], 'hold': False}})
    ci = {x['id']: x for x in d.deck_catalog(inst(granted), True)['items']}.get(DEV) or {}
    check(ci.get('allowed') is True and ci['tv']['brand'] == 'lg' and 'KEY_RED' in ci['tv']['keys'] and 'KEY_MUTE' in ci['tv']['keys'],
          'the LG in the extended catalogue: %r' % ci.get('tv'))
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_RIGHT'})
    check(code == 200 and until(lambda: tv.buttons[-1] == 'RIGHT', 3), 'a deck key: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'volume', 'value': 'down'})
    check(code == 200 and until(lambda: tv.volume == 39, 3), 'a deck volume: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_MUTE'})
    check(code == 200 and until(lambda: tv.buttons[-1] == 'MUTE', 3), 'a deck dial push: mute')
    code, out = deck(granted, {'id': DEV, 'action': 'app', 'value': 'netflix'})
    check(code == 200 and tv.launched[-1] == 'netflix', 'a deck app: %s %r' % (code, out))

    # ---- 9. an older webOS: plain ws -----------------------------------------------------------
    print('an older webOS: plain ws')
    say('/api/tv', {'action': 'remove', 'id': TVID}, S)
    code, out = say('/api/tv', {'action': 'add', 'brand': 'lg', 'address': '127.0.0.1', 'port': NOBODY, 'plain_port': WS,
                                'wol_port': WOL, 'wol_address': '127.0.0.1'}, S)
    TVID = out.get('id') or ''
    DEV = 'tv:' + TVID
    t = admin_tv(S) or {}
    check(code == 200 and t.get('secure') is False, 'added over plain ws: %s %r' % (code, t))
    tv.reject_signed = False
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'ok' and connected(), 6), 'paired over ws: %r' % rt().get('pair'))
    row = d.tv_row(TVID)
    check(row.get('secure') is False and not row.get('fingerprint') and tv.connects[-1]['secure'] is False, 'no certificate over ws')
    check(any('over plain ws' in e for e in events()), 'the plain ws said in the event')
    KEYS.append(row.get('token') or '')
    say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_UP'}, SO)
    check(until(lambda: tv.buttons[-1] == 'UP', 3), 'a key over ws (its pointer socket ws too)')

    # ---- 10. nothing secret -------------------------------------------------------------------
    print('no secret anywhere')
    d.store.flush(10)
    texts = {'the log': '\n'.join(LOG), 'the events': '\n'.join(events()), 'the status': json.dumps(d.status()),
             '/api/tv': json.dumps(call('/api/tv', session=S)[1]), 'the answers': '\n'.join(ANSWERS),
             'the export': json.dumps(d.export_settings(secrets=False)),
             'the deck catalogue': json.dumps(d.deck_catalog(inst(granted), True)),
             'the deck state': json.dumps(d.deck_items(fresh=True))}
    for name, text in texts.items():
        for k in KEYS:
            check(k and k not in text, 'the LG\'s client-key in %s' % name)
    check(not any('client-key' in line and ':' in line.split('client-key', 1)[1][:3] for line in LOG), 'a client-key said in the log')
    code, out = say('/api/tv', {'action': 'remove', 'id': TVID}, S)
    check(code == 200 and any('LG TV' in e and 'its client-key forgotten' in e for e in events()), 'remove')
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
