#!/usr/bin/env python3
"""Firmware 1.1.0 as test/mockesp.py fakes it (Firmware110): the module switch (off by default, live for
the BLE modules, a restart for Yeelock), blesense and blepresence entities, their "objects" fields
(PROTOCOL.md 11.1, 11.5). Port 20571.

    python3 test/review560_esp32_fw110_mock.py
"""
import hashlib, hmac, json, os, secrets, ssl, sys, time, http.client
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mockesp
gw = mockesp.Firmware110(20571).start()
gw.key = bytes(range(32))
ctx = ssl.create_default_context(); ctx.check_hostname = False; ctx.verify_mode = ssl.CERT_NONE

def req(method, path, body=None):
    raw = json.dumps(body).encode() if body is not None else b''
    ts, nonce = str(int(time.time())), secrets.token_hex(16)
    sig = hmac.new(gw.key, ('%s\n%s\n%s\n%s\n%s' % (method, path, ts, nonce, hashlib.sha256(raw).hexdigest())).encode(), hashlib.sha256).hexdigest()
    c = http.client.HTTPSConnection('127.0.0.1', 20571, context=ctx, timeout=5)
    c.request(method, path, body=raw or None, headers={'X-Zigmon-Ts': ts, 'X-Zigmon-Nonce': nonce, 'X-Zigmon-Sig': sig, 'Content-Type': 'application/json'})
    r = c.getresponse()
    return r.status, json.loads(r.read() or b'{}')

BAD = []


def ok(c, w):
    print(('ok   ' if c else 'FAIL ') + w)
    if not c:
        BAD.append(w)

st, d = req('GET', '/zigmon/v1/describe')
mods = {m['id']: m for m in d['modules']}
ok(mods['blesense']['enabled'] is False and mods['blesense']['entities'] == [] and mods['yeelock']['enabled'], 'off by default')
ok(mods.get('ir', {}).get('enabled') is False and mods.get('rf433', {}).get('enabled') is False, 'ir and rf433 listed, off')
st, c = req('GET', '/zigmon/v1/config')
secs = {s['id']: s for s in c['sections']}
ok(all(secs[m]['fields'][0]['key'] == 'enabled' for m in ('yeelock', 'led', 'blesense', 'blepresence')), 'enabled first')
ok(secs['blesense']['fields'][-1]['type'] == 'objects', 'objects field')
st, a = req('POST', '/zigmon/v1/config', {'section': 'blesense', 'values': {'enabled': True}})
ok(st == 200 and 'reboot' not in a and a['applied']['enabled'], 'switch on live: %s' % a)
st, d = req('GET', '/zigmon/v1/describe')
e = [m for m in d['modules'] if m['id'] == 'blesense'][0]['entities']
ok(len(e) == 2 and e[0]['type'] == 'sensor', 'sensor entities')
st, s = req('GET', '/zigmon/v1/state')
ok(s['entities']['blesense.living_room']['value'] == s['entities']['blesense.living_room']['attrs']['temperature'], 'value = temperature')
devs = secs['blesense']['fields'][-1]['value']
st, a = req('POST', '/zigmon/v1/config', {'section': 'blesense', 'values': {'devices': [devs[1], {'name': 'New', 'mac': 'zz'}]}})
ok(st == 400 and a['errors']['devices'] == 'item 2: not a MAC address', 'item error: %s' % a.get('errors'))
st, a = req('POST', '/zigmon/v1/config', {'section': 'blesense', 'values': {'devices': [devs[1], {'name': 'Kitchen', 'mac': 'A4:C1:38:00:11:22'}]}})
ok(st == 200 and [x['id'] for x in a['applied']['devices']] == ['balcony', 'kitchen'], 'reorder, add, delete: %s' % a)
st, a = req('POST', '/zigmon/v1/config', {'section': 'blepresence', 'values': {'enabled': True, 'tags': [{'name': 'Keys', 'kind': 'mac', 'mac': 'C3:11:22:33:44:55'}]}})
ok(st == 200 and a['applied']['tags'][0]['threshold'] == -85, 'presence on, a tag: %s' % a)
st, s = req('GET', '/zigmon/v1/state')
ok(s['entities']['blepresence.keys']['value'] is False, 'tag away')
st, a = req('POST', '/zigmon/v1/command', {'entity': 'blepresence.keys', 'action': 'x'})
ok(st == 400, 'binary sensor has no action: %d' % st)
st, a = req('POST', '/zigmon/v1/config', {'section': 'yeelock', 'values': {'enabled': False}})
ok(st == 200 and a.get('reboot') is True and a['pending'] is None, 'yeelock off: reboot %s' % a)
time.sleep(2.5)
st, d = req('GET', '/zigmon/v1/describe')
ok([m for m in d['modules'] if m['id'] == 'yeelock'][0]['entities'] == [] and gw.reboots == 1, 'after the restart')
st, a = req('POST', '/zigmon/v1/command', {'entity': 'yeelock.front', 'action': 'open'})
ok(st == 404, 'an off module owns no entity')
gw.close()
print('all good' if not BAD else '%d failed' % len(BAD))
sys.exit(1 if BAD else 0)
