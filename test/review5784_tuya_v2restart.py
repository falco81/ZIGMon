#!/usr/bin/env python3
"""(5.78.4 / gateway 1.6.4) Tuya locks with Security V2 after a gateway restart.

Whether a lock has Security V2 on is learnt from its advertisement and not kept over a restart; a lock whose
address is known is connected to without a scan, so after a restart (a firmware update) the gateway tried the
classic login first - a V2 lock ignores it and drops the connection before the V2 try, and every lock failed with
"no answer to the device info request". Now: with the V2 key known and no advertisement heard since the start,
V2 goes first, the classic login after it (and the other way as before). Static checks on mod_tuyalock.cpp."""
import os, re, sys

SK = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'esp32', 'ZigmonGateway')
m = open(os.path.join(SK, 'mod_tuyalock.cpp'), encoding='utf-8').read()
fails = []
def check(c, what):
    print(('ok    ' if c else 'FAIL  ') + what)
    if not c: fails.append(what)

check('bool useV2 = lc.sec[0] && (lc.secV2On || !lc.v2Seen);' in m, 'V2 first when its key is known and nothing heard says it is off')
check(re.search(r'struct Lock \{.*?bool v2Seen;', m, re.S) is not None, 'the lock remembers whether an advertisement was heard')
sd = m[m.index('void TuyaLock::scanDone'):]
sd = sd[:sd.index('\n}\n')]
check('l->v2Seen = true;' in sd, 'a scan marks it heard')
ra = m[m.index('void TuyaLock::runAction'):]
check('lc.v2Seen = l->v2Seen;' in ra and 'lc.v2Seen = true;' in ra, 'the job copies it, and its own scan marks it')
fb = ra[ra.index('bool useV2'):]
fb = fb[:fb.index('if (!infoOk) {')]
check('if (!infoOk && !t->bad && lc.sec[0] && cl->isConnected())' in fb and 'useV2 = !useV2;' in fb,
      'no answer: the other login (V2 after classic, classic after V2)')
check('useV2 ? lc.sec : nullptr' in fb[fb.index('useV2 = !useV2;'):], 'the second login uses the key only for V2')
sv = m[m.index('  void save() {'):]
sv = sv[:sv.index('\n  }\n')]
check('v2Seen' not in sv, 'not saved: after a restart it is learnt again')
if fails:
    print('FAILED: %d' % len(fails)); sys.exit(1)
print('all passed')
