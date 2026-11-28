#!/usr/bin/env python3
"""A fake ZIGMon ESP32 Gateway (esp32/PROTOCOL.md, protocol v1), for the tests and the screenshots.

    python3 test/mockesp.py 20361            # prints the fingerprint and a pairing code

HTTPS on its own self-signed EC P-256 certificate (made here: the cryptography package when it
is installed, else the openssl command), pairing by a 6-digit code (used once, 10 minutes, five
wrong proofs lock pairing for 15 minutes), every later request's signature, time and nonce
checked, every answer signed back with X-Gw-Sig, describe / state / events (a long poll) /
command (202, then the result as an event) / unpair. Two fake Yeelock locks and a fake sensor,
and (firmware 1.0.1, PROTOCOL.md 9) the Status LED module - led.status, led.mode, led.color,
led.brightness - with its settings kept in a fake NVS (saved at most once every 2 s, always after
the last change, as the firmware does) that a reboot() reads back, and POST /identify. (Firmware
1.0.2, PROTOCOL.md 9.3) its second output, a plain GPIO LED: led.red (switch) and led.red_mode
(select off/on/status/identify), not available while no pin is set (the default), its settings
in a fake NVS of their own (nvs2).

What the tests turn: stop() and start() (offline and back, or back with another certificate),
reboot() (a new boot id, seq from 0, perhaps a new entity), bad_sig (answers signed wrong),
replay (each answer is the one given to an earlier request), fail_next (a lock that does not
answer), push() (a sensor's new value), led=False (a gateway without the LED module, and no
identify in its hello), identified (each identify asked: its seconds), nvs (what is "in flash"),
nvs2 (the second LED's: {'pin2': -1, 'active_low': False, 'mode2': 'off'}; set 'pin2' and reboot()
to make it available).

(Firmware 1.0.3, PROTOCOL.md 10) firmware updates and remote configuration: GET /firmware,
begin / chunk / finish / abort / rollback / offer, the install request (fw_request) a gateway's
admin makes from its web UI, GET/POST /config, POST /system, POST /password, GET /log. A finished
update "reboots" (the server goes away for fw_offline_s, a new boot id) into the new version in
pending_verify, which the next signed request confirms - or, with fw_fail_verify, reverts after
fw_verify_s. fake_image() builds an image that passes (an ESP app-image header, the marker);
find_marker() reads the marker back. Knobs: fwapi=False (a 1.0.2 gateway: none of this),
fw_rate (bytes a minute, None = no limit), fw_offline_s, fw_verify_s, fw_fail_verify, ble_busy
(a BLE job runs: begin 409, chunk 429), config (the settings "in NVS"), request_install() (the
web UI's Install), fw_log (what happened), passwords (each password set), system_actions.

    python3 test/mockesp.py --image 1.0.4 [esp32s3] out.bin     # a fake image for ZIGMon's repository
"""
import collections
import hashlib
import hmac
import json
import math
import os
import re
import secrets
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit, parse_qs

GW_ID = 'a1b2c3d4e5f6'
FW = '1.0.3'                      # (PROTOCOL.md 10) firmware updates and remote configuration
LED_MODES = ['off', 'status', 'manual']
LED_COLOURS = ['off', 'white', 'red', 'green', 'blue', 'yellow', 'cyan', 'magenta', 'orange']
LED_ENTITIES = [
    {'id': 'led.status', 'module': 'led', 'type': 'switch', 'name': 'Status LED', 'actions': ['on', 'off'],
     'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'string'}, {'key': 'color', 'label': 'Colour', 'type': 'string'},
               {'key': 'brightness', 'label': 'Brightness', 'type': 'number'}, {'key': 'pin', 'label': 'GPIO', 'type': 'number'},
               {'key': 'identify', 'label': 'Identify', 'type': 'number', 'unit': 's'}]},
    {'id': 'led.mode', 'module': 'led', 'type': 'select', 'name': 'LED mode', 'actions': ['set'], 'options': LED_MODES},
    {'id': 'led.color', 'module': 'led', 'type': 'select', 'name': 'LED colour', 'actions': ['set'], 'options': LED_COLOURS},
    {'id': 'led.brightness', 'module': 'led', 'type': 'number', 'name': 'LED brightness', 'actions': ['set'],
     'min': 1, 'max': 255, 'step': 1}]
# (firmware 1.0.2) the second, plain GPIO LED of the same module
LED2_MODES = ['off', 'on', 'status', 'identify']
LED_ENTITIES += [
    {'id': 'led.red', 'module': 'led', 'type': 'switch', 'name': 'Second LED', 'actions': ['on', 'off'],
     'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'string'}, {'key': 'pin', 'label': 'GPIO', 'type': 'number'},
               {'key': 'active_low', 'label': 'Active low', 'type': 'bool'}]},
    {'id': 'led.red_mode', 'module': 'led', 'type': 'select', 'name': 'Second LED mode', 'actions': ['set'], 'options': LED2_MODES}]
LED_SAVE_GAP_S = 2.0


# ---- (firmware 1.0.3, PROTOCOL.md 10) the firmware marker and fake images -------------------------
CHIP_IDS = {'esp32': 0, 'esp32s2': 2, 'esp32c3': 5, 'esp32s3': 9, 'esp32c2': 12, 'esp32c6': 13}
CHUNK = 16384                       # POST /firmware/chunk: at most this many bytes
MIN_IMAGE = 4096
MAX_IMAGE = 3 * 1024 * 1024         # the app partition (app0/app1) of the 16 MB scheme
FW_BURST = 256 * 1024               # the rate limit's bucket: 256 KB at once, then 1 MB a minute
OFFER_MAX = 20
NOTES_MAX = 600                     # bytes of an offered version's notes the gateway keeps
REQUEST_TTL_S = 1800                # an install request from the web UI is dropped after 30 min
_MARKER_RE = re.compile(rb'ZGWFW1\|([0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5})\|([a-z0-9]{3,11})\|([0-9]{1,3})\|([0-9]{1,10})\|')
_VERSION_RE = re.compile(r'^[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}$')


def marker_of(version, chip='esp32s3', build=None, protocol=1):
    """ZGWFW1|<version>|<chip>|<protocol>|<build unix>| as bytes (PROTOCOL.md 10.1)."""
    return ('ZGWFW1|%s|%s|%d|%d|' % (version, chip, protocol, int(time.time()) if build is None else build)).encode()


def find_marker(data):
    """The first well-formed marker in an image: {'version','chip','protocol','build'}, or None."""
    m = _MARKER_RE.search(bytes(data))
    if not m:
        return None
    return {'version': m.group(1).decode(), 'chip': m.group(2).decode(), 'protocol': int(m.group(3)), 'build': int(m.group(4))}


def version_tuple(v):
    """'1.0.3' -> (1, 0, 3); None for anything else."""
    return tuple(int(x) for x in v.split('.')) if isinstance(v, str) and _VERSION_RE.match(v) else None


APP_DESC_MAGIC = b'\x32\x54\xcd\xab'    # esp_app_desc_t's 0xABCD5432 at byte 32 of an app image


def image_problem(head, chip):
    """Why the first bytes are not an app image for chip ('' when they are): the magic 0xE9, the
    image header's chip id (offset 12, little-endian: esp32 0, esp32c3 5, esp32s3 9) and the app
    description's magic at byte 32 (a bootloader, or a merged .bin that starts with one, has none)."""
    if len(head) < 36 or head[0] != 0xE9:
        return 'not an ESP32 app image (no 0xE9 magic): use ZigmonGateway.ino.bin from Export Compiled Binary'
    cid = head[12] | head[13] << 8
    if CHIP_IDS.get(chip) != cid:
        other = next((k for k, v in CHIP_IDS.items() if v == cid), 'chip id %d' % cid)
        return 'the image is for %s, this gateway is %s' % (other, chip)
    if bytes(head[32:36]) != APP_DESC_MAGIC:
        return 'a bootloader or a merged .bin, not the app: use ZigmonGateway.ino.bin from Export Compiled Binary'
    return ''


def fake_image(version='1.0.4', chip='esp32s3', build=None, size=65536, protocol=1, marker=True, magic=True,
               marker_at=None):
    """A fake app image the fake gateway (and ZIGMon's checks) take: the ESP app-image header (magic
    0xE9, the chip id), a segment header and esp_app_desc_t's magic at byte 32, filler, and the marker - by default across the first 16 KB chunk boundary,
    so a scanner that looks at one chunk at a time misses it. Not bootable, of course."""
    size = max(int(size), 256)
    head = bytearray(24)
    head[0] = 0xE9 if magic else 0x00
    head[1] = 4                                     # segments
    head[2], head[3] = 2, 0x4F                      # DIO, 80 MHz, 16 MB
    head[4:8] = (0x403751A4).to_bytes(4, 'little')  # entry point
    head[8] = 0xEE                                  # wp pin: none
    cid = CHIP_IDS.get(chip, 0xFFFF)
    head[12], head[13] = cid & 0xFF, cid >> 8
    head[23] = 1                                    # SHA-256 appended
    out = bytearray(head) + (0x3C000020).to_bytes(4, 'little') + (256).to_bytes(4, 'little')  # segment: DROM, 256 bytes
    out += APP_DESC_MAGIC if magic else b'\0\0\0\0'
    seed = hashlib.sha256(('%s|%s|%s' % (version, chip, build)).encode()).digest()
    while len(out) < size:
        seed = hashlib.sha256(seed).digest()
        out += seed
    del out[size:]
    if marker:
        mk = marker_of(version, chip, build, protocol)
        at = marker_at if marker_at is not None else (CHUNK - len(mk) // 2 if size > CHUNK + len(mk) else size // 2)
        at = max(36, min(at, size - len(mk)))
        out[at:at + len(mk)] = mk
    return bytes(out)


# ---- (firmware 1.0.3, PROTOCOL.md 10.3) remote configuration: the sections as the firmware has them
def _opts(*pairs):
    return [{'value': v, 'label': l} for v, l in pairs]


TX_STEPS = ['19.5', '19', '18.5', '17', '15', '13', '11', '8.5', '7', '5', '2']
LOG_LEVELS = ['error', 'warn', 'info', 'debug']
CONFIG_FIELDS = collections.OrderedDict([
    ('wifi', ('Wi-Fi', [
        {'key': 'ssid', 'label': 'Network (SSID)', 'type': 'text', 'max': 32, 'help': 'The Wi-Fi network to join, 1-32 bytes.'},
        {'key': 'password', 'label': 'Wi-Fi password', 'type': 'secret', 'max': 63,
         'help': '8-63 characters. Empty keeps the stored one. Tried first: back to the old network after 60 s unless connected.'}])),
    ('net', ('Network', [
        {'key': 'mode', 'label': 'Address', 'type': 'select', 'options': _opts(('dhcp', 'DHCP'), ('static', 'Static'))},
        {'key': 'ip', 'label': 'IP address', 'type': 'ip', 'help': 'With a static address.'},
        {'key': 'mask', 'label': 'Subnet mask', 'type': 'ip'},
        {'key': 'gw', 'label': 'Gateway (router)', 'type': 'ip'},
        {'key': 'dns_mode', 'label': 'DNS', 'type': 'select', 'options': _opts(('auto', 'Automatic'), ('manual', 'Manual'))},
        {'key': 'dns1', 'label': 'DNS server', 'type': 'ip'},
        {'key': 'dns2', 'label': 'Second DNS server', 'type': 'ip', 'help': 'Empty: none.'},
        {'key': 'tx_power', 'label': 'Wi-Fi TX power (dBm)', 'type': 'select', 'options': _opts(('auto', 'Automatic'), *[(t, t) for t in TX_STEPS])},
        {'key': 'power_save', 'label': 'Wi-Fi power save', 'type': 'bool', 'help': 'Forced on while BLE runs.'},
        {'key': 'http_redirect', 'label': 'Redirect http:// to https://', 'type': 'bool'}])),
    ('time', ('Time', [
        {'key': 'ntp', 'label': 'NTP servers', 'type': 'list', 'max_items': 3, 'max': 63},
        {'key': 'ntp_interval', 'label': 'NTP interval', 'type': 'number', 'min': 5, 'max': 1440, 'unit': 'min'},
        {'key': 'tz', 'label': 'Time zone', 'type': 'text', 'max': 63, 'help': 'A POSIX TZ string, or a name such as Europe/Prague.'},
        {'key': 'date', 'label': 'Date format', 'type': 'select', 'options': _opts(('dmy', '28.11.2026'), ('mdy', '11/28/2026'), ('ymd', '2026-11-28'))},
        {'key': 'h12', 'label': '12-hour clock', 'type': 'bool'}])),
    ('system', ('System', [
        {'key': 'name', 'label': 'Name shown in ZIGMon', 'type': 'text', 'max': 40},
        {'key': 'hostname', 'label': 'Hostname (mDNS)', 'type': 'text', 'max': 32, 'help': 'a-z, 0-9 and -: <hostname>.local'},
        {'key': 'log_level', 'label': 'Log level', 'type': 'select', 'options': _opts(*[(x, x) for x in LOG_LEVELS])}])),
    ('yeelock', ('Yeelock locks', [
        {'key': 'scan_s', 'label': 'Scan time', 'type': 'number', 'min': 2, 'max': 30, 'unit': 's'},
        {'key': 'conn_s', 'label': 'Connect timeout', 'type': 'number', 'min': 3, 'max': 30, 'unit': 's'},
        {'key': 'battery_h', 'label': 'Battery check', 'type': 'number', 'min': 0, 'max': 168, 'unit': 'h'}])),
    ('led', ('Status LED', [
        {'key': 'pin', 'label': 'GPIO', 'type': 'number', 'min': -1, 'max': 48},
        {'key': 'mode', 'label': 'Mode', 'type': 'select', 'options': _opts(('off', 'Off'), ('status', 'Status'), ('manual', 'Manual'))},
        {'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'min': 1, 'max': 255},
        {'key': 'color', 'label': 'Manual colour', 'type': 'select', 'options': _opts(*[(c, c) for c in LED_COLOURS[1:]])},
        {'key': 'pin2', 'label': 'Second LED GPIO', 'type': 'number', 'min': -1, 'max': 48},
        {'key': 'pin2_active_low', 'label': 'Second LED is active low', 'type': 'bool'},
        {'key': 'mode2', 'label': 'Second LED mode', 'type': 'select', 'options': _opts(('off', 'Off'), ('on', 'On'), ('status', 'Status'), ('identify', 'Identify'))}])),
])
NET_SAFE_KEYS = ('mode', 'ip', 'mask', 'gw', 'dns_mode', 'dns1', 'dns2', 'tx_power')
REFUSED_PINS = {0, 3, 19, 20, 22, 23, 24, 25, 43, 44, 45, 46} | set(range(26, 38))


def _ip_ok(v):
    parts = v.split('.')
    return len(parts) == 4 and all(p.isdigit() and len(p) <= 3 and int(p) <= 255 for p in parts)


def field_problem(f, v):
    """Why v is not a value for the field f ('' when it is) - the type checks every section shares."""
    t = f['type']
    if t == 'bool':
        return '' if isinstance(v, bool) else 'true or false'
    if t == 'number':
        if isinstance(v, bool) or not isinstance(v, (int, float)) or (isinstance(v, float) and not v.is_integer()):
            return 'a whole number'
        if ('min' in f and v < f['min']) or ('max' in f and v > f['max']):
            return '%s to %s' % (f.get('min'), f.get('max'))
        return ''
    if t == 'list':
        if not isinstance(v, list) or len(v) > f.get('max_items', 8) or not all(isinstance(x, str) and len(x) <= f.get('max', 63) for x in v):
            return 'a list of up to %d names' % f.get('max_items', 8)
        return ''
    if not isinstance(v, str):
        return 'text'
    if t == 'select':
        return '' if v in [o['value'] for o in f['options']] else 'one of: ' + ', '.join(o['value'] for o in f['options'])
    if t == 'ip':
        return '' if v == '' or _ip_ok(v) else 'an IPv4 address'
    if len(v.encode()) > f.get('max', 64) or any(ord(c) < 0x20 for c in v):
        return 'up to %d printable characters' % f.get('max', 64)
    return ''


def secret_hint(s):
    """'..ab': the last 2 characters of a secret long enough to show them, else ''."""
    return '..' + s[-2:] if len(s or '') >= 6 else ''


def generate_password():
    """16 characters in 4 groups (xxxx-xxxx-xxxx-xxxx) from an alphabet without look-alikes (no 0 O o 1 l I
    5 S B Z), with at least one digit, one lower- and one upper-case letter - as the firmware makes it."""
    alpha = 'abcdefghijkmnpqrstuvwxyzACDEFGHJKLMNPQRTUVWXY2346789'
    while True:
        raw = ''.join(secrets.choice(alpha) for _ in range(16))
        if any(c.isdigit() for c in raw) and any(c.islower() for c in raw) and any(c.isupper() for c in raw):
            return '-'.join(raw[i:i + 4] for i in range(0, 16, 4))


def make_cert(where, cn='zigmon-gw-d4e5f6'):
    """(cert.pem, key.pem, sha256 of the DER) - EC P-256, self-signed, as the firmware makes it."""
    cert, key = os.path.join(where, 'cert.pem'), os.path.join(where, 'key.pem')
    try:
        from cryptography import x509
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import ec
        from cryptography.x509.oid import NameOID
        import datetime
        k = ec.generate_private_key(ec.SECP256R1())
        name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])
        now = datetime.datetime.now(datetime.timezone.utc)
        c = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(k.public_key())
             .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(days=1))
             .not_valid_after(now + datetime.timedelta(days=7300)).sign(k, hashes.SHA256()))
        with open(cert, 'wb') as f:
            f.write(c.public_bytes(serialization.Encoding.PEM))
        with open(key, 'wb') as f:
            f.write(k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                    serialization.NoEncryption()))
        der = c.public_bytes(serialization.Encoding.DER)
    except ImportError:
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes',
                        '-keyout', key, '-out', cert, '-days', '7300', '-subj', '/CN=' + cn],
                       check=True, capture_output=True)
        der = subprocess.run(['openssl', 'x509', '-in', cert, '-outform', 'DER'], check=True,
                             capture_output=True).stdout
    return cert, key, hashlib.sha256(der).hexdigest()


def sha(b):
    return hashlib.sha256(b or b'').hexdigest()


class FakeGateway(object):
    def __init__(self, port, host='127.0.0.1', name='Hall gateway', led=True, fwapi=True):
        self.port, self.host, self.name = port, host, name
        self.dir = tempfile.mkdtemp(prefix='mockesp-')
        self.new_cert()
        self.lock = threading.RLock()
        self.cond = threading.Condition(self.lock)
        self.key = None
        self.zigmon = None
        self.code = None                 # (code, until)
        self.wrong = 0
        self.locked_until = 0.0
        self.nonces = collections.deque(maxlen=64)
        self.seen_nonces = []            # every nonce ever received, for the tests
        self.requests = []               # (method, path) of every request
        self.boot = secrets.token_hex(4)
        self.seq = 0
        self.events = []
        self.bad_sig = False
        self.replay = False
        self.last_answer = None
        self.fail_next = set()           # actions that fail once
        self.server = None
        self.clock_set = False
        self.entities = [
            {'id': 'yeelock.front', 'module': 'yeelock', 'type': 'lock', 'name': 'Front drawer',
             'actions': ['open', 'unlock', 'lock', 'refresh'],
             'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100}],
             'confirm': ['open', 'unlock']},
            {'id': 'yeelock.cabinet', 'module': 'yeelock', 'type': 'lock', 'name': 'Medicine cabinet',
             'actions': ['open', 'unlock', 'lock', 'refresh'],
             'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100}],
             'confirm': ['open', 'unlock']},
            {'id': 'climate.box', 'module': 'climate', 'type': 'sensor', 'name': 'Cabinet temperature',
             'actions': [], 'attrs': [], 'unit': '°C', 'confirm': []}]
        self.states = {
            'yeelock.front': {'available': True, 'value': 'locked', 'busy': False, 'attrs': {'battery': 87},
                              'last': {'action': 'lock', 'ok': True, 'at': int(time.time()) - 3600, 'msg': ''}},
            'yeelock.cabinet': {'available': True, 'value': 'unknown', 'busy': False, 'attrs': {'battery': 41},
                                'last': None},
            'climate.box': {'available': True, 'value': 21.5, 'busy': False, 'attrs': {}, 'last': None}}
        # the Status LED: its settings "in NVS" (what survives a reboot) and as they run now
        self.led = led
        self.nvs = {'pin': 48, 'mode': 'off', 'brightness': 32, 'color': 'white'}
        self.nvs_writes = 0
        self.nvs2 = {'pin2': -1, 'active_low': False, 'mode2': 'off'}
        self.led_set = dict(self.nvs)
        self.led2_set = dict(self.nvs2)
        self.led_last = {}
        self.led_dirty = False
        self.led_saved_at = 0.0
        self.led_timer = None
        self.identified = []
        self.identify_until = 0.0
        if led:
            self.entities += json.loads(json.dumps(LED_ENTITIES))
            self._led_states()
        # (firmware 1.0.3, PROTOCOL.md 10) firmware updates and remote configuration
        self.fwapi = fwapi
        self.chip = 'esp32s3'
        self.fw_running = {'version': FW, 'chip': self.chip, 'build': 1764400000, 'partition': 'app0'}
        self.fw_other = {'version': '1.0.2', 'build': 1763900000, 'valid': True, 'partition': 'app1'}
        self.fw_state = 'idle'
        self.fw_up = None                 # the update being received: size, sha256, version, data, by, ...
        self.fw_offer = []
        self.fw_request = None
        self.fw_last = None               # {'ok', 'msg', 'at'}: the last update's (or rollback's) outcome
        self.fw_pending_until = 0.0
        self.fw_rate = 1024 * 1024        # bytes a minute (None: no limit)
        self.fw_bucket = (float(FW_BURST), time.time())
        self.fw_offline_s = 1.0           # how long a reboot keeps the server away
        self.fw_verify_s = 120.0          # pending_verify: reverted after this unless confirmed
        self.fw_fail_verify = False       # the new version never confirms itself: it is reverted
        self.fw_idle_s = 60.0             # an update without a chunk for this long is abandoned
        self.fw_log = []                  # ('begin'|'chunk'|'finish'|'abort'|'rollback'|'installed'|'reverted'|'offer', ...)
        self.ble_busy = False
        self.passwords = []               # every admin password set (the generated ones too)
        self.web_sessions_ended = 0
        self.system_actions = []
        self.log_lines = ['%7.1f I boot: ZIGMon Gateway %s on esp32s3 (PSRAM found)' % (2.1, FW),
                          '    4.8 I wifi: connected to "Home Wi-Fi", IP 192.168.1.50, RSSI -58 dBm',
                          '   12.0 I api: paired with ZIGMon']
        self.config = {
            'wifi': {'ssid': 'Home Wi-Fi', 'password': 'not-a-real-pass42'},
            'net': {'mode': 'dhcp', 'ip': '', 'mask': '', 'gw': '', 'dns_mode': 'auto', 'dns1': '', 'dns2': '',
                    'tx_power': 'auto', 'power_save': True, 'http_redirect': True},
            'time': {'ntp': ['pool.ntp.org', 'time.cloudflare.com', 'time.google.com'], 'ntp_interval': 60,
                     'tz': 'CET-1CEST,M3.5.0,M10.5.0/3', 'date': 'dmy', 'h12': False},
            'system': {'name': name, 'hostname': 'zigmon-gw-d4e5f6', 'log_level': 'info'},
            'yeelock': {'scan_s': 5, 'conn_s': 10, 'battery_h': 12}}
        self.config_applied = []          # (section, values) of every accepted POST /config
        self.net_pending_until = 0.0

    # -- the certificate, the code --
    def new_cert(self):
        where = tempfile.mkdtemp(dir=self.dir)
        self.cert, self.keyfile, self.fingerprint = make_cert(where)
        return self.fingerprint

    def new_code(self):
        with self.lock:
            self.code = ('%06d' % secrets.randbelow(1000000), time.time() + 600)
            return self.code[0]

    # -- the server --
    def start(self, new_cert=False):
        if new_cert:
            self.new_cert()
        gw = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def log_message(self, *a):
                pass

            def do_GET(self):
                gw.handle(self, 'GET')

            def do_POST(self):
                gw.handle(self, 'POST')

        class Server(ThreadingHTTPServer):
            def handle_error(self, request, client_address):
                pass                     # a client that went away mid-answer (a stopped poll) is no news
        srv = Server((self.host, self.port), Handler)
        srv.daemon_threads = True
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(self.cert, self.keyfile)
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
        self.server = srv
        threading.Thread(target=srv.serve_forever, kwargs={'poll_interval': 0.1}, daemon=True).start()
        return self

    def stop(self):
        srv, self.server = self.server, None
        if srv is not None:
            srv.shutdown()
            srv.server_close()
        with self.cond:
            self.cond.notify_all()

    def reboot(self, add=None):
        """A restart: a new boot id, the events from 0 - and perhaps a module that came with it. The
        LED comes back as it is in NVS: a change not saved yet is lost, as on the real one."""
        with self.cond:
            self.boot = secrets.token_hex(4)
            self.seq = 0
            self.events = []
            if self.led_timer is not None:
                self.led_timer.cancel()
                self.led_timer = None
            self.led_dirty = False
            self.led_set = dict(self.nvs)
            self.led2_set = dict(self.nvs2)
            self.led_last = {}
            self.identify_until = 0.0
            if self.led:
                self._led_states()
            if add:
                self.entities.append(add[0])
                self.states[add[0]['id']] = add[1]
            self.cond.notify_all()

    def push(self, entity, what='', **changes):
        with self.cond:
            st = self.states[entity]
            st.update(changes)
            self.seq += 1
            self.events.append({'seq': self.seq, 'entity': entity, 'state': json.loads(json.dumps(st)), 'what': what})
            self.events = self.events[-100:]
            self.cond.notify_all()

    # -- the Status LED --
    def _led_states(self):
        st, left = self.led_set, max(0, int(round(self.identify_until - time.time())))
        values = {'led.status': 'off' if st['mode'] == 'off' else 'on', 'led.mode': st['mode'],
                  'led.color': st['color'] if st['mode'] == 'manual' else 'off', 'led.brightness': st['brightness']}
        for eid, v in values.items():
            one = {'available': st['pin'] >= 0, 'value': v, 'busy': False, 'attrs': {}, 'last': self.led_last.get(eid)}
            if eid == 'led.status':
                one['attrs'] = {'mode': st['mode'], 'color': st['color'], 'brightness': st['brightness'], 'pin': st['pin'],
                                'identify': left}
            self.states[eid] = one
        s2 = self.led2_set
        for eid, v in (('led.red', 'off' if s2['mode2'] == 'off' else 'on'), ('led.red_mode', s2['mode2'])):
            one = {'available': s2['pin2'] >= 0, 'value': v, 'busy': False, 'attrs': {}, 'last': self.led_last.get(eid)}
            if eid == 'led.red':
                one['attrs'] = {'mode': s2['mode2'], 'pin': s2['pin2'], 'active_low': s2['active_low']}
            self.states[eid] = one

    def _led_save_maybe(self):
        """At most once every 2 s, and always after the last change (PROTOCOL.md 9.2)."""
        with self.cond:
            self.led_timer = None
            if not self.led_dirty:
                return
            wait = self.led_saved_at + LED_SAVE_GAP_S - time.time()
            if wait > 0:
                self.led_timer = threading.Timer(wait, self._led_save_maybe)
                self.led_timer.daemon = True
                self.led_timer.start()
                return
            self.nvs = dict(self.led_set)
            self.nvs2 = dict(self.led2_set)
            self.nvs_writes += 1
            self.led_saved_at = time.time()
            self.led_dirty = False

    def led_command(self, eid, action, args):
        """(status, answer) of a command to led.*: done at once, its result an event straight after."""
        st = dict(self.led_set)
        st2 = dict(self.led2_set)
        value = (args or {}).get('value') if isinstance(args, dict) else None
        if eid == 'led.red':
            if action not in ('on', 'off'):
                return 400, {'ok': False, 'error': 'unknown action (on, off)'}
            st2['mode2'] = action
            msg = 'second LED ' + action
        elif eid == 'led.red_mode':
            if value not in LED2_MODES:
                return 400, {'ok': False, 'error': 'value: off, on, status or identify'}
            st2['mode2'] = value
            msg = 'second LED mode ' + value
        elif eid == 'led.status':
            st['mode'] = 'manual' if action == 'on' else 'off'
            msg = 'mode ' + st['mode']
        elif eid == 'led.mode':
            if value not in LED_MODES:
                return 400, {'ok': False, 'error': 'value: off, status or manual'}
            st['mode'] = value
            msg = 'mode ' + value
        elif eid == 'led.color':
            if value not in LED_COLOURS:
                return 400, {'ok': False, 'error': 'value: a colour'}
            if value == 'off':
                st['mode'] = 'off'
            else:
                st['color'], st['mode'] = value, 'manual'
            msg = 'colour ' + value
        else:
            if isinstance(value, str) and value.strip().lstrip('-').isdigit():
                value = int(value)
            if isinstance(value, float) and value.is_integer():
                value = int(value)
            if not isinstance(value, int) or isinstance(value, bool) or not 1 <= value <= 255:
                return 400, {'ok': False, 'error': 'value: 1 to 255'}
            st['brightness'] = value
            msg = 'brightness %d' % value
        job = secrets.token_hex(4)
        with self.cond:
            self.led_set = st
            self.led2_set = st2
            self.led_last[eid] = {'action': action, 'ok': True, 'at': int(time.time()), 'msg': msg}
            self.led_dirty = True
            if self.led_timer is None:
                self.led_timer = threading.Timer(0, self._led_save_maybe)
                self.led_timer.daemon = True
                self.led_timer.start()
            self._led_states()
        for other in ('led.status', 'led.mode', 'led.color', 'led.brightness', 'led.red', 'led.red_mode'):
            if other != eid:
                self.push(other, 'state')
        self.push(eid, 'result')
        return 202, {'ok': True, 'job': job}

    # -- answering --
    def answer(self, h, status, obj, nonce=None, sign=True):
        body = json.dumps(obj).encode()
        heads = {'Content-Type': 'application/json'}
        if sign and self.key is not None and nonce is not None:
            sig = hmac.new(self.key, ('resp\n%s\n%d\n%s' % (nonce, status, sha(body))).encode(), hashlib.sha256).hexdigest()
            if self.bad_sig:
                sig = hmac.new(b'not the key', sig.encode(), hashlib.sha256).hexdigest()
            heads['X-Gw-Sig'] = sig
            if self.replay and self.last_answer is not None:
                status, body, heads = self.last_answer          # an old answer, with its old signature
            elif 200 <= status < 300:
                self.last_answer = (status, body, dict(heads))
        h.send_response(status)
        for k, v in heads.items():
            h.send_header(k, v)
        h.send_header('Content-Length', str(len(body)))
        h.end_headers()
        h.wfile.write(body)

    def handle(self, h, method):
        url = urlsplit(h.path)
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        self.requests.append((method, h.path))
        if not url.path.startswith('/zigmon/v1/'):
            return self.answer(h, 404, {'ok': False, 'error': 'not here'}, sign=False)
        what = url.path[len('/zigmon/v1/'):]
        if what == 'pair' and method == 'POST':
            return self.pair(h, raw)
        # every other request is signed
        ts, nonce, sig = (h.headers.get('X-Zigmon-Ts') or ''), (h.headers.get('X-Zigmon-Nonce') or ''), \
            (h.headers.get('X-Zigmon-Sig') or '')
        with self.lock:
            if self.key is None:
                return self.answer(h, 401, {'ok': False, 'error': 'not paired'}, sign=False)
            want = hmac.new(self.key, ('%s\n%s\n%s\n%s\n%s' % (method, h.path, ts, nonce, sha(raw))).encode(),
                            hashlib.sha256).hexdigest()
            if not hmac.compare_digest(want, sig):
                return self.answer(h, 401, {'ok': False, 'error': 'bad signature'}, sign=False)
            now = time.time()
            if not ts.isdigit() or abs(int(ts) - now) > 120:
                return self.answer(h, 401, {'ok': False, 'error': 'time'}, sign=False)
            if any(x == nonce and now - t < 300 for x, t in self.nonces):
                return self.answer(h, 401, {'ok': False, 'error': 'nonce seen'}, sign=False)
            self.nonces.append((nonce, now))
            self.seen_nonces.append(nonce)
        # (1.0.3) a signed request from ZIGMon confirms a new version in pending_verify (PROTOCOL.md 10.2)
        if self.fwapi:
            self._fw_confirm_maybe()
        # (1.0.3) the body cap: 8 KB, but 16 KB for a firmware chunk and an offer (PROTOCOL.md 10.4)
        cap = CHUNK if self.fwapi and what in ('firmware/chunk', 'firmware/offer') else 8192
        if len(raw) > cap:
            return self.answer(h, 413, {'ok': False, 'error': 'body too large (max %d KB)' % (cap // 1024)}, nonce)
        if self.fwapi and what == 'firmware/chunk' and method == 'POST':
            return self.answer(h, *self.fw_chunk(url, raw), nonce=nonce)
        try:
            body = json.loads(raw) if raw else {}
        except ValueError:
            return self.answer(h, 400, {'ok': False, 'error': 'bad json'}, nonce)
        if what == 'hello' and method == 'GET':
            hello = {'v': 1, 'id': GW_ID, 'name': self.name, 'fw': self.fw_version() if self.led else '1.0.0', 'model': self.chip,
                     'mac_tail': GW_ID[-6:], 'time_set': True, 'uptime': 1234, 'rssi': -58}
            if self.led:
                hello['identify'] = True
            if self.fwapi:
                hello['fw_update'] = True        # (1.0.3) GET /firmware and the rest of PROTOCOL.md 10.2
                hello['config'] = True           # (1.0.3) GET/POST /config, /system, /password, /log (10.3)
                hello['fw_build'] = self.fw_running['build']
            return self.answer(h, 200, hello, nonce)
        if self.fwapi and (what.startswith('firmware') or what in ('config', 'system', 'password', 'log')):
            out = self.fw_api(what, method, body if isinstance(body, dict) else None, url)
            if out is not None:
                return self.answer(h, out[0], out[1], nonce)
        if what == 'describe' and method == 'GET':
            mods = collections.OrderedDict()
            for e in self.entities:
                m = mods.setdefault(e['module'], {'id': e['module'], 'name': {'yeelock': 'Yeelock locks', 'led': 'Status LED'}.get(
                    e['module'], e['module'].capitalize()), 'version': '1.0.0', 'entities': []})
                m['entities'].append(e)
            return self.answer(h, 200, {'v': 1, 'modules': list(mods.values())}, nonce)
        if what == 'state' and method == 'GET':
            with self.lock:
                return self.answer(h, 200, {'v': 1, 'seq': self.seq, 'entities': json.loads(json.dumps(self.states))}, nonce)
        if what == 'events' and method == 'GET':
            q = parse_qs(url.query)
            after = int((q.get('after') or ['0'])[0])
            wait = min(25.0, float((q.get('wait') or ['0'])[0]))
            until = time.time() + wait
            with self.cond:
                while self.seq <= after and time.time() < until and self.server is not None:
                    self.cond.wait(max(0.01, min(0.2, until - time.time())))
                out = [e for e in self.events if e['seq'] > after]
                return self.answer(h, 200, {'v': 1, 'boot': self.boot, 'seq': self.seq, 'events': out}, nonce)
        if what == 'command' and method == 'POST':
            ent = next((e for e in self.entities if e['id'] == body.get('entity')), None)
            if ent is None:
                return self.answer(h, 404, {'ok': False, 'error': 'unknown entity'}, nonce)
            action = body.get('action')
            if action not in ent['actions']:
                return self.answer(h, 400, {'ok': False, 'error': 'unknown action'}, nonce)
            if ent['module'] == 'led':
                code, out = self.led_command(ent['id'], action, body.get('args'))
                return self.answer(h, code, out, nonce)
            if self.states[ent['id']].get('busy'):
                return self.answer(h, 409, {'ok': False, 'error': 'busy'}, nonce)
            job = secrets.token_hex(4)
            threading.Thread(target=self.run_job, args=(ent['id'], action), daemon=True).start()
            return self.answer(h, 202, {'ok': True, 'job': job}, nonce)
        if what == 'identify' and method == 'POST' and self.led:
            secs = body.get('seconds', 10)
            if not isinstance(secs, int) or isinstance(secs, bool) or not 1 <= secs <= 120:
                return self.answer(h, 400, {'ok': False, 'error': 'seconds: 1 to 120'}, nonce)
            with self.cond:
                self.identified.append(secs)
                self.identify_until = time.time() + secs
                self._led_states()
            self.push('led.status', 'state')
            return self.answer(h, 200, {'ok': True, 'seconds': secs}, nonce)
        if what == 'unpair' and method == 'POST':
            self.answer(h, 200, {'ok': True}, nonce)
            with self.lock:
                self.key = None
                self.zigmon = None
            return None
        return self.answer(h, 404, {'ok': False, 'error': 'unknown'}, nonce)

    # -- (firmware 1.0.3, PROTOCOL.md 10) firmware updates --
    def fw_version(self):
        return self.fw_running['version']

    def _log(self, level, tag, msg):
        self.log_lines.append('%8.1f %s %s: %s' % (time.time() % 100000, level, tag, msg))
        self.log_lines = self.log_lines[-256:]

    def _fw_event(self, what, **extra):
        """An event of the gateway itself (not of an entity): entity "gateway", state null."""
        with self.cond:
            self.seq += 1
            ev = {'seq': self.seq, 'entity': 'gateway', 'state': None, 'what': what, 'at': int(time.time())}
            ev.update(extra)
            self.events.append(ev)
            self.events = self.events[-100:]
            self.cond.notify_all()

    def _fw_end(self, ok, msg):
        """The update (or rollback) is over: idle again, its outcome kept for GET /firmware."""
        self.fw_state = 'idle'
        self.fw_up = None
        self.fw_last = {'ok': ok, 'msg': msg, 'at': int(time.time())}
        self.fw_log.append(('end', ok, msg))
        self._log('I' if ok else 'W', 'ota', msg)

    def _fw_tick(self):
        now = time.time()
        up = self.fw_up
        if self.fw_state == 'receiving' and up and now - up['last'] > self.fw_idle_s:
            self._fw_end(False, 'update to %s abandoned: no data for %d s' % (up['version'], self.fw_idle_s))
        if self.fw_request and now - self.fw_request['at'] > REQUEST_TTL_S:
            self.fw_request = None

    def _fw_confirm_maybe(self):
        with self.lock:
            if self.fw_state == 'pending_verify' and not self.fw_fail_verify:
                self.fw_pending_until = 0.0
                self._fw_end(True, 'firmware %s confirmed (a signed request from ZIGMon)' % self.fw_version())
                self.fw_log.append(('confirmed', self.fw_version()))

    def fw_status(self):
        with self.lock:
            self._fw_tick()
            up, st = self.fw_up, self.fw_state
            prog = 0
            if st == 'receiving' and up:
                prog = min(99, len(up['data']) * 100 // up['size'])
            elif st != 'idle':
                prog = 100
            out = {'running': dict(self.fw_running), 'other': dict(self.fw_other) if self.fw_other else None,
                   'state': st, 'progress': prog, 'offer': json.loads(json.dumps(self.fw_offer)),
                   'request': dict(self.fw_request) if self.fw_request else None,
                   'chunk': CHUNK, 'max_size': MAX_IMAGE, 'rollback': 'bootloader', 'last': self.fw_last,
                   'update': {'version': up['version'], 'size': up['size'], 'received': len(up['data']), 'by': up['by'],
                              'downgrade': up['downgrade']} if up else None}
            if st == 'pending_verify':
                out['pending_left'] = max(0, int(math.ceil(self.fw_pending_until - time.time())))
            return out

    def _fw_restart(self, then):
        """The gateway reboots: away for fw_offline_s, then back with a new boot id (then() runs in between)."""
        time.sleep(1.0)                              # "reboots about 1 s later"
        was_up = self.server is not None
        if was_up and self.fw_offline_s > 0:
            self.stop()
            time.sleep(self.fw_offline_s)
        then()
        self.reboot()
        if was_up and self.fw_offline_s > 0 and not getattr(self, '_closed', False):
            self.start()

    def _fw_boot_into(self, info, why):
        """Boots the other partition holding `info` ({'version','build','chip'}): pending_verify there."""
        with self.lock:
            old = dict(self.fw_running)
            part = self.fw_other['partition'] if self.fw_other else ('app1' if old['partition'] == 'app0' else 'app0')
            self.fw_other = {'version': old['version'], 'build': old['build'], 'valid': True, 'partition': old['partition']}
            self.fw_running = {'version': info['version'], 'chip': self.chip, 'build': info['build'], 'partition': part}
            self.fw_up = None
            self.fw_state = 'pending_verify'
            self.fw_pending_until = time.time() + self.fw_verify_s
            self.fw_log.append(('installed', info['version'], why))
            self._log('W', 'ota', 'booted %s (%s) in pending verify: confirmed by Wi-Fi + HTTPS or ZIGMon, else back in %d s'
                      % (info['version'], why, self.fw_verify_s))
        t = threading.Timer(self.fw_verify_s, self._fw_revert_maybe)
        t.daemon = True
        t.start()

    def _fw_revert_maybe(self):
        with self.lock:
            if self.fw_state != 'pending_verify' or time.time() < self.fw_pending_until - 0.05:
                return
            failed = dict(self.fw_running)
            self.fw_state = 'rebooting'

        def back():
            with self.lock:
                prev = self.fw_other or {'version': '1.0.2', 'build': 0, 'partition': 'app1'}
                self.fw_running = {'version': prev['version'], 'chip': self.chip, 'build': prev['build'], 'partition': prev['partition']}
                self.fw_other = {'version': failed['version'], 'build': failed['build'], 'valid': False, 'partition': failed['partition']}
                self.fw_pending_until = 0.0
                self.fw_log.append(('reverted', failed['version']))
                self._fw_end(False, 'firmware %s was not confirmed within %d s: back to %s'
                             % (failed['version'], self.fw_verify_s, prev['version']))
        threading.Thread(target=self._fw_restart, args=(back,), daemon=True).start()

    def request_install(self, version):
        """The gateway's admin clicks Install on an offered version in its web UI (PROTOCOL.md 10.2):
        request {"version","at","by":"web"} and an event what "fw_request". False if it is not offered."""
        with self.lock:
            hit = next((o for o in self.fw_offer if o['version'] == version and o['chip'] == self.chip), None)
            if hit is None or self.fw_state != 'idle':
                return False
            self.fw_request = {'version': version, 'at': int(time.time()), 'by': 'web'}
            req = dict(self.fw_request)
            self.fw_log.append(('request', version))
        self._fw_event('fw_request', request=req)
        return True

    def fw_chunk(self, url, raw):
        """POST /firmware/chunk?offset=N: (status, answer)."""
        q = parse_qs(url.query)
        off = (q.get('offset') or [''])[0]
        with self.lock:
            self._fw_tick()
            up = self.fw_up
            if self.fw_state != 'receiving' or up is None:
                return 409, {'ok': False, 'error': 'no update in progress: begin first'}
            if not off.isdigit():
                return 400, {'ok': False, 'error': 'offset: a byte offset'}
            got = len(up['data'])
            if int(off) != got:
                return 409, {'ok': False, 'error': 'wrong offset %s: the next byte is %d' % (off, got), 'expect': got}
            if not raw:
                return 400, {'ok': False, 'error': 'an empty chunk'}
            if got + len(raw) > up['size']:
                self._fw_end(False, 'update to %s abandoned: more data than the %d bytes announced' % (up['version'], up['size']))
                return 400, {'ok': False, 'error': 'more data than the size announced: the update is abandoned'}
            if self.ble_busy:
                return 429, {'ok': False, 'error': 'a BLE job is running: send this chunk again shortly', 'retry_in': 1}
            if self.fw_rate:
                tokens, t0 = self.fw_bucket
                now = time.time()
                tokens = min(float(FW_BURST), tokens + (now - t0) * self.fw_rate / 60.0)
                if tokens < len(raw):
                    self.fw_bucket = (tokens, now)
                    wait = max(1, int(math.ceil((len(raw) - tokens) / (self.fw_rate / 60.0))))
                    return 429, {'ok': False, 'error': 'too fast: at most 1 MB a minute', 'retry_in': wait}
                self.fw_bucket = (tokens - len(raw), now)
            if got == 0:
                why = image_problem(raw[:36], self.chip)
                if why:
                    self._fw_end(False, 'update to %s refused: %s' % (up['version'], why))
                    return 400, {'ok': False, 'error': why}
            up['data'] += raw
            up['last'] = time.time()
            if up['marker'] is None:
                up['marker'] = find_marker(up['data'][max(0, got - 64):])
                mk = up['marker']
                if mk and mk['chip'] != self.chip:
                    self._fw_end(False, 'update refused: the image is for %s' % mk['chip'])
                    return 400, {'ok': False, 'error': 'the image is for %s, this gateway is %s' % (mk['chip'], self.chip)}
            self.fw_log.append(('chunk', got, len(raw)))
            return 200, {'ok': True, 'received': len(up['data'])}

    def fw_api(self, what, method, body, url):
        """The rest of PROTOCOL.md 10 (and 10.3): (status, answer), or None for "not found"."""
        post = method == 'POST'
        if post and body is None:
            return 400, {'ok': False, 'error': 'a JSON object expected'}
        routes = {'firmware': 'GET', 'firmware/begin': 'POST', 'firmware/finish': 'POST', 'firmware/abort': 'POST',
                  'firmware/rollback': 'POST', 'firmware/offer': 'POST', 'firmware/chunk': 'POST', 'config': 'BOTH',
                  'system': 'POST', 'password': 'POST', 'log': 'GET'}
        want = routes.get(what)
        if want is None:
            return 404, {'ok': False, 'error': 'not found'}
        if want != 'BOTH' and want != method:
            return 405, {'ok': False, 'error': 'method not allowed'}
        if what == 'firmware':
            return 200, self.fw_status()
        if what == 'firmware/begin':
            return self.fw_begin(body)
        if what == 'firmware/finish':
            return self.fw_finish()
        if what == 'firmware/abort':
            with self.lock:
                if self.fw_state in ('receiving', 'verifying'):
                    self._fw_end(False, 'update to %s aborted (ZIGMon)' % self.fw_up['version'])
                    self.fw_log.append(('abort',))
            return 200, {'ok': True}
        if what == 'firmware/rollback':
            return self.fw_rollback()
        if what == 'firmware/offer':
            return self.fw_offer_set(body)
        if what == 'config':
            return self.config_set(body) if post else (200, self.config_get())
        if what == 'system':
            return self.system(body)
        if what == 'password':
            return self.password(body)
        q = parse_qs(url.query)
        n = (q.get('lines') or ['200'])[0]
        n = min(500, max(1, int(n))) if n.isdigit() else 200
        with self.lock:
            return 200, {'ok': True, 'lines': self.log_lines[-n:]}

    def fw_begin(self, body):
        with self.lock:
            self._fw_tick()
            if self.fw_state == 'pending_verify':
                return 409, {'ok': False, 'error': 'the running firmware is not confirmed yet (pending verify): wait'}
            if self.fw_state != 'idle':
                return 409, {'ok': False, 'error': 'an update is already in progress (%s)' % self.fw_state}
            if self.ble_busy:
                return 409, {'ok': False, 'error': 'a BLE job is running: try again in a moment'}
            size, digest, version = body.get('size'), body.get('sha256'), body.get('version')
            down = body.get('downgrade', False)
            if isinstance(size, bool) or not isinstance(size, int) or not MIN_IMAGE <= size <= MAX_IMAGE:
                return 400, {'ok': False, 'error': 'size: %d to %d bytes (the app partition)' % (MIN_IMAGE, MAX_IMAGE)}
            if not isinstance(digest, str) or not re.match(r'^[0-9a-fA-F]{64}$', digest):
                return 400, {'ok': False, 'error': 'sha256: 64 hex characters'}
            if version_tuple(version) is None:
                return 400, {'ok': False, 'error': 'version: x.y.z'}
            if not isinstance(down, bool):
                return 400, {'ok': False, 'error': 'downgrade: true or false'}
            if body.get('chip') is not None and body.get('chip') != self.chip:
                return 400, {'ok': False, 'error': 'the image is for %s, this gateway is %s' % (body.get('chip'), self.chip)}
            if version_tuple(version) < version_tuple(self.fw_version()) and not down:
                return 400, {'ok': False, 'error': '%s is older than the running %s: send "downgrade": true' % (version, self.fw_version()),
                             'downgrade_required': True}
            self.fw_up = {'size': size, 'sha256': digest.lower(), 'version': version, 'downgrade': down, 'by': 'zigmon',
                          'data': bytearray(), 'last': time.time(), 'marker': None}
            self.fw_state = 'receiving'
            self.fw_request = None                  # the update asked for (or another) has started
            self.fw_log.append(('begin', version, size, down))
            self._log('I', 'ota', 'update to %s from ZIGMon: %d bytes' % (version, size))
            return 200, {'ok': True, 'chunk': CHUNK}

    def fw_finish(self):
        with self.lock:
            up = self.fw_up
            if self.fw_state != 'receiving' or up is None:
                return 409, {'ok': False, 'error': 'no update in progress'}
            if len(up['data']) < up['size']:
                why = 'incomplete: %d of %d bytes' % (len(up['data']), up['size'])
            elif hashlib.sha256(up['data']).hexdigest() != up['sha256']:
                why = 'the SHA-256 of the image does not match the one announced'
            else:
                mk = find_marker(up['data'])
                if mk is None:
                    why = 'not a ZIGMon Gateway firmware (no ZGWFW1 marker in the image)'
                elif mk['chip'] != self.chip:
                    why = 'the image is for %s, this gateway is %s' % (mk['chip'], self.chip)
                elif mk['version'] != up['version']:
                    why = 'the image is version %s, not %s as announced' % (mk['version'], up['version'])
                elif version_tuple(mk['version']) < version_tuple(self.fw_version()) and not up['downgrade']:
                    why = '%s is older than the running %s: a downgrade must be asked for' % (mk['version'], self.fw_version())
                else:
                    why = ''
            if why:
                self._fw_end(False, 'update to %s failed: %s' % (up['version'], why))
                return 400, {'ok': False, 'error': why}
            self.fw_state = 'rebooting'
            self.fw_log.append(('finish', mk['version']))
            info = dict(mk)
        threading.Thread(target=self._fw_restart, args=(lambda: self._fw_boot_into(info, 'update'),), daemon=True).start()
        return 200, {'ok': True, 'rebooting': True}

    def fw_rollback(self):
        with self.lock:
            if self.fw_state not in ('idle', 'pending_verify'):
                return 409, {'ok': False, 'error': 'an update is in progress (%s)' % self.fw_state}
            other = self.fw_other
            if not other or not other.get('valid'):
                return 409, {'ok': False, 'error': 'the other partition holds no valid firmware'}
            info = {'version': other['version'], 'build': other['build'], 'chip': self.chip}
            self.fw_state = 'rebooting'
            self.fw_pending_until = 0.0
            self.fw_log.append(('rollback', other['version']))
        threading.Thread(target=self._fw_restart, args=(lambda: self._fw_boot_into(info, 'rollback'),), daemon=True).start()
        return 200, {'ok': True, 'rebooting': True}

    def fw_offer_set(self, body):
        vs = body.get('versions')
        if not isinstance(vs, list) or len(vs) > OFFER_MAX:
            return 400, {'ok': False, 'error': 'versions: a list of at most %d' % OFFER_MAX}
        kept = []
        for i, o in enumerate(vs):
            if not isinstance(o, dict):
                return 400, {'ok': False, 'error': 'versions[%d]: an object' % i}
            bad = ('version' if version_tuple(o.get('version')) is None else
                   'chip' if not isinstance(o.get('chip'), str) or not re.match(r'^[a-z0-9]{3,11}$', o['chip']) else
                   'build' if isinstance(o.get('build'), bool) or not isinstance(o.get('build'), int) or o['build'] < 0 else
                   'size' if isinstance(o.get('size'), bool) or not isinstance(o.get('size'), int) or o['size'] <= 0 else
                   'sha256' if not isinstance(o.get('sha256'), str) or not re.match(r'^[0-9a-fA-F]{64}$', o['sha256']) else
                   'notes' if not isinstance(o.get('notes', ''), str) else '')
            if bad:
                return 400, {'ok': False, 'error': 'versions[%d].%s is not valid' % (i, bad)}
            notes = (o.get('notes') or '').encode()[:NOTES_MAX].decode('utf-8', 'ignore')
            kept.append({'version': o['version'], 'chip': o['chip'], 'build': o['build'], 'notes': notes,
                         'size': o['size'], 'sha256': o['sha256'].lower()})
        with self.lock:
            self.fw_offer = kept
            if self.fw_request and not any(k['version'] == self.fw_request['version'] for k in kept):
                self.fw_request = None
            self.fw_log.append(('offer', [k['version'] for k in kept]))
        return 200, {'ok': True, 'kept': len(kept)}

    # -- (firmware 1.0.3, PROTOCOL.md 10.3) remote configuration --
    def _section_values(self, sid):
        if sid == 'led':
            a, b = self.led_set, self.led2_set
            return {'pin': a['pin'], 'mode': a['mode'], 'brightness': a['brightness'], 'color': a['color'],
                    'pin2': b['pin2'], 'pin2_active_low': b['active_low'], 'mode2': b['mode2']}
        return self.config[sid]

    def _sections(self):
        return [s for s in CONFIG_FIELDS if s != 'led' or self.led]

    def config_get(self):
        out = []
        with self.lock:
            for sid in self._sections():
                title, fields = CONFIG_FIELDS[sid]
                vals = self._section_values(sid)
                fo = []
                for f in fields:
                    one = {k: v for k, v in f.items() if k != 'max' or f['type'] == 'number'}
                    if f['type'] in ('text', 'secret', 'list') and 'max' in f:
                        one['max_len'] = f['max']
                    if f['type'] == 'secret':
                        one['secret_set'] = bool(vals.get(f['key']))
                        one['secret_hint'] = secret_hint(vals.get(f['key']) or '')
                    else:
                        one['value'] = json.loads(json.dumps(vals.get(f['key'])))
                    fo.append(one)
                out.append({'id': sid, 'title': title, 'fields': fo})
        return {'sections': out}

    def config_set(self, body):
        sid, vals = body.get('section'), body.get('values')
        if sid not in self._sections():
            return 400, {'ok': False, 'error': 'unknown section', 'errors': {'section': 'unknown section'}}
        if not isinstance(vals, dict) or not vals:
            return 400, {'ok': False, 'error': 'values: an object of settings', 'errors': {'values': 'an object of settings'}}
        fields = {f['key']: f for f in CONFIG_FIELDS[sid][1]}
        errors = {}
        for k, v in vals.items():
            f = fields.get(k)
            why = 'unknown setting' if f is None else field_problem(f, v)
            if why:
                errors[k] = why
        with self.lock:
            cur = dict(self._section_values(sid))
            nxt = dict(cur)
            for k, v in vals.items():
                if k not in errors and not (fields[k]['type'] == 'secret' and v == ''):
                    nxt[k] = v
            if sid == 'wifi' and not errors:
                if not nxt['ssid']:
                    errors['ssid'] = '1 to 32 bytes'
                if vals.get('password') and not 8 <= len(vals['password']) <= 63:
                    errors['password'] = '8 to 63 characters'
            if sid == 'net' and not errors and nxt['mode'] == 'static':
                for k in ('ip', 'mask', 'gw'):
                    if not nxt.get(k):
                        errors[k] = 'needed with a static address'
            if sid == 'system' and not errors and not re.match(r'^[a-z0-9]([a-z0-9-]{0,30}[a-z0-9])?$', nxt['hostname']):
                errors['hostname'] = 'a-z, 0-9 and -, up to 32 characters'
            if sid == 'led' and not errors:
                for k in ('pin', 'pin2'):
                    if nxt[k] in REFUSED_PINS:
                        errors[k] = 'GPIO %d is refused (strapping, flash/PSRAM, USB or console pin)' % nxt[k]
                if nxt['pin2'] >= 0 and nxt['pin2'] == nxt['pin']:
                    errors['pin2'] = 'the RGB LED uses that GPIO'
            if errors:
                return 400, {'ok': False, 'error': 'invalid settings', 'errors': errors}
            safe = sid == 'wifi' or (sid == 'net' and any(nxt[k] != cur[k] for k in NET_SAFE_KEYS))
            if safe and time.time() < self.net_pending_until:
                return 409, {'ok': False, 'error': 'a network change is being tried: wait %d s' % int(self.net_pending_until - time.time())}
            if sid == 'led':
                self.led_set.update({k: nxt[k] for k in ('pin', 'mode', 'brightness', 'color')})
                self.led2_set.update({'pin2': nxt['pin2'], 'active_low': nxt['pin2_active_low'], 'mode2': nxt['mode2']})
                self.nvs, self.nvs2 = dict(self.led_set), dict(self.led2_set)
                self._led_states()
            elif sid == 'system':
                self.config[sid] = nxt
                self.name = nxt['name']
            else:
                self.config[sid] = nxt
            pending = None
            if safe:
                self.net_pending_until = time.time() + 60
                pending = {'revert_in': 60}
            applied = {k: (True if fields[k]['type'] == 'secret' else json.loads(json.dumps(nxt[k]))) for k in vals}
            self.config_applied.append((sid, json.loads(json.dumps(vals))))
            self._log('I', 'cfg', '%s settings changed (ZIGMon)' % sid)
        if sid == 'led':
            for eid in ('led.status', 'led.mode', 'led.color', 'led.brightness', 'led.red', 'led.red_mode'):
                self.push(eid, 'state')
        return 200, {'ok': True, 'applied': applied, 'pending': pending}

    def system(self, body):
        act = body.get('action')
        if act not in ('reboot', 'ntp_sync', 'factory_reset'):
            return 400, {'ok': False, 'error': 'action: reboot, ntp_sync or factory_reset'}
        if act == 'factory_reset' and body.get('confirm') != GW_ID:
            return 400, {'ok': False, 'error': 'confirm: the gateway id (%s)' % GW_ID}
        self.system_actions.append(act)
        if act == 'reboot':
            threading.Thread(target=self._fw_restart, args=(lambda: None,), daemon=True).start()
        elif act == 'factory_reset':
            def wipe():
                with self.lock:
                    self.key = None
                    self.zigmon = None
            threading.Thread(target=self._fw_restart, args=(wipe,), daemon=True).start()
        return 200, {'ok': True, 'action': act}

    def password(self, body):
        if body.get('generate') is True:
            pw = generate_password()
        else:
            pw = body.get('password')
            if not isinstance(pw, str) or not 8 <= len(pw) <= 64 or any(ord(c) < 0x20 or ord(c) == 0x7F for c in pw):
                return 400, {'ok': False, 'error': 'password: 8 to 64 printable characters, or "generate": true'}
        with self.lock:
            self.passwords.append(pw)
            self.web_sessions_ended += 1
            self._log('I', 'auth', 'admin password set by ZIGMon; all web sessions logged out')
        return 200, ({'ok': True, 'password': pw} if body.get('generate') is True else {'ok': True})

    def run_job(self, eid, action):
        self.push(eid, 'busy', busy=True)
        time.sleep(0.15)
        failed = action in self.fail_next
        self.fail_next.discard(action)
        st = dict(self.states[eid])
        if failed:
            last = {'action': action, 'ok': False, 'at': int(time.time()), 'msg': 'no answer from the lock'}
            self.push(eid, action, busy=False, last=last)
            return
        value = {'open': 'locked', 'unlock': 'unlocked', 'lock': 'locked'}.get(action, st.get('value'))
        last = {'action': action, 'ok': True, 'at': int(time.time()), 'msg': ''}
        attrs = dict(st.get('attrs') or {})
        if 'battery' in attrs:
            attrs['battery'] = max(0, attrs['battery'] - 1)
        self.push(eid, action, busy=False, value=value, last=last, attrs=attrs)

    def pair(self, h, raw):
        try:
            body = json.loads(raw)
        except ValueError:
            return self.answer(h, 400, {'ok': False, 'error': 'bad json'}, sign=False)
        with self.lock:
            if time.time() < self.locked_until:
                return self.answer(h, 429, {'ok': False, 'error': 'pairing locked for a while'}, sign=False)
            code, self.code = self.code, None              # spent, whatever happens
            if code is None or time.time() > code[1]:
                self.wrong += 1
                self._lock_maybe()
                return self.answer(h, 401, {'ok': False, 'error': 'no pairing code is open'}, sign=False)
            want = hmac.new(code[0].encode(), ('zigmon-pair-v1\n%s\n%s' % (self.fingerprint, body.get('nonce'))).encode(),
                            hashlib.sha256).hexdigest()
            if not hmac.compare_digest(want, str(body.get('proof') or '')):
                self.wrong += 1
                self._lock_maybe()
                return self.answer(h, 401, {'ok': False, 'error': 'wrong code'}, sign=False)
            self.wrong = 0
            self.key = bytes.fromhex(body['key'])
            self.zigmon = body.get('zigmon')
        return self.answer(h, 200, {'ok': True, 'id': GW_ID, 'name': self.name, 'fw': FW if self.led else '1.0.0'},
                           sign=False)

    def _lock_maybe(self):
        if self.wrong >= 5:
            self.locked_until = time.time() + 900
            self.wrong = 0

    def close(self):
        self._closed = True
        self.stop()
        shutil.rmtree(self.dir, ignore_errors=True)


if __name__ == '__main__':
    if len(sys.argv) > 2 and sys.argv[1] == '--image':
        # --image <version> [chip] <out.bin>: a fake image for ZIGMon's firmware repository
        a = sys.argv[2:]
        img = fake_image(a[0], a[1] if len(a) > 2 else 'esp32s3')
        with open(a[-1], 'wb') as f:
            f.write(img)
        print('%s: %d bytes, sha256 %s, %s' % (a[-1], len(img), hashlib.sha256(img).hexdigest(), find_marker(img)))
        sys.exit(0)
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 20361
    gw = FakeGateway(port, host=sys.argv[2] if len(sys.argv) > 2 else '127.0.0.1').start()
    print('fake ESP32 gateway on https://127.0.0.1:%d' % port)
    print('fingerprint', gw.fingerprint)
    print('code', gw.new_code(), flush=True)
    try:
        while True:
            line = sys.stdin.readline()
            if not line:
                time.sleep(3600)
                continue
            if line.strip() == 'code':
                print('code', gw.new_code(), flush=True)
    except KeyboardInterrupt:
        gw.close()
