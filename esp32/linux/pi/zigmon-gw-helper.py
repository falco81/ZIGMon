#!/usr/bin/python3
"""ZIGMon Gateway for Raspberry Pi: the root helper. The gateway runs as an unprivileged user (zigmon-gw, with
NoNewPrivileges); the few things it may ask root for go through here, each one checked against a fixed list:

    pirate-audio {"on": true|false}   the Pimoroni Pirate Audio HAT's lines in config.txt (its DAC, SPI for the
                                      display, the amplifier's enable pin); a reboot makes them work
    timezone     {"zone": "Europe/Prague"}   the system's time zone (timedatectl), a tz database name that exists
    hostname     {"name": "zigmon-pi"}       the system's host name (hostnamectl) and its /etc/hosts line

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
# SPI0 through the spi0-2cs overlay (CE0 GPIO 8, CE1 GPIO 7: the display stays /dev/spidev0.1) with MISO (GPIO 9) not
# claimed: it is the ST7789's D/C pin, which the gateway drives; with plain dtparam=spi=on the SPI driver holds it and
# the kernel refuses it (EBUSY). No dtparam lines: after an overlay line (Raspberry Pi OS's config.txt has
# dtoverlay=vc4-kms-v3d above) a dtparam would be that overlay's parameter. No gpio-poweroff on 13: the backlight.
PIRATE = ['dtoverlay=spi0-2cs,no_miso', 'dtoverlay=hifiberry-dac', 'gpio=25=op,dh']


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
        out += ['', BEGIN, '[all]'] + PIRATE + [END]
    return '\n'.join(out) + '\n'


def mark_reboot(data=DATA):
    """config.txt changed: written down with this boot's id, so the gateway asks for a reboot until there was one."""
    try:
        with open('/proc/sys/kernel/random/boot_id', encoding='ascii') as f:
            bid = f.read().strip()
        d = os.path.join(data, 'helper')
        os.makedirs(d, exist_ok=True)
        p = os.path.join(d, 'reboot-pending')
        with open(p, 'w', encoding='ascii') as f:
            f.write(bid + '\n')
        try:
            pw = pwd.getpwnam('zigmon-gw')
            os.chown(p, pw.pw_uid, pw.pw_gid)
        except KeyError:
            pass
    except OSError:
        pass


def zone_ok(zone, root='/'):
    return bool(re.fullmatch(r'[A-Za-z0-9_+\-]+(/[A-Za-z0-9_+\-]+)*', zone or '')) and '..' not in zone and \
        os.path.isfile(os.path.join(root, 'usr/share/zoneinfo', zone))


def boot_dir():
    """Bookworm and Trixie keep config.txt in /boot/firmware, older images in /boot."""
    return '/boot/firmware' if os.path.isfile('/boot/firmware/config.txt') else '/boot'


def handle(req, root='/', boot=None, run=None):
    """One request -> the answer. run(argv) runs a command (the tests record it)."""
    run = run or (lambda argv: subprocess.run(argv, capture_output=True, timeout=30).returncode)
    boot = boot or boot_dir()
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
            mark_reboot()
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
    if verb == 'hostname':
        name = args.get('name')
        if not isinstance(name, str) or not re.fullmatch(r'[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?', name):
            ans['error'] = 'name: a host name (a-z, 0-9 and -, up to 63)'
            return ans
        if run(['hostnamectl', 'set-hostname', name]) != 0:
            ans['error'] = 'hostnamectl refused it'
            return ans
        hosts = os.path.join(root, 'etc/hosts')
        try:
            with open(hosts, encoding='utf-8') as f:
                text = f.read()
        except OSError:
            text = ''
        new = hosts_with(text, name)
        if new != text:
            with open(hosts + '.zgw-tmp', 'w', encoding='utf-8') as f:
                f.write(new)
            os.replace(hosts + '.zgw-tmp', hosts)
        ans['ok'] = True
        return ans
    ans['error'] = 'not something the helper does'
    return ans


def hosts_with(text, name):
    """/etc/hosts with Debian's 127.0.1.1 line naming the host; the other lines as they were."""
    lines = text.split('\n') if text else []
    done = False
    for i, ln in enumerate(lines):
        if ln.split()[:1] == ['127.0.1.1']:
            lines[i] = '127.0.1.1\t' + name
            done = True
    if not done:
        while lines and lines[-1] == '':
            lines.pop()
        lines.append('127.0.1.1\t' + name)
    return '\n'.join(lines).rstrip('\n') + '\n'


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
