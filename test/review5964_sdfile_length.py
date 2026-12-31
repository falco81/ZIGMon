#!/usr/bin/env python3
"""A file downloaded from a gateway's microSD card (GET /api/esp/sdfile, the tape log's card recordings, the file
manager): its Content-Length is the size its folder's list gives; a recording still being written on the card grew
before it was read, and every byte read went out - more than Content-Length said (the rest of the answer broke the
connection it was sent on). Now no more than said goes; one that shrank closes the connection.

    python3 test/review5964_sdfile_length.py

Fails before the fix.
"""
import base64
import io
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

zigmon.log = lambda *a, **k: None
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


E = zigmon.EspGateways
GW = 'a1b2c3d4e5f6'


class D(object):
    ESP_SD_READ = E.ESP_SD_READ
    esp_sd_path = staticmethod(E.esp_sd_path)
    esp_sd_read = E.esp_sd_read
    esp_sd_meta = E.esp_sd_meta
    _esp_sd_err = E._esp_sd_err

    def __init__(self, listed, data):
        self.listed, self.data = listed, data

    def esp_row(self, gwid):
        return {'id': GW, 'name': 'Core2'} if gwid == GW else None

    def _esp_call(self, row, method, path, obj=None, timeout=None, raw=None):
        if path == '/sdcard/list':
            return 200, {'ok': True, 'entries': [{'name': 'rec-20261230-174502.wav', 'dir': False, 'size': self.listed}]}
        off, ln = obj['offset'], obj['length']
        piece = self.data[off:off + ln]
        return 200, {'ok': True, 'size': len(self.data), 'data': base64.b64encode(piece).decode(),
                     'eof': off + len(piece) >= len(self.data)}


class H(object):
    _esp_sdfile = zigmon.ApiHandler._esp_sdfile

    def __init__(self):
        self.wfile = io.BytesIO()
        self.heads = {}
        self.close_connection = False

    def send_response(self, code):
        self.code = code

    def send_header(self, k, v):
        self.heads[k] = v

    def end_headers(self):
        pass

    def _error(self, code, words):
        self.code = code


q = {'id': GW, 'path': '/rec/rec-20261230-174502.wav'}
for listed, now, what in ((30000, 45000, 'grew after the list (still recording)'), (30000, 30000, 'as listed'),
                          (30000, 20000, 'shrank after the list')):
    h = H()
    h._esp_sdfile(D(listed, bytes(i & 255 for i in range(now))), q)
    body = h.wfile.getvalue()
    said = int(h.heads.get('Content-Length') or -1)
    if now >= listed:
        check(h.code == 200 and len(body) == said == listed and body == bytes(i & 255 for i in range(listed)),
              '%s: exactly the Content-Length sent (%d, said %d)' % (what, len(body), said))
    else:
        check(len(body) == now and h.close_connection is True,
              '%s: what there is, and the connection closed (%d of %d, close %r)' % (what, len(body), said, h.close_connection))

print('review5964 microSD download length: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
