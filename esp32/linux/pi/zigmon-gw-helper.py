#!/usr/bin/python3
"""ZIGMon Gateway for Raspberry Pi: the root helper. The gateway runs as an unprivileged user (zigmon-gw, with
NoNewPrivileges); the few things it may ask root for go through here, each one checked against a fixed list:

    pirate-audio {"on": true|false}   the Pimoroni Pirate Audio HAT's lines in config.txt (its DAC, SPI for the
                                      display, the amplifier's enable pin); a reboot makes them work
    timezone     {"zone": "Europe/Prague"}   the system's time zone (timedatectl), a tz database name that exists

The gateway writes /var/lib/zigmon-gw/helper/request.json ({"id", "verb", "args"}); zigmon-gw-helper.path starts this
as root, which answers in result.json ({"id", "ok", "error", "reboot"}) and deletes the request. Nothing else is
accepted, no argument reaches a shell. Tested by test/review593_pizero_pirate.py (config.txt kept tidy: one block, no
duplicate lines, taken out again when switched off).
"""
import json
import os
import pwd
import re
import subprocess
import sys

DATA = '/var/lib/zigmon-gw'
BEGIN = '# --- ZIGMon Gateway: Pirate Audio (zigmon-gw-helper keeps this block) ---'
END = '# --- end of ZIGMon Gateway: Pirate Audio ---'
PIRATE = ['dtparam=spi=on', 'dtoverlay=hifiberry-dac', 'gpio=25=op,dh']


def config_pirate(text, on):
    """config.txt with the Pirate Audio block put in (on) or taken out (off). Idempotent; a line already set outside
    the block is not repeated in it; the rest of the file is left as it was."""
    lines = text.replace('\r\n', '\n').split('\n')
    out, inside = [], False
    for ln in lines:
        if ln.strip() == BEGIN:
            inside = True
            continue
        if ln.strip() == END:
            inside = False
            continue
        if not inside:
            out.append(ln)
    while out and out[-1] == '':
        out.pop()
    if on:
        have = {ln.strip() for ln in out if not ln.strip().startswith('#')}
        need = [ln for ln in PIRATE if ln not in have]
        out += ['', BEGIN, '[all]'] + need + [END]
    return '\n'.join(out) + '\n'


def zone_ok(zone, root='/'):
    return bool(re.fullmatch(r'[A-Za-z0-9_+\-]+(/[A-Za-z0-9_+\-]+)*', zone or '')) and '..' not in zone and \
        os.path.isfile(os.path.join(root, 'usr/share/zoneinfo', zone))


def handle(req, root='/', boot='/boot/firmware', run=None):
    """One request -> the answer. run(argv) runs a command (the tests record it)."""
    run = run or (lambda argv: subprocess.run(argv, capture_output=True, timeout=30).returncode)
    verb = req.get('verb')
    args = req.get('args') if isinstance(req.get('args'), dict) else {}
    ans = {'id': str(req.get('id') or '')[:40], 'ok': False, 'error': '', 'reboot': False}
    if verb == 'pirate-audio':
        on = args.get('on')
        if not isinstance(on, bool):
            ans['error'] = 'on: true or false'
            return ans
        cfg = os.path.join(boot, 'config.txt')
        try:
            with open(cfg, encoding='utf-8') as f:
                old = f.read()
        except OSError:
            old = ''
        new = config_pirate(old, on)
        if new != old.replace('\r\n', '\n') or not old.endswith('\n'):
            with open(cfg + '.zgw-tmp', 'w', encoding='utf-8') as f:
                f.write(new)
            os.replace(cfg + '.zgw-tmp', cfg)
            ans['reboot'] = True
        ans['ok'] = True
        return ans
    if verb == 'timezone':
        zone = args.get('zone')
        if not isinstance(zone, str) or not zone_ok(zone, root):
            ans['error'] = 'zone: a tz database name, like Europe/Prague'
            return ans
        if run(['timedatectl', 'set-timezone', zone]) != 0:
            ans['error'] = 'timedatectl refused it'
            return ans
        ans['ok'] = True
        return ans
    ans['error'] = 'not something the helper does'
    return ans


def main():
    d = os.path.join(DATA, 'helper')
    req_p, res_p = os.path.join(d, 'request.json'), os.path.join(d, 'result.json')
    try:
        st = os.lstat(req_p)
        if not os.path.isfile(req_p) or os.path.islink(req_p) or st.st_size > 4096:
            os.remove(req_p)
            return 0
        with open(req_p, encoding='utf-8') as f:
            req = json.load(f)
    except (OSError, ValueError):
        return 0
    finally:
        try:
            os.remove(req_p)
        except OSError:
            pass
    ans = handle(req if isinstance(req, dict) else {})
    tmp = res_p + '.tmp'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump(ans, f)
    try:
        pw = pwd.getpwnam('zigmon-gw')
        os.chown(tmp, pw.pw_uid, pw.pw_gid)
    except KeyError:
        pass
    os.replace(tmp, res_p)
    print('zigmon-gw-helper: %s: %s' % (req.get('verb') if isinstance(req, dict) else '?', 'done' if ans['ok'] else ans['error']))
    return 0


if __name__ == '__main__':
    sys.exit(main())
