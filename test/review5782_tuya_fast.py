#!/usr/bin/env python3
"""(gateway 1.6.2) A Tuya lock opens sooner and says so sooner:
- a command (open, unlock, lock) goes straight after the pairing, without the status request and its 1.5 s wait,
  once the lock's datapoints are known (Check and Refresh still ask, and so does an automatic lock not decided yet);
- the result is published (the job finished, ZIGMon told) as soon as the lock confirms the command; the 2 s for its
  reports and the wait for its battery come after, on the same connection, and update the record late.

    python3 test/review5782_tuya_fast.py < /dev/null

The BLE side has no host harness; this reads the job's code for the order of its steps.
"""
import re
import sys
from pathlib import Path

src = (Path(__file__).resolve().parent.parent / 'esp32' / 'ZigmonGateway' / 'mod_tuyalock.cpp').read_text()
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)


a = src.index('void TuyaLock::runAction(')
body = src[a:src.index('// ---- (1.4.1) imports', a)]

m = re.search(r'bool askStatus = ([^;]+);', body)
check(bool(m), 'the status request is conditional')
if m:
    cond = m.group(1)
    check('A_CHECK' in cond and 'A_REFRESH' in cond and 'mapKnown' in cond and 'A_OPEN' not in cond
          and 'A_UNLOCK' not in cond, 'asked for Check, Refresh and an undecided lock only')
    st = body.index('t->s.status(&p, &seq)')
    check(body.rfind('if (askStatus)', 0, st) > body.rfind('bool askStatus', 0, st), 'status() sits under askStatus')
check('lc.mapKnown = l->preset != P_AUTO || l->decided != 0;' in body, 'mapKnown: a fixed preset, or decided')

check(body.count('jobs::finish(job, ok') == 1 and body.index('jobs::finish(job, ok') > body.index('auto publish = [&]'),
      'the job finishes in one place, inside publish')
early = body.find('publish(t->battery, t->state, false)')
wait = body.find('BATTERY_WAIT_MS', early)
report = body.find('t->exchange(nullptr, 0, 2000, nullptr)', early)
check(early > 0 and wait > early and report > early, 'published before the 2 s of reports and the battery wait')
check(body.find('BATTERY_WAIT_MS') == wait, 'no battery wait before the result')
cmd = body.index('listenAfter = true;')
check('t->exchange(nullptr, 0, 2000, nullptr)' not in body[body.rindex('} else {', 0, cmd):cmd],
      'no 2 s wait between the confirmation and the result')
check('publish(t->battery, t->state, true)' in body, 'the late reports update the record')
check('if (!published)' in body, 'a job that did not get there publishes at the end, once')

print('FAILED: %d' % len(bad) if bad else 'all ok')
sys.exit(1 if bad else 0)
