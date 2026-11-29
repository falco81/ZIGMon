#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md section 15 - the Wi-Fi sniffer (module wifisniff) of an SLZB-06Mg26U gateway on
Ethernet, and the Wi-Fi mode in remote configuration - against test/mockesp_wifisniff.py.

  * the module: off by default, described with its description; switched on from ZIGMon: its six diagnostic sensors
    (access points seen, stations seen, busiest / quietest channel, the own channel's utilisation, alerts) appear as
    devices with "category": "diagnostic";
  * privacy: with "Send station MACs to ZIGMon" off (the default) no station address and no probe SSID reaches ZIGMon -
    not in the live state, not in the history; switched on, they do;
  * security events: a "wifi_alert" gateway event of level crit / warn becomes one security event of the house with
    the gateway's words; the same kind and address again within the hold is not repeated; an info line (a WPA
    handshake seen) is not an event; a malformed alert is ignored; with "Security alerts to ZIGMon" off none come;
  * remote configuration: the module's section, a bad dwell time refused.

    python3 test/review562_wifisniff.py < /dev/null

Ports 21360 (the API) and 21361 (the fake gateway). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-wifisniff-'))
API_PORT, GW_PORT = 21360, 21361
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


for p in (API_PORT, GW_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_wifisniff                                    # noqa: E402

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
d.ESP_RESULT_S = 8
GW_ID = 'c0ffee654321'
gw = mockesp_wifisniff.SniffGateway(GW_PORT, name='Hall', gw_id=GW_ID).start()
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
        return e.code, json.loads(e.read() or b'{}')


def esp(body):
    return call('/api/esp', body, S)


def gwv():
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == GW_ID), None)


def mod():
    return next((m for m in (gwv() or {}).get('modules') or [] if m['id'] == 'wifisniff'), None)


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def dev(eid):
    return 'esp:%s:%s' % (GW_ID, eid)


def payload(eid):
    return dict((d.live.get(dev(eid)) or {}).get('payload') or {})


def sec_events():
    d.store.flush(10)
    return [e for e in d.store.events(200, kind='security') if 'Wi-Fi' in (e.get('detail') or '')]


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'the sign-in')

    print('the module: off by default, then on')
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing: %s %r' % (code, out))
    check(until(lambda: (gwv() or {}).get('online') is True, 8), 'not online')
    esp({'action': 'detect', 'id': GW_ID})
    m = mod() or {}
    check(m.get('enabled') is False and 'Ethernet' in (m.get('description') or ''), 'wifisniff not described as off: %r' % m)
    code, out = esp({'action': 'module', 'id': GW_ID, 'module': 'wifisniff', 'on': True})
    check(code == 200 and gw.ws_on, 'wifisniff on: %s %r' % (code, out))
    want = {dev('wifisniff.' + k) for k in ('aps', 'stations', 'busiest', 'quietest', 'own_util', 'alerts')}
    check(until(lambda: want <= set(ents()), 8), 'its devices: %r' % sorted(ents()))
    for k in want:
        e = ents().get(k) or {}
        check(e.get('type') == 'sensor' and e.get('category') == 'diagnostic', 'a diagnostic sensor: %r' % e)
    check((ents().get(dev('wifisniff.own_util')) or {}).get('unit') == '%', 'own_util in %')

    print('privacy: no station addresses or probe SSIDs unless switched on')
    gw.ws_push()
    st = until(lambda: payload('wifisniff.stations') if payload('wifisniff.stations') else None, 8) or {}
    check(st.get('value') == 2 or st.get('randomised') == 1 or st, 'the stations sensor\'s state: %r' % st)
    flat = json.dumps(d.live.get(dev('wifisniff.stations')) or {})
    check('DA:01:02:03:04:05' not in flat and 'Train Wi-Fi' not in flat, 'a station address or probe SSID reached ZIGMon: %s' % flat[:300])
    d.store.flush(10)
    keys = set(d.store.keys_for(dev('wifisniff.stations')))
    check(not ({'macs', 'probes'} & keys), 'macs / probes in the history while off: %r' % keys)
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'wifisniff', 'values': {'share_macs': True}})
    check(code == 200 and gw.ws['share_macs'] is True, 'share_macs on: %s %r' % (code, out))
    gw.ws_push()
    got = until(lambda: 'DA:01:02:03:04:05' in json.dumps(d.live.get(dev('wifisniff.stations')) or {}), 8)
    check(got, 'with share_macs on the addresses do not arrive: %r' % d.live.get(dev('wifisniff.stations')))
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'wifisniff', 'values': {'share_macs': False}})
    check(code == 200 and gw.ws['share_macs'] is False, 'share_macs off again: %s %r' % (code, out))

    print('security events')
    n0 = len(sec_events())
    gw.ws_alert('deauth_flood', 'crit', mac='3C:A6:2F:58:21:79', target='FF:FF:FF:FF:FF:FF', ssid='Home Wi-Fi',
                text='Deauthentication flood: 212 frames in 10 s from 3C:A6:2F:58:21:79 to every station "Home Wi-Fi" (channel 6)')
    ev = until(lambda: [e for e in sec_events() if 'Deauthentication flood' in e['detail']], 8) or []
    check(len(ev) == 1, 'the deauthentication flood as a security event: %r' % sec_events())
    if ev:
        e = ev[0]
        check(e.get('level') == 'crit' and e.get('device') == 'esp:%s' % GW_ID and 'Hall' in e['detail'], 'the event: %r' % e)
    # the same kind and address again: held
    gw.ws_alert('deauth_flood', 'crit', mac='3C:A6:2F:58:21:79', text='Deauthentication flood: 300 frames in 10 s from 3C:A6:2F:58:21:79')
    gw.ws_alert('evil_twin', 'warn', mac='02:5E:AD:0B:EE:F1', ssid='Home Wi-Fi',
                text='Your network "Home Wi-Fi" on an unknown access point 02:5E:AD:0B:EE:F1 (channel 11, WPA2): an evil twin')
    ev = until(lambda: [e for e in sec_events() if 'evil twin' in e['detail']], 8) or []
    check(len(ev) == 1 and ev[0].get('level') == 'warn', 'the evil twin: %r' % ev)
    check(len([e for e in sec_events() if 'Deauthentication flood' in e['detail']]) == 1, 'the held alert repeated')
    # an info line, an unknown level, a bad kind: none
    gw.ws_alert('eapol', 'info', mac='3C:A6:2F:58:21:79', text='WPA handshake (EAPOL) seen')
    gw.ws_alert('beacon_flood', 'loud', text='Beacon flood: 41 new access points')
    gw.ws_alert('x; DROP', 'crit', text='nonsense')
    # without words: made from the kind and the address
    gw.ws_alert('probe_flood', 'warn', mac='DA:01:02:03:04:05')
    ev = until(lambda: [e for e in sec_events() if 'probe flood from DA:01:02:03:04:05' in e['detail']], 8) or []
    check(len(ev) == 1, 'an alert without text: %r' % sec_events())
    time.sleep(1.5)
    words = ' '.join(e['detail'] for e in sec_events())
    check('EAPOL' not in words and 'Beacon flood' not in words and 'nonsense' not in words, 'an info / bad alert became an event: %s' % words)
    check(len(sec_events()) == n0 + 3, 'security events: %d' % (len(sec_events()) - n0))
    # alerts to ZIGMon off on the gateway: none
    esp({'action': 'config_set', 'id': GW_ID, 'section': 'wifisniff', 'values': {'alerts_zigmon': False}})
    gw.ws_alert('disassoc_flood', 'crit', mac='00:14:6C:01:01:01', text='Disassociation flood: 99 frames')
    time.sleep(1.5)
    check(not [e for e in sec_events() if 'Disassociation' in e['detail']], 'an alert while switched off')
    # the hourly limit per gateway
    rt = d._esp_rt_of(GW_ID)
    rt['wifi_alert_times'] = [time.time()] * d.ESP_WIFI_ALERTS_PER_HOUR
    gw.ws['alerts_zigmon'] = True
    gw.ws_alert('weak_twin', 'crit', mac='02:5E:AD:0B:EE:F2', text='Your network "Home Wi-Fi" with weaker security (Open)')
    time.sleep(1.5)
    check(not [e for e in sec_events() if 'weaker security' in e['detail']], 'the hourly limit')

    print('remote configuration')
    code, cfg = call('/api/esp', {'action': 'config_get', 'id': GW_ID}, S)
    secs = {s_['id']: s_ for s_ in (cfg.get('sections') or [])} if code == 200 else {}
    check('wifisniff' in secs, 'no wifisniff section in Configure: %s %r' % (code, list(secs)))
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'wifisniff', 'values': {'dwell_ms': 5}})
    check(code != 200 and gw.ws['dwell_ms'] == 250, 'a dwell of 5 ms taken: %s %r' % (code, out))
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'wifisniff', 'values': {'dwell_ms': 400}})
    check(code == 200 and gw.ws['dwell_ms'] == 400, 'config_set: %s %r' % (code, out))
finally:
    gw.stop() if hasattr(gw, 'stop') else None

print('review562 Wi-Fi sniffer: %s' % ('OK' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
