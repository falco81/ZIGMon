#!/usr/bin/env python3
"""5.94.2: the Zero's Deck tab said "Last error: TLS failed (UNEXPECTED_EOF_WHILE_READING)" while the deck was in sync.

A kept connection the gateway had closed failed one state push with OpenSSL 3's UNEXPECTED_EOF_WHILE_READING, which
the server's Python raised as a plain ssl.SSLError - not one of the errors that send a request again on a new
connection - and the error stayed on the tab after the next push went through. Now that error on a kept connection
is made again on a new one (esp_ssl_eof), and a push that goes through clears the error before it.

Fails before: no esp_ssl_eof; the error stayed after a good push.

    python3 test/review5942_deck_eof.py < /dev/null
"""
import ssl
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
W = Path(tempfile.mkdtemp(prefix='zigmon-5942e-'))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


# the error as OpenSSL 3 and older Pythons give it
e1 = ssl.SSLError(1, '[SSL: UNEXPECTED_EOF_WHILE_READING] unexpected eof while reading (_ssl.c:1006)')
e1.reason = 'UNEXPECTED_EOF_WHILE_READING'
check(zigmon.esp_ssl_eof(e1), 'UNEXPECTED_EOF_WHILE_READING as a plain SSLError')
check(zigmon.esp_ssl_eof(ssl.SSLEOFError(8, 'EOF occurred in violation of protocol')), 'SSLEOFError')
e2 = ssl.SSLError(1, '[SSL: CERTIFICATE_VERIFY_FAILED] certificate verify failed')
e2.reason = 'CERTIFICATE_VERIFY_FAILED'
check(not zigmon.esp_ssl_eof(e2), 'a certificate failure is not a closed connection')


# a kept connection closed by the gateway: asked again on a new one, not an error
class FakeConn:
    made = []

    def __init__(self, fail):
        self.fail, self.sock, self.timeout = fail, None, 0
        FakeConn.made.append(self)

    def request(self, *a, **k):
        pass

    def getresponse(self):
        if self.fail:
            raise e1

        class R:
            status, will_close = 200, False

            def read(self, n):
                return b'{}'

            def getheaders(self):
                return []
        return R()

    def close(self):
        pass


keep = zigmon.EspKeep() if hasattr(zigmon, 'EspKeep') else None
if keep is not None:
    keep.conn, keep.key, keep.made = FakeConn(True), ('192.0.2.1', 443, 'ab'), 1
    real = zigmon._EspHTTPS
    zigmon._EspHTTPS = lambda host, port, pin, timeout: FakeConn(False)
    try:
        try:
            zigmon.esp_https('192.0.2.1', 443, 'POST', '/m/deck/layout', b'{}', {}, pin='ab', keep=keep)
            check(False, 'a closed kept connection gave an answer')
        except zigmon._EspKeepStale:
            pass
        except zigmon.EspError as e:
            check(False, 'a closed kept connection is an error, not asked again: %s' % e)
    finally:
        zigmon._EspHTTPS = real

# (5.96.3) one the gateway closed while idle (its end waiting to be read): a new connection at once, the request
# never sent into the dead one (a backup's 120 s call waited it out)
if keep is not None:
    import socket
    a_end, b_end = socket.socketpair()
    b_end.close()
    dead = FakeConn(True)
    dead.sock = a_end
    keep.conn, keep.key = dead, ('192.0.2.1', 443, 'ab')
    real = zigmon._EspHTTPS
    zigmon._EspHTTPS = lambda host, port, pin, timeout: FakeConn(False)
    try:
        st = zigmon.esp_https('192.0.2.1', 443, 'POST', '/backup/export', b'{}', {}, pin='ab', keep=keep)
        check(st[0] == 200 and keep.conn is not dead, 'a closed idle connection replaced before the request: %r' % (st,))
    except Exception as e:  # noqa: BLE001
        check(False, 'a closed idle connection was used: %r' % e)
    finally:
        zigmon._EspHTTPS = real
        a_end.close()

# the deck's error cleared by a push that went through
zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'state_dir': str(W), 'token_file': str(W / 'token'), 'mqtt_host': '',
                      'log_file': '', 'sensors': [], 'plugs': [], 'debug': 0, 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.__dict__['_esp_deck_tick'] = object()            # no ticker thread here
d.esp_deck_board = lambda row, rt: True
rt = {}
state = {'fail': True}


def push(row, rt_, force=False):
    if state['fail']:
        raise zigmon.EspError('tls', 'TLS failed (UNEXPECTED_EOF_WHILE_READING)')


d._esp_deck_push = push
d._esp_deck_push_safe({'id': 'gw-1', 'name': 'Zero'}, rt)
check('UNEXPECTED_EOF' in rt.get('deck_error', ''), 'the failure said: %r' % rt)
state['fail'] = False
d._esp_deck_push_safe({'id': 'gw-1', 'name': 'Zero'}, rt)
check(rt.get('deck_error') == '', 'the error stayed after a push went through: %r' % rt)

print('review5942 deck push after a closed connection: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
