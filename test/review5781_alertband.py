#!/usr/bin/env python3
"""(5.78.1) Settings > Alerts > The band at the top: which kinds of alert may stand in the red band.

The band took every standing alert - the Zigbee channel's interference, every new Zigbee device, an open network - and
there was no way to keep the noisy kinds off it. Now each kind has a switch (on or off by default as below); an alert of
a kind switched off is not put on the band (its event and the desktop apps are not touched), and switching a kind off
takes its standing alerts off the band.

    python3 test/review5781_alertband.py < /dev/null

Every name here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-alertband-'))
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': 20742, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
sent = []
d.notifier_alert = lambda one: sent.append(one)

print('the defaults: not everything on the band')
band = {r['key']: r for r in d.alert_band_view()}
check(band['zigbee_interference']['on'] is False and band['zigbee_new_device']['on'] is False
      and band['zigbee_permit_join']['on'] is False and band['wifi_other']['on'] is False, 'the noisy kinds off')
check(band['rf_jamming']['on'] and band['wifi_evil_twin']['on'] and band['wifi_mine']['on'] and band['messages']['on']
      and band['zigbee_pan_conflict']['on'] and band['zigbee_storm']['on'], 'the ones that matter on')
check(all(r['group'] and r['label'] and r['what'] for r in band.values()), 'each with its group, label and words')
check('alert_band' in d.status(), 'in the status the page draws')

print('a kind off: not on the band, the desktop app still told')
d.raise_alert('GW: Interference on the Zigbee channel: its devices may miss messages', kind='zigbee_interference')
check(not d.active_alerts(), 'interference (off by default): not standing: %r' % d.active_alerts())
check(len(sent) == 1, 'the desktop app still got it')
d.raise_alert('GW: 2.4 GHz jamming: the whole band is raised at once', kind='rf_jamming')
d.raise_alert('Wi-Fi (GW): evil twin of Home', kind='evil_twin_ssid')
d.raise_alert('Wi-Fi (GW): deauth of your phone', kind='deauth', mine='device')
d.raise_alert('Wi-Fi (GW): something odd next door', kind='beacon_flood')
d.raise_alert('The cellar is wet', message_id='m1')
kinds = sorted(d.alert_band_kind(a.get('kind'), a.get('message'), a.get('mine')) for a in d.active_alerts())
check(kinds == ['messages', 'rf_jamming', 'wifi_evil_twin', 'wifi_mine'], 'what stands: %r' % kinds)

print('switching: on, off (what stands of it goes), back to the defaults')
check(d.set_alert_band({'zigbee_interference': True}) == 0, 'interference on')
d.raise_alert('GW: Interference on the Zigbee channel: its devices may miss messages', kind='zigbee_interference')
check(any(a.get('kind') == 'zigbee_interference' for a in d.active_alerts()), 'now it stands')
n = d.set_alert_band({'zigbee_interference': False, 'rf_jamming': False})
check(n == 2 and not any(a.get('kind') in ('zigbee_interference', 'rf_jamming') for a in d.active_alerts()),
      'off: its standing alerts taken off: %r' % n)
check(any(a.get('message') == 'm1' for a in d.active_alerts()), 'the others stay')
v = {r['key']: r for r in d.alert_band_view()}
check(v['rf_jamming']['on'] is False and v['messages']['standing'] == 1, 'the view: %r' % v['rf_jamming'])
for wrong in ({'nope': True}, {'rf_jamming': 'yes'}, {}, None):
    try:
        d.set_alert_band(wrong)
        check(False, 'refused: %r' % (wrong,))
    except ValueError:
        check(True, 'refused: %r' % (wrong,))
d.store.flush()
evs = [r[0] for r in d.store.db.execute("SELECT detail FROM events WHERE detail LIKE 'the alert band%'").fetchall()]
check(len(evs) == 2, 'each change in the events: %r' % evs)

print('the route: an administrator\'s, never an operator\'s')
src = (HERE / 'zigmon.py').read_text()
check("'/api/alerts/band'" not in src.split('OPERATOR_ROADS = frozenset((')[1].split('))')[0], 'not an operator road')
php = (HERE / 'web' / 'index.php').read_text()
check("'alerts-band' => '/api/alerts/band'" in php and 'id="alertband-card"' in php, 'the page has its card and its road')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
