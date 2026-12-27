#!/usr/bin/env python3
"""(Pi) The SD card's first start settings and the installer (esp32/linux/pi/):

  * the template (zigmon-gw.txt) as it comes parses to nothing: every example is a note, never a value; not filled
    in, the first start reader leaves it as it is and applies nothing;
  * the reader takes Windows line ends, a UTF-8 BOM, Notepad's ANSI, "quotes", a # inside a password, and says which
    lines it did not take (unknown settings, a setting given twice);
  * the checks: the host name made lower case, a bad one refused; ed25519 / ECDSA / RSA >= 3072 keys taken, RSA 2048,
    a private key and garbage refused; a user name with a shell's characters, root and other system users refused;
    an address with its prefix; the time zone only when the zone exists;
  * applying (into a fake root, every command recorded, none run): the NetworkManager keyfile root-only with the
    password in it and nowhere on a command line; passwords only on chpasswd's stdin; the sshd drop-in with password
    and root login as asked; firstboot.json 0600 with the gateway's values; nothing secret printed;
  * afterwards zigmon-gw.txt is gone and zigmon-gw.applied.txt has every password blanked and the problems noted;
  * install.sh into a fake root and boot folder: the program, the units enabled, the user, the udev and polkit rules,
    g_serial, dtoverlay=dwc2 once however often it runs, the template with Windows line ends; not over a filled file;
  * image.sh on a small two-partition image made here (FAT boot + ext4 root, like Raspberry Pi OS's): the result
    holds all of it (only when loop devices can be used here).

    python3 test/review593_pizero_firstboot.py < /dev/null
"""
import base64
import importlib.util
import json
import os
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
PI = HERE / 'esp32' / 'linux' / 'pi'
W = Path(tempfile.mkdtemp(prefix='zigmon-pifb-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


spec = importlib.util.spec_from_file_location('fb', str(PI / 'zigmon-gw-firstboot.py'))
fb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fb)
TEMPLATE = (PI / 'zigmon-gw.txt').read_text(encoding='utf-8')


def ssh_blob(*fields):
    return base64.b64encode(b''.join(struct.pack('>I', len(f)) + f for f in fields)).decode()


ED = 'ssh-ed25519 ' + ssh_blob(b'ssh-ed25519', b'\x11' * 32) + ' someone@pc'
RSA2048 = 'ssh-rsa ' + ssh_blob(b'ssh-rsa', b'\x01\x00\x01', b'\x00' + b'\xc3' * 256) + ' old@pc'
RSA3072 = 'ssh-rsa ' + ssh_blob(b'ssh-rsa', b'\x01\x00\x01', b'\x00' + b'\xc3' * 384) + ' new@pc'

# ---- 1. the template ------------------------------------------------------------------------------------------------
print('the template')
vals, probs = fb.parse(TEMPLATE)
check(vals == {'wifi_ssid': '', 'wifi_password': ''} and probs == [], 'the template parses to values: %r %r' % (vals, probs))
for line in TEMPLATE.splitlines():
    s = line.strip()
    if s.startswith('#wifi') or s.startswith('#') and '=' in s and not s.startswith('# example:') and not s.startswith('# '):
        k = s.lstrip('#').split('=')[0].strip()
        check(k in fb.KEYS, 'a commented setting the reader does not know: %r' % k)
keys_in_template = {l.strip().lstrip('#').split('=')[0].strip() for l in TEMPLATE.splitlines()
                    if '=' in l and not l.strip().startswith('# ')}
for k in fb.KEYS:
    check(k in keys_in_template, 'the template lacks %s' % k)
    check('# example: %s =' % k in TEMPLATE, 'no example for %s' % k)
ok, probs = fb.check(vals)
check('wifi_ssid' not in ok and any(p.startswith('wifi_ssid: missing') for p in probs), 'the template\'s check: %r' % probs)

# ---- 2. reading ------------------------------------------------------------------------------------------------------
print('reading')
raw = ('\ufeff# notes\r\nwifi_ssid = "Home Net "\r\nwifi_password=pa#ss word1\r\n# example: name = Fake\r\n'
       'name = Obývák Pi\r\nfoo = bar\r\nhostname=First\r\nhostname = Zigmon-Kitchen\r\n').encode('utf-8')
vals, probs = fb.parse(fb.decode(raw))
check(vals.get('wifi_ssid') == 'Home Net ' and vals.get('wifi_password') == 'pa#ss word1' and vals.get('name') == 'Obývák Pi',
      'the values: %r' % vals)
check(vals.get('hostname') == 'Zigmon-Kitchen' and any('given again' in p for p in probs)
      and any("unknown setting 'foo'" in p for p in probs), 'the problems: %r' % probs)
check(fb.decode('wifi_ssid = Kavárna\r\n'.encode('cp1252')).startswith('wifi_ssid = Kav'), 'Notepad\'s ANSI')

# ---- 3. the checks ----------------------------------------------------------------------------------------------------
print('the checks')
zones = {'Europe/Prague'}
base = {'wifi_ssid': 'Home', 'wifi_password': 'secret pass 1'}
ok, probs = fb.check(dict(base, hostname='Zigmon-Kitchen', timezone='Europe/Prague', static_ip='192.168.1.50/24',
                          static_gateway='192.168.1.1', static_dns='192.168.1.1, 1.1.1.1', wifi_country='cz'),
                     zone_exists=lambda z: z in zones)
check(probs == [] and ok['hostname'] == 'zigmon-kitchen' and ok['wifi_country'] == 'CZ' and ok['static_dns'] == ['192.168.1.1', '1.1.1.1'],
      'good values: %r %r' % (ok, probs))
for k, v in (('hostname', '-bad-'), ('hostname', 'a b'), ('timezone', 'Mars/Base'), ('timezone', '../../etc/passwd'),
             ('static_ip', '192.168.1.50'), ('wifi_password', 'short'), ('zigmon_address', 'http://1.2.3.4'),
             ('ssh_user', 'a;rm -rf /'), ('ssh_user', 'root'), ('ssh_user', 'Admin'), ('ssh_user', '$(id)'),
             ('ssh_public_key', RSA2048), ('ssh_public_key', '-----BEGIN OPENSSH PRIVATE KEY----- abc'),
             ('ssh_public_key', 'ssh-ed25519 notbase64!!'), ('ssh_public_key', 'ssh-dss AAAA x'),
             ('admin_password', 'x' * 65), ('root_password', 'has:colon1'), ('wifi_hidden', 'maybe')):
    ok, probs = fb.check(dict(base, **{k: v}), zone_exists=lambda z: z in zones)
    check(k not in ok and any(p.startswith(k + ':') for p in probs), '%s=%r was taken: %r %r' % (k, v, ok.get(k), probs))
for key in (ED, RSA3072):
    check(fb.check_ssh_key(key) == '', 'a good key refused: %s' % fb.check_ssh_key(key))
ok, probs = fb.check(dict(base, ssh='on', ssh_user='admin'))
check('ssh' not in ok and any('could not log in' in p for p in probs), 'SSH on with no way in: %r' % probs)

# ---- 4. applying into a fake root ------------------------------------------------------------------------------------
print('applying')
root = W / 'root'
(root / 'etc').mkdir(parents=True)
(root / 'etc' / 'hosts').write_text('127.0.0.1\tlocalhost\n127.0.1.1\traspberrypi\n')
(root / 'usr/share/zoneinfo/Europe').mkdir(parents=True)
(root / 'usr/share/zoneinfo/Europe/Prague').write_bytes(b'TZif2...binary...\nCET-1CEST,M3.5.0,M10.5.0/3\n')
rec = []
sysm = fb.System(str(root), record=rec)
said = []
ok, probs = fb.check(dict(base, hostname='kitchen', timezone='Europe/Prague', admin_password='admin pass 12',
                          ssh='on', ssh_user='admin', ssh_public_key=ED, ssh_password='user pass 123', ssh_sudo='yes',
                          ssh_password_login='yes', ssh_root_login='yes', root_password='root pass 123',
                          zigmon_address='https://192.168.1.10/', name='Kitchen Pi'),
                     zone_exists=lambda z: os.path.isfile(root / 'usr/share/zoneinfo' / z))
check(probs == [], 'the values: %r' % probs)
aprobs, gw = fb.apply(ok, sysm, said.append)
check(aprobs == [], 'applying: %r' % aprobs)
nm = root / 'etc/NetworkManager/system-connections/zigmon-wifi.nmconnection'
check(nm.exists() and stat.S_IMODE(nm.stat().st_mode) == 0o600 and 'psk=secret pass 1' in nm.read_text()
      and 'ssid=Home' in nm.read_text(), 'the keyfile')
argvs = json.dumps([r['argv'] for r in rec])
for secret in ('secret pass 1', 'user pass 123', 'root pass 123', 'admin pass 12'):
    check(secret not in argvs, 'a password on a command line: %s' % secret[:4])
    check(all(secret not in s for s in said), 'a password said')
check(sum(1 for r in rec if r['argv'] == ['chpasswd'] and r['stdin_len'] > 0) == 2, 'chpasswd on stdin: %r' % rec)
check(['useradd', '--create-home', '--shell', '/bin/bash', '--groups', 'sudo', 'admin'] in [r['argv'] for r in rec], 'useradd')
ak = root / 'home/admin/.ssh/authorized_keys'
check(ak.exists() and ak.read_text().strip() == ED and stat.S_IMODE(ak.stat().st_mode) == 0o600, 'authorized_keys')
drop = (root / 'etc/ssh/sshd_config.d/50-zigmon-gw.conf').read_text()   # (1.15.0) the helper's name
check('PasswordAuthentication yes' in drop and 'PermitRootLogin yes' in drop, 'the drop-in: %r' % drop)
check(any('WARNING' in s for s in said), 'no warning for password/root login: %r' % said)
check('127.0.1.1\tkitchen' in (root / 'etc/hosts').read_text(), 'the hosts file')
check(gw.get('tz_posix') == 'CET-1CEST,M3.5.0,M10.5.0/3' and gw.get('admin_password') == 'admin pass 12'
      and gw.get('zigmon_address') == 'https://192.168.1.10' and gw.get('name') == 'Kitchen Pi', 'the gateway\'s values: %r' %
      {k: v for k, v in gw.items() if k != 'admin_password'})
# sshd -t refusing: the drop-in taken back
class Refusing(fb.System):
    def run(self, argv, stdin=None):
        return (1, 'bad') if argv[:2] == ['sshd', '-t'] else (0, '')
r2 = W / 'root2'
r2.mkdir()
aprobs, _ = fb.apply({'ssh': True, 'ssh_root_login': True}, Refusing(str(r2)), lambda s: None)
check(not (r2 / 'etc/ssh/sshd_config.d/50-zigmon-gw.conf').exists() and any('sshd -t' in p for p in aprobs), 'a refused drop-in kept')
blanked = fb.blank('wifi_ssid = Home\r\nwifi_password = secret pass 1\r\n# example: wifi_password = x\r\nroot_password=root pass 123\r\n',
                   ['hostname: bad'], '2026-01-01 10:00')
check('secret pass 1' not in blanked and 'root pass 123' not in blanked and 'wifi_ssid = Home' in blanked
      and '# NOT applied: hostname: bad' in blanked and '\r\n' in blanked, 'blank: %r' % blanked)

# ---- 5. the whole run (main): the card's file -------------------------------------------------------------------------
print('the first start, end to end')
boot = W / 'boot'
boot.mkdir()
(boot / 'zigmon-gw.txt').write_bytes(TEMPLATE.replace('\n', '\r\n').encode())
r = subprocess.run([sys.executable, '-I', str(PI / 'zigmon-gw-firstboot.py'), '--boot', str(boot), '--root', str(W / 'root3'),
                    '--record'], capture_output=True, text=True)
check(r.returncode == 0 and 'not filled in' in r.stdout and (boot / 'zigmon-gw.txt').exists()
      and not (boot / 'zigmon-gw.applied.txt').exists(), 'the template as it comes: %r' % r.stdout)
filled = TEMPLATE.replace('wifi_ssid =\n', 'wifi_ssid = Home\n').replace('wifi_password =\n', 'wifi_password = secret pass 1\n')
filled = filled.replace('#admin_password =', 'admin_password = admin pass 12').replace('#hostname =', 'hostname = Bad Name')
(boot / 'zigmon-gw.txt').write_bytes(b'\xef\xbb\xbf' + filled.replace('\n', '\r\n').encode())
r = subprocess.run([sys.executable, '-I', str(PI / 'zigmon-gw-firstboot.py'), '--boot', str(boot), '--root', str(W / 'root3'),
                    '--record'], capture_output=True, text=True)
check(r.returncode == 0, 'main: %s %s' % (r.stdout, r.stderr))
check(not (boot / 'zigmon-gw.txt').exists() and (boot / 'zigmon-gw.applied.txt').exists(), 'the file not renamed')
applied = (boot / 'zigmon-gw.applied.txt').read_text(encoding='utf-8')
check('secret pass 1' not in applied and 'admin pass 12' not in applied and 'wifi_ssid = Home' in applied
      and '# NOT applied: hostname:' in applied, 'the applied file: %r' % applied[:400])
check('secret pass 1' not in r.stdout and 'admin pass 12' not in r.stdout, 'a secret printed')
fbj = W / 'root3' / 'var/lib/zigmon-gw/firstboot.json'
check(fbj.exists() and stat.S_IMODE(fbj.stat().st_mode) == 0o600 and json.loads(fbj.read_text()).get('admin_password') == 'admin pass 12'
      and any('hostname' in p for p in json.loads(fbj.read_text()).get('problems')), 'firstboot.json')

# ---- 6. install.sh into a fake root ----------------------------------------------------------------------------------
print('install.sh')
if os.geteuid() != 0:
    print('  (not root: install.sh and image.sh are not tried)')
else:
    froot = W / 'froot'
    for d in ('etc', 'boot/firmware'):
        (froot / d).mkdir(parents=True)
    for f, txt in (('etc/passwd', 'root:x:0:0:root:/root:/bin/bash\n'), ('etc/group', 'root:x:0:\ndialout:x:20:\n'),
                   ('etc/shadow', 'root:*:19000:0:99999:7:::\n'), ('etc/gshadow', 'root:*::\ndialout:*::\n')):
        (froot / f).write_text(txt)
    (froot / 'etc/shadow').chmod(0o640)
    (froot / 'boot/firmware/config.txt').write_text('[all]\narm_64bit=1\n')
    fakebin = W / 'zigmon-gw'
    fakebin.write_text('#!/bin/sh\necho fake\n')
    fakebin.chmod(0o755)
    for _ in range(2):
        r = subprocess.run(['bash', str(PI / 'install.sh'), '--root', str(froot), '--boot', str(froot / 'boot/firmware'),
                            '--bin', str(fakebin)], capture_output=True, text=True)
        check(r.returncode == 0, 'install.sh: %s %s' % (r.stdout, r.stderr))
    for f in ('opt/zigmon-gw/zigmon-gw', 'opt/zigmon-gw/zigmon-gw-firstboot.py', 'etc/systemd/system/zigmon-gw.service',
              'etc/systemd/system/zigmon-gw-firstboot.service', 'etc/udev/rules.d/90-zigmon-gw-led.rules',
              'etc/polkit-1/rules.d/50-zigmon-gw.rules', 'etc/modules-load.d/zigmon-gw.conf',
              'etc/dbus-1/system.d/zigmon-gw-bluez.conf', 'etc/NetworkManager/conf.d/zigmon-gw-wifi-powersave.conf'):
        check((froot / f).exists(), 'not installed: %s' % f)
    for u in ('zigmon-gw', 'zigmon-gw-firstboot'):
        lk = froot / 'etc/systemd/system/multi-user.target.wants' / (u + '.service')
        check(lk.is_symlink() and os.readlink(lk) == '/etc/systemd/system/%s.service' % u, 'not enabled: %s' % u)
    check((froot / 'etc/systemd/system/serial-getty@ttyGS0.service').is_symlink()
          and os.readlink(froot / 'etc/systemd/system/serial-getty@ttyGS0.service') == '/dev/null', 'a login prompt on ttyGS0')
    bz = (froot / 'etc/dbus-1/system.d/zigmon-gw-bluez.conf').read_text()
    check('policy user="zigmon-gw"' in bz and 'send_destination="org.bluez"' in bz and 'context="default"' not in bz, 'the BlueZ D-Bus policy: the gateway\'s user only')
    check('wifi.powersave = 2' in (froot / 'etc/NetworkManager/conf.d/zigmon-gw-wifi-powersave.conf').read_text(), 'Wi-Fi power save off')
    check((froot / 'var/log/journal').is_dir(), 'the journal kept across reboots')
    check((froot / 'etc/systemd/system/zigmon-gw-helper.path').is_file() and (froot / 'opt/zigmon-gw/zigmon-gw-helper.py').is_file()
          and os.path.islink(froot / 'etc/systemd/system/multi-user.target.wants/zigmon-gw-helper.path'), 'the root helper installed and enabled')
    check('-p a2dp-source -p hfp-ag -p hsp-ag' in (froot / 'etc/systemd/system/bluealsa.service.d/zigmon-gw.conf').read_text(),
          'bluez-alsa\'s profiles')
    check(any(l.startswith('dialout:') and l.rstrip().endswith('zigmon-gw') for l in (froot / 'etc/group').read_text().splitlines()),
          'the user not in dialout: %r' % (froot / 'etc/group').read_text())
    check(sum(1 for l in (froot / 'etc/passwd').read_text().splitlines() if l.startswith('zigmon-gw:')) == 1,
          'the user: %r' % (froot / 'etc/passwd').read_text())
    cfg = (froot / 'boot/firmware/config.txt').read_text()
    check(cfg.count('dtoverlay=dwc2') == 1 and cfg.startswith('[all]\narm_64bit=1\n'), 'config.txt: %r' % cfg)
    tpl = (froot / 'boot/firmware/zigmon-gw.txt').read_bytes()
    check(tpl.count(b'\r\n') > 20 and fb.parse(fb.decode(tpl))[0] == {'wifi_ssid': '', 'wifi_password': ''}, 'the template on the card')
    (froot / 'boot/firmware/zigmon-gw.txt').write_text('wifi_ssid = Mine\n')
    subprocess.run(['bash', str(PI / 'install.sh'), '--root', str(froot), '--boot', str(froot / 'boot/firmware'), '--bin', str(fakebin)],
                   capture_output=True, text=True)
    check((froot / 'boot/firmware/zigmon-gw.txt').read_text() == 'wifi_ssid = Mine\n', 'a filled file overwritten')

    # ---- 7. image.sh on a small image like Raspberry Pi OS's ------------------------------------------------------------
    print('image.sh')
    import re as _re

    def loops(path):
        """Loop devices for the image's two partitions, by offset (as image.sh does)."""
        dump = subprocess.run(['sfdisk', '--dump', str(path)], capture_output=True, text=True).stdout
        out = []
        for m in _re.finditer(r'start=\s*(\d+), size=\s*(\d+)', dump):
            r = subprocess.run(['losetup', '--find', '--show', '--offset', str(int(m.group(1)) * 512), '--sizelimit',
                                str(int(m.group(2)) * 512), str(path)], capture_output=True, text=True)
            if r.returncode:
                return None
            out.append(r.stdout.strip())
        return out

    tools = all(shutil.which(t) for t in ('losetup', 'sfdisk', 'mkfs.vfat', 'mkfs.ext4', 'xz', 'mcopy'))
    os.environ['MTOOLS_SKIP_CHECK'] = '1'
    img = W / 'base.img'
    FAT = '%s@@%d' % (img, 2048 * 512)
    devs = None
    if tools:
        subprocess.run(['truncate', '-s', '96M', str(img)], check=True)
        subprocess.run(['sfdisk', '-q', str(img)], input='label: dos\nstart=2048, size=32768, type=c\nstart=34816, type=83\n',
                       text=True, check=True)
        devs = loops(img)
    if not devs:
        print('  (no loop devices here: image.sh is not tried)')
    else:
        mnt = W / 'm'
        mnt.mkdir()
        try:
            subprocess.run(['mkfs.vfat', '-F', '32', '-n', 'bootfs', devs[0]], capture_output=True, check=True)
            subprocess.run(['mkfs.ext4', '-q', '-F', '-L', 'rootfs', devs[1]], capture_output=True, check=True)
            subprocess.run(['mount', devs[1], str(mnt)], check=True)
            for d in ('etc', 'boot/firmware'):
                (mnt / d).mkdir(parents=True, exist_ok=True)
            for f in ('etc/passwd', 'etc/group', 'etc/shadow', 'etc/gshadow'):
                txt = (froot / f).read_text()
                (mnt / f).write_text(''.join(l + '\n' for l in txt.splitlines() if not l.startswith('zigmon-gw:')))
            subprocess.run(['umount', str(mnt)], check=True)
            (W / 'config.txt').write_text('[all]\n')
            subprocess.run(['mcopy', '-i', FAT, str(W / 'config.txt'), '::config.txt'], check=True)
        finally:
            subprocess.run(['umount', str(mnt)], capture_output=True)
            for dv in devs:
                subprocess.run(['losetup', '-d', dv])
        subprocess.run(['xz', '-T0', '-1', str(img)], check=True)
        out = W / 'zigmon-gw-pi.img.xz'
        r = subprocess.run(['bash', str(PI / 'image.sh'), '--base', str(img) + '.xz', '--bin', str(fakebin), '--out', str(out),
                            '--grow', '32'], capture_output=True, text=True)
        check(r.returncode == 0 and out.exists() and (W / 'zigmon-gw-pi.img.xz.sha256').exists(),
              'image.sh: %s %s' % (r.stdout[-600:], r.stderr[-600:]))
        if out.exists():
            got = W / 'got.img'
            with open(got, 'wb') as f:
                subprocess.run(['xz', '-dc', str(out)], stdout=f, check=True)
            dump = subprocess.run(['sfdisk', '--dump', str(got)], capture_output=True, text=True).stdout
            sizes = [int(x) for x in _re.findall(r'size=\s*(\d+)', dump)]
            check(len(sizes) == 2 and sizes[1] * 512 >= (96 - 17 + 32 - 1) * 1024 * 1024, 'the root partition not grown: %r' % sizes)
            devs = loops(got)
            try:
                subprocess.run(['mount', devs[1], str(mnt)], check=True)
                check((mnt / 'opt/zigmon-gw/zigmon-gw').exists()
                      and (mnt / 'etc/systemd/system/multi-user.target.wants/zigmon-gw.service').is_symlink()
                      and any(l.startswith('zigmon-gw:') for l in (mnt / 'etc/passwd').read_text().splitlines()),
                      'the image\'s root')
                subprocess.run(['umount', str(mnt)], check=True)
                gfat = '%s@@%d' % (got, 2048 * 512)
                cfgt = subprocess.run(['mtype', '-i', gfat, '::config.txt'], capture_output=True, text=True).stdout
                tplt = subprocess.run(['mtype', '-i', gfat, '::zigmon-gw.txt'], capture_output=True, text=True).stdout
                check('dtoverlay=dwc2' in cfgt and 'wifi_ssid =' in tplt, 'the image\'s boot partition: %r' % cfgt)
            finally:
                subprocess.run(['umount', str(mnt)], capture_output=True)
                for dv in devs or []:
                    subprocess.run(['losetup', '-d', dv])

shutil.rmtree(W, ignore_errors=True)
if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_firstboot: all good')
