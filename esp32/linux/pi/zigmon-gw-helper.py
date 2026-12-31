#!/usr/bin/python3
"""ZIGMon Gateway for Raspberry Pi: the root helper. The gateway runs as an unprivileged user (zigmon-gw, with
NoNewPrivileges); the few things it may ask root for go through here, each one checked against a fixed list:

    pirate-audio {"on": true|false}   the Pimoroni Pirate Audio HAT's lines in config.txt (its DAC, SPI for the
                                      display, the amplifier's enable pin); a reboot makes them work
    timezone     {"zone": "Europe/Prague"}   the system's time zone (timedatectl), a tz database name that exists
    hostname     {"name": "zigmon-pi"}       the system's host name (hostnamectl) and its /etc/hosts line
    ssh-status, ssh-enable, sshd-config, root-password, user-add, user-del, user-sudo, user-password, key-add, key-del:
                 SSH (on/off, password and root login in /etc/ssh/sshd_config.d/50-zigmon-gw.conf, checked by sshd -t
                 and put back when refused) and the people's accounts (UID 1000+: sudo, passwords by chpasswd's stdin,
                 authorized_keys); root and zigmon-gw are never touched, the last sudo user stays
    wifi-kick    {"iface": "wlan0"}          the Wi-Fi watchdog's last step: ip link down and up
    bt-unblock   {}                          rfkill unblock bluetooth (Raspberry Pi OS can start with the radio blocked)
    i2c          {"on": true}                the header's I2C bus (GPIO 2/3) as /dev/i2c-1: dtoverlay=i2c1
    onewire      {"on": true, "pin": 4}      1-Wire on a GPIO (the kernel's w1-gpio, /sys/bus/w1/devices)
    system-update {"slot": "app0"|"app1"|"base"}   (helper 3) this helper, its units, the first start reader and the
                 BlueZ policy put in again from the system bundle inside the program that runs: an update over the air
                 brings them too. The program's bytes are read by root once, their SHA-256 checked against
                 firmware.json signed by the ZIGMon release key (the gateway keeps the manifest it was sent beside the
                 slot; the public keys are below); the base program (/opt/zigmon-gw/zigmon-gw, put there by root) needs
                 no signature. Every file goes to its own fixed place, never a path from the request; no downgrade.

The gateway writes /var/lib/zigmon-gw/helper/request.json ({"id", "verb", "args"}); zigmon-gw-helper.path starts this
as root, which answers in result.json ({"id", "ok", "error", "reboot"}) and deletes the request. Nothing else is
accepted, no argument reaches a shell. Tested by test/review593_pizero_pirate.py (config.txt kept tidy: one block, no
duplicate lines, taken out again when switched off).
"""
import base64
import binascii
import hashlib
import json
import os
import pwd
import re
import stat
import subprocess
import sys

DATA = '/var/lib/zigmon-gw'
# (1.15.0) asked for by the gateway (verb version): firmware that needs a newer helper says to run install.sh
HELPER_VERSION = 4
# (helper 3) the ZIGMon release keys (deploy/release-keys): firmware.json signed by one of them names the program a
# system update may take files from
RELEASE_KEYS = {
    'zigmon-release-1': '-----BEGIN PUBLIC KEY-----\nMCowBQYDK2VwAyEAErjsm6vu+D/XuWz77ZYD0QiIcAN/TNShUbcGrUJbhMc=\n'
                        '-----END PUBLIC KEY-----\n',
}
# (helper 3) what a system bundle may hold, each to its one place (under root) with its mode; nothing else is written
SYSTEM_FILES = {
    'zigmon-gw-helper.py': ('opt/zigmon-gw/zigmon-gw-helper.py', 0o755),
    'zigmon-gw-firstboot.py': ('opt/zigmon-gw/zigmon-gw-firstboot.py', 0o755),
    'zigmon-gw-bluez.conf': ('etc/dbus-1/system.d/zigmon-gw-bluez.conf', 0o644),
    'zigmon-gw.service': ('etc/systemd/system/zigmon-gw.service', 0o644),
    'zigmon-gw-firstboot.service': ('etc/systemd/system/zigmon-gw-firstboot.service', 0o644),
    'zigmon-gw-helper.path': ('etc/systemd/system/zigmon-gw-helper.path', 0o644),
    'zigmon-gw-helper.service': ('etc/systemd/system/zigmon-gw-helper.service', 0o644),
}
# the bundle in the program: MAGIC, its payload's length (4 bytes, big-endian) and SHA-256, the payload (the index's
# length, the index as JSON, the files one after another). Written in two halves here: this file is in the bundle too.
BUNDLE_MAGIC = b'ZGW-SYSTEM-' + b'BUNDLE-v1\x00'
BUNDLE_MOST = 4 * 1024 * 1024
PROGRAM_MOST = 64 * 1024 * 1024
BEGIN = '# --- ZIGMon Gateway: Pirate Audio (zigmon-gw-helper keeps this block) ---'
END = '# --- end of ZIGMon Gateway: Pirate Audio ---'
# SPI0 through the spi0-2cs overlay (CE0 GPIO 8, CE1 GPIO 7: the display stays /dev/spidev0.1) with MISO (GPIO 9) not
# claimed: it is the ST7789's D/C pin, which the gateway drives; with plain dtparam=spi=on the SPI driver holds it and
# the kernel refuses it (EBUSY). No dtparam lines: after an overlay line (Raspberry Pi OS's config.txt has
# dtoverlay=vc4-kms-v3d above) a dtparam would be that overlay's parameter. No gpio-poweroff on 13: the backlight.
# The backlight on GPIO 13 as PWM0 channel 1 (its brightness): dtoverlay=pwm,pin=13,func=4.
PIRATE = ['dtoverlay=spi0-2cs,no_miso', 'dtoverlay=hifiberry-dac', 'gpio=25=op,dh', 'dtoverlay=pwm,pin=13,func=4']


def safe_write(path, data, mode=0o600, owner=None, dir_fd=None):
    """(1.15.0) a file written as root in a directory someone else may own (the gateway's helper folder): never through
    a link someone planted - the name unlinked first, then created with O_EXCL|O_NOFOLLOW (a link put back in between
    makes it fail, not follow), its mode and owner set on the open descriptor, not on the path. With dir_fd (the folder
    opened by open_helper_dir) path is a bare name in it: the folder itself cannot be swapped for a link meanwhile."""
    try:
        st = os.lstat(path, dir_fd=dir_fd)
        if stat.S_ISDIR(st.st_mode):
            raise OSError('%s is a directory' % path)
        os.unlink(path, dir_fd=dir_fd)
    except FileNotFoundError:
        pass
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, 'O_NOFOLLOW', 0), mode, dir_fd=dir_fd)
    try:
        os.fchmod(fd, mode)
        if owner is not None:
            os.fchown(fd, owner[0], owner[1])
        os.write(fd, data.encode('utf-8') if isinstance(data, str) else data)
    finally:
        os.close(fd)


def open_helper_dir(data=None, create=False):
    """(1.15.0) the gateway's helper folder as a directory descriptor, never through a link: the data folder (root's
    /var/lib holds it, so its name cannot be swapped) and then helper in it, both O_DIRECTORY|O_NOFOLLOW. The gateway
    owns both, so it could put a link where helper was while root works in it; every name is then opened relative to
    this descriptor. The folder must be a real directory owned by the gateway's user (or root)."""
    data = data or DATA
    flags = os.O_RDONLY | os.O_DIRECTORY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_CLOEXEC', 0)
    top = os.open(data, flags)
    try:
        if create:
            try:
                os.mkdir('helper', 0o700, dir_fd=top)
            except FileExistsError:
                pass
        fd = os.open('helper', flags, dir_fd=top)
    finally:
        os.close(top)
    st = os.fstat(fd)
    own = gw_owner()
    if not stat.S_ISDIR(st.st_mode) or (os.geteuid() == 0 and st.st_uid not in (0, own[0] if own else 0)):
        os.close(fd)
        raise OSError('the helper folder is not the gateway\'s own')
    return fd


def gw_owner():
    try:
        pw = pwd.getpwnam('zigmon-gw')
        return (pw.pw_uid, pw.pw_gid)
    except KeyError:
        return None


def as_user(uid, gid, fn, real=True):
    """(1.15.0) fn() run in a child with the user's own ids (a file in someone's home, written as root, could follow a
    link they planted): its JSON-able result back over a pipe. Without root, or on a fake root (the tests: its users
    do not exist on this machine), it simply runs."""
    if os.geteuid() != 0 or not real:
        return fn()
    r, w = os.pipe()
    pid = os.fork()
    if pid == 0:
        os.close(r)
        code = 1
        try:
            os.setgroups([])
            os.setgid(gid)
            os.setuid(uid)
            os.umask(0o077)
            out = json.dumps(fn())
            os.write(w, out.encode('utf-8'))
            code = 0
        except BaseException:
            pass
        finally:
            os._exit(code)
    os.close(w)
    chunks = []
    while True:
        b = os.read(r, 65536)
        if not b:
            break
        chunks.append(b)
    os.close(r)
    _, status = os.waitpid(pid, 0)
    if status != 0 or not chunks:
        return [False, 'could not write the keys as the user', None]
    return json.loads(b''.join(chunks).decode('utf-8'))


def config_block(text, begin, end, lines):
    """config.txt with one of the helper's marked blocks put in (lines) or taken out (None): only the lines between
    its begin and end marks change, the rest of the file is left as it was. Idempotent."""
    rows = text.replace('\r\n', '\n').split('\n')
    out, inside = [], False
    for ln in rows:
        if ln.strip() == begin:
            inside = True
            continue
        if ln.strip() == end:
            inside = False
            continue
        if not inside:
            out.append(ln)
    while out and out[-1] == '':
        out.pop()
    if lines:
        out += ['', begin, '[all]'] + list(lines) + [end]
    return '\n'.join(out) + '\n'


def config_pirate(text, on):
    """config.txt with the Pirate Audio block put in (on) or taken out (off)."""
    return config_block(text, BEGIN, END, PIRATE if on else None)


# (Pi) the header's I2C (GPIO 2/3, /dev/i2c-1) and 1-Wire (w1-gpio on one GPIO): blocks of their own
I2C_BEGIN = '# --- ZIGMon Gateway: I2C (zigmon-gw-helper keeps this block) ---'
I2C_END = '# --- end of ZIGMon Gateway: I2C ---'
W1_BEGIN = '# --- ZIGMon Gateway: 1-Wire (zigmon-gw-helper keeps this block) ---'
W1_END = '# --- end of ZIGMon Gateway: 1-Wire ---'


def mark_reboot(data=None):
    """config.txt changed: written down with this boot's id, so the gateway asks for a reboot until there was one."""
    try:
        with open('/proc/sys/kernel/random/boot_id', encoding='ascii') as f:
            bid = f.read().strip()
        fd = open_helper_dir(data, create=True)
        try:
            safe_write('reboot-pending', bid + '\n', 0o644, gw_owner(), dir_fd=fd)
        finally:
            os.close(fd)
    except OSError:
        pass


def zone_ok(zone, root='/'):
    return bool(re.fullmatch(r'[A-Za-z0-9_+\-]+(/[A-Za-z0-9_+\-]+)*', zone or '')) and '..' not in zone and \
        os.path.isfile(os.path.join(root, 'usr/share/zoneinfo', zone))


def boot_dir():
    """Bookworm and Trixie keep config.txt in /boot/firmware, older images in /boot."""
    return '/boot/firmware' if os.path.isfile('/boot/firmware/config.txt') else '/boot'


def write_config(boot, change):
    """config.txt changed by change(text) when it differs: {'ok', 'reboot'}."""
    cfg = os.path.join(boot, 'config.txt')
    try:
        with open(cfg, encoding='utf-8') as f:
            old = f.read()
    except OSError:
        old = ''
    new = change(old)
    if new == old.replace('\r\n', '\n') and old.endswith('\n'):
        return {'ok': True, 'reboot': False}
    with open(cfg + '.zgw-tmp', 'w', encoding='utf-8') as f:
        f.write(new)
    os.replace(cfg + '.zgw-tmp', cfg)
    mark_reboot()
    return {'ok': True, 'reboot': True}


# ---- SSH and the Pi's own users (the System page's SSH and users card) -------------------------------------------
SSHD_DROPIN = 'etc/ssh/sshd_config.d/50-zigmon-gw.conf'
SSHD_OLD = 'etc/ssh/sshd_config.d/zigmon-gw.conf'      # (1.15.0) what the first start wrote before: read, then replaced
USER_RE = re.compile(r'[a-z_][a-z0-9_-]{0,30}')
KEY_TYPES = ('ssh-ed25519', 'ssh-rsa', 'ecdsa-sha2-nistp256', 'ecdsa-sha2-nistp384', 'ecdsa-sha2-nistp521',
             'sk-ssh-ed25519@openssh.com', 'sk-ecdsa-sha2-nistp256@openssh.com')
PROTECTED = ('root', 'zigmon-gw')


def key_parse(line):
    """(type, base64 blob, comment, fingerprint 'SHA256:...') of one OpenSSH public key line, or None."""
    parts = (line or '').strip().split(None, 2)
    if len(parts) < 2 or parts[0] not in KEY_TYPES or len(line) > 16384:
        return None
    try:
        blob = base64.b64decode(parts[1], validate=True)
    except (ValueError, binascii.Error):
        return None
    # the blob starts with the key type again, length-prefixed
    if len(blob) < 4 + len(parts[0]) or blob[4:4 + len(parts[0])] != parts[0].encode():
        return None
    fp = 'SHA256:' + base64.b64encode(hashlib.sha256(blob).digest()).decode().rstrip('=')
    comment = re.sub(r'[^\x20-\x7e]', '', parts[2] if len(parts) > 2 else '')[:80]
    return parts[0], parts[1], comment, fp


def passwd_rows(root):
    rows = []
    try:
        with open(os.path.join(root, 'etc/passwd'), encoding='utf-8') as f:
            for ln in f:
                p = ln.rstrip('\n').split(':')
                if len(p) >= 7:
                    rows.append({'name': p[0], 'uid': int(p[2]) if p[2].isdigit() else -1, 'gid': int(p[3]) if p[3].isdigit() else -1,
                                 'home': p[5], 'shell': p[6]})
    except OSError:
        pass
    return rows


def group_members(root, group):
    try:
        with open(os.path.join(root, 'etc/group'), encoding='utf-8') as f:
            for ln in f:
                p = ln.rstrip('\n').split(':')
                if len(p) >= 4 and p[0] == group:
                    return [m for m in p[3].split(',') if m]
    except OSError:
        pass
    return []


def login_users(root):
    """the people's accounts: UID 1000-59999 with a login shell, and root"""
    return [r for r in passwd_rows(root) if (1000 <= r['uid'] < 60000 and not r['shell'].endswith(('nologin', 'false')))]


KEYS_MOST = 65536


def read_keys_file(root, home):
    """(1.15.0, the third bug hunt) a user's authorized_keys, read as root: never through a link (theirs, or their
    .ssh), only a plain file (a FIFO or /dev/zero would hold the helper up or fill its memory), at most 64 KB"""
    sshdir = os.path.join(root, home.lstrip('/'), '.ssh')
    # (the fourth bug hunt) .ssh opened once, as itself (no link), and the file found inside that very folder: a .ssh
    # swapped for a link to /root/.ssh between a check and the open never reaches root's keys
    try:
        dfd = os.open(sshdir, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW | os.O_CLOEXEC)
    except OSError:
        return ''
    try:
        fd = os.open('authorized_keys', os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC, dir_fd=dfd)
    except OSError:
        return ''
    finally:
        os.close(dfd)
    try:
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            return ''
        b = os.read(fd, KEYS_MOST)
    except OSError:
        return ''
    finally:
        os.close(fd)
    return b.decode('utf-8', errors='replace')


def keys_of(root, home):
    out = []
    for ln in read_keys_file(root, home).splitlines():
        k = key_parse(ln)
        if k:
            out.append({'type': k[0], 'comment': k[2], 'fp': k[3]})
    return out


def sshd_settings(root):
    """the drop-in's PasswordAuthentication and PermitRootLogin (Raspberry Pi OS's defaults when it has none)"""
    st = {'password_auth': True, 'root_login': 'prohibit-password'}
    path = os.path.join(root, SSHD_DROPIN)
    if not os.path.exists(path) and os.path.exists(os.path.join(root, SSHD_OLD)):
        path = os.path.join(root, SSHD_OLD)       # the first start's file: its settings are the ones sshd uses
    try:
        with open(path, encoding='utf-8') as f:
            for ln in f:
                p = ln.split()
                if len(p) == 2 and p[0] == 'PasswordAuthentication':
                    st['password_auth'] = p[1] == 'yes'
                if len(p) == 2 and p[0] == 'PermitRootLogin':
                    st['root_login'] = p[1]
    except OSError:
        pass
    return st


def root_has_password(root):
    try:
        with open(os.path.join(root, 'etc/shadow'), encoding='utf-8') as f:
            for ln in f:
                p = ln.split(':')
                if p[0] == 'root':
                    return len(p) > 1 and p[1] not in ('', '*', '!', '!*') and not p[1].startswith('!')
    except OSError:
        pass
    return False


def ssh_status(root, run_out):
    sudo = set(group_members(root, 'sudo'))
    users = [{'name': u['name'], 'uid': u['uid'], 'sudo': u['name'] in sudo, 'keys': keys_of(root, u['home'])} for u in login_users(root)]
    st = sshd_settings(root)
    st.update({'enabled': run_out(['systemctl', 'is-active', 'ssh']).strip() == 'active', 'users': users,
               'root_password': root_has_password(root), 'root_keys': keys_of(root, '/root'),
               'root_keys_edit': True})   # (helper 4) root's own SSH keys: root-key-add, root-key-del
    return st


def pw_ok(pw):
    return isinstance(pw, str) and 8 <= len(pw) <= 128 and '\n' not in pw and ':' not in pw and '\x00' not in pw


def ssh_verb(verb, args, root, run, run_in):
    """one SSH or user change -> (ok, error, data). run(argv) -> rc; run_in(argv, stdin) -> rc (chpasswd)."""
    name = args.get('name')
    known = {u['name']: u for u in login_users(root)}
    if verb == 'ssh-enable':
        on = args.get('on')
        if not isinstance(on, bool):
            return False, 'on: true or false', None
        rc = run(['systemctl', 'enable' if on else 'disable', '--now', 'ssh'])
        return rc == 0, '' if rc == 0 else 'systemctl refused it', None
    if verb == 'sshd-config':
        pa, rl = args.get('password_auth'), args.get('root_login')
        if not isinstance(pa, bool) or rl not in ('no', 'prohibit-password', 'yes'):
            return False, 'password_auth: true/false, root_login: no, prohibit-password or yes', None
        path = os.path.join(root, SSHD_DROPIN)
        try:
            with open(path, encoding='utf-8') as f:
                old = f.read()
        except OSError:
            old = None
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + '.zgw-tmp', 'w', encoding='utf-8') as f:
            f.write('# ZIGMon Gateway (its System page) keeps this file\nPasswordAuthentication %s\nKbdInteractiveAuthentication %s\n'
                    'PermitRootLogin %s\n' % ('yes' if pa else 'no', 'yes' if pa else 'no', rl))
        os.chmod(path + '.zgw-tmp', 0o644)
        os.replace(path + '.zgw-tmp', path)
        old_first = None
        try:                                    # one file only: the first start's own (an older name) goes
            with open(os.path.join(root, SSHD_OLD), encoding='utf-8') as f:
                old_first = f.read()
            os.remove(os.path.join(root, SSHD_OLD))
        except OSError:
            pass
        if run(['sshd', '-t']) != 0:            # a configuration sshd refuses: the old one back
            if old_first is not None:
                with open(os.path.join(root, SSHD_OLD), 'w', encoding='utf-8') as f:
                    f.write(old_first)
            if old is None:
                os.remove(path)
            else:
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(old)
            return False, 'sshd -t refused the new settings: the old ones stay', None
        run(['systemctl', 'reload', 'ssh'])
        return True, '', None
    if verb == 'root-password':
        pw = args.get('password')
        if not pw_ok(pw):
            return False, 'password: 8-128 characters, no ":" or line break', None
        rc = run_in(['chpasswd'], 'root:%s\n' % pw)
        return rc == 0, '' if rc == 0 else 'chpasswd refused it', None
    if verb in ('root-key-add', 'root-key-del'):
        return root_key_edit(verb, args, root)       # (helper 4) root's own keys: no user name
    if not isinstance(name, str) or not USER_RE.fullmatch(name) or name in PROTECTED:
        return False, 'name: a user name (a-z, 0-9, _ and -), not root or zigmon-gw', None
    if verb == 'user-add':
        pw, sudo = args.get('password'), args.get('sudo')
        if name in known or any(r['name'] == name for r in passwd_rows(root)):
            return False, 'that user exists', None
        if not pw_ok(pw) or not isinstance(sudo, bool):
            return False, 'password: 8-128 characters, no ":" or line break; sudo: true or false', None
        if run(['useradd', '-m', '-s', '/bin/bash', '-G', 'sudo' if sudo else 'users', name]) != 0:
            return False, 'useradd refused it', None
        if run_in(['chpasswd'], '%s:%s\n' % (name, pw)) != 0:
            run(['userdel', '-r', name])
            return False, 'chpasswd refused the password', None
        return True, '', None
    if name not in known:
        return False, 'no such user', None
    if verb == 'user-del':
        sudoers = [u for u in group_members(root, 'sudo') if u in known and u != name]
        if name in group_members(root, 'sudo') and not sudoers:
            return False, 'the last user with sudo stays (else nobody can administer the Pi over SSH)', None
        rc = run(['userdel', '-r', name])
        return rc == 0, '' if rc == 0 else 'userdel refused it', None
    if verb == 'user-sudo':
        on = args.get('on')
        if not isinstance(on, bool):
            return False, 'on: true or false', None
        if not on and not [u for u in group_members(root, 'sudo') if u in known and u != name]:
            return False, 'the last user with sudo keeps it', None
        rc = run(['usermod', '-aG', 'sudo', name] if on else ['gpasswd', '-d', name, 'sudo'])
        return rc == 0, '' if rc == 0 else 'usermod refused it', None
    if verb == 'user-password':
        pw = args.get('password')
        if not pw_ok(pw):
            return False, 'password: 8-128 characters, no ":" or line break', None
        rc = run_in(['chpasswd'], '%s:%s\n' % (name, pw))
        return rc == 0, '' if rc == 0 else 'chpasswd refused it', None
    if verb in ('key-add', 'key-del'):
        home = os.path.join(root, known[name]['home'].lstrip('/'))
        uid, gid = known[name]['uid'], known[name]['gid']
        if uid < 1000 or gid < 0:
            return False, 'no such user', None
        key, fp = args.get('key'), args.get('fp')
        if verb == 'key-add' and not key_parse(key):
            return False, 'key: one OpenSSH public key line (ssh-ed25519 AAAA... comment)', None

        def edit():
            # (1.15.0) read and written as the user: ~/.ssh and authorized_keys are theirs, a link in there leads only
            # where they could write themselves (as root it would let them overwrite /etc/shadow)
            d = os.path.join(home, '.ssh')
            ak = os.path.join(d, 'authorized_keys')
            try:
                with open(ak, encoding='utf-8') as f:
                    lines = f.read().splitlines()
            except OSError:
                lines = []
            if verb == 'key-add':
                k = key_parse(key)
                if any((key_parse(ln) or (0, 0, 0, None))[3] == k[3] for ln in lines):
                    return [False, 'that key is there already', None]
                lines.append('%s %s %s' % (k[0], k[1], k[2]) if k[2] else '%s %s' % (k[0], k[1]))
            else:
                keep = [ln for ln in lines if (key_parse(ln) or (0, 0, 0, None))[3] != fp]
                if len(keep) == len(lines):
                    return [False, 'no key with that fingerprint', None]
                lines = keep
            os.makedirs(d, mode=0o700, exist_ok=True)
            tmp = ak + '.zgw-tmp'
            try:
                os.unlink(tmp)
            except FileNotFoundError:
                pass
            fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, 'O_NOFOLLOW', 0), 0o600)
            with os.fdopen(fd, 'w', encoding='utf-8') as f:
                f.write('\n'.join(lines) + ('\n' if lines else ''))
            os.replace(tmp, ak)
            return [True, '', None]
        res = as_user(uid, gid, edit, real=os.path.realpath(root) == '/')
        return res[0], res[1], res[2]
    return False, 'not something the helper does', None


def root_key_edit(verb, args, root):
    """(helper 4) root's own SSH keys, for "Root login: with an SSH key only": one OpenSSH public key line added, or one
    removed by its fingerprint, in /root/.ssh/authorized_keys. Written as root, so nothing in the way may be a link:
    /root/.ssh must be a directory of root's (made 0700 when missing), the file is never followed through a link and is
    replaced whole (a new file, then renamed over it). Other lines (options, comments) stay as they are."""
    key, fp = args.get('key'), args.get('fp')
    if verb == 'root-key-add' and not key_parse(key):
        return False, 'key: one OpenSSH public key line (ssh-ed25519 AAAA... comment)', None
    if verb == 'root-key-del' and not (isinstance(fp, str) and 0 < len(fp) <= 80):
        return False, 'fp: the key\'s fingerprint', None
    home = os.path.join(root, 'root')
    d = os.path.join(home, '.ssh')
    try:
        st = os.lstat(d)
        if stat.S_ISLNK(st.st_mode) or not stat.S_ISDIR(st.st_mode):
            return False, '/root/.ssh is not a plain directory - not touched', None
        if os.path.realpath(root) == '/' and st.st_uid != 0:
            return False, '/root/.ssh is not root\'s - not touched', None
    except FileNotFoundError:
        try:
            os.mkdir(d, 0o700)
        except OSError as e:
            return False, '/root/.ssh could not be made: %s' % (e.strerror or e), None
    ak = os.path.join(d, 'authorized_keys')
    lines = []
    try:
        fd = os.open(ak, os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_CLOEXEC', 0))
        with os.fdopen(fd, encoding='utf-8', errors='replace') as f:
            lines = f.read(256 * 1024).splitlines()
    except FileNotFoundError:
        pass
    except OSError:
        return False, '/root/.ssh/authorized_keys could not be read (a link?) - not touched', None
    if verb == 'root-key-add':
        k = key_parse(key)
        if any((key_parse(ln) or (0, 0, 0, None))[3] == k[3] for ln in lines):
            return False, 'that key is there already', None
        lines.append('%s %s %s' % (k[0], k[1], k[2]) if k[2] else '%s %s' % (k[0], k[1]))
    else:
        keep = [ln for ln in lines if (key_parse(ln) or (0, 0, 0, None))[3] != fp]
        if len(keep) == len(lines):
            return False, 'no key with that fingerprint', None
        lines = keep
    tmp = ak + '.zgw-tmp'
    try:
        os.unlink(tmp)
    except FileNotFoundError:
        pass
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, 'O_NOFOLLOW', 0), 0o600)
    with os.fdopen(fd, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + ('\n' if lines else ''))
    os.replace(tmp, ak)
    return True, '', None


SSH_VERBS = ('ssh-status', 'ssh-enable', 'sshd-config', 'root-password', 'user-add', 'user-del', 'user-sudo', 'user-password',
             'key-add', 'key-del', 'root-key-add', 'root-key-del')


def handle(req, root='/', boot=None, run=None, run_in=None, run_out=None):
    """One request -> the answer. run(argv) runs a command (the tests record it)."""
    run = run or (lambda argv: subprocess.run(argv, capture_output=True, timeout=30).returncode)
    run_in = run_in or (lambda argv, text: subprocess.run(argv, input=text, capture_output=True, text=True, timeout=30).returncode)
    run_out = run_out or (lambda argv: subprocess.run(argv, capture_output=True, text=True, timeout=30).stdout)
    boot = boot or boot_dir()
    verb = req.get('verb')
    args = req.get('args') if isinstance(req.get('args'), dict) else {}
    ans = {'id': str(req.get('id') or '')[:40], 'ok': False, 'error': '', 'reboot': False}
    if verb == 'version':
        st = system_state(root)
        ans.update(ok=True, data={'version': HELPER_VERSION, 'bundle': st.get('bundle', ''), 'system': st})
        return ans
    if verb == 'system-update':
        ok, err, data = system_update(args, root, run=run)
        ans.update(ok=ok, error=err)
        if data is not None:
            ans['data'] = data
        return ans
    if verb == 'pirate-audio':
        on = args.get('on')
        if not isinstance(on, bool):
            ans['error'] = 'on: true or false'
            return ans
        ans.update(write_config(boot, lambda t: config_pirate(t, on)))
        return ans
    if verb in ('i2c', 'onewire'):
        on = args.get('on')
        pin = args.get('pin', 4)
        if not isinstance(on, bool):
            ans['error'] = 'on: true or false'
            return ans
        if verb == 'onewire' and (not isinstance(pin, int) or isinstance(pin, bool) or not 2 <= pin <= 27):
            ans['error'] = 'pin: a GPIO 2 to 27'
            return ans
        begin, end = (I2C_BEGIN, I2C_END) if verb == 'i2c' else (W1_BEGIN, W1_END)
        lines = (['dtoverlay=i2c1'] if verb == 'i2c' else ['dtoverlay=w1-gpio,gpiopin=%d' % pin]) if on else None
        ans.update(write_config(boot, lambda t: config_block(t, begin, end, lines)))
        return ans
    if verb == 'wifi-kick':   # the Wi-Fi watchdog's last step: the interface down and up
        iface = args.get('iface', 'wlan0')
        if not isinstance(iface, str) or not re.fullmatch(r'wlan[0-9]', iface):
            ans['error'] = 'iface: wlan0'
            return ans
        rc = run(['ip', 'link', 'set', iface, 'down'])
        rc = run(['ip', 'link', 'set', iface, 'up']) or rc
        ans['ok'] = rc == 0
        ans['error'] = '' if rc == 0 else 'ip refused it'
        return ans
    if verb == 'bt-unblock':
        if run(['rfkill', 'unblock', 'bluetooth']) != 0:
            ans['error'] = 'rfkill refused it'
            return ans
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
    if verb in SSH_VERBS:
        if verb == 'ssh-status':
            ans.update(ok=True, data=ssh_status(root, run_out))
            return ans
        ok, err, data = ssh_verb(verb, args, root, run, run_in)
        ans.update(ok=ok, error=err)
        if ok:
            ans['data'] = ssh_status(root, run_out)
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


# ---- (helper 3) the system bundle -------------------------------------------------------------------------------------
def bundle_make(files, helper_version):
    """The bundle (BUNDLE_MAGIC...) of {name: bytes} - every name one of SYSTEM_FILES. esp32/linux/pi/sysbundle.py
    puts it into the program at build time."""
    names = sorted(files)
    for n in names:
        if n not in SYSTEM_FILES:
            raise ValueError('%s is not a system file' % n)
    index = json.dumps({'format': 1, 'helper_version': int(helper_version),
                        'files': [{'name': n, 'size': len(files[n]), 'sha256': hashlib.sha256(files[n]).hexdigest()}
                                  for n in names]}, sort_keys=True).encode('utf-8')
    payload = len(index).to_bytes(4, 'big') + index + b''.join(files[n] for n in names)
    return BUNDLE_MAGIC + len(payload).to_bytes(4, 'big') + hashlib.sha256(payload).digest() + payload


def bundle_find(blob):
    """(index, {name: bytes}) of the bundle in a program's bytes, or ValueError. Every place MAGIC appears is tried:
    the one whose length and SHA-256 hold is it."""
    at = 0
    while True:
        at = blob.find(BUNDLE_MAGIC, at)
        if at < 0:
            raise ValueError('the program carries no system bundle')
        p = at + len(BUNDLE_MAGIC)
        n = int.from_bytes(blob[p:p + 4], 'big')
        digest = blob[p + 4:p + 36]
        payload = blob[p + 36:p + 36 + n]
        if 4 < n <= BUNDLE_MOST and len(payload) == n and hashlib.sha256(payload).digest() == digest:
            break
        at += 1
    k = int.from_bytes(payload[:4], 'big')
    try:
        index = json.loads(payload[4:4 + k].decode('utf-8'))
    except (ValueError, UnicodeDecodeError):
        raise ValueError('the system bundle\'s index is not JSON')
    if not isinstance(index, dict) or index.get('format') != 1 or not isinstance(index.get('files'), list) \
            or not isinstance(index.get('helper_version'), int) or isinstance(index.get('helper_version'), bool):
        raise ValueError('the system bundle\'s index is not one this helper reads')
    out, off = {}, 4 + k
    for f in index['files']:
        name, size, sha = (f.get('name'), f.get('size'), f.get('sha256')) if isinstance(f, dict) else (None, None, None)
        if name not in SYSTEM_FILES or name in out or not isinstance(size, int) or isinstance(size, bool) \
                or not 0 <= size <= BUNDLE_MOST or not isinstance(sha, str):
            raise ValueError('the system bundle names a file this helper does not put anywhere: %r' % (name,))
        data = payload[off:off + size]
        if len(data) != size or hashlib.sha256(data).hexdigest() != sha:
            raise ValueError('%s in the system bundle is not the file its index describes' % name)
        out[name] = data
        off += size
    if off != len(payload):
        raise ValueError('the system bundle has bytes its index does not describe')
    return index, out


def signature_ok(message, sig, keys=None, run_v=None):
    """The name of the release key whose Ed25519 signature sig is on message, else None (openssl pkeyutl -rawin, which
    Raspberry Pi OS has; Python's standard library has no Ed25519)."""
    import tempfile
    keys = keys if keys is not None else RELEASE_KEYS
    if not isinstance(sig, (bytes, bytearray)) or len(sig) != 64:
        return None
    run_v = run_v or (lambda argv: subprocess.run(argv, capture_output=True, timeout=30).returncode)
    work = tempfile.mkdtemp(prefix='zgw-sig-')
    try:
        m, s = os.path.join(work, 'm'), os.path.join(work, 's')
        with open(m, 'wb') as f:
            f.write(message)
        with open(s, 'wb') as f:
            f.write(sig)
        for name, pem in sorted(keys.items()):
            k = os.path.join(work, 'k')
            with open(k, 'w', encoding='ascii') as f:
                f.write(pem)
            try:
                if run_v(['openssl', 'pkeyutl', '-verify', '-pubin', '-inkey', k, '-rawin', '-in', m, '-sigfile', s]) == 0:
                    return name
            except (OSError, subprocess.SubprocessError):
                return None
        return None
    finally:
        for fn in os.listdir(work):
            os.unlink(os.path.join(work, fn))
        os.rmdir(work)


def manifest_names(man_bytes, sha, size):
    """(version) of the Raspberry Pi build in firmware.json whose SHA-256 and size are the program's, else ValueError."""
    try:
        man = json.loads(man_bytes.decode('utf-8'))
    except (ValueError, UnicodeDecodeError):
        raise ValueError('firmware.json is not JSON')
    if not isinstance(man, dict):
        raise ValueError('firmware.json is not an object')
    for key in ('builds', 'board_builds', 'large_builds'):
        for b in man.get(key) or []:
            if isinstance(b, dict) and b.get('chip') == 'linux' and b.get('board') == 'rpi-zero2w' \
                    and b.get('sha256') == sha and b.get('size') == size:
                return str(man.get('version') or '')[:20]
    raise ValueError('the signed firmware.json does not name this program (its SHA-256 differs)')


def read_capped(path, most, dir_fd=None, root_only=False):
    """The bytes of a regular file opened without following a link, at most `most`; root_only: owned by root and not
    writable by anyone else (the base program)."""
    fd = os.open(path, os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_CLOEXEC', 0) | getattr(os, 'O_NONBLOCK', 0),
                 dir_fd=dir_fd)
    try:
        st = os.fstat(fd)
        if not stat.S_ISREG(st.st_mode) or st.st_size > most:
            raise ValueError('%s is not a file this helper reads' % path)
        if root_only and (st.st_uid != 0 or st.st_mode & 0o022):
            raise ValueError('%s is not root\'s own' % path)
        chunks, got = [], 0
        while got <= most:
            b = os.read(fd, 1 << 20)
            if not b:
                break
            chunks.append(b)
            got += len(b)
        if got > most:
            raise ValueError('%s is too big' % path)
        return b''.join(chunks)
    finally:
        os.close(fd)


def put_root_file(root, rel, data, mode):
    """rel (one of SYSTEM_FILES' places) written as root: a new file beside it (O_EXCL|O_NOFOLLOW), synced, renamed over
    it - the old one stays whole until the new one is complete. True when it changed."""
    path = os.path.join(root, rel)
    try:
        with open(path, 'rb') as f:
            if f.read(BUNDLE_MOST + 1) == data:
                return False
    except OSError:
        pass
    d = os.path.dirname(path)
    os.makedirs(d, 0o755, exist_ok=True)
    tmp = os.path.join(d, '.%s.zgw-new' % os.path.basename(path))
    try:
        os.unlink(tmp)
    except FileNotFoundError:
        pass
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, 'O_NOFOLLOW', 0), mode)
    try:
        os.fchmod(fd, mode)
        if os.geteuid() == 0:
            os.fchown(fd, 0, 0)
        view = memoryview(data)
        while view:
            view = view[os.write(fd, view):]
        os.fsync(fd)
    finally:
        os.close(fd)
    os.replace(tmp, path)
    return True


def system_update(args, root='/', data_dir=None, run=None, keys=None, run_v=None):
    """(ok, error, data): the system bundle of the program in args['slot'] put in place (see the verb's description)."""
    slot = args.get('slot')
    if slot not in ('app0', 'app1', 'base'):
        return False, 'slot: app0, app1 or base', None
    data_dir = data_dir or os.path.join(root, DATA.lstrip('/'))
    try:
        if slot == 'base':
            blob = read_capped(os.path.join(root, 'opt/zigmon-gw/zigmon-gw'), PROGRAM_MOST, root_only=True)
            signed = 'installed by root'
        else:
            flags = os.O_RDONLY | os.O_DIRECTORY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_CLOEXEC', 0)
            top = os.open(data_dir, flags)
            try:
                fw = os.open('fw', flags, dir_fd=top)
            finally:
                os.close(top)
            try:
                blob = read_capped(slot, PROGRAM_MOST, dir_fd=fw)
                sha = hashlib.sha256(blob).hexdigest()
                try:
                    man = read_capped('signed-%s.json' % sha, 262144, dir_fd=fw)
                    sig = read_capped('signed-%s.json.sig' % sha, 256, dir_fd=fw)
                except OSError:
                    return False, ('no signed firmware.json for this program (an update from a file, or from a ZIGMon '
                                   'older than 5.93.2): the system files stay as they are'), None
            finally:
                os.close(fw)
            key = signature_ok(man, sig, keys, run_v)
            if not key:
                return False, 'firmware.json is not signed by a ZIGMon release key: refused', None
            version = manifest_names(man, sha, len(blob))
            signed = 'firmware %s, signed by %s' % (version, key)
        index, files = bundle_find(blob)
    except (OSError, ValueError) as e:
        return False, str(e)[:300], None
    if index['helper_version'] < HELPER_VERSION:
        return False, 'the program carries helper %d, this one is %d: no downgrade' % (index['helper_version'], HELPER_VERSION), None
    if 'zigmon-gw-helper.py' not in files:
        return False, 'the system bundle has no helper', None
    changed = []
    try:
        # the helper itself last: a failure before it leaves this one in place
        for name in sorted(files, key=lambda n: (n == 'zigmon-gw-helper.py', n)):
            rel, mode = SYSTEM_FILES[name]
            if put_root_file(root, rel, files[name], mode):
                changed.append(name)
    except OSError as e:
        return False, 'could not write %s: %s' % (name, e.strerror or e), {'changed': changed}
    run = run or (lambda argv: subprocess.run(argv, capture_output=True, timeout=60).returncode)
    if any(n.endswith(('.service', '.path')) for n in changed):
        run(['systemctl', 'daemon-reload'])
    if 'zigmon-gw-bluez.conf' in changed:
        run(['systemctl', 'reload', 'dbus'])
    state = {'bundle': hashlib.sha256(json.dumps(index, sort_keys=True).encode('utf-8')).hexdigest(),
             'helper_version': index['helper_version'], 'from': signed, 'changed': changed}
    try:
        sd = os.path.join(root, 'var/lib/zigmon-gw-helper')
        os.makedirs(sd, 0o755, exist_ok=True)
        put_root_file(root, 'var/lib/zigmon-gw-helper/system.json', json.dumps(state).encode('utf-8'), 0o644)
    except OSError:
        pass
    if 'zigmon-gw-helper.path' in changed:
        run(['systemctl', 'restart', 'zigmon-gw-helper.path'])    # its own start comes from it: the last thing
    return True, '', state


def system_state(root='/'):
    try:
        with open(os.path.join(root, 'var/lib/zigmon-gw-helper/system.json'), encoding='utf-8') as f:
            st = json.loads(f.read(65536))
        return st if isinstance(st, dict) else {}
    except (OSError, ValueError):
        return {}


def main():
    try:
        dfd = open_helper_dir()
    except OSError:
        return 0
    try:
        try:
            st = os.lstat('request.json', dir_fd=dfd)
            if not stat.S_ISREG(st.st_mode) or st.st_size > 32768:
                return 0
            # (bug hunt) O_NONBLOCK and the file checked again on the descriptor: the gateway owns the folder and could
            # put a FIFO where the file was between the lstat and the open - root then waited on it for good
            fd = os.open('request.json', os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_NONBLOCK', 0)
                         | getattr(os, 'O_CLOEXEC', 0), dir_fd=dfd)
            with os.fdopen(fd, encoding='utf-8') as f:
                st = os.fstat(f.fileno())
                if not stat.S_ISREG(st.st_mode) or st.st_size > 32768:
                    return 0
                req = json.loads(f.read(32769))
        except (OSError, ValueError):
            return 0
        finally:
            try:
                os.unlink('request.json', dir_fd=dfd)
            except OSError:
                pass
        ans = handle(req if isinstance(req, dict) else {})
        safe_write('result.json.tmp', json.dumps(ans), 0o600, gw_owner(), dir_fd=dfd)   # never through a planted link
        os.replace('result.json.tmp', 'result.json', src_dir_fd=dfd, dst_dir_fd=dfd)
        # never the arguments: a password or a key may be in them
        print('zigmon-gw-helper: %s: %s' % (req.get('verb') if isinstance(req, dict) else '?', 'done' if ans['ok'] else ans['error']))
        return 0
    finally:
        os.close(dfd)


if __name__ == '__main__':
    sys.exit(main())
