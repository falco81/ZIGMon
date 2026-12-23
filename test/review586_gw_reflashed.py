"""(5.86.0) A gateway of ours put back on SLZB-OS keeps its address in Settings -> Zigbee gateways: Detect asked only
ZIGMon's ESP32 gateway there ("nothing listens on ... port 443") and the row stayed locked to its paired key. Now a
gateway switched off in ZIGMon is not ours there, Detect asks the address as an SLZB/Shelly when ours does not answer,
and a row Detect found to be an SLZB is polled and shown as one. Detect on a box that says coordinator keeps a target
chosen by hand (SLZB-OS says coordinator for a router image installed by hand).

    python3 test/review586_gw_reflashed.py < /dev/null

No ports. Every name and address here is made up.
"""
import json
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-gwre586-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
try:
    d = zigmon.Daemon()
    d.store.set_meta('esp_gateways', json.dumps([
        {'id': 'a1b2c3d4e5f6', 'name': 'Shed', 'address': '10.9.8.7', 'enabled': True},
        {'id': 'b2c3d4e5f6a1', 'name': 'Attic', 'address': '10.9.8.6', 'enabled': False}]))
    check(d._gateway_esp_row('10.9.8.7') is not None, 'ours at its address')
    check(d._gateway_esp_row('10.9.8.6') is None, 'one switched off in ZIGMon: not ours there')
    check(d._gateway_esp_row('10.9.8.7', 'slzb') is None and d._gateway_esp_row('10.9.8.7', 'shelly') is None,
          'Detect found an SLZB or a Shelly there: not ours')
    # older rows say slzb whatever they are: a gateway of ours that answers stays ours (its router polled as before)
    d._esp_rt_of('a1b2c3d4e5f6')['online'] = True
    check(d._gateway_esp_row('10.9.8.7', 'slzb') is not None, 'ours answering: ours, whatever an older row says')
    d._esp_rt_of('a1b2c3d4e5f6')['online'] = False
    d.save_managed_gateways([{'name': 'New', 'host': '10.9.8.7', 'target': 'x', 'username': '', 'password': ''}])
    check(next(g for g in d.gateway_configs() if g['name'] == 'New').get('kind') == '', 'a row saved without Detect: kind unknown')
    check(d._gateway_esp_row('10.9.8.7', '') is not None, '...so ours at its address')

    def esp_silent(row):
        raise ValueError('10.9.8.7 is ZIGMon\'s ESP32 gateway Shed, and its radio could not be asked: nothing listens')
    d._detect_gateway_esp = esp_silent
    d._detect_gateway_other = lambda h, u='', p='': {'host': h, 'kind': 'slzb', 'model': 'SLZB-06U', 'mode': 'router', 'fields': 40}
    r = d.detect_gateway('10.9.8.7')
    check(r.get('kind') == 'slzb' and 'Shed' in (r.get('note') or ''), 'asked as an SLZB when ours is silent: %r' % r)

    def other_none(h, u='', p=''):
        raise OSError('connection refused')
    d._detect_gateway_other = other_none
    try:
        d.detect_gateway('10.9.8.7')
        check(False, 'nothing there at all: an error')
    except ValueError as e:
        check('ESP32 gateway Shed' in str(e), 'nothing there at all: the gateway\'s own error: %s' % e)

    d.managed_gateways = lambda: [{'name': 'R2', 'host': '10.9.8.7', 'kind': 'slzb', 'target': 'Router'},
                                  {'name': 'R3', 'host': '10.9.8.7', 'target': 'x'}]
    ui = {g['name']: g for g in d.gateways_for_ui()}
    check(ui['R2']['kind'] == 'slzb' and ui['R2']['esp'] is None, 'a row found to be an SLZB shown as one: %r' % ui['R2'])
    check(ui['R3']['kind'] == 'esp', 'a row with no kind at our gateway\'s address: ours, as before')
finally:
    shutil.rmtree(W, ignore_errors=True)

js = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
check("if (!g.target || g.target === 'coordinator') g.target = 'coordinator';" in js and "kept as its target" in js,
      'Detect keeps a target chosen by hand when the box says coordinator')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
