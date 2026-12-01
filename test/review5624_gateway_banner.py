#!/usr/bin/env python3
"""Gateway firmware 1.3.3: the banner of an install request asked of ZIGMon tells ZIGMon's answer (esp32/PROTOCOL.md 10.2 /
14.7 / 14.8 "request_answer", core_reqanswer) - the report: "Zigbee router (EmberZNet) 8.0.3.0 (64children) asked · waiting
for ZIGMon to send it" forever, ZIGMon not allowing install requests from gateways and never saying so.

Against esp32/tests/webmock.py (the web UI as the firmware serves it: web_assets.h unpacked), on a desktop and a 400 px phone:
  * EFR32 page, the 64-children router asked: waiting (Cancel); not answered after 2 minutes ("ZIGMon has not answered - it
    may be older than 5.62.4 or offline", Ask again / Cancel); refused because install requests are not allowed ("ZIGMon
    ignores install requests from gateways - allow them in ZIGMon (Settings → Devices → Firmware) or press Send now there",
    Ask again / Dismiss); refused with ZIGMon's reason; sending ("ZIGMon is sending it…", a spinner);
  * the label "(64 children)", never the variant's id "(64children)";
  * the Firmware page's install request: not answered; waiting for an administrator;
  * Ask again asks once more (the banner waits again), Cancel takes it away.
The firmware's side is checked in its source here and natively in esp32/tests/test_reqanswer.cpp.
Fails on 1.3.2 (no answer read, no view, the variant's id).

    python3 test/review5624_gateway_banner.py < /dev/null

Ports 22490-22496 (webmock). Screenshots into $SHOTS. Every name and address is made up.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
GW = HERE / 'esp32' / 'ZigmonGateway'
W = Path(tempfile.mkdtemp(prefix='zigmon-reqbanner-'))
STATES = {'efr32-req-waiting': 22490, 'efr32-req-noanswer': 22491, 'efr32-req-admin': 22492, 'efr32-req-refused': 22493,
          'efr32-req-sending': 22494, 'fw-req-noanswer': 22495, 'fw-req-admin': 22496}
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


print('the firmware: ZIGMon\'s answers read, the request\'s view, the label')
rfw = (GW / 'core_radiofw.cpp').read_text()
ota = (GW / 'core_ota.cpp').read_text()
apifw = (GW / 'api_fw.cpp').read_text()
hello = (GW / 'api_zigmon.cpp').read_text()
check('takeAnswers(in);' in rfw and 'in["mode_request_answer"]' in rfw and 'in["request_answer"]' in rfw, 'the radio offer\'s answers read')
check('reqans::toJson(r, g_mreqAns, monoS() - g_mreqMono);' in rfw and 'r["variant_label"] = g_mreqLabel;' in rfw, 'the mode request\'s answer and label')
check('reqans::keepFor(g_mreqAns, REQUEST_S)' in rfw and 'reqans::keepFor(otas().reqAns, GW_OTA_REQUEST_TTL_S)' in ota,
      'a request waiting for an administrator kept 24 h')
check('in["request_answer"].as<JsonObjectConst>()' in apifw and '"/request/again"' in apifw, 'the firmware offer\'s answer, Ask again')
check('!strcmp(nm, "fw_mode_request_again")' in rfw and '!strcmp(nm, "fw_request_again")' in rfw, 'the EFR32 page\'s Ask again')
check(re.search(r'void cancel\(bool alsoVersion\)[\s\S]{0,400}events::emitGateway\("radio_fw_request", "\{\}"\)', rfw) is not None and
      'events::emitGateway("fw_request", "{}")' in ota, 'a cancel tells ZIGMon (an event without a request)')
check('d["request_answers"] = true;' in hello, 'hello says request_answers')
check('test_reqanswer' in (HERE / 'esp32' / 'tests' / 'run.sh').read_text(), 'the native tests run')
check('"request_answer"' in (HERE / 'esp32' / 'PROTOCOL.md').read_text(), 'PROTOCOL.md says it')

procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for mode, port in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
    for port in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        got = subprocess.run(['node', str(HERE / 'test' / 'review5624_gateway_banner.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'ports': STATES, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 100, 'the page checked too little: %r' % res.get('checked'))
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
