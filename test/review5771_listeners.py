"""(5.77.1, gateway firmware 1.5.5) The EFR32 radio's listeners are not devices that go offline, and the Wi-Fi sniffer's
alerts can be cleared.

  * "Bluetooth 5 advertisers" and "Zigbee network open for joining" were problems on ZIGMon's dashboard ("said it went
    offline") while their submodule only waited - for the radio, for the Zigbee channel, or for another submodule that
    has the receiver - or after the submodule was switched off on the gateway. The firmware now keeps these listeners
    available with no value while they wait; ZIGMon does not count one as a problem while it waits (older firmware) or
    while its module is switched off;
  * a submodule switched off no longer writes "waiting: ..." in the log;
  * the "Waiting" banner on a submodule's page has its room below it; Bluetooth long range says whether the receiver
    hears Bluetooth at all when it lists nobody;
  * the Wi-Fi sniffer's Alerts card has Clear (its counts follow what stands: an alert cleared as your own access point
    is not counted). The firmware's own logic: esp32/tests/test_wifisniff.cpp.

    python3 test/review5771_listeners.py < /dev/null

No ports. Every name and address here is made up.
"""
import json
import re
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-listen5771-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


FW = HERE / 'esp32' / 'ZigmonGateway'
print('firmware: the listeners stay available while they wait')
for mod in ('mod_zbmon.cpp', 'mod_blelr.cpp', 'mod_rfguard.cpp', 'mod_radiohist.cpp'):
    src = (FW / mod).read_text(encoding='utf-8')
    vals = re.findall(r'st\["available"\]\s*=\s*([^;]+);', src)
    check(vals and all(v.strip() == 'true' for v in vals), '%s: available = %r' % (mod, vals))
    check(re.search(r'if \(enabled\(\)\) radiosub::logWhy', src) is not None and 'else why_ = nullptr;' in src,
          '%s: says it waits only while it is on' % mod)
blelr = (FW / 'mod_blelr.cpp').read_text(encoding='utf-8')
check('o["heard_classic"]' in blelr and 'o["heard_ext"]' in blelr, 'Bluetooth long range: what the receiver hears at all')
ws = (FW / 'mod_wifisniff.cpp').read_text(encoding='utf-8')
check('"clear_alerts"' in ws and 'forgetAlerts()' in ws, 'the Wi-Fi sniffer: a call that clears its alerts')
js = (FW / 'web' / 'app.js').read_text(encoding='utf-8')
css = (FW / 'web' / 'app.css').read_text(encoding='utf-8')
check("b.classList.add('rs-why')" in js and re.search(r'\.banner\.rs-why\s*\{[^}]*margin-bottom', css) is not None,
      'the Waiting banner keeps its room below it')
check('st.heard_classic' in js and 'The receiver works: ' in js, 'the empty list says whether the receiver hears Bluetooth')
check('const zbKnown = (d) => !!(d.known || d.zigmon);' in js and 'mine.filter(zbKnown).length' in js, 'the Devices tile counts the devices known by ZIGMon too, not the gateway\'s own list')
check("/m/wifisniff/x/clear_alerts" in js and 'Clear the alerts?' in js, 'the Alerts card has Clear')

print('ZIGMon: a listener waiting, or a module switched off, is no problem')
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
GW = 'a1b2c3d4e5f6'
try:
    d = zigmon.Daemon()
    row = {'id': GW, 'name': 'Stick', 'gone': {
        'blelr.advertisers': {'name': 'Bluetooth 5 advertisers', 'module': 'blelr', 'module_off': True},
        'irrf.code': {'name': 'Taken away', 'module': 'ir', 'module_off': False},
        'gpio.door': {'name': 'Door', 'module': 'gpio', 'module_off': True}},
        'described': {'modules': [
            {'id': 'zbmon', 'enabled': True, 'entities': [{'id': 'zbmon.permit_join', 'name': 'Zigbee network open for joining'}]},
            {'id': 'gpower', 'enabled': True, 'entities': [{'id': 'gpower.sw1', 'name': 'Hall tap'}]},
            {'id': 'i2c', 'enabled': True, 'entities': [{'id': 'i2c.temp', 'name': 'Shelf'}]}]}}
    d.store.set_meta('esp_gateways', json.dumps([row]))
    now = int(time.time())

    def verdict(eid, name):
        dev = {'id': 'esp:%s:%s' % (GW, eid), 'name': name, 'source': 'esp', 'kind': None, 'exposes': {},
               'enabled': True, 'alias': None, 'room': None}
        return d.describe(dev, {'payload': {}, 'ts': now, 'availability': 'offline'})

    def problem(v):
        return v.get('level') != 'ok' or any('offline' in str(r) for r in v.get('reasons') or [])

    for eid, name, want in (('zbmon.permit_join', 'Zigbee network open for joining', False),
                            ('blelr.advertisers', 'Bluetooth 5 advertisers', False),
                            ('gpio.door', 'Door', False),
                            ('irrf.code', 'Taken away', True),
                            ('gpower.sw1', 'Hall tap', True),
                            ('i2c.temp', 'Shelf', True)):
        v = verdict(eid, name)
        check(problem(v) == want, '%s offline: a problem? %s, wanted %s (%r, %r)' % (eid, problem(v), want, v.get('level'), v.get('reasons')))
    check(not d._esp_module_off('esp:%s' % GW) and not d._esp_module_off('esp:ffffffffffff:zbmon.permit_join'),
          'the gateway itself, or an unknown one: not covered')
finally:
    shutil.rmtree(W, ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
