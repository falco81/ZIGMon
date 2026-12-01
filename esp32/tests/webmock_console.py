"""(PROTOCOL.md 11.12) The web console in esp32/tests/webmock.py: GET /api/console (the command names) and POST
/api/console {line, confirm?, password?} answered as the gateway answers (api_console.cpp, core_console.cpp): the
session and its CSRF token, the rate limit, webinit / password / secret dumps refused, a typed confirmation (428)
before a restart or an erasure, the admin password for factory-reset, one command at a time (409), the output cut at
32 KB, a command over the time limit answered with its output so far. Canned outputs; every name, address and key is
made up. LOG holds what the gateway would log about a command: only "console: a command ran (by admin)"."""
import os
import re
import shlex
import threading
import time

CSRF = 'c' * 32
PASSWORD = 'correct horse'      # the mock's admin password
LIMIT_S = float(os.environ.get('CONSOLE_LIMIT_S') or 10)   # the mock's 'slow' takes this long
CAP = 32 * 1024
BURST, REFILL = 8, 0.5
COMMANDS = ['help', 'status', 'wifi', 'hostname', 'net', 'eth', 'board', 'mem', 'password', 'webinit', 'fingerprint', 'pair',
            'unpair', 'time', 'modules', 'log', 'identify', 'fw', 'datafs', 'coredump', 'reboot', 'factory-reset']
MODULES = ['yeelock', 'led', 'blesense', 'blepresence', 'ir', 'rf433', 'efr32radio']
STATE = {'busy': False, 'tokens': BURST, 'at': 0.0, 'runs': [], 'restart': None}
LOG = []
_mx = threading.Lock()

OUT = {
    'help': 'Commands (help <cmd> for details):\n' + ''.join('  %-14s %s\n' % (c, '...') for c in COMMANDS) +
            ''.join('  %-14s %s module (help %s)\n' % (m, m, m) for m in MODULES),
    'status': 'ZIGMon Gateway 1.3.2  (esp32s3, board slzb-06mg26u, id a1b2c3d4e5f6, PSRAM)\n'
              '  uptime    1d 02:03:04   internal RAM 182 KB free (largest 110 KB)\n'
              '  ethernet  IP 192.0.2.10  (priority eth_only)\n'
              '  web UI    https://zigmon-gw-d4e5f6.local/  (password set)\n'
              '  ZIGMon    paired with "ZIGMon (home)"\n',
    'efr32radio status': 'EFR32 radio: ZIGMon radio 1.0.2 (protocol 1), mode zigmon\n'
                         '  link      921600 baud, 1234 requests, 0 unanswered\n'
                         '  BLE RX    on, 5120 adverts, 3 repeats\n',
    'mem': 'Memory:\n  internal  182 KB free, largest 110 KB, lowest 151 KB\n  PSRAM     1890 KB free of 2048 KB\n',
    'fingerprint': 'SHA-256 ' + '00' * 32 + '\n',
    'yeelock list': '  front            Front door             SN 00000001   key ••••9f12     battery 87%  locked\n',
}


def classify(argv):
    """core_console.cpp's classify(), the same rules: (kind, refuse, confirm, password)."""
    if not argv:
        return 'plain', None, None, False
    c, a1, a2 = argv[0], argv[1] if len(argv) > 1 else '', argv[2] if len(argv) > 2 else ''
    if c == 'webinit':
        return 'plain', 'webinit re-opens the first-run password page of a new gateway: it is for the serial console only', None, False
    if c == 'password':
        return 'plain', 'password asks for the new password on the serial console: change it on System > Password', None, False
    if c == 'yeelock' and a1 == 'fetch':
        return 'plain', 'yeelock fetch asks for the Yeelock account password: use Import from the Yeelock cloud on the Yeelock page', None, False
    if c in ('cert', 'tls') and a1 in ('key', 'export', 'private'):
        return 'plain', 'the TLS private key never leaves the gateway', None, False
    if a1 in ('export', 'dump') or (a1 == 'key' and a2 in ('show', 'export')):
        return 'plain', 'keys are not shown over the web: the web UI\'s pages show what can be shown (masked)', None, False
    if c == 'reboot':
        return 'reboot', None, 'reboot', False
    if c == 'factory-reset':
        return 'factory-reset', None, 'FACTORY RESET', True
    words = {('fw', 'rollback'): 'rollback', ('fw', 'boot-other'): 'boot-other', ('datafs', 'on'): 'erase', ('wifi', 'forget'): 'forget'}
    if (c, a1) in words:
        return 'plain', None, words[(c, a1)], False
    if c == 'fw' and a1 == 'github' and a2 == 'install':
        return 'plain', None, 'install', False
    if c == 'unpair':
        return 'plain', None, 'unpair', False
    return 'plain', None, None, False


def secret_from(line):
    """cli::secretFrom with the gateway's rules: wifi set <ssid> <pw>, yeelock add/key, blesense key."""
    rules = [('wifi', 'set', 3), ('yeelock', 'add', 4), ('yeelock', 'key', 3), ('blesense', 'key', 3)]
    spans = [(m.start(), m.group(0)) for m in re.finditer(r'"[^"]*"|\'[^\']*\'|\S+', line)]
    for w0, w1, k in rules:
        if len(spans) > k and spans[0][1] == w0 and spans[1][1] == w1:
            return spans[k][0]
    return -1


def take_token():
    now = time.time()
    if now - STATE['at'] >= REFILL:
        add = int((now - STATE['at']) / REFILL)
        STATE['tokens'] = min(BURST, STATE['tokens'] + add)
        STATE['at'] = now if STATE['tokens'] == BURST else STATE['at'] + add * REFILL
    if STATE['tokens'] <= 0:
        return False
    STATE['tokens'] -= 1
    return True


def run(line):
    """The output of one line (as the CLI prints it), and whether it ran past the time limit."""
    try:
        argv = shlex.split(line)
    except ValueError:
        return 'unterminated quote\n', False
    if not argv:
        return '', False
    key = ' '.join(argv)
    if key in OUT:
        return OUT[key], False
    if argv[0] == 'wifi' and argv[1:2] == ['set'] and len(argv) >= 3:
        return 'Wi-Fi "%s" (password %s); trying it\n' % (argv[2], 'set' if len(argv) > 3 else 'none'), False
    if argv[0] == 'log' and len(argv) == 1:
        return 'log level info; recent lines:\n' + ''.join('12:00:%02d I net: line %d\n' % (i, i) for i in range(30)), False
    if key == 'flood':          # (the mock's) a command that prints more than the cap
        return ''.join('line %06d of a long output\n' % i for i in range(3000)), False
    if key == 'slow':           # (the mock's) a command that runs past the time limit
        time.sleep(LIMIT_S)
        return 'started a long job...\n', True
    if key == 'reboot':
        STATE['restart'] = 'reboot'
        return 'rebooting: the gateway is back in 10-20 s\n', False
    if key.startswith('factory-reset'):
        STATE['restart'] = 'factory-reset'
        return 'Erasing everything and rebooting...\n', False
    if argv[0] in COMMANDS or argv[0] in MODULES:
        return 'usage: %s ... (help %s)\n' % (argv[0], argv[0]), False
    return 'unknown command: %s (help lists them)\n' % argv[0], False


def api(p, body, headers, logged_in=True):
    """None when p is not the console; else (status, body)."""
    if p != '/console':
        return None
    if not logged_in:
        return 401, {'ok': False, 'error': 'log in first'}
    if body is None:
        return 200, {'ok': True, 'commands': COMMANDS + MODULES, 'limit_s': int(LIMIT_S), 'cap': CAP,
                     'status': {'state': 'running' if STATE['busy'] else 'ready', 'serial_prompt': False}}
    if headers.get('X-Gw-Csrf') != CSRF:
        return 403, {'ok': False, 'error': 'bad CSRF token: reload the page'}
    with _mx:
        if not take_token():
            return 429, {'ok': False, 'error': 'too many commands: wait a moment'}
    line = body.get('line') if isinstance(body.get('line'), str) else ''
    if len(line) > 256:
        return 400, {'ok': False, 'error': 'the line is too long (256 characters at most)'}
    sf = secret_from(line)
    try:
        argv = shlex.split(line)
    except ValueError:
        argv = line.split()
    kind, refuse, word, pw = classify(argv)
    fail = lambda st, msg, **x: (st, dict({'ok': False, 'error': msg, 'secret_from': sf}, **x))
    if refuse:
        return fail(403, refuse)
    if word and body.get('confirm') != word:
        return fail(428, 'type FACTORY RESET and the admin password to confirm' if pw else 'type the confirmation word first', confirm=word, password=pw)
    if pw and body.get('password') != PASSWORD:
        return fail(403, 'the password is wrong')
    with _mx:
        if STATE['busy']:
            return fail(409, 'another console command is still running: wait for it')
        STATE['busy'] = True
    try:
        out, timed_out = run(line)
    finally:
        STATE['busy'] = False
    STATE['runs'].append(line)
    LOG.append('console: a command ran (by admin)')
    cut = len(out) > CAP
    if cut:
        out = out[:CAP - 40] + '\n[... output cut at 32 KB ...]\n'
    r = {'ok': True, 'out': out, 'cut': cut, 'timed_out': timed_out, 'asked': False, 'secret_from': sf}
    if kind in ('reboot', 'factory-reset'):
        r['restart'] = kind
    return 200, r
