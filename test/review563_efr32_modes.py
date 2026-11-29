#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md 14.8 - the EFR32's radio modes on an SLZB-06Mg26U gateway (ZIGMon radio, a
Zigbee coordinator for Zigbee2MQTT / ZHA over the gateway's TCP bridge, a Zigbee router, a Thread RCP) - against
test/mockesp_efr32modes.py:

  * the gateway's card: "radio_mode" - the mode, what runs, the modes and where their images come from; for the
    coordinator the bridge's address (tcp://<gateway>:6638) and the Zigbee2MQTT settings (adapter ember), the client,
    the counters; for the RCP its port and the border router's lines (spinel+hdlc+uart through a socat PTY); none for a
    gateway without radio modes;
  * switching from ZIGMon: an administrator's only; refused without the typed REPLACE (the gateway not even asked), a
    switch away from the coordinator says what stops; the gateway's own refusal passed on; an unknown mode or source
    refused; the switch logged as an event, nothing secret logged;
  * the radio reset; "Allow ZIGMon's host" (an address added to the bridge's allow-list through remote configuration),
    a bad address refused;
  * what a broken or hostile gateway answers is cleaned (no markup, no unknown mode, numbers in range);
  * the card's script and the switch dialog parse (web/index.php's radio mode block); the page (Playwright, desktop and
    phone): the block with the address and the Zigbee2MQTT settings, the switch dialog asking REPLACE, Configure's block;
    screenshots into $SHOTS (NO_PAGE=1 leaves the page out).

    python3 test/review563_efr32_modes.py < /dev/null

Ports 21550 (the API), 21551 (the gateway with radio modes), 21552 (one without), 21553 (php -S). Every name and address is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-efr32modes-'))
API_PORT, GW_PORT, OLD_PORT, PHP_PORT = 21550, 21551, 21552, 21553
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.05):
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


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


for p in (API_PORT, GW_PORT, OLD_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_efr32                                        # noqa: E402
import mockesp_efr32modes                                   # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
d.ESP_RMODE_MIN_S = 0
GW_ID, OLD_ID = 'c0ffee563001', 'c0ffee563002'
gw = mockesp_efr32modes.Efr32ModesGateway(GW_PORT, name='Stick', gw_id=GW_ID).start()
old = mockesp_efr32.Efr32Gateway(OLD_PORT, name='Old stick', gw_id=OLD_ID).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
PASSWORDS = ['owner pass 12', 'operator pass 12']


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def gwv(gid=GW_ID):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gid), None)


def rmode(read=True):
    if read:
        code, out = esp({'action': 'radio_mode_read', 'id': GW_ID})
        check(code == 200, 'radio_mode_read: %s %r' % (code, out))
    return (gwv() or {}).get('radio_mode') or {}


def pair(g, port):
    g.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': g.code[0], 'fingerprint': g.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (g, code, out))


try:
    d.account_add('owner', 'admin', PASSWORDS[0], must_change=False, quiet=True)
    d.account_add('op', 'operator', PASSWORDS[1], must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORDS[0]})[1].get('token') or ''
    OP = call('/api/auth/login', {'name': 'op', 'password': PASSWORDS[1]})[1].get('token') or ''
    check(S and OP, 'the sign-ins')

    print('a gateway with radio modes, and one without')
    pair(gw, GW_PORT)
    pair(old, OLD_PORT)
    check(until(lambda: (gwv() or {}).get('online') is True and (gwv(OLD_ID) or {}).get('online') is True, 8), 'not online')
    esp({'action': 'detect', 'id': GW_ID})
    code, out = esp({'action': 'module', 'id': GW_ID, 'module': 'efr32radio', 'on': True})
    check(code == 200 and gw.efr_on, 'efr32radio on: %s %r' % (code, out))
    r = until(lambda: rmode() if rmode(False).get('mode') else (rmode() or None), 8) or {}
    check(r.get('mode') == 'zigmon' and r.get('module_on') is True and r.get('zigmon_features') is True, 'ZIGMon radio: %r' % r)
    check([m['id'] for m in r.get('modes') or []] == ['zigmon', 'zigbee_ncp', 'zigbee_router', 'thread_rcp'], 'the modes: %r' % r.get('modes'))
    ncp = next((m for m in r.get('modes') or [] if m['id'] == 'zigbee_ncp'), {})
    check(ncp.get('port') == 6638 and ncp.get('bridge') and ncp.get('third_party') and ncp.get('image') == 'pinned' and ncp.get('flow') == 'software',
          'the coordinator mode: %r' % ncp)
    check(r.get('pins') and r['pins'][0]['source'] == 'darkxst/silabs-firmware-builder', 'the pinned images: %r' % r.get('pins'))
    check(not r.get('bridge_url'), 'a bridge address as ZIGMon radio: %r' % r.get('bridge_url'))
    check((gwv(OLD_ID) or {}).get('radio_mode') is None, 'radio_mode for a gateway without radio modes')
    n_old = len(old.requests)
    code, out = esp({'action': 'radio_mode', 'id': OLD_ID, 'mode': 'zigbee_ncp', 'source': 'github', 'confirm': 'REPLACE'})
    check(code == 400 and 'no radio modes' in (out.get('error') or '') and not any('radio-mode' in p for _m, p in old.requests[n_old:]),
          'a switch on a gateway without radio modes: %s %r' % (code, out))

    print('the coordinator: its bridge, Zigbee2MQTT\'s settings')
    gw.rm_mode, gw.rm_state, gw.rm_client, gw.rm_allow = 'zigbee_ncp', 'running', '192.0.2.10', '192.0.2.10'
    r = rmode()
    check(r.get('mode') == 'zigbee_ncp' and r.get('mode_state') == 'running' and r.get('zigmon_features') is False, 'the coordinator: %r' % r)
    check(r.get('bridge_url') == 'tcp://127.0.0.1:6638', 'the address: %r' % r.get('bridge_url'))
    check(r.get('snippet') == 'serial:\n  port: tcp://127.0.0.1:6638\n  adapter: ember', 'the Zigbee2MQTT settings: %r' % r.get('snippet'))
    b = r.get('bridge') or {}
    check(b.get('client') and b['client']['ip'] == '192.0.2.10' and b.get('allow') == '192.0.2.10' and b.get('allow_count') == 1, 'the client: %r' % b)
    check((b.get('stats') or {}).get('to_client') == 1048576 and (b.get('last_refused') or {}).get('ip') == '198.51.100.7', 'the counters: %r' % b)
    check(r.get('detail') == 'ASH v2, reset code 0x0B', 'the NCP\'s detail: %r' % r.get('detail'))

    print('switching: an administrator\'s, typed REPLACE')
    n = len(gw.rm_posts)
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'builtin', 'confirm': 'replace'})
    check(code == 400 and out.get('confirm_required') is True and 'stops the Zigbee network' in (out.get('error') or ''),
          'no REPLACE: %s %r' % (code, out))
    check('back it up' in (out.get('warning') or '') or 'Zigbee' in (out.get('warning') or ''), 'the warning: %r' % out.get('warning'))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'none'})
    check(code == 400 and out.get('confirm_required') is True, 'leaving the coordinator with nothing written, unconfirmed: %s %r' % (code, out))
    check(len(gw.rm_posts) == n, 'the gateway was asked without REPLACE: %r' % gw.rm_posts[n:])
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'builtin', 'confirm': 'REPLACE'}, OP)
    check(code == 403 and len(gw.rm_posts) == n, 'an operator switched the radio: %s %r' % (code, out))
    code, out = esp({'action': 'radio_reset', 'id': GW_ID}, OP)
    check(code == 403 and gw.rm_resets == 0, 'an operator reset the radio: %s %r' % (code, out))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'matter', 'source': 'github', 'confirm': 'REPLACE'})
    check(code == 400 and len(gw.rm_posts) == n, 'an unknown mode: %s %r' % (code, out))
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'thread_rcp', 'source': 'ftp', 'confirm': 'REPLACE'})
    check(code == 400 and len(gw.rm_posts) == n, 'an unknown source: %s %r' % (code, out))
    ev0 = len(d.store.events(500)) if hasattr(d.store, 'events') else 0
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'thread_rcp', 'source': 'upload', 'confirm': 'REPLACE'})
    check(code == 200 and gw.rm_posts[-1] == {'mode': 'thread_rcp', 'source': 'upload', 'confirm': 'REPLACE'}, 'the switch: %s %r %r' % (code, out, gw.rm_posts[-1:]))
    check(((out.get('radio_mode') or {}).get('switch') or {}).get('to') == 'thread_rcp', 'the switch going on: %r' % out.get('radio_mode'))
    gw.efr_on = False                                       # the gateway's own refusal, passed on
    code, out = esp({'action': 'radio_mode', 'id': GW_ID, 'mode': 'zigmon', 'source': 'builtin', 'confirm': 'REPLACE'})
    check(code in (409, 502) and 'module on first' in (out.get('error') or ''), 'the gateway\'s refusal: %s %r' % (code, out))
    gw.efr_on = True
    gw.finish_switch()
    gw.rm_client = None
    r = rmode()
    check(r.get('mode') == 'thread_rcp' and r.get('bridge_url') == 'tcp://127.0.0.1:6639', 'the RCP: %r' % r.get('bridge_url'))
    check('spinel+hdlc+uart://' in (r.get('snippet') or '') and 'uart-baudrate=460800' in r['snippet'] and 'tcp:127.0.0.1:6639' in r['snippet'],
          'the border router\'s lines: %r' % r.get('snippet'))
    check((r.get('bridge') or {}).get('client') is None, 'a client of the RCP: %r' % r.get('bridge'))

    print('the radio reset, ZIGMon\'s host allowed')
    code, out = esp({'action': 'radio_reset', 'id': GW_ID})
    check(code == 200 and gw.rm_resets == 1, 'the reset: %s %r' % (code, out))
    code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': '192.0.2.77'})
    check(code == 200 and gw.rm_allow == '192.0.2.10, 192.0.2.77', 'allowed: %s %r %r' % (code, out, gw.rm_allow))
    code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': '192.0.2.77'})
    check(code == 200 and gw.rm_allow == '192.0.2.10, 192.0.2.77' and 'already' in (out.get('message') or ''), 'allowed twice: %s %r' % (code, out))
    for junk in ('192.0.2.300', '0.0.0.0/0', 'zigbee2mqtt.local', '', None, '192.0.2.1, 10.0.0.1'):
        code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': junk})
        check(code == 400 and gw.rm_allow == '192.0.2.10, 192.0.2.77', 'a bad address allowed: %r -> %s %r' % (junk, code, out))
    code, out = esp({'action': 'radio_allow', 'id': GW_ID, 'ip': '192.0.2.78'}, OP)
    check(code == 403, 'an operator allowed a client: %s %r' % (code, out))

    print('what a broken gateway answers, cleaned')
    gw.rm_junk = True
    r = rmode()
    blob = json.dumps(r)
    check('<' not in blob and 'matter' not in blob and 'onerror' not in blob, 'markup or an unknown mode kept: %s' % blob[:300])
    check(r.get('mode') == 'zigmon' and r.get('mode_state') == 'off' and len(r.get('detail') or '') <= 64, 'the junk mode: %r' % {k: r.get(k) for k in ('mode', 'mode_state')})
    bj = r.get('bridge') or {}
    check(bj.get('client') is None and bj.get('allow') == '' and bj.get('port') == 0 and (bj.get('stats') or {}).get('to_client') == 0,
          'the junk bridge: %r' % bj)
    check(all(len(m.get('warning') or '') <= 300 for m in r.get('modes') or []), 'a long warning kept')
    gw.rm_junk = False

    print('nothing secret logged')
    row = d.esp_row(GW_ID)
    secrets = [x for x in (row.get('key'), S, OP, d.token) + tuple(PASSWORDS) if x]
    texts = LOG + [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not any(s_ in t for s_ in secrets for t in texts), 'a secret in the log or the events')
    evs = [json.dumps(e) for e in (d.store.events(500) if hasattr(d.store, 'events') else [])]
    check(not evs or any('radio switches from' in e for e in evs), 'the switch is not in the events')

    print('the card\'s script')
    page = (HERE / 'web' / 'index.php').read_text()
    a = page.index('/* ---- (esp32 PROTOCOL.md 14.8) the EFR32\'s radio mode')
    b_ = page.index('/* (esp32 PROTOCOL.md 14.8) end of the radio mode */', a)
    p = subprocess.run(['node', '--check', '-'], input=page[a:b_], capture_output=True, text=True)
    check(p.returncode == 0, 'the radio mode block does not parse: ' + p.stderr[-400:])
    check('espRmodeBlock(g)' in page and "s.id === 'efr32radio' && C.g.radio_mode" in page, 'the block is not in the card and in Configure')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        print('the page: the radio mode block, the switch dialog, Configure')
        gw.rm_mode, gw.rm_state, gw.rm_client, gw.rm_allow = 'zigbee_ncp', 'running', '192.0.2.10', '192.0.2.10, 192.0.2.77'
        rmode()
        web = W / 'web'
        shutil.copytree(str(HERE / 'web'), str(web))
        tx = (web / 'zigmon-api.php').read_text()
        tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
        tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
        (web / 'zigmon-api.php').write_text(tx)
        (W / 'token').write_text(d.token)
        php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
        try:
            until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review563_efr32_modes_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 16, 'the page checked too little: %r' % res.get('checked'))
        finally:
            php.terminate()
finally:
    for g_ in (gw, old):
        g_.stop() if hasattr(g_, 'stop') else None

print('review563 EFR32 radio modes: %s' % ('OK' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
