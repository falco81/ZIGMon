#!/usr/bin/env python3
"""(5.78.3 / gateway 1.6.3) Silent mode: one switch in the gateway's System settings darkens every
LED the board has (status RGB, second LED, link LED, RJ45 jack LEDs). Off by default; applied at once;
identify, the LED tests and the button countdown still show. Static checks on the firmware sources."""
import os, re, sys

SK = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'esp32', 'ZigmonGateway')
def rd(n): return open(os.path.join(SK, n), encoding='utf-8').read()
fails = []
def check(c, what):
    print(('ok    ' if c else 'FAIL  ') + what)
    if not c: fails.append(what)

h = rd('core_silent.h') if os.path.exists(os.path.join(SK, 'core_silent.h')) else ''
c = rd('core_silent.cpp') if os.path.exists(os.path.join(SK, 'core_silent.cpp')) else ''
check('bool on()' in h and 'void set(bool on)' in h, 'core_silent.h: on() and set()')
check('getBool(K_SILENT, false)' in c, 'off by default (NVS, false)')
check('putBool(K_SILENT' in c and 'board::ledsApply()' in c, 'set() saves and re-applies the board LEDs at once')

sch = rd('core_cfgschema.cpp')
sysblk = sch[sch.index('static const Field kSystem[]'):]
sysblk = sysblk[:sysblk.index('};')]
check('BOOL("silent", "Silent mode"' in sysblk, 'a Silent mode switch in the System section')

api = rd('api_config.cpp')
check('tmp["silent"] = silent::on()' in api, 'the System section shows its value')
check('silent::set(sv.as<bool>())' in api and '"silent: true or false"' in api, 'saving it applies it, a non-bool refused')

b = rd('core_board_hw.cpp')
rj = b[b.index('void applyRj45(bool on)'):]
rj = rj[:rj.index('\n}\n')]
check('silent::on()' in rj and rj.index('silent::on()') < rj.index('digitalWrite'), 'RJ45 LEDs dark in silent mode')
lp = b[b.index('void loop() {'):]
lp = lp[:lp.index('\n}\n')]
check('eth::linkUp() && !silent::on()' in lp, 'link LED dark in silent mode (unless the led module overrides)')
check('void ledsApply()' in b and 'g_linkLit = -1' in b, 'ledsApply re-writes the RJ45 and link LEDs')

m = rd('mod_led.cpp')
check('silent::on() && !holding && !testOn_ && !test2On_ && !ident_.active(now)' in m, 'led module: quiet unless identify/test/countdown')
q = m[m.index('const bool quiet'):]
check(re.search(r'if \(quiet\) \{\s*c = led::BLACK;\s*lit2 = false;', q) is not None, 'led module: RGB and second LED dark when quiet')
check(q.index('const bool quiet') < q.index('out_.write(pin, c.r, c.g, c.b)'), 'decided before the LEDs are written')

w = rd('api_web.cpp')
check('d["silent"] = silent::on()' in w, 'status shows silent mode')

if fails:
    print('FAILED: %d' % len(fails)); sys.exit(1)
print('all passed')
