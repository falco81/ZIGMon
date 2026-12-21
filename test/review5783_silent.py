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
check('bool on()' in h and 'void set(bool on)' in h and 'bool dark(uint8_t bit)' in h, 'core_silent.h: on(), dark(), set()')
check('getBool(K_OLD, false)' in c and 'Settings s;' in c, 'off by default; a 1.6.3 switch read as Always')
check('putUInt(K_SET' in c and 'board::ledsApply()' in c, 'saving re-applies the board LEDs at once')

sch = rd('core_cfgschema.cpp')
sysblk = sch[sch.index('static const Field kSystem[]'):]
sysblk = sysblk[:sysblk.index('};')]
check('SEL("silent_mode", "Silent mode"' in sysblk and 'BOOL("silent_keep_rj45"' in sysblk, 'Silent mode and what stays lit in the System section')

api = rd('api_config.cpp')
check('tmp["silent_mode"]' in api, 'the System section shows its value')
check('silent::setJson(sd.as<JsonObjectConst>()' in api, 'saving it applies it')

b = rd('core_board_hw.cpp')
rj = b[b.index('void applyRj45(bool on)'):]
rj = rj[:rj.index('\n}\n')]
check('silent::dark(silent::K_RJ45)' in rj and rj.index('silent::dark') < rj.index('ledLevel('), 'RJ45 LEDs dark in silent mode unless kept')
lp = b[b.index('void loop() {'):]
lp = lp[:lp.index('\n}\n')]
check('eth::linkUp() && !silent::dark(silent::K_LINK)' in lp and 'silent::tick()' in lp, 'link LED dark in silent mode unless kept; the window checked each loop')
check('void ledsApply()' in b and 'g_linkLit = -1' in b, 'ledsApply re-writes the RJ45 and link LEDs')

m = rd('mod_led.cpp')
check('holding || identOn || (silent::brief() && (testOn_ || test2On_))' in m and 'silent::dark(silent::K_STATUS) && !asked' in m, 'led module: quiet unless kept; identify always shows (1.7.3), LED tests if kept, the countdown')
q = m[m.index('const bool quiet'):]
check(re.search(r'if \(quiet\) \{\s*c = led::BLACK;\s*lit2 = false;', q) is not None, 'led module: RGB and second LED dark when quiet')
check(q.index('const bool quiet') < q.index('out_.write(pin, c.r, c.g, c.b)'), 'decided before the LEDs are written')

w = rd('api_web.cpp')
check('d["silent"] = silent::on()' in w and 'silentOut(d["silent_set"]' in w and 'systemSilent(c, post)' in w, 'status shows silent mode; GET and POST /system/silent')

if fails:
    print('FAILED: %d' % len(fails)); sys.exit(1)
print('all passed')
