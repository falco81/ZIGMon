#!/usr/bin/env python3
"""(PROTOCOL.md 11.12) The gateway's web console: the System > Console page against esp32/tests/webmock.py (the web UI
as the firmware serves it: web_assets.h unpacked; the console's API in esp32/tests/webmock_console.py), state efr32 (an
SLZB-06Mg26U with the efr32radio module), on a desktop and a phone:
  * "Console" in the left nav, right under System; the page opens without a request and makes none while idle
    (5 s counted after the open, and again after a command): no poll, no stream;
  * the quick chips (help, status, efr32radio status, mem): one POST /api/console each, the output in the pane;
  * the command line: Enter runs it, Up/Down walk the history, kept in sessionStorage (a reload keeps it), never a
    line with a secret (wifi set ... <password>: masked in the pane too);
  * Tab completes a command's name from GET /api/console, fetched once (on the first Tab);
  * Ctrl+L clears; Copy copies the output; a long output is cut with the note and the pane follows its end;
  * webinit refused (the gateway's reason shown); reboot asks for the typed word, then the request carries it and
    the page waits for the gateway to come back;
  * the phone: no sideways scrolling, the command line and the chips on screen.
And the mock's API itself: the CSRF token, the rate limit, the 428 of a restart, the factory reset's password, the
log line without content. Fails on 1.3.1 (no Console page, no /api/console).

    python3 test/esp32_web_console.py < /dev/null

Ports 23741-23743 (webmock). Every name, address and key is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-console-'))
STATES = {'desktop': (23741, 'efr32'), 'phone': (23742, 'efr32'), 'api': (23743, 'efr32')}
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def up(port):
    end = time.time() + 15
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', port), 0.2).close()
            return True
        except OSError:
            time.sleep(0.1)
    return False


def up_now(port):
    try:
        socket.create_connection(('127.0.0.1', port), 0.2).close()
        return True
    except OSError:
        return False


def call(port, body=None, csrf='c' * 32):
    req = urllib.request.Request('http://127.0.0.1:%d/api/console' % port, method='GET' if body is None else 'POST',
                                 data=None if body is None else json.dumps(body).encode(),
                                 headers={'Content-Type': 'application/json', **({'X-Gw-Csrf': csrf} if csrf else {})})
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for name, (port, mode) in STATES.items():
        if up_now(port):
            check(False, 'port %d is taken by another process: the test would talk to it' % port)
            raise SystemExit(1)
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web), CONSOLE_LIMIT_S='2')))
    for port, _ in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)

    print('the console\'s API (the mock, as api_console.cpp answers)')
    port = STATES['api'][0]
    st, b = call(port)
    check(st == 200 and 'efr32radio' in b.get('commands', []) and 'help' in b['commands'], 'GET /api/console: the names %r' % (b,))
    st, b = call(port, {'line': 'status'}, csrf='')
    check(st == 403, 'no CSRF token: %d' % st)
    st, b = call(port, {'line': 'webinit'})
    check(st == 403 and 'serial console' in b.get('error', ''), 'webinit refused: %d %r' % (st, b))
    st, b = call(port, {'line': 'reboot'})
    check(st == 428 and b.get('confirm') == 'reboot', 'reboot without the word: %d %r' % (st, b))
    st, b = call(port, {'line': 'factory-reset', 'confirm': 'FACTORY RESET', 'password': 'wrong'})
    check(st == 403 and 'password' in b.get('error', ''), 'factory-reset with a wrong password: %d %r' % (st, b))
    st, b = call(port, {'line': 'wifi set "Home" hunter2222'})
    check(st == 200 and b.get('secret_from') == 16 and 'hunter2222' not in json.dumps(b), 'a secret argument: %r' % (b,))
    time.sleep(1.2)
    st, b = call(port, {'line': 'flood'})
    check(st == 200 and b.get('cut') and len(b['out']) <= 32 * 1024 and 'output cut at 32 KB' in b['out'], 'a long output cut: %r' % (b.get('cut'),))
    n429 = sum(call(port, {'line': 'mem'})[0] == 429 for _ in range(14))
    check(n429 >= 4, 'the rate limit: %d of 14 refused' % n429)

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        cfg = {'ports': {k: v[0] for k, v in STATES.items()}}
        got = subprocess.run(['node', str(HERE / 'test' / 'esp32_web_console.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for s in res.get('said') or []:
            print('  ' + s)
        check(res.get('checked', 0) >= 40, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    for p in procs:
        p.terminate()
    for p in procs:
        try:
            p.wait(5)
        except Exception:                                   # noqa: BLE001
            p.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
