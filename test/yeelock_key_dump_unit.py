#!/usr/bin/env python3
"""tools/yeelock_key_dump.py without the network: what it sends is what the gateway's import sends, and what it writes is
what the gateway's Key file tab reads.

  * the endpoints and the app's OAuth client are the firmware's own (yeelock_codes.h / .cpp);
  * the token body, byte for byte as yeelock::buildTokenBody (the vectors of esp32/tests/test_main.cpp);
  * the checks as the firmware's: the dialling code, the phone number, the serial number, the sign key;
  * the cloud's lock list -> zigmon-yeelock-keys.json: [{name, sn, sign_key}], EL_ dropped, a lock without a key skipped,
    a serial number once; the file read by the gateway page's own parser (yeelockKeyFile in web/app.js, run in node);
  * a refused login's words never hold the password; neither dump script carries a credential of anybody's.

    python3 test/yeelock_key_dump_unit.py < /dev/null

Every name, number and key here is made up.
"""
import importlib.util
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


spec = importlib.util.spec_from_file_location('yeelock_key_dump', HERE / 'tools' / 'yeelock_key_dump.py')
yd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(yd)                                  # no pip, no network: main() is not run

print('the gateway\'s cloud, as the firmware has it')
codes_h = (HERE / 'esp32' / 'ZigmonGateway' / 'yeelock_codes.h').read_text()
codes_c = (HERE / 'esp32' / 'ZigmonGateway' / 'yeelock_codes.cpp').read_text()
check('CLOUD_TOKEN_URL = "%s"' % yd.TOKEN_URL in codes_h and 'CLOUD_LOCKS_URL = "%s"' % yd.LOCKS_URL in codes_h,
      'the endpoints: %s, %s' % (yd.TOKEN_URL, yd.LOCKS_URL))
check('CLIENT_ID = "%s"' % yd.CLIENT_ID in codes_c and 'CLIENT_SECRET = "%s"' % yd.CLIENT_SECRET in codes_c,
      'the app\'s OAuth client: the firmware\'s constants')
check(yd.KEY_MIN == 8 and yd.KEY_MAX == 32, 'the sign key\'s length: 8 to 32 bytes')

print('the token body (esp32/tests/test_main.cpp\'s vectors)')
check(yd.form_encode('a b&c=d+e/f%~\u010d') == 'a+b%26c%3Dd%2Be%2Ff%25%7E%C4%8D', 'form encoding: %s' % yd.form_encode('a b&c=d+e/f%~\u010d'))
check(yd.form_encode('A-z_0.9*') == 'A-z_0.9*', 'the unreserved characters as they are')
check(yd.token_body('420', '123456789', 'p@ss w&rd') ==
      'grant_type=password&client_id=yeeloc&client_secret=adb03414981961952ccf40a1b4031d12'
      '&username=123456789&password=p%40ss+w%26rd&zone=420', 'buildTokenBody\'s body')
check(yd.valid_zone('420') and yd.valid_zone('1') and not yd.valid_zone('+420') and not yd.valid_zone('12345')
      and not yd.valid_zone('') and not yd.valid_zone('4x'), 'the dialling code')
check(yd.valid_username('123456789') and yd.valid_username('a@b.cz') and not yd.valid_username('123')
      and not yd.valid_username('123 456') and not yd.valid_username('x' * 65), 'the phone number')

print('serial numbers and sign keys (yeelock_proto\'s vectors)')
check(yd.parse_sign_key('00112233445566778899aabbccddeeff') == bytes.fromhex('00112233445566778899aabbccddeeff'), '16 bytes')
check(yd.parse_sign_key('00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF') is not None, 'with colons')
check(yd.parse_sign_key('0011223344556677') is not None and yd.parse_sign_key('00112233445566') is None, '8 bytes the least')
check(yd.parse_sign_key('001122334455667') is None and yd.parse_sign_key('zz112233445566778899') is None, 'odd, not hex')
check(yd.parse_sign_key('a' * 64) is not None and yd.parse_sign_key('a' * 66) is None and yd.parse_sign_key('') is None
      and yd.parse_sign_key(None) is None and yd.parse_sign_key(1234) is None, '32 bytes the most; not text')
check(yd.valid_sn('TEST0001') and not yd.valid_sn('EL_TEST') and not yd.valid_sn('abc') and not yd.valid_sn('x' * 21),
      'the serial number')

print('the lock list -> the key file')
answer = [
    {'lock_name': 'Front drawer', 'lock_sn': 'TEST0001', 'ble_sign_key': '00112233445566778899AABBCCDDEEFF', 'mac': 'x', 'id': 7},
    {'lock_name': 'Cabinet\x07', 'lock_sn': 'EL_TEST0002', 'ble_sign_key': '00:11:22:33:44:55:66:77'},
    {'lock_name': '', 'lock_sn': 'TEST0003', 'ble_sign_key': '0011223344556677'},
    {'lock_name': 'No key', 'lock_sn': 'TEST0004', 'ble_sign_key': None},
    {'lock_name': 'Twice', 'lock_sn': 'TEST0001', 'ble_sign_key': '0011223344556677'},
    {'lock_name': 'Bad sn', 'lock_sn': 'TE', 'ble_sign_key': '0011223344556677'},
    'not a lock']
recs, skipped = yd.lock_records(answer)
check([r['sn'] for r in recs] == ['TEST0001', 'TEST0002', 'TEST0003'] and skipped == ['TEST0004'],
      'the locks with a key, once each; one without a key skipped: %r %r' % ([r['sn'] for r in recs], skipped))
check(all(sorted(r) == ['name', 'sign_key', 'sn'] for r in recs), 'each record: name, sn, sign_key and nothing else')
check(recs[0]['sign_key'] == '00112233445566778899aabbccddeeff' and recs[1]['sign_key'] == '0011223344556677',
      'the key as lower-case hex')
check(recs[1]['name'] == 'Cabinet' and recs[2]['name'] == 'Yeelock TEST0003', 'a name cleaned, a missing one made up')
check(yd.lock_records({'data': answer[:1]})[0][0]['sn'] == 'TEST0001', 'a list wrapped in {"data": [...]} read too')
try:
    yd.lock_records({'error': 'x'})
    check(False, 'something that is no list refused')
except ValueError:
    check(True, 'something that is no list refused')
text = yd.key_file(recs)
check(json.loads(text) == recs and text.startswith('['), 'zigmon-yeelock-keys.json: a JSON list of the records')
check(yd.OUT_NAME == 'zigmon-yeelock-keys.json', 'the file\'s name')

print('read by the gateway page\'s own parser')
app = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text()
m = re.search(r'\n  function yeelockKeyFile\(t\) \{\n.*?\n  \}\n', app, re.S)
node = shutil.which('node')
if check(m is not None, 'app.js has yeelockKeyFile') and node:
    js = m.group(0) + '\nconst out = {};\ntry { out.ok = yeelockKeyFile(process.argv[1]); } catch (e) { out.err = e.message; }\n' \
         'try { yeelockKeyFile(process.argv[2]); } catch (e) { out.bad = e.message; }\nconsole.log(JSON.stringify(out));'
    got = subprocess.run([node, '-e', js, text, json.dumps([{'sn': 'TEST0009', 'sign_key': 'beef'}])], capture_output=True, text=True)
    res = json.loads(got.stdout or '{}')
    check(res.get('ok') == recs, 'the page reads the file as written: %r' % res)
    check('Lock 1 in the file: sign key' in (res.get('bad') or '') and 'beef' not in res.get('bad', ''),
          'and refuses a bad one, never with its key: %r' % res.get('bad'))
elif not node:
    print('     (no node here: the page parser not run)')

print('no secret in the words, none in the scripts')
check(yd.cloud_said({'error_description': 'The user credentials were incorrect.'}, 'secret pw') == 'The user credentials were incorrect.',
      'the cloud\'s words about a refused login')
check(yd.cloud_said({'message': 'bad password secret pw'}, 'secret pw') == '', 'never when they hold the password')
check(yd.cloud_said({'msg': 'x\ny' * 100}, 'p') == ('x?y' * 100)[:120], 'printable, 120 characters at most')
for name in ('yeelock_key_dump.py', 'tuya_key_dump.py'):
    src = (HERE / 'tools' / name).read_text()
    check('getpass' in src and not re.search(r'[\w.+-]+@[\w-]+\.[a-z]{2,}', src)
          and not re.search(r'(password|username|email)\s*=\s*["\'][^"\']+["\']', src, re.I),
          '%s: asks for the account, holds none' % name)
    check('do not share' in src, '%s: says the file holds secrets' % name)

# (5.96.1) a refused sign-in: tried once more by itself, then the password asked again (the cloud refused a right one once)
import asyncio, types  # noqa: E401,E402
posts = []


class _Resp(object):
    def __init__(self, st, body):
        self.status, self._b = st, body

    async def text(self):
        return self._b

    async def __aenter__(self):
        return self

    async def __aexit__(self, *a):
        return False


class _Sess(object):
    def __init__(self, *a, **k):
        pass

    async def __aenter__(self):
        return self

    async def __aexit__(self, *a):
        return False

    def post(self, url, data=None, headers=None):
        posts.append(data)
        ok = len(posts) >= 3
        return _Resp(200, '{"access_token":"t1"}') if ok else _Resp(400, '{"error":"invalid_email_or_password_parameter."}')

    def get(self, url, headers=None):
        return _Resp(200, '[{"lock_name":"Shed","lock_sn":"B2AbCdEfGh","ble_sign_key":"00112233445566778899aabbccddeeff"}]')


fake = types.ModuleType('aiohttp')
fake.ClientSession, fake.ClientTimeout, fake.ClientError = _Sess, (lambda **k: None), Exception
sys.modules['aiohttp'] = fake
asked = []
answers = iter(['420', '600000000', 'pw-one', 'pw-two'])
yd.ask = lambda label, default='', **k: (asked.append(label), next(answers))[1]
import tempfile, os  # noqa: E401,E402
cwd = os.getcwd()
tmpd = tempfile.mkdtemp()
os.chdir(tmpd)
_sleep = asyncio.sleep
asyncio.sleep = lambda s: _sleep(0)
try:
    rc = asyncio.run(yd.run())
finally:
    asyncio.sleep = _sleep
    os.chdir(cwd)
check(rc == 0 and len(posts) == 3, 'refused, tried again by itself, then the password asked again - signed in: rc %r, %d tries' % (rc, len(posts)))
check(any('again' in a for a in asked), 'the password asked again: %r' % asked)

# (5.96.5) the key file is private from its first byte, also over an older world-readable one
import stat  # noqa: E402
with tempfile.TemporaryDirectory() as td:
    old_mask = os.umask(0o022)
    try:
        kp = os.path.join(td, 'locks.json')
        open(kp, 'w').write('old')
        os.chmod(kp, 0o644)
        check(hasattr(yd, '_write_private'), 'the key file is written by _write_private')
        if hasattr(yd, '_write_private'):
            yd._write_private(kp, '{"k": 1}')
            check(stat.S_IMODE(os.stat(kp).st_mode) == 0o600 and open(kp).read() == '{"k": 1}',
                  'the key file 0600 and whole: %o' % stat.S_IMODE(os.stat(kp).st_mode))
    finally:
        os.umask(old_mask)
src = (HERE / 'tools' / 'tuya_key_dump.py').read_text()
check('_write_private(OUT,' in src and 'OUT.write_text(' not in src, 'the Tuya key file written the same private way')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
