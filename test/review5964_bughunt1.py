#!/usr/bin/env python3
"""5.96.4, bug hunt round 1: the Pico port's and the Pi's root helper's fixes.

- Pi root helper: request.json swapped for a FIFO between the helper's lstat and its open held root's helper for good
  (the open blocked: the gateway owns the folder). Now opened O_NONBLOCK and checked again on the descriptor.
  Run for real here: the swap simulated (lstat answers "a file", a FIFO is there), main() must come back.
- Pico (structural; the firmware is not run here):
  - httpd.cpp: the request block and the long poll's copy were written to without checking calloc (a crash, low memory);
  - nvs.cpp: the settings writer's task that could not start left g_writer set for good - no setting reached the flash
    until a restart (a watchdog reset lost them all);
  - zgw_sockets.cpp: a UDP datagram over 64 KB allocated (u16_t)size bytes and copied size (a heap overflow); and
    getsockname() read a TCP PCB outside the lwIP task (one lwIP may have freed).

    python3 test/review5964_bughunt1.py
"""
import importlib.util
import json
import os
import re
import stat
import sys
import tempfile
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


# ---- the root helper and a FIFO ---------------------------------------------------------------------------------------
spec = importlib.util.spec_from_file_location('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)
W = Path(tempfile.mkdtemp(prefix='zgw-bh1-'))
data = W / 'data'
(data / 'helper').mkdir(parents=True)
fifo = data / 'helper' / 'request.json'
os.mkfifo(str(fifo))
H.DATA = str(data)
real_lstat = os.lstat
(W / 'small.json').write_text('{}')
plain = real_lstat(str(W / 'small.json'))   # what lstat said of the file before the swap


def fake_lstat(path, *a, **k):   # the gateway swapped the file for a FIFO right after this answered
    if path == 'request.json':
        return plain
    return real_lstat(path, *a, **k)


H.os.lstat = fake_lstat
out = {}
t = threading.Thread(target=lambda: out.setdefault('rc', H.main()), daemon=True)
t.start()
t.join(5)
H.os.lstat = real_lstat
hung = t.is_alive()
if hung:   # let the old helper go: a writer opens the FIFO, so its open returns
    try:
        fd = os.open(str(fifo), os.O_WRONLY | os.O_NONBLOCK)
        os.close(fd)
    except OSError:
        pass
    t.join(5)
check(not hung, 'a FIFO swapped in for request.json does not hold the root helper')
check(not (data / 'helper' / 'result.json').exists(), 'nothing answered for a FIFO')
fifo.unlink() if fifo.exists() else None
(data / 'helper' / 'request.json').write_text(json.dumps({'id': 'b1', 'verb': 'version', 'args': {}}))
H.main()
res = json.loads((data / 'helper' / 'result.json').read_text()) if (data / 'helper' / 'result.json').exists() else {}
check(res.get('ok') is True and res.get('id') == 'b1', 'a real request still answered: %r' % res)

# ---- the Pico ----------------------------------------------------------------------------------------------------------
P = HERE / 'esp32' / 'pico' / 'ZigmonPico' / 'src'
httpd = (P / 'httpd.cpp').read_text()
check(re.search(r'httpd_req_t\* req = \(httpd_req_t\*\)calloc\(1, sizeof\(httpd_req_t\)\);\s*\n\s*if \(!req\)', httpd) is not None,
      'httpd: the request block checked before it is written')
check(re.search(r'auto\* copy = \(httpd_req_t\*\)calloc\(1, sizeof\(httpd_req_t\)\);\s*\n\s*if \(!copy\) return ESP_ERR_NO_MEM;', httpd)
      is not None, 'httpd: the long poll\'s copy checked before it is written')
nvs = (P / 'nvs.cpp').read_text()
m = re.search(r'void scheduleSave\(\) \{(.*?)\n\}\n', nvs, re.S)
sb = m.group(1) if m else ''
check('t.joinable()' in sb and re.search(r'g_writer = false;\s*\n\s*save\(\);', sb) is not None,
      'nvs: a writer task that cannot start does not stop every later save')
sk = (P / 'zgw_sockets.cpp').read_text()


def body(name):
    m = re.search(r'\n(?:int|ssize_t) %s\([^)]*\) \{\n(.*?)\n\}\n' % name, sk, re.S)
    return m.group(1) if m else ''


for fn in ('send', 'sendto'):
    b = body(fn)
    i, j = b.find('UDP_MOST'), b.find('pbuf_alloc(PBUF_TRANSPORT, (u16_t)size')
    check(0 <= i < j and 'EMSGSIZE' in b, '%s(): a datagram over 64 KB refused before (u16_t)size is allocated' % fn)
gs = body('getsockname')
check('s->pcb->' not in gs and 'inLwip(' in gs and 'live(s)' in gs, 'getsockname(): the TCP PCB read in the lwIP task, live')

print('review5964 bug hunt 1: ' + ('all good' if not bad else '%d failed' % len(bad)))
import shutil
shutil.rmtree(str(W), ignore_errors=True)
os._exit(1 if bad else 0)
