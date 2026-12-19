"""(1.3) The generic modules (GPIO, I2C sensors, 1-Wire, local rules), the fallback Wi-Fi networks, health and
safe mode, and the backup, for webmock.py. Every name, address and value here is made up.

States (webmock.py's second argument):
  generic-modules   the four modules on, with pins, sensors, thermometers and rules; two fallback networks
  generic-off       the four modules off (their pages' off banners)
  safemode          the gateway started in safe mode (the banner on every page)
  fallback-rules    as generic-modules, and fallback rules from ZIGMon (PROTOCOL.md 20) standing by
  fallback-running  the same while ZIGMon is offline: they run, with what they did
  fallback-none     as generic-modules, paired, no fallback rules from ZIGMon
"""
import json
import time

MODE = 'app'
ON = False
NOW = lambda: int(time.time())   # noqa: E731
T0 = NOW()   # the moments things happened: fixed, as the gateway reports them (not moving with each answer)

GPIO_ITEMS = [
    {'id': 'relay_1', 'name': 'Garden pump', 'kind': 'output', 'gpio': 15, 'active_low': True, 'power_on': 'off', 'pulse_ms': 0},
    {'id': 'gate', 'name': 'Gate opener', 'kind': 'output', 'gpio': 16, 'active_low': True, 'power_on': 'off', 'pulse_ms': 800},
    {'id': 'door', 'name': 'Front door', 'kind': 'input', 'gpio': 17, 'pull': 'up', 'invert': False, 'debounce_ms': 30, 'device_class': 'door'},
    {'id': 'doorbell', 'name': 'Doorbell button', 'kind': 'button', 'gpio': 18, 'pull': 'up', 'invert': True, 'debounce_ms': 30, 'long_ms': 800, 'double_ms': 350},
    {'id': 'strip', 'name': 'Shelf LED strip', 'kind': 'pwm', 'gpio': 21, 'pwm_as': 'light', 'freq_hz': 1000, 'min_pct': 0, 'active_low': False},
    {'id': 'battery', 'name': 'Battery voltage', 'kind': 'adc', 'gpio': 4, 'scale': 0.004, 'offset': 0, 'unit': 'V', 'decimals': 2, 'interval_s': 10},
    {'id': 'meter', 'name': 'Electricity meter', 'kind': 'counter', 'gpio': 38, 'pull': 'up', 'per_unit': 1000, 'unit': 'kWh', 'rate_unit': 'W', 'rate_scale': 1000,
     'debounce_ms': 20, 'interval_s': 60, 'offset': 14822.4, 'decimals': 3, 'edge': 'falling'},
]
GPIO_ST = {'relay_1': True, 'gate': False, 'door': False, 'doorbell': False, 'strip': 60, 'battery': 12.41, 'meter': 31842}
I2C_DEVS = [
    {'id': 'living_room', 'name': 'Living room', 'kind': 'bme280', 'address': '0x76', 'interval_s': 30, 't_offset': -0.4, 'h_offset': 0, 'p_offset': 0, 'factor': 1},
    {'id': 'office_co2', 'name': 'Office CO2', 'kind': 'scd4x', 'address': '0x62', 'interval_s': 30, 't_offset': -1.5, 'h_offset': 0, 'p_offset': 0, 'factor': 1},
    {'id': 'hall_light', 'name': 'Hall light level', 'kind': 'bh1750', 'address': '0x23', 'interval_s': 10, 'factor': 1.2},
    {'id': 'solar', 'name': 'Solar charger', 'kind': 'ina226', 'address': '0x40', 'interval_s': 5, 'factor': 1, 'shunt_mohm': 2, 'max_a': 10},
]
I2C_VAL = {'living_room': {'temperature': 21.84, 'humidity': 46.2, 'pressure': 1013.6},
           'office_co2': {'co2': 784, 'temperature': 23.1, 'humidity': 41.8},
           'hall_light': {'illuminance': 312.5},
           'solar': {'voltage': 13.284, 'current': 1.8421, 'power': 24.471}}
I2C_Q = {'temperature': ('Temperature', '°C'), 'humidity': ('Humidity', '%'), 'pressure': ('Pressure', 'hPa'), 'co2': ('CO2', 'ppm'),
         'illuminance': ('Illuminance', 'lx'), 'voltage': ('Voltage', 'V'), 'current': ('Current', 'A'), 'power': ('Power', 'W')}
I2C_PRIMARY = {'bme280': 'temperature', 'scd4x': 'co2', 'bh1750': 'illuminance', 'ina226': 'voltage'}
OW_SENS = [
    {'id': 'boiler_top', 'name': 'Boiler top', 'rom': '28-0000a1b2c3d4', 'resolution': '12', 'offset': 0},
    {'id': 'boiler_bottom', 'name': 'Boiler bottom', 'rom': '28-0000a1b2c3e9', 'resolution': '12', 'offset': 0.2},
    {'id': 'outside', 'name': 'Outside', 'rom': '28-00001f2e3d4c', 'resolution': '11', 'offset': 0},
]
OW_VAL = {'boiler_top': 58.4375, 'boiler_bottom': 41.25, 'outside': 6.125}
RULES = [
    {'id': 'bell_light', 'name': 'Doorbell lights the hall', 'enabled': True, 'trigger': 'press', 'source': 'gpio.doorbell', 'match': 'single',
     'action': 'on', 'target': 'lightremote.living_1', 'when': 'always', 'cooldown_s': 5, 'count': 37, 'fired_at': NOW() - 3600 * 5},
    {'id': 'pump_off', 'name': 'Pump off when ZIGMon is gone', 'enabled': True, 'trigger': 'offline', 'offline_min': 15, 'action': 'off',
     'target': 'gpio.relay_1', 'when': 'always', 'cooldown_s': 0, 'count': 1, 'fired_at': NOW() - 86400 * 9},
    {'id': 'co2_vent', 'name': 'Ventilate above 1200 ppm', 'enabled': True, 'trigger': 'above', 'source': 'i2c.office_co2', 'attr': 'co2', 'threshold': 1200,
     'hysteresis': 150, 'action': 'press', 'target': 'rf433.garden_socket', 'when': 'offline', 'cooldown_s': 600, 'count': 4, 'fired_at': NOW() - 86400},
    {'id': 'night', 'name': 'Strip off at night', 'enabled': False, 'trigger': 'time', 'at': '23:30', 'days': 'daily', 'action': 'off', 'target': 'gpio.strip',
     'when': 'always', 'cooldown_s': 0, 'count': 0, 'fired_at': 0},
]
NETS = {'main_priority': 1, 'net2_ssid': 'Home Wi-Fi upstairs', 'net2_password': 'set (..7k)', 'net2_priority': 2,
        'net3_ssid': 'Phone hotspot', 'net3_password': 'set (..xz)', 'net3_priority': 5, 'net4_ssid': '', 'net4_password': 'not set', 'net4_priority': 4,
        'net5_ssid': '', 'net5_password': 'not set', 'net5_priority': 5, 'switch_back': True, 'switch_back_min': 5}
HEALTH = {'weekly_reboot': False, 'reboot_days': 'sun', 'reboot_at': '04:00', 'watchdog': 'zigmon', 'watchdog_min': 30}
UPLOAD = {'data': b''}


def setup(mode):
    global MODE, ON
    MODE = mode
    ON = mode in ('generic-modules', 'fallback-rules', 'fallback-running', 'fallback-none')
    if not ON:
        NETS.update(net2_ssid='', net3_ssid='')


def f(key, label, type_, **kw):
    d = {'key': key, 'label': label, 'type': type_}
    for k, v in kw.items():
        if k == 'when':
            d['when'] = {'kind': v.split(',')}
        else:
            d[k] = v
    return d


def opts(*pairs):
    return [{'value': v, 'label': l} for v, l in pairs]


SCHEMAS = {
    'gpio': [f('enabled', 'Enabled', 'bool'), f('items', 'Pins', 'objects', item_label='pin', max_items=16, can_add=True, web=False, item_fields=[
        f('id', 'ID', 'text', readonly=True), f('name', 'Name', 'text', max_len=32),
        f('kind', 'Kind', 'select', default='output', options=opts(('output', 'Output (relay)'), ('input', 'Input (contact)'), ('button', 'Button'),
                                                                    ('pwm', 'PWM (dimmer, fan)'), ('adc', 'Analog input'), ('counter', 'Pulse counter'))),
        f('gpio', 'GPIO', 'number', min=0, max=48),
        f('active_low', 'Active low', 'bool', help='The load is on when the pin is LOW (most relay boards)', when='output,pwm'),
        f('power_on', 'At power-up', 'select', options=opts(('off', 'Off'), ('on', 'On'), ('last', 'As it was')), when='output'),
        f('pulse_ms', 'Pulse', 'number', min=0, max=3600000, unit='ms', help='On for this long, then off by itself. 0 = no pulse', when='output'),
        f('pull', 'Pull', 'select', options=opts(('up', 'Pull-up (to GND)'), ('down', 'Pull-down (to 3.3 V)'), ('none', 'None (external)')), when='input,button,counter'),
        f('invert', 'Invert', 'bool', help='True when the pin is LOW', when='input,button'),
        f('debounce_ms', 'Debounce', 'number', min=0, max=1000, unit='ms', when='input,button,counter'),
        f('device_class', 'Shows as', 'select', options=opts(('', 'State'), ('door', 'Door'), ('window', 'Window'), ('motion', 'Motion'), ('moisture', 'Water leak')), when='input'),
        f('long_ms', 'Long press', 'number', min=300, max=10000, unit='ms', when='button'),
        f('double_ms', 'Double press', 'number', min=0, max=1500, unit='ms', when='button'),
        f('pwm_as', 'Drives', 'select', options=opts(('light', 'A dimmable light'), ('fan', 'A fan (level in %)')), when='pwm'),
        f('freq_hz', 'PWM frequency', 'number', min=100, max=40000, unit='Hz', when='pwm'),
        f('min_pct', 'Lowest level', 'number', min=0, max=100, unit='%', when='pwm'),
        f('scale', 'Scale', 'number', step=0.0001, help='value = mV x scale + offset', when='adc'),
        f('offset', 'Offset', 'number', step=0.001, when='adc,counter'),
        f('unit', 'Unit', 'text', max_len=8, when='adc,counter'),
        f('decimals', 'Decimals', 'number', min=0, max=4, when='adc,counter'),
        f('interval_s', 'Every', 'number', min=1, max=3600, unit='s', when='adc,counter'),
        f('per_unit', 'Impulses per unit', 'number', step=0.001, when='counter'),
        f('rate_unit', 'Rate unit', 'text', max_len=8, when='counter'),
        f('rate_scale', 'Rate scale', 'number', step=0.001, when='counter'),
        f('edge', 'Count on', 'select', options=opts(('falling', 'Falling edge (to GND)'), ('rising', 'Rising edge')), when='counter')])],
    'i2c': [f('enabled', 'Enabled', 'bool'), f('sda', 'SDA', 'number', min=-1, max=48, help='On an ESP32-S3 DevKitC: 8. -1 = none'),
            f('scl', 'SCL', 'number', min=-1, max=48, help='On an ESP32-S3 DevKitC: 9. -1 = none'),
            f('khz', 'Bus speed', 'select', options=opts(('100', '100 kHz'), ('400', '400 kHz'))),
            f('devices', 'Devices', 'objects', item_label='device', max_items=12, can_add=True, web=False, item_fields=[
                f('id', 'ID', 'text', readonly=True), f('name', 'Name', 'text', max_len=32),
                f('kind', 'Sensor', 'select', options=opts(('bme280', 'BME280 (temperature, humidity, pressure)'), ('bmp280', 'BMP280'), ('bme680', 'BME680'),
                                                           ('sht3x', 'SHT3x'), ('sht4x', 'SHT4x'), ('aht20', 'AHT20'), ('bh1750', 'BH1750 (illuminance)'),
                                                           ('veml7700', 'VEML7700'), ('scd4x', 'SCD40/SCD41 (CO2)'), ('sgp40', 'SGP40'), ('ina219', 'INA219'), ('ina226', 'INA226'))),
                f('address', 'Address', 'text', max_len=4, help='In hex: 0x76'),
                f('interval_s', 'Every', 'number', min=1, max=3600, unit='s'),
                f('t_offset', 'Temperature offset', 'number', min=-20, max=20, unit='°C', step=0.1, when='bme280,bmp280,bme680,sht3x,sht4x,aht20,scd4x'),
                f('h_offset', 'Humidity offset', 'number', min=-50, max=50, unit='%', step=0.1, when='bme280,bme680,sht3x,sht4x,aht20,scd4x'),
                f('p_offset', 'Pressure offset', 'number', min=-100, max=100, unit='hPa', step=0.1, when='bme280,bmp280,bme680'),
                f('factor', 'Calibration factor', 'number', min=0.01, max=100, step=0.001),
                f('shunt_mohm', 'Shunt', 'number', min=0.1, max=100000, unit='mΩ', step=0.1, when='ina219,ina226'),
                f('max_a', 'Largest current', 'number', min=0.01, max=100, unit='A', step=0.01, when='ina219,ina226')])],
    'onewire': [f('enabled', 'Enabled', 'bool'), f('pin', 'Data GPIO', 'number', min=-1, max=48, help='With 4.7 kΩ to 3.3 V. DevKitC: 14'),
                f('interval_s', 'Every', 'number', min=5, max=3600, unit='s'),
                f('sensors', 'Sensors', 'objects', item_label='sensor', max_items=12, can_add=True, web=False, item_fields=[
                    f('id', 'ID', 'text', readonly=True), f('name', 'Name', 'text', max_len=32), f('rom', 'ROM id', 'text', max_len=16),
                    f('resolution', 'Resolution', 'select', options=opts(('9', '9 bits (0.5 °C)'), ('10', '10 bits'), ('11', '11 bits'), ('12', '12 bits (0.0625 °C)'))),
                    f('offset', 'Offset', 'number', min=-20, max=20, unit='°C', step=0.1)])],
    'localrules': [f('enabled', 'Enabled', 'bool'), f('allow_locks', 'Allow locks', 'bool', help='Off by default.'),
                   f('offline_s', 'ZIGMon offline after', 'number', min=30, max=3600, unit='s'),
                   f('rules', 'Rules', 'objects', item_label='rule', max_items=24, can_add=True, web=False, item_fields=[])],
}
INFO = {'gpio': ('GPIO', 'switch'), 'i2c': ('I2C sensors', 'thermo'), 'onewire': ('1-Wire', 'thermo'), 'localrules': ('Local rules', 'bolt')}


def modules():
    out = []
    for mid, (name, ic) in INFO.items():
        ov = {'gpio': '2 outputs, 2 inputs, 3 other', 'i2c': 'SDA 8, SCL 9: 4 of 4 devices answering', 'onewire': 'GPIO 14: 3 of 3 sensors answering',
              'localrules': '4 rules, 3 enabled'}[mid]
        out.append({'id': mid, 'name': name, 'version': '1.0.0', 'icon': ic, 'enabled': ON,
                    'overview': {'text': ov, 'level': 'ok'} if ON else {'text': 'Off', 'level': 'info'}})
    return out


def entities():
    if not ON:
        return []
    out = []
    for it in GPIO_ITEMS:
        t = {'output': 'switch', 'input': 'binary_sensor', 'button': 'binary_sensor', 'pwm': 'light', 'adc': 'sensor', 'counter': 'sensor'}[it['kind']]
        e = {'id': 'gpio.' + it['id'], 'module': 'gpio', 'type': t, 'name': it['name'], 'actions': [], 'attrs': [], 'confirm': []}
        if t == 'switch':
            e['actions'] = ['on', 'off', 'toggle']
        if t == 'light':
            e['actions'] = ['on', 'off', 'toggle', 'set', 'step']
            e['attrs'] = [{'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100}]
        if it['kind'] == 'counter':
            e['unit'] = 'kWh'
            e['attrs'] = [{'key': 'total', 'label': 'Total', 'type': 'number', 'unit': 'kWh'}, {'key': 'rate', 'label': 'Rate', 'type': 'number', 'unit': 'W'}]
        if it['kind'] == 'adc':
            e['unit'] = 'V'
        if MODE.startswith('fallback-') and it['kind'] in ('input', 'button'):
            e['device_class'] = it.get('device_class') or 'button' if it['kind'] == 'button' else it.get('device_class') or ''   # PROTOCOL.md 16.3
        out.append(e)
    for d in I2C_DEVS:
        out.append({'id': 'i2c.' + d['id'], 'module': 'i2c', 'type': 'sensor', 'name': d['name'], 'actions': [], 'confirm': [],
                    'unit': I2C_Q[I2C_PRIMARY[d['kind']]][1], 'value_attr': I2C_PRIMARY[d['kind']],
                    'attrs': [{'key': k, 'label': I2C_Q[k][0], 'type': 'number', 'unit': I2C_Q[k][1]} for k in I2C_VAL[d['id']]]})
    for s in OW_SENS:
        out.append({'id': 'onewire.' + s['id'], 'module': 'onewire', 'type': 'sensor', 'name': s['name'], 'actions': [], 'confirm': [], 'unit': '°C',
                    'value_attr': 'temperature', 'attrs': [{'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'}]})
    for r in RULES:
        out.append({'id': 'localrules.' + r['id'], 'module': 'localrules', 'type': 'switch', 'name': r['name'], 'actions': ['on', 'off', 'toggle', 'run'],
                    'attrs': [], 'confirm': []})
    return out


def states():
    if not ON:
        return {}
    st = {}
    for it in GPIO_ITEMS:
        v = GPIO_ST[it['id']]
        a = {'pin': it['gpio']}
        if it['kind'] == 'output':
            val = 'on' if v else 'off'
        elif it['kind'] == 'pwm':
            val = 'on' if v else 'off'
            a['brightness'] = v
        elif it['kind'] == 'adc':
            val = v
            a['mv'] = int(v / it['scale'])
        elif it['kind'] == 'counter':
            val = round(v / it['per_unit'] + it['offset'], 3)
            a.update(total=val, rate=1840.0, pulses=v)
        elif it['kind'] == 'button':
            val = v
            a.update(press='double', presses=12, last_press=T0 - 420)
        else:
            val = v
            a['last_change'] = T0 - 1800
        st['gpio.' + it['id']] = {'available': True, 'value': val, 'busy': False, 'attrs': a, 'last': None}
    for d in I2C_DEVS:
        vals = dict(I2C_VAL[d['id']], last_seen=T0 - 12)
        st['i2c.' + d['id']] = {'available': True, 'value': vals[I2C_PRIMARY[d['kind']]], 'busy': False, 'attrs': vals, 'last': None}
    for s in OW_SENS:
        st['onewire.' + s['id']] = {'available': s['id'] != 'outside' or True, 'value': OW_VAL[s['id']], 'busy': False,
                                    'attrs': {'temperature': OW_VAL[s['id']], 'last_seen': T0 - 20}, 'last': None}
    for r in RULES:
        st['localrules.' + r['id']] = {'available': True, 'value': 'on' if r['enabled'] else 'off', 'busy': False,
                                       'attrs': {'count': r['count'], 'fired_at': r['fired_at']}, 'last': None}
    return st


def settings(mid):
    if mid == 'gpio':
        return {'enabled': ON, 'items': GPIO_ITEMS, 'problem': '', 'max_items': 16, 'adc_pins': 'GPIO 1-10 (ADC1)'}
    if mid == 'i2c':
        return {'enabled': ON, 'sda': 8, 'scl': 9, 'khz': '100', 'devices': I2C_DEVS, 'bus_ok': ON, 'bus_problem': '', 'max_items': 12}
    if mid == 'onewire':
        return {'enabled': ON, 'pin': 14, 'interval_s': 30, 'sensors': OW_SENS, 'problem': '', 'max_items': 12}
    out = {'enabled': ON, 'allow_locks': False, 'offline_s': 180, 'rules': RULES, 'zigmon_offline': MODE == 'fallback-running', 'max_items': 24}
    if MODE.startswith('fallback-'):
        out['from_zigmon'] = fallback()
    return out


# (PROTOCOL.md 20) the fallback rules ZIGMon sent, as core_fallback.cpp's json() says them
FALLBACK = [
    {'id': 'b_3f2a91c0', 'name': 'Doorbell button single pres…', 'on': 'press', 'src': 'gpio.doorbell', 'press': 'press', 'do': 'toggle',
     'target': {'entity': 'gpio.relay_1'}},
    {'id': 'b_77e0d1aa', 'name': 'Doorbell button double pres…', 'on': 'press', 'src': 'gpio.doorbell', 'press': 'double_press', 'do': 'toggle',
     'target': {'shelly': '192.0.2.31', 'ch': 0, 'gen': 2}},
    {'id': 'r_5c19e0b2', 'name': 'Front door = 1 → switch on…', 'on': 'cond', 'src': 'gpio.door', 'attr': '', 'op': '==', 'value': 1, 'do': 'on',
     'target': {'entity': 'lightremote.living_1'}, 'cooldown_s': 60},
    {'id': 'r_9a0b7f13', 'name': 'Front door = 0 → switch off…', 'on': 'cond', 'src': 'gpio.door', 'attr': '', 'op': '==', 'value': 0, 'do': 'off',
     'target': {'entity': 'lightremote.living_1'}, 'wait_s': 120},
    {'id': 'r_c2d4e6f8', 'name': 'Living room temperature ≥ 2…', 'on': 'cond', 'src': 'i2c.living_room', 'attr': 'temperature', 'op': '>=', 'value': 26,
     'do': 'off', 'target': {'shelly': 'heater-plug.lan', 'ch': 1, 'gen': 1}, 'cooldown_s': 900},
]


def fallback():
    if MODE == 'fallback-none':
        return {'rules_n': 0, 'max': 32, 'hash': '', 'active': False, 'grace_s': 60, 'received_at': 0, 'stored': False, 'outages': 0,
                'paired': True, 'pending': 0, 'rules': [], 'fired': []}
    run = MODE == 'fallback-running'
    return {'rules_n': len(FALLBACK), 'max': 32, 'hash': '9f1c2b3a4d5e6f70', 'active': run, 'grace_s': 60, 'received_at': T0 - 3600 * 26,
            'stored': True, 'outages': 1 if run else 0, 'paired': True, 'pending': 1 if run else 0, 'rules': FALLBACK,
            'fired': [{'at': T0 - 420, 'rule': FALLBACK[1]['id'], 'name': FALLBACK[1]['name'], 'do': 'toggle', 'target': '192.0.2.31', 'ok': True, 'msg': 'done'},
                      {'at': T0 - 95, 'rule': FALLBACK[0]['id'], 'name': FALLBACK[0]['name'], 'do': 'toggle', 'target': 'gpio.relay_1', 'ok': True, 'msg': 'toggle gpio.relay_1'},
                      {'at': T0 - 30, 'rule': FALLBACK[4]['id'], 'name': FALLBACK[4]['name'], 'do': 'off', 'target': 'heater-plug.lan', 'ok': False,
                       'msg': 'no answer from heater-plug.lan'}] if run else []}


def module_answer(mid):
    name, ic = INFO[mid]
    ents = [e for e in entities() if e['module'] == mid]
    return {'ok': True, 'module': {'id': mid, 'name': name, 'version': '1.0.0', 'icon': ic, 'enabled': ON}, 'schema': {'settings': SCHEMAS[mid]},
            'settings': settings(mid), 'items': [], 'entities': ents, 'states': {k: v for k, v in states().items() if k.startswith(mid + '.')}, 'discover': {}}


def health():
    safe = MODE == 'safemode'
    return {'ok': True, 'settings': HEALTH, 'safe_mode': safe,
            'safe_reason': 'the last 3 starts ended within a minute, the last by a crash (panic)' if safe else '',
            'last_reset': 'a crash (panic)' if safe else 'restart', 'early_crashes': 3 if safe else 0, 'watchdog_streak': 0,
            'watchdog_missing_s': 0, 'watchdog_wait_s': 1800}


def preview():
    return {'ok': True, 'source': {'id': 'a1b2c3d4e5f6', 'name': 'Hall gateway', 'fw': '1.3.0', 'board': 'generic', 'created': NOW() - 86400 * 2},
            'same_gateway': True, 'board': 'generic', 'same_board': True, 'secrets': 'locked', 'secret_entries': 6,
            'sections': [
                {'id': 'zgw', 'title': 'Network, names, time and the admin password', 'here': True, 'entries': 31, 'secrets': 0,
                 'diff': {'same': 29, 'changed': 2, 'new': 0, 'gone': 0}, 'changes': 2, 'pins': [], 'flagged': False},
                {'id': 'zgw_wifi', 'title': 'More Wi-Fi networks', 'here': True, 'entries': 11, 'secrets': 0, 'diff': {'same': 11, 'changed': 0, 'new': 0, 'gone': 0},
                 'changes': 0, 'pins': [], 'flagged': False},
                {'id': 'm_gpio', 'title': 'GPIO', 'module': 'gpio', 'here': True, 'entries': 10, 'secrets': 0, 'diff': {'same': 8, 'changed': 1, 'new': 1, 'gone': 0},
                 'changes': 2, 'pins': [{'gpio': 15, 'role': 'Garden pump'}, {'gpio': 16, 'role': 'Gate opener'}], 'flagged': False},
                {'id': 'm_ir', 'title': 'Infrared', 'module': 'ir', 'here': True, 'entries': 14, 'secrets': 0, 'diff': {'same': 14, 'changed': 0, 'new': 0, 'gone': 0},
                 'changes': 0, 'pins': [{'gpio': 4, 'role': 'IR LED'}], 'flagged': False},
                {'id': 'm_yeelock', 'title': 'Yeelock locks', 'module': 'yeelock', 'here': True, 'entries': 3, 'secrets': 0,
                 'diff': {'same': 3, 'changed': 0, 'new': 0, 'gone': 0}, 'changes': 0, 'pins': [], 'flagged': False},
                {'id': 'zigmon', 'title': 'The ZIGMon pairing', 'here': True, 'entries': 0, 'secrets': 0, 'pairing': True, 'locked': True}]}


def api(p, body, raw=None, query=''):
    """(code, answer) for a route of these, or None."""
    if p == '/command' and body is not None:
        # (live updates) an output switched, a rule switched: the next /state shows it
        eid, act = str(body.get('entity') or ''), str(body.get('action') or '')
        if eid.startswith('gpio.') and isinstance(GPIO_ST.get(eid[5:]), bool) and act in ('on', 'off', 'toggle'):
            k = eid[5:]
            GPIO_ST[k] = (not GPIO_ST[k]) if act == 'toggle' else act == 'on'
            return 202, {'ok': True, 'job': 'jdeadbeef'}
        for r in RULES:
            if eid == 'localrules.' + r['id'] and act in ('on', 'off'):
                r['enabled'] = act == 'on'
                return 202, {'ok': True, 'job': 'jdeadbeef'}
        if eid == 'gpio.meter' and act == 'pulse':     # the meter's pulses (the test's)
            GPIO_ST['meter'] += 50
            return 202, {'ok': True, 'job': 'jdeadbeef'}
    m = None
    for mid in INFO:
        if p == '/m/' + mid:
            return 200, module_answer(mid)
        if p.startswith('/m/' + mid + '/'):
            m = mid
    if m:
        sub = p[len('/m/' + m):]
        if sub == '/x/pins':
            return 200, {'ok': True, 'pins': [{'gpio': 48, 'module': 'led', 'role': 'RGB LED'}, {'gpio': 4, 'module': 'ir', 'role': 'send'}]}
        if sub == '/x/scan':
            if body is not None:
                return 202, {'ok': True, 'running': True}
            if m == 'i2c':
                return 200, {'ok': True, 'running': False, 'at': NOW(), 'found': [
                    {'addr': 0x23, 'hex': '0x23', 'suggest': 'bh1750', 'name': 'BH1750', 'what': 'illuminance', 'candidates': ['bh1750'], 'known': True},
                    {'addr': 0x3c, 'hex': '0x3c', 'suggest': '', 'name': '', 'what': '', 'candidates': [], 'known': False},
                    {'addr': 0x40, 'hex': '0x40', 'suggest': 'ina226', 'name': 'INA226', 'what': 'voltage, current, power', 'candidates': ['ina219', 'ina226'], 'known': True},
                    {'addr': 0x44, 'hex': '0x44', 'suggest': 'sht4x', 'name': 'SHT4x', 'what': 'temperature, humidity', 'candidates': ['sht3x', 'sht4x', 'ina219', 'ina226'], 'known': False},
                    {'addr': 0x62, 'hex': '0x62', 'suggest': 'scd4x', 'name': 'SCD40/SCD41', 'what': 'CO2, temperature, humidity', 'candidates': ['scd4x'], 'known': True},
                    {'addr': 0x76, 'hex': '0x76', 'suggest': 'bme280', 'name': 'BME280', 'what': 'temperature, humidity, pressure', 'candidates': ['bme280', 'bmp280', 'bme680'], 'known': True}]}
            return 200, {'ok': True, 'running': False, 'at': NOW(), 'found': [dict(rom=s['rom'], family=0x28, ds18b20=True, known=True, name=s['name']) for s in OW_SENS]
                         + [{'rom': '28-00004c5d6e7f', 'family': 0x28, 'ds18b20': True, 'known': False}]}
        if sub == '/x/entities':
            ents = [e for e in entities() if e['module'] != 'localrules'] + [
                {'id': 'lightremote.living_1', 'name': 'Sofa lamp', 'type': 'light', 'module': 'lightremote', 'actions': ['on', 'off', 'toggle', 'night']},
                {'id': 'rf433.garden_socket', 'name': 'Garden socket', 'type': 'switch', 'module': 'rf433', 'actions': ['on', 'off']},
                {'id': 'ir.tv_power', 'name': 'TV power', 'type': 'button', 'module': 'ir', 'actions': ['press']}]
            for e in ents:
                e['attrs'] = [a['key'] for a in e.get('attrs') or [] if isinstance(a, dict) and a.get('type') == 'number']
            return 200, {'ok': True, 'entities': ents, 'allow_locks': False, 'zigmon_offline': False}
        if sub == '/x/events':
            return 200, {'ok': True, 'events': [{'seq': 7, 'entity': 'gpio.doorbell', 'kind': 'double', 'ago_s': 4}], 'last': 7}
        if sub == '/x/run':
            return 200, {'ok': True, 'msg': 'on lightremote.living_1'}
        if sub == '/x/counter':
            return 200, {'ok': True}
        if sub == '/settings' and body is not None:
            global ON
            if 'enabled' in body:
                ON = bool(body['enabled'])
            key = {'gpio': 'items', 'i2c': 'devices', 'onewire': 'sensors', 'localrules': 'rules'}[m]
            if key in body:
                lst = {'gpio': GPIO_ITEMS, 'i2c': I2C_DEVS, 'onewire': OW_SENS, 'localrules': RULES}[m]
                new = []
                for x in body[key]:
                    x = dict(x)
                    x.setdefault('id', ''.join(c if c.isalnum() else '_' for c in x.get('name', 'x').lower())[:16])
                    new.append(x)
                lst[:] = new
            return 200, {'ok': True}
        if sub == '/enabled' and body is not None:
            ON = bool(body.get('enabled'))
            return 200, {'ok': True, 'enabled': ON, 'reboot': False}
    if p == '/wifi/nets':
        if body is not None:
            NETS.update({k: v for k, v in body.items() if not k.endswith('_password')})
        nets = [{'n': 1, 'ssid': 'Home Wi-Fi', 'priority': NETS['main_priority'], 'password': 'set (..42)', 'main': True, 'current': True, 'joining': False, 'fails': 0, 'retry_in': 0}]
        for i in range(2, 6):
            if NETS['net%d_ssid' % i]:
                nets.append({'n': i, 'ssid': NETS['net%d_ssid' % i], 'priority': NETS['net%d_priority' % i], 'password': NETS['net%d_password' % i],
                             'main': False, 'current': False, 'joining': False, 'fails': 1 if i == 3 else 0, 'retry_in': 24 if i == 3 else 0})
        return 200, {'ok': True, 'settings': NETS, 'networks': nets, 'active': len(nets) > 1}
    if p == '/recovery':
        if body is not None:
            HEALTH.update(body)
        return 200, health()
    if p == '/recovery/leave-safe':
        return 200, {'ok': True, 'rebooting': True}
    if p == '/backup/info':
        return 200, {'ok': True, 'config_hash': '9f2c41d07a3be55c18d9a0e4b7c6f2a1d3e5f7a9b1c3d5e7f9a1b3c5d7e9f1a3', 'entries': 142, 'upload_cap': 98304, 'format': 1}
    if p == '/backup/export' and (body or {}).get('plain'):
        # (1.6.1) the plain export: the admin password again and "plaintext" typed
        if (body or {}).get('confirm') != 'plaintext':
            return 400, {'error': 'type plaintext to confirm'}
        if (body or {}).get('password') != 'correct horse':
            return 403, {'error': 'wrong password'}
        return 200, {'zgw_backup': 1, 'plain': True, 'gateway': {'id': 'a1b2c3d4e5f6', 'name': 'Hall gateway', 'fw': '1.6.1', 'board': 'generic'},
                     'created': NOW(), 'warning': 'Every secret here is in plain text.', 'sections': [], 'secrets_plain': [],
                     'readable': [{'module': 'gateway', 'items': [{'item': 'Wi-Fi', 'ssid': 'Example', 'password': 'not-a-real-one'}]}]}
    if p == '/backup/export':
        return 200, {'zgw_backup': 1, 'gateway': {'id': 'a1b2c3d4e5f6', 'name': 'Hall gateway', 'fw': '1.3.0', 'board': 'generic'}, 'created': NOW(),
                     'secrets': bool((body or {}).get('secrets')), 'sections': []}
    if p == '/backup/chunk':
        UPLOAD['data'] = raw or b''
        return 200, {'ok': True, 'received': len(UPLOAD['data'])}
    if p == '/backup/preview':
        pv = preview()
        if b'"plain": true' in (UPLOAD.get('data') or b'') or b'"plain":true' in (UPLOAD.get('data') or b''):
            pv['plain'] = True
            pv['secrets'] = 'open'
        if (body or {}).get('passphrase'):
            pv['secrets'] = 'open' if body['passphrase'] == 'correct horse' else 'wrong'
            if pv['secrets'] == 'open':
                pv['sections'][-1].update(locked=False, secrets=2)
                pv['sections'][0].update(secrets=4)
        return 200, pv
    if p in ('/backup/apply', '/backup/clear'):
        return 200, {'ok': True, 'reboot': True}
    return None
