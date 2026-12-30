#!/usr/bin/env python3
"""5.96.4 (firmware 1.16.4): the Pico's socket layer never touches a TCP connection lwIP may have freed.

The freeze traced on the board: tcp_input() walking tcp_active_pcbs for good - a PCB lwIP had freed (a reset, a time-out,
TIME-WAIT, which lwIP frees without a word) was still used by send/recv/shutdown/close, which read s->pcb in their own
task and posted lwIP calls one by one. Now every use of a PCB runs as one piece in the lwIP task (inLwip) after live()
checked that lwIP still has it for this socket, and a connection in TIME-WAIT is never closed, shut down or acknowledged.

A structural check of esp32/pico/ZigmonPico/src/zgw_sockets.cpp (lwIP itself is not run here); fails before 5.96.4.

    python3 test/review5964_pico_sockets.py
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
src = (HERE / 'esp32' / 'pico' / 'ZigmonPico' / 'src' / 'zgw_sockets.cpp').read_text()
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


def body(name):
    m = re.search(r'\n(?:int|ssize_t) %s\([^)]*\) \{\n(.*?)\n\}\n' % name, src, re.S)
    return m.group(1) if m else ''


check('tcp_pcb* live(Sock* s)' in src and 'void inLwip(' in src, 'live() and inLwip() are there')
for fn, calls in (('close', ('tcp_close',)), ('shutdown', ('tcp_shutdown',)), ('send', ('tcp_write', 'tcp_output')),
                  ('getpeername', ('remote_ip',))):
    b = body(fn)
    ok = bool(b) and 'inLwip(' in b and 'live(s)' in b
    for c in calls:
        i = b.find(c)
        ok = ok and i > b.find('inLwip(') >= 0
    check(ok, '%s(): its lwIP calls inside inLwip after live()' % fn)
check('tcp_recved(pcb' not in src and re.search(r'live\(s\);\s*\n\s*if \(t && t->state != TIME_WAIT\) tcp_recved', src) is not None,
      'recv(): tcp_recved on a live PCB, never in TIME-WAIT')
check(re.search(r'state != TIME_WAIT\) tcp_shutdown', src) is not None, 'shutdown(): not on a connection in TIME-WAIT')
check(re.search(r'else if \(p->state != TIME_WAIT\) \{', src) is not None, 'close(): a connection in TIME-WAIT left to lwIP')
check(re.search(r'tcp_pcb\* p = s->pcb;\s*\n\s*int e = s->err;', src) is None, 'send(): no s->pcb read outside the lwIP task')
# (from the same run on the board) lwIP's timer pool grown (mDNS, SNTP: several modules ran it dry), the memory saved
build = (HERE / 'esp32' / 'pico' / 'build.sh').read_text()
check('-DMEMP_NUM_SYS_TIMEOUT=32' in build and 'compiler.c.extra_flags=$LWDEFS' in build, 'lwIP timers: 32, for C and C++')
check('#define MBEDTLS_AES_ROM_TABLES' in (HERE / 'esp32' / 'pico' / 'ZigmonPico' / 'src' / 'zgw_pico_mbedtls.h').read_text(), 'AES tables in flash')
bd = (HERE / 'esp32' / 'pico' / 'ZigmonPico' / 'src' / 'pico_bluedroid.cpp').read_text()
check('setBufferSize(PCM_IDLE)' in bd and 'bool audioParts()' in bd, 'Bluetooth audio: its buffer and tasks only once audio starts')
print('review5964 Pico sockets: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
