#!/usr/bin/env python3
"""ZIGMon's side of the Bluetooth sniffer (module blesniff, gateway firmware 1.11.0) - the Wi-Fi sniffer's twin
(review562_wifisniff.py) - against test/mockesp_blesniff.py.

  * the module: off by default, described; switched on from ZIGMon: its four diagnostic sensors (devices, trackers,
    adverts per second, alerts) appear as devices with "category": "diagnostic"; no device address or name reaches
    ZIGMon unless "Send device addresses to ZIGMon" is on;
  * security events: a "ble_alert" gateway event of level crit / warn becomes one security event of the house
    ("ESP32 gateway <name>, Bluetooth: <text>") and an open security alert (source 'ble', a tracker following, popup
    spam and an impersonation high, an advertising flood medium); the same kind and address again within the hold is
    not repeated, another address is; an info line, an unknown level and a bad kind are not events; an alert without
    words is made from its kind, name and address; with "Security alerts to ZIGMon" off none come; at most 30 an hour;
  * a critical one stands on the dashboard (kind tracker_following, ...), its band switch "An unknown tracker following"
    (group "Bluetooth security") - switched off, it does not stand; the desktop apps get it titled "Unknown tracker
    near you";
  * the Security alerts key counts it ('ble' beside 'wifi'); the desktop app's security and alerts topics say its
    source 'ble' and count it; the Wi-Fi sniffers' state leaves it out;
  * ble_sniffer_state() (the WiFi tab's Bluetooth part): the gateway with the module on, its devices, trackers,
    adverts per second, alerts; the Bluetooth alerts of the last 24 hours.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review587_blesniff.py < /dev/null

Fails before 5.87 (a ble_alert was dropped: no security event, nothing stood, no Bluetooth part). Ports 21587 (the API)
and 21588 (the fake gateway). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-blesniff-'))
API_PORT, GW_PORT = 21587, 21588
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
import mockesp_blesniff                                     # noqa: E402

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
PUSHED = []
d._ntf_push = lambda dev, kind, k, what, extra: PUSHED.append((kind, k, extra))
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
GW_ID = 'c0ffee587001'
gw = mockesp_blesniff.BleSniffGateway(GW_PORT, name='Hall', gw_id=GW_ID).start()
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
    return next((m for m in (gwv() or {}).get('modules') or [] if m['id'] == 'blesniff'), None)


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def dev(eid):
    return 'esp:%s:%s' % (GW_ID, eid)


def payload(eid):
    return dict((d.live.get(dev(eid)) or {}).get('payload') or {})


def sec_events():
    d.store.flush(10)
    return [e for e in d.store.events(200, kind='security') if 'Bluetooth' in (e.get('detail') or '')]


def ble_open():
    return [a for a in d.sec_alerts() if a.get('source') == 'ble']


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
    check(m.get('enabled') is False and 'Bluetooth' in (m.get('description') or ''), 'blesniff not described as off: %r' % m)
    st0 = d.ble_sniffer_state()
    check(st0['gateways'] == [] and st0['alerts'] == [], 'a sniffer switched off is not listed: %r' % st0)
    code, out = esp({'action': 'module', 'id': GW_ID, 'module': 'blesniff', 'on': True})
    check(code == 200 and gw.bs_on, 'blesniff on: %s %r' % (code, out))
    want = {dev('blesniff.' + k) for k in ('devices', 'trackers', 'busiest', 'alerts')}
    check(until(lambda: want <= set(ents()), 8), 'its devices: %r' % sorted(ents()))
    for k in want:
        e = ents().get(k) or {}
        check(e.get('type') == 'sensor' and e.get('category') == 'diagnostic', 'a diagnostic sensor: %r' % e)

    print('privacy: no device addresses or names unless switched on')
    gw.bs_push()
    until(lambda: payload('blesniff.devices'), 8)
    flat = json.dumps(d.live.get(dev('blesniff.devices')) or {})
    check('C4:11:22:33:44:55' not in flat and 'Fake Buds' not in flat, 'an address or a name reached ZIGMon: %s' % flat[:300])

    print('the WiFi tab\'s Bluetooth part')
    until(lambda: payload('blesniff.trackers'), 8)
    st = until(lambda: (d.ble_sniffer_state()['gateways'] or [None])[0] if d.ble_sniffer_state()['gateways'] and
               d.ble_sniffer_state()['gateways'][0].get('devices') is not None else None, 8) or {}
    check(st.get('name') == 'Hall' and st.get('online') is True, 'the gateway: %r' % st)
    check(st.get('devices') == 57 and st.get('randomised') == 31 and st.get('trackers') == 2 and st.get('airtags') == 1
          and st.get('separated') == 1 and st.get('rate') == 41.5 and st.get('alerts') == 3
          and st.get('last_kind') == 'tracker_following', 'its numbers: %r' % st)
    check('ble_sniffer' in d.wifi_detail_state(), 'in the WiFi detail the page draws')
    check(d.ble_sniffer_state()['trackers'] == 2, 'trackers counted')

    print('security events')
    n0 = len(sec_events())
    gw.bs_alert('tracker_following', 'crit', mac='DE:AD:BE:EF:00:01', name='AirTag', count=23,
                text='Unknown AirTag (separated from its owner) near the gateway for 23 min, signal -61 dBm')
    ev = until(lambda: [e for e in sec_events() if 'Unknown AirTag' in e['detail']], 8) or []
    check(len(ev) == 1, 'the tracker as a security event: %r' % sec_events())
    if ev:
        e = ev[0]
        check(e.get('level') == 'crit' and e.get('device') == 'esp:%s' % GW_ID
              and e['detail'].startswith('ESP32 gateway Hall, Bluetooth: Unknown AirTag'), 'the event: %r' % e)
    op = ble_open()
    check(len(op) == 1 and op[0]['kind'] == 'tracker_following' and op[0]['severity'] == 'high' and op[0].get('gateway') == 'Hall',
          'the open security alert: %r' % op)
    standing = [a for a in d.active_alerts() if a.get('kind') == 'tracker_following']
    check(len(standing) == 1 and standing[0]['text'].startswith('Bluetooth (Hall): Unknown AirTag'), 'it stands: %r' % d.active_alerts())
    check(d.alert_band_kind('tracker_following') == 'ble_tracker', 'its band switch')
    card = [x for x in PUSHED if x[0] == 'alert' and x[1] == 'tracker_following']
    check(card and card[-1][2]['alert']['title'] == 'Unknown tracker near you', 'the desktop app\'s card: %r' % PUSHED[-1:])
    # the same kind and address again: held; another address: not
    gw.bs_alert('tracker_following', 'crit', mac='DE:AD:BE:EF:00:01', text='Unknown AirTag near the gateway for 30 min')
    gw.bs_alert('tracker_following', 'crit', mac='DE:AD:BE:EF:00:02', text='Unknown Tile tracker near the gateway for 21 min')
    check(until(lambda: [e for e in sec_events() if 'Unknown Tile' in e['detail']], 8), 'another address: an event')
    check(len([e for e in sec_events() if 'Unknown AirTag' in e['detail']]) == 1, 'the held alert repeated')
    # a warn: an event and an open alert (medium), nothing standing
    gw.bs_alert('adv_flood', 'warn', count=88, text='Bluetooth advertising flood: 88 new addresses in 10 s')
    ev = until(lambda: [e for e in sec_events() if 'advertising flood' in e['detail']], 8) or []
    check(len(ev) == 1 and ev[0].get('level') == 'warn', 'the flood: %r' % ev)
    check([a['severity'] for a in ble_open() if a['kind'] == 'adv_flood'] == ['medium'], 'a flood is medium')
    check(not [a for a in d.active_alerts() if a.get('kind') == 'adv_flood'], 'a warn does not stand')
    # an info line, an unknown level, a bad kind: none
    gw.bs_alert('new_tracker', 'info', mac='DE:AD:BE:EF:00:03', text='A new tracker: Chipolo')
    gw.bs_alert('ble_spam', 'loud', text='nonsense loud')
    gw.bs_alert('x; DROP', 'crit', text='nonsense kind')
    # without words: made from the kind, the name and the address
    gw.bs_alert('impersonation', 'crit', mac='0A:0B:0C:0D:0E:0F', name='Kitchen sensor')
    ev = until(lambda: [e for e in sec_events() if 'Kitchen sensor' in e['detail']], 8) or []
    check(len(ev) == 1 and 'A device using the name of one of yours "Kitchen sensor" from 0A:0B:0C:0D:0E:0F' in ev[0]['detail'],
          'an alert without text: %r' % ev)
    check([a['severity'] for a in ble_open() if a['kind'] == 'impersonation'] == ['high'], 'an impersonation is high')
    time.sleep(1.5)
    words = ' '.join(e['detail'] for e in sec_events())
    check('Chipolo' not in words and 'nonsense' not in words, 'an info / bad alert became an event: %s' % words)
    check(len(sec_events()) == n0 + 4, 'security events: %d' % (len(sec_events()) - n0))

    print('the band: Bluetooth security, switched off it does not stand')
    view = [r for r in d.alert_band_view() if r['group'] == 'Bluetooth security']
    check([(r['key'], r['default']) for r in view] == [('ble_tracker', True), ('ble_spam', True), ('ble_impersonation', True),
                                                       ('ble_other', False)], 'its switches: %r' % view)
    check(next(r for r in view if r['key'] == 'ble_tracker')['standing'] == 2, 'the trackers standing: %r' % view)
    n = d.set_alert_band({'ble_spam': False})
    check(n == 0, 'nothing of it standing yet')
    gw.bs_alert('ble_spam', 'crit', count=37, text='Bluetooth popup spam: 37 addresses in 10 s (Apple pairing popups)')
    check(until(lambda: [e for e in sec_events() if 'popup spam' in e['detail']], 8), 'popup spam: its event')
    check(not [a for a in d.active_alerts() if a.get('kind') == 'ble_spam'], 'switched off: it does not stand')
    check([x for x in PUSHED if x[1] == 'ble_spam' and x[2]['alert']['title'] == 'Bluetooth popup spam'],
          'the desktop app still told: %r' % PUSHED[-1:])
    check(d.set_alert_band({'ble_tracker': False}) == 2, 'off: the standing trackers taken off')

    print('the Security alerts key, the desktop app\'s topics')
    d.sec_alert_open('wifi', 'evil_twin', 'high', 'ESP32 gateway Hall, Wi-Fi: evil twin of "Domov"', gateway='Hall')
    s = d.sec_alerts_summary()
    check(s['ble'] == 5 and s['wifi'] == 1 and s['open'] >= 6, 'the summary: %r' % s)
    item = d._deck_alerts_item([], None)[0]
    check(item['state']['attrs'].get('ble') == 5 and item['state']['attrs'].get('wifi') == 1, 'the key\'s extra: %r' % item['state']['attrs'])
    sec = d._ntf_topic_security()
    check(sec['sources'].get('ble') == 5 and sec['sources'].get('sniffer') == 0, 'the security topic\'s sources: %r' % sec['sources'])
    check({a['source'] for a in sec['alerts']} == {'ble'}, 'its standing alerts\' source: %r' % sec['alerts'])
    bt = [e for e in sec['events'] if ', Bluetooth: ' in e['text']]
    check(len(bt) == 5 and {e['source'] for e in bt} == {'ble'}, 'its events\' source: %r' % sec['events'])
    al = d._ntf_topic_alerts()
    rows = [r for r in al['security'] if r['source'] == 'ble']
    check(len(rows) == 5 and all(r['gateway'] == 'Hall' and r['ssid'] is None and not r['text'].startswith('ESP32') for r in rows),
          'the alerts topic\'s Bluetooth rows: %r' % rows[:2])
    check([r for r in al['security'] if r['source'] == 'sniffer'], 'the Wi-Fi one is still the sniffer\'s')
    check({r['source'] for r in al['standing']} <= {'ble'}, 'standing: %r' % al['standing'])
    check(all(a['source'] == 'ble' or 'Bluetooth' not in a['text'] for a in al['timeline']) and al['timeline'],
          'the timeline: %r' % al['timeline'][:2])
    ws = d.wifi_sniffer_state()
    check(not any('Bluetooth' in a['text'] for a in ws['alerts']), 'the Wi-Fi sniffers\' part leaves them out')
    bs = d.ble_sniffer_state()
    check(len(bs['alerts']) == 5 and bs['high'] == 4 and bs['alerts'][0]['kind'] == 'ble_spam', 'the Bluetooth part\'s alerts: %r' % bs['alerts'][:1])

    print('off on the gateway, the hourly limit')
    esp({'action': 'config_set', 'id': GW_ID, 'section': 'blesniff', 'values': {'alerts_zigmon': False}})
    gw.bs_alert('impersonation', 'crit', mac='0A:0B:0C:0D:0E:10', text='Something is using the name of your device "Desk lamp"')
    time.sleep(1.5)
    check(not [e for e in sec_events() if 'Desk lamp' in e['detail']], 'an alert while switched off')
    rt = d._esp_rt_of(GW_ID)
    rt['ble_alert_times'] = [time.time()] * d.ESP_BLE_ALERTS_PER_HOUR
    gw.bs['alerts_zigmon'] = True
    gw.bs_alert('impersonation', 'crit', mac='0A:0B:0C:0D:0E:11', text='Something is using the name of your device "Hall light"')
    time.sleep(1.5)
    check(not [e for e in sec_events() if 'Hall light' in e['detail']], 'the hourly limit')

    print('remote configuration')
    code, cfg = call('/api/esp', {'action': 'config_get', 'id': GW_ID}, S)
    secs = {s_['id']: s_ for s_ in (cfg.get('sections') or [])} if code == 200 else {}
    check('blesniff' in secs, 'no blesniff section in Configure: %s %r' % (code, list(secs)))
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'blesniff', 'values': {'tracker_minutes': 2}})
    check(code != 200 and gw.bs['tracker_minutes'] == 20, 'two minutes taken: %s %r' % (code, out))
finally:
    gw.stop() if hasattr(gw, 'stop') else None

print('review587 Bluetooth sniffer: %s' % ('OK' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
