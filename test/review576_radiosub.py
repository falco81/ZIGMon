#!/usr/bin/env python3
"""(5.76) The EFR32 radio's submodules (gateway firmware 1.5.0) in ZIGMon.

A gateway with the EFR32 radio and its six submodules describes 23 modules; ZIGMon read only the first 16, so the
last ones (the submodules among them) never reached it. Now all of them are read; a submodule keeps the module it
runs on ("parent") - one that names something else than a module id is not trusted - and the gateway's Modules on
the dashboard draw each submodule right under its module, marked "in EFR32 radio", its switch off-limits while that
module is off. Their entities become ZIGMon's devices as any module's.

    python3 test/review576_radiosub.py < /dev/null

Every name here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-radiosub-'))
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
    'db_file': str(W / 'z.db'), 'api_port': 20731, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None

# (5.78.1) the alert band's kinds that are off by default (a new Zigbee device, interference) switched on: what is
# checked here is how the radio's alerts are raised and taken away, not which kinds the band shows
d.set_alert_band({k[0]: True for k in d.ALERT_BAND})

d.store.set_meta('esp_gateways', json.dumps([{'id': 'aa11bb22cc33', 'name': 'GW-Radio', 'enabled': True, 'address': '192.0.2.7:443',
                                              'fingerprint': 'f' * 64, 'key': 'k' * 43}]))
mods = [{'id': 'm%02d' % i, 'name': 'Module %d' % i, 'version': '1.0.0', 'enabled': True, 'entities': []} for i in range(16)]
mods.append({'id': 'efr32radio', 'name': 'EFR32 radio', 'version': '1.0.0', 'enabled': True, 'entities': []})
subs = ['zbmon', 'rfguard', 'gpower', 'blelr', 'radiohist', 'rangetest']
for s in subs:
    ents = []
    if s == 'zbmon':
        ents = [{'id': 'zbmon.devices', 'module': 'zbmon', 'type': 'sensor', 'name': 'Zigbee devices heard', 'unit': 'devices',
                 'actions': [], 'confirm': [], 'attrs': []},
                {'id': 'zbmon.traffic', 'module': 'zbmon', 'type': 'sensor', 'name': 'Zigbee traffic', 'unit': 'frames/min',
                 'actions': [], 'confirm': [], 'attrs': []},
                {'id': 'zbmon.permit_join', 'module': 'zbmon', 'type': 'binary_sensor', 'name': 'Zigbee network open for joining',
                 'actions': [], 'confirm': [], 'attrs': []}]
    if s == 'gpower':
        ents = [{'id': 'gpower.0151a2b3', 'module': 'gpower', 'type': 'button', 'name': 'Hall switch', 'input': True,
                 'presses': ['on', 'off', 'toggle'], 'actions': [], 'confirm': [], 'attrs': []}]
    mods.append({'id': s, 'name': s.title(), 'version': '1.0.0', 'enabled': True, 'parent': 'efr32radio', 'entities': ents})
mods[3]['parent'] = '../etc'   # not a module id: not trusted
d._esp_init()
d._esp_call = lambda row, method, path, obj=None, timeout=None, raw=None: (200, {'v': 1, 'modules': mods})
d.esp_detect('aa11bb22cc33')
row = d.esp_row('aa11bb22cc33')
got = (row.get('described') or {}).get('modules') or []
check(len(got) == 23, 'all 23 modules read (was: the first 16): %d' % len(got))
par = {m['id']: m.get('parent') for m in got}
check(all(par[s] == 'efr32radio' for s in subs), 'each submodule keeps its module: %r' % {s: par.get(s) for s in subs})
check(par.get('m03') is None and par.get('efr32radio') is None, 'a parent that is no module id is dropped; a module has none')
view = d.esp_admin_view()
vm = {m['id']: m for g in view for m in g['modules']} if isinstance(view, list) else {m['id']: m for g in view.get('gateways', []) for m in g['modules']}
check(vm.get('gpower', {}).get('parent') == 'efr32radio' and vm.get('m00', {}).get('parent') == '', 'Settings hands the parent on')
ents = {e['id'] for e in d.esp_entities(row)}
check({'zbmon.devices', 'zbmon.traffic', 'zbmon.permit_join'} <= ents and 'gpower.0151a2b3' in ents, 'the submodules\' entities are ZIGMon\'s devices: %r' % sorted(ents))
page = (HERE / 'web' / 'index.php').read_text()
check("if (c.parent === m.id) order.push(c);" in page and "'esp-mtile-p', 'in ' + (parent.name || parent.id)" in page,
      'the dashboard draws each submodule under its module, marked so')
check("(off && !!parentOff)" in page and "' on first: ' + (m.name || m.id) + ' runs on it'" in page,
      'a submodule cannot be switched on while its module is off')
check("zbmon: 'mesh'" in page and "gpower: 'leaf'" in page, 'their icons')
# the tray's overview and the Gateways window: the radio at a glance
rt = d._esp_rt_of('aa11bb22cc33')
rt['states'] = {'zbmon.devices': {'available': True, 'value': 23, 'attrs': {'unknown': 2, 'channel': 15}},
                'zbmon.traffic': {'available': True, 'value': 214, 'attrs': {'airtime': 4, 'acked': 97}},
                'zbmon.permit_join': {'available': True, 'value': True, 'attrs': {}}}
rad = d.notifier_radio()
check(len(rad) == 1 and rad[0]['devices'] == 23 and rad[0]['unknown'] == 2 and rad[0]['open'] is True and rad[0]['name'] == 'GW-Radio'
      and 'noise' not in rad[0], 'the overview\'s radio: %r' % rad)
g = d._ntf_topic_gateways()['gateways'][0]
check(g['zradio']['per_min'] == 214 and g['zradio']['channel'] == 15, 'the Gateways window\'s radio: %r' % g.get('zradio'))
blob = json.dumps(rad) + json.dumps(g)
check('192.0.2.7' not in blob and 'aa11bb22cc33' not in blob, 'never an address or the gateway id')
# the Stream Deck's Zigbee & radio key
it = d._deck_radio_item([], {})
check(len(it) == 1 and it[0]['id'] == 'status:radio' and it[0]['cap'] == 'gateways' and it[0]['state']['value'] == 23
      and it[0]['state']['attrs']['state'] == 'open' and it[0]['state']['attrs']['level'] == 'warn' and it[0]['state']['attrs']['channel'] == 15,
      'the deck\'s Zigbee & radio item: %r' % (it[0]['state'] if it else None))
# the radio's alerts: standing ones, an alarm's taken away when it ends
said = []
d.notifier_alert = lambda one: said.append(one)
d._esp_radio_alert(row, {'entity': 'zbmon.alert', 'what': 'alert', 'kind': 'new_device',
                         'state': {'available': True, 'value': 'new_device', 'attrs': {'text': 'A device not seen before: 00:12:4b:00:00:00:00:99'}}})
d._esp_radio_alert(row, {'entity': 'zbmon.alert', 'what': 'alert', 'kind': 'join', 'state': {}})   # a plain join: no standing alert
al = d.active_alerts()
check(len(al) == 1 and al[0].get('kind') == 'zigbee_new_device' and al[0]['text'].startswith('GW-Radio: A device not seen before'),
      'a new Zigbee device stands as an alert: %r' % al)
d._esp_radio_alert(row, {'entity': 'rfguard.jamming', 'what': 'alarm', 'kind': 'jamming', 'on': True, 'state': {}})
check(any(a.get('kind') == 'rf_jamming' for a in d.active_alerts()) and len(said) == 2, 'jamming stands as an alert, and reaches the desktop apps')
d._esp_radio_alert(row, {'entity': 'rfguard.jamming', 'what': 'alarm', 'kind': 'jamming', 'on': False, 'state': {}})
check(not any(a.get('kind') in ('jamming', 'rf_jamming') for a in d.active_alerts()) and len(d.active_alerts()) == 1, 'it goes when the jamming ends')
zigmon.CONFIG['radio_alerts'] = False
d._esp_radio_alert(row, {'entity': 'rfguard.interference', 'what': 'alarm', 'kind': 'interference', 'on': True, 'state': {}})
check(len(d.active_alerts()) == 1, 'radio_alerts off: none')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
