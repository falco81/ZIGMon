#!/usr/bin/env python3
"""5.94.2: a gateway's signed answer with a byte that is not UTF-8 inside a string.

A gateway up to firmware 1.15.5 sent what its Wi-Fi sniffer heard as it was - a neighbour's network name in Latin-1,
or cut in the middle of a character - and ZIGMon refused the whole answer as "its answer is not JSON", calling the
gateway offline although it answered. Now (the signature still checked over the bytes) such a byte is read as U+FFFD
and the rest as it is; an answer that is really not JSON, or not signed, is still refused. Firmware 1.15.6 sends
valid UTF-8 anyway (esp32/tests: testUtf8Repair).

Fails before: esp_signed raised EspError('bad', 'its answer is not JSON').

    python3 test/review5942_gw_utf8.py < /dev/null
"""
import os
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
os.environ.setdefault('ZIGMON_DATA', tempfile.mkdtemp(prefix='zigmon-utf8-'))
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


KEY = '11' * 32
said = {}


def fake_https(body, signed=True):
    def go(host, port, method, path, raw, headers, pin=None, timeout=10.0, keep=None):
        said['nonce'] = headers['X-Zigmon-Nonce']
        sig = zigmon.esp_answer_sig(bytes.fromhex(KEY), headers['X-Zigmon-Nonce'], 200, body) if signed else ''
        return 200, {'x-gw-sig': sig}, body
    return go


real = zigmon.esp_https
try:
    # a Latin-1 Wi-Fi name and one cut mid-character, inside a JSON answer
    body = b'{"ok":true,"entities":[{"id":"wifisniff.ap1","name":"Kav\xe1rna"},{"id":"wifisniff.ap2","name":"Caf\xc3"}]}'
    zigmon.esp_https = fake_https(body)
    try:
        st, data = zigmon.esp_signed('192.0.2.10', 443, 'ab' * 32, KEY, 'GET', '/zigmon/v1/hello')
        names = [e['name'] for e in data.get('entities', [])]
        check(st == 200 and data.get('ok') is True and names == ['Kav\ufffdrna', 'Caf\ufffd'], 'read: %r %r' % (st, names))
    except zigmon.EspError as e:
        check(False, 'refused: %s' % e)
    # valid UTF-8 stays exactly as sent
    zigmon.esp_https = fake_https('{"ok":true,"name":"Kavárna 😀"}'.encode('utf-8'))
    st, data = zigmon.esp_signed('192.0.2.10', 443, 'ab' * 32, KEY, 'GET', '/zigmon/v1/hello')
    check(data.get('name') == 'Kavárna 😀', 'valid UTF-8 changed: %r' % data)
    # really not JSON: still refused
    zigmon.esp_https = fake_https(b'<html>\xe9</html>')
    try:
        zigmon.esp_signed('192.0.2.10', 443, 'ab' * 32, KEY, 'GET', '/zigmon/v1/hello')
        check(False, 'an HTML answer taken')
    except zigmon.EspError as e:
        check('not JSON' in str(e), 'an HTML answer: %s' % e)
    # not signed: refused before it is read
    zigmon.esp_https = fake_https(body, signed=False)
    try:
        zigmon.esp_signed('192.0.2.10', 443, 'ab' * 32, KEY, 'GET', '/zigmon/v1/hello')
        check(False, 'an unsigned answer taken')
    except zigmon.EspError as e:
        check('not signed' in str(e), 'an unsigned answer: %s' % e)
finally:
    zigmon.esp_https = real

print('review5942 gateway answers not quite UTF-8: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
