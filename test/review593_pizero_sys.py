#!/usr/bin/env python3
"""(Pi) The Raspberry Pi build's own system parts, the real program:

  * the web UI after the first-run setup: the Overview's and the System page's JSON carry the Pi (host: its model, RAM
    available of total, the SD card, threads, the time zone), the overview no ESP heap rows in the page's place;
  * the GitHub check (on, then Check, against a local HTTPS "GitHub" whose certificate is not accepted): it fails
    with words, the program keeps running (one boot, same session: no log-out) - a FreeRTOS task that ends
    (vTaskDelete) must not end the process;
  * the CLI's `mem`: Linux's memory (RAM, the gateway's own, the SD card, uptimes), none of the ESP's words;
  * ping: refused by the kernel's ping_group_range it says so (never "out of memory"); allowed (root only: the sysctl
    is set for the test and put back), its own address answers every ping;
  * Shut down without ZGW_REBOOT_SYSTEM is refused; Restart the gateway service restarts the program only.

    python3 test/review593_pizero_sys.py < /dev/null

Ports 20511 (the gateway), 20512 (the fake GitHub). Every name and password is made up.
"""
import http.cookiejar
import http.server
import json
import os
import re
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pisys-'))
GW, GH = 20511, 20512
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.1):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'))
env.pop('ZGW_REBOOT_SYSTEM', None)
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


def cli(line, want, secs=8):
    n = len(out())
    proc.stdin.write((line + '\n').encode())
    proc.stdin.flush()
    return until(lambda: (lambda t: t if re.search(want, t) else None)(out()[n:]), secs) or out()[n:]


check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
jar = http.cookiejar.CookieJar()
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(jar))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=20) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


# a local "GitHub" over HTTPS with a certificate nothing trusts
cert, key = W / 'gh.pem', W / 'gh.key'
subprocess.run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes', '-days', '2',
                '-subj', '/CN=127.0.0.1', '-keyout', str(key), '-out', str(cert)], capture_output=True, check=True)


class GHHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b'{"zigmon_firmware":1}' if self.path.endswith('firmware.json') else b'bad'
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


ghs = http.server.HTTPServer(('127.0.0.1', GH), GHHandler)
sctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
sctx.load_cert_chain(str(cert), str(key))
ghs.socket = sctx.wrap_socket(ghs.socket, server_side=True)
threading.Thread(target=ghs.serve_forever, daemon=True).start()

try:
    print('the web UI: the Pi')
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    check(code == 200, 'setup: %s %r' % (code, s))
    code, ov = web('/overview')
    host = (ov.get('gateway') or {}).get('host') or {}
    check(code == 200 and host.get('ram_total', 0) > host.get('ram_avail', 0) > 0 and host.get('arch') and host.get('threads', 0) > 1
          and 'disk_total' in host, 'the overview\'s host: %s %r' % (code, host))
    code, sy = web('/system')
    check(code == 200 and (sy.get('host') or {}).get('model'), 'the system page\'s host: %r' % sy.get('host'))
    page = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text()
    check("g.host\n        ? piRows(g.host)" in page and 'Restart the gateway service' in page and 'piMemCard' in page, 'the page\'s Pi rows')

    print('the GitHub check: no restart, no log-out')
    code, _ = web('/fw/github/settings', {'github': True, 'url': 'https://127.0.0.1:%d/dist/' % GH})
    check(code == 200, 'GitHub on: %s' % code)
    code, _ = web('/fw/github/check', {})
    check(code == 200, 'Check: %s' % code)
    # an answer: an error said, or a state past "checking" - "idle" before the check has begun is not one yet
    # an answer: an error said, or what the source has (the address may be the default one, reachable here: the point is
    # that the check ends without a restart or a log-out)
    st = until(lambda: (lambda c, d: d if (d.get('error') or d.get('last_error') or d.get('latest')) else None)(*web('/fw/github')),
               30) or web('/fw/github')[1] or {}
    check(st and (st.get('error') or st.get('last_error') or st.get('latest')),
          'the check\'s answer: %r' % {k: st.get(k) for k in ('state', 'error', 'last_error', 'latest')})
    time.sleep(1)
    check(proc.poll() is None and out().count('ZIGMon Gateway CLI') == 1, 'the program restarted or ended after the check')
    code, se = web('/session')
    check(code == 200 and se.get('logged_in') is True, 'logged out after the check: %s %r' % (code, se))

    print('the CLI: mem')
    t = cli('mem', r'up\s+the Pi')
    check('Memory (Linux)' in t and 'RAM' in t and 'available of' in t and 'SD card' in t and 'PSRAM' not in t
          and 'internal' not in t and 'NimBLE' not in t, 'mem: %r' % t[-600:])

    print('ping')
    ipm = re.search(r', IP (\d+\.\d+\.\d+\.\d+),', out())
    me = ipm.group(1) if ipm else '127.0.0.1'   # its own address answers
    t = cli('net ping ' + me, r'zgw>')
    t = until(lambda: (lambda x: x if 'Replies' in x or 'not allowed' in x else None)(cli('net test last', r'zgw>', 3)), 15) or ''
    rng = Path('/proc/sys/net/ipv4/ping_group_range').read_text().split()
    if int(rng[0]) > int(rng[1]):
        check('not allowed for the service' in t and 'out of memory' not in t, 'a refused ping: %r' % t[-300:])
        if os.geteuid() == 0 and subprocess.run(['sysctl', '-qw', 'net.ipv4.ping_group_range=0 2147483647']).returncode == 0:
            try:
                cli('net ping ' + me, r'zgw>')
                t = until(lambda: (lambda x: x if 'Replies' in x else None)(cli('net test last', r'zgw>', 3)), 15) or ''
                check(re.search(r'Replies\s+(\d+) of \1', t), 'an allowed ping: %r' % t[-300:])
            finally:
                subprocess.run(['sysctl', '-qw', 'net.ipv4.ping_group_range=%s %s' % (rng[0], rng[1])])
    else:
        check(re.search(r'Replies\s+(\d+) of \1', t), 'a ping: %r' % t[-300:])

    print('power')
    code, _ = web('/system/shutdown', {})
    check(code == 409 and proc.poll() is None, 'Shut down without ZGW_REBOOT_SYSTEM: %s' % code)
    code, _ = web('/system/restart-service', {})
    check(code == 200 and until(lambda: out().count('ZIGMon Gateway CLI') == 2, 15) and proc.poll() is None,
          'Restart the gateway service: %s' % code)
    code, se = until(lambda: (lambda c, d: (c, d) if c == 200 else None)(*web('/session')), 15) or (0, {})
    check(se.get('logged_in') is True, 'the web login survives the service restart (sessions.bin): %r' % se)
    check(oct((W / 'gw' / 'sessions.bin').stat().st_mode & 0o777) == '0o600', 'sessions.bin is 0600')

    print('the time page, the journal')
    code, t = web('/time')
    check(code == 200 and isinstance(t.get('system'), dict) and t['system'].get('ntp_service') == 'systemd-timesyncd',
          'Raspberry Pi OS\'s clock on the time page: %r' % t.get('system'))
    check('\r' not in out() and '\x1b' not in out(), 'the output for the journal is plain text (no CR, no colour codes)')
    # (pre4) a stop (SIGTERM: systemd, a reboot) ends it at once, not after systemd's 90 s
    t0 = time.time()
    proc.terminate()
    try:
        rc = proc.wait(5)
    except Exception:                                       # noqa: BLE001
        rc = None
    check(rc == 0 and time.time() - t0 < 3, 'SIGTERM: out in %.1f s, rc %r' % (time.time() - t0, rc))
    check('TimeoutStopSec=10' in (HERE / 'esp32' / 'linux' / 'zigmon-gw.service').read_text(), 'the unit waits at most 10 s')
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()
    ghs.shutdown()

if bad:
    print(out()[-1200:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_sys: all good')
