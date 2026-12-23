"""(5.86.0) A gateway switched off in ZIGMon is no problem: the gateway itself ("said it went offline") and the things it
carries are offline because they were switched off, so no Problem on the dashboard and nothing in the desktop app's
offline list. A gateway that is on and offline still is a problem.

    python3 test/review586_esp_gw_off.py < /dev/null

No ports. Every name and address here is made up.
"""
import json
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-gwoff586-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
OFF, ON = 'a1b2c3d4e5f6', 'b2c3d4e5f6a1'
try:
    d = zigmon.Daemon()
    mods = {'modules': [{'id': 'i2c', 'enabled': True, 'entities': [{'id': 'i2c.temp', 'name': 'Shelf'}]}]}
    d.store.set_meta('esp_gateways', json.dumps([
        {'id': OFF, 'name': 'Attic', 'enabled': False, 'described': mods},
        {'id': ON, 'name': 'Hall', 'enabled': True, 'described': mods}]))
    now = int(time.time())

    def verdict(did, name):
        dev = {'id': did, 'name': name, 'source': 'esp', 'kind': None, 'exposes': {},
               'enabled': True, 'alias': None, 'room': None}
        return d.describe(dev, {'payload': {}, 'ts': now, 'availability': 'offline'})

    for did, want in (('esp:' + OFF, False), ('esp:%s:i2c.temp' % OFF, False),
                      ('esp:' + ON, True), ('esp:%s:i2c.temp' % ON, True)):
        v = verdict(did, 'x')
        got = v.get('level') != 'ok'
        check(got == want, '%s offline: a problem? %s, wanted %s (%r, %r)' % (did, got, want, v.get('level'), v.get('reasons')))
    v = verdict('esp:' + OFF, 'Attic')
    check(any('switched off in ZIGMon' in str(r) for r in v.get('reasons') or []), 'says why: %r' % v.get('reasons'))
    check(d._esp_gw_off('esp:' + OFF) and d._esp_gw_off('esp:%s:i2c.temp' % OFF), 'the switched-off gateway and its things')
    check(not d._esp_gw_off('esp:' + ON) and not d._esp_gw_off('esp:ffffffffffff') and not d._esp_gw_off('zigbee:x'),
          'a gateway that is on, an unknown one, or no gateway: not covered')
    src = (HERE / 'zigmon.py').read_text(encoding='utf-8')
    check(src.count('self._esp_module_off(did) or self._esp_gw_off(did)') == 2, 'the desktop app lists skip it too')
finally:
    shutil.rmtree(W, ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
