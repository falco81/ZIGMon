#!/usr/bin/env python3
"""A fake ZIGMon ESP32 Gateway (esp32/PROTOCOL.md, protocol v1), for the tests and the screenshots.

    python3 test/mockesp.py 20361            # prints the fingerprint and a pairing code
    python3 test/mockesp.py 20361 --fw110    # firmware 1.1.0: the module switch, blesense, blepresence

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

(Firmware 1.0.3, PROTOCOL.md section 10) firmware updates and remote configuration:
GET /firmware, POST /firmware/begin, /chunk?offset=N (raw bytes), /finish (the SHA-256 and the
ZGWFW1 marker checked, then a reboot into the new version: stop, a pause, start), /abort,
/rollback, /offer; GET/POST /config (sections net, time, led, yeelock, system, validated field by
field, a network change tried for 60 s), POST /system (reboot, ntp_sync, factory_reset with the
gateway id), POST /password (set, or generate: answered once), GET /log. What the tests turn:
gw_id and fw (another gateway, another version), fw_fail ('begin', 'finish' - the SHA-256 is
found wrong - or 'chunk'), fw_rollback (the new image does not start: it comes back with the old
one), fw_reboot_s (how long it is away), fw_request_install(version) (Install pressed on its own
page: the request in its firmware state and a fw_request event), offers (every offer received),
chunks (the offsets received), web_password (what it was set to, for the tests only),
factory_reset_done, config (the values "in NVS").

(Firmware 1.1.0, PROTOCOL.md section 11) the ir and rf433 modules, off by default: describe lists
them with "enabled": false and no entities; ir=True / rf433=True, or POST /config {"section":"ir",
"values":{"enabled":true}}, switch them on ("added" events): ir.living (climate), ir.tv_power and
ir.tv_mute (buttons); rf433.lamp (switch), rf433.gate (button), rf433.pir (binary_sensor); their
collections are "objects" fields (11.5). Commands
answer 202, then busy and result events; irrf_sent records them. ir_receive() and rf_receive() fake
a received code (ir_received / rf_received events; the PIR's code turns rf433.pir true for 5 s).

(Firmware 1.1.0, PROTOCOL.md 11) Firmware110, the firmware's own fake of the module switch (`enabled`
first in each module's section, in describe with an off module's entities []) and of blesense and
blepresence (their sensors and tags as "objects" fields, 11.5.3); test/mockesp_modules.py is ZIGMon's
fake of the four new modules.

Also (from the firmware's side): fake_image() builds an image exactly as the firmware checks it
(magic 0xE9, the header's chip id, esp_app_desc_t's magic at byte 32, the marker - by default
across the first 16 KB chunk boundary), find_marker() / image_problem() / version_tuple() read it
back as the firmware does, and

    python3 test/mockesp.py --image 1.0.4 [esp32s3] out.bin     # a fake image for a firmware repository
"""
import socket
import base64
import collections
import hashlib
import hmac
import io
import json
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
FW = '1.0.1'
LED_MODES = ['off', 'status', 'manual']
# (ZIGMon 5.90) the audio module's entities (esp32 PROTOCOL.md 24)
AUDIO_ENTITIES = [
    {'id': 'audio.state', 'module': 'audio', 'type': 'text', 'name': 'Audio state', 'actions': [], 'attrs': [], 'confirm': []},
    {'id': 'audio.volume', 'module': 'audio', 'type': 'number', 'name': 'Audio volume', 'actions': ['set'], 'attrs': [],
     'min': 0, 'max': 100, 'confirm': []},
    {'id': 'audio.playing', 'module': 'audio', 'type': 'binary_sensor', 'name': 'Playing', 'actions': [], 'attrs': [],
     'confirm': []},
    {'id': 'audio.capturing', 'module': 'audio', 'type': 'binary_sensor', 'name': 'Capturing', 'actions': [], 'attrs': [],
     'confirm': []},
    {'id': 'audio.stop', 'module': 'audio', 'type': 'button', 'name': 'Stop the sound', 'actions': ['press'], 'attrs': [],
     'confirm': []}]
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


def fw_image(version='1.0.3', chip='esp32s3', size=40000, build=1764400000, magic=0xE9, marker=True, chip_id=None,
             board=None):
    """A fake gateway firmware: the ESP app-image header (magic, chip id), filler, the ZGWFW1 marker
    (with a sixth field, the board, for a board's own image - ZIGMon 5.61)."""
    ids = {'esp32': 0x0000, 'esp32s3': 0x0009, 'esp32c3': 0x0005, 'esp32c5': 0x0017}
    cid = ids.get(chip, 0x0009) if chip_id is None else chip_id
    head = bytes([magic, 4, 2, 0x20]) + b'\x00\x00\x38\x40' + b'\xee\x00\x00\x00' + bytes([cid & 0xff, cid >> 8]) \
        + b'\x00' * 10
    mark = ('ZGWFW1|%s|%s|1|%d|%s' % (version, chip, build, (board + '|') if board else '')).encode() if marker else b''
    if marker and not board:
        mark += b'\x00'                     # as in rodata: a NUL after the five fields
    body = bytes((i * 7 + 3) & 0xff for i in range(max(0, size - len(head) - len(mark) - 16)))
    img = bytearray(head + body[:len(body) // 2] + mark + body[len(body) // 2:] + b'\x00' * 16)
    if magic == 0xE9 and len(img) > 36 + len(mark):
        img[32:36] = APP_DESC_MAGIC        # esp_app_desc_t's magic, as every app image has it (PROTOCOL.md 10.4.3)
    return bytes(img)


def fw_board(data):
    """The board of an image's marker (its sixth field), or None for none (the generic board)."""
    import re
    m = re.search(rb'ZGWFW1\|[^|]+\|[^|]+\|[^|]+\|[^|]+\|([a-z][a-z0-9-]{2,15})\|', data or b'')
    return m.group(1).decode() if m else None


def fw_marker(data):
    """(version, chip) of the marker in an image, or None."""
    import re
    m = re.search(rb'ZGWFW1\|([^|]+)\|([^|]+)\|([^|]+)\|([^|]+)\|', data or b'')
    return (m.group(1).decode(), m.group(2).decode()) if m else None


def vkey(v):
    try:
        return tuple(int(x) for x in str(v).split('.'))
    except ValueError:
        return (0,)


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
    def __init__(self, port, host='127.0.0.1', name='Hall gateway', led=True, gw_id=GW_ID, fw=None, model='esp32s3',
                 ir=False, rf433=False, board=None, audio=None, pscreens=None):
        self.port, self.host, self.name = port, host, name
        self.gw_id, self.model = gw_id, model
        # (ZIGMon 5.61) a board profile ('slzb-06mg26u'): said in hello and GET /firmware, and an image
        # for another board refused at finish, as the firmware does; None = a gateway from before (generic)
        self.board = board
        # (ZIGMon 5.92, esp32 PROTOCOL.md 25) an M5Stack Core2's deck: what ZIGMon pushed
        self.deck_layouts = []           # every POST m/deck/layout: its body
        self.deck_states = []            # every POST m/deck/state: its body
        # (esp32 PROTOCOL.md 25.4, firmware 1.15.5) each tile's picture: assembled from its pieces as the firmware does
        self.deck_image_calls = []       # every POST m/deck/image: its body
        self.deck_images = {}            # (page, tile) -> {'id', 'img', 'w', 'h', 'px': bytes of RGB565 LE}
        self.deck_coming = {}            # (page, tile) -> the picture being put together
        self.ps_screens = []             # (PROTOCOL.md 26) every POST m/pirateaudio/screens: its body (a Pi)
        self.ps_values = []              # ... every POST m/pirateaudio/values
        # (PROTOCOL.md 26.3) a Core2 whose firmware draws ZIGMon's screens: hello's "pscreens" ({w, h, module, touch});
        # it takes them at POST m/screen/screens and m/screen/values (into ps_screens / ps_values as the Pi's)
        self.pscreens = pscreens
        self.fw = fw or ('1.1.0' if ir or rf433 else FW if led else '1.0.0')
        self.booted_at = None             # set by a restart of its own: hello's uptime counts from it
        # (esp32 deck 1.4.0, screen 1.5.0) a microSD card's cache: hello's "cache" ({deck, screens}: the revisions it
        # brought back after a restart), the deck status' img.held ([page, tile, sha, w, h]); the tests set them
        self.cache = None
        self.deck_held = []
        self.hello_boot = False           # hello's "boot" (the real firmware always says it; off for the older tests)
        # (firmware 1.0.3) the OTA writer, the offer, a request; what the tests turn
        self.fw_other = None              # {'version', 'build', 'valid'}: the other partition
        self.fw_partition = 'ota_0'
        self.fw_job = None                # {'size', 'sha256', 'version', 'buf', 'downgrade'}
        self.fw_state = 'idle'
        self.fw_fail = None
        self.fw_drop = {}         # (5.82.0) offset -> 'before' (dropped unread) or 'after' (kept, then dropped): once each;
                                  # (5.85.0) or ('before', n): n times in a row
        self.fw_rollback = False
        self.fw_reboot_s = 0.4
        self.fw_request = None
        self.offers = []
        self.chunks = []
        self.ble_busy = False
        self.web_password = None
        self.factory_reset_done = False
        self.reboots = 0
        self.config = {'net': {'dhcp': True, 'ip': '', 'mask': '255.255.255.0', 'gateway': '', 'dns1': '', 'dns2': '',
                               'tx_power': 19.5, 'power_save': False, 'ssid': 'HomeNet', 'wifi_password': 'hunter22ab'},
                       'time': {'ntp': ['pool.ntp.org'], 'tz': 'CET-1CEST,M3.5.0,M10.5.0/3', 'interval_h': 6,
                                'clock': '24h'},
                       'led': {'pin': 48, 'mode': 'off', 'brightness': 32, 'color': 'white'},
                       'yeelock': {'scan_s': 4, 'battery_h': 12},
                       'system': {'name': name, 'hostname': 'zigmon-gw-' + gw_id[-6:], 'log_level': 'info'}}
        self.config_posts = []
        self.log_lines = ['I (1200) net: connected to HomeNet, 192.168.1.40', 'I (1500) ntp: synced from pool.ntp.org',
                          'I (2100) https: listening on 443', 'W (5000) yeelock: Front drawer: rssi -88',
                          'I (6000) net: dns test 1.1.1.1 ok 12 ms']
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
        self.open_socks = set()          # (ZIGMon 5.95.4) the connections open now: stop() closes them
        self.conns = 0                   # (ZIGMon 5.85.0) TLS connections it was opened, for the kept-connection tests
        self.answers = 0
        self.close_quiet_every = 0       # (5.85.0) every n-th answer, the connection closed after it without a word
                                         # (as the real server's LRU purge for a browser's session)
        self.boot = secrets.token_hex(4)
        self.seq = 0
        self.events = []
        self.bad_sig = False
        self.replay = False
        self.last_answer = None
        self.fail_next = set()           # actions that fail once
        self.server = None
        self.clock_set = False
        # (PROTOCOL.md 15) its address: hello says its hostname and whether it announces itself; move() takes it to
        # another port (or address), start(new_cert=True) gives it another certificate, hello_id another id
        self.say_hostname = True
        self.announce = False
        self.hello_id = None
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
        self.locks_off = {}              # (PROTOCOL.md 5.4) entity id -> (its entity, its state) while switched off: lock_switch()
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
        self._irrf_init(ir, rf433)
        self._audio_init(audio)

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

            def setup(self):
                with gw.lock:
                    gw.conns += 1
                    gw.open_socks.add(self.request)   # (ZIGMon 5.95.4) closed by stop(), as a power-off would
                BaseHTTPRequestHandler.setup(self)

            def finish(self):
                try:
                    BaseHTTPRequestHandler.finish(self)
                finally:
                    with gw.lock:
                        gw.open_socks.discard(self.request)

            def log_message(self, *a):
                pass

            # (ZIGMon 5.85.0) the subclasses swap rfile for the body they read (io.BytesIO); on a kept connection
            # the next request must be read from the socket again, so it is put back after every request
            def do_GET(self):
                rf = self.rfile
                try:
                    gw.handle(self, 'GET')
                finally:
                    self.rfile = rf

            def do_POST(self):
                rf = self.rfile
                try:
                    gw.handle(self, 'POST')
                finally:
                    self.rfile = rf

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

    def move(self, port, host=None, new_cert=False):
        """(PROTOCOL.md 15) its address changed: it answers at another port (or address) from now on."""
        self.stop()
        self.port = port
        if host:
            self.host = host
        return self.start(new_cert=new_cert)

    def notice(self, ip, port=443, why='changed', ts=None, nonce=None, key=None, gw_id=None):
        """(PROTOCOL.md 15) the "my address changed" notice as the firmware sends it: (headers, body bytes)."""
        gid = gw_id or self.gw_id
        body = ('{"v":1,"id":"%s","ip":"%s","port":%d,"hostname":"%s","net":"wifi","fw":"%s","boot":"%s","why":"%s"}'
                % (gid, ip, port, self.config['system']['hostname'], self.fw, self.boot, why)).encode()
        ts = str(int(time.time()) if ts is None else ts)
        nonce = nonce or secrets.token_hex(16)
        k = key if key is not None else self.key
        sig = hmac.new(k, ('zigmon-gw-announce-v1\n%s\n%s\n%s\n%s' % (gid, ts, nonce, sha(body))).encode(),
                       hashlib.sha256).hexdigest()
        return {'X-Gw-Id': gid, 'X-Gw-Ts': ts, 'X-Gw-Nonce': nonce, 'X-Gw-Sig': sig}, body

    def stop(self):
        srv, self.server = self.server, None
        if srv is not None:
            srv.shutdown()
            srv.server_close()
        # (ZIGMon 5.95.4) the connections a client keeps go too: a gateway switched off answers none of them
        with self.lock:
            socks = list(self.open_socks)
            self.open_socks.clear()
        for so in socks:
            try:
                so.shutdown(socket.SHUT_RDWR)
            except Exception:                                # noqa: BLE001
                pass
            try:
                so.close()
            except Exception:                                # noqa: BLE001
                pass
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

    def lock_switch(self, eid, on):
        """(esp32 PROTOCOL.md 5.4) A lock switched off (or on) on the gateway's own page, as the firmware does it: off -
        not described any more, only its id under its module's "off", no state, a command to it 404, a "removed" event;
        on - described again as it was, an "added" event."""
        with self.cond:
            if on and eid in self.locks_off:
                ent, st = self.locks_off.pop(eid)
                self.entities.append(ent)
                self.states[eid] = st
            elif not on and eid not in self.locks_off:
                ent = next(e for e in self.entities if e['id'] == eid)
                self.entities.remove(ent)
                self.locks_off[eid] = (ent, self.states.pop(eid))
            else:
                return
            self.seq += 1
            self.events.append({'seq': self.seq, 'entity': eid, 'what': 'added' if on else 'removed',
                                'state': json.loads(json.dumps(self.states[eid])) if on else None})
            self.events = self.events[-100:]
            self.cond.notify_all()

    def push(self, entity, what='', **changes):
        with self.cond:
            st = self.states[entity]
            st.update(changes)
            self.seq += 1
            self.events.append({'seq': self.seq, 'entity': entity, 'state': json.loads(json.dumps(st)), 'what': what})
            self.events = self.events[-100:]
            self.cond.notify_all()

    # -- (firmware 1.1.0, PROTOCOL.md 11) the ir and rf433 modules: off by default; ir=True / rf433=True
    # (or a /config change of "enabled") switch them on, with a climate unit and two buttons (ir), and a
    # switch, a button and a binary_sensor (rf433). ir_receive() / rf_receive() fake a received code.
    IRRF_NAMES = {'ir': 'Infrared', 'rf433': '433 MHz'}

    def _irrf_mine(self):
        # ZIGMon's fake of the 1.1.0 modules (test/mockesp_modules.py, a subclass) brings its own
        # ir and rf433: these stay out of its way.
        return not hasattr(self, 'mod_sections')

    def _irrf_init(self, ir, rf433):
        self.irrf_on = {'ir': False, 'rf433': False}
        self.config['ir'] = {'enabled': False, 'send_pin': 4, 'recv_pin': 5, 'carrier': 38, 'report': False,
                             'ac_units': [{'id': 'living', 'name': 'Living room', 'brand': 'GREE', 'model': 1, 'min': 16, 'max': 30}],
                             'buttons': [{'id': 'tv_power', 'name': 'TV power', 'remote': 'Living room TV', 'code': 'NEC:32:0x20DF10EF'},
                                         {'id': 'tv_mute', 'name': 'TV mute', 'remote': 'Living room TV', 'code': 'NEC:32:0x20DF906F'}]}
        self.config['rf433'] = {'enabled': False, 'radio': 'cc1101', 'sck': 12, 'miso': 13, 'mosi': 11, 'csn': 10,
                                'gdo0': 6, 'gdo2': -1, 'tx_pin': -1, 'rx_pin': -1, 'freq_khz': 433920, 'repeat': 10,
                                'report': True,
                                'codes': [{'id': 'lamp', 'name': 'Floor lamp', 'kind': 'switch', 'code': '1:24:5393:350 / 1:24:5396:350', 'hold_s': 0},
                                          {'id': 'gate', 'name': 'Garden gate', 'kind': 'button', 'code': '1:24:13982985:320', 'hold_s': 0},
                                          {'id': 'pir', 'name': 'Hall PIR', 'kind': 'sensor', 'code': '1:24:9001234:350', 'hold_s': 5}]}
        self.irrf_hold = {}             # binary_sensor -> until (time.time())
        self.irrf_sent = []             # (entity, action, args) of every command, for the tests
        for mod, on in (('ir', ir), ('rf433', rf433)):
            if on:
                self.config[mod]['enabled'] = True
                self._irrf_switch(mod, True, announce=False)

    def _irrf_entities(self, mod):
        if mod == 'ir':
            return [
                {'id': 'ir.living', 'module': 'ir', 'type': 'climate', 'name': 'Living room', 'actions': ['set', 'on', 'off', 'resend'],
                 'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'select', 'options': ['off', 'cool', 'heat', 'dry', 'fan', 'auto']},
                           {'key': 'target', 'label': 'Target', 'type': 'number', 'unit': '°C', 'min': 16, 'max': 30, 'step': 1},
                           {'key': 'fan', 'label': 'Fan', 'type': 'select', 'options': ['auto', 'low', 'medium', 'high']},
                           {'key': 'swing', 'label': 'Swing', 'type': 'select', 'options': ['off', 'on']}],
                 'confirm': [], 'protocol': 'GREE', 'model': 1},
                {'id': 'ir.tv_power', 'module': 'ir', 'type': 'button', 'name': 'TV power', 'actions': ['press'],
                 'attrs': [{'key': 'remote', 'label': 'Remote', 'type': 'string'}], 'confirm': [], 'group': 'Living room TV'},
                {'id': 'ir.tv_mute', 'module': 'ir', 'type': 'button', 'name': 'TV mute', 'actions': ['press'],
                 'attrs': [{'key': 'remote', 'label': 'Remote', 'type': 'string'}], 'confirm': [], 'group': 'Living room TV'}]
        return [
            {'id': 'rf433.lamp', 'module': 'rf433', 'type': 'switch', 'name': 'Floor lamp', 'actions': ['on', 'off'],
             'attrs': [{'key': 'code', 'label': 'Code', 'type': 'string'}, {'key': 'assumed', 'label': 'Assumed', 'type': 'bool'}], 'confirm': []},
            {'id': 'rf433.gate', 'module': 'rf433', 'type': 'button', 'name': 'Garden gate', 'actions': ['press'],
             'attrs': [{'key': 'code', 'label': 'Code', 'type': 'string'}], 'confirm': []},
            {'id': 'rf433.pir', 'module': 'rf433', 'type': 'binary_sensor', 'name': 'Hall PIR', 'actions': [],
             'attrs': [{'key': 'code', 'label': 'Code', 'type': 'string'}, {'key': 'last_seen', 'label': 'Last seen', 'type': 'number'},
                       {'key': 'hold', 'label': 'Hold', 'type': 'number', 'unit': 's'}], 'confirm': []}]

    def _irrf_initial_state(self, eid):
        if eid == 'ir.living':
            return {'available': True, 'value': 'off', 'busy': False, 'last': None,
                    'attrs': {'mode': 'off', 'target': 24, 'fan': 'auto', 'swing': 'off', 'power': False, 'last_mode': 'cool'}}
        if eid.startswith('ir.'):
            return {'available': True, 'value': None, 'busy': False, 'last': None, 'attrs': {'remote': 'Living room TV'}}
        if eid == 'rf433.lamp':
            return {'available': True, 'value': 'off', 'busy': False, 'last': None, 'attrs': {'code': '1:24:5393:350', 'assumed': True}}
        if eid == 'rf433.pir':
            return {'available': True, 'value': False, 'busy': False, 'last': None, 'attrs': {'code': '1:24:9001234:350', 'last_seen': 0, 'hold': 5}}
        return {'available': True, 'value': None, 'busy': False, 'last': None, 'attrs': {'code': '1:24:13982985:320'}}

    def _irrf_switch(self, mod, on, announce=True):
        """A module switched on (its entities appear, 'added') or off (they go, 'removed'): at once."""
        with self.cond:
            if self.irrf_on[mod] == on:
                return
            self.irrf_on[mod] = on
            ents = self._irrf_entities(mod)
            if on:
                self.entities += ents
                for e in ents:
                    self.states[e['id']] = self._irrf_initial_state(e['id'])
            else:
                ids = {e['id'] for e in ents}
                self.entities = [e for e in self.entities if e['id'] not in ids]
            if announce:
                for e in ents:
                    self.seq += 1
                    self.events.append({'seq': self.seq, 'entity': e['id'], 'state': json.loads(json.dumps(self.states[e['id']])) if on else None,
                                        'what': 'added' if on else 'removed'})
                self.events = self.events[-100:]
                self.cond.notify_all()
            if not on:
                for e in ents:
                    self.states.pop(e['id'], None)

    def _irrf_describe(self, mods):
        """describe lists ir and rf433 always (firmware 1.1.0), with "enabled"; no entities while off."""
        if vkey(self.fw) < (1, 1, 0) or not self._irrf_mine():
            return
        for mod in ('ir', 'rf433'):
            m = mods.setdefault(mod, {'id': mod, 'name': self.IRRF_NAMES[mod], 'version': '1.0.0', 'entities': []})
            m['name'] = self.IRRF_NAMES[mod]
            m['enabled'] = self.irrf_on[mod]
            m['description'] = {'ir': 'Air conditioners and remotes: sends and learns IR codes',
                                'rf433': 'Remote sockets, doorbells and sensors on 433 MHz: sends and learns codes'}[mod]

    def _irrf_sections(self):
        if vkey(self.fw) < (1, 1, 0) or not self._irrf_mine():
            return []
        c = self.config
        pin = lambda k, l, v: {'key': k, 'label': l, 'type': 'number', 'value': v, 'min': -1, 'max': 48}
        ir = [{'key': 'enabled', 'label': 'Enabled', 'type': 'bool', 'value': c['ir']['enabled']},
              pin('send_pin', 'Send GPIO', c['ir']['send_pin']), pin('recv_pin', 'Receive GPIO', c['ir']['recv_pin']),
              {'key': 'carrier', 'label': 'Carrier', 'type': 'number', 'value': c['ir']['carrier'], 'min': 30, 'max': 56, 'unit': 'kHz'},
              {'key': 'report', 'label': 'Report received codes', 'type': 'bool', 'value': c['ir']['report']},
              {'key': 'ac_units', 'label': 'AC units', 'type': 'objects', 'item_label': 'AC unit', 'max_items': 6, 'can_add': True,
               'item_fields': [{'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True},
                               {'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                               {'key': 'brand', 'label': 'Brand / protocol', 'type': 'select',
                                'options': [{'value': b, 'label': b.replace('_', ' ')} for b in ('DAIKIN', 'GREE', 'MIDEA', 'MITSUBISHI_AC', 'PANASONIC_AC')]},
                               {'key': 'model', 'label': 'Model', 'type': 'number', 'min': -1, 'max': 99, 'default': -1},
                               {'key': 'min', 'label': 'Min', 'type': 'number', 'min': 10, 'max': 30, 'default': 16, 'unit': '°C'},
                               {'key': 'max', 'label': 'Max', 'type': 'number', 'min': 16, 'max': 35, 'default': 30, 'unit': '°C'}],
               'value': c['ir']['ac_units']},
              {'key': 'buttons', 'label': 'Learned buttons', 'type': 'objects', 'item_label': 'button', 'max_items': 40, 'can_add': False,
               'item_fields': [{'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True},
                               {'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                               {'key': 'remote', 'label': 'Remote', 'type': 'text', 'max_len': 24},
                               {'key': 'code', 'label': 'Code', 'type': 'text', 'readonly': True}],
               'value': c['ir']['buttons']}]
        r = c['rf433']
        rf = [{'key': 'enabled', 'label': 'Enabled', 'type': 'bool', 'value': r['enabled']},
              {'key': 'radio', 'label': 'Radio', 'type': 'select', 'value': r['radio'],
               'options': [{'value': 'cc1101', 'label': 'CC1101 (SPI)'}, {'value': 'ook', 'label': 'Plain OOK pair'}]}] \
            + [pin(k, k.upper(), r[k]) for k in ('sck', 'miso', 'mosi', 'csn', 'gdo0', 'gdo2', 'tx_pin', 'rx_pin')] \
            + [{'key': 'freq_khz', 'label': 'Frequency', 'type': 'number', 'value': r['freq_khz'], 'min': 300000, 'max': 928000, 'unit': 'kHz'},
               {'key': 'repeat', 'label': 'Repeats per send', 'type': 'number', 'value': r['repeat'], 'min': 1, 'max': 30},
               {'key': 'report', 'label': 'Report received codes', 'type': 'bool', 'value': r['report']},
               {'key': 'codes', 'label': 'Learned codes', 'type': 'objects', 'item_label': 'code', 'max_items': 32, 'can_add': False,
                'item_fields': [{'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True},
                                {'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                                {'key': 'kind', 'label': 'Kind', 'type': 'select', 'readonly': True,
                                 'options': [{'value': 'button', 'label': 'Button'}, {'value': 'switch', 'label': 'Switch (on/off pair)'},
                                             {'value': 'sensor', 'label': 'Sensor'}]},
                                {'key': 'code', 'label': 'Code', 'type': 'text', 'readonly': True},
                                {'key': 'hold_s', 'label': 'Hold', 'type': 'number', 'min': 0, 'max': 3600, 'unit': 's'}],
                'value': r['codes']}]
        return [{'id': 'ir', 'title': 'Infrared', 'fields': ir}, {'id': 'rf433', 'title': '433 MHz', 'fields': rf}]

    def _irrf_config_applied(self, sid):
        if sid in ('ir', 'rf433') and self._irrf_mine():
            self._irrf_switch(sid, bool(self.config[sid]['enabled']))

    def irrf_command(self, ent, action, args):
        """(status, answer) of a command to ir.* / rf433.*: 202, then busy and the result as events."""
        eid, st = ent['id'], self.states[ent['id']]
        args = args if isinstance(args, dict) else {}
        if ent['type'] == 'climate':
            a = dict(st['attrs'])
            if action in ('on', 'off'):
                a['power'] = action == 'on'
            elif action == 'set':
                vals = args.get('values') if isinstance(args.get('values'), dict) else {args.get('attr'): args.get('value')}
                for k, v in vals.items():
                    if k == 'mode' and v in ('off', 'cool', 'heat', 'dry', 'fan', 'auto'):
                        if v == 'off':
                            a['power'] = False
                        else:
                            a['power'], a['last_mode'] = True, v
                    elif k == 'target' and isinstance(v, (int, float)) and not isinstance(v, bool) and 16 <= v <= 30:
                        a['target'] = int(round(v))
                    elif k == 'fan' and v in ('auto', 'low', 'medium', 'high'):
                        a['fan'] = v
                    elif k == 'swing' and v in ('off', 'on'):
                        a['swing'] = v
                    else:
                        return 400, {'ok': False, 'error': '%s: not a valid value' % k}
            a['mode'] = a['last_mode'] if a['power'] else 'off'
            value = a['mode']
        elif ent['type'] == 'switch':
            a, value = dict(st['attrs']), action
        else:
            a, value = dict(st['attrs']), st.get('value')
        job = secrets.token_hex(4)
        self.irrf_sent.append((eid, action, args))

        def run():
            self.push(eid, 'busy', busy=True)
            time.sleep(0.1)
            msg = 'sent' if ent['type'] != 'climate' else 'sent: %s %d°C, fan %s' % (a['mode'], a['target'], a['fan'])
            self.push(eid, 'result', busy=False, value=value, attrs=a,
                      last={'action': action, 'ok': True, 'at': int(time.time()), 'msg': msg})
        threading.Thread(target=run, daemon=True).start()
        return 202, {'ok': True, 'job': job}

    def push_gateway(self, what, data):
        """An event without an entity and a state (ir_received, rf_received: PROTOCOL.md 11.5): data's
        keys (module, code, button/sensor) beside seq, what and at."""
        with self.cond:
            self.seq += 1
            self.events.append(dict({'seq': self.seq, 'what': what, 'at': int(time.time())}, **data))
            self.events = self.events[-100:]
            self.cond.notify_all()

    def ir_receive(self, protocol='NEC', value='0x20DF10EF', bits=32):
        data = {'module': 'ir', 'code': {'protocol': protocol, 'bits': bits, 'value': value}}
        if protocol == 'NEC' and value.upper() == '0X20DF10EF':
            data['code']['name'] = 'TV power'
            data['button'] = 'ir.tv_power'
        self.push_gateway('ir_received', data)

    def rf_receive(self, code='1:24:9001234:350'):
        """A 433 MHz code: the PIR's turns rf433.pir true for its hold (5 s), the lamp's pair moves its assumed state."""
        p, b, v, u = (code.split(':') + ['350'])[:4]
        data = {'module': 'rf433', 'code': {'protocol': p, 'bits': int(b), 'value': v, 'pulse': int(u)}}
        if self.irrf_on['rf433']:
            if v == '9001234':
                data['code']['name'] = 'Hall PIR'
                data['sensor'] = 'rf433.pir'
                self.push('rf433.pir', 'state', value=True, attrs=dict(self.states['rf433.pir']['attrs'], last_seen=int(time.time())))
                until = time.time() + 5
                self.irrf_hold['rf433.pir'] = until
                threading.Timer(5.0, lambda: self.irrf_hold.get('rf433.pir') == until and 'rf433.pir' in self.states
                                and self.push('rf433.pir', 'state', value=False)).start()
            elif v in ('5393', '5396'):
                data['code']['name'] = 'Floor lamp'
                data.update({'switch': 'rf433.lamp', 'switched': 'on' if v == '5393' else 'off'})
                self.push('rf433.lamp', 'state', value=data['switched'])
        self.push_gateway('rf_received', data)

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
    # -- (ZIGMon 5.90, esp32 PROTOCOL.md 24) the audio module: 'bt' (Bluetooth Classic: a speaker paired, a TV
    # that pairs to it) or 'i2s' (an amplifier and a microphone wired) --
    def _audio_init(self, audio):
        self.audio = audio
        self.audio_plays = []            # every POST play: its body
        self.audio_stops = []            # every POST stop
        self.audio_volumes = []
        self.audio_captures = []         # every POST capture: its body
        self.audio_capture_stops = 0
        self.audio_paired = [{'mac': '11:22:33:44:55:66', 'name': 'Fake BT speaker'}] if audio == 'bt' else []
        self.audio_scan = {'running': False, 'found': []}
        self.audio_peer = {'mac': '11:22:33:44:55:66', 'name': 'Fake BT speaker', 'rssi': -58} if audio == 'bt' else None
        self.audio_state = {'role': 'speaker' if audio in ('bt', 'pi') else 'both', 'state': 'connected' if audio == 'bt'
                            else 'idle', 'volume': 60, 'playing': None, 'queue': [], 'capturing': None, 'last_error': ''}
        self.audio_deaf = False          # (5.93.2) plays are taken but nothing plays (a speaker that went away)
        # (esp32 audio 1.3.0) a Core2's microSD card: its files, their rev, where recordings go; every sd_files asked
        self.sd_rev, self.sd_record_to, self.sd_lists = 1, 'zigmon', 0
        self.sd_files = [{'path': '/sounds/doorbell.wav', 'name': 'doorbell.wav', 'dir': 'sounds', 'size': 88244, 'ms': 2000,
                          'mtime': 1798600000, 'kind': 'wav'},
                         {'path': '/rec/rec-20261230-174502.wav', 'name': 'rec-20261230-174502.wav', 'dir': 'rec', 'size': 960044,
                          'ms': 30000, 'mtime': 1798651502, 'kind': 'wav'}] if audio == 'core2' else []
        # (esp32 sdcard 1.1.0, PROTOCOL.md 29) the card as the file manager sees it: every folder, real bytes; the calls kept
        self.sd_fs, self.sd_calls, self.sd_fmt_at, self.sd_parts = self.sd_seed() if audio == 'core2' else {}, [], 0.0, {}
        if audio == 'pi':                # (5.93.2) the Raspberry Pi: BlueZ, a Bluetooth speaker as its output
            self.audio_peer = {'mac': 'AA:BB:CC:11:22:33', 'name': 'Fake Pi speaker', 'rssi': None, 'connected': True}
            self.audio_state.update({'output': 'bluetooth', 'record_from': 'bluetooth', 'bt_target': 'AA:BB:CC:11:22:33'})
        if audio:
            self.states.update({e['id']: {'available': True, 'value': v, 'busy': False, 'attrs': {}, 'last': None}
                                for e, v in zip(AUDIO_ENTITIES, ['idle', 60, False, False, None])})

    @staticmethod
    def sd_wav(seconds=1.0, rate=16000):
        import math
        n = int(seconds * rate)
        pcm = b''.join(int(8000 * math.sin(2 * math.pi * 440 * i / rate)).to_bytes(2, 'little', signed=True) for i in range(n))
        head = b'RIFF' + (36 + len(pcm)).to_bytes(4, 'little') + b'WAVEfmt ' + (16).to_bytes(4, 'little') + \
            (1).to_bytes(2, 'little') + (1).to_bytes(2, 'little') + rate.to_bytes(4, 'little') + (rate * 2).to_bytes(4, 'little') + \
            (2).to_bytes(2, 'little') + (16).to_bytes(2, 'little') + b'data' + len(pcm).to_bytes(4, 'little')
        return head + pcm

    def sd_seed(self):
        t = 1798600000
        fs = {p: {'dir': True, 'mtime': t} for p in ('/', '/sounds', '/rec', '/zigmon', '/photos')}
        fs['/sounds/doorbell.wav'] = {'dir': False, 'mtime': t, 'data': self.sd_wav(0.5)}
        fs['/rec/rec-20261230-174502.wav'] = {'dir': False, 'mtime': 1798651502, 'data': self.sd_wav(1.5)}
        fs['/zigmon/deck.bin'] = {'dir': False, 'mtime': t, 'data': bytes(range(256)) * 4}
        fs['/notes.txt'] = {'dir': False, 'mtime': t, 'data': b'made up notes\n'}
        return fs

    def sdcard_handle(self, method, what, url, raw, body):
        """(esp32 sdcard 1.1.0, PROTOCOL.md 29) /zigmon/v1/sdcard[/list|/mkdir|/rename|/delete|/format|/read|/upload]."""
        sub = what[len('sdcard'):]
        fs = self.sd_fs
        with self.lock:
            self.sd_calls.append([method, sub, dict(body) if sub != '/upload' else {'n': len(raw), 'q': url.query}])
            if sub == '' and method == 'GET':
                fmt = self.sd_fmt_at and time.time() - self.sd_fmt_at < 1.5
                used = sum(len(v['data']) for v in fs.values() if not v['dir'])
                card = {'slot': True, 'present': True, 'mounted': not fmt, 'rev': len(self.sd_calls), 'fs_ok': 'FAT32'}
                if fmt:
                    card['busy'] = 'formatting'
                else:
                    card.update(type='SDHC/SDXC', fs='FAT32', size=15931539456, total=15923150848, free=15923150848 - used)
                lay = {'table': 'mbr', 'sectors': 31116288, 'parts': [{'type': 12, 'name': 'FAT32', 'boot': False, 'start': 8192, 'sectors': 31108096}],
                       'label': 'CORE2', 'serial': '1A2B-3C4D', 'cluster': 32768}
                if self.sd_fmt_at:
                    lay['format'] = {'phase': 'fat', 'words': 'Writing the file allocation table', 'pct': 40, 'elapsed_ms': 500} if fmt else \
                        {'phase': 'done', 'words': 'Done', 'pct': 100, 'elapsed_ms': 1500, 'error': ''}
                return 200, {'ok': True, 'card': card, 'layout': lay, 'upload_max': 16384, 'read_max': 12288}
            if method != 'POST':
                return 405, {'ok': False, 'error': 'POST'}
            if sub == '/format':
                if body.get('confirm') != 'FORMAT':
                    return 400, {'ok': False, 'error': 'confirm: type FORMAT'}
                self.sd_fmt_at = time.time()
                self.sd_fs = {p: {'dir': True, 'mtime': int(time.time())} for p in ('/', '/sounds', '/rec')}
                return 200, {'ok': True, 'busy': 'formatting'}
            if sub == '/upload':
                q = parse_qs(url.query)
                path = (q.get('path') or [''])[0]
                off, total = int((q.get('offset') or ['0'])[0]), int((q.get('total') or ['0'])[0])
                if not path.startswith('/') or '..' in path.split('/') or len(raw) > 16384:
                    return 400, {'ok': False, 'error': 'path, a piece of 16 KB at most'}
                part = self.sd_parts.get(path)
                if off == 0:
                    if path in fs and (q.get('replace') or ['0'])[0] != '1':
                        return 409, {'ok': False, 'error': 'a file of that name is there already'}
                    part = self.sd_parts[path] = b''
                if part is None or len(part) != off:
                    return 409, {'ok': False, 'error': 'a piece out of order', 'have': 0 if part is None else len(part)}
                part += raw
                self.sd_parts[path] = part
                if len(part) == total:
                    fs[path] = {'dir': False, 'mtime': int(time.time()), 'data': part}
                    del self.sd_parts[path]
                    return 200, {'ok': True, 'got': total, 'done': True, 'path': path}
                return 200, {'ok': True, 'got': len(part)}
            path = body.get('path') or ''
            if not isinstance(path, str) or not path.startswith('/') or '..' in path.split('/'):
                return 400, {'ok': False, 'error': 'path'}
            if sub == '/list':
                if path not in fs or not fs[path]['dir']:
                    return 404, {'ok': False, 'error': 'no such folder on the card'}
                ents = []
                for k, v in fs.items():
                    if k != '/' and (k.rsplit('/', 1)[0] or '/') == path:
                        e = {'name': k.rsplit('/', 1)[1], 'dir': v['dir'], 'mtime': v['mtime']}
                        if not v['dir']:
                            e['size'] = len(v['data'])
                        ents.append(e)
                return 200, {'ok': True, 'path': path, 'entries': ents, 'more': False}
            if sub == '/read':
                f = fs.get(path)
                if not f or f['dir']:
                    return 404, {'ok': False, 'error': 'no such file on the card'}
                off, ln = int(body.get('offset') or 0), min(int(body.get('length') or 12288), 12288)
                piece = f['data'][off:off + ln]
                return 200, {'ok': True, 'size': len(f['data']), 'offset': off, 'length': len(piece),
                             'data': base64.b64encode(piece).decode(), 'eof': off + len(piece) >= len(f['data'])}
            if sub == '/mkdir':
                if path in fs:
                    return 409, {'ok': False, 'error': 'that folder is there already'}
                fs[path] = {'dir': True, 'mtime': int(time.time())}
                return 200, {'ok': True, 'path': path}
            if sub == '/rename':
                to = body.get('to') or ''
                if path not in fs:
                    return 404, {'ok': False, 'error': 'not on the card'}
                if to in fs:
                    return 409, {'ok': False, 'error': 'something of that name is there already'}
                for k in sorted(k for k in list(fs) if k == path or k.startswith(path + '/')):
                    fs[to + k[len(path):]] = fs.pop(k)
                return 200, {'ok': True, 'path': to}
            if sub == '/delete':
                if path not in fs:
                    return 404, {'ok': False, 'error': 'not on the card'}
                under = [k for k in fs if k.startswith(path + '/')]
                if under and not body.get('recursive'):
                    return 409, {'ok': False, 'error': 'the folder is not empty'}
                n = sum(1 for k in under + [path] if not fs[k]['dir'])
                for k in under + [path]:
                    fs.pop(k, None)
                self.sd_files = [f for f in self.sd_files if f['path'] != path]   # the audio module's list too
                self.sd_rev += 1
                return 200, {'ok': True, 'files': n, 'partial': False}
        return 404, {'ok': False, 'error': 'not found'}

    def audio_caps(self):
        bt = self.audio == 'bt'
        c = {'bt_classic': bt, 'a2dp_source': bt, 'a2dp_sink': bt, 'i2s_out': not bt, 'i2s_in': not bt,
             'psram': True, 'tls_stream': True}
        if self.audio == 'pi':
            c['bluez'] = True
        if self.audio == 'core2':          # (esp32 audio 1.3.0) the M5Stack Core2: built-in speaker, a microSD card
            c.update(bt_classic=True, a2dp_source=True, a2dp_sink=True, i2s_out=True, i2s_in=True, sd=True)
        return c

    def audio_status(self):
        with self.lock:
            s = dict(self.audio_state)
            s['caps'] = self.audio_caps()
            s['peer'] = dict(self.audio_peer) if self.audio_peer else None
            s['queue'] = list(s['queue'])
            if 'level' in s:                       # (PROTOCOL.md 24.4) the input's level is level_db
                s['level_db'] = s.pop('level')
            if self.audio == 'core2':
                s['output'] = 'builtin'
                s['sd'] = {'slot': True, 'mounted': True, 'rev': self.sd_rev, 'type': 'SDHC/SDXC', 'fs': 'FAT32',
                           'total': 31902400512, 'free': 31000000000, 'record_to': self.sd_record_to}
            return s

    def audio_handle(self, method, what, url, body):
        """status, play, stop, volume, capture, capture/stop, bt/scan, bt/pair, bt/forget, bt/paired."""
        if what == 'status' and method == 'GET':
            return 200, self.audio_status()
        if what == 'sd_delete' and method == 'POST' and self.audio == 'core2':   # (esp32 audio 1.3.0)
            with self.lock:
                p = body.get('path')
                if not any(f['path'] == p for f in self.sd_files):
                    return 404, {'ok': False, 'error': 'not on the card'}
                self.sd_files = [f for f in self.sd_files if f['path'] != p]
                self.sd_fs.pop(p, None)
                self.sd_rev += 1
                return 200, {'ok': True}
        if what == 'sd_files' and method == 'GET' and self.audio == 'core2':
            with self.lock:
                self.sd_lists += 1
                return 200, {'card': {'mounted': True, 'rev': self.sd_rev}, 'files': [dict(f) for f in self.sd_files]}
        if what == 'play' and method == 'POST':
            if not isinstance(body.get('url'), str) or not isinstance(body.get('id'), str):
                return 400, {'ok': False, 'error': 'id and url'}
            if body['url'].startswith('sd:'):      # (esp32 audio 1.3.0) a file on its own card
                if self.audio != 'core2':
                    return 400, {'ok': False, 'error': 'url: http:// or https://'}
                if not any(f['path'] == body['url'][3:] for f in self.sd_files):
                    return 404, {'ok': False, 'error': body['url'][3:] + ': not on the card'}
            p = body.get('priority', 1)
            if not isinstance(p, int) or not 0 <= p <= 3:
                return 400, {'ok': False, 'error': 'priority 0-3'}
            with self.lock:
                self.audio_plays.append(dict(body))
                if self.audio_deaf:
                    return 200, {'ok': True, 'queued_at': 0}
                now = {'id': body['id'], 'title': body.get('title') or '', 'priority': p, 'pos_ms': 0,
                       'len_ms': body.get('len_ms')}
                cur = self.audio_state['playing']
                if cur is None or p > cur['priority']:
                    self.audio_state['playing'] = now          # a higher priority preempts
                elif len(self.audio_state['queue']) < 8:
                    self.audio_state['queue'].append({'id': now['id'], 'title': now['title'], 'priority': p})
                else:
                    return 409, {'ok': False, 'error': 'the queue is full'}
                self.audio_state['state'] = 'playing'
            return 200, {'ok': True, 'queued_at': len(self.audio_state['queue'])}
        if what == 'stop' and method == 'POST':
            with self.lock:
                self.audio_stops.append(dict(body))
                self.audio_state.update({'playing': None, 'queue': [], 'state': 'connected' if self.audio == 'bt' else 'idle'})
            return 200, {'ok': True}
        if what == 'volume' and method == 'POST':
            v = body.get('volume')
            if not isinstance(v, int) or not 0 <= v <= 100:
                return 400, {'ok': False, 'error': 'volume 0-100'}
            with self.lock:
                self.audio_volumes.append(v)
                self.audio_state['volume'] = v
            return 200, {'ok': True, 'volume': v}
        if what == 'capture' and method == 'POST':
            if not isinstance(body.get('url'), str) or not isinstance(body.get('seconds'), int):
                return 400, {'ok': False, 'error': 'id, seconds, live, url'}
            with self.lock:
                self.audio_captures.append(dict(body))
                self.audio_state['capturing'] = {'id': body.get('id'), 'since': int(time.time()), 'live': bool(body.get('live'))}
                self.audio_state['state'] = 'capturing'
                if self.audio == 'core2' and self.sd_record_to == 'sd' and not body.get('live'):
                    return 200, {'ok': True, 'to': 'sd', 'file': '/rec/rec-20261230-190000.wav', 'seconds': body['seconds']}
            return 200, {'ok': True}
        if what == 'capture/stop' and method == 'POST':
            with self.lock:
                self.audio_capture_stops += 1
                self.audio_state['capturing'] = None
                self.audio_state['state'] = 'idle'
            return 200, {'ok': True}
        if what == 'bt/scan':
            if self.audio != 'bt':
                return 404, {'ok': False, 'error': 'no Bluetooth Classic on this board'}
            if method == 'POST':
                self.audio_scan = {'running': False, 'found': [
                    {'mac': '11:22:33:44:55:66', 'name': 'Fake BT speaker', 'rssi': -58, 'cod': 0x240414},
                    {'mac': 'AA:BB:CC:00:11:22', 'name': 'Fake TV', 'rssi': -71, 'cod': 0x24043c}]}
                return 200, {'ok': True, 'seconds': 10}
            return 200, dict(self.audio_scan)
        if what == 'bt/paired' and method == 'GET':
            return 200, {'paired': list(self.audio_paired)}
        if what in ('bt/pair', 'bt/forget') and method == 'POST':
            mac = str(body.get('mac') or '').upper()
            if what == 'bt/pair':
                self.audio_paired.append({'mac': mac, 'name': ''})
            else:
                self.audio_paired = [x for x in self.audio_paired if x['mac'] != mac]
            return 200, {'ok': True}
        return 404, {'ok': False, 'error': 'unknown'}

    def audio_signed(self, method, url, audio_id, seq='', pcm=b'', end=False, key=None, ts=None, nonce=None):
        """The headers a call to ZIGMon for the audio carries (PROTOCOL.md 24.5): the GET of a sound (seq empty) and each
        capture chunk. url: the address ZIGMon gave (only its path and query are signed). Also X-Gw-Path, as the relay
        hands it to the daemon."""
        key = key if key is not None else self.key
        ts = str(int(time.time()) if ts is None else ts)
        nonce = nonce or secrets.token_hex(16)
        u = urlsplit(url)
        path = (u.path or '/') + ('?' + u.query if u.query else '')
        msg = 'zigmon-gw-audio-v1\n%s\n%s\n%s\n%s\n%s\n%s\n%s\n%s\n%s' % (self.gw_id, ts, nonce, method, path, audio_id, seq,
                                                                            '1' if end else '0', sha(pcm))
        heads = {'X-Gw-Id': self.gw_id, 'X-Gw-Ts': ts, 'X-Gw-Nonce': nonce,
                 'X-Gw-Sig': hmac.new(key, msg.encode(), hashlib.sha256).hexdigest(), 'X-Gw-Path': path,
                 'X-Zigmon-Audio-Id': audio_id, 'X-Zigmon-Seq': str(seq), 'X-Zigmon-End': '1' if end else '0'}
        return heads

    def audio_chunk_request(self, url, audio_id, seq, pcm, end=False, key=None, ts=None, nonce=None):
        """The headers and body a capture chunk goes to ZIGMon with (PROTOCOL.md 24.4/24.5): (headers, body)."""
        heads = self.audio_signed('POST', url, audio_id, seq, pcm, end, key, ts, nonce)
        heads['Content-Type'] = 'audio/L16;rate=16000;channels=1'
        return heads, pcm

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
        with self.lock:
            self.answers += 1
            if self.close_quiet_every and self.answers % self.close_quiet_every == 0:
                h.close_connection = True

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
        try:
            body = json.loads(raw) if raw and what not in ('firmware/chunk', 'sdcard/upload') else {}   # a chunk is raw bytes
        except ValueError:
            return self.answer(h, 400, {'ok': False, 'error': 'bad json'}, nonce)
        if not isinstance(body, dict):
            body = {}
        if what == 'hello' and method == 'GET':
            up = 1234 if self.booted_at is None else int(time.time() - self.booted_at)
            hello = {'v': 1, 'id': self.gw_id, 'name': self.name, 'fw': self.fw, 'model': self.model,
                     'mac_tail': self.gw_id[-6:], 'time_set': True, 'uptime': up, 'rssi': -58}
            if self.led:
                hello['identify'] = True
            if vkey(self.fw) >= (1, 0, 3):
                hello['fw_update'] = True        # (PROTOCOL.md 10.4.1) the firmware's additive flags
                hello['config'] = True
                hello['fw_build'] = 1764300000
            if self.board:
                hello['board'] = self.board
                hello['net'] = 'eth'
            if self.pscreens:
                hello['pscreens'] = dict(self.pscreens)
            if self.cache:
                hello['cache'] = dict(self.cache)
            if self.hello_boot:
                hello['boot'] = self.boot
            if self.say_hostname:
                hello['hostname'] = self.config['system']['hostname']   # (PROTOCOL.md 15) additive
            if self.announce:
                hello['announce'] = True                               # (15) "Tell ZIGMon when my address changes"
            if self.hello_id is not None:
                hello['id'] = self.hello_id                            # the tests: a gateway that says another id
            return self.answer(h, 200, hello, nonce)
        if what.startswith('firmware') or what in ('config', 'system', 'password', 'log'):
            if vkey(self.fw) < (1, 0, 3):
                return self.answer(h, 404, {'ok': False, 'error': 'unknown'}, nonce)
            return self.section10(h, method, what, url, raw, body, nonce)
        if (what == 'sdcard' or what.startswith('sdcard/')) and self.audio == 'core2':   # (esp32 sdcard 1.1.0, PROTOCOL.md 29)
            st, out = self.sdcard_handle(method, what, url, raw, body)
            return self.answer(h, st, out, nonce)
        if what.startswith('m/deck/') and self.board in ('m5stack-core2', 'rpi-zero2w'):   # (5.93.5) a Pi's HAT has the deck too
            call = what[len('m/deck/'):]
            with self.lock:
                if call == 'layout' and method == 'POST':
                    self.deck_layouts.append(json.loads(json.dumps(body)))
                    self.deck_images, self.deck_coming = {}, {}     # (1.15.5) a new layout drops the pictures
                    return self.answer(h, 200, {'ok': True, 'rev': body.get('rev')}, nonce)
                if call == 'state' and method == 'POST':
                    self.deck_states.append(json.loads(json.dumps(body)))
                    return self.answer(h, 200, {'ok': True, 'updated': len(body.get('tiles') or [])}, nonce)
                if call == 'image' and method == 'POST' and vkey(self.fw) >= (1, 15, 5):
                    self.deck_image_calls.append(json.loads(json.dumps(body)))
                    st, out = self.deck_image(body)
                    return self.answer(h, st, out, nonce)
                if call == 'status':
                    last = self.deck_layouts[-1] if self.deck_layouts else None
                    return self.answer(h, 200, {'on': True, 'have': last is not None, 'rev': (last or {}).get('rev', 0),
                                                'pages': len((last or {}).get('pages') or []), 'presses': 0,
                                                'img': {'held': [list(x) for x in self.deck_held], 'sha': True}}, nonce)
            return self.answer(h, 404, {'ok': False, 'error': 'not found'}, nonce)
        if (what.startswith('m/pirateaudio/') and self.board == 'rpi-zero2w') or (
                what.startswith('m/screen/') and self.board == 'm5stack-core2' and self.pscreens):
            call = what.split('/', 2)[2]
            with self.lock:
                if call == 'screens' and method == 'POST':
                    self.ps_screens.append(json.loads(json.dumps(body)))
                    return self.answer(h, 200, {'ok': True, 'rev': body.get('rev')}, nonce)
                if call == 'values' and method == 'POST':
                    self.ps_values.append(json.loads(json.dumps(body)))
                    return self.answer(h, 200, {'ok': True, 'updated': len(body.get('widgets') or [])}, nonce)
            return self.answer(h, 404, {'ok': False, 'error': 'not found'}, nonce)
        if what.startswith('m/audio/') and self.audio:
            code, out = self.audio_handle(method, what[len('m/audio/'):], url, body)
            return self.answer(h, code, out, nonce)
        if what == 'describe' and method == 'GET':
            mods = collections.OrderedDict()
            for e in self.entities:
                m = mods.setdefault(e['module'], {'id': e['module'], 'name': {'yeelock': 'Yeelock locks', 'led': 'Status LED'}.get(
                    e['module'], e['module'].capitalize()), 'version': '1.0.0', 'entities': []})
                m['entities'].append(e)
            for eid in self.locks_off:     # (PROTOCOL.md 5.4) the locks switched off here: only their ids
                mid = eid.split('.')[0]
                mods.setdefault(mid, {'id': mid, 'name': {'yeelock': 'Yeelock locks'}.get(mid, mid.capitalize()), 'version': '1.0.0',
                                      'entities': []}).setdefault('off', []).append(eid)
            self._irrf_describe(mods)
            if self.audio:
                mods['audio'] = {'id': 'audio', 'name': 'Audio', 'version': '1.0.0', 'enabled': True,
                                 'description': 'Bluetooth Classic speaker / headphones' if self.audio == 'bt'
                                 else 'I2S amplifier and microphone', 'entities': json.loads(json.dumps(AUDIO_ENTITIES))}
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
            if ent['module'] in ('ir', 'rf433'):
                code, out = self.irrf_command(ent, action, body.get('args'))
                return self.answer(h, code, out, nonce)
            if self.states[ent['id']].get('busy'):
                return self.answer(h, 409, {'ok': False, 'error': 'busy'}, nonce)
            job = secrets.token_hex(4)
            threading.Thread(target=self.run_job, args=(ent['id'], action), daemon=True).start()
            return self.answer(h, 202, {'ok': True, 'job': job}, nonce)
        if what == 'identify' and method == 'POST' and self.led:
            secs = body.get('seconds', 10)
            most = 240 if vkey(self.fw) >= (1, 7, 3) else 120   # (firmware 1.7.3) up to 240, 0 stops it
            if not isinstance(secs, int) or isinstance(secs, bool) or not (0 if most == 240 else 1) <= secs <= most:
                return self.answer(h, 400, {'ok': False, 'error': 'seconds: 1 to %d' % most}, nonce)
            with self.cond:
                self.identified.append(secs)
                self.identify_until = time.time() + secs if secs else 0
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
        return self.answer(h, 200, {'ok': True, 'id': self.gw_id, 'name': self.name, 'fw': self.fw}, sign=False)

    # -- (firmware 1.0.3) PROTOCOL.md section 10 --
    def fw_request_install(self, version):
        """Install pressed on its own web page: the request in its state, and an event."""
        with self.cond:
            self.fw_request = {'version': version, 'at': int(time.time()), 'by': 'web'}
            self.seq += 1
            self.events.append({'seq': self.seq, 'what': 'fw_request', 'request': dict(self.fw_request),
                                'at': int(time.time())})
            self.cond.notify_all()

    def fw_reboot(self, version, rolled_back=False):
        """The reboot after a finish (or a rollback): away for fw_reboot_s, back with its new boot."""
        time.sleep(0.3)
        self.stop()
        time.sleep(self.fw_reboot_s)
        with self.cond:
            if not rolled_back:
                self.fw_other = {'version': self.fw, 'build': 1764300000, 'valid': True}
                self.fw = version
                self.fw_partition = 'ota_1' if self.fw_partition == 'ota_0' else 'ota_0'
            self.fw_state = 'idle'
            self.fw_job = None
            self.fw_request = None
            self.offers_since_boot = 0
            self.booted_at = time.time()
            self.reboots += 1
        self.reboot()
        self.start()

    def config_sections(self):
        c = self.config
        secret = lambda v: {'secret_set': bool(v), 'secret_hint': ('..' + v[-2:]) if v else ''}
        net = [{'key': 'dhcp', 'label': 'DHCP', 'type': 'bool', 'value': c['net']['dhcp']},
               {'key': 'ip', 'label': 'Address', 'type': 'ip', 'value': c['net']['ip'], 'help': 'with DHCP off'},
               {'key': 'mask', 'label': 'Mask', 'type': 'ip', 'value': c['net']['mask']},
               {'key': 'gateway', 'label': 'Gateway', 'type': 'ip', 'value': c['net']['gateway']},
               {'key': 'dns1', 'label': 'DNS 1', 'type': 'ip', 'value': c['net']['dns1']},
               {'key': 'dns2', 'label': 'DNS 2', 'type': 'ip', 'value': c['net']['dns2']},
               {'key': 'tx_power', 'label': 'TX power', 'type': 'number', 'value': c['net']['tx_power'], 'min': 2,
                'max': 19.5, 'help': 'dBm'},
               {'key': 'power_save', 'label': 'Power save', 'type': 'bool', 'value': c['net']['power_save']},
               {'key': 'ssid', 'label': 'Wi-Fi network', 'type': 'text', 'value': c['net']['ssid']},
               dict({'key': 'wifi_password', 'label': 'Wi-Fi password', 'type': 'secret'}, **secret(c['net']['wifi_password']))]
        tm = [{'key': 'ntp', 'label': 'NTP servers', 'type': 'list', 'value': c['time']['ntp']},
              {'key': 'tz', 'label': 'Time zone (POSIX)', 'type': 'text', 'value': c['time']['tz']},
              {'key': 'interval_h', 'label': 'Sync every', 'type': 'number', 'value': c['time']['interval_h'], 'min': 1,
               'max': 48, 'help': 'hours'},
              {'key': 'clock', 'label': 'Clock', 'type': 'select', 'value': c['time']['clock'], 'options': ['24h', '12h']}]
        led = [{'key': 'pin', 'label': 'GPIO', 'type': 'number', 'value': c['led']['pin'], 'min': -1, 'max': 48},
               {'key': 'mode', 'label': 'Mode', 'type': 'select', 'value': c['led']['mode'],
                'options': [{'value': m, 'label': m.capitalize()} for m in LED_MODES]},
               {'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'value': c['led']['brightness'], 'min': 1,
                'max': 255},
               {'key': 'color', 'label': 'Colour', 'type': 'select', 'value': c['led']['color'], 'options': LED_COLOURS[1:]}]
        yl = [{'key': 'scan_s', 'label': 'Scan for', 'type': 'number', 'value': c['yeelock']['scan_s'], 'min': 1, 'max': 30,
               'help': 'seconds'},
              {'key': 'battery_h', 'label': 'Battery every', 'type': 'number', 'value': c['yeelock']['battery_h'], 'min': 1,
               'max': 72, 'help': 'hours'}]
        sy = [{'key': 'name', 'label': 'Name', 'type': 'text', 'value': c['system']['name']},
              {'key': 'hostname', 'label': 'Hostname', 'type': 'text', 'value': c['system']['hostname'], 'help': '<name>.local'},
              {'key': 'log_level', 'label': 'Log level', 'type': 'select', 'value': c['system']['log_level'],
               'options': ['error', 'warn', 'info', 'debug']}]
        return [{'id': 'net', 'title': 'Network', 'fields': net}, {'id': 'time', 'title': 'Time', 'fields': tm},
                {'id': 'led', 'title': 'Status LED', 'fields': led}, {'id': 'yeelock', 'title': 'Yeelock', 'fields': yl}] \
            + self._irrf_sections() + [{'id': 'system', 'title': 'System', 'fields': sy}]

    def config_check(self, sid, values):
        """The firmware's own validators, field by field: (errors, what it keeps)."""
        import ipaddress
        sec = next((s for s in self.config_sections() if s['id'] == sid), None)
        if sec is None:
            return {'section': 'unknown section'}, {}
        fields = {f['key']: f for f in sec['fields']}
        errors, keep = {}, {}
        for k, v in values.items():
            f = fields.get(k)
            if f is None:
                errors[k] = 'unknown setting'
                continue
            t = f['type']
            if t == 'ip':
                if v:
                    try:
                        ipaddress.IPv4Address(v)
                    except ValueError:
                        errors[k] = 'not an IPv4 address'
                        continue
            elif t == 'number':
                if not isinstance(v, (int, float)) or isinstance(v, bool) or not f.get('min', -1e9) <= v <= f.get('max', 1e9):
                    errors[k] = 'out of range %s-%s' % (f.get('min'), f.get('max'))
                    continue
            elif t == 'bool':
                if not isinstance(v, bool):
                    errors[k] = 'true or false'
                    continue
            elif t == 'select':
                opts = [o['value'] if isinstance(o, dict) else o for o in f.get('options') or []]
                if v not in opts:
                    errors[k] = 'not one of the options'
                    continue
            elif t == 'list':
                if not isinstance(v, list):
                    errors[k] = 'a list'
                    continue
            elif t in ('text', 'secret'):
                if not isinstance(v, str) or len(v) > 64:
                    errors[k] = 'text up to 64 characters'
                    continue
                if k == 'hostname' and v and not all(ch.isalnum() or ch == '-' for ch in v):
                    errors[k] = 'letters, digits and - only'
                    continue
                if t == 'secret' and len(v) < 8:
                    errors[k] = 'at least 8 characters'
                    continue
            keep[k] = v
        if sid == 'net' and keep.get('dhcp') is False and not (keep.get('ip') or self.config['net']['ip']):
            errors['ip'] = 'an address is needed without DHCP'
        return errors, keep

    def deck_image(self, body):
        """(PROTOCOL.md 25.4) One piece of a tile's picture, checked and assembled as deck_image.h does."""
        last = self.deck_layouts[-1] if self.deck_layouts else None
        page, tile = body.get('page'), body.get('tile')
        try:
            t = last['pages'][page]['tiles'][tile] if last and last.get('rev') == body.get('rev') else None
        except (IndexError, TypeError, KeyError):
            t = None
        if t is None or (not body.get('clear') and t.get('id') != body.get('id')):
            return 409, {'ok': False, 'error': 'not a tile of the layout shown (send the layout first)'}
        key = (page, tile)
        if body.get('clear'):
            self.deck_images.pop(key, None)
            return 200, {'ok': True}
        w, h, y, n, img = body.get('w'), body.get('h'), body.get('y'), body.get('rows'), body.get('img')
        data = base64.b64decode(body.get('data') or '')
        if body.get('fmt') == 'rgb565le-rle':
            out, i = bytearray(), 0
            while i < len(data):
                c = data[i]
                i += 1
                if c < 128:
                    out += data[i:i + 2 * (c + 1)]
                    i += 2 * (c + 1)
                else:
                    out += data[i:i + 2] * (c - 126)
                    i += 2
            data = bytes(out)
        if len(data) != w * n * 2 or y + n > h:
            return 400, {'ok': False, 'error': 'data: not the rows said'}
        if y == 0:
            self.deck_coming[key] = {'id': body.get('id'), 'img': img, 'w': w, 'h': h, 'px': bytearray(), 'rows': 0}
        c = self.deck_coming.get(key)
        if not c or c['img'] != img or c['rows'] != y or c['w'] != w or c['h'] != h:
            return 409, {'ok': False, 'error': 'a piece out of order: start again at y 0'}
        c['px'] += data
        c['rows'] = y + n
        if c['rows'] == h:
            self.deck_images[key] = {'id': c['id'], 'img': img, 'w': w, 'h': h, 'px': bytes(c['px'])}
            del self.deck_coming[key]
            return 200, {'ok': True, 'done': True}
        return 200, {'ok': True, 'done': False}

    def section10(self, h, method, what, url, raw, body, nonce):
        if what == 'firmware' and method == 'GET':
            with self.lock:
                prog = 0
                if self.fw_job:
                    prog = int(len(self.fw_job['buf']) * 100 / max(1, self.fw_job['size']))
                run = {'version': self.fw, 'chip': self.model, 'build': 1764300000, 'partition': self.fw_partition}
                if self.board:
                    run['board'] = self.board
                return self.answer(h, 200, {'running': run,
                                            'other': self.fw_other, 'state': self.fw_state, 'progress': prog,
                                            'offer': self.offers[-1] if self.offers else [],
                                            'request': self.fw_request}, nonce)
        if what == 'firmware/offer' and method == 'POST':
            vs = body.get('versions')
            if not isinstance(vs, list) or len(vs) > 20:
                return self.answer(h, 400, {'ok': False, 'error': 'versions: at most 20'}, nonce)
            self.offers.append(vs)
            return self.answer(h, 200, {'ok': True}, nonce)
        if what == 'firmware/begin' and method == 'POST':
            if self.ble_busy or self.fw_job is not None or self.fw_fail == 'begin':
                return self.answer(h, 409, {'ok': False, 'error': 'busy'}, nonce)
            size, digest, version = body.get('size'), str(body.get('sha256') or ''), str(body.get('version') or '')
            if not isinstance(size, int) or not 0 < size <= 4 * 1024 * 1024 or len(digest) != 64:
                return self.answer(h, 400, {'ok': False, 'error': 'the size is wrong'}, nonce)
            if vkey(version) < vkey(self.fw) and body.get('downgrade') is not True:
                return self.answer(h, 400, {'ok': False, 'error': 'a downgrade needs downgrade: true'}, nonce)
            self.begins = getattr(self, 'begins', []) + [dict(body)]   # (5.95.1) what each begin asked (gentle...)
            with self.lock:
                self.fw_job = {'size': size, 'sha256': digest, 'version': version, 'buf': bytearray()}
                self.fw_state = 'receiving'
            return self.answer(h, 200, {'ok': True, 'chunk': 16384}, nonce)
        if what == 'firmware/chunk' and method == 'POST':
            off = int((parse_qs(url.query).get('offset') or ['-1'])[0])
            with self.lock:
                job = self.fw_job
                if job is None:
                    return self.answer(h, 409, {'ok': False, 'error': 'no update begun', 'expect': 0}, nonce)
                if off != len(job['buf']):
                    return self.answer(h, 409, {'ok': False, 'error': 'wrong offset', 'expect': len(job['buf'])}, nonce)
                if len(raw) > 16384 or len(job['buf']) + len(raw) > job['size']:
                    return self.answer(h, 413, {'ok': False, 'error': 'too much'}, nonce)
                if self.fw_fail == 'chunk' and off > 0:
                    return self.answer(h, 500, {'ok': False, 'error': 'flash write failed'}, nonce)
                how = self.fw_drop.get(off)
                if isinstance(how, tuple):           # (ZIGMon 5.85.0) ('before', n): dropped n times in a row
                    how, left = how
                    if left > 1:
                        self.fw_drop[off] = (how, left - 1)
                    else:
                        self.fw_drop.pop(off, None)
                else:
                    self.fw_drop.pop(off, None)
                if how == 'after':
                    job['buf'] += raw
                    self.chunks.append((off, len(raw)))
                if how:
                    h.close_connection = True        # no answer at all: the connection just ends
                    return None
                job['buf'] += raw
                self.chunks.append((off, len(raw)))
                return self.answer(h, 200, {'ok': True, 'received': len(job['buf'])}, nonce)
        if what == 'firmware/finish' and method == 'POST':
            with self.lock:
                job = self.fw_job
                if job is None:
                    return self.answer(h, 409, {'ok': False, 'error': 'no update begun'}, nonce)
                self.fw_state = 'verifying'
                data = bytes(job['buf'])
                why = None
                if len(data) != job['size']:
                    why = 'the image is short: %d of %d bytes' % (len(data), job['size'])
                elif self.fw_fail == 'finish' or sha(data) != job['sha256']:
                    why = 'the SHA-256 does not match'
                elif fw_marker(data) != (job['version'], self.model):
                    why = 'the marker is not %s for %s' % (job['version'], self.model)
                elif (fw_board(data) or 'generic') != (self.board or 'generic'):
                    why = 'the image is for the board %s, this gateway is %s' % (fw_board(data) or 'generic', self.board or 'generic')
                if why:
                    self.fw_job, self.fw_state = None, 'idle'
                    return self.answer(h, 400, {'ok': False, 'error': why}, nonce)
                self.fw_state = 'rebooting'
                version = job['version']
            self.answer(h, 200, {'ok': True, 'rebooting': True}, nonce)
            threading.Thread(target=self.fw_reboot, args=(version, self.fw_rollback), daemon=True).start()
            return None
        if what == 'firmware/abort' and method == 'POST':
            with self.lock:
                self.fw_job, self.fw_state = None, 'idle'
            return self.answer(h, 200, {'ok': True}, nonce)
        if what == 'firmware/rollback' and method == 'POST':
            with self.lock:
                other = self.fw_other
                if not other or not other.get('valid'):
                    return self.answer(h, 409, {'ok': False, 'error': 'no valid image in the other partition'}, nonce)
                was = self.fw
            self.answer(h, 200, {'ok': True, 'rebooting': True}, nonce)

            def back():
                self.fw_reboot(other['version'])
                with self.lock:
                    self.fw_other = {'version': was, 'build': 1764400000, 'valid': True}
            threading.Thread(target=back, daemon=True).start()
            return None
        if what == 'config' and method == 'GET':
            return self.answer(h, 200, {'sections': self.config_sections()}, nonce)
        if what == 'config' and method == 'POST':
            sid, values = str(body.get('section') or ''), body.get('values')
            if not isinstance(values, dict):
                return self.answer(h, 400, {'ok': False, 'error': 'values', 'errors': {}}, nonce)
            errors, keep = self.config_check(sid, values)
            if errors:
                return self.answer(h, 400, {'ok': False, 'error': 'invalid', 'errors': errors}, nonce)
            self.config_posts.append((sid, dict(values), body.get('safe')))
            self.config[sid].update(keep)
            self._irrf_config_applied(sid)
            pending = {'revert_in': 60} if sid == 'net' else None
            return self.answer(h, 200, {'ok': True, 'applied': keep, 'pending': pending}, nonce)
        if what == 'system' and method == 'POST':
            act = body.get('action')
            if act == 'ntp_sync':
                self.log_lines.append('I (9000) ntp: sync asked by ZIGMon')
                return self.answer(h, 200, {'ok': True}, nonce)
            if act == 'reboot':
                self.answer(h, 200, {'ok': True}, nonce)
                threading.Thread(target=self.fw_reboot, args=(self.fw, True), daemon=True).start()
                return None
            if act == 'factory_reset':
                if body.get('confirm') != self.gw_id:
                    return self.answer(h, 400, {'ok': False, 'error': 'confirm with the gateway id'}, nonce)
                self.answer(h, 200, {'ok': True}, nonce)
                with self.lock:
                    self.key, self.zigmon, self.factory_reset_done = None, None, True
                return None
            return self.answer(h, 400, {'ok': False, 'error': 'unknown action'}, nonce)
        if what == 'password' and method == 'POST':
            if body.get('generate') is True:
                pw = secrets.token_urlsafe(9)
                self.web_password = pw
                return self.answer(h, 200, {'ok': True, 'password': pw}, nonce)
            pw = body.get('password')
            if not isinstance(pw, str) or not 8 <= len(pw) <= 64:
                return self.answer(h, 400, {'ok': False, 'error': '8 to 64 characters'}, nonce)
            self.web_password = pw
            return self.answer(h, 200, {'ok': True}, nonce)
        if what == 'log' and method == 'GET':
            n = int((parse_qs(url.query).get('lines') or ['200'])[0])
            return self.answer(h, 200, {'ok': True, 'lines': self.log_lines[-n:]}, nonce)
        return self.answer(h, 404, {'ok': False, 'error': 'unknown'}, nonce)

    def _lock_maybe(self):
        if self.wrong >= 5:
            self.locked_until = time.time() + 900
            self.wrong = 0

    def close(self):
        self.stop()
        shutil.rmtree(self.dir, ignore_errors=True)


# ---- (firmware 1.1.0, PROTOCOL.md 11.1, 11.3, 11.5) the module switch and the BLE modules, as the firmware
# does them ------------------------------------------------------------------------------------------------
FW_FORMATS = [('auto', 'Any'), ('atc1441', 'ATC1441 firmware'), ('pvvx', 'PVVX firmware'), ('mibeacon', 'Xiaomi MiBeacon'),
              ('switchbot', 'SwitchBot'), ('govee', 'Govee'), ('bthome', 'BTHome v2')]
FW_MODULES = collections.OrderedDict([
    ('yeelock', ('Yeelock locks', '1.0.0', True, 'Xiaomi Yeelock drawer and cabinet locks over BLE: open, unlock, lock, battery.')),
    ('led', ('Status LED', '1.0.0', True, "The board's RGB LED and a second LED: a status signal, a colour set from ZIGMon, identify.")),
    ('blesense', ('BLE sensors', '1.0.0', False, 'BLE thermometers and plant sensors, read passively: LYWSD03MMC (ATC/PVVX), '
                                                 'MiJia, SwitchBot, Govee, Mi Flora, BTHome.')),
    ('blepresence', ('BLE presence', '1.0.0', False, 'Who is here, by BLE tags and iBeacons (a phone with an iBeacon app): '
                                                     'here or away, with the signal.')),
])
FW_ENABLED_FIELD = {'key': 'enabled', 'label': 'Module on', 'type': 'bool',
                    'help': 'Off: the module does not run, takes no memory or radio time and has no entities.'}
_MAC_RE = re.compile(r'^([0-9A-Fa-f]{2}[:-]?){5}[0-9A-Fa-f]{2}$')
_UUID_RE = re.compile(r'^[0-9A-Fa-f]{8}-?[0-9A-Fa-f]{4}-?[0-9A-Fa-f]{4}-?[0-9A-Fa-f]{4}-?[0-9A-Fa-f]{12}$')


def _fw_slug(name, taken):
    base = re.sub(r'[^a-z0-9]+', '_', name.lower()).strip('_')[:16] or 'item'
    s, i = base, 2
    while s in taken:
        s, i = '%s_%d' % (base, i), i + 1
    return s


class Firmware110(FakeGateway):
    """The firmware's own 1.1.0 (beside test/mockesp_modules.py, ZIGMon's fake of the four new modules):
    every module has the switch "enabled" - the first field of its section in GET /config, `enabled` in
    describe (an off module with no entities) - Yeelock and the Status LED on, blesense and blepresence off
    (their switch acts at once; switching Yeelock off answers {"reboot": true} and restarts), and blesense /
    blepresence with the sensors and tags of their "objects" fields (11.5.3), matched by their read-only id.

    What the tests turn: modules_on, ble (the BLE sensors' readings by id), here (the tags by id), reboots."""

    def __init__(self, port, **kw):
        kw.setdefault('fw', '1.1.0')
        FakeGateway.__init__(self, port, **kw)
        self.modules_on = {m: v[2] for m, v in FW_MODULES.items()}
        if not self.led:
            self.modules_on.pop('led')
        self.config['yeelock']['keep_s'] = 20
        self.config['blesense'] = {'scan_window': 30, 'scan_period': 60, 'devices': [
            {'name': 'Living room', 'mac': 'A4:C1:38:5A:21:0F', 'format': 'pvvx', 'id': 'living_room'},
            {'name': 'Balcony', 'mac': 'D3:2F:11:60:7A:C4', 'format': 'switchbot', 'id': 'balcony'}]}
        self.config['blepresence'] = {'scan_window': 60, 'scan_period': 60, 'tags': [
            {'name': "Anna's phone", 'kind': 'ibeacon', 'uuid': 'fda50693-a4e2-4fb1-afcf-c6eb07647825', 'major': 10, 'minor': 7,
             'mac': '', 'threshold': -85, 'away': 120, 'id': 'anna_s_phone'},
            {'name': 'Car keys', 'kind': 'mac', 'uuid': '', 'major': -1, 'minor': -1, 'mac': 'C8:FD:19:4A:0B:77',
             'threshold': -80, 'away': 120, 'id': 'car_keys'}]}
        self.ble = {'living_room': {'temperature': 22.46, 'humidity': 41.8, 'battery': 87, 'voltage': 2.94, 'rssi': -64},
                    'balcony': {'temperature': -3.4, 'humidity': 77, 'battery': 100, 'rssi': -83}}
        self.here = {'anna_s_phone': True, 'car_keys': False}

    # -- the entities of the BLE modules, when they are on --
    def fw_entities(self, mid):
        if not self.modules_on.get(mid):
            return []
        if mid == 'blesense':
            out = []
            for d in self.config['blesense']['devices']:
                q = ['temperature', 'humidity', 'battery', 'voltage'] if d['format'] in ('atc1441', 'pvvx') else \
                    ['temperature', 'humidity', 'battery']
                units = {'temperature': '°C', 'humidity': '%', 'battery': '%', 'voltage': 'V'}
                out.append({'id': 'blesense.' + d['id'], 'module': mid, 'type': 'sensor', 'name': d['name'], 'actions': [],
                            'unit': '°C', 'attrs': [{'key': k, 'label': k.capitalize(), 'type': 'number', 'unit': units[k]} for k in q]
                            + [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}], 'confirm': []})
            return out
        if mid == 'blepresence':
            return [{'id': 'blepresence.' + t['id'], 'module': mid, 'type': 'binary_sensor', 'name': t['name'],
                     'device_class': 'presence', 'actions': [], 'confirm': [],
                     'attrs': [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'},
                               {'key': 'last_seen', 'label': 'Last seen', 'type': 'number', 'unit': 's'}]}
                    for t in self.config['blepresence']['tags']]
        return [e for e in self.entities if e['module'] == mid]

    def fw_states(self):
        out = {}
        for k, v in self.states.items():
            if self.modules_on.get(k.split('.')[0], True):
                out[k] = v
        if self.modules_on.get('blesense'):
            for d in self.config['blesense']['devices']:
                r = self.ble.get(d['id'])
                out['blesense.' + d['id']] = {'available': bool(r), 'value': r.get('temperature') if r else None, 'busy': False,
                                              'attrs': dict(r) if r else {'rssi': None}, 'last': None}
        if self.modules_on.get('blepresence'):
            for t in self.config['blepresence']['tags']:
                here = bool(self.here.get(t['id']))
                out['blepresence.' + t['id']] = {'available': True, 'value': here, 'busy': False, 'last': None,
                                                 'attrs': {'rssi': -70 if here else None, 'last_seen': int(time.time()) - (2 if here else 900)}}
        return out

    def push_ble(self, item, **values):
        """A sensor's new reading (an event "state")."""
        self.ble.setdefault(item, {}).update(values)
        with self.cond:
            self.seq += 1
            self.events.append({'seq': self.seq, 'entity': 'blesense.' + item, 'state': self.fw_states()['blesense.' + item],
                                'what': 'state', 'at': int(time.time())})
            self.cond.notify_all()

    def config_sections(self):
        secs = FakeGateway.config_sections(self)
        for s in secs:
            if s['id'] in self.modules_on:
                s['fields'] = [dict(FW_ENABLED_FIELD, value=self.modules_on[s['id']])] + s['fields']
            if s['id'] == 'yeelock':
                s['fields'].append({'key': 'keep_s', 'label': 'Stay connected', 'type': 'number', 'value': self.config['yeelock']['keep_s'],
                                    'min': 0, 'max': 120, 'unit': 's'})
        c = self.config
        scan = lambda sid: [
            {'key': 'scan_window', 'label': 'Scan for', 'type': 'number', 'value': c[sid]['scan_window'], 'min': 5, 'max': 600, 'unit': 's'},
            {'key': 'scan_period', 'label': 'Scan every', 'type': 'number', 'value': c[sid]['scan_period'], 'min': 5, 'max': 3600, 'unit': 's'}]
        bs = {'key': 'devices', 'label': 'Sensors', 'type': 'objects', 'item_label': 'sensor', 'max_items': 20, 'can_add': True,
              'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                              {'key': 'mac', 'label': 'Address', 'type': 'text', 'max_len': 17, 'help': 'A4:C1:38:12:34:56'},
                              {'key': 'format', 'label': 'Format', 'type': 'select', 'default': 'auto',
                               'options': [{'value': v, 'label': l} for v, l in FW_FORMATS]},
                              {'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True}],
              'value': c['blesense']['devices']}
        num = lambda k, l, lo, hi, d, unit=None: dict({'key': k, 'label': l, 'type': 'number', 'min': lo, 'max': hi, 'step': 1, 'default': d},
                                                      **({'unit': unit} if unit else {}))
        bp = {'key': 'tags', 'label': 'Tags', 'type': 'objects', 'item_label': 'tag', 'max_items': 16, 'can_add': True,
              'item_fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'max_len': 32},
                              {'key': 'kind', 'label': 'Identified by', 'type': 'select', 'default': 'ibeacon',
                               'options': [{'value': 'ibeacon', 'label': 'iBeacon'}, {'value': 'mac', 'label': 'MAC address'}]},
                              {'key': 'uuid', 'label': 'iBeacon UUID', 'type': 'text', 'max_len': 36},
                              num('major', 'Major', -1, 65535, -1), num('minor', 'Minor', -1, 65535, -1),
                              {'key': 'mac', 'label': 'MAC address', 'type': 'text', 'max_len': 17},
                              num('threshold', 'Here from', -110, -30, -85, 'dBm'), num('away', 'Away after', 10, 3600, 120, 's'),
                              {'key': 'id', 'label': 'ID', 'type': 'text', 'readonly': True}],
              'value': c['blepresence']['tags']}
        sy = [s for s in secs if s['id'] == 'system']
        secs = [s for s in secs if s['id'] != 'system']
        secs.append({'id': 'blesense', 'title': 'BLE sensors', 'fields': [dict(FW_ENABLED_FIELD, value=self.modules_on['blesense'])] + scan('blesense') + [bs]})
        secs.append({'id': 'blepresence', 'title': 'BLE presence',
                     'fields': [dict(FW_ENABLED_FIELD, value=self.modules_on['blepresence'])] + scan('blepresence') + [bp]})
        return secs + sy

    def fw_items(self, sid, key, items):
        """The firmware's checks of an "objects" list: (error, the new list)."""
        old = {x['id']: x for x in self.config[sid][key]}
        out, taken = [], set()
        for i, it in enumerate(items):
            w = 'item %d: ' % (i + 1)
            if not isinstance(it, dict):
                return w + 'not an object', None
            name = str(it.get('name') or '').strip()
            if not name or len(name) > 32:
                return w + 'a name of 1 to 32 characters', None
            base = dict(old.get(it.get('id'), {}))
            if sid == 'blesense':
                if not _MAC_RE.match(str(it.get('mac') or '')):
                    return w + 'not a MAC address', None
                fmt = it.get('format', 'auto')
                if fmt not in [v for v, _ in FW_FORMATS]:
                    return w + 'format: auto, atc1441, pvvx, mibeacon, switchbot, govee or bthome', None
                if any(x['mac'].lower() == it['mac'].lower() for x in out):
                    return w + 'the same address as another item', None
                n = {'name': name, 'mac': it['mac'].upper(), 'format': fmt}
            else:
                kind = it.get('kind', base.get('kind', 'ibeacon'))
                n = {'name': name, 'kind': kind, 'uuid': '', 'major': -1, 'minor': -1, 'mac': '',
                     'threshold': it.get('threshold', base.get('threshold', -85)), 'away': it.get('away', base.get('away', 120))}
                if kind == 'mac':
                    if not _MAC_RE.match(str(it.get('mac') or '')):
                        return w + 'mac: a MAC address like C3:11:22:33:44:55', None
                    n['mac'] = it['mac'].upper()
                elif kind == 'ibeacon':
                    if not _UUID_RE.match(str(it.get('uuid') or '')):
                        return w + 'uuid: the iBeacon UUID, 32 hex digits', None
                    n['uuid'] = it['uuid'].lower()
                    for k in ('major', 'minor'):
                        v = it.get(k, -1)
                        if not isinstance(v, int) or isinstance(v, bool) or not -1 <= v <= 65535:
                            return w + 'major, minor: 0 to 65535, or -1 for any', None
                        n[k] = v
                else:
                    return w + 'kind: ibeacon or mac', None
                if not isinstance(n['threshold'], int) or not -110 <= n['threshold'] <= -30:
                    return w + 'threshold: -110 to -30 dBm', None
                if not isinstance(n['away'], int) or not 10 <= n['away'] <= 3600:
                    return w + 'away: 10 to 3600 s', None
            n['id'] = base['id'] if base else _fw_slug(name, taken | {x for x in old if x not in [y.get('id') for y in items]})
            taken.add(n['id'])
            out.append(n)
        return None, out

    def handle(self, h, method):
        url = urlsplit(h.path)
        what = url.path[len('/zigmon/v1/'):] if url.path.startswith('/zigmon/v1/') else ''
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        h.rfile = io.BytesIO(raw)
        try:
            body = json.loads(raw) if raw and what != 'firmware/chunk' else {}
        except ValueError:
            body = {}
        body = body if isinstance(body, dict) else {}
        mine = (what in ('describe', 'state') and method == 'GET') or \
               (what == 'config' and method == 'POST' and body.get('section') in self.modules_on) or \
               (what == 'command' and method == 'POST' and str(body.get('entity') or '').split('.')[0] in self.modules_on
                and (not self.modules_on[str(body.get('entity')).split('.')[0]]
                     or str(body.get('entity')).split('.')[0] in ('blesense', 'blepresence')))
        if not mine:
            return FakeGateway.handle(self, h, method)
        self.requests.append((method, h.path))
        ts, nonce, sig = (h.headers.get('X-Zigmon-Ts') or ''), (h.headers.get('X-Zigmon-Nonce') or ''), \
            (h.headers.get('X-Zigmon-Sig') or '')
        with self.lock:
            if self.key is None:
                return self.answer(h, 401, {'ok': False, 'error': 'not paired'}, sign=False)
            want = hmac.new(self.key, ('%s\n%s\n%s\n%s\n%s' % (method, h.path, ts, nonce, sha(raw))).encode(),
                            hashlib.sha256).hexdigest()
            now = time.time()
            if not hmac.compare_digest(want, sig) or not ts.isdigit() or abs(int(ts) - now) > 120 \
                    or any(x == nonce and now - t < 300 for x, t in self.nonces):
                return self.answer(h, 401, {'ok': False, 'error': 'bad signature'}, sign=False)
            self.nonces.append((nonce, now))
            self.seen_nonces.append(nonce)
        if what == 'describe':
            mods = collections.OrderedDict((m, {'id': m, 'name': FW_MODULES[m][0], 'version': FW_MODULES[m][1],
                                                'description': FW_MODULES[m][3], 'enabled': self.modules_on[m],
                                                'entities': self.fw_entities(m)}) for m in self.modules_on)
            for e in self.entities:              # ir and rf433 (the base fake's), while on
                if e['module'] in ('ir', 'rf433'):
                    mods.setdefault(e['module'], {'id': e['module'], 'entities': []})['entities'].append(e)
            self._irrf_describe(mods)
            return self.answer(h, 200, {'v': 1, 'modules': list(mods.values())}, nonce)
        if what == 'state':
            with self.lock:
                return self.answer(h, 200, {'v': 1, 'seq': self.seq, 'entities': json.loads(json.dumps(self.fw_states()))}, nonce)
        if what == 'command':                     # an entity of a module that is off: it owns none
            mid = body['entity'].split('.')[0]
            if any(e['id'] == body['entity'] for e in self.fw_entities(mid)):
                return self.answer(h, 400, {'ok': False, 'error': 'a sensor has no actions'}, nonce)
            return self.answer(h, 404, {'ok': False, 'error': 'unknown entity'}, nonce)
        return self.fw_config(h, body, nonce)

    def fw_config(self, h, body, nonce):
        sid, values = body['section'], body.get('values')
        if not isinstance(values, dict) or not values:
            return self.answer(h, 400, {'ok': False, 'error': 'values: an object of settings', 'errors': {'values': 'an object of settings'}}, nonce)
        sec = next(s for s in self.config_sections() if s['id'] == sid)
        fields = {f['key']: f for f in sec['fields']}
        errors, keep = {}, {}
        for k, v in values.items():
            f = fields.get(k)
            if f is None:
                errors[k] = 'unknown setting'
            elif f['type'] == 'bool' and not isinstance(v, bool):
                errors[k] = 'true or false'
            elif f['type'] == 'number' and (not isinstance(v, int) or isinstance(v, bool) or not f['min'] <= v <= f['max']):
                errors[k] = '%s to %s' % (f['min'], f['max'])
            elif f['type'] == 'select' and v not in [o['value'] if isinstance(o, dict) else o for o in f.get('options') or []]:
                errors[k] = 'not one of the options'
            elif f['type'] == 'objects':
                if not isinstance(v, list) or len(v) > f['max_items']:
                    errors[k] = 'at most %d' % f['max_items'] if isinstance(v, list) else 'a list of objects'
                else:
                    e, items = self.fw_items(sid, k, v)
                    if e:
                        errors[k] = e
                    else:
                        keep[k] = items
            else:
                keep[k] = v
        if errors:
            k0 = next(iter(errors))
            return self.answer(h, 400, {'ok': False, 'error': '%s: %s' % (k0, errors[k0]), 'errors': errors}, nonce)
        self.config_posts.append((sid, json.loads(json.dumps(values)), body.get('safe')))
        on = keep.pop('enabled', self.modules_on[sid])
        if sid in self.config:
            self.config[sid].update(keep)
        applied = dict(keep)
        if 'enabled' in values:
            applied['enabled'] = on
        reboot = on != self.modules_on[sid] and sid == 'yeelock' and not on    # Yeelock goes off by a restart
        answer = {'ok': True, 'applied': applied, 'pending': None}
        if reboot:
            answer['reboot'] = True
            self.answer(h, 200, answer, nonce)

            def later():
                time.sleep(1.0)
                self.stop()
                time.sleep(self.fw_reboot_s)
                self.modules_on[sid] = on
                self.booted_at = time.time()
                self.reboots += 1
                self.reboot()
                self.start()
            threading.Thread(target=later, daemon=True).start()
            return None
        if on != self.modules_on[sid]:
            gone = [e['id'] for e in self.fw_entities(sid)]
            self.modules_on[sid] = on
            came = [e['id'] for e in self.fw_entities(sid)]
            with self.cond:
                for eid in (came if on else gone):
                    self.seq += 1
                    ev = {'seq': self.seq, 'entity': eid, 'what': 'added' if on else 'removed', 'at': int(time.time())}
                    if on:
                        ev['state'] = self.fw_states().get(eid)
                    self.events.append(ev)
                self.cond.notify_all()
        return self.answer(h, 200, answer, nonce)


if __name__ == '__main__':
    if len(sys.argv) > 2 and sys.argv[1] == '--image':
        a = sys.argv[2:]
        img = fake_image(a[0], a[1] if len(a) > 2 else 'esp32s3')
        with open(a[-1], 'wb') as f:
            f.write(img)
        print('%s: %d bytes, sha256 %s, %s' % (a[-1], len(img), hashlib.sha256(img).hexdigest(), find_marker(img)))
        sys.exit(0)
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 20361
    cls = Firmware110 if '--fw110' in sys.argv else FakeGateway      # (1.1.0) the module switch, the BLE modules
    args = [a for a in sys.argv[1:] if a != '--fw110']
    gw = cls(port, host=args[1] if len(args) > 1 else '127.0.0.1').start()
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
