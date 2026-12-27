#!/usr/bin/env python3
"""(5.69, gateway firmware 1.3.8) Our own ESP32 gateway's EFR32 as a Zigbee router, read as one of the Zigbee gateways -
against fake SLZB-06Mg26U gateways (test/mockesp_efr32modes.py):

  * a row under Zigbee gateways at a paired gateway's address is that gateway (kind "esp"), whatever Detect said before:
    its router is read with GET /radio-router and the key it was paired with (the row's password is never used);
  * what it says lands on the Zigbee device whose IEEE address is the router's EUI64 - not on the row's target (here the
    gateway's own entity, as it was set by hand): network, channel, parent, children, neighbours, counters as readings,
    the device online while the gateway answers; the lists never;
  * Detect says what it is: the model, the stack, "router", its channel, its EUI64 and the device it is in Zigbee2MQTT;
    firmware without GET /radio-router (1.3.7): said, nothing read; another radio mode: said, nothing read;
  * a Zigbee router that reports nothing is not "never reported" while it is not offline;
  * forgetting a device asks the bridge for its device list again (what Zigbee2MQTT still has comes back).
Fails before: the row was polled as an SLZB box (/ha_info: nothing), the router stayed "never reported".

    python3 test/review569_esp_router_gw.py < /dev/null

Ports 21740 (the API), 21741-21743 (the gateways). Every name, address and key is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-r569-'))
API_PORT = 21740
GW_PORTS = {'rt': 21741, 'old': 21742, 'zr': 21743}
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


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


for p_ in [API_PORT] + list(GW_PORTS.values()):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_efr32modes                                   # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2

IDS = {'rt': 'c0ffee569001', 'old': 'c0ffee569002', 'zr': 'c0ffee569003'}
NAMES = {'rt': 'ZigmonSLZB-GW', 'old': 'Barn gateway', 'zr': 'Cellar radio'}
G = {}
for k in GW_PORTS:
    g = mockesp_efr32modes.Efr32ModesGateway(GW_PORTS[k], name=NAMES[k], gw_id=IDS[k])
    if k != 'zr':
        g.rm_mode, g.rm_state = 'zigbee_router', 'running'
    g.rm_router_api = k in ('rt', 'zr')
    G[k] = g.start()
EUI = '403802FFFEE21A7A'
G['rt'].rm_router = {
    'console': True, 'busy': False,
    'network': {'state': 'joined', 'eui64': EUI, 'node_id': '0x722A', 'pan_id': '0x1A62', 'ext_pan_id': 'DDDDDDDDDDDDDDDD',
                'channel': 15, 'parent_id': '0x0000', 'parent_rssi': -61, 'tx_power': 10, 'stack': '8.0.3.0 GA build 413',
                'node_type': 2},
    'children': {'used': 3, 'size': 64, 'list': [{'eui64': '00158D0001A2B3C4', 'node_id': '0x1234', 'type': 'Sleepy'}]},
    'neighbors': {'used': 2, 'size': 26, 'list': [{'node_id': '0x0000', 'eui64': '0000000000000001', 'lqi': 255},
                                                  {'node_id': '0x5555', 'eui64': '0000000000000002', 'lqi': 120}]},
    'counters': [{'name': 'Mac Rx Bcast', 'value': 1200}, {'name': 'APS Data Tx Unicast Success', 'value': 77}],
    'refreshed_at': int(time.time()), 'refreshed_ago': 4}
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


def until(fn, secs=10.0):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(0.05)
    return None


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    for k in G:
        G[k].new_code()
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORTS[k], 'code': G[k].code[0],
                                      'fingerprint': G[k].fingerprint, 'confirmed': True}, S)
        check(code == 200, 'paired %s (%s)' % (k, code))
    check(until(lambda: all((d._esp_rt_of(IDS[k]).get('hello') or {}).get('fw') for k in G), 15), 'every gateway said hello')
    check((d._esp_rt_of(IDS['rt']).get('hello') or {}).get('radio_router') is True, 'the hello of 1.3.8 says radio_router')
    check(not (d._esp_rt_of(IDS['old']).get('hello') or {}).get('radio_router'), '...and 1.3.7\'s does not')

    # Zigbee2MQTT has the router under its own name; the row was set by hand to the gateway's entity, kind unknown
    d.store.upsert_device({'id': '0x403802fffee21a7a', 'name': 'Router-ESP-Test', 'source': 'zigbee', 'kind': 'Router',
                           'model': 'SLZB-06Mg26', 'vendor': 'SMLIGHT', 'exposes': {}})
    d.store.upsert_device({'id': '0x0000000000000abc', 'name': 'Quiet-Router', 'source': 'zigbee', 'kind': 'Router',
                           'exposes': {'linkquality': {}}})
    rows = [{'name': 'Router-ESP-Test', 'host': '127.0.0.1:%d' % GW_PORTS['rt'], 'target': 'ZigmonSLZB-GW',
             'username': '', 'password': 'not-the-key'},
            {'name': 'Barn', 'host': '127.0.0.1:%d' % GW_PORTS['old'], 'target': 'coordinator', 'username': '', 'password': ''},
            {'name': 'Cellar', 'host': '127.0.0.1:%d' % GW_PORTS['zr'], 'target': 'coordinator', 'username': '', 'password': ''}]
    d.save_managed_gateways(rows)
    cfg = {g['name']: g for g in d.gateway_configs()}

    print('detect')
    det = d.detect_gateway('127.0.0.1:%d' % GW_PORTS['rt'])
    check(det.get('kind') == 'esp' and det.get('mode') == 'router', 'Detect: our gateway, a router (%s)' % det)
    check(det.get('eui64') == '0x403802fffee21a7a' and det.get('target') == 'Router-ESP-Test',
          'Detect: its EUI64 and the device it is in Zigbee2MQTT')
    check(det.get('fw') == '8.0.3.0 GA build 413' and det.get('zb_channel') == 15, 'Detect: its stack and channel')
    old = d.detect_gateway('127.0.0.1:%d' % GW_PORTS['old'])
    check(old.get('kind') == 'esp' and '1.3.8' in (old.get('note') or ''), 'Detect on 1.3.7: says to update (%s)' % old.get('note'))
    zr = d.detect_gateway('127.0.0.1:%d' % GW_PORTS['zr'])
    check(zr.get('kind') == 'esp' and 'not the Zigbee router' in (zr.get('note') or ''), 'Detect on ZIGMon radio: says the mode')
    check(not any(G[k].rm_router_reads and k == 'old' for k in G), 'nothing asked of 1.3.7 it does not have')

    print('poll')
    reads = G['rt'].rm_router_reads
    d.poll_gateway(cfg['Router-ESP-Test'])
    check(G['rt'].rm_router_reads == reads + 1, 'polled with GET /radio-router')
    live = (d.live.get('0x403802fffee21a7a') or {})
    p = live.get('payload') or {}
    check(p.get('gw_channel') == 15 and p.get('gw_parent_rssi') == -61 and p.get('gw_node_id') == '0x722A',
          'its network on the router\'s Zigbee device: %s' % sorted(p)[:12])
    check(p.get('gw_children_used') == 3 and p.get('gw_neighbors_used') == 2 and p.get('gw_neighbors_lqi_min') == 120,
          'children, neighbours and their weakest link')
    check(p.get('gw_counter_mac_rx_bcast') == 1200 and p.get('gw_stack') == '8.0.3.0 GA build 413', 'counters and stack')
    check(not any(isinstance(v, (list, dict)) for v in p.values()), 'never the lists')
    check(live.get('availability') == 'online', 'online while the gateway answers')
    check(not (d.live.get('esp:%s' % IDS['rt']) or {}).get('payload', {}).get('gw_channel'),
          'nothing on the entity the row named by hand')
    check(not any('not-the-key' in str(r) for r in G['rt'].requests), 'the row\'s password never sent')
    ui = {g['name']: g for g in d.gateways_for_ui()}
    e = ui['Router-ESP-Test'].get('esp') or {}
    check(ui['Router-ESP-Test']['kind'] == 'esp' and e.get('device') == 'Router-ESP-Test' and e.get('eui64') == '0x403802fffee21a7a'
          and not e.get('error'), 'the row says which gateway and which device: %s' % e)
    check(ui['Router-ESP-Test']['model'] == 'ZIGMon ESP32 Gateway', '...and its model, never detected')
    d.poll_gateway(cfg['Barn'])
    eb = ({g['name']: g for g in d.gateways_for_ui()}['Barn'].get('esp') or {})
    check('1.3.8' in (eb.get('error') or ''), 'a 1.3.7 gateway: the row says to update it (%s)' % eb.get('error'))
    d.poll_gateway(cfg['Cellar'])
    ec = ({g['name']: g for g in d.gateways_for_ui()}['Cellar'].get('esp') or {})
    check('does not run the Zigbee router' in (ec.get('error') or ''), 'ZIGMon radio there: said (%s)' % ec.get('error'))
    # the router not in Zigbee2MQTT yet
    G['rt'].rm_router['network'] = dict(G['rt'].rm_router['network'], eui64='403802FFFEE2FFFF')
    d.poll_gateway(cfg['Router-ESP-Test'])
    e2 = ({g['name']: g for g in d.gateways_for_ui()}['Router-ESP-Test'].get('esp') or {})
    check('no device 0x403802fffee2ffff' in (e2.get('error') or ''), 'a router Zigbee2MQTT does not have yet: said')

    print('health')
    dev = d.store.device('0x0000000000000abc')
    desc = d.describe(dev, {'payload': {}, 'ts': None, 'availability': 'online'})
    check('never reported' not in (desc.get('reasons') or []) and desc.get('level') == 'ok',
          'a router that reports nothing is not "never reported" (%s)' % desc.get('reasons'))
    desc = d.describe(dev, {'payload': {}, 'ts': None, 'availability': 'offline'})
    check(desc.get('level') == 'crit', '...offline is still said')
    sensor = {'id': '0x0000000000000def', 'name': 'Temp', 'source': 'zigbee', 'kind': 'EndDevice',
              'exposes': {'temperature': {}}}
    d.store.upsert_device(sensor)
    desc = d.describe(d.store.device('0x0000000000000def'), {'payload': {}, 'ts': None, 'availability': None})
    check('never reported' in (desc.get('reasons') or []), 'a sensor that never reported still is')
    # (5.93.1) a gateway's button that was never pressed is not "never reported" (Pirate Audio buttons)
    d.store.upsert_device({'id': 'esp:a1b2c3d4e5f6:pirateaudio.button', 'name': 'Pirate Audio buttons', 'source': 'esp',
                           'kind': 'Button', 'exposes': {'action': {'values': ['a', 'b']}, 'presses': {}}})
    btn = d.store.device('esp:a1b2c3d4e5f6:pirateaudio.button')
    desc = d.describe(btn, {'payload': {}, 'ts': None, 'availability': None})
    check('never reported' not in (desc.get('reasons') or []) and desc.get('level') == 'ok',
          'a gateway button never pressed is "never reported" (%s)' % desc.get('reasons'))
    desc = d.describe(btn, {'payload': {}, 'ts': None, 'availability': 'offline'})
    check(desc.get('level') == 'crit', '...its gateway offline is still said (%s)' % desc.get('level'))
    d.store.upsert_device({'id': 'esp:a1b2c3d4e5f6:gpio.t1', 'name': 'ESP temperature', 'source': 'esp',
                           'kind': 'Sensor', 'exposes': {'temperature': {}}})
    desc = d.describe(d.store.device('esp:a1b2c3d4e5f6:gpio.t1'), {'payload': {}, 'ts': None, 'availability': None})
    check('never reported' in (desc.get('reasons') or []), 'a gateway sensor that never reported still is')

    print('forget')
    asked = []
    d.connected = True
    d.bindings_reload = lambda: asked.append(1) or (True, '')
    d.reset('device', '0x403802fffee21a7a')
    check(asked == [1], 'forgetting a device asks the bridge for its list again')
finally:
    for g in G.values():
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass

if bad:
    print('\n%d FAILED' % len(bad))
    import os
    os._exit(1)
print('\nall passed')
import os                                                   # noqa: E402
os._exit(0)
