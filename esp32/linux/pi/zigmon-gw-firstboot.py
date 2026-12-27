#!/usr/bin/python3
"""ZIGMon Gateway for Raspberry Pi: the first start settings from the SD card's boot partition (zigmon-gw.txt).

Run as root by zigmon-gw-firstboot.service before the gateway starts, whenever /boot/firmware/zigmon-gw.txt exists.
It reads the file (Windows line ends, a UTF-8 BOM and Notepad's ANSI are all fine), checks every value, applies the
good ones and reports the bad ones (journal, and the gateway's log via firstboot.json), then rewrites the file as
zigmon-gw.applied.txt with every password blanked and deletes zigmon-gw.txt: no password stays readable on the card.

What it applies (only Wi-Fi is required):
  * Wi-Fi: the country (rfkill unblocked), a NetworkManager keyfile (root-only, never a password on a command line),
    hidden networks, a fixed address;
  * the host name (avahi announces <hostname>.local), the time zone;
  * SSH: off by default; a user (with sudo only if asked), its key and password (chpasswd on stdin), the drop-in
    /etc/ssh/sshd_config.d/50-zigmon-gw.conf (password login, root login), checked by `sshd -t` and removed if refused;
  * for the gateway itself: its name, host name, admin password, ZIGMon's address and the time zone, in
    /var/lib/zigmon-gw/firstboot.json (0600, the gateway's own user), which the gateway reads once and deletes.

Nothing secret is printed or logged. Tested by test/review593_pizero_firstboot.py (parse, check, apply into a fake
root, blanking).
"""
import base64
import ipaddress
import json
import os
import re
import struct
import subprocess
import sys
import time

KEYS = {
    'wifi_ssid', 'wifi_password', 'wifi_country', 'wifi_hidden', 'static_ip', 'static_gateway', 'static_dns',
    'name', 'hostname', 'timezone', 'admin_password', 'zigmon_address',
    'ssh', 'ssh_user', 'ssh_public_key', 'ssh_password', 'ssh_sudo', 'ssh_password_login', 'ssh_root_login',
    'root_password',
}
SSHD_DROPIN = 'etc/ssh/sshd_config.d/50-zigmon-gw.conf'   # the same file as zigmon-gw-helper.py's
SECRETS = {'wifi_password', 'admin_password', 'ssh_password', 'root_password'}
REQUIRED = ('wifi_ssid',)          # (1.15.0) an empty wifi_password: an open network
RESERVED_USERS = {'root', 'zigmon-gw', 'daemon', 'bin', 'sys', 'sync', 'games', 'man', 'lp', 'mail', 'news', 'uucp',
                  'proxy', 'www-data', 'backup', 'list', 'irc', 'nobody', 'systemd-network', 'systemd-timesync',
                  'messagebus', 'avahi', 'sshd', 'polkitd', 'pi'}
YES = {'yes', 'y', 'on', 'true', '1'}
NO = {'no', 'n', 'off', 'false', '0'}


# ---- reading -------------------------------------------------------------------------------------------------------
def decode(raw):
    """The file's bytes as text: UTF-8 (a BOM dropped), else Windows-1250/1252 as Notepad may save it."""
    if raw.startswith(b'\xef\xbb\xbf'):
        raw = raw[3:]
    try:
        return raw.decode('utf-8')
    except UnicodeDecodeError:
        return raw.decode('cp1252', errors='replace')


def parse(text):
    """key = value lines -> ({key: value}, [problems]). Comment lines (#...) are never values: the examples are safe.
    A value keeps any # inside it (a password may have one); "quotes" around it are taken off."""
    values, problems = {}, []
    for n, line in enumerate(text.replace('\r\n', '\n').replace('\r', '\n').split('\n'), 1):
        s = line.strip()
        if not s or s.startswith('#'):
            continue
        if '=' not in s:
            problems.append('line %d: no "=" in it' % n)
            continue
        k, v = s.split('=', 1)
        k = k.strip().lower()
        v = v.strip()
        if len(v) >= 2 and v[0] == v[-1] and v[0] in '"\'':
            v = v[1:-1]
        if k not in KEYS:
            problems.append('line %d: unknown setting %r' % (n, k[:40]))
            continue
        if k in values:
            problems.append('line %d: %s given again (the last one is used)' % (n, k))
        values[k] = v
    return values, problems


# ---- checking ------------------------------------------------------------------------------------------------------
def yesno(v):
    v = (v or '').strip().lower()
    if v in YES:
        return True
    if v in NO:
        return False
    return None


def check_ssh_key(key):
    """'' when the line is an acceptable public key, else why not: ed25519, ECDSA, or RSA of 3072 bits or more."""
    parts = key.split()
    if len(parts) < 2:
        return 'not a public key line (type, key, comment)'
    typ, b64 = parts[0], parts[1]
    if typ not in ('ssh-ed25519', 'ecdsa-sha2-nistp256', 'ecdsa-sha2-nistp384', 'ecdsa-sha2-nistp521', 'ssh-rsa',
                   'sk-ssh-ed25519@openssh.com', 'sk-ecdsa-sha2-nistp256@openssh.com'):
        return 'the key type %r is not taken (ed25519, ECDSA or RSA)' % typ[:30]
    if 'PRIVATE KEY' in key:
        return 'that is a private key: never put it anywhere, use the .pub file'
    try:
        blob = base64.b64decode(b64, validate=True)
    except Exception:                                       # noqa: BLE001
        return 'the key is not base64'
    fields, p = [], 0
    try:
        while p < len(blob):
            (ln,) = struct.unpack('>I', blob[p:p + 4])
            fields.append(blob[p + 4:p + 4 + ln])
            p += 4 + ln
    except struct.error:
        return 'the key is damaged'
    if not fields or fields[0].decode(errors='replace') != typ:
        return 'the key does not match its type'
    if typ == 'ssh-rsa':
        if len(fields) < 3:
            return 'the RSA key is damaged'
        bits = len(fields[2].lstrip(b'\x00')) * 8
        if bits < 3072:
            return 'the RSA key has %d bits: 3072 at least (or use ed25519)' % bits
    if typ == 'ssh-ed25519' and (len(fields) < 2 or len(fields[1]) != 32):
        return 'the ed25519 key is damaged'
    return ''


def ssh_fingerprint(key):
    import hashlib
    blob = base64.b64decode(key.split()[1])
    return 'SHA256:' + base64.b64encode(hashlib.sha256(blob).digest()).decode().rstrip('=')


def check(values, zone_exists=None):
    """The values that may be applied, the problems with the others."""
    ok, problems = {}, []

    def bad(k, why):
        problems.append('%s: %s' % (k, why))

    for k in REQUIRED:
        if not values.get(k):
            bad(k, 'missing (it is required)')
    ssid = values.get('wifi_ssid', '')
    if ssid:
        if len(ssid.encode()) > 32:
            bad('wifi_ssid', 'longer than 32 bytes')
        else:
            ok['wifi_ssid'] = ssid
    pw = values.get('wifi_password', '')
    if not pw:
        ok['wifi_open'] = True          # (1.15.0) no password: an open network (a wrong one is NOT taken as open)
    if pw:
        if re.fullmatch(r'[0-9a-fA-F]{64}', pw) or 8 <= len(pw) <= 63:
            ok['wifi_password'] = pw
        else:
            bad('wifi_password', '8-63 characters (empty for an open network)')
    if values.get('wifi_country'):
        c = values['wifi_country'].strip().upper()
        if re.fullmatch(r'[A-Z]{2}', c):
            ok['wifi_country'] = c
        else:
            bad('wifi_country', 'two letters, like CZ')
    for k in ('wifi_hidden', 'ssh_sudo', 'ssh_password_login', 'ssh_root_login'):
        if values.get(k):
            b = yesno(values[k])
            if b is None:
                bad(k, 'yes or no')
            else:
                ok[k] = b
    if values.get('ssh'):
        b = yesno(values['ssh'])
        if b is None:
            bad('ssh', 'on or off')
        else:
            ok['ssh'] = b
    if values.get('static_ip'):
        try:
            iface = ipaddress.IPv4Interface(values['static_ip'])
            if '/' not in values['static_ip']:
                raise ValueError
            ok['static_ip'] = str(iface)
        except ValueError:
            bad('static_ip', 'an address with its prefix, like 192.168.1.50/24')
    if values.get('static_gateway'):
        try:
            ok['static_gateway'] = str(ipaddress.IPv4Address(values['static_gateway']))
        except ValueError:
            bad('static_gateway', 'an address, like 192.168.1.1')
    if values.get('static_dns'):
        try:
            ok['static_dns'] = [str(ipaddress.IPv4Address(x.strip())) for x in values['static_dns'].split(',') if x.strip()]
        except ValueError:
            bad('static_dns', 'addresses separated by commas')
    if ('static_ip' in ok) != ('static_gateway' in ok) and 'static_ip' in ok:
        bad('static_gateway', 'needed with static_ip')
        ok.pop('static_ip', None)
    if values.get('name'):
        nm = values['name']
        if len(nm) > 40 or any(ord(ch) < 32 for ch in nm):
            bad('name', 'up to 40 characters')
        else:
            ok['name'] = nm
    if values.get('hostname'):
        h = values['hostname'].strip().lower()
        if re.fullmatch(r'[a-z0-9]([a-z0-9-]{0,30}[a-z0-9])?', h):
            ok['hostname'] = h
        else:
            bad('hostname', 'letters, digits and -, 1-32, not starting or ending with -')
    if values.get('timezone'):
        tz = values['timezone'].strip()
        if re.fullmatch(r'[A-Za-z0-9_+\-]+(/[A-Za-z0-9_+\-]+)*', tz) and '..' not in tz and \
                (zone_exists is None or zone_exists(tz)):
            ok['timezone'] = tz
        else:
            bad('timezone', 'a tz database name, like Europe/Prague')
    if values.get('admin_password'):
        if 8 <= len(values['admin_password']) <= 64:
            ok['admin_password'] = values['admin_password']
        else:
            bad('admin_password', '8-64 characters')
    if values.get('zigmon_address'):
        u = values['zigmon_address'].strip()
        if re.fullmatch(r'https://[A-Za-z0-9.\-\[\]:]+(:\d{1,5})?/?', u):
            ok['zigmon_address'] = u.rstrip('/')
        else:
            bad('zigmon_address', 'https:// and ZIGMon\'s address, like https://192.168.1.10')
    if values.get('ssh_user'):
        u = values['ssh_user'].strip()
        if not re.fullmatch(r'[a-z_][a-z0-9_-]{0,31}', u):
            bad('ssh_user', 'lower case letters, digits, - and _, up to 32')
        elif u in RESERVED_USERS:
            bad('ssh_user', '%r is a system user: choose another' % u)
        else:
            ok['ssh_user'] = u
    if values.get('ssh_public_key'):
        why = check_ssh_key(values['ssh_public_key'].strip())
        if why:
            bad('ssh_public_key', why)
        else:
            ok['ssh_public_key'] = ' '.join(values['ssh_public_key'].split())
    for k in ('ssh_password', 'root_password'):
        if values.get(k):
            if 8 <= len(values[k]) <= 128 and '\n' not in values[k] and ':' not in values[k]:
                ok[k] = values[k]
            else:
                bad(k, '8-128 characters, no ":"')
    if ok.get('ssh') and not ok.get('ssh_user') and not ok.get('ssh_root_login'):
        bad('ssh', 'on needs ssh_user (or ssh_root_login = yes)')
        ok.pop('ssh')
    if ok.get('ssh') and ok.get('ssh_user') and not ok.get('ssh_public_key') and not \
            (ok.get('ssh_password') and ok.get('ssh_password_login')):
        bad('ssh', 'the user could not log in: give ssh_public_key, or ssh_password with ssh_password_login = yes')
        ok.pop('ssh')
    return ok, problems


# ---- applying ------------------------------------------------------------------------------------------------------
class System:
    """What applying does to the machine; the tests use one with a fake root and a recorded run()."""

    def __init__(self, root='/', record=None):
        self.root = root
        self.record = record

    def path(self, p):
        return os.path.join(self.root, p.lstrip('/'))

    def write(self, p, data, mode=0o644, owner=None):
        full = self.path(p)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        tmp = full + '.tmp'
        fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, mode)
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            f.write(data)
        os.chmod(tmp, mode)
        if owner:
            self.chown(tmp, owner)
        os.replace(tmp, full)

    def chown(self, full, owner):
        import pwd
        try:
            pw = pwd.getpwnam(owner)
            os.chown(full, pw.pw_uid, pw.pw_gid)
        except KeyError:
            pass

    def remove(self, p):
        try:
            os.remove(self.path(p))
        except FileNotFoundError:
            pass

    def exists(self, p):
        return os.path.exists(self.path(p))

    def run(self, argv, stdin=None):
        """(returncode, output). argv only, never a shell; secrets only ever on stdin."""
        if self.record is not None:   # the tests: what would run, never run (stdin's length only, not its text)
            self.record.append({'argv': list(argv), 'stdin_len': len(stdin or '')})
            return 0, ''
        try:
            r = subprocess.run(argv, input=stdin, capture_output=True, text=True, timeout=60)
            return r.returncode, (r.stdout + r.stderr)[-400:]
        except (OSError, subprocess.TimeoutExpired) as e:
            return 127, str(e)

    def user_exists(self, u):
        import pwd
        try:
            pwd.getpwnam(u)
            return True
        except KeyError:
            return False


def kf_escape(v):
    """(1.15.0) a value as GKeyFile (NetworkManager's keyfile) reads it back: \\ \\s \\n \\t \\r escaped, a leading
    space kept as \\s - else a password with a backslash or a leading space joins with the wrong key, or not at all"""
    out = v.replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t').replace('\r', '\\r')
    if out.startswith(' '):
        out = '\\s' + out[1:]
    return out


def nm_keyfile(ok):
    lines = ['[connection]', 'id=zigmon-wifi', 'type=wifi', 'interface-name=wlan0', 'autoconnect=true',
             'autoconnect-priority=10', '', '[wifi]', 'mode=infrastructure', 'ssid=%s' % kf_escape(ok['wifi_ssid'])]
    if ok.get('wifi_hidden'):
        lines.append('hidden=true')
    if ok.get('wifi_password'):
        lines += ['', '[wifi-security]', 'key-mgmt=wpa-psk', 'psk=%s' % kf_escape(ok['wifi_password'])]
    lines += ['', '[ipv4]']
    if ok.get('static_ip'):
        lines += ['method=manual', 'address1=%s,%s' % (ok['static_ip'], ok['static_gateway'])]
        if ok.get('static_dns'):
            lines.append('dns=%s;' % ';'.join(ok['static_dns']))
    else:
        lines.append('method=auto')
    lines += ['', '[ipv6]', 'method=auto', '']
    return '\n'.join(lines)


def posix_tz(sysm, zone):
    """The POSIX TZ rule the gateway's own clock uses, from the zone file's footer (TZif 2+)."""
    try:
        with open(sysm.path('/usr/share/zoneinfo/' + zone), 'rb') as f:
            data = f.read()
        foot = data.rstrip(b'\n').rsplit(b'\n', 1)[-1].decode('ascii')
        return foot if foot and len(foot) < 64 and '\x00' not in foot else ''
    except OSError:
        return ''


def apply(ok, sysm, say):
    """Apply what checked out; returns [problems] met while applying."""
    problems = []
    if 'wifi_ssid' in ok and ('wifi_password' in ok or ok.get('wifi_open')):
        if ok.get('wifi_country'):
            rc, _ = sysm.run(['raspi-config', 'nonint', 'do_wifi_country', ok['wifi_country']])
            if rc:
                sysm.run(['iw', 'reg', 'set', ok['wifi_country']])
        sysm.run(['rfkill', 'unblock', 'wifi'])
        sysm.write('/etc/NetworkManager/system-connections/zigmon-wifi.nmconnection', nm_keyfile(ok), 0o600)
        sysm.run(['nmcli', 'connection', 'reload'])
        sysm.run(['nmcli', 'connection', 'up', 'zigmon-wifi'])
        say('Wi-Fi: %s%s%s' % (ok['wifi_ssid'], ' (hidden)' if ok.get('wifi_hidden') else '',
                               ', fixed address %s' % ok['static_ip'] if ok.get('static_ip') else ''))
    if ok.get('hostname'):
        rc, _ = sysm.run(['hostnamectl', 'set-hostname', ok['hostname']])
        if rc:
            sysm.write('/etc/hostname', ok['hostname'] + '\n')
        hosts = ''
        try:
            with open(sysm.path('/etc/hosts'), encoding='utf-8') as f:
                hosts = f.read()
        except OSError:
            pass
        if re.search(r'^127\.0\.1\.1\s.*$', hosts, re.M):
            hosts = re.sub(r'^127\.0\.1\.1\s.*$', '127.0.1.1\t%s' % ok['hostname'], hosts, flags=re.M)
        else:
            hosts += ('' if hosts.endswith('\n') or not hosts else '\n') + '127.0.1.1\t%s\n' % ok['hostname']
        sysm.write('/etc/hosts', hosts)
        say('host name: %s' % ok['hostname'])
    if ok.get('timezone'):
        rc, _ = sysm.run(['timedatectl', 'set-timezone', ok['timezone']])
        if rc:
            try:
                os.remove(sysm.path('/etc/localtime'))
            except OSError:
                pass
            try:
                os.symlink('/usr/share/zoneinfo/' + ok['timezone'], sysm.path('/etc/localtime'))
            except OSError:
                pass
            sysm.write('/etc/timezone', ok['timezone'] + '\n')
        say('time zone: %s' % ok['timezone'])
    # ---- SSH ----
    if 'ssh' in ok:
        if ok['ssh']:
            u = ok.get('ssh_user')
            if u:
                if not sysm.user_exists(u):
                    argv = ['useradd', '--create-home', '--shell', '/bin/bash']
                    if ok.get('ssh_sudo'):
                        argv += ['--groups', 'sudo']
                    rc, out = sysm.run(argv + [u])
                    if rc:
                        problems.append('ssh_user: could not create %s' % u)
                elif ok.get('ssh_sudo'):
                    sysm.run(['usermod', '-aG', 'sudo', u])
                if ok.get('ssh_public_key'):
                    home = '/home/%s' % u
                    sysm.write(home + '/.ssh/authorized_keys', ok['ssh_public_key'] + '\n', 0o600, owner=u)
                    os.chmod(sysm.path(home + '/.ssh'), 0o700)
                    sysm.chown(sysm.path(home + '/.ssh'), u)
                    say('SSH key for %s: %s' % (u, ssh_fingerprint(ok['ssh_public_key'])))
                if ok.get('ssh_password'):
                    rc, _ = sysm.run(['chpasswd'], stdin='%s:%s\n' % (u, ok['ssh_password']))
                    if rc:
                        problems.append('ssh_password: not set')
            if ok.get('root_password'):
                rc, _ = sysm.run(['chpasswd'], stdin='root:%s\n' % ok['root_password'])
                if rc:
                    problems.append('root_password: not set')
            pwlogin = bool(ok.get('ssh_password_login'))
            root = 'yes' if ok.get('ssh_root_login') and pwlogin else \
                'prohibit-password' if ok.get('ssh_root_login') else 'no'
            conf = ('# written by ZIGMon Gateway (zigmon-gw.txt / the System page)\n'
                    'PasswordAuthentication %s\nKbdInteractiveAuthentication no\nPermitRootLogin %s\n'
                    % ('yes' if pwlogin else 'no', root))
            dropin = '/' + SSHD_DROPIN            # (1.15.0) the helper's file, one name for both
            sysm.remove('/etc/ssh/sshd_config.d/zigmon-gw.conf')
            sysm.write(dropin, conf)
            rc, _ = sysm.run(['sshd', '-t'])
            if rc:
                sysm.remove(dropin)
                problems.append('ssh: the SSH settings were refused by sshd -t and taken back')
            sysm.run(['systemctl', 'enable', '--now', 'ssh'])
            say('SSH on: password login %s, root login %s' % ('allowed' if pwlogin else 'off', root))
            if pwlogin or ok.get('ssh_root_login'):
                say('WARNING: SSH %s - anyone on the network may try passwords; keys are safer' %
                    ('allows root login' if ok.get('ssh_root_login') else 'takes passwords'))
        else:
            sysm.run(['systemctl', 'disable', '--now', 'ssh'])
            say('SSH off')
    # ---- the gateway's own values ----
    gw = {k: ok[k] for k in ('name', 'hostname', 'admin_password', 'zigmon_address', 'wifi_ssid') if k in ok}
    if ok.get('timezone'):
        gw['timezone'] = ok['timezone']
        tz = posix_tz(sysm, ok['timezone'])
        if tz:
            gw['tz_posix'] = tz
    return problems, gw


def blank(text, problems, applied_at):
    """The file again with every secret's value taken out, and what happened as notes at the top."""
    out = []
    for line in text.replace('\r\n', '\n').replace('\r', '\n').split('\n'):
        s = line.strip()
        if s and not s.startswith('#') and '=' in s:
            k = s.split('=', 1)[0].strip().lower()
            if k in SECRETS:
                line = '%s =' % k
        out.append(line)
    head = ['# Applied by the gateway on %s. Passwords removed.' % applied_at]
    for p in problems:
        head.append('# NOT applied: %s' % p)
    head.append('#')
    return '\r\n'.join(head + out)


def main(argv):
    boot = '/boot/firmware'
    root = '/'
    for i, a in enumerate(argv):
        if a == '--boot' and i + 1 < len(argv):
            boot = argv[i + 1]
        if a == '--root' and i + 1 < len(argv):
            root = argv[i + 1]
    sysm = System(root, record=[] if '--record' in argv else None)
    src = os.path.join(boot, 'zigmon-gw.txt')
    if not os.path.exists(src):
        return 0
    with open(src, 'rb') as f:
        text = decode(f.read())
    said = []

    def say(s):
        said.append(s)
        print('zigmon-gw-firstboot: ' + s, flush=True)

    values, problems = parse(text)
    missing = [k for k in REQUIRED if not values.get(k)]
    if missing:
        # not filled in yet (the template as it comes): nothing applied, the file left as it is
        print('zigmon-gw-firstboot: zigmon-gw.txt is not filled in (%s): nothing applied' % ', '.join(missing), flush=True)
        return 0
    ok, more = check(values, zone_exists=lambda z: os.path.isfile(sysm.path('/usr/share/zoneinfo/' + z)))
    problems += more
    applied_problems, gw = apply(ok, sysm, say)
    problems += applied_problems
    for p in problems:
        print('zigmon-gw-firstboot: NOT applied: ' + p, flush=True)
    gw['problems'] = problems
    gw['applied'] = said
    sysm.write('/var/lib/zigmon-gw/firstboot.json', json.dumps(gw), 0o600, owner='zigmon-gw')
    stamp = time.strftime('%Y-%m-%d %H:%M')
    with open(os.path.join(boot, 'zigmon-gw.applied.txt.tmp'), 'w', encoding='utf-8', newline='') as f:
        f.write(blank(text, problems, stamp))
    os.replace(os.path.join(boot, 'zigmon-gw.applied.txt.tmp'), os.path.join(boot, 'zigmon-gw.applied.txt'))
    os.remove(src)
    os.sync()
    if sysm.record is not None:
        with open(os.path.join(boot, 'zigmon-gw.record.json'), 'w', encoding='utf-8') as f:
            json.dump(sysm.record, f)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
