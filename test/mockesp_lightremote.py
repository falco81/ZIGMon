#!/usr/bin/env python3
"""The Light remotes module of firmware 1.2.0 (esp32/PROTOCOL.md section 11.9), faked for ZIGMon's side:
a subclass of mockesp_modules.ModuleGateway that carries the module "lightremote" beside the four of 1.1.0.

    lightremote   each zone of a remote a "light" (on/off, brightness %, colour temperature in mired, hue,
                  saturation, colour #rrggbb, night/white as its features say; the state assumed), learned
                  raw keys as "button"s; keys heard from a remote: lr_received events and a state event

Off by default, switched at once ("added"/"removed"). Its remotes:
    living    a cloned Mi-Light RGB+CCT remote, zones 1-2 ("Sofa", "Dining")  - needs the nRF24L01+
    bedroom   a BLE lamp paired with an id of our own (no nRF24 needed)
What the tests turn: lr_on, lr (the settings: nrf24, ble, remotes), lr_cmds (every command a light or key
was sent), lr_hear(remote_id, zone, key, value=None) - the original remote pressed.
"""
import json
import secrets
import threading
import time

import mockesp_modules

MID = 'lightremote'
FEAT = {
    'milight_rgb_cct': ['onoff', 'brightness', 'brightness_step', 'color_temp', 'color_temp_step', 'color', 'saturation',
                        'night', 'white', 'full', 'half', 'modes', 'pair'],
    'ble_lamp': ['onoff', 'brightness', 'brightness_step', 'color_temp', 'color_temp_step', 'night', 'full', 'half', 'pair'],
}


class LightGateway(mockesp_modules.ModuleGateway):
    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.2.0')
        self.lr_on = False
        self.lr = {'nrf24': True, 'ble': True, 'repeats': 20, 'report': True, 'remotes': [
            {'id': 'living', 'name': 'Living room', 'protocol': 'milight_rgb_cct', 'remote_id': '0x1a2b', 'zones': 2,
             'zone_names': ['Sofa', 'Dining'], 'cloned': True},
            {'id': 'bedroom', 'name': 'Bedroom ceiling', 'protocol': 'ble_lamp', 'remote_id': '0x5a1d2c3b', 'zones': 1,
             'zone_names': [], 'cloned': False, 'variant': 'lampsmart_v1'}]}
        self.lr_cmds = []
        self.lr_lights = {}
        mockesp_modules.ModuleGateway.__init__(self, port, **kw)

    # -- the lights --
    def lr_entities(self):
        if not self.lr_on:
            return []
        out = []
        for r in self.lr['remotes']:
            if r['protocol'] not in FEAT or (r['protocol'] != 'ble_lamp' and not self.lr['nrf24']) \
                    or (r['protocol'] == 'ble_lamp' and not self.lr['ble']):
                continue
            f = FEAT[r['protocol']]
            for z in range(1, r['zones'] + 1):
                name = (r['zone_names'][z - 1] if z - 1 < len(r['zone_names']) and r['zone_names'][z - 1] else
                        r['name'] if r['zones'] == 1 else '%s %d' % (r['name'], z))
                acts = ['on', 'off', 'toggle', 'set', 'step'] + [a for a in ('night', 'white', 'full', 'half') if a in f] + \
                    (['mode', 'speed_up', 'speed_down'] if 'modes' in f else []) + ['pair', 'unpair']
                attrs = [{'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100, 'step': 1},
                         {'key': 'color_temp', 'label': 'Colour temperature', 'type': 'number', 'unit': 'mired', 'min': 153,
                          'max': 370, 'step': 1}]
                if 'color' in f:
                    attrs += [{'key': 'hue', 'label': 'Hue', 'type': 'number', 'unit': '°', 'min': 0, 'max': 359, 'step': 1},
                              {'key': 'saturation', 'label': 'Saturation', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100,
                               'step': 1},
                              {'key': 'color', 'label': 'Colour', 'type': 'color'}]
                attrs.append({'key': 'mode', 'label': 'Mode', 'type': 'select',
                              'options': ['white', 'color', 'night'] if 'color' in f else ['white', 'night']})
                attrs.append({'key': 'assumed', 'label': 'Assumed', 'type': 'bool'})
                out.append({'id': '%s.%s_%d' % (MID, r['id'], z), 'module': MID, 'type': 'light', 'name': name,
                            'actions': acts, 'attrs': attrs, 'features': f, 'protocol': r['protocol'],
                            'remote': r['remote_id'], 'zone': z, 'assumed': True, 'confirm': []})
        return out

    def lr_state(self, eid):
        if eid not in self.lr_lights:
            self.lr_lights[eid] = {'available': True, 'value': 'off', 'busy': False, 'last': None,
                                   'attrs': {'brightness': 100, 'color_temp': 250, 'kelvin': 4000, 'hue': 0, 'saturation': 100,
                                             'color': '#ff0000', 'mode': 'white', 'night': False, 'assumed': True,
                                             'heard': None, 'source': 'none'}}
        return self.lr_lights[eid]

    def _mod_sync(self):
        mockesp_modules.ModuleGateway._mod_sync(self)
        with self.lock:
            self.entities = [e for e in self.entities if e.get('module') != MID]
            for k in list(self.states):
                if k.startswith(MID + '.'):
                    del self.states[k]
            for e in self.lr_entities():
                self.entities.append(e)
                self.states[e['id']] = self.lr_state(e['id'])

    def describe_modules(self):
        mods = [m for m in mockesp_modules.ModuleGateway.describe_modules(self) if m['id'] != MID]
        mods.append({'id': MID, 'name': 'Light remotes', 'version': '1.0.0',
                     'description': 'Lamps of 2.4 GHz remotes and BLE lamps: clones the remote or pairs its own ID '
                                    '(nRF24L01+ optional)', 'enabled': self.lr_on, 'entities': self.lr_entities()})
        return mods

    def config_sections(self):
        return mockesp_modules.ModuleGateway.config_sections(self) + [{'id': MID, 'title': 'Light remotes', 'fields': [
            {'key': 'enabled', 'label': 'Enabled', 'type': 'bool', 'value': self.lr_on},
            {'key': 'nrf24', 'label': 'nRF24L01+', 'type': 'bool', 'value': self.lr['nrf24']},
            {'key': 'ble', 'label': 'BLE', 'type': 'bool', 'value': self.lr['ble']},
            {'key': 'repeats', 'label': 'Repeats per command', 'type': 'number', 'value': self.lr['repeats'], 'min': 1, 'max': 100},
            {'key': 'remotes', 'label': 'Remotes', 'type': 'objects', 'max_items': 8, 'item_label': 'remote',
             'item_fields': [{'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True},
                             {'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                             {'key': 'protocol', 'label': 'Protocol', 'type': 'select', 'default': 'ble_lamp',
                              'options': [{'value': 'milight_rgb_cct', 'label': 'Mi-Light RGB+CCT'},
                                          {'value': 'ble_lamp', 'label': 'BLE lamp'}]},
                             {'key': 'remote_id', 'label': 'Remote ID', 'type': 'text', 'max_len': 10},
                             {'key': 'zones', 'label': 'Zones', 'type': 'number', 'min': 1, 'max': 8, 'default': 1},
                             {'key': 'zone_names', 'label': 'Zone names', 'type': 'list', 'max_items': 8, 'max_len': 24},
                             {'key': 'cloned', 'label': 'Cloned', 'type': 'bool', 'readonly': True}],
             'value': [{k: r.get(k) for k in ('id', 'name', 'protocol', 'remote_id', 'zones', 'zone_names', 'cloned')}
                       for r in self.lr['remotes']]}]}]

    # -- the original remote pressed --
    def lr_hear(self, remote_id, zone, key, value=None):
        r = next(x for x in self.lr['remotes'] if x['remote_id'] == remote_id)
        eid = '%s.%s_%d' % (MID, r['id'], zone)
        code = {'protocol': r['protocol'], 'remote': remote_id, 'zone': zone, 'key': key}
        if value is not None:
            code['value'] = value
        if eid in self.states:
            self._apply(eid, key, value, 'heard')
            self.push(eid, 'state')
        self._received('lr_received', MID, code, {'light': eid} if eid in self.states else {})

    def _apply(self, eid, action, value, source):
        st = self.lr_state(eid)
        a = st['attrs']
        if action in ('on', 'off'):
            st['value'] = action
        elif action == 'toggle':
            st['value'] = 'off' if st['value'] == 'on' else 'on'
        elif action in ('night', 'white'):
            st['value'], a['mode'] = 'on', action
        elif action in ('full', 'half'):
            st['value'], a['brightness'], a['mode'] = 'on', 100 if action == 'full' else 50, 'white'
        elif action == 'bright_up':
            st['value'], a['brightness'] = 'on', min(100, a['brightness'] + 10)
        elif action == 'bright_down':
            st['value'], a['brightness'] = 'on', max(1, a['brightness'] - 10)
        elif action in ('bright', 'brightness'):
            a['brightness'] = int(value)
            st['value'] = 'on' if value else 'off'
        elif action in ('ct', 'color_temp'):
            a['color_temp'], a['kelvin'], a['mode'], st['value'] = int(value), int(round(1e6 / int(value))), 'white', 'on'
        elif action == 'hue':
            a['hue'], a['mode'], st['value'] = int(value), 'color', 'on'
        elif action == 'saturation':
            a['saturation'], a['mode'], st['value'] = int(value), 'color', 'on'
        elif action == 'color':
            a['color'], a['mode'], st['value'] = value, 'color', 'on'
        elif action == 'mode':
            a['mode'], st['value'] = value, 'on'
        a['night'] = a['mode'] == 'night' and st['value'] == 'on'
        a['source'] = source
        if source == 'heard':
            a['heard'] = int(time.time())

    # -- answering --
    def handle(self, h, method):
        from urllib.parse import urlsplit
        import io
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        try:
            body = json.loads(raw) if raw and what != 'firmware/chunk' else {}
        except ValueError:
            body = {}
        body = body if isinstance(body, dict) else {}
        mine = (what == 'config' and method == 'POST' and body.get('section') == MID) or \
               (what == 'command' and method == 'POST' and str(body.get('entity') or '').startswith(MID + '.'))
        if not mine:
            return mockesp_modules.ModuleGateway.handle(self, h, method)
        self.requests.append((method, h.path))
        nonce = self._check(h, method, raw)
        if nonce is None:
            return None
        if what == 'config':
            vals = body.get('values') if isinstance(body.get('values'), dict) else {}
            self.module_posts.append((MID, json.loads(json.dumps(vals))))
            if 'repeats' in vals and not (isinstance(vals['repeats'], int) and 1 <= vals['repeats'] <= 100):
                return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': {'repeats': 'repeats: 1 to 100'}}, nonce)
            on = vals.pop('enabled', self.lr_on)
            for k in ('nrf24', 'ble', 'repeats', 'report'):
                if k in vals:
                    self.lr[k] = vals[k]
            changed = on != self.lr_on or 'nrf24' in vals or 'ble' in vals
            self.lr_on = on
            self._mod_sync()
            if changed:
                with self.cond:
                    self.seq += 1
                    self.events.append({'seq': self.seq, 'what': 'added' if on else 'removed', 'at': int(time.time())})
                    self.cond.notify_all()
            return self.answer(h, 200, {'ok': True, 'applied': dict(vals, enabled=on), 'pending': None}, nonce)
        ent = next((e for e in self.entities if e['id'] == body.get('entity')), None)
        if ent is None:
            return self.answer(h, 404, {'ok': False, 'error': 'unknown entity'}, nonce)
        action, args = body.get('action'), body.get('args') if isinstance(body.get('args'), dict) else {}
        if action not in ent['actions']:
            return self.answer(h, 400, {'ok': False, 'error': 'unknown action'}, nonce)
        self.lr_cmds.append((ent['id'], action, json.loads(json.dumps(args))))
        if action in ('set', 'step'):
            attr = args.get('attr', 'brightness')
            v = args.get('delta' if action == 'step' and 'delta' in args else 'value')
            lim = {'brightness': (0, 100), 'color_temp': (153, 370), 'hue': (0, 359), 'saturation': (0, 100)}
            if attr in lim:
                st = self.lr_state(ent['id'])
                if action == 'step':
                    v = st['attrs'][attr] + v
                if not isinstance(v, (int, float)) or not lim[attr][0] <= v <= lim[attr][1]:
                    return self.answer(h, 400, {'ok': False, 'error': '%s: out of range' % attr}, nonce)
            elif attr == 'color':
                if not (isinstance(v, str) and len(v) == 7 and v.startswith('#')):
                    return self.answer(h, 400, {'ok': False, 'error': 'color: #rrggbb'}, nonce)
            elif attr != 'mode':
                return self.answer(h, 400, {'ok': False, 'error': '%s: unknown' % attr}, nonce)
            self._apply(ent['id'], attr, v, 'sent')
        elif action not in ('pair', 'unpair', 'mode', 'speed_up', 'speed_down'):
            self._apply(ent['id'], action, None, 'sent')
        st = self.lr_state(ent['id'])
        st['last'] = {'action': action, 'ok': True, 'at': int(time.time()), 'msg': 'sent'}
        job = secrets.token_hex(4)
        threading.Timer(0.05, lambda: self.push(ent['id'], 'result')).start()
        return self.answer(h, 202, {'ok': True, 'job': job}, nonce)
