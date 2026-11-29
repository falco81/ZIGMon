#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md section 19 - a gateway as a Bluetooth LE remote (module blehid) - against a fake
gateway (test/mockesp_blehid.py) and a fake Samsung TV (test/mocktv.py).

  * the entities: one `remote` per paired host (its key names kept), the pairing switch; a host is a device of the house;
  * a TV linked to a host: "network" (the link kept, not used), "ble" (keys, the volume, the channel, the power key and
    text over the gateway; an app still over the network; the power key only when the TV is not so already), "fallback"
    (the network first; a key the TV did not take - in standby, not reachable - over Bluetooth, said as such); a host
    that is not connected said in words; a host that is gone, or linked twice, refused; the link shown in Settings and
    on the dashboard;
  * remote:<gateway>:<host>: a target of rules, scenes and scripts (valid, said, fired), offered to the editors with its
    keys; the gateway's own entity no longer offered as an esp: target;
  * the Stream Deck: a host that is not a TV's an item under cap "tv" (its keys the HID key set's), off until granted;
    a linked TV's item usable while its host is, with the Bluetooth keys; presses; values checked;
  * permissions: linking is an administrator's (an operator, a viewer refused).

    python3 test/review563_blehid.py < /dev/null

Ports 21910 (the API), 21911 (the fake gateway), 21912 (the TV's wss), 21913 (its http), 21914 (its Wake-on-LAN, UDP).
Every name and address here is made up.
"""
import json
import socket
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-blehid-'))
API_PORT, GW_PORT, WS_PORT, HTTP_PORT, WOL_PORT = 21910, 21911, 21912, 21913, 21914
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


for p in (API_PORT, GW_PORT, WS_PORT, HTTP_PORT):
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
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

# ---- the small pieces -----------------------------------------------------------------------------------------
print('the small pieces')
R = zigmon.BleRemotes
check(R.remote_split('remote:c0ffee654321:6a1f20') == ('c0ffee654321', '6a1f20'), 'remote_split')
for wrong in ('remote:c0ffee654321', 'remote:xyz:6a1f20', 'remote:c0ffee654321:6A1F20', 'tv:c0ffee654321', 'remote:c0ffee654321:a b'):
    check(R.remote_split(wrong) is None, 'remote_split(%r) taken' % wrong)
for do, want in (('key:KEY_VOLUP', ('key', {'key': 'volup'})), ('key:KEY_ENTER', ('key', {'key': 'ok'})),
                 ('key:KEY_RETURN', ('key', {'key': 'back'})), ('key:KEY_HOME', ('key', {'key': 'home'})),
                 ('key:up', ('key', {'key': 'up'})), ('key:KEY_7', ('key', {'key': '7'})),
                 ('key:KEY_UP@1.5', ('key', {'key': 'up', 'mode': 'hold', 'ms': 1500})),
                 ('volume:mute', ('key', {'key': 'mute'})), ('channel:down', ('key', {'key': 'chdown'})),
                 ('power:toggle', ('key', {'key': 'power'})), ('media:playpause', ('media', {'key': 'playpause'})),
                 ('text:Hello, world!', ('text', {'text': 'Hello, world!'}))):
    a, args, _w = R.remote_command_of(do, mockesp_blehid.KEYS)
    check((a, args) == want, 'remote_command_of(%r) = %r' % (do, (a, args)))
for do, word in (('key:KEY_SOURCE', 'no key'), ('key:KEY_UP@99', '0.2 to 10'), ('app:Netflix', 'apps'), ('input:HDMI_1', 'inputs'),
                 ('text:café', 'ASCII'), ('text:', '1 to 200'), ('volume:loud', 'takes key')):
    a, _args, w = R.remote_command_of(do, mockesp_blehid.KEYS)
    check(a is None and word in w, 'remote_command_of(%r) refused: %r' % (do, w))
check(R.remote_do_text('on') == 'power:on' and R.remote_do_text('key', 'KEY_UP') == 'key:KEY_UP'
      and R.remote_do_text('text', ' a b ') == 'text: a b ', 'remote_do_text')
check(set(zigmon.TV_BLE_KEYS.values()) <= set(mockesp_blehid.KEYS), 'a TV key maps to no HID key: %r'
      % sorted(set(zigmon.TV_BLE_KEYS.values()) - set(mockesp_blehid.KEYS)))
ent = zigmon.esp_clean_entity('blehid', {'id': 'blehid.6a1f20', 'type': 'remote', 'name': 'TV', 'actions': ['key', 'text'],
                                         'keys': ['up', 'Bad Key', 'volup', 7]})
check(ent and ent['type'] == 'remote' and ent['keys'] == ['up', 'volup'] and ent['actions'] == ['key', 'text'],
      'esp_clean_entity of a remote: %r' % ent)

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
        raw = e.read() or b'{}'
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {'error': raw.decode('utf-8', 'replace')[:300]}


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def sent_since(n):
    return gw.sent[n:]


def admin_tv(session):
    code, out = call('/api/tv', session=session)
    return out


TV_HOST, PC_HOST = '6a1f20', 'c3d901'
REM_PC = 'remote:%s:%s' % (GW_ID, PC_HOST)
REM_TV = 'remote:%s:%s' % (GW_ID, TV_HOST)

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')

    # ---- the gateway and its hosts --------------------------------------------------------------------------
    print('the gateway and its hosts')
    gw.new_code()
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.code[0],
                                  'fingerprint': gw.fingerprint, 'confirmed': True}, S)
    check(code == 200, 'pairing the gateway: %s %r' % (code, out))
    check(until(lambda: (d._esp_rt_of(GW_ID).get('online') is True), 8), 'the gateway not online')
    call('/api/esp', {'action': 'detect', 'id': GW_ID}, S)
    hosts = until(lambda: d.remote_hosts() if len(d.remote_hosts()) == 2 else None, 8) or []
    check(len(hosts) == 2, 'the hosts: %r' % hosts)
    byh = {h['host']: h for h in hosts}
    check(byh.get(TV_HOST, {}).get('name') == 'Living room TV' and byh[TV_HOST].get('connected') is True
          and byh.get(PC_HOST, {}).get('connected') is False, 'host states: %r' % hosts)
    check('volup' in byh.get(TV_HOST, {}).get('keys', []), 'the key names kept: %r' % byh.get(TV_HOST))
    devs = {e['id']: e for e in d.status()['esp']['entities']}
    check(devs.get('esp:%s:blehid.%s' % (GW_ID, TV_HOST), {}).get('type') == 'remote', 'the host as a device: %r'
          % devs.get('esp:%s:blehid.%s' % (GW_ID, TV_HOST)))
    targets = d.status()['switch_targets']
    check(not any(t['value'].startswith('esp:%s:blehid.6' % GW_ID) for t in d.esp_targets()), 'a host still an esp: target')
    rt_ = {t['value']: t for t in d.remote_targets()}
    check(set(rt_) == {REM_PC, REM_TV} and rt_[REM_PC]['kind'] == 'remote' and 'KEY_VOLUP' in rt_[REM_PC]['tv']['keys']
          and 'KEY_SOURCE' not in rt_[REM_PC]['tv']['keys'], 'the remote targets: %r' % rt_)
    check(any(t.get('value') == REM_PC and t.get('kind') == 'remote' for t in targets), 'remote: offered to the editors')

    # ---- remote: targets -----------------------------------------------------------------------------------
    print('remote: targets')
    check(d._valid_target(REM_PC) == REM_PC and d._valid_target('remote:%s:ffffff' % GW_ID) is None
          and d._valid_target('remote:000000000000:%s' % PC_HOST) is None, 'valid targets')
    check('Office PC' in d._target_label(REM_PC) and 'gone' in d._target_label('remote:%s:ffffff' % GW_ID), 'the label')
    gw.connected = PC_HOST
    gw.hid_push()
    check(until(lambda: d.remote_host(GW_ID, PC_HOST)['connected'], 6), 'the PC connected')
    n = len(gw.sent)
    d._fire_spec(REM_PC, 'key:KEY_VOLUP', 'a rule')
    check(until(lambda: ('blehid.' + PC_HOST, 'key', {'key': 'volup'}) in sent_since(n), 5), 'fired: %r' % sent_since(n))
    ok, words = d.remote_send(GW_ID, PC_HOST, 'text:hello there', 'a script')
    check(ok and ('blehid.' + PC_HOST, 'text', {'text': 'hello there'}) in gw.sent and 'Bluetooth' in words, 'text: %s %r' % (ok, words))
    ok, words = d.remote_send(GW_ID, PC_HOST, 'app:Netflix', 'a script')
    check(not ok and 'not apps' in words, 'an app over Bluetooth: %r' % words)
    ok, words = d.remote_send(GW_ID, TV_HOST, 'key:KEY_HOME', 'a script')
    check(not ok and 'another host is connected' in words, 'a host not connected: %s %r' % (ok, words))
    check(any('was not sent over Bluetooth' in e for e in events()), 'the warning event: %r' % events()[-3:])
    gw.connected = TV_HOST
    gw.hid_push()
    check(until(lambda: d.remote_host(GW_ID, TV_HOST)['connected'], 6), 'the TV host connected again')

    # ---- a TV linked to its host ------------------------------------------------------------------------------
    print('a TV linked to its host')
    code, out = call('/api/tv', {'action': 'add', 'address': '127.0.0.1', 'name': 'Living room TV', 'ws_port': WS_PORT,
                                 'http_port': HTTP_PORT, 'wol_address': '127.0.0.1', 'wol_port': WOL_PORT}, S)
    TVID = out.get('id') or ''
    check(code == 200 and TVID, 'the TV added: %s %r' % (code, out))
    tv.prompt = 'allow'
    call('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (d._tv_rt_of(TVID).get('pair') or {}).get('state') == 'ok', 8), 'the TV paired')
    check(until(lambda: d._tv_rt_of(TVID).get('power') == 'on', 6), 'its power read')
    DEV = 'tv:' + TVID
    # permissions: an administrator's
    for who in (SO, SV):
        code, _ = call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'ble'}, who)
        check(code == 403, 'linking by a non-administrator: %s' % code)
    code, out = call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': 'ffffff', 'via': 'ble'}, S)
    check(code == 400 and 'no such Bluetooth host' in out.get('error', ''), 'a host that is not there: %s %r' % (code, out))
    code, out = call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'sideways'}, S)
    check(code == 400, 'a via that is none: %s %r' % (code, out))
    code, out = call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'network'}, S)
    check(code == 200 and 'over the network' in out.get('message', ''), 'linked, via network: %s %r' % (code, out))
    view = admin_tv(S)
    t = next(iter(view.get('tvs') or []), {})
    check((t.get('ble') or {}).get('host') == TV_HOST and t['ble'].get('connected') is True and t['ble'].get('via') == 'network'
          and t['ble'].get('name') == 'Living room TV', 'the link in Settings: %r' % t.get('ble'))
    check(any(h['host'] == TV_HOST and h.get('tv') == 'Living room TV' for h in view.get('ble_hosts') or []),
          'the hosts in Settings: %r' % view.get('ble_hosts'))
    # network: the TV's own way, the gateway untouched
    n, k = len(gw.sent), len(tv.keys)
    ok, words = d.tv_command(TVID, 'key', 'a test', value='KEY_VOLUP')
    check(ok and until(lambda: len(tv.keys) > k, 3) and sent_since(n) == [], 'via network: %s %r %r' % (ok, words, sent_since(n)))
    # ble: keys, volume, channel, text over the gateway; an app over the network
    call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'ble'}, S)
    n, k = len(gw.sent), len(tv.keys)
    for do, value, want in (('key', 'KEY_UP', {'key': 'up'}), ('volume', 'down', {'key': 'voldown'}),
                            ('channel', 'up', {'key': 'chup'}), ('key', 'KEY_ENTER@1', {'key': 'ok', 'mode': 'hold', 'ms': 1000})):
        ok, words = d.tv_command(TVID, do, 'a test', value=value)
        check(ok and 'Bluetooth' in words and ('blehid.' + TV_HOST, 'key', want) in gw.sent, 'via ble %s %s: %s %r' % (do, value, ok, words))
    ok, words = d.tv_command(TVID, 'text', 'a test', value='news')
    check(ok and ('blehid.' + TV_HOST, 'text', {'text': 'news'}) in gw.sent, 'text via ble: %r' % words)
    time.sleep(0.4)
    check(len(tv.keys) == k, 'a key went over the network too: %r' % tv.keys[k:])
    ok, words = d.tv_command(TVID, 'power', 'a test', value='on')
    check(ok and 'already on' in words and not any(a == 'key' and x.get('key') == 'power' for _e, a, x in sent_since(n)),
          'power on while on, via ble: %s %r' % (ok, words))
    ok, words = d.tv_command(TVID, 'app', 'a test', value='3201907018807')
    check(ok and until(lambda: tv.front == '3201907018807', 3), 'an app via ble goes over the network: %s %r' % (ok, words))
    # not connected: in words
    gw.connected = None
    gw.hid_push()
    ok, words = d.tv_command(TVID, 'key', 'a test', value='KEY_HOME')
    check(not ok and 'not connected' in words, 'a key while the host is away: %s %r' % (ok, words))
    gw.connected = TV_HOST
    gw.hid_push()
    until(lambda: d.remote_host(GW_ID, TV_HOST)['connected'], 6)
    # fallback: the network first; in standby a key goes over Bluetooth
    call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'fallback'}, S)
    n, k = len(gw.sent), len(tv.keys)
    ok, words = d.tv_command(TVID, 'key', 'a test', value='KEY_MUTE')
    check(ok and until(lambda: len(tv.keys) > k, 3) and sent_since(n) == [], 'fallback, the TV on: %s %r %r' % (ok, words, sent_since(n)))
    tv.set_power('standby')
    check(until(lambda: d._tv_rt_of(TVID).get('power') == 'standby', 6), 'the TV in standby')
    n = len(gw.sent)
    ok, words = d.tv_command(TVID, 'key', 'a test', value='KEY_HOME')
    check(ok and 'Bluetooth' in words and 'network did not take it' in words and ('blehid.' + TV_HOST, 'key', {'key': 'home'}) in gw.sent,
          'fallback in standby: %s %r' % (ok, words))
    ok, words = d.tv_command(TVID, 'power', 'a test', value='off')
    check(ok and 'already' in words, 'power off while in standby: %s %r' % (ok, words))
    gw.refuse = (409, 'busy: keys are still being sent')
    ok, words = d.tv_command(TVID, 'key', 'a test', value='KEY_HOME')
    check(not ok and 'over Bluetooth' in words and 'busy' in words, 'both ways refused: %s %r' % (ok, words))
    gw.refuse = None
    tv.set_power('on')
    check(until(lambda: d._tv_rt_of(TVID).get('power') == 'on', 8), 'the TV on again')
    # rules, scenes, scripts: tv: keeps working, over the way chosen
    call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': GW_ID, 'host': TV_HOST, 'via': 'ble'}, S)
    n = len(gw.sent)
    d._fire_spec(DEV, 'volume:up', 'a rule')
    check(until(lambda: ('blehid.' + TV_HOST, 'key', {'key': 'volup'}) in sent_since(n), 5), 'a rule\'s tv: over Bluetooth: %r' % sent_since(n))
    check(zigmon.valid_action('key:KEY_VOLUP') == 'key:KEY_VOLUP', 'valid_action')
    # one host, one TV
    d._tv_put(d.tv_rows() + [dict(d.tv_row(TVID), id='0123456789ab', name='Bedroom TV', ble=None)])
    code, out = call('/api/tv', {'action': 'ble', 'id': '0123456789ab', 'gw': GW_ID, 'host': TV_HOST, 'via': 'ble'}, S)
    check(code == 400 and 'linked to that host already' in out.get('error', ''), 'two TVs on one host: %s %r' % (code, out))
    d._tv_put([r for r in d.tv_rows() if r['id'] != '0123456789ab'])
    check(any('keys over the gateway' in e for e in events()), 'the link event: %r' % events()[-4:])
    dash = next((x for x in d.tv_dashboard()['tvs'] if x['id'] == TVID), {})
    check((dash.get('ble') or {}).get('via') == 'ble', 'the dashboard\'s TV: %r' % dash.get('ble'))

    # ---- the Stream Deck ---------------------------------------------------------------------------------------
    print('the Stream Deck')
    items = {it['id']: it for it in d.deck_items(fresh=True)}
    check(REM_PC in items and REM_TV not in items, 'the items: the PC a remote item, the linked host not: %r'
          % sorted(i for i in items if i.startswith('remote:')))
    pc = items.get(REM_PC) or {}
    check(pc.get('cap') == 'tv' and pc.get('kind') == 'tv' and '_tv' in pc and 'KEY_VOLUP' in pc['_tv']['keys']
          and 'KEY_UP' in pc['_tv']['keys'] and pc['_tv']['apps'] == [], 'the remote item: %r' % pc)
    check(not any(i.startswith('esp:%s:blehid.6' % GW_ID) or i.startswith('esp:%s:blehid.c' % GW_ID) for i in items),
          'a host as an esp item too')
    tvit = items.get(DEV) or {}
    check(tvit.get('state', {}).get('attrs', {}).get('bluetooth') is True and 'KEY_UP' in tvit['_tv']['keys'], 'the TV item: %r'
          % tvit.get('state'))
    caps = zigmon.Daemon.deck_default_caps()
    XL = {'id': 'C0FFEE00XL09', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}

    def inst(c):
        return {'id': 'b1' * 16, 'name': 'DESK', 'decks': [XL], 'caps': c}

    def deck(c, body):
        d._deck_setup()
        d._deck_rates.clear()
        return d.deck_do(inst(c), dict(body, deck=XL['id']))
    cat = {x['id']: x for x in d.deck_catalog(inst(caps), True)['items']}
    check(cat.get(REM_PC, {}).get('allowed') is False, 'a remote item allowed before it is granted: %r' % cat.get(REM_PC))
    code, out = deck(caps, {'id': REM_PC, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 403 and out.get('cap') == 'tv', 'a press before the grant: %s %r' % (code, out))
    try:
        d._deck_clean_caps({'tv': {'on': True, 'all': False, 'targets': ['remote:%s:ffffff' % GW_ID]}})
        check(False, 'a remote that is not there granted')
    except ValueError:
        pass
    granted = d._deck_clean_caps({'tv': {'on': True, 'all': False, 'targets': [REM_PC, DEV], 'hold': False}})
    cat = {x['id']: x for x in d.deck_catalog(inst(granted), True)['items']}
    ci = cat.get(REM_PC) or {}
    check(ci.get('allowed') is True and DEV in cat and 'KEY_VOLUP' in ((ci.get('tv') or {}).get('keys') or []),
          'granted by name, its keys in the extended catalogue: %r' % ci)
    check(REM_PC not in {x['id'] for x in d.deck_catalog(inst(granted), False)['items']}, 'a remote item for an old plugin')
    gw.connected = PC_HOST
    gw.hid_push()
    until(lambda: d.remote_host(GW_ID, PC_HOST)['connected'], 6)
    n = len(gw.sent)
    for body, want in (({'action': 'key', 'value': 'KEY_DOWN'}, ('key', {'key': 'down'})),
                       ({'action': 'volume', 'value': 'up'}, ('key', {'key': 'volup'})),
                       ({'action': 'channel', 'value': 'down'}, ('key', {'key': 'chdown'})),
                       ({'action': 'toggle'}, ('key', {'key': 'power'}))):
        code, out = deck(granted, dict(body, id=REM_PC))
        check(code == 200 and out.get('ok') and ('blehid.' + PC_HOST,) + want in sent_since(n), 'a deck press %r: %s %r' % (body, code, out))
    code, out = deck(granted, {'id': REM_PC, 'action': 'key', 'value': 'rm -rf'})
    check(code == 400, 'a deck key that is none: %s' % code)
    code, out = deck(granted, {'id': REM_PC, 'action': 'volume', 'value': 'loud'})
    check(code == 400, 'a deck volume that is none: %s' % code)
    code, out = deck(granted, {'id': REM_PC, 'action': 'app', 'value': 'Netflix'})
    check(code == 400, 'an app on a remote item: %s %r' % (code, out))
    code, out = deck(granted, {'id': REM_PC, 'action': 'key', 'value': 'KEY_SOURCE'})
    check(code == 409 and out.get('tv') is True and 'no key' in out.get('error', ''), 'a key the remote has not: %s %r' % (code, out))
    # the linked TV over the deck: its host not connected now (the PC has the link)
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 409 and 'another host is connected' in out.get('error', ''), 'the TV while the PC has the link: %s %r' % (code, out))
    gw.connected = TV_HOST
    gw.hid_push()
    until(lambda: d.remote_host(GW_ID, TV_HOST)['connected'], 6)
    n = len(gw.sent)
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_LEFT'})
    check(code == 200 and ('blehid.' + TV_HOST, 'key', {'key': 'left'}) in sent_since(n), 'the TV over the deck: %s %r' % (code, out))
    # unlinked: the host is an item of its own again
    code, out = call('/api/tv', {'action': 'ble', 'id': TVID, 'gw': ''}, S)
    check(code == 200 and d.tv_row(TVID).get('ble') is None, 'unlinked: %s %r' % (code, out))
    check(REM_TV in {it['id'] for it in d.deck_items(fresh=True)}, 'the host an item again once unlinked')

    print('no secret anywhere')
    flat = json.dumps(d.deck_items(fresh=True)) + json.dumps(d.remote_targets()) + json.dumps(admin_tv(S)) + '\n'.join(LOG + events())
    check((d.esp_row(GW_ID) or {}).get('key', 'x' * 64) not in flat, 'the gateway key leaked')
finally:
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
