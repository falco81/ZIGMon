#!/usr/bin/env python3
"""(5.78.1, gateway firmware 1.6.1) A gateway's configuration exported in plain text - every secret unencrypted and in
words - and restored from it.

ZIGMon keeps each gateway's backup with its secrets sealed under its own key. An administrator can now download it in
plain text (typing "plaintext"): the sealed part opened ("secrets_plain", as the gateway stores them) and each secret
in words ("readable"): the Wi-Fi networks with their passwords, the ZIGMon pairing key, every Tuya lock's local_key,
device id, sec_key and unlock check, every Yeelock's sign key - read from the NVS records as the firmware lays them out.
The gateway's own page exports the same (its admin password typed again) and restores such a file without a
passphrase. The download goes into the events.

    python3 test/review5781_plainexport.py < /dev/null

Every name, key and address here is made up.
"""
import base64
import json
import struct
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-plainexp-'))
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
    'db_file': str(W / 'z.db'), 'api_port': 20732, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
GW = 'aa11bb22cc33'


def cs(s, n):
    b = s.encode()
    return b + b'\0' * (n - len(b))


# a Tuya lock's record (mod_tuyalock.cpp Persist) and its extra (Extra: ver, u71, haveCheck, check[19], sec[17])
tuya = bytes([1]) + cs('shed', 24) + cs('Shed lock', 41) + cs('tuyafake00000001', 33) + cs('bf00fakedev00001', 33) \
    + cs('fakeLocalKey0001', 33) + bytes([0]) + b'\0' * 24
check19 = bytes([0, 1, 0xFF, 0xFF]) + b'12345678' + bytes([1, 0xDE, 0xAD, 0xBE, 0xEF, 0, 0])
extra = bytes([1, 2, 1]) + check19 + cs('SECKEYfake012345', 17)
# a Yeelock's record (mod_yeelock.cpp Persist: ver, id[24], name[41], sn[21], keyLen, key[32])
yee = bytes([1]) + cs('front', 24) + cs('Front', 41) + cs('SNFAKE01', 21) + bytes([4]) + bytes([1, 2, 3, 4]) + b'\0' * 28
b64 = lambda b: base64.b64encode(b).decode()
entries = [{'ns': 'zgw', 'k': 'w_pass', 't': 'str', 'v': 'wifi-pass-fake'},
           {'ns': 'zgw', 'k': 'z_key', 't': 'blob', 'v': b64(bytes(range(32)))},
           {'ns': 'zgw', 'k': 'z_name', 't': 'str', 'v': 'ZIGMon test'},
           {'ns': 'zgw_wifi', 'k': 'p2', 't': 'str', 'v': 'second-pass-fake'},
           {'ns': 'm_tuyalock', 'k': 'l0', 't': 'blob', 'v': b64(tuya)},
           {'ns': 'm_tuyalock', 'k': 'c0', 't': 'blob', 'v': b64(extra)},
           {'ns': 'm_yeelock', 'k': 'l0', 't': 'blob', 'v': b64(yee)}]
base = {'zgw_backup': 1, 'gateway': {'id': GW, 'name': 'GW-Test'}, 'created': 1800000000, 'secrets': True,
        'sections': [{'id': 'zgw', 'entries': [{'k': 'w_ssid', 't': 'str', 'v': 'HomeNet'}]},
                     {'id': 'zgw_wifi', 'entries': [{'k': 's2', 't': 'str', 'v': 'GardenNet'}]}],
        'secret_entries': len(entries)}
obj = zigmon.espbk_seal(base, entries, zigmon.espbk_key(d, GW))
check(isinstance(obj.get('sealed'), dict) and 'secrets_plain' not in obj, 'the stored backup is sealed')

print('the secrets in words')
rd = zigmon.espbk_readable(obj, zigmon.espbk_open(obj, zigmon.espbk_key(d, GW)))
g = {x['item']: x for x in rd.get('gateway') or []}
check(g.get('Wi-Fi', {}).get('ssid') == 'HomeNet' and g['Wi-Fi'].get('password') == 'wifi-pass-fake', 'Wi-Fi: %r' % g.get('Wi-Fi'))
check(g.get('Wi-Fi network 2', {}).get('password') == 'second-pass-fake', 'the second network: %r' % g.get('Wi-Fi network 2'))
check(g.get('ZIGMon pairing', {}).get('key') == bytes(range(32)).hex(), 'the pairing key in hex')
t = (rd.get('tuyalock') or [{}])[0]
check(t.get('item') == 'Shed lock' and t.get('uuid') == 'tuyafake00000001' and t.get('device_id') == 'bf00fakedev00001'
      and t.get('local_key') == 'fakeLocalKey0001', 'the Tuya lock: %r' % t)
check(t.get('sec_key') == 'SECKEYfake012345' and base64.b64decode(t.get('ble_unlock_check', '')) == check19
      and t.get('unlock71') == 'time', 'its sec_key, unlock check and DP 71 mode')
y = (rd.get('yeelock') or [{}])[0]
check(y.get('sn') == 'SNFAKE01' and y.get('sign_key') == '01020304', 'the Yeelock: %r' % y)

print('the download: only with "plaintext" typed, written into the events')
blob = json.dumps(obj).encode()
with d.store.lock:
    cur = d.store.db.execute('INSERT INTO shelly_backups (dev, name, created, at, size, sha256, data) VALUES (?,?,?,?,?,?,?)',
                             ('esp:' + GW, 'GW-Test', 1800000000, int(time.time()), len(blob), 'x', blob))
    rid = cur.lastrowid
row = zigmon.sbk_rows(d, rid=rid)[0]
try:
    zigmon.espbk_download(d, row, {'plain': True, 'confirm': 'yes'}, 'admin')
    check(False, 'refused without "plaintext"')
except ValueError as e:
    check('plaintext' in str(e), 'refused without "plaintext": %s' % e)
out = zigmon.espbk_download(d, row, {'plain': True, 'confirm': 'plaintext'}, 'admin')
f = json.loads(base64.b64decode(out['file']))
check(out['name'].endswith('-PLAINTEXT.json') and f.get('plain') is True and 'sealed' not in f, 'a plain file: %s' % out['name'])
check(len(f.get('secrets_plain') or []) == len(entries) and f['readable']['tuyalock'][0]['local_key'] == 'fakeLocalKey0001',
      'its secrets as stored, and in words')
d.store.flush()
ev = [r[0] for r in d.store.db.execute("SELECT detail FROM events WHERE detail LIKE '%PLAIN TEXT%'").fetchall()]
check(ev and 'admin' in ev[-1], 'the download is in the events: %r' % ev[-1:])
plain_free = zigmon.espbk_download(d, row, {}, 'admin')
check('secrets_plain' not in json.loads(base64.b64decode(plain_free['file'])), 'a plain download only when asked for')

print('the firmware: export and restore of a plain file')
fw = HERE / 'esp32' / 'ZigmonGateway'
core = (fw / 'core_backup.cpp').read_text()
api = (fw / 'api_extra.cpp').read_text()
check('doc["secrets_plain"] = sealed.as<JsonArray>();' in core and 'm->secretsReadable(a);' in core, 'the export: secrets as stored and in words')
check('doc["secrets_plain"].is<JsonArrayConst>()' in core and '*secrets = "open";' in core, 'a restore takes a plain file without a passphrase')
check('auth::checkPassword(in["password"]' in api and 'strcmp(in["confirm"] | "", "plaintext")' in api, 'the page: the admin password again and "plaintext"')
check('void secretsReadable(JsonArray out) override' in (fw / 'mod_tuyalock.cpp').read_text()
      and 'void secretsReadable(JsonArray out) override' in (fw / 'mod_yeelock.cpp').read_text(), 'the lock modules in words')
check('C_NEVER' in (fw / 'backup_logic.cpp').read_text() and '"tls_key"' in (fw / 'backup_logic.cpp').read_text(),
      'the TLS key is never in any export')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
