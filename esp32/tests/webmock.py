#!/usr/bin/env python3
"""A mock of the gateway's web UI API (/api/*) serving esp32/ZigmonGateway/web/, for looking at
the UI in a browser and for the screenshots. Every name, serial number and key here is made up.

    python3 esp32/tests/webmock.py 8099 [state]

state: "app" (logged in, default), "login", "setup", "empty" (logged in, no locks), "pairing",
"lowmem" (the memory warning), "nettest-ok" (a passed test as the last result), "led2" (the
Status LED in manual mode and a second LED on GPIO 2), "generic" (a demo module with a switch, a
select and a number entity, to see the generic entity cards); (1.1.0) "ble" (the BLE sensor and presence
modules on, with sensors and tags; their learn scans take BLE_LEARN_S s here), "ble-empty" (on, nothing added yet);
"irrf" (the Infrared and 433 MHz modules on, with AC units, learned buttons and codes; they are off in every other
state), "irrf-learn" (the same, learning, with captures); (1.0.3, the Firmware page) "fw-receiving"
(ZIGMon sending an update), "fw-pending" (a new firmware on trial), "fw-request" (an install asked
of ZIGMon), "fw-none" (nothing offered), "fw-nota" (no second app partition); (1.1.0) "fw-github"
(updates from GitHub on, a newer version seen there; Install downloads it and restarts), "fw-github-error"
(on, the last check refused for its signature). (1.1.1) The System page's Storage card: the partitions of the 16 MB
scheme, the app slots following the Firmware state ("fw-pending": the running one on trial, "fw-nota": one factory
app partition and a SPIFFS one), NVS nearly full in "lowmem". (The board profiles) "slzb" (an SMLIGHT
SLZB-06Mg26U on Ethernet: DHCP, no Wi-Fi set up, the EFR32 held in reset, 2 MB PSRAM), "slzb-wifi" (the
same with the cable pulled: Wi-Fi joined as the fallback), "eth-static" (a generic board with a wired
W5500, Ethernet first, a static address); (1.3.0) "slzb-max" (the SLZB on Ethernet using its hardware: the
board's own LEDs by name, the board button and gateway health on, the data partition in use with events kept for
ZIGMon, SLZB OS still in the other slot, a core dump SLZB OS left, Shelly BLU sensors - one encrypted with its key,
a motion sensor, a Wall Switch 4 - the BLE scan at 100 %% on Ethernet, the "Ethernet only" hint), "slzb-max-off" (the
same gateway before: the data partition not used, no events kept); (1.2.0) "lightremote" (the Light remotes module on: a cloned
Mi-Light remote, a BLE lamp paired with an id of our own, a remote of learned keys), "lightremote-detect" (the same,
detecting: remotes heard, 2.4 GHz sniffed, keys caught, a BLE burst), "lightremote-ble" (on, no nRF24L01+: BLE lamps only);
"lightremote-sniff" (Sniff unknown running: captures counted, nothing recognised), (diagnostics) "lightremote-activity"
(the channel activity sweep: the remote on ch 20 and 71 beside Wi-Fi 6), "lightremote-target" (the targeted sniff of
those: repeated packets, the bytes that change), "lightremote-quiet" (the targeted sniff: no packet repeats); (Test radio, end
to end) "lightremote-test-ok" (SPI, CE, transmitter and receiver work), "lightremote-test-ce" (CE does not reach the chip: no
TX_DS, it hears nothing), "lightremote-test-deaf" (it sends but hears nothing, not even its own Wi-Fi: the supply),
"lightremote-test-clone" (an RPD-less clone: noise captures, no RPD hit; channel activity counts noise captures),
"lightremote-test-eth" (Ethernet only: the own-Wi-Fi check skipped), "lightremote-silent" (channel activity: every channel 0
after the baseline - the red banner); (1.3.0) "lightremote-rf002" (an IKK / EYLM SN-RF002 remote followed, receive only: its keys
named, its presses, the lamps' assumed state; Find hears another one), "lightremote-rf002-learn" (the same, "Name the keys"
running: a key "pressed" every 2 s); (1.3) "generic-modules" (GPIO, I2C sensors, 1-Wire and local rules on, two fallback
Wi-Fi networks), "generic-off" (the four off), "safemode" (the safe-mode banner); (PROTOCOL.md 11.11) "ble-known" (as
"ble", with the list ZIGMon sent of what it already has: a Shelly BLU ZB sensor and button that are Zigbee devices, a
Shelly Wi-Fi plug and a Shelly Pro (Wi-Fi + 2, + 3), a sensor and a tag added on another gateway, a ZIGMon gateway,
among strangers). An upload from the
page really goes through begin / chunk / finish here (checked as the gateway checks it, with the
fake image builder of test/mockesp.py: `python3 test/mockesp.py --image 1.0.4 /tmp/fw.bin`), then
"restarts" into the new version on trial. FW_CHUNK_DELAY (s) slows each chunk down. (EFR32) "efr32" (an SLZB-06Mg26U
with the efr32radio module on: ZIGMon radio on its EFR32, the spectrum on), "efr32-zigbee" (on, SMLIGHT's Zigbee firmware
found), "efr32-flashing" (installing ZIGMon radio): esp32/tests/webmock_efr32.py; (radio modes) "efr32-ncp", "efr32-ncp-nobody",
"efr32-rcp", "efr32-router" (its console answering), "efr32-router-assumed" (its console silent), "efr32-switching",
"efr32-router-64" (the router's 64-children variant installed from its pin):
esp32/tests/webmock_efr32modes.py. (PROTOCOL.md 15) "announce" (the
ZIGMon page's "Tell ZIGMon when my address changes" on, ZIGMon told; off in every other state). (1.3.0, PROTOCOL.md 18,
the Wi-Fi mode and the Wi-Fi sniffer, an SLZB-06Mg26U on Ethernet) "wifi-off" (the Wi-Fi mode Off: priority eth_only),
"sniffer" (the Wi-Fi mode Sniffer: access points, stations, channels heard), "sniffer-alerts" (the same under attack: a
deauthentication flood, an evil twin and an open twin of the home network, a beacon flood), "sniffer-unifi" (the same, and
the user's own network from ZIGMon/UniFi, PROTOCOL.md 18.5): esp32/tests/webmock_wifisniff.py.
(PROTOCOL.md 19, the Bluetooth remote) "blehid" (a Samsung TV connected, a PC and a streamer paired), "blehid-pairing" (the
pairing window open), "blehid-empty" (on, nothing paired): esp32/tests/webmock_blehid.py.
(PROTOCOL.md 11.13, phones in BLE presence) "ble-phones" (the Bluetooth remote on, a phone already a tag by its key,
a phone to add, a TV without a key), "ble-phones-off" (the remote off, nothing paired), "ble-phones-pairing" (the
pairing window open; a phone pairs PH_PAIR_S s after the guide first asks).
(PROTOCOL.md 11.12) In every state: the web console (GET/POST /api/console), esp32/tests/webmock_console.py.
Plain HTTP on 127.0.0.1 only; the real gateway serves the same files over HTTPS.
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import base64
import hashlib
import os
import re
import urllib.parse
sys.path.insert(0, str(Path(__file__).resolve().parent.parent.parent / 'test'))
import mockesp  # noqa: E402  the marker and image checks, as ZIGMon's fake gateway has them
sys.path.insert(0, str(Path(__file__).resolve().parent))
import webmock_generic as gen  # noqa: E402  (1.3) GPIO, I2C, 1-Wire, local rules, Wi-Fi networks, health, backup
import webmock_efr32  # noqa: E402  (EFR32) the efr32radio module
import webmock_radiosub  # noqa: E402  (1.5.0) its submodules
import webmock_efr32modes  # noqa: E402  (1.3.1) the radio images' source
import webmock_wifisniff  # noqa: E402  (1.3.0) the Wi-Fi mode and the Wi-Fi sniffer
import webmock_blehid  # noqa: E402  (PROTOCOL.md 19) the Bluetooth remote
import webmock_blesniff  # noqa: E402  (1.11.0) the Bluetooth sniffer
import webmock_console  # noqa: E402  (PROTOCOL.md 11.12) the web console
WEB = Path(os.environ.get('WEB_DIR') or Path(__file__).resolve().parent.parent / 'ZigmonGateway' / 'web').resolve()
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
MODE = sys.argv[2] if len(sys.argv) > 2 else 'app'
# (1.15.5, PROTOCOL.md 27) the one-time sign-in from ZIGMon: open /#sso=<SSO_GOOD> in the "login" state - it works once,
# then the page is signed in; any other token (or the same again) is refused as expired
SSO_GOOD = 'G' * 43
SSO = {'used': False, 'in': False}
gen.setup(MODE)
# With WEB_DIR (the unpacked web_assets.h), index.html carries its script inline: send the CSP the
# firmware sends (WEB_INDEX_CSP), so a wrong script hash shows up as a blank page here too.
CSP = "default-src 'self'; style-src 'self' 'unsafe-inline'"
if os.environ.get('WEB_DIR'):
    _h = (Path(__file__).resolve().parent.parent / 'ZigmonGateway' / 'web_assets.h').read_text()
    CSP = re.search(r'#define WEB_INDEX_CSP "(.*)"', _h).group(1)
TZ_OFF = 3600
ZONES = [['UTC', 'UTC0'], ['Europe/London', 'GMT0BST,M3.5.0/1,M10.5.0'], ['Europe/Prague', 'CET-1CEST,M3.5.0,M10.5.0/3'],
         ['Europe/Berlin', 'CET-1CEST,M3.5.0,M10.5.0/3'], ['Europe/Helsinki', 'EET-2EEST,M3.5.0/3,M10.5.0/4'],
         ['Asia/Tokyo', 'JST-9'], ['America/New_York', 'EST5EDT,M3.2.0,M11.1.0'], ['America/Los_Angeles', 'PST8PDT,M3.2.0,M11.1.0']]
NET = {'mode': 'dhcp', 'ip': '', 'mask': '', 'gw': '', 'dns_mode': 'manual', 'dns1': '1.1.1.1', 'dns2': '9.9.9.9',
       'hostname': 'zigmon-gw-d4e5f6', 'tx_power': 'auto', 'power_save': True, 'http_redirect': True}
TIME = {'ntp': ['pool.ntp.org', 'time.cloudflare.com', 'time.google.com'], 'ntp_interval': 60,
        'tz': 'CET-1CEST,M3.5.0,M10.5.0/3', 'tz_name': 'Europe/Prague', 'date': 'dmy', 'h12': False}
PENDING = {'until': 0, 'outcome': ''}
# (PROTOCOL.md 15) "Tell ZIGMon when my address changes": off by default; state "announce" has it on
ANNOUNCE = {'on': MODE == 'announce', 'url': 'https://192.168.1.10' if MODE == 'announce' else '', 'suggest': 'https://192.168.1.10',
            'state': {'ip': '192.168.1.50', 'told': '192.168.1.50', 'sending': False, 'next_in': 0, 'gave_up': False, 'tries': 0,
                      'last_ok': True, 'last_msg': 'ZIGMon got 192.168.1.50 (it knew it)', 'last_ago': 42} if MODE == 'announce'
            else {'ip': '192.168.1.50', 'sending': False, 'next_in': 0, 'gave_up': False, 'tries': 0}}
TEST = {'running': False, 'seq': 3, 'kind': 'https', 'target': 'https://api.yeeloc.com/', 'ok': False, 'ms': 412, 'age': 40,
        'summary': 'no memory for the TLS session (mbedTLS -0x7F00)',
        'details': [['esp_tls', 'ESP_ERR_MBEDTLS_SSL_SETUP_FAILED'], ['mbedTLS', '-0x7F00 SSL_ALLOC_FAILED (out of memory)'],
                    ['Verify flags', '0x0 '], ['Internal RAM', '38 KB free, largest 14 KB'], ['Retry', 'after closing the web server\'s TLS sessions']]}
if MODE == 'nettest-ok':
    TEST.update({'kind': 'dns', 'target': 'api.yeeloc.com', 'ok': True, 'ms': 23, 'summary': 'api.yeeloc.com resolves (23 ms)',
                 'details': [['DNS servers', '1.1.1.1, 9.9.9.9 (manual)'], ['IPv4', '47.88.12.34'], ['', '47.88.12.35']]})
RESULTS = {
    'dns': (True, 'api.yeeloc.com resolves (23 ms)', [['DNS servers', '1.1.1.1, 9.9.9.9 (manual)'], ['IPv4', '47.88.12.34']]),
    'tcp': (True, 'api.yeeloc.com:443 accepts connections (61 ms)', [['Address', '47.88.12.34:443'], ['Connect', '38 ms']]),
    'https': (True, 'HTTPS works: HTTP 404, certificate verified', [['HTTP status', '404'], ['Body', '0 B announced, 0 B read'], ['Certificate', 'verified against the ESP-IDF bundle']]),
    'ntp': (True, 'the clock is synchronised (184 ms)', [['Servers', 'pool.ntp.org, time.cloudflare.com, time.google.com'], ['Correction', '+0 s'], ['Zone', 'CET-1CEST,M3.5.0,M10.5.0/3']]),
    'ping': (False, '192.168.1.1 answers, 1 of 4 lost', [['Replies', '3 of 4'], ['Round trip', 'min 3 / avg 6 / max 11 ms']]),
}
MEM = {'int_total': 327680, 'int_free': 96256, 'int_largest': 45056, 'int_min': 61440, 'psram_free': 8102912, 'psram_total': 8388608,
       'psram_largest': 8060928, 'heap_min': 7900000, 'tls_psram': True, 'tls_alloc': 'PSRAM first, then internal',
       'warning': '', 'worker': 'one task, stack in PSRAM',
       'tasks': [{'name': 'gw_ble', 'free': 3420}, {'name': 'gw_poll', 'free': 3804}, {'name': 'gw_net', 'free': 5120},
                 {'name': 'loopTask', 'free': 4688}, {'name': 'httpd', 'free': 4100}, {'name': 'nimble_host', 'free': 1920}]}
# (the board profiles) the SLZB-06Mg26U and Ethernet
MAX = MODE in ('slzb-max', 'slzb-max-off')          # (1.3.0)
SLZB = MODE in ('slzb', 'slzb-wifi') + webmock_efr32.MODES + webmock_wifisniff.MODES or MAX
# (1.6.4) silent mode: the System page's LEDs card
SILENT = {'mode': 'window', 'from': '22:00', 'to': '07:00', 'keep_status': False, 'keep_link': False, 'keep_rj45': True,
          'keep_brief': True, 'active': False, 'clock_set': True, 'leds': {'status': True, 'link': SLZB, 'rj45': SLZB}}
# (1.7.2) the SLZB's LEDs: lit at LOW or HIGH, each (the board's guess: LED1 / LED2 HIGH, the jack's enable LOW)
if SLZB:
    SILENT['leds']['polarity'] = [{'key': 'led1', 'name': 'LED1 (status)', 'pin': 46, 'lit_at': 'high', 'guess': 'high'},
                                  {'key': 'led2', 'name': 'LED2 (link)', 'pin': 45, 'lit_at': 'high', 'guess': 'high'},
                                  {'key': 'rj45', 'name': 'Ethernet jack LEDs (their enable line)', 'pin': 1, 'lit_at': 'low', 'guess': 'low'}]
EFR = webmock_efr32.Efr(MODE)
SUBS = webmock_radiosub.Subs(EFR, MODE)
WS = webmock_wifisniff.Sniff(MODE)
HID = webmock_blehid.Hid(MODE)
BZ = webmock_blesniff.Ble(MODE)
ETH_ON = SLZB or MODE == 'eth-static'
BOARD = ({'id': 'slzb-06mg26u', 'name': 'SMLIGHT SLZB-06Mg26U', 'ethernet': True, 'gpio_header': False,
          'psram_expected': 2097152, 'psram_mode': 'quad', 'console': 'usb',
          'source': 'SMLIGHT slzb-esphome hw_defs/06xu/r1_73.yaml; ostaninkf/slzb-06mu-bridge main/board.h (read over JTAG)',
          'restart_needed': False,
          'settings': {'radio': 'reset', 'rj45_leds': True, 'link_led': 45, 'eth_sck': 42, 'eth_miso': 41, 'eth_mosi': 39,
                       'eth_cs': 2, 'eth_int': 38, 'eth_rst': 40},
          'pins': [['W5500 SCK', 42], ['W5500 MISO', 41], ['W5500 MOSI', 39], ['W5500 CS', 2], ['W5500 INT', 38], ['W5500 RST', 40],
                   ['status LED', 46, 'active low'], ['link LED', 45, 'active low'], ['RJ45 LEDs', 1, 'enabled low'],
                   ['radio RESET', 21, 'held in reset'], ['button (BOOT)', 0], ['USB-C CC1 sense', 4],
                   ['USB-C CC2 sense', 5], ['EFR32 UART RTS', 14], ['EFR32 UART CTS', 15], ['EFR32 BOOT', 16],
                   ['EFR32 UART (ESP TX)', 17], ['EFR32 UART (ESP RX)', 18], ['I2C SCL', 43], ['I2C SDA', 44],
                   ['USB host/device select', 47], ['PoE to USB power', 48]]}
         if SLZB else
         {'id': 'generic', 'name': 'ESP32 board (generic)', 'ethernet': False, 'gpio_header': True, 'psram_expected': 0,
          'psram_mode': '', 'console': 'uart', 'source': '', 'restart_needed': False,
          'settings': {'radio': 'reset', 'rj45_leds': True, 'link_led': -1, 'eth_sck': 12 if ETH_ON else -1, 'eth_miso': 13 if ETH_ON else -1,
                       'eth_mosi': 11 if ETH_ON else -1, 'eth_cs': 10 if ETH_ON else -1, 'eth_int': 9 if ETH_ON else -1, 'eth_rst': -1},
          'pins': [['W5500 SCK', 12], ['W5500 MISO', 13], ['W5500 MOSI', 11], ['W5500 CS', 10], ['W5500 INT', 9], ['W5500 RST', -1]] if ETH_ON else []})
ETH = {'priority': 'eth_only' if MODE == 'wifi-off' else 'eth_first' if ETH_ON else 'wifi', 'mode': 'static' if MODE == 'eth-static' else 'dhcp',
       'ip': '192.168.1.60' if MODE == 'eth-static' else '', 'mask': '255.255.255.0' if MODE == 'eth-static' else '',
       'gw': '192.168.1.1' if MODE == 'eth-static' else '', 'dns_mode': 'auto', 'dns1': '', 'dns2': ''}
ETH_LINK = MODE != 'slzb-wifi'
WIFI_SET = MODE not in ('slzb', 'slzb-max', 'slzb-max-off')


def eth_status():
    if ETH['priority'] == 'wifi':
        return {'started': False, 'link': False, 'connected': False}
    if not ETH_LINK:
        return {'started': True, 'link': False, 'connected': False, 'mac': 'A1:B2:C3:D4:E5:F9'}
    ip = ETH['ip'] if ETH['mode'] == 'static' else '192.168.1.71'
    return {'started': True, 'link': True, 'connected': True, 'mac': 'A1:B2:C3:D4:E5:F9', 'speed': 100, 'full_duplex': True,
            'ip': ip, 'mask': '255.255.255.0', 'gw': '192.168.1.1', 'dns1': '192.168.1.1', 'dns2': ''}


def eth_json():
    up = 5400 if MAX and ETH_LINK else 0
    return {'available': True, 'board': BOARD['ethernet'], 'pins_set': BOARD['settings']['eth_cs'] >= 0,
            'settings': ETH, 'status': eth_status(), 'priorities': ['wifi', 'eth_first', 'eth_only'],
            # (1.3.0) the hint: an hour on the cable without a drop, on eth_first
            'up_for': up, 'drops': 0, 'eth_only_hint': bool(BOARD['ethernet'] and ETH['priority'] == 'eth_first' and up >= 3600)}


def wifi_up():
    return WIFI_SET and ETH['priority'] != 'eth_only' and not (ETH_ON and ETH_LINK)


if SLZB:
    MEM.update({'psram_free': 1770000, 'psram_total': 2097152, 'psram_largest': 1736704, 'heap_min': 1650000, 'psram_expected': 2097152})
if MODE == 'lowmem':
    MEM.update({'int_free': 30720, 'int_largest': 12288, 'int_min': 18432, 'tls_psram': False,
                'tls_alloc': "internal (this core's mbedTLS has no MBEDTLS_PLATFORM_MEMORY)",
                'warning': 'low internal RAM after NimBLE started: 30 KB free, largest block 12 KB (TLS: internal RAM)',
                'worker': 'a task per job, stack in internal RAM'})
NOW = lambda: int(time.time())

LOCKS = [
    {'id': 'front', 'name': 'Front drawer', 'sn': 'TEST0001', 'key': 'set (..3f)', 'entity': 'yeelock.front', 'problem': '', 'in_range': True},
    {'id': 'cabinet', 'name': 'Medicine cabinet', 'sn': 'TEST0002', 'key': 'set (..a1)', 'entity': 'yeelock.cabinet', 'problem': 'wrong_key', 'in_range': True},
    {'id': 'garage', 'name': 'Garage tool box', 'sn': 'TEST0003', 'key': 'set (..07)', 'entity': 'yeelock.garage', 'problem': '', 'in_range': False},
]
if MODE == 'empty':
    LOCKS = []
for _l in LOCKS:
    _l['enabled'] = True
if MODE == 'lockswitch':   # (lock switch) a fourth lock, switched off on the gateway: not described, no state
    LOCKS.append({'id': 'shed', 'name': 'Shed padlock', 'sn': 'TEST0009', 'key': 'set (..5d)', 'entity': 'yeelock.shed', 'problem': '',
                  'in_range': False, 'enabled': False})
LOCK_POSTS = []    # (lock switch) what the page sent to the lock modules' calls (read back at /test/lock_posts)
ENABLED_ITEM_FIELD = {'key': 'enabled', 'label': 'On', 'type': 'bool', 'default': True,
                      'help': 'Off: the gateway never connects to this lock (no command, no battery check) and ZIGMon does not see it '
                              'until it is on again. Its settings and keys are kept.'}
LOCK_SWITCH = {'call': 'enable', 'key': 'enabled', 'hint': 'Off: never reached and not reported to ZIGMon'}


def entity(l):
    return {'id': l['entity'], 'module': 'yeelock', 'type': 'lock', 'name': l['name'],
            'actions': ['open', 'unlock', 'lock', 'refresh'],
            'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100},
                      {'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}],
            'confirm': ['open', 'unlock']}


STATES = {
    'yeelock.front': {'available': True, 'value': 'locked', 'busy': False, 'attrs': {'battery': 87, 'rssi': -61},
                      'last': {'action': 'open', 'ok': True, 'at': NOW() - 240, 'msg': 'opened, locked again [UNLOCK_START UNLOCK_CMP LOCK_CMP]'}},
    'yeelock.cabinet': {'available': True, 'value': 'unknown', 'busy': False, 'problem': 'wrong_key', 'attrs': {'battery': 34, 'rssi': -72},
                        'last': {'action': 'check', 'ok': False, 'at': NOW() - 60, 'msg': 'reachable, but the sign key is WRONG (TX_SIGN_INVALID)', 'problem': 'wrong_key'}},
    'yeelock.garage': {'available': False, 'value': 'unknown', 'busy': False, 'attrs': {'battery': 12},
                       'last': {'action': 'refresh', 'ok': False, 'at': NOW() - 5400, 'msg': 'lock not found (in range? right serial number?)', 'problem': 'not_found'}},
}
JOBS = [
    {'id': 'j1a2b3c4', 'entity': 'yeelock.cabinet', 'action': 'check', 'status': 'done', 'ok': False, 'msg': 'reachable, but the sign key is WRONG (TX_SIGN_INVALID)', 'at': NOW() - 60},
    {'id': 'j5d6e7f8', 'entity': 'yeelock.front', 'action': 'open', 'status': 'done', 'ok': True, 'msg': 'opened, locked again', 'at': NOW() - 240},
    {'id': 'j9a0b1c2', 'entity': 'yeelock.garage', 'action': 'refresh', 'status': 'done', 'ok': False, 'msg': 'lock not found (in range? right serial number?)', 'at': NOW() - 5400},
]

SCHEMA = {
    'settings': [
        {'key': 'scan_s', 'label': 'Scan time', 'type': 'number', 'help': 'How long to look for a lock whose address is not known yet.', 'min': 2, 'max': 30, 'unit': 's'},
        {'key': 'conn_s', 'label': 'Connect timeout', 'type': 'number', 'help': 'Give up connecting after this long.', 'min': 3, 'max': 30, 'unit': 's'},
        {'key': 'battery_h', 'label': 'Battery check', 'type': 'number', 'help': "Read every lock's battery this often when idle (0 = never).", 'min': 0, 'max': 168, 'unit': 'h'}],
    'collection': {
        'key': 'locks', 'title': 'Locks', 'item': 'lock', 'max': 10, 'entity_prefix': 'yeelock.',
        'fields': [
            {'key': 'name', 'label': 'Name', 'type': 'text', 'required': True, 'max': 40, 'placeholder': 'Front drawer'},
            {'key': 'id', 'label': 'ID', 'type': 'slug', 'max': 20, 'create_only': True, 'help': 'Part of the entity id yeelock.<id>. Leave empty to derive it from the name.'},
            {'key': 'sn', 'label': 'Serial number', 'type': 'text', 'required': True, 'max': 20, 'pattern': '^(EL_)?[A-Za-z0-9]{4,20}$', 'help': "As on the lock's label, or the BLE name EL_<SN> without EL_."},
            {'key': 'key', 'label': 'BLE sign key', 'type': 'secret', 'required': True, 'max': 100, 'pattern': '^[0-9A-Fa-f :-]{16,100}$', 'help': 'ble_sign_key in hex (8-32 bytes), from yeehack fetch. Leave empty to keep the stored key.'},
            ENABLED_ITEM_FIELD],
        'discover': {'label': 'Scan for locks', 'hint': 'Nearby Yeelocks (EL_...) appear here; pick one to fill the serial number.'},
        'check': {'call': 'check', 'label': 'Check', 'hint': 'Connects, reads the battery and sends only a time sync: never unlocks.'},
        'switch': LOCK_SWITCH,
        # (lock switch) as mod_yeelock.cpp 1.2.0: the account and a key file, tabs as the Tuya locks'
        'imports': [{'call': 'cloud', 'tab': 'Yeelock account', 'button': 'Fetch my locks', 'label': 'Import from my Yeelock account',
                   'help': 'The gateway asks the Yeelock cloud (api.yeeloc.com, verified HTTPS) once for your locks and their sign keys. Your password is used for this one request and never stored. Adding a lock by hand (S/N + key) works without it.',
                   'fields': [
                       {'key': 'zone', 'label': 'Country code', 'type': 'text', 'required': True, 'max': 4, 'pattern': '^[0-9]{1,4}$', 'placeholder': '420', 'help': "Your phone's country calling code without +."},
                       {'key': 'username', 'label': 'Phone number', 'type': 'text', 'required': True, 'max': 64, 'placeholder': '123456789', 'help': 'Without the country code.'},
                       {'key': 'password', 'label': 'Yeelock password', 'type': 'password', 'required': True, 'max': 128}]},
                    {'call': 'keys', 'tab': 'Key file', 'kind': 'file', 'format': 'yeelock', 'label': 'Import a key file', 'button': 'Read the file',
                     'help': 'zigmon-yeelock-keys.json, as tools/yeelock_key_dump.py writes it on a computer from your Yeelock account (or the '
                             "cloud's own lock list: lock_name, lock_sn, ble_sign_key). It is read in this browser; only each lock's name, "
                             'serial number and sign key go to the gateway.'}]},
}
FOUND = [
    {'sn': 'TEST0001', 'label': 'EL_TEST0001', 'detail': '-61 dBm', 'rssi': -61, 'known': True, 'known_as': 'Front drawer'},
    {'sn': 'TEST0004', 'label': 'EL_TEST0004', 'detail': '-58 dBm', 'rssi': -58, 'known': False, 'in_account': 'Bedside table'},
    {'sn': 'TEST0005', 'label': 'EL_TEST0005', 'detail': '-83 dBm', 'rssi': -83, 'known': False},
]
CLOUD = [
    {'sn': 'TEST0004', 'name': 'Bedside table', 'key': 'set (..9c)', 'has_key': True, 'known': False, 'in_range': True, 'rssi': -58},
    {'sn': 'TEST0006', 'name': 'Office desk', 'key': 'set (..e2)', 'has_key': True, 'known': False, 'in_range': False},
    {'sn': 'TEST0001', 'name': 'Front drawer', 'key': 'set (..3f)', 'has_key': True, 'known': True, 'in_range': True, 'rssi': -61},
]
# (firmware 1.4.0) the Tuya locks module (MODE "tuya"): its schema as mod_tuyalock.cpp gives it; made-up uuids
BLE_TX = [9]   # (1.15.8) the Bluetooth TX power, dBm
TUYA_MOD = {'id': 'tuyalock', 'name': 'Tuya locks', 'version': '1.1.0', 'icon': 'lock'}
TUYA_SCHEMA = {
    'settings': [
        {'key': 'scan_s', 'label': 'Scan time', 'type': 'number', 'help': 'How long to look for a lock whose address is not known yet.', 'min': 3, 'max': 30, 'unit': 's'},
        {'key': 'conn_s', 'label': 'Connect timeout', 'type': 'number', 'help': 'Give up connecting after this long.', 'min': 3, 'max': 30, 'unit': 's'},
        {'key': 'battery_h', 'label': 'Battery check', 'type': 'number', 'help': "Read every lock's battery this often when idle (0 = never).", 'min': 0, 'max': 168, 'unit': 'h'}],
    'collection': {
        'key': 'locks', 'title': 'Locks', 'item': 'lock', 'max': 10, 'entity_prefix': 'tuyalock.',
        'fields': [
            {'key': 'name', 'label': 'Name', 'type': 'text', 'max': 40, 'required': True, 'placeholder': 'Bedroom drawer'},
            {'key': 'id', 'label': 'ID', 'type': 'slug', 'max': 20, 'create_only': True, 'help': 'Part of the entity id tuyalock.<id>. Leave empty to derive it from the name.'},
            {'key': 'uuid', 'label': 'UUID', 'type': 'text', 'max': 32, 'required': True, 'placeholder': 'tuya...', 'help': "The lock's uuid. Scan fills it in from the lock's advertisement; the Tuya cloud lists it too."},
            {'key': 'mac', 'label': 'Bluetooth address', 'type': 'text', 'max': 17, 'placeholder': 'aa:bb:cc:dd:ee:ff', 'help': "Optional: the lock's Bluetooth address (the Tuya cloud's \"mac\"; the import fills it in). With it the gateway finds the lock by its address, also when its advertisement does not give the uuid away."},
            {'key': 'local_key', 'label': 'Local key', 'type': 'secret', 'max': 32, 'required': True, 'help': 'local_key from the Tuya cloud (iot.tuya.com: a cloud project linked to your Smart Life account). Leave empty to keep the stored key.'},
            {'key': 'device_id', 'label': 'Device ID', 'type': 'secret', 'max': 32, 'required': True, 'help': 'The lock\'s device id ("id" in the Tuya cloud, "Virtual ID" in Smart Life). Leave empty to keep it.'},
            {'key': 'preset', 'label': 'Opens with', 'type': 'select', 'help': 'Which datapoint opens the lock. Auto picks by what the lock reports when it is checked; a check shows the datapoints it heard.',
             'options': [{'value': 'auto', 'label': 'Auto (by what the lock reports)'},
                         {'value': 'unlock_check', 'label': 'ble_unlock_check, DP 71 - furniture locks that lock themselves'},
                         {'value': 'automatic_lock', 'label': 'automatic_lock, DP 33 (state DP 47) - locks that lock and unlock'},
                         {'value': 'custom', 'label': 'Custom (the datapoints below)'}]},
            {'key': 'unlock71', 'label': 'DP 71 carries', 'type': 'select', 'help': 'What ble_unlock_check (DP 71) sends to open the lock.',
             'options': [{'value': 'auto', 'label': 'Auto (timed check when known, else empty)'}, {'value': 'empty', 'label': 'Empty (no bytes)'},
                         {'value': 'time', 'label': 'Timed check (the check code + the time now)'}, {'value': 'stored', 'label': 'Stored check (the check code + its stored key)'},
                         {'value': 'bool', 'label': 'Boolean true (as up to 1.5.7)'}]},
            {'key': 'sec_key', 'label': 'Security V2 key', 'type': 'secret', 'max': 16, 'help': "sec_key: 16 characters. Leave empty to keep it, \"-\" to forget it."},
            {'key': 'unlock_check', 'label': 'Unlock check', 'type': 'secret', 'max': 28, 'help': "The lock's ble_unlock_check from the Tuya cloud. Leave empty to keep it, \"-\" to forget it."},
            {'key': 'unlock_dp', 'label': 'Custom: unlock DP', 'type': 'number', 'min': 0, 'max': 255, 'help': 'Only with Custom: the datapoint that opens the lock.'},
            {'key': 'battery_dp', 'label': 'Battery DP', 'type': 'number', 'min': 0, 'max': 255, 'help': 'residual_electricity, usually 8; 0 = none.'},
            ENABLED_ITEM_FIELD],
        'discover': {'label': 'Scan for locks', 'hint': 'Nearby Tuya Bluetooth devices appear here with their uuid; pick one to fill it in. Touch the lock first to wake it.'},
        'check': {'call': 'check', 'label': 'Check', 'hint': 'Connects, logs in with the keys and reads the battery and the datapoints: never unlocks.'},
        'switch': LOCK_SWITCH,
        # (firmware 1.4.1) the imports: the Tuya cloud project, a key file
        'imports': [
            {'call': 'cloud', 'tab': 'Tuya cloud', 'label': 'Import from my Tuya cloud project', 'button': 'Fetch my locks',
             'help': 'Make a cloud project at iot.tuya.com once (Cloud > Development, data centre as your Smart Life account), link your '
                     'account to it by scanning the QR code under Devices > Link App Account with the Smart Life app, then copy the '
                     "project's Access ID and Access Secret here.",
             'fields': [{'key': 'region', 'label': 'Data centre', 'type': 'select',
                         'options': [{'value': v, 'label': l} for v, l in (('eu', 'Central Europe'), ('we', 'Western Europe'), ('us', 'Western America'),
                                                                           ('ue', 'Eastern America'), ('in', 'India'), ('sg', 'Singapore'), ('cn', 'China'))]},
                        {'key': 'access_id', 'label': 'Access ID', 'type': 'text', 'required': True, 'max': 64, 'pattern': '^[A-Za-z0-9]{10,64}$',
                         'help': 'Cloud project > Overview > Authorization Key.'},
                        {'key': 'access_secret', 'label': 'Access Secret', 'type': 'password', 'required': True, 'max': 64}]},
            {'call': 'keys', 'tab': 'Key file', 'kind': 'file', 'label': 'Import a key file', 'button': 'Read the file',
             'help': 'A file with the locks\' keys made on a computer: devices.json from `python -m tinytuya wizard`, the JSON the Tuya API '
                     'Explorer shows for your devices, or the Tuya lock kit\'s cloud dump.'}]},
}
TUYA_POSTS = []    # what the page sent to the import calls (the test reads it back at /test/tuya_posts)
TUYA_LOCK_CATS = {'ms', 'jtmspro', 'jtmsbh', 'gyms', 'bxx', 'mk', 'videolock', 'hotelms', 'ms_category', 'dlq_lock', 'jtms'}
TUYA_GEN = [0]
TUYA_PICK = []


def tuya_results(devs):
    """The import results as mod_tuyalock's cloudJson gives them: the locks first, keys masked, never a device id."""
    TUYA_GEN[0] += 1
    TUYA_PICK[:] = devs
    out = []
    for lock_pass in (True, False):
        for i, d in enumerate(devs):
            lock = d.get('category', '') in TUYA_LOCK_CATS
            if lock != lock_pass:
                continue
            key, uuid = d.get('local_key', ''), d.get('uuid', '')
            m = 'set (..%s)' % key[-2:] if key else 'not set'
            r = {'sn': '%d.%d' % (TUYA_GEN[0], i), 'name': d.get('name') or 'Tuya ' + d['id'][-4:], 'key': m, 'uuid': uuid,
                 'category': d.get('category', ''), 'lock': lock, 'has_key': bool(key and uuid),
                 'sub': '%s%s · %s · key %s' % (d.get('category') or '?', ' (lock)' if lock else '', uuid or 'no uuid', m),
                 'known': uuid == 'tuyafake0001box', 'in_range': uuid in ('tuyafake0001box', 'tuyafake0002new')}
            if r['known']:
                r['known_as'] = 'Bedroom box'
            if not key:
                r['why'] = 'no local_key'
            elif not uuid:
                r['why'] = 'no uuid: scan for it, then add by hand'
            out.append(r)
    return out


TUYA_CLOUD = [{'name': 'Kitchen drawer', 'id': 'bf00fakecloud0001', 'local_key': 'fakecloudkey0001', 'uuid': 'tuyafake0002new', 'category': 'ms'},
              {'name': 'Office cabinet', 'id': 'bf00fakecloud0002', 'local_key': 'fakecloudkey0002', 'uuid': '', 'category': 'jtmspro'},
              {'name': 'Desk plug', 'id': 'bf00fakecloud0003', 'local_key': 'fakecloudkey0003', 'uuid': 'tuyafakeplug003', 'category': 'cz'}]
TUYA_LOCKS = [{'id': 'box', 'name': 'Bedroom box', 'uuid': 'tuyafake0001box', 'local_key': 'set (..9f)', 'device_id': 'set (..x1)',
               'preset': 'auto', 'decided': 'unlock_check', 'heard': '8=95 21=0', 'version': 'device 1.2, protocol 3.1',
               'unlock_dp': 0, 'battery_dp': 8, 'entity': 'tuyalock.box', 'problem': '', 'in_range': True,
               'mac': 'dc:23:4f:0a:1b:2c', 'enabled': True}]
if MODE == 'lockswitch':
    TUYA_LOCKS.append({'id': 'attic', 'name': 'Attic chest', 'uuid': 'tuyafake0003off', 'local_key': 'set (..4e)', 'device_id': 'set (..x3)',
                       'preset': 'auto', 'unlock_dp': 0, 'battery_dp': 8, 'entity': 'tuyalock.attic', 'problem': '', 'in_range': False,
                       'enabled': False})
TUYA_FOUND = [
    {'sn': 'tuyafake0001box', 'label': 'tuyafake0001box', 'detail': '-60 dBm, protocol 3, paired', 'rssi': -60, 'known': True,
     'known_as': 'Bedroom box', 'fill': {'uuid': 'tuyafake0001box'}},
    {'sn': 'tuyafake0002new', 'label': 'tuyafake0002new', 'detail': '-66 dBm, protocol 3, paired', 'rssi': -66, 'known': False,
     'fill': {'uuid': 'tuyafake0002new'}},
]
TUYA_STATES = {'tuyalock.box': {'available': True, 'value': 'locked', 'busy': False, 'attrs': {'battery': 95, 'rssi': -60},
                                'last': {'action': 'check', 'ok': True, 'at': NOW() - 90,
                                         'msg': 'reachable, keys OK, battery 95 %; reports 8=95 21=0; opens with unlock_check (3.1 s)'}}}


def tuya_entity(l):
    return {'id': l['entity'], 'module': 'tuyalock', 'type': 'lock', 'name': l['name'], 'actions': ['open', 'unlock', 'refresh'],
            'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100},
                      {'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}],
            'confirm': ['open', 'unlock']}


LOG = ['     2.1 I boot: ZIGMon Gateway 1.0.3 on esp32s3 (PSRAM found)', '     2.4 I cert: certificate loaded',
       '     2.9 I modules: yeelock 1.0.0 started', '     3.0 I ble: NimBLE ready', '     4.8 I wifi: connected to "Home Wi-Fi", IP 192.168.1.50, RSSI -58 dBm',
       '     4.9 I mdns: zigmon-gw-d4e5f6.local', '    12.3 I auth: web login', '   340.2 I job: j5d6e7f8 yeelock.front open: ok - opened, locked again',
       '   902.7 W job: j1a2b3c4 yeelock.cabinet check: FAILED - reachable, but the sign key is WRONG (TX_SIGN_INVALID)',
       '   950.0 E yeelock: lock garage not found']
LOG_BASE = [40]   # (1.5.1) the number of the first line still in LOG (the ones before: gone from the ring)


# ---- (1.0.3) the Firmware page ----------------------------------------------------------------------
FW_DELAY = float(os.environ.get('FW_CHUNK_DELAY') or 0)
FW = {'running': {'version': '1.0.3', 'chip': 'esp32s3', 'build': NOW() - 3 * 86400, 'partition': 'app0', 'protocol': 1},
      'other': {'version': '1.0.2', 'build': NOW() - 30 * 86400, 'valid': True, 'partition': 'app1'},
      'state': 'idle', 'progress': 0, 'chunk': 16384, 'max_size': 3145728, 'rollback': 'nvs', 'update': None,
      'last': {'ok': True, 'msg': 'firmware 1.0.3 confirmed (Wi-Fi and HTTPS are up)', 'at': NOW() - 3 * 86400 + 40},
      'offer': [
          {'version': '1.0.4', 'chip': 'esp32s3', 'build': NOW() - 86400, 'size': 1318912, 'sha256': '9f2c' + 'a1' * 30,
           'notes': 'Firmware updates from ZIGMon: install, roll back, downgrade.\nRemote configuration of every setting.\n'
                    'Fixes the second LED staying lit after Identify.'},
          {'version': '1.0.3', 'chip': 'esp32s3', 'build': NOW() - 3 * 86400, 'size': 1306624, 'sha256': '41d0' + 'b7' * 30, 'notes': ''},
          {'version': '1.0.2', 'chip': 'esp32s3', 'build': NOW() - 30 * 86400, 'size': 1271808, 'sha256': 'c3e9' + '5d' * 30,
           'notes': 'Network page, memory diagnostics, the second LED.'},
          {'version': '1.0.4', 'chip': 'esp32c3', 'build': NOW() - 86400, 'size': 1190000, 'sha256': '77aa' + '00' * 30, 'notes': ''}],
      'request': None}
FW['running']['board'] = BOARD['id']   # (the board profiles) GET /fw's running.board
if MAX:   # (1.3.0) flashed with SLZB OS's own web page: SLZB OS is still in the other slot
    FW['running'].update(version='1.3.0', build=NOW() - 86400)
    FW.update(other={'version': 'vb01dda1', 'build': 0, 'valid': True, 'partition': 'app1', 'checked': True, 'image': 4404016,
                     'zigmon': False, 'foreign': True, 'foreign_version': 'vb01dda1'},
              max_size=0x650000, last=None, offer=[])
FWX = {'data': bytearray(), 'want': '', 'until': 0.0, 'reboot_until': 0.0, 'next': None}
if MODE == 'fw-receiving':
    FW.update({'state': 'receiving', 'update': {'version': '1.0.4', 'size': 1318912, 'received': 606208, 'by': 'zigmon', 'downgrade': False},
               'other': {'version': '', 'build': 0, 'valid': False, 'partition': 'app1'}})
if MODE == 'fw-pending':
    FW.update({'state': 'pending_verify', 'running': dict(FW['running'], version='1.0.4', build=NOW() - 86400, partition='app1'),
               'other': {'version': '1.0.3', 'build': NOW() - 3 * 86400, 'valid': True, 'partition': 'app0'},
               'last': {'ok': True, 'msg': 'firmware 1.0.4 installed from ZIGMon: restarting into it (on trial for 120 s)', 'at': NOW() - 30}})
    FWX['until'] = time.time() + 87
if MODE == 'fw-request':
    FW['request'] = {'version': '1.0.4', 'at': NOW() - 25, 'by': 'web', '_mono': time.time() - 25}
# (1.3.3) ZIGMon's answer to the install request (core_reqanswer): none for 3 minutes; refused, not allowed (kept for Send now)
if MODE == 'fw-req-noanswer':
    FW['request'] = {'version': '1.0.4', 'at': NOW() - 180, 'by': 'web', '_mono': time.time() - 180}
if MODE == 'fw-req-admin':
    FW['request'] = {'version': '1.0.4', 'at': NOW() - 6, 'by': 'web', '_mono': time.time() - 6,
                     '_answer': webmock_efr32modes.REQ_ANSWERS['efr32-req-admin']}
if MODE == 'fw-none':
    FW['offer'] = []
if MODE == 'fw-nota':
    FW.update({'other': None, 'max_size': 0, 'offer': []})
# (5.62) "fw-6mb": a gateway on the sketch's own partitions.csv (2 x 6 MB app slots), the layout every gateway is
# moved to; the default state stays the old "16M Flash (3MB APP/9.9MB FATFS)" one
SLOT6 = MODE == 'fw-6mb'
if SLOT6:
    FW['max_size'] = 0x600000


def fw_status():
    now = time.time()
    if FW['state'] == 'rebooting' and now >= FWX['reboot_until']:
        nxt = FWX['next']
        old = FW['running']
        FW['other'] = {'version': old['version'], 'build': old['build'], 'valid': True, 'partition': old['partition']}
        FW['running'] = dict(old, version=nxt['version'], build=nxt['build'], partition='app1' if old['partition'] == 'app0' else 'app0')
        FW['state'], FW['update'] = 'pending_verify', None
        FW['last'] = {'ok': True, 'msg': 'firmware %s installed from the web UI: restarting into it (on trial for 120 s)' % nxt['version'],
                      'at': NOW()}
        FWX['until'] = now + 120
    if FW['state'] == 'pending_verify':
        left = int(FWX['until'] - now)
        if left <= 0:
            FW['state'] = 'idle'
            FW['last'] = {'ok': True, 'msg': 'firmware %s confirmed (Wi-Fi and HTTPS are up)' % FW['running']['version'], 'at': NOW()}
        FW['pending_left'] = max(0, left)
    if FW['state'] != 'pending_verify':
        FW.pop('pending_left', None)
    if FW['update']:
        FW['progress'] = min(99, FW['update']['received'] * 100 // FW['update']['size'])
    else:
        FW['progress'] = 100 if FW['state'] != 'idle' else 0
    return dict(FW, ok=True, request=webmock_efr32modes.req_view(FW.get('request')))   # (1.3.3) its answer, its view


# (1.1.1) the flash and its partitions (core_storage.cpp): the old 16 MB scheme,
# "16M Flash (3MB APP/9.9MB FATFS)" (app3M_fat9M_16MB.csv), the app slots following FW; (5.62) "fw-6mb" the
# sketch's partitions.csv (2 x 6 MB app slots, a smaller FAT).
IMAGE_SIZES = {'1.0.2': 1271808, '1.0.3': 1306624, '1.0.4': 1318912, '1.1.0': 1997472, '1.1.1': 2009440, '1.3.0': 2310144,
               'vb01dda1': 4404016}
# (1.3.0) the data partition (core_datafs.h) and the core dump SLZB OS left
DATAFS = {'on': MODE == 'slzb-max', 'queue': 37, 'log': 183552}
COREDUMP = {'present': MAX, 'size': 51236}


def slzb_storage():
    """(1.3.0) SMLIGHT's own partition table, as SLZB OS left it (our image flashed into app0)."""
    run, oth = FW['running'], FW['other']
    parts = [{'label': 'nvs', 'type': 'data', 'subtype': 'nvs', 'kind': 'nvs', 'offset': 0x9000, 'size': 0x5000},
             {'label': 'otadata', 'type': 'data', 'subtype': 'ota', 'kind': 'otadata', 'offset': 0xe000, 'size': 0x2000},
             {'label': 'app0', 'type': 'app', 'subtype': 'ota_0', 'kind': 'app', 'offset': 0x10000, 'size': 0x650000, 'running': True, 'boot': True,
              'next': False, 'version': run['version'], 'image': IMAGE_SIZES['1.3.0'], 'state': 'valid'},
             {'label': 'app1', 'type': 'app', 'subtype': 'ota_1', 'kind': 'app', 'offset': 0x660000, 'size': 0x650000, 'running': False, 'boot': False,
              'next': True, 'version': oth['version'], 'image': oth.get('image') or 0, 'state': 'valid'},
             {'label': 'spiffs', 'type': 'data', 'subtype': 'spiffs', 'kind': 'fs', 'offset': 0xCB0000, 'size': 0x340000, 'fs': 'SPIFFS',
              'mounted': DATAFS['on'], **({'used_as': 'LittleFS'} if DATAFS['on'] else {})},
             {'label': 'coredump', 'type': 'data', 'subtype': 'coredump', 'kind': 'coredump', 'offset': 0xFF0000, 'size': 0x10000}]
    nvs = {'label': 'nvs', 'used': 391, 'free': 239, 'available': 113, 'total': 630, 'namespaces': 14, 'used_pct': 62}
    data = {'label': 'spiffs', 'fs': 'LittleFS', 'size': 0x340000, 'enabled': DATAFS['on'], 'state': 'mounted' if DATAFS['on'] else 'off'}
    if DATAFS['on']:
        data.update(total=3301376, used=618496, log_bytes=DATAFS['log'],
                    queue={'count': DATAFS['queue'], 'bytes': DATAFS['queue'] * 412, 'dropped': 0, 'first': 1204, 'last': 1204 + DATAFS['queue'] - 1,
                           'away': DATAFS['queue'] > 0})
    return {'flash': {'size': 16777216, 'mode': 'DIO', 'speed': 80000000, 'source': 'bootloader', 'header_size': 16777216},
            'partitions': parts, 'nvs': nvs, 'data': data}


def storage():
    if SLZB:
        return slzb_storage()
    run, oth = FW['running'], FW['other']
    upd = FW['state'] in ('receiving', 'verifying')
    parts = [{'label': 'nvs', 'type': 'data', 'subtype': 'nvs', 'kind': 'nvs', 'offset': 0x9000, 'size': 0x5000},
             {'label': 'otadata', 'type': 'data', 'subtype': 'ota', 'kind': 'otadata', 'offset': 0xe000, 'size': 0x2000}]
    slot = 0x600000 if SLOT6 else 0x300000
    for k, label in enumerate(('app0', 'app1')):
        x = {'label': label, 'type': 'app', 'subtype': 'ota_%d' % k, 'kind': 'app', 'offset': 0x10000 + k * slot, 'size': slot}
        if label == run['partition']:
            x.update(running=True, boot=FW['state'] != 'rebooting', next=False, version=run['version'],
                     image=IMAGE_SIZES.get(run['version'], 1990000), state='pending_verify' if FW['state'] == 'pending_verify' else 'valid')
        elif oth is None and MODE == 'fw-nota':
            continue
        else:
            ver = (oth or {}).get('version', '')
            x.update(running=False, boot=FW['state'] == 'rebooting', next=True, version='' if upd else ver,
                     image=0 if upd or not ver else IMAGE_SIZES.get(ver, 1300000),
                     state='empty' if upd or not ver else 'valid' if oth.get('valid') else 'invalid')
        parts.append(x)
    if MODE == 'fw-nota':      # one app partition, no OTA: the factory slot
        parts[-1].update(label='factory', subtype='factory', size=0x600000)
        parts += [{'label': 'spiffs', 'type': 'data', 'subtype': 'spiffs', 'kind': 'fs', 'offset': 0x610000, 'size': 0x9E0000, 'fs': 'SPIFFS', 'mounted': False}]
    elif SLOT6:
        parts.append({'label': 'ffat', 'type': 'data', 'subtype': 'fat', 'kind': 'fs', 'offset': 0xC10000, 'size': 0x3E0000, 'fs': 'FAT', 'mounted': False})
    else:
        parts.append({'label': 'ffat', 'type': 'data', 'subtype': 'fat', 'kind': 'fs', 'offset': 0x610000, 'size': 0x9E0000, 'fs': 'FAT', 'mounted': False})
    parts.append({'label': 'coredump', 'type': 'data', 'subtype': 'coredump', 'kind': 'coredump', 'offset': 0xFF0000, 'size': 0x10000})
    # 5 pages of 126 entries; one page is kept free for garbage collection
    nvs = {'label': 'nvs', 'used': 214, 'free': 416, 'available': 290, 'total': 630, 'namespaces': 9, 'used_pct': 34}
    if MODE == 'lowmem':
        nvs.update(used=571, free=59, available=0, used_pct=91)
    return {'flash': {'size': 16777216, 'mode': 'QIO', 'speed': 80000000, 'source': 'bootloader'}, 'partitions': parts, 'nvs': nvs,
            'data': {'label': 'spiffs' if MODE == 'fw-nota' else 'ffat', 'fs': 'LittleFS' if MODE == 'fw-nota' else 'FAT',
                     'size': 0x3E0000 if SLOT6 else 0x9E0000,
                     'enabled': False, 'state': 'off'}}


# (1.1.0) updates from GitHub (core_ghupdate.cpp): off by default; "fw-github" has them on and a newer
# version seen, "fw-github-error" on with a refused signature. A check takes 2 s here, a download ~8 s.
GH_DEFAULT = 'https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/'
GH = {'enabled': MODE in ('fw-github', 'fw-github-error'), 'url': GH_DEFAULT, 'default_url': GH_DEFAULT,
      'available': True, 'state': 'idle', 'chip': 'esp32s3', 'latest': None}
GH_NEWER = {'version': '1.1.1', 'for_this_chip': True, 'size': 1987312, 'build': NOW() - 2 * 86400,
            'sha256': '5be0' + 'c4' * 30, 'file': 'ZigmonGateway-1.1.1-esp32s3.bin'}
GHX = {'until': 0.0, 'install': False, 'fail': MODE == 'fw-github-error'}
if MODE == 'fw-github':
    GH['latest'] = dict(GH_NEWER, offer='newer', checked_at=NOW() - 600, checked_ago=600)
if MODE == 'fw-github-error':
    GH.update(error='firmware.json is not signed by the ZIGMon release key: refused', error_at=NOW() - 40)
# (1.3.1) the EFR32 states: updates from GitHub on (their radio page lists the signed release's images); the radio images'
# own source (github_radio_url, "" the gateway's) shared with webmock_efr32 / webmock_efr32modes
if MODE in webmock_efr32.MODES:
    GH['enabled'] = True
GH['radio_url'] = ''
webmock_efr32modes.GH = GH


def gh_status():
    now = time.time()
    if GH['state'] == 'checking' and now >= GHX['until']:
        if GHX['fail']:
            GH.update(state='idle', error='firmware.json is not signed by the ZIGMon release key: refused', error_at=NOW())
        elif GHX['install']:
            GH.update(state='downloading', progress={'received': 0, 'size': GH_NEWER['size']})
            FW['state'] = 'receiving'
            FW['update'] = {'version': GH_NEWER['version'], 'size': GH_NEWER['size'], 'received': 0, 'by': 'github', 'downgrade': False}
            GHX['until'] = now + 8
        else:
            GH.update(state='idle', latest=dict(GH_NEWER, offer='newer', checked_at=NOW(), checked_ago=0))
    if GH['state'] == 'downloading':
        left = max(0.0, GHX['until'] - now)
        got = int(GH_NEWER['size'] * (1 - left / 8))
        GH['progress']['received'] = got
        if FW['update']:
            FW['update']['received'] = got
        if left <= 0:
            GH['state'] = 'idle'
            GH.pop('progress', None)
            FW['state'] = 'rebooting'
            FWX['next'], FWX['reboot_until'] = {'version': GH_NEWER['version'], 'build': GH_NEWER['build']}, now + 6
    return dict(GH, running=FW['running']['version'])


def gh_api(p, body):
    if p == '':
        return 200, dict(gh_status(), ok=True)
    if p == '/settings':
        if isinstance(body.get('github'), bool):
            GH['enabled'] = body['github']
        if 'github_url' in body:
            u = str(body['github_url'] or '')
            u = GH_DEFAULT if u in ('', 'default') else u
            if not re.match(r'^https://[^/@\s]+/\S*/$', u):
                return 400, {'ok': False, 'error': 'github_url: it must start with https:// and end with /'}
            GH['url'], GH['latest'] = u, None
        if 'github_radio_url' in body:            # (1.3.1) the radio images' own source: "" / "default" the gateway's
            u = body['github_radio_url']
            if not isinstance(u, str):
                return 400, {'ok': False, 'error': 'github_radio_url: a URL'}
            u = '' if u in ('', 'default') else u
            if u and (not re.match(r'^https://[^/@\s?#]+/[^\s?#]*/$', u) or len(u) > 160):
                return 400, {'ok': False, 'error': 'github_radio_url: it must start with https:// and end with /'}
            GH['radio_url'] = u
        return 200, dict(gh_status(), ok=True)
    if p in ('/check', '/install'):
        if not GH['enabled']:
            return 409, {'ok': False, 'error': 'updates from GitHub are off: switch them on first (Firmware, Updates from GitHub)'}
        if GH['state'] != 'idle' or FW['state'] != 'idle':
            return 409, {'ok': False, 'error': 'a GitHub check or install is already running'}
        GH.update(state='checking')
        GH.pop('error', None)
        GHX['until'], GHX['install'] = time.time() + 2, p == '/install'
        return 200, dict(gh_status(), ok=True)
    return 404, {'ok': False, 'error': 'not found'}


def fw_api(p, body, raw=None, query=''):
    """(status, answer) of /api/fw*, as the gateway (core_ota.cpp) answers."""
    run = FW['running']
    if p == '/fw':
        gh_status()
        return 200, fw_status()
    if p == '/fw/github' or p.startswith('/fw/github/'):
        return gh_api(p[len('/fw/github'):], body or {})
    if p == '/fw/begin':
        if FW['state'] != 'idle':
            return 409, {'ok': False, 'error': 'an update is already in progress (%s)' % FW['state']}
        v, size = body.get('version'), body.get('size')
        if mockesp.version_tuple(v) is None or not isinstance(size, int) or not 4096 <= size <= FW['max_size']:
            return 400, {'ok': False, 'error': 'size or version not valid'}
        if mockesp.version_tuple(v) < mockesp.version_tuple(run['version']) and not body.get('downgrade'):
            return 400, {'ok': False, 'error': '%s is older than the running %s: a downgrade must be asked for' % (v, run['version']),
                         'downgrade_required': True}
        FW['state'] = 'receiving'
        FW['update'] = {'version': v, 'size': size, 'received': 0, 'by': 'web', 'downgrade': bool(body.get('downgrade'))}
        FW['request'] = None
        FWX['data'], FWX['want'] = bytearray(), body.get('sha256', '')
        return 200, {'ok': True, 'chunk': 16384}
    if p == '/fw/chunk':
        if FW['state'] != 'receiving':
            return 409, {'ok': False, 'error': 'no update in progress: begin first'}
        m = re.search(r'offset=(\d+)', query)
        off = int(m.group(1)) if m else -1
        if off != len(FWX['data']):
            return 409, {'ok': False, 'error': 'wrong offset', 'expect': len(FWX['data'])}
        if off == 0:
            why = mockesp.image_problem(raw[:36], run['chip'])
            if why:
                FW['state'], FW['update'] = 'idle', None
                return 400, {'ok': False, 'error': why}
        time.sleep(FW_DELAY)
        FWX['data'] += raw
        FW['update']['received'] = len(FWX['data'])
        return 200, {'ok': True, 'received': len(FWX['data'])}
    if p == '/fw/finish':
        mk = mockesp.find_marker(FWX['data'])
        why = ('the SHA-256 of the image does not match the one announced' if hashlib.sha256(FWX['data']).hexdigest() != FWX['want'] else
               'not a ZIGMon Gateway firmware (no ZGWFW1 marker in the image)' if not mk else '')
        if why:
            FW['state'], FW['update'] = 'idle', None
            FW['last'] = {'ok': False, 'msg': 'update failed: ' + why, 'at': NOW()}
            return 400, {'ok': False, 'error': why}
        FW['state'] = 'rebooting'
        FWX['next'], FWX['reboot_until'] = mk, time.time() + 6
        return 200, {'ok': True, 'rebooting': True}
    if p == '/fw/abort':
        if FW['state'] == 'receiving':
            FW['state'], FW['update'] = 'idle', None
            FW['last'] = {'ok': False, 'msg': 'update abandoned: aborted (the web UI)', 'at': NOW()}
        return 200, {'ok': True}
    if p == '/fw/rollback':
        oth = FW['other']
        if not oth or not oth['valid']:
            return 409, {'ok': False, 'error': 'the other partition holds no valid firmware'}
        FW['state'] = 'rebooting'
        FWX['next'], FWX['reboot_until'] = {'version': oth['version'], 'build': oth['build']}, time.time() + 6
        return 200, {'ok': True, 'rebooting': True}
    if p == '/fw/mark-valid':
        if FW['state'] != 'pending_verify':
            return 409, {'ok': False, 'error': 'nothing to confirm: the running firmware is not on trial'}
        FW['state'] = 'idle'
        FW['last'] = {'ok': True, 'msg': 'firmware %s confirmed (the web UI)' % run['version'], 'at': NOW()}
        return 200, fw_status()
    if p == '/fw/request':
        if not any(o['version'] == body.get('version') and o['chip'] == run['chip'] for o in FW['offer']):
            return 404, {'ok': False, 'error': 'ZIGMon does not offer that version for this chip'}
        FW['request'] = {'version': body['version'], 'at': NOW(), 'by': 'web', '_mono': time.time()}
        return 200, fw_status()
    if p == '/fw/request/again':   # (1.3.3)
        if not FW.get('request'):
            return 409, {'ok': False, 'error': 'nothing is asked of ZIGMon now'}
        FW['request'].update(at=max(NOW(), FW['request']['at'] + 1), _mono=time.time(), _answer=None)
        return 200, fw_status()
    if p == '/fw/request/cancel':
        FW['request'] = None
        return 200, fw_status()
    return 404, {'ok': False, 'error': 'not found'}


LED_MOD = {'id': 'led', 'name': 'Status LED', 'version': '1.0.0', 'icon': 'bolt',
           'overview': {'text': 'Off, GPIO 48', 'level': 'info'}}
COLOURS = ['off', 'white', 'red', 'green', 'blue', 'yellow', 'cyan', 'magenta', 'orange']
LED2 = {'pin': 2 if MODE == 'led2' else -1, 'low': False, 'mode': 'status' if MODE == 'led2' else 'off'}
LED = {'mode': 'manual' if MODE == 'led2' else 'off', 'color': 'cyan' if MODE == 'led2' else 'white', 'brightness': 48 if MODE == 'led2' else 32, 'pin': 48}
FIND = {'start': 0.0, 'stopped': True, 'step': 2.0}   # step: seconds per GPIO (the screenshots shorten it)
if SLZB:   # (the board profiles) no WS2812; LED1 (GPIO 46, active low) shows the status
    LED.update(pin=-1)
    LED2.update(pin=46, low=True, mode='status')
    LED_MOD['overview'] = {'text': 'LED1 (status): status, LED2: link', 'level': 'ok'}
LINK = {'mode': 'link'}   # (1.3.0) the board's link LED (the SLZB's LED2)
FIND_PINS = [1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47]
LED_ENTS = [
    {'id': 'led.status', 'module': 'led', 'type': 'switch', 'name': 'Status LED', 'actions': ['on', 'off'],
     'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'string'}, {'key': 'color', 'label': 'Colour', 'type': 'string'},
               {'key': 'brightness', 'label': 'Brightness', 'type': 'number'}, {'key': 'pin', 'label': 'GPIO', 'type': 'number'},
               {'key': 'identify', 'label': 'Identify', 'type': 'number', 'unit': 's'}]},
    {'id': 'led.mode', 'module': 'led', 'type': 'select', 'name': 'LED mode', 'actions': ['set'], 'options': ['off', 'status', 'manual']},
    {'id': 'led.color', 'module': 'led', 'type': 'select', 'name': 'LED colour', 'actions': ['set'], 'options': COLOURS},
    {'id': 'led.brightness', 'module': 'led', 'type': 'number', 'name': 'LED brightness', 'actions': ['set'], 'min': 1, 'max': 255, 'step': 1},
    {'id': 'led.red', 'module': 'led', 'type': 'switch', 'name': 'Second LED', 'actions': ['on', 'off'],
     'attrs': [{'key': 'mode', 'label': 'Mode', 'type': 'string'}, {'key': 'pin', 'label': 'GPIO', 'type': 'number'},
               {'key': 'active_low', 'label': 'Active low', 'type': 'bool'}]},
    {'id': 'led.red_mode', 'module': 'led', 'type': 'select', 'name': 'Second LED mode', 'actions': ['set'], 'options': ['off', 'on', 'status', 'identify']}]
if SLZB:   # (1.3.0) the board's names, its link LED
    LED_ENTS[4] = dict(LED_ENTS[4], name='LED1 (status)')
    LED_ENTS[5] = dict(LED_ENTS[5], name='LED1 (status) mode')
    LED_ENTS.append({'id': 'led.link', 'module': 'led', 'type': 'select', 'name': 'LED2 (link) mode', 'actions': ['set'],
                     'options': ['link', 'off', 'on', 'status', 'identify']})
IDENT = {'until': 0}


def led_states():
    ok, ok2 = LED['pin'] >= 0, LED2['pin'] >= 0
    return {
        'led.status': {'available': ok, 'value': 'off' if LED['mode'] == 'off' else 'on', 'busy': False, 'last': None,
                       'attrs': {'mode': LED['mode'], 'color': LED['color'], 'brightness': LED['brightness'], 'pin': LED['pin'],
                                 'identify': max(0, IDENT['until'] - NOW())}},
        'led.mode': {'available': ok, 'value': LED['mode'], 'busy': False, 'last': None},
        'led.color': {'available': ok, 'value': LED['color'] if LED['mode'] == 'manual' else 'off', 'busy': False, 'last': None},
        'led.brightness': {'available': ok, 'value': LED['brightness'], 'busy': False, 'last': None},
        'led.red': {'available': ok2, 'value': 'off' if LED2['mode'] == 'off' else 'on', 'busy': False, 'last': None,
                    'attrs': {'mode': LED2['mode'], 'pin': LED2['pin'], 'active_low': LED2['low']}},
        'led.red_mode': {'available': ok2, 'value': LED2['mode'], 'busy': False, 'last': None},
        **({'led.link': {'available': True, 'value': LINK['mode'], 'busy': False, 'last': None}} if SLZB else {})}


def led_command(eid, action, args):
    v = (args or {}).get('value')
    if eid == 'led.status':
        LED['mode'] = 'manual' if action == 'on' else 'off'
    elif eid == 'led.mode':
        LED['mode'] = v
    elif eid == 'led.color':
        if v == 'off':
            LED['mode'] = 'off'
        else:
            LED['color'], LED['mode'] = v, 'manual'
    elif eid == 'led.brightness':
        LED['brightness'] = int(v)
    elif eid == 'led.red':
        LED2['mode'] = 'on' if action == 'on' else 'off'
    elif eid == 'led.red_mode':
        LED2['mode'] = v
    elif eid == 'led.link':
        LINK['mode'] = v
    elif eid in DEMO_STATES:
        DEMO_STATES[eid]['value'] = v if v is not None else action


def find_state():
    i = int((time.time() - FIND['start']) / FIND['step']) if not FIND['stopped'] else -1
    if i >= len(FIND_PINS):
        i = -1
    left = max(0, int((FIND['start'] + FIND['step'] * len(FIND_PINS) - time.time()) * 1000)) if i >= 0 else 0
    return {'running': i >= 0, 'pin': FIND_PINS[i] if i >= 0 else -1, 'index': i, 'count': len(FIND_PINS),
            'step_ms': 2000, 'left_ms': left, 'pins': FIND_PINS}


# "generic": a demo module whose entities use the generic cards (switch, select, number, sensor)
DEMO_MOD = {'id': 'demo', 'name': 'Demo relays', 'version': '0.1.0', 'icon': 'switch', 'overview': {'text': '2 outputs', 'level': 'ok'}}
DEMO_ENTS = [
    {'id': 'demo.pump', 'module': 'demo', 'type': 'switch', 'name': 'Garden pump', 'actions': ['on', 'off']},
    {'id': 'demo.fan', 'module': 'demo', 'type': 'select', 'name': 'Fan speed', 'actions': ['set'], 'options': ['off', 'low', 'high']},
    {'id': 'demo.scene', 'module': 'demo', 'type': 'select', 'name': 'Scene', 'actions': ['set'],
     'options': [{'value': 'day', 'label': 'Day'}, {'value': 'evening', 'label': 'Evening'}, {'value': 'night', 'label': 'Night'},
                 {'value': 'away', 'label': 'Away'}, {'value': 'party', 'label': 'Party lights'}]},
    {'id': 'demo.level', 'module': 'demo', 'type': 'number', 'name': 'Dimmer', 'actions': ['set'], 'min': 0, 'max': 100, 'step': 5},
    {'id': 'demo.temp', 'module': 'demo', 'type': 'sensor', 'name': 'Water temperature', 'actions': []}]
DEMO_STATES = {
    'demo.pump': {'available': True, 'value': 'on', 'busy': False, 'last': None},
    'demo.fan': {'available': True, 'value': 'low', 'busy': False, 'last': None},
    'demo.scene': {'available': True, 'value': 'evening', 'busy': False, 'last': None},
    'demo.level': {'available': True, 'value': 40, 'busy': False, 'last': None},
    'demo.temp': {'available': True, 'value': '18.5 °C', 'busy': False, 'last': None}}
LED_SCHEMA = {'settings': [
    {'key': 'pin', 'label': 'GPIO', 'type': 'number', 'min': -1, 'max': 48,
     'help': "The LED's data pin: 48 on the ESP32-S3-DevKitC-1 and most N16R8 boards, 38 on some revisions and clones. -1 = no LED."},
    {'key': 'mode', 'label': 'Mode', 'type': 'select', 'options': [{'value': 'off', 'label': 'Off'}, {'value': 'status', 'label': 'Status'},
                                                                   {'value': 'manual', 'label': 'Manual'}]},
    {'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'min': 1, 'max': 255},
    {'key': 'color', 'label': 'Manual colour', 'type': 'select', 'options': [{'value': c, 'label': c} for c in COLOURS[1:]]},
    {'key': 'test', 'label': 'Test colour', 'type': 'select', 'help': 'Shown for 3 s when you save, to check the pin. If nothing lights, try GPIO 38 (or 48).',
     'options': [{'value': '', 'label': '(none)'}] + [{'value': c, 'label': c} for c in COLOURS[1:]]},
    {'key': 'pin2', 'label': 'Second LED GPIO', 'type': 'number', 'min': -1, 'max': 48,
     'help': 'A plain (single-colour) LED on a GPIO, -1 = none. On most ESP32-S3 N16R8 boards the red LED is the power LED and no GPIO switches it.'},
    {'key': 'pin2_active_low', 'label': 'Second LED is active low', 'type': 'bool'},
    {'key': 'mode2', 'label': 'Second LED mode', 'type': 'select', 'options': [{'value': 'off', 'label': 'Off'}, {'value': 'on', 'label': 'On'},
                                                                               {'value': 'status', 'label': 'Status'}, {'value': 'identify', 'label': 'Identify'}]}]}


if SLZB:   # (1.3.0) no WS2812: the board's own LEDs only (mod_led.cpp boardSchema)
    LED_SCHEMA = {'rgb': False, 'board_leds': [
        {'key': 'led1', 'name': 'LED1 (status)', 'pin': 46, 'active_low': True, 'role': 'status', 'setting': 'mode2'},
        {'key': 'led2', 'name': 'LED2 (link)', 'pin': 45, 'active_low': True, 'role': 'link', 'setting': 'link_mode'}],
        'settings': [
        {'key': 'mode2', 'label': 'LED1 (status) mode', 'type': 'select', 'help': 'GPIO 46, active low. Status: slow blink while connecting, a flash for a job, fast blink on an error, steady when all is well.',
         'options': [{'value': 'off', 'label': 'Off'}, {'value': 'on', 'label': 'On'}, {'value': 'status', 'label': 'Status'}, {'value': 'identify', 'label': 'Identify'}]},
        {'key': 'link_mode', 'label': 'LED2 (link) mode', 'type': 'select', 'help': 'GPIO 45. Link: lit while the Ethernet cable has a link (the default).',
         'options': [{'value': v, 'label': l} for v, l in (('link', 'Ethernet link'), ('off', 'Off'), ('on', 'On'), ('status', 'Status'), ('identify', 'Identify'))]}]}
else:
    LED_SCHEMA = dict(LED_SCHEMA, rgb=True, board_leds=[])


# ---- (1.3.0) the board button and gateway health (generic module pages) ----
BTN_MOD = {'id': 'button', 'name': 'Board button', 'version': '1.0.0', 'icon': 'switch'}
HEALTH_MOD = {'id': 'health', 'name': 'Gateway health', 'version': '1.0.0', 'icon': 'thermo'}
BTN = {'press': 'double_press' if MAX else None, 'presses': 14 if MAX else 0, 'at': NOW() - 340 if MAX else None}
BTN_SET = {'pin': 0, 'active_low': True, 'on_press': 'none', 'on_double': 'led_toggle', 'on_long': 'identify', 'reboot_hold': True, 'factory_hold': False}
ACTS = [{'value': 'none', 'label': 'Nothing'}, {'value': 'identify', 'label': 'Identify (blink)'}, {'value': 'led_toggle', 'label': 'Toggle the status LED'}]
BTN_SCHEMA = {'board_button': True, 'board_pin': 0, 'settings': [
    {'key': 'pin', 'label': 'GPIO', 'type': 'number', 'min': -1, 'max': 48, 'help': "The SLZB-06Mg26U's button is GPIO 0. -1 = none." if SLZB else
     'GPIO 0 is the BOOT button of the ESP32-S3-DevKitC (keep it released while the board powers up: held, it starts the download mode). -1 = none.'},
    {'key': 'active_low', 'label': 'Pressed = LOW', 'type': 'bool', 'help': 'A button to ground with the pull-up (the BOOT button): on.'},
    {'key': 'on_press', 'label': 'A press', 'type': 'select', 'options': ACTS, 'help': 'What a single press does on the gateway (it is a ZIGMon event either way).'},
    {'key': 'on_double', 'label': 'A double press', 'type': 'select', 'options': ACTS},
    {'key': 'on_long', 'label': 'A long press (0.8 s)', 'type': 'select', 'options': ACTS},
    {'key': 'reboot_hold', 'label': 'Restart on a 10 s hold', 'type': 'bool', 'help': 'Held 10 s (the LED blinks and counts down) and let go: the gateway restarts.'},
    {'key': 'factory_hold', 'label': 'Factory reset on a 20 s hold', 'type': 'bool',
     'help': 'Held 20 s (past the countdown, the LED flashes fast) and let go: every setting, the pairing and the password are erased. Off by default.'}]}
BTN_ENTS = [{'id': 'button.boot', 'module': 'button', 'type': 'button', 'input': True, 'name': 'Gateway button' if SLZB else 'BOOT button', 'actions': [],
             'presses': ['press', 'double_press', 'triple_press', 'long_press'],
             'attrs': [{'key': 'press', 'label': 'Last press', 'type': 'string'}, {'key': 'presses', 'label': 'Presses', 'type': 'number'},
                       {'key': 'at', 'label': 'Pressed at', 'type': 'number', 'unit': 's'}], 'confirm': []}]
HEALTH_SET = {'diagnostics': MAX}
HEALTH_ENTS = [{'id': 'health.temperature', 'module': 'health', 'type': 'sensor', 'name': 'Gateway chip temperature', 'unit': '°C', 'device_class': 'temperature',
                'actions': [], 'attrs': [{'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': '°C'}], 'confirm': []},
               {'id': 'health.diag', 'module': 'health', 'type': 'sensor', 'name': 'Gateway diagnostics', 'unit': 'KB', 'diagnostic': True, 'actions': [],
                'attrs': [{'key': k, 'label': l, 'type': 'number', 'unit': u} for k, l, u in (('uptime', 'Uptime', 's'), ('heap_free', 'Free internal RAM', 'B'),
                          ('heap_min', 'Least free internal RAM', 'B'), ('psram_free', 'Free PSRAM', 'B'), ('rssi', 'Wi-Fi signal', 'dBm'), ('link_mbps', 'Ethernet speed', 'Mbit/s'))],
                'confirm': []}]


def btn_states():
    return {'button.boot': {'available': True, 'value': BTN['press'], 'busy': False, 'last': None,
                            'attrs': {'press': BTN['press'], 'presses': BTN['presses'], 'at': BTN['at']}}}


def health_states():
    out = {'health.temperature': {'available': True, 'value': 47.3, 'busy': False, 'last': None, 'attrs': {'temperature': 47.3}}}
    if HEALTH_SET['diagnostics']:
        out['health.diag'] = {'available': True, 'value': 151, 'busy': False, 'last': None,
                              'attrs': {'uptime': 93784, 'heap_free': 154624, 'heap_min': 121344, 'psram_free': 1950000, 'rssi': None,
                                        'link_mbps': 100 if SLZB else None}}
    return out


def small_module(p, body):
    """(1.3.0) /m/button and /m/health: generic module pages."""
    for mid, mod, schema, sets, ents, states in (('button', BTN_MOD, BTN_SCHEMA, BTN_SET, lambda: BTN_ENTS, btn_states),
                                                 ('health', HEALTH_MOD, {'chip_temp': True, 'settings': [
                                                     {'key': 'diagnostics', 'label': 'Diagnostics', 'type': 'bool',
                                                      'help': 'A second sensor for ZIGMon: uptime, free memory, the Wi-Fi signal or the Ethernet speed (every 5 minutes).'}]},
                                                  HEALTH_SET, lambda: HEALTH_ENTS if HEALTH_SET['diagnostics'] else HEALTH_ENTS[:1], health_states)):
        if p == '/m/' + mid and body is None:
            return 200, module_answer({'ok': True, 'module': dict(mod), 'schema': schema, 'settings': dict(sets), 'items': [],
                                       'entities': ents(), 'states': states(), 'discover': {}})
        if p == '/m/' + mid + '/settings' and body is not None:
            for k, v in body.items():
                if k == 'enabled':
                    ENABLED[mid] = bool(v)
                elif k in sets:
                    sets[k] = v
            return 200, {'ok': True, 'enabled': ENABLED.get(mid, False), 'reboot': False}
    return None


# (PROTOCOL.md 26) state "core2": the M5Stack Core2's screen module - its pages ("screens") and ZIGMon's screens on it
SCR_MOD = {'id': 'screen', 'name': 'Screen', 'version': '1.3.0', 'icon': 'monitor'}
SCR_SET = {'brightness': 60, 'dark_after_s': 60, 'dim_level': 10, 'night_level': 10, 'night_from': 22, 'night_to': 7,
           'off_in_silent': True, 'buzz': True, 'vib_strength': 60, 'rotate_s': 0, 'rotation': '0', 'power_key': True,
           'screens': 'home,deck,zigmon,audio,gateway,battery', 'pin_lock': True, 'imu_wake': False, 'imu': 'MPU6886', 'save_power': True}
# (screen 1.4.0) the screen lock: a PIN set on the display (never its value), the wrong tries; every pin_remove POST
SCR_PIN = {'set': True, 'fails': 2, 'removed': 0}
SCR_PREVIEWS = []   # every POST /m/screen/x/preview: its body (the tests)
SCR_SCHEMA = {'settings': [
    {'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'min': 1, 'max': 100, 'unit': '%', 'help': 'The backlight while the screen is in use'},
    {'key': 'dark_after_s', 'label': 'Dim after', 'type': 'number', 'min': 0, 'max': 3600, 'unit': 's', 'help': 'Untouched this long, the backlight dims'},
    {'key': 'dim_level', 'label': 'Dimmed brightness', 'type': 'number', 'min': 0, 'max': 50, 'unit': '%', 'help': '0 = dark'},
    {'key': 'night_from', 'label': 'Night from', 'type': 'number', 'min': 0, 'max': 23, 'unit': 'h', 'help': 'From this hour'},
    {'key': 'night_to', 'label': 'Night until', 'type': 'number', 'min': 0, 'max': 23, 'unit': 'h', 'help': 'Until this hour'},
    {'key': 'night_level', 'label': 'Night brightness', 'type': 'number', 'min': 0, 'max': 50, 'unit': '%', 'help': '0 = dark at night'},
    {'key': 'off_in_silent', 'label': 'Off in silent mode', 'type': 'bool', 'help': 'The backlight off while silent mode is on'},
    {'key': 'rotate_s', 'label': 'Next screen by itself', 'type': 'number', 'min': 0, 'max': 60, 'unit': 's', 'help': '0 = never'},
    {'key': 'rotation', 'label': 'Rotation', 'type': 'select', 'options': ['0', '180'], 'help': '180: upside down'},
    {'key': 'power_key', 'label': 'Power button sleeps the display', 'type': 'bool', 'help': 'A short press sleeps / wakes it'},
    {'key': 'save_power', 'label': 'Save power while the display is dark', 'type': 'bool', 'help': '80 MHz while dark'},
    {'key': 'imu_wake', 'label': 'Pick up / shake wakes the display', 'type': 'bool', 'help': 'With an IMU only'},
    {'key': 'buzz', 'label': 'Touch vibration', 'type': 'bool', 'help': 'A short pulse when a button or a tile is pressed'},
    {'key': 'vib_strength', 'label': 'Vibration strength', 'type': 'number', 'min': 1, 'max': 100, 'unit': '%', 'help': '2.5 .. 3.3 V'},
    {'key': 'screens', 'label': 'Screens', 'type': 'text', 'max_len': 60, 'help': 'Which pages, in their order'},
    {'key': 'pin_lock', 'label': 'Lock with a PIN', 'type': 'bool', 'help': 'Once the display sleeps, a PIN unlocks it'}]}
# (screen 1.4.0) an AXP192 Core2 charging: what the Battery card shows, the last minutes
SCR_POWER = {'ok': True, 'pmic': 'AXP192', 'battery': True, 'mv': 4097, 'pct': 72, 'pct_from': 'voltage', 'charging': True, 'usb': True,
             'source': 'USB, charging', 'usb_mv': 5020, 'usb_ma': 310, 'batt_ma': 182, 'batt_mw': 745, 'usb_mw': 1556, 'chip_c': 41.3,
             'cpu_mhz': 240, 'save_power': True, 'eta_min': 80, 'eta_is': 'to_full', 'eta_from': 'current', 'capacity_mah': 390, 'every_s': 10, 'counted_mah': 12, 'sys_mv': 4900,
             'h_mv': [4060 + i for i in range(37)], 'h_ma': [190 - (i % 5) for i in range(37)], 'h_pct': [70 + i // 20 for i in range(37)]}
SCR_POSTS = []   # every POST /m/screen/settings: its body (the tests)


def screen_api(p, body):
    if MODE != 'core2' or not p.startswith('/m/screen'):
        return None
    if p == '/m/screen' and body is None:
        return 200, module_answer({'ok': True, 'module': dict(SCR_MOD), 'schema': SCR_SCHEMA, 'settings': dict(SCR_SET), 'items': [],
                                   'entities': [], 'states': {}, 'discover': {}})
    if p == '/m/screen/settings' and body is not None:
        SCR_POSTS.append(dict(body))
        names = ('home', 'deck', 'zigmon', 'audio', 'gateway', 'battery')
        if 'screens' in body:
            l = [x for x in str(body['screens']).split(',') if x]
            if not l or any(x not in names for x in l) or len(set(l)) != len(l):
                return 400, {'ok': False, 'error': 'screens: names from home, deck, zigmon, audio, gateway, each once (comma between)'}
        if body.get('pin_lock') is True and not SCR_PIN['set']:
            return 400, {'ok': False, 'error': 'pin_lock: set a PIN on the display first (its Gateway page, Screen lock)'}
        for k, v in body.items():
            if k == 'enabled':
                ENABLED['screen'] = bool(v)
            elif k in SCR_SET:
                SCR_SET[k] = v
        return 200, {'ok': True, 'enabled': ENABLED.get('screen', False), 'reboot': False}
    if p == '/m/screen/x/preview' and body is not None:
        SCR_PREVIEWS.append(dict(body))
        return 200, {'ok': True, 'until_ms': 10000}
    if p == '/m/screen/x/previews' and body is None:   # (the tests) what the sliders tried
        return 200, {'ok': True, 'list': SCR_PREVIEWS}
    if p == '/m/screen/x/power' and body is None:
        return 200, dict(SCR_POWER)
    if p == '/m/screen/x/pin_status' and body is None:
        return 200, scr_pin_status()
    if p == '/m/screen/x/pin_set' and body is not None:   # (1.16.1) set from the page: 4-8 digits, the lock on
        if not re.fullmatch(r'[0-9]{4,8}', str(body.get('pin') or '')):
            return 400, {'ok': False, 'error': 'pin: 4 to 8 digits'}
        SCR_PIN.update(set=True, fails=0)
        SCR_SET['pin_lock'] = True
        return 200, dict(scr_pin_status(), ok=True)
    if p == '/m/screen/x/pin_remove' and body is not None:
        SCR_PIN.update(set=False, fails=0, removed=SCR_PIN['removed'] + 1)
        SCR_SET['pin_lock'] = False
        return 200, dict(scr_pin_status(), removed=True)
    if p == '/m/screen/x/screens_status' and body is None:
        return 200, {'ok': True, 'have': True, 'rev': 7, 'screens': 2, 'showing': 2, 'presses': 3, 'w': 320, 'h': 240,
                     'shown': 'zigmon' in SCR_SET['screens'].split(','),
                     'list': [{'id': 'home', 'name': 'Living room', 'widgets': 4}, {'id': 'power', 'name': 'Power', 'widgets': 3}]}
    return 404, {'ok': False, 'error': 'not found'}


# (audio 1.3.0) state "core2": the audio module with the Core2's microSD card - its files, an upload, a recording onto
# it, where ZIGMon's recordings go, Format (the word FORMAT); every card call kept in AUD_SD['calls'] (the tests)
AUD_MOD = {'id': 'audio', 'name': 'Audio', 'version': '1.4.0', 'icon': 'speaker'}
AUD_SET = {'role': 'speaker', 'output': 'builtin', 'record_from': 'builtin', 'record_to': 'zigmon', 'volume': 60, 'max_volume': 100,
           'ducking': True, 'record_max_s': 600, 'live_max_s': 1800, 'bt_target': '', 'bt_name': '', 'bt_pin': ''}
AUD_SCHEMA = {'settings': [
    {'key': 'role', 'label': 'Role', 'type': 'select', 'options': [{'value': 'speaker', 'label': 'Speaker'}, {'value': 'headphones', 'label': 'Headphones'}, {'value': 'off', 'label': 'Off'}]},
    {'key': 'output', 'label': 'Sounds to', 'type': 'select', 'options': [{'value': 'builtin', 'label': 'The built-in speaker'}, {'value': 'bluetooth', 'label': 'The Bluetooth speaker'}]},
    {'key': 'record_to', 'label': 'Recordings to', 'type': 'select', 'help': 'ZIGMon, the microSD card or both (FAT32 only)',
     'options': [{'value': 'zigmon', 'label': 'ZIGMon'}, {'value': 'sd', 'label': 'The microSD card'}, {'value': 'both', 'label': 'Both'}]},
    {'key': 'max_volume', 'label': 'Highest volume', 'type': 'number', 'min': 0, 'max': 100, 'unit': '%'},
    {'key': 'record_max_s', 'label': 'Longest recording', 'type': 'number', 'min': 1, 'max': 3600, 'unit': 's'}]}
AUD_SD = {'mounted': True, 'rev': 3, 'busy': '', 'fmt_at': 0, 'calls': [], 'up': None,
          'files': [{'path': '/sounds/doorbell.wav', 'name': 'doorbell.wav', 'dir': 'sounds', 'size': 88244, 'ms': 2000, 'mtime': 1798600000, 'kind': 'wav'},
                    {'path': '/sounds/Morning song.mp3', 'name': 'Morning song.mp3', 'dir': 'sounds', 'size': 3145728, 'ms': 196000, 'mtime': 1798500000, 'kind': 'mp3'},
                    {'path': '/rec/rec-20261230-174502.wav', 'name': 'rec-20261230-174502.wav', 'dir': 'rec', 'size': 960044, 'ms': 30000, 'mtime': 1798651502, 'kind': 'wav'}]}
AUD_PLAY = {'cur': None}
# (audio 1.4.0) Bluetooth on the Core2: released at the start (bt_restart once wanted), running; the microphone test; the scan
AUD_BT = {'released': True, 'running': False, 'mic': None, 'mic_at': 0, 'scan_at': 0, 'reboots': 0}
AUD_MODES = {'builtin': ('speaker', 'builtin', 'builtin'), 'bluetooth': ('speaker', 'bluetooth', 'builtin'),
             'tv': ('headphones', 'builtin', 'bluetooth'), 'off': ('off', 'builtin', 'builtin')}


def aud_mode():
    if AUD_SET['role'] == 'off':
        return 'off'
    if AUD_SET['role'] == 'headphones':
        return 'tv'
    return 'builtin' if AUD_SET['output'] == 'builtin' else 'bluetooth'


def aud_bt_wanted():
    return aud_mode() in ('bluetooth', 'tv') or AUD_SET['record_from'] == 'bluetooth'


def aud_scan():
    """The scan as the gateway runs it: the inquiry (10.24 s, 3 s here), then the names (2 s here), then done."""
    el = (time.time() - AUD_BT['scan_at']) * 1000 if AUD_BT['scan_at'] else 0
    phase = 'done' if not AUD_BT['scan_at'] or el > 5000 else 'inquiry' if el < 3000 else 'names'
    found = []
    if AUD_BT['scan_at'] and el > 800:
        found.append({'mac': 'AA:BB:CC:00:11:22', 'name': 'Kitchen speaker' if el > 3500 or phase == 'done' else '', 'rssi': -58,
                      'cod': 0x240414, 'audio': True, 'major': 'audio', 'paired': False})
    if AUD_BT['scan_at'] and el > 1500:
        found.append({'mac': 'AA:BB:CC:00:33:44', 'name': 'A phone', 'rssi': -70, 'cod': 0x5A020C, 'audio': False, 'major': 'phone', 'paired': False})
        found.append({'mac': 'AA:BB:CC:00:55:66', 'name': 'PR BT 9E80', 'rssi': -75, 'cod': 0x000000, 'audio': False, 'major': 'other', 'paired': False})
    if AUD_BT['scan_at'] and el > 4200:   # an answer that came late, after the page's old fixed bar had ended
        found.append({'mac': 'AA:BB:CC:00:77:88', 'name': 'Late soundbar', 'rssi': -66, 'cod': 0x240414, 'audio': True, 'major': 'audio', 'paired': False})
    left = sum(1 for f in found if not f['name'])
    return {'ok': True, 'running': phase != 'done', 'phase': phase, 'inquiry_ms': 3000, 'elapsed_ms': int(el) if phase != 'done' else 0,
            'names_left': left if phase == 'names' else 0, 'found': found, 'at': 0}
AUD_SD0 = json.loads(json.dumps(AUD_SD['files']))   # (the tests) sd_reset puts these back
SD_NAME = re.compile(r'^(?![ .])(?!.*\.\.)[A-Za-z0-9 ._()+-]{1,63}(?<![ .])$')


def aud_sd_status():
    c = {'slot': True, 'mounted': AUD_SD['mounted'] and not AUD_SD['busy'], 'present': True, 'fs_ok': 'FAT32', 'rev': AUD_SD['rev'], 'holds': 0,
         'record_to': AUD_SET['record_to']}
    if AUD_SD['busy'] and time.time() - AUD_SD['fmt_at'] > 2:   # the format takes 2 s here
        AUD_SD.update(busy='', mounted=True, files=[], rev=AUD_SD['rev'] + 1)
        c.update(mounted=True, rev=AUD_SD['rev'], format_error='', format_ago_s=0)
    if c['mounted']:
        c.update(type='SDHC/SDXC', fs='FAT32', size=31914983424, total=31902400512, free=31902400512 - sum(f['size'] for f in AUD_SD['files']))
    else:
        c['why'] = 'formatting' if AUD_SD['busy'] else 'the card is exFAT: this gateway reads FAT32 only - Format it here (FAT32)'
    if AUD_SD['busy']:
        c['busy'] = 'formatting'
    return c


def aud_status():
    cur = AUD_PLAY['cur']
    if AUD_BT['mic'] == 'recording' and time.time() - AUD_BT['mic_at'] > 1.5:   # 5 s on the gateway, 1.5 s here
        AUD_BT['mic'] = None
        AUD_PLAY['cur'] = cur = {'id': 'mictest', 'title': 'Microphone test', 'priority': 1, 'pos_ms': 0, 'len_ms': 5000, 'loop': 1, 'played': 0}
    want = aud_bt_wanted()
    if want and not AUD_BT['released']:
        AUD_BT['running'] = True
    sc = aud_scan()
    st = {'mode': aud_mode(), 'bt_wanted': want, 'bt_running': AUD_BT['running'], 'bt_restart': want and not AUD_BT['running'] and AUD_BT['released'],
          'bt_blocked': False}
    if AUD_BT['mic']:
        st['mic_test'] = AUD_BT['mic']
    err = ''
    if st['bt_restart']:
        err = ('Bluetooth needs a restart: its memory was given to the gateway at the start (nothing wanted Bluetooth then) - restart '
               'the gateway to use it')
    return {**st, 'ok': True, 'caps': {'bt_classic': True, 'a2dp_source': True, 'a2dp_sink': True, 'i2s_out': True, 'i2s_in': True, 'psram': True,
                                 'tls_stream': True, 'sd': True, 'mic_test': True},
            'output': AUD_SET['output'], 'record_from': AUD_SET['record_from'], 'role': AUD_SET['role'], 'state': 'playing' if cur else 'idle',
            'peer': None, 'volume': AUD_SET['volume'], 'max_volume': AUD_SET['max_volume'], 'abs_volume': False, 'ducking': True,
            'playing': cur, 'queue': [],
            'capturing': AUD_SD.get('rec') or ({'id': 'mictest', 'since': 0, 'live': False, 'upload': False, 'seconds': 5, 'elapsed_ms': 500, 'sent': 0,
                                                'chunks': 0, 'dropped': 0} if AUD_BT['mic'] == 'recording' else None),
            'level_db': -23.5 if AUD_BT['mic'] == 'recording' else None, 'last_error': err, 'last_error_at': int(time.time()) if err else 0,
            'record_max_s': 600, 'live_max_s': 1800, 'bt_name': '', 'bt_target': '', 'bt_target_name': '', 'scanning': sc['running'],
            'heap_internal': 61234, 'sd': aud_sd_status()}


# (sdcard 1.1.0) state "core2": the System page's microSD card - the whole card as the gateway's file manager sees it
# (any folder), its partitions, Format with its phases; every call kept in SDFM['calls'] (the tests)
SDFM_NAME = re.compile(r'^(?!\.{1,2}$)[^\\/:*?"<>|\x00-\x1f\x7f]{1,99}(?<![ .])$')


def sdfm_seed():
    t = 1798600000
    fs = {'/': {'dir': True, 'mtime': t}, '/sounds': {'dir': True, 'mtime': t}, '/rec': {'dir': True, 'mtime': t},
          '/zigmon': {'dir': True, 'mtime': t}, '/zigmon/deck': {'dir': True, 'mtime': t}, '/photos': {'dir': True, 'mtime': t},
          '/photos/2026': {'dir': True, 'mtime': t}}
    for f in AUD_SD0:
        fs[f['path']] = {'dir': False, 'size': f['size'], 'mtime': f['mtime'], 'data': b'RIFF' + bytes(40)}
    fs['/zigmon/deck.bin'] = {'dir': False, 'size': 9120, 'mtime': t + 50, 'data': bytes(64)}
    fs['/zigmon/deck/p0-0.pic'] = {'dir': False, 'size': 18572, 'mtime': t + 60, 'data': bytes(64)}
    fs['/photos/2026/garden.jpg'] = {'dir': False, 'size': 2457600, 'mtime': t + 70, 'data': b'\xff\xd8' + bytes(30)}
    fs['/notes.txt'] = {'dir': False, 'size': 12, 'mtime': t + 80, 'data': b'hello there\n'}
    return fs


SDFM = {'fs': sdfm_seed(), 'calls': [], 'fmt_at': 0, 'fmt_done': False, 'pick': ''}
SDFM_TOTAL = 31116288 * 512


def sdfm_clean(p, root=True):
    if not isinstance(p, str):
        return None
    parts = [x for x in p.split('/') if x]
    if any(not SDFM_NAME.match(x) or len(x.encode()) > 99 for x in parts):
        return None
    out = '/' + '/'.join(parts)
    if len(out.encode()) >= 200 or (out == '/' and not root):
        return None
    return out


def sdfm_parent(p):
    return p.rsplit('/', 1)[0] or '/'


def sdfm_format_state():
    """The format's phases as the gateway reports them: 3 s here, then done (the card empty)."""
    if not SDFM['fmt_at']:
        return None
    el = (time.time() - SDFM['fmt_at']) * 1000
    steps = [(300, 'unmount', 'Unmounting the card', 2), (600, 'start', 'Starting the card', 5), (2400, 'fat', 'Writing the file allocation table', None),
             (2700, 'root', 'Writing the root folder', 93), (3000, 'remount', 'Mounting the new file system', 97)]
    for end, ph, words, pct in steps:
        if el < end:
            if pct is None:
                pct = 6 + int((el - 600) / 1800 * 84)
            return {'phase': ph, 'words': words, 'pct': pct, 'elapsed_ms': int(el), 'written': 0, 'fat': 3799}
    if not SDFM['fmt_done']:
        SDFM['fmt_done'] = True
        SDFM['fs'] = {'/': {'dir': True, 'mtime': 1798660000}, '/sounds': {'dir': True, 'mtime': 1798660000}, '/rec': {'dir': True, 'mtime': 1798660000}}
    return {'phase': 'done', 'words': 'Done', 'pct': 100, 'elapsed_ms': 3000, 'written': 3871, 'fat': 3799, 'error': ''}


def sdfm_api(p, body, query=''):
    if MODE != 'core2' or not p.startswith('/sdcard'):
        return None
    sub = p[len('/sdcard'):]
    fs = SDFM['fs']
    if sub == '/__calls':
        return 200, {'ok': True, 'calls': SDFM['calls']}
    if sub == '/__reset' and body is not None:
        SDFM.update(fs=sdfm_seed(), calls=[], fmt_at=0, fmt_done=False, pick='')
        return 200, {'ok': True}
    if sub == '' and body is None:
        f = sdfm_format_state()
        busy = f is not None and f['phase'] != 'done'
        used = sum(v.get('size', 0) for v in fs.values() if not v['dir'])
        card = {'slot': True, 'present': True, 'mounted': not busy, 'fs_ok': 'FAT32', 'rev': len(SDFM['calls']), 'holds': 0}
        if busy:
            card.update(busy='formatting', why='formatting')
        else:
            card.update(type='SDHC/SDXC', fs='FAT32', size=31914983424, total=SDFM_TOTAL - 8 * 1048576, free=SDFM_TOTAL - 8 * 1048576 - used)
        lay = {'table': 'mbr', 'sectors': 31116288 + 8192, 'parts': [{'type': 12, 'name': 'FAT32', 'boot': False, 'start': 8192, 'sectors': 31116288}]}
        if not busy:
            lay.update(label='ZIGMON', serial='5A1E-0C2D', cluster=32768)
        if f:
            lay['format'] = f
        return 200, {'ok': True, 'card': card, 'layout': lay, 'upload_max': 16384, 'read_max': 12288}
    if body is None:
        return 405, {'ok': False, 'error': 'POST'}
    SDFM['calls'].append([sub, {k: v for k, v in body.items()} if isinstance(body, dict) else {}])
    if sub == '/format':
        if body.get('confirm') != 'FORMAT':
            return 400, {'ok': False, 'error': 'confirm: type FORMAT (every file on the card is lost)'}
        SDFM.update(fmt_at=time.time(), fmt_done=False)
        return 200, {'ok': True, 'busy': 'formatting'}
    path = sdfm_clean(body.get('path'), sub == '/list')
    if path is None:
        return 400, {'ok': False, 'error': 'path: a path on the card'}
    if sub == '/list':
        if path not in fs:
            return 404, {'ok': False, 'error': 'no such folder on the card'}
        if not fs[path]['dir']:
            return 400, {'ok': False, 'error': 'not a folder'}
        ents = []
        for k, v in fs.items():
            if k != '/' and sdfm_parent(k) == path:
                e = {'name': k.rsplit('/', 1)[1], 'dir': v['dir'], 'mtime': v['mtime']}
                if not v['dir']:
                    e['size'] = v['size']
                ents.append(e)
        files = [e for e in ents if not e['dir']]
        return 200, {'ok': True, 'path': path, 'entries': ents, 'files': len(files), 'dirs': len(ents) - len(files), 'bytes': sum(e['size'] for e in files), 'more': False}
    if sub == '/mkdir':
        if path in fs:
            return 409, {'ok': False, 'error': 'that folder is there already'}
        if sdfm_parent(path) not in fs:
            return 404, {'ok': False, 'error': 'the folder it goes in is not on the card'}
        fs[path] = {'dir': True, 'mtime': 1798660000}
        return 200, {'ok': True, 'path': path}
    if sub == '/rename':
        to = sdfm_clean(body.get('to'), False)
        if to is None:
            return 400, {'ok': False, 'error': 'to: a path on the card'}
        if path not in fs:
            return 404, {'ok': False, 'error': 'not on the card'}
        if to == path or to.startswith(path + '/'):
            return 400, {'ok': False, 'error': 'a folder cannot go into itself'}
        if to in fs:
            return 409, {'ok': False, 'error': 'something of that name is there already'}
        if sdfm_parent(to) not in fs:
            return 404, {'ok': False, 'error': 'the folder it goes to is not on the card'}
        for k in sorted([k for k in fs if k == path or k.startswith(path + '/')]):
            fs[to + k[len(path):]] = fs.pop(k)
        return 200, {'ok': True, 'path': to}
    if sub == '/delete':
        if path not in fs:
            return 404, {'ok': False, 'error': 'not on the card'}
        under = [k for k in fs if k.startswith(path + '/')]
        if fs[path]['dir'] and under and not body.get('recursive'):
            return 409, {'ok': False, 'error': 'the folder is not empty: delete it with everything in it'}
        nf = sum(1 for k in under if not fs[k]['dir']) + (0 if fs[path]['dir'] else 1)
        for k in under + [path]:
            fs.pop(k, None)
        return 200, {'ok': True, 'files': nf, 'dirs': 1 if body.get('recursive') else 0, 'partial': False}
    if sub == '/pick':
        if path not in fs or fs[path]['dir']:
            return 404, {'ok': False, 'error': 'no such file on the card'}
        SDFM['pick'] = path
        return 200, {'ok': True, 'what': 'sdcard', 'size': fs[path]['size']}
    if sub == '/read':
        if path not in fs or fs[path]['dir']:
            return 404, {'ok': False, 'error': 'no such file on the card'}
        f = fs[path]
        data = f.get('data') or b''
        off, ln = int(body.get('offset') or 0), min(int(body.get('length') or 12288), 12288)
        piece = data[off:off + ln]
        return 200, {'ok': True, 'size': len(data), 'offset': off, 'length': len(piece), 'data': base64.b64encode(piece).decode(), 'eof': off + len(piece) >= len(data)}
    return 404, {'ok': False, 'error': 'not found'}


def sdfm_upload(query, raw):
    """POST /api/sdcard/upload?path=..&offset=N&total=T[&replace=1] with the raw piece (16 KB at most)."""
    q = urllib.parse.parse_qs(query, keep_blank_values=True)
    path = sdfm_clean((q.get('path') or [''])[0], False)
    try:
        off, total = int((q.get('offset') or [''])[0]), int((q.get('total') or [''])[0])
    except ValueError:
        return 400, {'ok': False, 'error': 'offset, total: numbers'}
    rep = (q.get('replace') or ['0'])[0] == '1'
    if path is None:
        return 400, {'ok': False, 'error': 'path: the file\'s path on the card'}
    if len(raw) > 16384:
        return 413, {'ok': False, 'error': 'a piece is at most 16 KB'}
    fs = SDFM['fs']
    SDFM['calls'].append(['/upload', {'path': path, 'offset': off, 'total': total, 'n': len(raw), 'replace': rep}])
    part = path + '.part'
    if off == 0:
        if path in fs and fs[path]['dir']:
            return 409, {'ok': False, 'error': 'a folder of that name is there'}
        if path in fs and not rep:
            return 409, {'ok': False, 'error': 'a file of that name is there already'}
        if sdfm_parent(path) not in fs:
            return 404, {'ok': False, 'error': 'the folder it goes in is not on the card'}
        SDFM.setdefault('parts', {})[part] = b''
    have = SDFM.setdefault('parts', {}).get(part)
    if have is None or len(have) != off:
        return 409, {'ok': False, 'error': 'a piece out of order', 'have': 0 if have is None else len(have)}
    have += raw
    SDFM['parts'][part] = have
    out = {'ok': True, 'got': len(have)}
    if len(have) == total:
        fs[path] = {'dir': False, 'size': total, 'mtime': 1798660000, 'data': have}
        del SDFM['parts'][part]
        out.update(done=True, path=path)
    return 200, out


def audio_api(p, body):
    if MODE != 'core2' or not p.startswith('/m/audio'):
        return None
    if p == '/m/audio' and body is None:
        return 200, module_answer({'ok': True, 'module': dict(AUD_MOD), 'schema': AUD_SCHEMA, 'settings': dict(AUD_SET), 'items': [],
                                   'entities': [], 'states': {}, 'discover': {}})
    if p == '/m/audio/settings' and body is not None:
        AUD_SD['calls'].append(['settings', dict(body)])
        if 'record_to' in body and body['record_to'] not in ('zigmon', 'sd', 'both'):
            return 400, {'ok': False, 'error': 'record_to: zigmon, sd or both'}
        if 'mode' in body:   # (audio 1.4.0) the page's one choice on a Core2
            if body['mode'] not in AUD_MODES:
                return 400, {'ok': False, 'error': 'mode: builtin, bluetooth, tv or off'}
            AUD_SET['role'], AUD_SET['output'], AUD_SET['record_from'] = AUD_MODES[body['mode']]
        for k, v in body.items():
            if k in AUD_SET:
                AUD_SET[k] = v
        return 200, {'ok': True, 'enabled': True, 'reboot': False}
    if p == '/m/audio/x/status':
        return 200, aud_status()
    if p == '/m/audio/x/bt_paired':
        return 200, {'ok': True, 'paired': [], 'found': [], 'running': False}
    if p == '/m/audio/x/bt_scan' and body is None:
        return 200, aud_scan()
    if p == '/m/audio/x/bt_state' and body is None:   # (the tests) Bluetooth's state here
        return 200, {'ok': True, **AUD_BT, 'mode': aud_mode()}
    if p == '/m/audio/x/bt_scan':
        if not AUD_BT['running']:
            return 409, {'ok': False, 'error': 'Bluetooth is not running'}
        AUD_BT['scan_at'] = time.time()
        AUD_SD['calls'].append(['bt_scan', {}])
        return 200, aud_scan()
    if p == '/m/audio/x/sd':
        return 200, {'ok': True, 'card': aud_sd_status(), 'record_to': AUD_SET['record_to'], 'formats': ['wav', 'mp3'],
                     'files': AUD_SD['files'] if AUD_SD['mounted'] and not AUD_SD['busy'] else [], 'count': len(AUD_SD['files'])}
    if p == '/m/audio/x/sd_calls':   # (the tests) what the page asked of the card
        return 200, {'ok': True, 'calls': AUD_SD['calls']}
    if body is None:
        return 405, {'ok': False, 'error': 'POST'}
    call = p[len('/m/audio/x/'):]
    AUD_SD['calls'].append([call, {k: (v if k != 'data' else len(v)) for k, v in body.items()}])
    byp = {f['path']: f for f in AUD_SD['files']}
    path = body.get('path') or ''
    if call in ('sd_play', 'sd_delete', 'sd_rename', 'sd_pick') and path not in byp:
        return 404, {'ok': False, 'error': 'not on the card'}
    if call == 'bt_reset':   # (the tests) Bluetooth's memory given back at the start, the built-in speaker
        AUD_BT.update(released=bool(body.get('released', True)), running=bool(body.get('running', False)), mic=None, scan_at=0)
        AUD_SET.update(role='speaker', output='builtin', record_from='builtin')
        AUD_PLAY['cur'] = None
        return 200, {'ok': True}
    if call == 'test':
        AUD_PLAY['cur'] = {'id': 'test', 'title': 'Test sound', 'priority': 1, 'pos_ms': 0, 'len_ms': 1500, 'loop': 1, 'played': 0}
        return 200, {'ok': True, 'state': 'playing', 'queued_at': 0}
    if call == 'monitor':
        return 200, {'ok': True, 'seconds': int(body.get('seconds') or 10), 'rate': 16000, 'source': 'builtin'}
    if call == 'mic_test':
        if AUD_SET['record_from'] != 'builtin':
            return 409, {'ok': False, 'error': 'recordings come from the Bluetooth link: choose the built-in microphone'}
        AUD_BT.update(mic='recording', mic_at=time.time())
        return 200, {'ok': True, 'seconds': int(body.get('seconds') or 5), 'rate': 16000, 'source': 'builtin', 'playback': True}
    if call == 'sd_reset':   # (the tests) the card as it came, recordings to ZIGMon
        AUD_SD.update(files=json.loads(json.dumps(AUD_SD0)), rev=AUD_SD['rev'] + 1, busy='', up=None, calls=[])
        AUD_SET['record_to'] = 'zigmon'
        return 200, {'ok': True}
    if call == 'sd_play':
        AUD_PLAY['cur'] = {'id': 'sd-1', 'title': byp[path]['name'], 'priority': 0, 'pos_ms': 0, 'len_ms': byp[path]['ms'], 'loop': 1, 'played': 0}
        return 200, {'ok': True, 'state': 'playing', 'queued_at': 0, 'id': 'sd-1'}
    if call == 'stop':
        AUD_PLAY['cur'] = None
        AUD_BT['mic'] = None
        return 200, {'ok': True, 'stopped': True}
    if call == 'sd_delete':
        AUD_SD['files'] = [f for f in AUD_SD['files'] if f['path'] != path]
        AUD_SD['rev'] += 1
        return 200, {'ok': True}
    if call == 'sd_rename':
        nn = body.get('name') or ''
        if not SD_NAME.match(nn) or not re.search(r'\.(wav|wave|mp3)$', nn, re.I):
            return 400, {'ok': False, 'error': 'name: 1-63 letters, digits, space - _ . ( ) +, ending .wav or .mp3'}
        f = byp[path]
        f.update(name=nn, path=path.rsplit('/', 1)[0] + '/' + nn)
        AUD_SD['rev'] += 1
        return 200, {'ok': True, 'path': f['path']}
    if call == 'sd_pick':
        AUD_SD['pick'] = path
        return 200, {'ok': True}
    if call == 'sd_record':
        AUD_SD['files'].append({'path': '/rec/rec-20261230-180000.wav', 'name': 'rec-20261230-180000.wav', 'dir': 'rec', 'size': 44,
                                'ms': 0, 'mtime': 1798653600, 'kind': 'wav'})
        AUD_SD['rev'] += 1
        return 200, {'ok': True, 'seconds': int(body.get('seconds') or 60), 'rate': 16000, 'to': 'sd', 'file': '/rec/rec-20261230-180000.wav'}
    if call == 'sd_format':
        if body.get('confirm') != 'FORMAT':
            return 400, {'ok': False, 'error': 'confirm: type FORMAT (every file on the card is lost)'}
        AUD_SD.update(busy='formatting', fmt_at=time.time())
        return 200, {'ok': True, 'busy': 'formatting'}
    if call == 'sd_upload_abort':
        AUD_SD['up'] = None
        return 200, {'ok': True}
    if call == 'sd_upload':
        off, total = body.get('offset'), body.get('total')
        data = base64.b64decode(body.get('data') or '')
        if len(data) > 4096:
            return 413, {'ok': False, 'error': 'data: at most 4 KB a piece'}
        if off == 0:
            nm = body.get('name') or ''
            if not SD_NAME.match(nm) or not re.search(r'\.(wav|wave|mp3)$', nm, re.I):
                return 400, {'ok': False, 'error': 'name: ending .wav or .mp3'}
            if '/sounds/' + nm in byp and not body.get('replace'):
                return 409, {'ok': False, 'error': 'a file of that name is there already'}
            AUD_SD['up'] = {'name': nm, 'got': 0, 'total': total}
        up = AUD_SD['up']
        if not up or off != up['got'] or total != up['total']:
            return 409, {'ok': False, 'error': 'a piece out of order: start again at offset 0'}
        up['got'] += len(data)
        if up['got'] == total:
            AUD_SD['files'] = [f for f in AUD_SD['files'] if f['path'] != '/sounds/' + up['name']] + [
                {'path': '/sounds/' + up['name'], 'name': up['name'], 'dir': 'sounds', 'size': total, 'ms': 1000, 'mtime': 1798654000, 'kind': 'wav'}]
            AUD_SD['rev'] += 1
            AUD_SD['up'] = None
            return 200, {'ok': True, 'got': total, 'done': True, 'path': '/sounds/' + up['name'], 'ms': 1000}
        return 200, {'ok': True, 'got': up['got']}
    return 404, {'ok': False, 'error': 'not found'}


def scr_pin_status():
    on = bool(SCR_SET['pin_lock'])
    return {'ok': True, 'pin_set': SCR_PIN['set'], 'pin_lock': on, 'engaged': on and SCR_PIN['set'], 'locked': on and SCR_PIN['set'],
            'wrong_tries': SCR_PIN['fails'], 'wait_s': 0}


def btn_overview():
    return {'text': 'GPIO 0, %d presses, last: %s' % (BTN['presses'], BTN['press']) if BTN['press'] else 'GPIO 0, not pressed yet', 'level': 'ok'}


# ---- (1.3.0) downloads (core_download.h): a one-time link, the admin password for what holds secrets ----
DL = {'tickets': {}, 'log': []}
ADMIN_PASSWORD = 'gateway pass 1'


def dl_name(what, label, nvs):
    host = NET['hostname']
    if what == 'image':
        run = FW['running']
        if label == run['partition']:
            return 'ZigmonGateway-%s-%s-%s.bin' % (run['version'], BOARD['id'], label)
        oth = FW['other'] or {}
        if oth.get('foreign'):
            return 'other-firmware-%s.bin' % label
        return 'ZigmonGateway-%s-%s-%s.bin' % (oth.get('version') or 'unknown', BOARD['id'], label)
    if what == 'part':
        return '%s-%s.bin' % (host, label)
    if what == 'flash':
        return '%s-flash-%s%s.bin' % (host, time.strftime('%Y%m%d', time.gmtime()), '' if nvs else '-nonvs')
    if what == 'log':
        return '%s-log.txt' % host
    return '%s-coredump.bin' % host


def dl_offer(body):
    what, label = body.get('what'), body.get('label') or ''
    if what == 'blepcap':   # (1.11.0) the Bluetooth sniffer's capture: the password again, a one-time link
        if body.get('password') != ADMIN_PASSWORD:
            return 403, {'ok': False, 'error': 'the admin password is needed for this download'}
        if not BZ.running or not BZ.settings['pcap']:
            return 409, {'ok': False, 'error': 'nothing captured yet'}
        data = BZ.pcap()
        tok = os.urandom(16).hex()
        name = 'zigmon-gw-d4e5f6-ble-20261224-101500.pcap'
        DL['tickets'][tok] = {'name': name, 'size': len(data), 'what': what, 'until': time.time() + 60, 'body': data}
        return 200, {'ok': True, 'url': '/api/dl/' + tok, 'name': name, 'size': len(data), 'zero_nvs': False}
    if what == 'sdcard' and SDFM['pick']:   # (sdcard 1.1.0) the System page's file manager: the file picked
        f = SDFM['fs'].get(SDFM['pick'])
        if not f:
            return 409, {'ok': False, 'error': 'the file is not on the card'}
        data = f.get('data') or b''
        tok = os.urandom(16).hex()
        name = SDFM['pick'].rsplit('/', 1)[1]
        DL['tickets'][tok] = {'name': name, 'size': len(data), 'what': what, 'until': time.time() + 60, 'body': data}
        SDFM['calls'].append(['/dl', {'name': name}])
        SDFM['pick'] = ''
        return 200, {'ok': True, 'url': '/api/dl/' + tok, 'name': name, 'size': len(data), 'zero_nvs': False}
    if what == 'sdfile':   # (audio 1.3.0) the card file picked by sd_pick: no password (no secrets in it)
        pick = AUD_SD.get('pick')
        if not pick:
            return 409, {'ok': False, 'error': 'no file picked'}
        data = b'RIFF' + b'\0' * 40
        tok = os.urandom(16).hex()
        name = pick.rsplit('/', 1)[1]
        DL['tickets'][tok] = {'name': name, 'size': len(data), 'what': what, 'until': time.time() + 60, 'body': data}
        AUD_SD['calls'].append(['dl', {'name': name}])
        return 200, {'ok': True, 'url': '/api/dl/' + tok, 'name': name, 'size': len(data), 'zero_nvs': False}
    if what == 'wifipcap':   # (1.3.0) the Wi-Fi sniffer's capture: the password again, a one-time link
        if body.get('password') != ADMIN_PASSWORD:
            return 403, {'ok': False, 'error': 'the admin password is needed for this download'}
        if not WS.on:
            return 409, {'ok': False, 'error': 'nothing captured yet'}
        data = WS.pcap()
        tok = os.urandom(16).hex()
        name = 'zigmon-gw-d4e5f6-wifi-20261129-101500.pcap'
        DL['tickets'][tok] = {'name': name, 'size': len(data), 'what': what, 'until': time.time() + 60, 'body': data}
        return 200, {'ok': True, 'url': '/api/dl/' + tok, 'name': name, 'size': len(data), 'zero_nvs': False}
    parts = {p['label']: p for p in storage()['partitions']}
    secret = what in ('flash', 'coredump') or (what == 'part' and parts.get(label, {}).get('kind') in ('nvs', 'nvs_keys', 'coredump'))
    if what not in ('image', 'part', 'flash', 'log', 'coredump'):
        return 400, {'ok': False, 'error': 'what: image, part, flash, log or coredump'}
    if what in ('image', 'part') and label not in parts:
        return 400, {'ok': False, 'error': 'label: no such partition'}
    if what == 'image' and not parts[label].get('image'):
        return 409, {'ok': False, 'error': 'that partition holds no firmware image'}
    if what == 'log' and not DATAFS['on']:
        return 409, {'ok': False, 'error': 'the persistent log needs the data partition (System page)'}
    if what == 'coredump' and not COREDUMP['present']:
        return 409, {'ok': False, 'error': 'there is no core dump'}
    if secret and body.get('password') != ADMIN_PASSWORD:
        return 403, {'ok': False, 'error': 'the admin password is needed for this download (it holds the gateway\'s secrets)'}
    size = {'image': lambda: parts[label]['image'], 'part': lambda: parts[label]['size'], 'flash': lambda: 16777216,
            'log': lambda: DATAFS['log'], 'coredump': lambda: COREDUMP['size']}[what]()
    tok = os.urandom(16).hex()
    name = dl_name(what, label, body.get('nvs', True) is not False)
    DL['tickets'][tok] = {'name': name, 'size': size, 'what': what, 'until': time.time() + 60}
    return 200, {'ok': True, 'url': '/api/dl/' + tok, 'name': name, 'size': size, 'zero_nvs': what == 'flash' and body.get('nvs') is False}


# ---- (1.1.0) the ir and rf433 modules: off by default; "irrf" switches both on with made-up units,
# buttons and codes, "irrf-learn" also has learning running with a few captures.
IRRF_ON = MODE in ('irrf', 'irrf-learn')
AC_PROTOCOLS = sorted(['AIRTON', 'AIRWELL', 'AMCOR', 'ARGO', 'BOSCH144', 'CARRIER_AC64', 'COOLIX', 'CORONA_AC', 'DAIKIN', 'DAIKIN128',
                       'DAIKIN152', 'DAIKIN160', 'DAIKIN176', 'DAIKIN2', 'DAIKIN216', 'DAIKIN64', 'DELONGHI_AC', 'ECOCLIM', 'ELECTRA_AC',
                       'FUJITSU_AC', 'GOODWEATHER', 'GREE', 'HAIER_AC', 'HAIER_AC176', 'HAIER_AC_YRW02', 'HITACHI_AC', 'HITACHI_AC1',
                       'HITACHI_AC264', 'HITACHI_AC296', 'HITACHI_AC344', 'HITACHI_AC424', 'KELON', 'KELVINATOR', 'LG', 'LG2', 'MIDEA',
                       'MIRAGE', 'MITSUBISHI112', 'MITSUBISHI136', 'MITSUBISHI_AC', 'MITSUBISHI_HEAVY_152', 'MITSUBISHI_HEAVY_88',
                       'NEOCLIMA', 'PANASONIC_AC', 'PANASONIC_AC32', 'RHOSS', 'SAMSUNG_AC', 'SANYO_AC', 'SANYO_AC88', 'SHARP_AC',
                       'TCL112AC', 'TECHNIBEL_AC', 'TECO', 'TEKNOPOINT', 'TOSHIBA_AC', 'TRANSCOLD', 'TROTEC', 'TRUMA', 'VESTEL_AC',
                       'VOLTAS', 'WHIRLPOOL_AC', 'YORK'])
IR = {'enabled': IRRF_ON, 'send_pin': 4 if IRRF_ON else -1, 'recv_pin': 5 if IRRF_ON else -1, 'carrier': 38, 'report': IRRF_ON,
      'learning': MODE == 'irrf-learn', 'learn_until': time.time() + 262}
IR_UNITS = [
    {'kind': 'ac', 'id': 'living', 'name': 'Living room', 'protocol': 'GREE', 'model': 1, 'min': 16, 'max': 30},
    {'kind': 'ac', 'id': 'bedroom', 'name': 'Bedroom', 'protocol': 'DAIKIN', 'model': -1, 'min': 18, 'max': 28}] if IRRF_ON else []
IR_CLIMATE = {'living': {'power': True, 'mode': 'cool', 'target': 23, 'fan': 'auto', 'swing': 'off',
                         'last': {'action': 'set', 'ok': True, 'at': NOW() - 420, 'msg': 'sent: cool 23°C, fan auto'}},
              'bedroom': {'power': False, 'mode': 'heat', 'target': 21, 'fan': 'low', 'swing': 'on', 'last': None}}
IR_BUTTONS = [
    {'kind': 'button', 'id': 'tv_power', 'name': 'Power', 'remote': 'Living room TV', 'code': 'NEC:32:0x20DF10EF', 'code_kind': 'protocol'},
    {'kind': 'button', 'id': 'tv_vol_up', 'name': 'Volume +', 'remote': 'Living room TV', 'code': 'NEC:32:0x20DF40BF', 'code_kind': 'protocol'},
    {'kind': 'button', 'id': 'tv_vol_down', 'name': 'Volume -', 'remote': 'Living room TV', 'code': 'NEC:32:0x20DFC03F', 'code_kind': 'protocol'},
    {'kind': 'button', 'id': 'tv_input', 'name': 'Input', 'remote': 'Living room TV', 'code': 'NEC:32:0x20DFD02F', 'code_kind': 'protocol'},
    {'kind': 'button', 'id': 'sb_power', 'name': 'Power', 'remote': 'Soundbar', 'code': 'SAMSUNG:32:0xE0E040BF', 'code_kind': 'protocol'},
    {'kind': 'button', 'id': 'fan_speed', 'name': 'Fan speed', 'remote': '', 'code': 'raw:38:#97', 'code_kind': 'raw'}] if IRRF_ON else []
IR_CAPTURES = [
    {'n': 7, 'at': NOW() - 4, 'kind': 'protocol', 'protocol': 'NEC', 'bits': 32, 'value': '0x20DF10EF', 'timings': 67, 'bytes': 0,
     'code': 'NEC:32:0x20DF10EF', 'match': 'Power'},
    {'n': 6, 'at': NOW() - 19, 'kind': 'raw', 'protocol': 'UNKNOWN', 'bits': 0, 'value': '0x8C2A61F3', 'timings': 131, 'bytes': 82,
     'code': 'raw:38:#131'},
    {'n': 5, 'at': NOW() - 33, 'kind': 'state', 'protocol': 'GREE', 'bits': 64, 'value': '0904205000200040', 'timings': 139, 'bytes': 0,
     'code': 'GREE:state:0904205000200040'},
    {'n': 4, 'at': NOW() - 51, 'kind': 'protocol', 'protocol': 'SONY', 'bits': 12, 'value': '0xA90', 'timings': 25, 'bytes': 0,
     'code': 'SONY:12:0xA90'}] if MODE == 'irrf-learn' else []

RF = {'enabled': IRRF_ON, 'radio': 'cc1101', 'sck': 12 if IRRF_ON else -1, 'miso': 13 if IRRF_ON else -1, 'mosi': 11 if IRRF_ON else -1,
      'csn': 10 if IRRF_ON else -1, 'gdo0': 6 if IRRF_ON else -1, 'gdo2': -1, 'tx_pin': -1, 'rx_pin': -1, 'freq_khz': 433920,
      'repeat': 10, 'report': True, 'learning': MODE == 'irrf-learn', 'learn_until': time.time() + 240}
RF_ITEMS = [
    {'kind': 'switch', 'id': 'lamp', 'name': 'Floor lamp', 'code': '1:24:5393:350', 'off_code': '1:24:5396:350', 'entity': 'rf433.lamp'},
    {'kind': 'button', 'id': 'gate', 'name': 'Garden gate', 'code': '1:24:13982985:320', 'entity': 'rf433.gate'},
    {'kind': 'sensor', 'id': 'hall_pir', 'name': 'Hall PIR', 'code': '1:24:9001234:360', 'hold': 30, 'entity': 'rf433.hall_pir'},
    {'kind': 'sensor', 'id': 'doorbell', 'name': 'Doorbell', 'code': '1:24:7001100:350', 'hold': 5, 'entity': 'rf433.doorbell'}] if IRRF_ON else []
RF_STATE = {'lamp': 'on', 'hall_pir_until': time.time() + 18, 'doorbell_seen': NOW() - 3600 * 5, 'hall_pir_seen': NOW() - 12}
RF_CAPTURES = [
    {'n': 12, 'at': NOW() - 3, 'protocol': 1, 'bits': 24, 'value': 1361, 'pulse': 352, 'count': 1, 'code': '1:24:1361:352', 'pair_with': 11},
    {'n': 11, 'at': NOW() - 6, 'protocol': 1, 'bits': 24, 'value': 1364, 'pulse': 349, 'count': 2, 'code': '1:24:1364:349'},
    {'n': 10, 'at': NOW() - 40, 'protocol': 1, 'bits': 24, 'value': 9001234, 'pulse': 361, 'count': 1, 'code': '1:24:9001234:361', 'match': 'Hall PIR'},
    {'n': 9, 'at': NOW() - 95, 'protocol': 2, 'bits': 24, 'value': 5592405, 'pulse': 645, 'count': 3, 'code': '2:24:5592405:645'}] if MODE == 'irrf-learn' else []
IR_MOD = {'id': 'ir', 'name': 'Infrared', 'version': '1.0.0', 'icon': 'remote'}
RF_MOD = {'id': 'rf433', 'name': '433 MHz', 'version': '1.0.0', 'icon': 'radio'}


def gpio_problem(pins_set):
    """(1.3.0) board::gpioProblem: a board without a free GPIO header wants the pins set first."""
    if BOARD['gpio_header'] or pins_set:
        return ''
    return 'the SLZB-06Mg26U has no free GPIO header: set the pins (to pads you soldered wires to) first'


def irrf_pins():
    out = [{'pin': 48, 'module': 'led', 'role': 'RGB LED'}]
    if IR['enabled']:
        out += [{'pin': IR['send_pin'], 'module': 'ir', 'role': 'IR send'}, {'pin': IR['recv_pin'], 'module': 'ir', 'role': 'IR receive'}]
    if RF['enabled']:
        keys = ['sck', 'miso', 'mosi', 'csn', 'gdo0', 'gdo2'] if RF['radio'] == 'cc1101' else ['tx_pin', 'rx_pin']
        out += [{'pin': RF[k], 'module': 'rf433', 'role': k.upper()} for k in keys if RF[k] >= 0]
    return [p for p in out if p['pin'] >= 0]


def irrf_modules():
    def ov(on, text):
        return {'text': text if on else 'Off', 'level': 'ok' if on else 'info'}
    return [dict(IR_MOD, enabled=IR['enabled'], overview=ov(IR['enabled'], '%d AC units, %d buttons' % (len(IR_UNITS), len(IR_BUTTONS)))),
            dict(RF_MOD, enabled=RF['enabled'], overview=ov(RF['enabled'], 'CC1101, 433.92 MHz: %d codes' % len(RF_ITEMS))),
            dict(LR_MOD, enabled=LR['enabled'], overview=ov(LR['enabled'], '%s: %d remotes, %d lights%s' % (
                'nRF24 + BLE' if LR['nrf24'] else 'BLE only', len(LR_REMOTES), sum(len(lr_lights(r)) for r in LR_REMOTES),
                ', detecting' if LR['detect'] != 'off' else '')))]


def ir_entities():
    if not IR['enabled']:
        return []
    out = []
    for u in IR_UNITS:
        out.append({'id': 'ir.' + u['id'], 'module': 'ir', 'type': 'climate', 'name': u['name'], 'actions': ['set', 'on', 'off', 'resend'],
                    'attrs': [{'key': 'mode', 'type': 'select', 'options': ['off', 'cool', 'heat', 'dry', 'fan', 'auto']},
                              {'key': 'target', 'type': 'number', 'unit': '°C', 'min': u['min'], 'max': u['max'], 'step': 1},
                              {'key': 'fan', 'type': 'select', 'options': ['auto', 'low', 'medium', 'high']},
                              {'key': 'swing', 'type': 'select', 'options': ['off', 'on']}], 'confirm': [], 'protocol': u['protocol'], 'model': u['model']})
    for b in IR_BUTTONS:
        out.append({'id': 'ir.' + b['id'], 'module': 'ir', 'type': 'button', 'name': b['name'], 'actions': ['press'], 'confirm': [],
                    **({'group': b['remote']} if b['remote'] else {})})
    return out


def ir_states():
    if not IR['enabled']:
        return {}
    out = {}
    for u in IR_UNITS:
        c = IR_CLIMATE.setdefault(u['id'], {'power': False, 'mode': 'cool', 'target': 24, 'fan': 'auto', 'swing': 'off', 'last': None})
        shown = c['mode'] if c['power'] else 'off'
        out['ir.' + u['id']] = {'available': IR['send_pin'] >= 0, 'value': shown, 'busy': False, 'last': c['last'],
                                'attrs': {'mode': shown, 'target': c['target'], 'fan': c['fan'], 'swing': c['swing'], 'power': c['power'], 'last_mode': c['mode']}}
    for b in IR_BUTTONS:
        out['ir.' + b['id']] = {'available': IR['send_pin'] >= 0, 'value': None, 'busy': False, 'last': None, 'attrs': {'remote': b['remote']}}
    return out


def ir_items():
    if not IR['enabled']:
        return []
    return [dict(u, entity='ir.' + u['id']) for u in IR_UNITS] + [dict(b, entity='ir.' + b['id']) for b in IR_BUTTONS]


def ir_command(eid, action, args):
    u = eid[3:]
    if u in IR_CLIMATE:
        c = IR_CLIMATE[u]
        if action in ('on', 'off'):
            c['power'] = action == 'on'
        elif action == 'set':
            vals = (args or {}).get('values') or {(args or {}).get('attr'): (args or {}).get('value')}
            for k, v in vals.items():
                if k == 'mode':
                    if v == 'off':
                        c['power'] = False
                    else:
                        c['mode'], c['power'] = v, True
                elif k in ('target', 'fan', 'swing'):
                    c[k] = int(v) if k == 'target' else v
        c['last'] = {'action': action, 'ok': True, 'at': NOW(), 'msg': ('sent: %s %d°C, fan %s' % (c['mode'] if c['power'] else 'off', c['target'], c['fan']))
                     if c['power'] or action != 'set' else 'kept; sent with the next "on"'}


def ir_api(p, body):
    if p == '/m/ir':
        settings = {k: IR[k] for k in ('enabled', 'send_pin', 'recv_pin', 'carrier', 'report', 'learning')}
        settings.update({'library': True, 'gpio_problem': gpio_problem(IR['send_pin'] >= 0 or IR['recv_pin'] >= 0), 'ac_units': ['%s | %s | %s' % (u['id'], u['name'], u['protocol']) for u in IR_UNITS],
                         'buttons': ['%s | %s | %s | %s' % (b['id'], b['name'], b['remote'], b['code']) for b in IR_BUTTONS]})
        return 200, {'ok': True, 'module': dict(IR_MOD, enabled=IR['enabled']), 'schema': {'settings': [
            {'key': 'enabled', 'label': 'Enabled', 'type': 'bool'}, {'key': 'send_pin', 'label': 'Send GPIO', 'type': 'number', 'min': -1, 'max': 48},
            {'key': 'recv_pin', 'label': 'Receive GPIO', 'type': 'number', 'min': -1, 'max': 48},
            {'key': 'carrier', 'label': 'Carrier', 'type': 'number', 'min': 30, 'max': 56, 'unit': 'kHz'},
            {'key': 'report', 'label': 'Report received codes', 'type': 'bool'},
            {'key': 'ac_units', 'label': 'AC units', 'type': 'objects', 'web': False}, {'key': 'buttons', 'label': 'Learned buttons', 'type': 'objects', 'web': False}]},
            'settings': settings, 'items': ir_items(), 'entities': ir_entities(), 'states': ir_states(), 'discover': {}}
    if p == '/m/ir/settings':
        for k in ('enabled', 'send_pin', 'recv_pin', 'carrier', 'report'):
            if k in body:
                IR[k] = body[k]
        if IR['enabled'] and IR['send_pin'] < 0 and IR['recv_pin'] < 0:
            IR['enabled'] = False
            return 400, {'ok': False, 'error': 'send_pin: set a send or a receive GPIO first'}
        if IR['enabled'] and 48 in (IR['send_pin'], IR['recv_pin']):
            return 400, {'ok': False, 'error': 'send_pin: GPIO 48 is used by led (RGB LED)'}
        return 200, {'ok': True}
    if p == '/m/ir/x/protocols':
        return 200, {'ok': True, 'protocols': AC_PROTOCOLS}
    if p in ('/m/ir/x/pins', '/m/rf433/x/pins'):
        return 200, {'ok': True, 'pins': irrf_pins()}
    if p == '/m/ir/x/learn':
        if body is not None:
            IR['learning'] = bool(body.get('on', True))
            IR['learn_until'] = time.time() + 300
            if body.get('clear'):
                IR_CAPTURES.clear()
        on = IR['learning'] and time.time() < IR['learn_until']
        return 200, {'ok': True, 'learning': on, 'left_s': int(IR['learn_until'] - time.time()) if on else 0, 'recv_pin': IR['recv_pin'], 'captures': IR_CAPTURES}
    if p == '/m/ir/x/unit':
        u = next((x for x in IR_UNITS if x['id'] == body.get('id')), None)
        if u is None:
            u = {'kind': 'ac', 'id': re.sub(r'[^a-z0-9]+', '_', body['name'].lower()).strip('_')[:16] or 'item'}
            IR_UNITS.append(u)
        u.update({'name': body['name'], 'protocol': body['protocol'], 'model': body.get('model', -1), 'min': body.get('min', 16), 'max': body.get('max', 30)})
        return 200, {'ok': True, 'id': u['id'], 'entity': 'ir.' + u['id']}
    if p == '/m/ir/x/save':
        c = next((x for x in IR_CAPTURES if x['n'] == body.get('capture')), None)
        if c is None:
            return 404, {'ok': False, 'error': 'no such capture'}
        bid = re.sub(r'[^a-z0-9]+', '_', body['name'].lower()).strip('_')[:16] or 'item'
        IR_BUTTONS.append({'kind': 'button', 'id': bid, 'name': body['name'], 'remote': body.get('remote', ''), 'code': c['code'], 'code_kind': c['kind']})
        return 200, {'ok': True, 'id': bid, 'entity': 'ir.' + bid}
    if p == '/m/ir/x/button':
        b = next((x for x in IR_BUTTONS if x['id'] == body.get('id')), None)
        if b:
            b.update({k: body[k] for k in ('name', 'remote') if k in body})
        return 200, {'ok': True}
    if p in ('/m/ir/x/unit_delete', '/m/ir/x/button_delete'):
        lst = IR_UNITS if 'unit' in p else IR_BUTTONS
        lst[:] = [x for x in lst if x['id'] != body.get('id')]
        return 200, {'ok': True}
    if p == '/m/ir/x/test':
        return 202, {'ok': True, 'job': 'jdeadbeef'}
    return 404, {'ok': False, 'error': 'not found'}


def rf_entities():
    if not RF['enabled']:
        return []
    t = {'switch': 'switch', 'button': 'button', 'sensor': 'binary_sensor'}
    a = {'switch': ['on', 'off'], 'button': ['press'], 'sensor': []}
    return [{'id': i['entity'], 'module': 'rf433', 'type': t[i['kind']], 'name': i['name'], 'actions': a[i['kind']], 'confirm': []} for i in RF_ITEMS]


def rf_states():
    if not RF['enabled']:
        return {}
    out = {}
    for i in RF_ITEMS:
        st = {'available': True, 'busy': False, 'last': None, 'attrs': {'code': i['code']}}
        if i['kind'] == 'switch':
            st['value'] = RF_STATE.get(i['id'], 'off')
            st['attrs']['assumed'] = True
        elif i['kind'] == 'sensor':
            st['value'] = time.time() < RF_STATE.get(i['id'] + '_until', 0)
            st['attrs'].update({'hold': i['hold'], 'last_seen': RF_STATE.get(i['id'] + '_seen', 0)})
        else:
            st['value'] = None
        out[i['entity']] = st
    return out


def rf_api(p, body):
    if p == '/m/rf433':
        settings = {k: RF[k] for k in ('enabled', 'radio', 'sck', 'miso', 'mosi', 'csn', 'gdo0', 'gdo2', 'tx_pin', 'rx_pin', 'freq_khz', 'repeat', 'report', 'learning')}
        settings.update({'library': True, 'radio_ok': RF['enabled'], 'radio_problem': '', 'codes': [],
                         'gpio_problem': gpio_problem(any(RF[k] >= 0 for k in (('sck', 'miso', 'mosi', 'csn', 'gdo0', 'gdo2') if RF['radio'] == 'cc1101' else ('tx_pin', 'rx_pin'))))})
        return 200, {'ok': True, 'module': dict(RF_MOD, enabled=RF['enabled']), 'schema': {'settings': [{'key': 'enabled', 'label': 'Enabled', 'type': 'bool'},
                                                                          {'key': 'codes', 'label': 'Learned codes', 'type': 'objects', 'web': False}]},
                     'settings': settings, 'items': RF_ITEMS if RF['enabled'] else [], 'entities': rf_entities(), 'states': rf_states(), 'discover': {}}
    if p == '/m/rf433/x/pins':
        return 200, {'ok': True, 'pins': irrf_pins()}
    if p == '/m/rf433/settings':
        for k in body:
            if k in RF:
                RF[k] = body[k]
        if RF['enabled'] and (any(RF[k] < 0 for k in ('sck', 'miso', 'mosi', 'csn', 'gdo0')) if RF['radio'] == 'cc1101'
                              else RF['tx_pin'] < 0 and RF['rx_pin'] < 0):   # checkRf
            RF['enabled'] = False
            return 400, {'ok': False, 'error': 'sck: the CC1101 needs SCK, MISO, MOSI, CSN and GDO0' if RF['radio'] == 'cc1101'
                         else "tx_pin: set the transmitter's or the receiver's GPIO (or both)"}
        return 200, {'ok': True}
    if p == '/m/rf433/x/learn':
        if body is not None:
            RF['learning'] = bool(body.get('on', True))
            RF['learn_until'] = time.time() + 300
            if body.get('clear'):
                RF_CAPTURES.clear()
        on = RF['learning'] and time.time() < RF['learn_until']
        return 200, {'ok': True, 'learning': on, 'left_s': int(RF['learn_until'] - time.time()) if on else 0, 'radio_ok': True, 'radio_problem': '', 'captures': RF_CAPTURES}
    if p == '/m/rf433/x/save':
        c = next((x for x in RF_CAPTURES if x['n'] == body.get('capture')), None)
        if c is None:
            return 404, {'ok': False, 'error': 'no such capture'}
        rid = re.sub(r'[^a-z0-9]+', '_', body['name'].lower()).strip('_')[:16] or 'item'
        it = {'kind': body.get('kind', 'button'), 'id': rid, 'name': body['name'], 'code': c['code'], 'entity': 'rf433.' + rid}
        if it['kind'] == 'switch':
            off = next((x for x in RF_CAPTURES if x['n'] == body.get('off')), None)
            it['off_code'] = off['code'] if off else ''
        if it['kind'] == 'sensor':
            it['hold'] = body.get('hold', 5)
        RF_ITEMS.append(it)
        return 200, {'ok': True, 'id': rid, 'entity': it['entity']}
    if p == '/m/rf433/x/entry':
        it = next((x for x in RF_ITEMS if x['id'] == body.get('id')), None)
        if it:
            it.update({k: body[k] for k in ('name', 'hold') if k in body})
        return 200, {'ok': True}
    if p == '/m/rf433/x/entry_delete':
        RF_ITEMS[:] = [x for x in RF_ITEMS if x['id'] != body.get('id')]
        return 200, {'ok': True}
    if p == '/m/rf433/x/test':
        return 202, {'ok': True, 'job': 'jdeadbeef'}
    return 404, {'ok': False, 'error': 'not found'}


def rf_command(eid, action):
    rid = eid[6:]
    if action in ('on', 'off'):
        RF_STATE[rid] = action


# ---- (1.2.0) Light remotes: off by default; "lightremote" switches it on with a cloned Mi-Light remote, a BLE
# lamp paired with an id of our own and a remote of learned keys; "lightremote-detect" also detects (with what
# it heard, sniffed and caught); "lightremote-ble" has no nRF24L01+ (BLE only) ----
LR_TEST_MODES = ('lightremote-test-ok', 'lightremote-test-ce', 'lightremote-test-deaf', 'lightremote-test-clone', 'lightremote-test-eth')
LR_RF002_MODES = ('lightremote-rf002', 'lightremote-rf002-learn')
LR_ON = MODE in LR_RF002_MODES + ('lightremote', 'lightremote-detect', 'lightremote-ble', 'lightremote-sniff', 'lightremote-activity', 'lightremote-target', 'lightremote-quiet',
                 'lightremote-silent', 'efr32') + LR_TEST_MODES
LR_MOD = {'id': 'lightremote', 'name': 'Light remotes', 'version': '1.0.0', 'icon': 'bulb',
          'description': 'Lamps of 2.4 GHz remotes and BLE lamps: clones the remote or pairs its own ID (nRF24L01+ optional)'}
LR = {'enabled': LR_ON, 'nrf24': MODE != 'lightremote-ble', 'ble': True, 'sck': 12, 'miso': 13, 'mosi': 11, 'csn': 17, 'ce': 16, 'irq': -1,
      'pa': '2', 'repeats': 20, 'report': True,
      'detect': {'lightremote-detect': 'detect', 'lightremote-sniff': 'sniff', 'lightremote-activity': 'activity', 'lightremote-target': 'target',
                 'lightremote-quiet': 'target', 'lightremote-silent': 'activity'}.get(MODE, 'off'),
      'detect_until': time.time() + 170, 'radio24': 'efr32' if SLZB else 'nrf24', 'efr32_available': SLZB}
LR_FEAT = {
    'milight_rgb_cct': ['onoff', 'brightness', 'brightness_step', 'color_temp', 'color_temp_step', 'color', 'saturation', 'night', 'white', 'full', 'half', 'modes', 'pair'],
    'milight_cct': ['onoff', 'brightness', 'brightness_step', 'color_temp', 'color_temp_step', 'night', 'full', 'half', 'pair'],
    'ble_lamp': ['onoff', 'brightness', 'brightness_step', 'color_temp', 'color_temp_step', 'night', 'full', 'half', 'pair'],
    'raw': ['onoff', 'brightness_step', 'night', 'full', 'half'],
    'rf002': ['onoff', 'brightness_step', 'color_temp_step', 'night', 'white', 'full', 'half']}
LR_REMOTES = [
    {'id': 'living', 'name': 'Living room', 'protocol': 'milight_rgb_cct', 'protocol_label': 'Mi-Light RGB+CCT (FUT092/FUT096)',
     'remote_id': '0x1a2b', 'cloned': True, 'zones': 2, 'all': False, 'backend': 'nrf24', 'zone_names': ['Sofa', 'Dining']},
    {'id': 'bedroom', 'name': 'Bedroom ceiling', 'protocol': 'ble_lamp', 'protocol_label': 'BLE lamp (LampSmart / FanLamp / ZhiJia style)',
     'remote_id': '0x5a1d2c3b', 'variant': 'lampsmart_v3', 'variant_label': 'LampSmart Pro v3', 'cloned': False, 'zones': 1, 'all': False,
     'backend': 'ble', 'zone_names': []},
    {'id': 'hall', 'name': 'Hall lamp', 'protocol': 'raw', 'protocol_label': 'Learned keys (raw)', 'cloned': False, 'zones': 1, 'all': False,
     'backend': 'nrf24', 'zone_names': [], 'keys': [
         {'id': 'hall_on', 'name': 'Hall on', 'zone': 1, 'func': 'on', 'counter': 6, 'backend': 'nrf24', 'code': 'nrf24 ch 18/43/72 1M addr 71c4a2 len 12 +counter'},
         {'id': 'hall_off', 'name': 'Hall off', 'zone': 1, 'func': 'off', 'counter': 6, 'backend': 'nrf24', 'code': 'nrf24 ch 18/43/72 1M addr 71c4a2 len 12 +counter'},
         {'id': 'hall_up', 'name': 'Hall brighter', 'zone': 1, 'func': 'bright_up', 'counter': 6, 'backend': 'nrf24', 'code': 'nrf24 ch 18/43/72 1M addr 71c4a2 len 12 +counter'},
         {'id': 'hall_down', 'name': 'Hall dimmer', 'zone': 1, 'func': 'bright_down', 'counter': 6, 'backend': 'nrf24', 'code': 'nrf24 ch 18/43/72 1M addr 71c4a2 len 12 +counter'},
         {'id': 'hall_moon', 'name': 'Hall night', 'zone': 1, 'func': 'night', 'counter': 6, 'backend': 'nrf24', 'code': 'nrf24 ch 18/43/72 1M addr 71c4a2 len 12 +counter'}]}]
if MODE == 'lightremote-ble':
    LR_REMOTES = [r for r in LR_REMOTES if r['backend'] == 'ble']
# (1.3.0) an SN-RF002 remote, receive only; its ID and key codes are made up
LR_RF002_ID = '5e1a0c3d7b29f4860a17'
LR_RF002_NAMES = ['on', 'off', 'full', 'half', 'sun', 'night', 'up', 'down', 'left', 'right', 'a_on', 'a_off', 'b_on', 'b_off', 'c_on', 'c_off',
                  'd_on', 'd_off']
LR_RF002_FUNC = {'on': 'on', 'off': 'off', 'full': 'full', 'half': 'half', 'sun': 'white', 'night': 'night', 'up': 'bright_up', 'down': 'bright_down',
                 'left': 'warmer', 'right': 'cooler'}


def lr_rf002_key(name, i):
    z = 'abcd'.index(name[0]) + 1 if name[1:2] == '_' else 0
    return {'id': 'bedroom_rc_%04x' % (0x3020 + i), 'name': name, 'zone': z, 'func': LR_RF002_FUNC.get(name, name[2:] if z else 'none'), 'counter': -1,
            'backend': 'rf002', 'code': 'rf002 key %04x' % (0x3020 + i)}


if MODE in LR_RF002_MODES:
    LR_REMOTES = [LR_REMOTES[0], {
        'id': 'bedroom_rc', 'name': 'Bedroom remote', 'protocol': 'rf002', 'protocol_label': 'IKK / EYLM SN-RF002 (receive only)',
        'remote_id': LR_RF002_ID, 'receive_only': True, 'entity': 'lightremote.bedroom_rc', 'cloned': False, 'zones': 2, 'all': False,
        'backend': 'rf002', 'zone_names': ['Bed', 'Desk'], 'presses': 23, 'last_press': 'down',
        'keys': [lr_rf002_key(n, i) for i, n in enumerate(LR_RF002_NAMES[:12 if MODE == 'lightremote-rf002' else 0])]}]
LR_RF002 = {'finding': MODE == 'lightremote-rf002', 'until': time.time() + 95, 'learn': None, 'learn_at': 0}
LR_LIGHT = {}


def lr_lights(r):
    zs = range(1, r['zones'] + 1)
    out = []
    for z in zs:
        nm = r['zone_names'][z - 1] if z - 1 < len(r['zone_names']) and r['zone_names'][z - 1] else (r['name'] if r['zones'] == 1 else '%s %d' % (r['name'], z))
        out.append({'entity': 'lightremote.%s_%d' % (r['id'], z), 'zone': z, 'name': nm})
    return out


def lr_light_state(eid):
    if eid not in LR_LIGHT:
        LR_LIGHT[eid] = {'on': eid.endswith('living_1') or eid.endswith('bedroom_1'), 'brightness': 70 if 'living' in eid else 40,
                         'color_temp': 300, 'hue': 32, 'saturation': 80, 'mode': 'white', 'heard': (int(time.time()) - 95) if 'living' in eid else None,
                         'source': 'heard' if 'living' in eid else 'sent'}
    return LR_LIGHT[eid]


def lr_items():
    if not LR['enabled']:
        return []
    out = []
    for r in LR_REMOTES:
        it = dict(r, kind='remote', lights=lr_lights(r))
        it['keys'] = [dict(k, entity='lightremote.' + k['id']) for k in r.get('keys', [])]
        out.append(it)
    return out


def lr_entities():
    if not LR['enabled']:
        return []
    out = []
    for r in LR_REMOTES:
        f = LR_FEAT[r['protocol']]
        ro = r['protocol'] == 'rf002'
        if ro:
            out.append({'id': r['entity'], 'module': 'lightremote', 'type': 'button', 'name': r['name'], 'actions': [], 'input': True,
                        'receive_only': True, 'protocol': 'rf002', 'presses': [k['name'] for k in r.get('keys', [])][:12],
                        'attrs': [{'key': 'press', 'label': 'Last press', 'type': 'string'}, {'key': 'presses', 'label': 'Presses', 'type': 'number'}],
                        'confirm': []})
        for l in lr_lights(r):
            acts = [] if ro else ['on', 'off', 'toggle', 'set', 'step'] + [a for a in ('night', 'white', 'full', 'half') if a in f] + \
                (['mode', 'speed_up', 'speed_down'] if 'modes' in f else []) + (['pair', 'unpair'] if 'pair' in f else [])
            attrs = [{'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100, 'step': 1}]
            if 'color_temp' in f:
                attrs.append({'key': 'color_temp', 'label': 'Colour temperature', 'type': 'number', 'unit': 'mired', 'min': 153, 'max': 370, 'step': 1})
            if 'color' in f:
                attrs += [{'key': 'hue', 'label': 'Hue', 'type': 'number', 'unit': '°', 'min': 0, 'max': 359, 'step': 1},
                          {'key': 'saturation', 'label': 'Saturation', 'type': 'number', 'unit': '%', 'min': 0, 'max': 100, 'step': 1},
                          {'key': 'color', 'label': 'Colour', 'type': 'color'}]
            out.append({'id': l['entity'], 'module': 'lightremote', 'type': 'light', 'name': l['name'], 'actions': acts, 'attrs': attrs,
                        'features': f, 'protocol': r['protocol'], 'remote': r.get('remote_id'), 'zone': l['zone'], 'assumed': True, 'confirm': []})
        for k in r.get('keys', []) if not ro else []:
            out.append({'id': 'lightremote.' + k['id'], 'module': 'lightremote', 'type': 'button', 'name': k['name'], 'actions': ['press'],
                        'group': r['id'], 'func': k['func'], 'confirm': []})
    return out


def lr_hex(h, s):
    import colorsys
    r, g, b = colorsys.hsv_to_rgb(h / 360.0, s / 100.0, 1)
    return '#%02x%02x%02x' % (int(r * 255 + .5), int(g * 255 + .5), int(b * 255 + .5))


def lr_states():
    if not LR['enabled']:
        return {}
    out = {}
    for r in LR_REMOTES:
        f = LR_FEAT[r['protocol']]
        for l in lr_lights(r):
            s = lr_light_state(l['entity'])
            a = {'brightness': s['brightness'], 'assumed': True, 'heard': s['heard'], 'source': s['source'], 'night': s['mode'] == 'night' and s['on']}
            if 'color_temp' in f:
                a.update(color_temp=s['color_temp'], kelvin=int(round(1e6 / s['color_temp'])))
            if 'color' in f:
                a.update(hue=s['hue'], saturation=s['saturation'], color=lr_hex(s['hue'], s['saturation']))
            a['mode'] = s['mode']
            out[l['entity']] = {'available': r['backend'] == 'ble' or LR['nrf24'], 'value': 'on' if s['on'] else 'off', 'busy': False, 'attrs': a, 'last': None}
        if r['protocol'] == 'rf002':
            out[r['entity']] = {'available': LR['nrf24'], 'value': r.get('last_press'), 'busy': False,
                                'attrs': {'press': r.get('last_press'), 'presses': r.get('presses', 0), 'at': int(time.time()) - 40}, 'last': None}
            continue
        for k in r.get('keys', []):
            out['lightremote.' + k['id']] = {'available': True, 'value': None, 'busy': False, 'attrs': {'code': k['code'], 'presses': 3}, 'last': None}
    return out


def lr_command(eid, action, args):
    if eid not in LR_LIGHT and not eid.startswith('lightremote.'):
        return
    s = lr_light_state(eid)
    args = args or {}
    if action in ('on', 'off'):
        s['on'] = action == 'on'
    elif action == 'toggle':
        s['on'] = not s['on']
    elif action in ('night', 'white'):
        s['on'], s['mode'] = True, action
    elif action in ('full', 'half'):
        s['on'], s['brightness'], s['mode'] = True, 100 if action == 'full' else 50, 'white'
    elif action in ('set', 'step'):
        attr = args.get('attr', 'brightness')
        v = args.get('delta' if action == 'step' else 'value', args.get('value'))
        if attr == 'color':
            import colorsys
            h = v.lstrip('#')
            hh, ss, _vv = colorsys.rgb_to_hsv(*[int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)])
            s.update(hue=int(hh * 360), saturation=int(ss * 100), mode='color', on=True)
        elif attr in ('brightness', 'color_temp', 'hue', 'saturation'):
            s[attr] = (s[attr] + int(v)) if action == 'step' else int(v)
            s['on'] = True
            if attr in ('hue', 'saturation'):
                s['mode'] = 'color'
            elif attr == 'color_temp':
                s['mode'] = 'white'
    s['source'] = 'sent'


LR_DETECT = {
    'heard': [
        {'n': 31, 'at': int(time.time()) - 4, 'backend': 'nrf24', 'protocol': 'milight_cct', 'protocol_label': 'Mi-Light CCT (FUT007/FUT091 v1)',
         'remote': '0x7c41', 'count': 14, 'rssi': 0, 'zones': [0, 1, 2], 'keys': ['on', 'off', 'bright_up', 'warmer', 'night'], 'last': 'on', 'last_zone': 1,
         'packet': '5a7c4101081d1d'},
        {'n': 30, 'at': int(time.time()) - 20, 'backend': 'ble', 'protocol': 'ble_lamp', 'protocol_label': 'FanLamp Pro v2', 'variant': 'fanlamp_v2',
         'remote': '0x9e01c2d4', 'count': 6, 'rssi': -61, 'zones': [1], 'keys': ['on', 'bright'], 'last': 'bright', 'last_zone': 1},
        {'n': 29, 'at': int(time.time()) - 60, 'backend': 'nrf24', 'protocol': 'milight_rgb_cct', 'protocol_label': 'Mi-Light RGB+CCT (FUT092/FUT096)',
         'remote': '0x1a2b', 'count': 9, 'rssi': 0, 'zones': [1, 2], 'keys': ['on', 'bright'], 'last': 'bright', 'last_zone': 2, 'known': 'living'}],
    'sniff': [
        {'n': 33, 'at': int(time.time()) - 3, 'ch': 18, 'mhz': 2418, 'rate': '1M', 'kind': 'esb', 'addr': 'a271c4', 'aw': 3, 'len': 8, 'count': 23,
         'crc_ok': True, 'payloads': ['5501000d42a00e17', '5501000c42a00e16', '5501000b42a00e15'], 'counter': 3},
        {'n': 32, 'at': int(time.time()) - 9, 'ch': 77, 'mhz': 2477, 'rate': '1M', 'kind': 'xn297', 'addr': '0aa1b2c3d4', 'aw': 5, 'len': 10, 'count': 5,
         'crc_ok': False, 'payloads': ['c10233f0aa00000000ff']}],
    'captures': [
        {'n': 35, 'at': int(time.time()) - 2, 'backend': 'nrf24', 'code': 'nrf24 ch 18/43 1M addr a271c4 len 12 +counter', 'data': '085501000d42a00e17c3c4ff',
         'len': 12, 'count': 4, 'rssi': 0, 'counter': 6},
        {'n': 34, 'at': int(time.time()) - 15, 'backend': 'ble', 'code': 'ble 22 bytes', 'data': '0201021303f0081054a90c33a1de7f8812b4c90e2d11',
         'len': 22, 'count': 11, 'rssi': -58, 'counter': -1, 'family': 'LampSmart Pro style (BLE)'}]}


LR_BURST = {'n': 7, 'mac': 'C1:9E:42:07:3A:5D', 'random': True, 'rssi': -47, 'rssi_max': -41, 'base': 0, 'press': 64, 'base_10s': 0, 'press_10s': 128,
            'burst': True, 'new': True, 'ago_ms': 300, 'data': '02010612fff0ff6db64378a5e8f1c2d3b04a09', 'company': 'fff0', 'mfr': '6db64378a5e8f1c2d3b04a09',
            'payloads': ['02010612fff0ff6db64378a5e8f1c2d3b04a09', '02010612fff0ff6db64378a5e8f1c2d3b04a08', '02010612fff0ff6db64378a5e8f1c2d3b04a07'], 'changes': [18]}


def lr_detect():
    on = LR['detect'] in ('detect', 'sniff', 'listen') and time.time() < LR['detect_until']
    if not on and LR['detect'] in ('detect', 'sniff', 'listen'):
        LR['detect'] = 'off'
    mode = LR['detect'] if LR['detect'] in ('detect', 'sniff', 'listen') else 'off'
    d = {'ok': True, 'mode': mode, 'left_s': int(LR['detect_until'] - time.time()) if on else 0, 'nrf24': LR['nrf24'], 'ble': True, 'plus': True,
         'phase': 'press', 'base_left_s': 0, 'bursts': [], 'counters': {}, 'listening': []}
    if mode == 'detect':
        d['listening'] = (['nRF24L01+: the Mi-Light PL1167 sync words at 1M, 4-byte address, CRC off, on ch 72/41/10 11/42/73 6/41/76 5/40/75, 20 ms each']
                          if LR['nrf24'] else []) + ['BLE: passive scan of every advertiser; the lamp families\' headers decoded, any device that bursts while you press listed']
        d['counters'] = {'nrf24_rx': 31, 'nrf24_decoded': 23, 'sniff_rx': 0, 'sniff_known': 0, 'ble_adverts': 1874, 'ble_lamp': 6, 'ble_devices': 19, 'ble_bursts': 1}
    if mode == 'sniff':
        d['listening'] = ['nRF24L01+: every channel 0-125 (2400-2525 MHz) at 1M, 2M and 250k, promiscuous (address 00 AA / 00 55, 2 bytes) and the XN297 '
                          'preamble, CRC off, 32-byte payloads, 8 ms each (a round: 10 s)',
                          'BLE: passive scan of every advertiser; the lamp families\' headers decoded, any device that bursts while you press listed']
        d['counters'] = {'nrf24_rx': 0, 'nrf24_decoded': 0, 'sniff_rx': 1311, 'sniff_known': 0, 'ble_adverts': 2210, 'ble_lamp': 0, 'ble_devices': 21, 'ble_bursts': 0}
        d['raw'] = {'groups': [], 'changes': [], 'counts': []}
    if MODE == 'lightremote-detect' or LR.get('found'):
        d['bursts'] = [LR_BURST]
        heard = [x for x in LR_DETECT['heard'] if LR['nrf24'] or x['backend'] == 'ble']
        d.update(heard=heard, sniff=LR_DETECT['sniff'] if LR['nrf24'] else [], captures=[c for c in LR_DETECT['captures'] if LR['nrf24'] or c['backend'] == 'ble'])
    else:
        d.update(heard=[], sniff=[], captures=[])
    return d




# ---- (diagnostics, PROTOCOL.md 11.9.5) "lightremote-activity": the channel activity sweep, pressing, the remote found on
# ch 20 and 71 beside a busy Wi-Fi 6; "lightremote-target": the targeted sniff of those, with repeated packets;
# "lightremote-quiet": the targeted sniff where the power detector saw the remote but no packet repeats ----
def lr_activity(pressing=True):
    import math
    base, press, level, flags = [], [], [], ''
    for c in range(126):
        b = 0
        if 26 <= c <= 48:
            b = int(420 * math.exp(-((c - 37) / 6.0) ** 2))
        if c in (2, 26, 80):
            b = max(b, 60)
        p = b
        if c in (20, 71):
            p = 860 if c == 20 else 930
        elif c in (19, 21, 70, 72):
            p = 120
        base.append(b)
        press.append(p if pressing else 0)
        level.append(220 if c in (20, 71) and pressing else min(255, b // 3))
        f = 'q'
        if pressing and c in (20, 71, 19, 21, 70, 72) and b <= 20:
            f = 'p'
        elif b >= 20 or p >= 20:
            f = 'b'
        flags += f
    chans = [{'ch': 71, 'mhz': 2471, 'flag': 'press', 'base': 0, 'press': 930}, {'ch': 20, 'mhz': 2420, 'flag': 'press', 'base': 0, 'press': 860},
             {'ch': 21, 'mhz': 2421, 'flag': 'press', 'base': 0, 'press': 120, 'wifi': 1}, {'ch': 19, 'mhz': 2419, 'flag': 'press', 'base': 0, 'press': 120, 'wifi': 1}] if pressing else []
    return {'phase': 'press' if pressing else 'base', 'sweeps': [48, 61 if pressing else 0], 'dwell_us': 1000, 'threshold_dbm': -64, 'level': level, 'base': base,
            'press': press, 'flags': flags, 'channels': chans,
            'wifi': [{'wifi': 1, 'from': 1, 'to': 23, 'own': False}, {'wifi': 6, 'from': 26, 'to': 48, 'own': True}, {'wifi': 11, 'from': 51, 'to': 73, 'own': False}],
            'ble_adv': [2, 26, 80]}


def lr_target(real=True):
    groups, raw = [], []
    if real:
        groups = [
            {'n': 412, 'variant': 'promisc_aa', 'rate': '1M', 'chs': [20, 71], 'count': 23, 'press': 23, 'base': 0, 'stable': 12, 'real': True,
             'data': '9c3a51e201070021b40e55c33a18f0e21d7c9b04aa17d9e3c0115f2a', 'kind': None},
            {'n': 398, 'variant': 'promisc_aa', 'rate': '1M', 'chs': [20], 'count': 9, 'press': 9, 'base': 0, 'stable': 12, 'real': True,
             'data': '9c3a51e202080022b10e55c3e8019aa7cc2e4d0b8812f05ad7c3e94b'},
            {'n': 371, 'variant': 'xn297', 'rate': '1M', 'chs': [71], 'count': 4, 'press': 4, 'base': 0, 'stable': 9, 'real': True,
             'data': '7a8b1aa8f185bcf9e5a0c4d1e3f20b8a7c6d5e4f3a2b1c0d9e8f7a6b', 'xn297': '993aa142742150a9c74f8a10e3f20b8a7c6d5e4f3a2b1c0d9e8f7a6b'},
            {'n': 300, 'variant': 'promisc_55', 'rate': '2M', 'chs': [20], 'count': 1, 'press': 1, 'base': 0, 'stable': 32, 'real': False,
             'data': 'e2b1704c9f0d8a33215cb7e60f4a9d12873bc0ee5d21a76f0c39b84e'}]
        for g in groups:
            if not g.get('kind'):
                g.pop('kind', None)
    for i in range(24):
        ch = [20, 71][i % 2]
        if real and i % 3 == 0:
            data = groups[i % 2 and 1 or 0]['data']
        else:
            data = ''.join('%02x' % ((i * 37 + k * 59 + 11) & 255) for k in range(32))
        raw.append({'n': 412 - i, 'ago_ms': 120 * i, 'ch': ch, 'rate': ['1M', '2M', '250k'][i % 3], 'variant': ['promisc_aa', 'promisc_55', 'xn297'][(i // 3) % 3],
                    'phase': 'press' if i < 18 else 'base', 'rpd': i % 3 == 0, 'data': data})
    counts = [{'variant': 'promisc_aa', 'label': 'promiscuous 00 AA', 'rate': '1M', 'base': 11, 'press': 96, 'base_10s': 21, 'press_10s': 384 if real else 26},
              {'variant': 'promisc_aa', 'label': 'promiscuous 00 AA', 'rate': '2M', 'base': 7, 'press': 9, 'base_10s': 14, 'press_10s': 18},
              {'variant': 'promisc_aa', 'label': 'promiscuous 00 AA', 'rate': '250k', 'base': 3, 'press': 4, 'base_10s': 6, 'press_10s': 8},
              {'variant': 'promisc_55', 'label': 'promiscuous 00 55', 'rate': '1M', 'base': 9, 'press': 14, 'base_10s': 18, 'press_10s': 28},
              {'variant': 'xn297', 'label': 'XN297 preamble 71 0F 55', 'rate': '1M', 'base': 0, 'press': 4 if real else 0, 'base_10s': 0, 'press_10s': 16 if real else 0}]
    changes = [{'variant': 'promisc_aa', 'rate': '1M', 'packets': 2, 'len': 12, 'bytes': [4, 5, 7, 9]}] if real else []
    return {'channels': [20, 71], 'dwell_ms': 150, 'listen_ms': [5000, 25000], 'rx': 412 if real else 160, 'known': 4 if real else 0,
            'counts': counts, 'groups': groups if real else [], 'changes': changes, 'raw': raw}


# "Test radio" end to end (lr_diag.h RadioTest): the four steps as the firmware words them
def lr_radio_test(kind):
    where = 'SCK%d/MISO%d/MOSI%d CE%d CSN%d' % (LR['sck'], LR['miso'], LR['mosi'], LR['ce'], LR['csn'])
    found = 'nRF24L01+ (or compatible) found on ' + where
    ce = LR['ce']
    if kind == 'spi':
        txt = 'Nothing answers on %s: CSN and CE swapped? 3.3 V? the 10 uF capacitor?' % where
        return {'done': True, 'ok': False, 'text': txt, 'steps': [
            {'step': 'spi', 'label': 'SPI', 'level': 'fail', 'text': txt},
            {'step': 'ce_tx', 'label': 'CE and transmitter', 'level': 'skip', 'text': 'Skipped: nothing answers on SPI.'},
            {'step': 'rx', 'label': 'Receiver', 'level': 'skip', 'text': 'Skipped: nothing answers on SPI.'},
            {'step': 'power', 'label': 'Power supply', 'level': 'skip', 'text': 'Skipped: nothing answers on SPI.'}]}
    wifi = kind != 'eth'
    band = (27, 47) if wifi else (0, 125)
    tx = {'result': 'no_ce' if kind == 'ce' else 'ok', 'ch': 100, 'us': 4000 if kind == 'ce' else 465,
          'status': '0e' if kind == 'ce' else '2e', 'fifo_status': '01' if kind == 'ce' else '11', 'ce': ce}
    hits, noise = {'ok': (418, 63), 'ce': (0, 0), 'deaf': (0, 0), 'clone': (0, 41), 'eth': (7, 112)}[kind]
    verdict = {'ok': 'ok', 'ce': 'deaf', 'deaf': 'deaf', 'clone': 'no_rpd', 'eth': 'ok_no_wifi'}[kind]
    rx = {'verdict': verdict, 'wifi': wifi, 'wifi_channel': 6 if wifi else 0, 'from': band[0], 'to': band[1], 'samples': 600,
          'rpd_hits': hits, 'noise': noise, 'listen_ms': 840 if wifi else 1008}
    s_spi = {'step': 'spi', 'label': 'SPI', 'level': 'ok', 'text': found}
    if kind == 'ce':
        s_tx = {'step': 'ce_tx', 'label': 'CE and transmitter', 'level': 'fail',
                'text': 'CE (module pin 3) does not reach the chip: check the wire to GPIO %d. The test packet stayed in the TX FIFO after a 15 us '
                        'CE pulse (no TX_DS, FIFO_STATUS 01).' % ce}
    else:
        s_tx = {'step': 'ce_tx', 'label': 'CE and transmitter', 'level': 'ok',
                'text': 'CE (GPIO %d) works: a test packet went out on ch 100, 0.4 ms after the CE pulse (TX_DS).' % ce}
    ce_too = ' Expected while CE does not reach the chip: it listens only with CE high.' if kind == 'ce' else ''
    s_rx = {'step': 'rx', 'label': 'Receiver', 'level': {'ok': 'ok', 'ce': 'fail', 'deaf': 'fail', 'clone': 'warn', 'eth': 'ok'}[kind], 'text': {
        'ok': 'The receiver hears the 2.4 GHz band: 418 RPD hits in 600 samples on ch 27-47 (the gateway\'s own Wi-Fi, channel 6), 63 noise packets.',
        'ce': 'The receiver hears nothing, not even the gateway\'s own Wi-Fi (ch 27-47, Wi-Fi channel 6): 0 RPD hits in 600 samples, 0 noise packets. '
              'Power (3.3 V, the 10 uF capacitor at the module), the module, or an RPD-less clone.' + ce_too,
        'deaf': 'The receiver hears nothing, not even the gateway\'s own Wi-Fi (ch 27-47, Wi-Fi channel 6): 0 RPD hits in 600 samples, 0 noise packets. '
                'Power (3.3 V, the 10 uF capacitor at the module), the module, or an RPD-less clone.',
        'clone': 'The receiver works but its power detector does not: 0 RPD hits on the gateway\'s own Wi-Fi (ch 27-47), yet 41 noise packets. '
                 'An RPD-less clone: Channel activity counts noise packets instead.',
        'eth': 'No Wi-Fi of its own (Ethernet): the own-Wi-Fi check is skipped. The receiver hears: 7 RPD hits on ch 0-125, 112 noise packets.'}[kind]}
    s_pw = {'step': 'power', 'label': 'Power supply', 'level': {'ok': 'ok', 'ce': 'skip', 'deaf': 'warn', 'clone': 'ok', 'eth': 'ok'}[kind], 'text': {
        'ce': 'Fix CE first: without it the chip neither sends nor receives (a hint, nothing is measured).',
        'deaf': 'It transmits but does not receive: that is usually a noisy or weak 3.3 V. Solder a 10 uF (up to 47 uF) capacitor across VCC and GND '
                'right at the module; a PA+LNA module needs its own 3.3 V regulator (a hint, nothing is measured).'}.get(
        kind, 'It transmits and receives: the supply holds (a hint, nothing is measured).')}
    steps = [s_spi, s_tx, s_rx, s_pw]
    fail = next((x for x in steps if x['level'] == 'fail'), None)
    warn = next((x for x in steps if x['level'] == 'warn'), None)
    text = (fail or warn or {'text': found + '. CE, transmitter and receiver work.'})['text']
    return {'done': True, 'ok': fail is None, 'text': text, 'steps': steps, 'tx': tx, 'rx': rx,
            'measure': 'noise' if kind == 'clone' else 'rpd'}


LR_TEST = {'last': lr_radio_test(MODE[len('lightremote-test-'):]) if MODE in LR_TEST_MODES else
           lr_radio_test('ce') if MODE == 'lightremote-silent' else None}
LR_MEASURE = {'set': 'auto'}


def lr_measure():
    if LR_MEASURE['set'] != 'auto':
        return LR_MEASURE['set']
    return (LR_TEST['last'] or {}).get('measure', 'rpd')


def lr_silent():
    z = [0] * 126
    return {'phase': 'press', 'sweeps': [47, 38], 'dwell_us': 1000, 'threshold_dbm': -64, 'level': z, 'base': z, 'press': list(z), 'flags': 'q' * 126,
            'channels': [], 'silent': True, 'measure': lr_measure(),
            'wifi': [{'wifi': 1, 'from': 1, 'to': 23, 'own': False}, {'wifi': 6, 'from': 26, 'to': 48, 'own': True}, {'wifi': 11, 'from': 51, 'to': 73, 'own': False}],
            'ble_adv': [2, 26, 80]}


LR_DIAG = {'mode': 'off'}
if MODE in ('lightremote-activity', 'lightremote-silent'):
    LR_DIAG = {'mode': 'activity', 'until': time.time() + 150}
elif MODE in ('lightremote-target', 'lightremote-quiet'):
    LR_DIAG = {'mode': 'target', 'until': time.time() + 120}


def lr_diag(dump=False):
    on = LR_DIAG['mode'] != 'off' and time.time() < LR_DIAG.get('until', 0)
    if not on:
        LR_DIAG['mode'] = 'off'
    seen = MODE in ('lightremote-activity', 'lightremote-target', 'lightremote-quiet', 'lightremote-test-clone') or LR_DIAG.get('ran')
    d = {'ok': True, 'mode': LR_DIAG['mode'], 'left_s': int(LR_DIAG.get('until', 0) - time.time()) if on else 0, 'nrf24': LR['nrf24'], 'plus': True, 'ble': True,
         'wifi_channel': 6, 'phase': LR_DIAG.get('phase', 'press'), 'base_left_s': 0,
         'radio': {'read': True, 'after': 'promisc_aa', 'ch': 20, 'rate': '1M', 'ok': True,
                   'regs': {'CONFIG': '0b', 'EN_AA': '00', 'EN_RXADDR': '02', 'SETUP_AW': '00', 'SETUP_RETR': '00', 'RF_CH': '14', 'RF_SETUP': '05', 'STATUS': '0e',
                            'RPD': '00', 'RX_PW_P1': '20', 'DYNPD': '00', 'FEATURE': '00', 'RX_ADDR_P0': 'e7e7e7e7e7', 'RX_ADDR_P1': 'aa00c2c2c2'}},
         'activity': lr_silent() if MODE == 'lightremote-silent' else dict(lr_activity(True), measure=lr_measure()) if seen else {'phase': 'base', 'sweeps': [0, 0], 'dwell_us': 1000, 'threshold_dbm': -64, 'level': [0] * 126, 'base': [0] * 126,
                                                     'press': [0] * 126, 'flags': 'q' * 126, 'channels': [], 'wifi': [], 'ble_adv': [2, 26, 80]},
         'target': lr_target(MODE != 'lightremote-quiet') if MODE in ('lightremote-target', 'lightremote-quiet') or LR_DIAG.get('tran') else
         {'channels': [], 'dwell_ms': 150, 'listen_ms': [0, 0], 'rx': 0, 'known': 0, 'counts': [], 'groups': [], 'changes': [], 'raw': []},
         'listening': [], 'counters': {}, 'bursts': [], 'measure': LR_MEASURE['set'], 'radio_test': LR_TEST['last'] or {'done': False}}
    if dump:
        d.update(firmware='1.2.0', board='generic', uptime_s=3600, settings={k: LR[k] for k in ('sck', 'miso', 'mosi', 'csn', 'ce', 'irq', 'pa', 'repeats')},
                 detect=lr_detect(), ble_all=[], keys=[])
    return d


LR_LAYOUT = {'layout': {'len': 12, 'same': [0, 1, 2, 3, 8, 10], 'cmd': [4, 5, 7, 9], 'counter': 6, 'id_from': 0, 'id_len': 4, 'check': 'sum8', 'check_from': 0, 'check_at': 11},
             'keys': [{'id': 'hall_on', 'name': 'Hall on', 'data': '71c4a2085501000d42a00e17'}, {'id': 'hall_off', 'name': 'Hall off', 'data': '71c4a2085602000e43a00f1b'},
                      {'id': 'hall_up', 'name': 'Hall brighter', 'data': '71c4a2085703000f44a01020'}]}


def lr_api(p, body):
    if p == '/m/lightremote':
        settings = {k: LR[k] for k in ('enabled', 'nrf24', 'ble', 'sck', 'miso', 'mosi', 'csn', 'ce', 'irq', 'pa', 'repeats', 'report', 'detect', 'radio24', 'efr32_available')}
        if LR['radio24'] == 'efr32':   # (EFR32) the board's EFR32 is the 2.4 GHz radio
            settings.update({'chip': 'EFR32 (ZIGMon radio)', 'ble_via_efr32': True})
        settings.update({'library': True, 'radio_ok': LR['enabled'] and LR['nrf24'], 'radio_problem': '', 'chip': settings.get('chip') or ('nRF24L01+ (or compatible)' if LR['nrf24'] else ''),
                         'ble_ok': LR['enabled'], 'remotes': [], 'keys': []})
        return 200, {'ok': True, 'module': dict(LR_MOD, enabled=LR['enabled']),
                     'schema': {'settings': [{'key': 'enabled', 'label': 'Enabled', 'type': 'bool'},
                                             {'key': 'remotes', 'label': 'Remotes', 'type': 'objects', 'web': False},
                                             {'key': 'keys', 'label': 'Learned keys', 'type': 'objects', 'web': False}]},
                     'settings': settings, 'items': lr_items(), 'entities': lr_entities(), 'states': lr_states(), 'discover': {}}
    if p == '/m/lightremote/x/pins':
        out = [{'pin': 12, 'module': 'rf433', 'role': 'SCK'}, {'pin': 13, 'module': 'rf433', 'role': 'MISO'}, {'pin': 11, 'module': 'rf433', 'role': 'MOSI'},
               {'pin': 10, 'module': 'rf433', 'role': 'CSN'}, {'pin': 48, 'module': 'led', 'role': 'RGB LED'}]
        return 200, {'ok': True, 'pins': out}
    if p == '/m/lightremote/x/variants':
        vs = [('lampsmart_v1', 'LampSmart Pro v1'), ('lampsmart_v3', 'LampSmart Pro v3'), ('fanlamp_v2', 'FanLamp Pro v2'), ('fanlamp_v3', 'FanLamp Pro v3'),
              ('zhijia_v1', 'ZhiJia v1'), ('zhijia_v2', 'ZhiJia v2')]
        ps = [('milight_rgb_cct', 'Mi-Light RGB+CCT (FUT092/FUT096)', 'nrf24', 4), ('milight_rgbw', 'Mi-Light RGBW (FUT095 style)', 'nrf24', 4),
              ('milight_cct', 'Mi-Light CCT (FUT007/FUT091 v1)', 'nrf24', 4), ('milight_fut089', 'Mi-Light 8 zones (FUT089)', 'nrf24', 8),
              ('milight_fut091', 'Mi-Light CCT v2 (FUT091)', 'nrf24', 4), ('milight_rgb', 'Mi-Light RGB', 'nrf24', 1),
              ('ble_lamp', 'BLE lamp (LampSmart / FanLamp / ZhiJia style)', 'ble', 4), ('raw', 'Learned keys (raw)', 'any', 8)]
        return 200, {'ok': True, 'variants': [{'name': a, 'label': b} for a, b in vs],
                     'protocols': [{'name': a, 'label': b, 'backend': c, 'zones': z} for a, b, c, z in ps]}
    if p == '/m/lightremote/settings':
        for k in body:
            if k in LR:
                LR[k] = body[k]
        return 200, {'ok': True}
    if not LR['enabled']:
        return 409, {'ok': False, 'error': 'the module is off: switch it on first'}
    if p == '/m/lightremote/x/radio_test':
        # the user's wiring answers (SPI); anything else stays silent, as a miswired module does. The steps past SPI
        # follow the state (lightremote-test-*); a POST "runs" for 1.6 s, as the gateway's test does
        if body is not None:
            ok = (LR['sck'], LR['miso'], LR['mosi'], LR['csn']) == (12, 13, 11, 17)
            kind = MODE[len('lightremote-test-'):] if MODE in LR_TEST_MODES else 'ce' if MODE == 'lightremote-silent' else 'ok'
            LR_TEST['last'] = lr_radio_test(kind if ok else 'spi')
            LR_TEST['until'] = time.time() + 1.6
            return 202, {'ok': False, 'running': True, 'text': ''}
        if time.time() < LR_TEST.get('until', 0):
            return 200, {'ok': False, 'running': True, 'text': ''}
        last = LR_TEST['last']
        return 200, dict(last, running=False) if last else {'ok': False, 'running': False, 'text': '', 'done': False}
    if p == '/m/lightremote/x/detect':
        if body is not None:
            LR['detect'] = body.get('mode', 'detect')
            LR['detect_until'] = time.time() + 180
            LR['found'] = LR['detect'] != 'off' or LR.get('found')
        return 200, lr_detect()
    if p == '/m/lightremote/x/diag':
        if body:
            if body.get('mode'):
                LR_DIAG['mode'] = body['mode']
                LR_DIAG['until'] = time.time() + 180
                LR_DIAG['ran'] = LR_DIAG.get('ran') or body['mode'] == 'activity'
                LR_DIAG['tran'] = LR_DIAG.get('tran') or body['mode'] == 'target'
                LR['detect'] = body['mode']
            if body.get('phase'):
                LR_DIAG['phase'] = body['phase']
            if body.get('measure'):
                if body['measure'] not in ('auto', 'rpd', 'noise'):
                    return 400, {'ok': False, 'error': 'measure: auto, rpd or noise'}
                LR_MEASURE['set'] = body['measure']
        return 200, lr_diag()
    if p == '/m/lightremote/x/diag_dump':
        return 200, lr_diag(True)
    if p == '/m/lightremote/x/diag_capture':
        if body.get('burst') is not None:
            return 200, {'ok': True, 'capture': {'n': 36, 'at': int(time.time()), 'backend': 'ble', 'code': 'ble 19 bytes', 'data': LR_BURST['data'], 'len': 19, 'count': 1, 'rssi': -47, 'counter': -1}}
        return 200, {'ok': True, 'capture': {'n': 37, 'at': int(time.time()), 'backend': 'nrf24', 'code': 'nrf24 ch 20/71 1M addr 00aa len 12', 'data': '9c3a51e201070021b40e55c3',
                                             'len': 12, 'count': 1, 'rssi': 0, 'counter': -1}}
    if p == '/m/lightremote/x/layout':
        return 200, dict(LR_LAYOUT, ok=True)
    if p == '/m/lightremote/x/layout_clone':
        r = {'id': 'hall_new', 'name': body.get('name') or 'Hall lamp new', 'protocol': 'raw', 'protocol_label': 'Learned keys (raw)', 'cloned': False, 'zones': 1, 'all': False,
             'backend': 'nrf24', 'zone_names': [], 'keys': [dict(k, id=k['id'] + '_2') for k in LR_REMOTES[-1].get('keys', [])]}
        LR_REMOTES.append(r)
        return 200, {'ok': True, 'id': 'hall_new', 'remote_id': '5ab3e01c', 'keys': ['lightremote.' + k['id'] for k in r['keys']], 'layout': LR_LAYOUT['layout']}
    if p == '/m/lightremote/x/clone':
        h = next((x for x in LR_DETECT['heard'] if x['n'] == body.get('heard')), None)
        if h is None:
            return 404, {'ok': False, 'error': 'no such remote heard'}
        rid = 'remote_' + h['remote'][2:6]
        LR_REMOTES.append({'id': rid, 'name': 'Remote ' + h['remote'], 'protocol': h['protocol'], 'protocol_label': h['protocol_label'],
                           'remote_id': h['remote'], 'cloned': True, 'zones': max(1, max(h['zones'])), 'all': False,
                           'backend': h['backend'], 'zone_names': [], 'variant': h.get('variant')})
        h['known'] = rid
        return 200, {'ok': True, 'id': rid, 'entities': [l['entity'] for l in lr_lights(LR_REMOTES[-1])]}
    if p == '/m/lightremote/x/remote':
        if body.get('id'):
            r = next((x for x in LR_REMOTES if x['id'] == body['id']), None)
            if r:
                r.update({k: body[k] for k in ('name', 'zones', 'all', 'variant') if k in body})
            return 200, {'ok': True, 'id': body['id']}
        rid = re.sub(r'[^a-z0-9]+', '_', body['name'].lower()).strip('_')[:16] or 'item'
        r = {'id': rid, 'name': body['name'], 'protocol': body.get('protocol', 'ble_lamp'), 'protocol_label': body.get('protocol', 'ble_lamp'),
             'remote_id': body.get('remote_id') or '0x3c4d5e6f', 'cloned': False, 'zones': int(body.get('zones') or 1), 'all': bool(body.get('all')),
             'backend': 'ble' if body.get('protocol') == 'ble_lamp' else 'nrf24', 'zone_names': [], 'variant': body.get('variant', 'lampsmart_v1'),
             'variant_label': 'LampSmart Pro v1'}
        LR_REMOTES.append(r)
        return 200, {'ok': True, 'id': rid, 'remote_id': r['remote_id'], 'entities': [l['entity'] for l in lr_lights(r)]}
    if p == '/m/lightremote/x/remote_delete':
        LR_REMOTES[:] = [x for x in LR_REMOTES if x['id'] != body.get('id')]
        return 200, {'ok': True}
    if p == '/m/lightremote/x/pair':
        ent = body.get('entity', '')
        r = next((x for x in LR_REMOTES if ent.startswith('lightremote.' + x['id'] + '_')), None)
        if r and body.get('next') and r['protocol'] == 'ble_lamp':
            names = ['lampsmart_v1', 'lampsmart_v3', 'fanlamp_v2', 'fanlamp_v3', 'zhijia_v1', 'zhijia_v2']
            labels = ['LampSmart Pro v1', 'LampSmart Pro v3', 'FanLamp Pro v2', 'FanLamp Pro v3', 'ZhiJia v1', 'ZhiJia v2']
            i = (names.index(r.get('variant') or names[0]) + 1) % 6
            r['variant'], r['variant_label'] = names[i], labels[i]
        return 202, {'ok': True, 'job': 'jdeadbeef', 'variant': (r or {}).get('variant'), 'variant_label': (r or {}).get('variant_label'), 'window_s': 3}
    if p in ('/m/lightremote/x/save_key', '/m/lightremote/x/key', '/m/lightremote/x/key_delete'):
        return 200, {'ok': True, 'id': 'k', 'entity': 'lightremote.k'}
    if p == '/m/lightremote/x/test':
        return 202, {'ok': True, 'job': 'jdeadbeef'}
    if p == '/m/lightremote/x/rf002':
        return lr_rf002(body)
    return 404, {'ok': False, 'error': 'not found'}


def lr_rf002(body):
    """(1.3.0) x/rf002: the SN-RF002 receiver (receive only), Find, Name the keys (a key "pressed" every 2 s)."""
    R = LR_RF002
    rc = next((x for x in LR_REMOTES if x['protocol'] == 'rf002'), None)
    if body:
        op = body.get('op')
        if op == 'find':
            R['finding'], R['until'] = True, time.time() + 120
        elif op == 'stop':
            R['finding'] = False
            if R['learn']:
                R['learn']['active'] = False
                R['learn']['message'] = 'Stopped.'
        elif op == 'learn':
            if not rc or body.get('remote') != rc['id']:
                return 404, {'ok': False, 'error': 'remote: an SN-RF002 remote of the gateway'}
            R['learn'] = {'active': True, 'remote': rc['id'], 'i': 0, 'names': [{'name': n, 'state': 'waiting'} for n in LR_RF002_NAMES],
                          'message': 'Press "on" on the remote.'}
            R['learn_at'] = time.time()
        elif op == 'skip' and R['learn'] and R['learn']['active']:
            L = R['learn']
            L['names'][L['i']]['state'] = 'skipped'
            L['i'] += 1
            L['active'] = L['i'] < len(L['names'])
            L['message'] = 'Skipped.'
        elif op == 'add':
            return 200, {'ok': True, 'id': 'hall_rc', 'remote_id': '9c04e1b2a37d5f6e8012'}
    L = R['learn']
    if L and L['active'] and (time.time() - R['learn_at'] >= 2 or MODE == 'lightremote-rf002-learn' and L['i'] < 5):
        R['learn_at'] = time.time()
        x = L['names'][L['i']]
        x['state'], x['key'] = 'named', '%04x' % (0x3020 + L['i'])
        if rc and not any(k['name'] == x['name'] for k in rc['keys']):
            rc['keys'].append(lr_rf002_key(x['name'], L['i']))
        L['i'] += 1
        L['active'] = L['i'] < len(L['names'])
        L['message'] = ('"%s" named. Now press "%s".' % (x['name'], L['names'][L['i']]['name'])) if L['active'] else '"%s" named. All keys named.' % x['name']
    if L and L['active']:
        L['names'][L['i']]['state'] = 'asking'
    if R['finding'] and time.time() > R['until']:
        R['finding'] = False
    heard = [{'n': 4, 'id': '9c04e1b2a37d5f6e8012', 'key': '3222', 'ch': 44, 'at': int(time.time()) - 6, 'presses': 3}]
    if rc:
        heard.insert(0, {'n': 3, 'id': rc['remote_id'], 'key': '3027', 'ch': 44, 'at': int(time.time()) - 40, 'presses': rc.get('presses', 0),
                         'remote': rc['id'], 'name': rc['name']})
    out = {'ok': True, 'sync': '41442954', 'sync_default': '41442954', 'channels': [12 + 16 * i for i in range(8)], 'receive_only': True,
           'why': 'receive only: this remote uses a rolling code with anti-replay - the gateway can follow it but cannot send',
           'listening': LR['nrf24'], 'channel': 44, 'finding': R['finding'], 'find_left_s': max(0, int(R['until'] - time.time())),
           'frames': 211, 'presses': 26, 'bad': 0, 'heard': heard if R['finding'] or rc else [], 'key_set': LR_RF002_NAMES,
           'learn': {'active': False, 'remote': '', 'message': '', 'names': [], 'index': 0}}
    if L:
        out['learn'] = {'active': L['active'], 'remote': L['remote'], 'message': L['message'], 'index': L['i'],
                        'asking': L['names'][L['i']]['name'] if L['active'] else None, 'names': L['names']}
    return 200, out


def pend():
    left = max(0, PENDING['until'] - NOW())
    if PENDING['until'] and not left:
        PENDING['until'], PENDING['outcome'] = 0, 'kept'
    return {'active': left > 0, 'left': left, 'timeout': 60, 'outcome': PENDING['outcome'], 'source': 'web UI'}


# (1.1.0) the module switch (PROTOCOL.md 11.1): Yeelock and the LED on, as before
ENABLED = {'screen': MODE == 'core2', 'audio': MODE == 'core2', 'tuyalock': MODE in ('tuya', 'lockswitch'), 'yeelock': True, 'led': True, 'demo': True, 'blesense': MODE in ('ble', 'ble-empty', 'ble-known') or MAX,
           'blepresence': MODE in ('ble', 'ble-empty', 'ble-known') or MODE.startswith('ble-phones'),
           'button': MAX, 'health': MAX}
ENABLED_FIELD = {'key': 'enabled', 'label': 'Module on', 'type': 'bool',
                 'help': 'Off: the module does not run, takes no memory or radio time and has no entities.'}


def with_switch(mod):
    on = ENABLED.get(mod['id'], False)
    m = dict(mod, enabled=on)
    if not on:
        m['overview'] = {'text': 'Switched off', 'level': 'off'}
    return m


def module_answer(d):
    """A /m/<id> answer as the firmware gives it: the switch first in the schema, nothing live while off."""
    mid = d['module']['id']
    on = ENABLED.get(mid, False)
    d = dict(d, module=dict(d['module'], enabled=on), schema=dict(d['schema'], settings=[ENABLED_FIELD] + d['schema'].get('settings', [])),
             settings=dict(d['settings'], enabled=on))
    if not on:
        d.update(entities=[], states={}, discover={})
    return d


def overview():
    n = len(LOCKS)
    return {'text': '%d locks, wrong sign key' % n if n else 'No locks yet', 'level': 'crit' if n else 'info', 'count': n}


# ---- (1.1.0) the BLE modules: blesense and blepresence (off unless MODE is "ble"; "ble-empty": on, empty) ----
BLE_ON = MODE in ('ble', 'ble-empty', 'ble-known') or MODE.startswith('ble-phones')
BLE_LEARN_S = float(os.environ.get('BLE_LEARN_S') or 6)        # the real learn scans 30 s / 20 s
BS_MOD = {'id': 'blesense', 'name': 'BLE sensors', 'version': '1.0.0', 'icon': 'thermo'}
BP_MOD = {'id': 'blepresence', 'name': 'BLE presence', 'version': '1.0.0', 'icon': 'presence'}
FORMATS = [('auto', 'Any'), ('atc1441', 'ATC1441 firmware'), ('pvvx', 'PVVX firmware'), ('mibeacon', 'Xiaomi MiBeacon'),
           ('switchbot', 'SwitchBot'), ('govee', 'Govee'), ('bthome', 'BTHome v2')]
SCAN_FIELDS = lambda what: [
    {'key': 'scan_window', 'label': 'Scan for', 'type': 'number', 'min': 5, 'max': 600, 'unit': 's',
     'help': 'How long each scan listens. The sensors send every few seconds to a minute.' if what == 's' else 'How long each scan listens.'},
    {'key': 'scan_period', 'label': 'Scan every', 'type': 'number', 'min': 5, 'max': 3600, 'unit': 's',
     'help': 'How often a scan starts. The same as "Scan for" (or less) = listen all the time. It pauses while a lock job runs.'}]
BS_SCHEMA = {'settings': SCAN_FIELDS('s') + [
    {'key': 'full_duty', 'label': 'Full radio time on Ethernet', 'type': 'bool',
     'help': 'While Ethernet carries the gateway and Wi-Fi is idle, the scanner listens all the time instead of 40 ms of every 100. Shared with BLE presence.'},
    {'key': 'devices', 'label': 'Sensors', 'type': 'objects', 'item_label': 'sensor', 'max_items': 20, 'can_add': True, 'web': False}],
    'collection': {'key': 'devices', 'title': 'Sensors', 'item': 'sensor', 'max': 20, 'entity_prefix': 'blesense.',
                   'fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'required': True, 'max': 32, 'placeholder': 'Living room'},
                              {'key': 'mac', 'label': 'MAC address', 'type': 'text', 'required': True, 'max': 17,
                               'pattern': '^([0-9A-Fa-f]{2}[:-]?){5}[0-9A-Fa-f]{2}$', 'placeholder': 'A4:C1:38:12:34:56'},
                              {'key': 'format', 'label': 'Format', 'type': 'select', 'options': [{'value': v, 'label': l} for v, l in FORMATS],
                               'help': 'Any: whichever it sends. Pick one for a Govee H5101/H5102/H5177 without its name in the packets.'},
                              {'key': 'key', 'label': 'Encryption key', 'type': 'secret', 'max': 40,
                               'placeholder': '32 hex digits (encrypted BTHome / Xiaomi)',
                               'help': 'Only for a device that encrypts: the BTHome key (Shelly app: the device\'s encryption key) or the Xiaomi bindkey. Never shown again; - removes it.'},
                              {'key': 'id', 'label': 'ID', 'type': 'slug', 'max': 20, 'create_only': True,
                               'help': 'Part of the entity id blesense.<id>. Leave empty to derive it from the name.'}],
                   'discover': {'label': 'Find sensors', 'hint': 'Listens for 30 s and lists the devices around whose packets it can read.'}}}
BS_SET = {'scan_window': 60 if MAX else 30, 'scan_period': 60, 'full_duty': MAX}
QKEYS = ['temperature', 'humidity', 'battery', 'voltage', 'moisture', 'conductivity', 'illuminance']
QUNITS = ['°C', '%', '%', 'V', '%', 'µS/cm', 'lx']
SENSORS = [] if MODE == 'ble-empty' else [
    {'id': 'living_room', 'name': 'Living room', 'mac': 'A4:C1:38:5A:21:0F', 'format': 'pvvx', 'model': 'LYWSD03MMC', 'age': 7, 'rssi': -64, 'packets': 9210,
     'v': {'temperature': 22.46, 'humidity': 41.8, 'battery': 87, 'voltage': 2.94}},
    {'id': 'bedroom', 'name': 'Bedroom', 'mac': 'A4:C1:38:9C:44:E2', 'format': 'atc1441', 'model': 'LYWSD03MMC', 'age': 22, 'rssi': -78, 'packets': 4422,
     'v': {'temperature': 20.1, 'humidity': 48, 'battery': 12, 'voltage': 2.38}},
    {'id': 'balcony', 'name': 'Balcony', 'mac': 'D3:2F:11:60:7A:C4', 'format': 'switchbot', 'model': 'Outdoor Meter', 'age': 41, 'rssi': -83, 'packets': 1290,
     'v': {'temperature': -3.4, 'humidity': 77, 'battery': 100}},
    {'id': 'monstera', 'name': 'Monstera', 'mac': 'C4:7C:8D:6A:12:9B', 'format': 'mibeacon', 'model': 'HHCCJCY01', 'age': 95, 'rssi': -71, 'packets': 610,
     'v': {'temperature': 23.1, 'moisture': 34, 'conductivity': 412, 'illuminance': 1840}},
    {'id': 'freezer', 'name': 'Freezer', 'mac': 'E3:60:59:23:12:A0', 'format': 'govee', 'model': 'H5179', 'age': 1300, 'rssi': -91, 'packets': 88,
     'v': {'temperature': -18.62, 'humidity': 61.5, 'battery': 54}, 'stale': True},
]
if MAX:   # (1.3.0) Shelly BLU devices (BTHome v2): one encrypted with its key, a motion sensor, a Wall Switch 4
    SENSORS = [
        {'id': 'hall_ht', 'name': 'Hall H&T', 'mac': '7C:C6:B6:61:2A:51', 'format': 'bthome', 'model': 'Shelly BLU H&T', 'age': 12, 'rssi': -61,
         'packets': 3120, 'key_set': True, 'key': '\u2022\u2022a8', 'v': {'temperature': 22.8, 'humidity': 44, 'battery': 100}},
        {'id': 'hall_motion', 'name': 'Hall motion', 'mac': '7C:C6:B6:61:2B:0E', 'format': 'bthome', 'model': 'Shelly BLU Motion', 'age': 4, 'rssi': -66,
         'packets': 911, 'binary': {'motion': True}, 'entities': ['blesense.hall_motion_motion'], 'v': {'battery': 97, 'illuminance': 214}},
        {'id': 'front_door', 'name': 'Front door', 'mac': '7C:C6:B6:61:2C:93', 'format': 'bthome', 'model': 'Shelly BLU Door/Window', 'age': 31, 'rssi': -74,
         'packets': 402, 'binary': {'window': False}, 'entities': ['blesense.front_door_window'], 'v': {'battery': 88, 'illuminance': 35, 'rotation': 0.0}},
        {'id': 'wall_switch', 'name': 'Wall switch', 'mac': '7C:C6:B6:61:2D:47', 'format': 'bthome', 'model': 'Shelly BLU Wall Switch 4', 'age': 340, 'rssi': -69,
         'packets': 57, 'last_press': {'button': 3, 'press': 'double_press', 'age': 340},
         'entities': ['blesense.wall_switch_button1', 'blesense.wall_switch_button2', 'blesense.wall_switch_button3', 'blesense.wall_switch_button4'],
         'v': {'battery': 100}},
        {'id': 'living_room', 'name': 'Living room', 'mac': 'A4:C1:38:5A:21:0F', 'format': 'pvvx', 'model': 'LYWSD03MMC', 'age': 7, 'rssi': -64, 'packets': 9210,
         'v': {'temperature': 22.46, 'humidity': 41.8, 'battery': 87, 'voltage': 2.94}}]
BS_FOUND = [
    {'mac': 'A4:C1:38:5A:21:0F', 'rssi': -63, 'format': 'pvvx', 'format_label': 'PVVX firmware', 'model': 'LYWSD03MMC', 'readable': True,
     'detail': '22.5 °C · 42 % · 87 % · 2.94 V', 'label': 'LYWSD03MMC', 'name': 'LYWSD03MMC 210F',
     'title': 'Thermometer (PVVX)', 'what': 'Thermometer (PVVX)', 'maker': 'Xiaomi', 'category': 'sensor', 'addr': 'public', 'rotating': False,
     'services': ['Environmental sensing']},
    {'mac': 'A4:C1:38:B7:02:3D', 'rssi': -69, 'format': 'atc1441', 'format_label': 'ATC1441 firmware', 'model': 'LYWSD03MMC', 'readable': True,
     'detail': '19.8 °C · 52 % · 91 % · 2.97 V', 'label': 'LYWSD03MMC', 'name': 'ATC_B7023D', 'ble_name': 'ATC_B7023D',
     'title': 'ATC_B7023D', 'what': 'Thermometer (ATC)', 'maker': 'Xiaomi', 'category': 'sensor', 'addr': 'public', 'rotating': False,
     'services': ['Environmental sensing']},
    {'mac': 'E3:60:59:88:41:07', 'rssi': -74, 'format': 'govee', 'format_label': 'Govee', 'model': 'H5075', 'readable': True, 'ble_name': 'GVH5075_4107',
     'detail': '21.3 °C · 45 % · 100 %', 'label': 'H5075', 'name': 'GVH5075_4107',
     'title': 'GVH5075_4107', 'what': 'Thermometer (Govee H5075)', 'maker': 'Govee', 'category': 'sensor', 'addr': 'public', 'rotating': False},
    {'mac': 'F0:0B:5E:13:99:2C', 'rssi': -77, 'format': 'bthome', 'format_label': 'BTHome v2', 'model': '', 'readable': True,
     'detail': '24.06 °C · 38 % · 97 %', 'label': 'BTHome v2', 'name': 'BTHome v2 992C',
     'title': 'Thermometer (BTHome)', 'what': 'Thermometer (BTHome)', 'maker': 'Shelly', 'category': 'sensor', 'addr': 'public', 'rotating': False,
     'services': ['BTHome']},
    {'mac': 'A4:C1:38:41:EE:90', 'rssi': -81, 'format': 'mibeacon', 'format_label': 'Xiaomi MiBeacon', 'model': 'LYWSD03MMC', 'readable': False,
     'detail': 'encrypted: not readable', 'label': 'LYWSD03MMC', 'name': 'LYWSD03MMC EE90',
     'title': 'Sensor (Xiaomi LYWSD03MMC)', 'what': 'Sensor (Xiaomi LYWSD03MMC)', 'maker': 'Xiaomi', 'category': 'sensor', 'addr': 'public',
     'rotating': False, 'services': ['MiBeacon']},
]
if MAX:
    BS_FOUND = [
        {'mac': '7C:C6:B6:61:2A:51', 'rssi': -60, 'format': 'bthome', 'format_label': 'BTHome v2', 'model': 'Shelly BLU H&T', 'readable': True,
         'detail': '22.8 \u00b0C \u00b7 44 % \u00b7 100 %', 'label': 'Shelly BLU H&T', 'name': 'BLU H&T 2A51', 'ble_name': 'SBHT-003C',
         'title': 'SBHT-003C', 'what': 'Shelly BLU H&T', 'maker': 'Shelly', 'category': 'sensor', 'addr': 'public', 'rotating': False, 'services': ['BTHome']},
        {'mac': '7C:C6:B6:61:2B:0E', 'rssi': -65, 'format': 'bthome', 'format_label': 'BTHome v2', 'model': 'Shelly BLU Motion', 'readable': True,
         'detail': '97 % \u00b7 214 lx \u00b7 Motion on', 'label': 'Shelly BLU Motion', 'name': 'BLU Motion 2B0E', 'ble_name': 'SBMO-003Z',
         'title': 'SBMO-003Z', 'what': 'Shelly BLU Motion', 'maker': 'Shelly', 'category': 'sensor', 'addr': 'public', 'rotating': False,
         'values': {'battery': 97, 'illuminance': 214, 'motion': True}},
        {'mac': '7C:C6:B6:61:2E:F4', 'rssi': -71, 'format': 'bthome', 'format_label': 'BTHome v2', 'model': 'Shelly BLU Button1', 'readable': True,
         'detail': '100 % \u00b7 button press', 'label': 'Shelly BLU Button1', 'name': 'BLU Button1 2EF4', 'ble_name': 'SBBT-002C', 'buttons': 1,
         'title': 'SBBT-002C', 'what': 'Shelly BLU Button1', 'maker': 'Shelly', 'category': 'sensor', 'addr': 'public', 'rotating': False},
        {'mac': '7C:C6:B6:61:30:1D', 'rssi': -79, 'format': 'bthome', 'format_label': 'BTHome v2', 'model': 'Shelly BLU Door/Window', 'readable': False,
         'needs_key': True, 'detail': 'encrypted: set its key to read it', 'label': 'Shelly BLU Door/Window', 'name': 'BLU Door/Window 301D',
         'ble_name': 'SBDW-002C', 'title': 'SBDW-002C', 'what': 'Shelly BLU Door/Window', 'maker': 'Shelly', 'category': 'sensor', 'addr': 'public', 'rotating': False},
        {'mac': 'A4:C1:38:5A:21:0F', 'rssi': -63, 'format': 'pvvx', 'format_label': 'PVVX firmware', 'model': 'LYWSD03MMC', 'readable': True,
         'detail': '22.5 \u00b0C \u00b7 42 % \u00b7 87 % \u00b7 2.94 V', 'label': 'LYWSD03MMC', 'name': 'LYWSD03MMC 210F',
         'title': 'Thermometer (PVVX)', 'what': 'Thermometer (PVVX)', 'maker': 'Xiaomi', 'category': 'sensor', 'addr': 'public', 'rotating': False}]
BS_LEARN = {'start': 0.0}

BP_SCHEMA = {'settings': SCAN_FIELDS('p') + [
    {'key': 'tags', 'label': 'Tags', 'type': 'objects', 'item_label': 'tag', 'max_items': 16, 'can_add': True, 'web': False}],
    'collection': {'key': 'tags', 'title': 'Tags', 'item': 'tag', 'max': 16, 'entity_prefix': 'blepresence.',
                   'fields': [{'key': 'name', 'label': 'Name', 'type': 'text', 'required': True, 'max': 32, 'placeholder': "Anna's keys"},
                              {'key': 'kind', 'label': 'Identified by', 'type': 'select', 'options': [{'value': 'ibeacon', 'label': 'iBeacon'}, {'value': 'mac', 'label': 'MAC address'},
                                                                                                    {'value': 'irk', 'label': 'Phone (identity key)'}]},
                              {'key': 'irk', 'label': 'Identity key (IRK)', 'type': 'secret', 'max': 48, 'placeholder': '32 hex digits, or base64',
                               'help': 'The phone\'s Identity Resolving Key: 32 hex digits, or the base64 an iPhone\'s keychain shows. Never shown again. '
                                       'Easier: Add a phone pairs it once and takes the key itself.'},
                              {'key': 'uuid', 'label': 'iBeacon UUID', 'type': 'text', 'max': 36},
                              {'key': 'major', 'label': 'Major', 'type': 'number', 'min': -1, 'max': 65535, 'help': '-1 = any'},
                              {'key': 'minor', 'label': 'Minor', 'type': 'number', 'min': -1, 'max': 65535, 'help': '-1 = any'},
                              {'key': 'mac', 'label': 'MAC address', 'type': 'text', 'max': 17, 'pattern': '^([0-9A-Fa-f]{2}[:-]?){5}[0-9A-Fa-f]{2}$'},
                              {'key': 'threshold', 'label': 'Here from', 'type': 'number', 'min': -110, 'max': -30, 'unit': 'dBm',
                               'help': 'The smoothed signal must reach this to count as here; -85 suits a room or two, -70 the same room.'},
                              {'key': 'away', 'label': 'Away after', 'type': 'number', 'min': 10, 'max': 3600, 'unit': 's',
                               'help': 'Nothing in range this long = away. Tags send every 1-10 s; more makes it steadier.'},
                              {'key': 'id', 'label': 'ID', 'type': 'slug', 'max': 20, 'create_only': True}],
                   'discover': {'label': 'Find nearby', 'hint': 'Listens for 20 s and lists the beacons and devices around with what they are, strongest first.'}}}
BP_SET = {'scan_window': 60, 'scan_period': 60}
TAGS = [] if MODE == 'ble-empty' else [
    {'id': 'anna_phone', 'name': "Anna's phone", 'kind': 'ibeacon', 'uuid': 'fda50693-a4e2-4fb1-afcf-c6eb07647825', 'major': 10, 'minor': 7,
     'threshold': -85, 'away': 180, 'here': True, 'rssi': -66, 'raw_rssi': -63, 'age': 2},
    {'id': 'car_keys', 'name': 'Car keys', 'kind': 'mac', 'mac': 'C8:FD:19:4A:0B:77', 'threshold': -80, 'away': 120,
     'here': True, 'rssi': -78, 'raw_rssi': -81, 'age': 5},
    {'id': 'tom_band', 'name': "Tom's band", 'kind': 'mac', 'mac': 'E9:12:7B:33:C0:5D', 'threshold': -85, 'away': 300,
     'here': False, 'rssi': -97, 'raw_rssi': -99, 'age': 640},
]
# (phones, PROTOCOL.md 11.13) "ble-phones": the Bluetooth remote on, an iPhone already a tag by its key, a Pixel paired
# and not used yet, a TV paired without a key; "ble-phones-off": the remote off, nothing paired; "ble-phones-pairing":
# on, the pairing window open, nothing paired yet. The keys never leave the mock either: only "••xx".
PH_MODE = MODE if MODE.startswith('ble-phones') else ''
if PH_MODE == 'ble-phones':
    TAGS[0] = {'id': 'anna_phone', 'name': "Anna's phone", 'kind': 'irk', 'irk': '••c4', 'irk_set': True, 'threshold': -85, 'away': 180,
               'here': True, 'rssi': -62, 'raw_rssi': -60, 'age': 1}
elif PH_MODE:
    TAGS[:] = [t for t in TAGS if t['kind'] == 'mac']
PHONES = {'remote': {'available': True, 'on': PH_MODE in ('ble-phones', 'ble-phones-pairing'), 'ready': PH_MODE in ('ble-phones', 'ble-phones-pairing'),
                     'pairing': 104 if PH_MODE == 'ble-phones-pairing' else 0, 'name': 'ZIGMon Remote'},
          'hosts': [{'host': '7a3c11', 'name': "Anna's iPhone", 'has_key': True, 'connected': False, 'tag': 'anna_phone', 'tag_name': "Anna's phone"},
                    {'host': '2b90e4', 'name': 'Pixel 8', 'has_key': True, 'connected': True},
                    {'host': '51d0aa', 'name': 'Living room TV', 'has_key': False, 'connected': False}] if PH_MODE == 'ble-phones' else [],
          'until': -1 if PH_MODE == 'ble-phones-pairing' else 0,   # -1: opened (104 s left) at the first look
          'pairs_at': 0}
PH_PAIR_S = float(os.environ.get('PH_PAIR_S') or 6)   # the phone pairs this long after the window is first seen


def phones_answer():
    if PHONES['until'] == -1:
        PHONES['until'] = time.time() + 104
        PHONES['pairs_at'] = time.time() + PH_PAIR_S
    if PHONES['until'] and not PHONES['pairs_at'] and not PHONES['hosts']:
        PHONES['pairs_at'] = time.time() + PH_PAIR_S
    if PHONES['until'] and PHONES['pairs_at'] and time.time() >= PHONES['pairs_at']:
        # the phone pairs a few seconds after the window opens (as a person would); pairing closes with it
        PHONES['hosts'].append({'host': '9e41f0', 'name': 'Galaxy S24', 'has_key': True, 'connected': True})
        PHONES['until'] = PHONES['pairs_at'] = 0
    r = dict(PHONES['remote'], pairing=max(0, int(PHONES['until'] - time.time() + 0.999)) if PHONES['until'] else 0)
    return {'ok': True, 'remote': r, 'phones': [dict(h) for h in PHONES['hosts']],
            'phone_tags': sum(1 for t in TAGS if t['kind'] == 'irk')}


def phones_call(name, body):
    if name == 'phones' and body is None:
        return 200, phones_answer()
    if body is None:
        return 405, {'ok': False, 'error': 'POST'}
    if name == 'phone_pair':
        if not PHONES['remote']['on']:
            return 409, {'ok': False, 'error': 'the Bluetooth remote is off'}
        PHONES['until'] = time.time() + 120
        return 200, phones_answer()
    if name == 'phone_add':
        h = next((x for x in PHONES['hosts'] if x['host'] == body.get('host')), None)
        if h is None or not h['has_key']:
            return 400, {'ok': False, 'error': 'from_host: no paired phone with that id, or its pairing gave no identity key'}
        tid = slug(body.get('name') or h['name'], {t['id'] for t in TAGS})
        TAGS.append({'id': tid, 'name': (body.get('name') or h['name'])[:32], 'kind': 'irk', 'irk': '••' + h['host'][-2:], 'irk_set': True,
                     'threshold': -85, 'away': 120, 'here': True, 'rssi': -58, 'raw_rssi': -58, 'age': 1})
        out = {'id': tid, 'entity': 'blepresence.' + tid}
        if body.get('forget'):
            PHONES['hosts'].remove(h)
            out['forgot'] = True
        else:
            h.update(tag=tid, tag_name=TAGS[-1]['name'])
        return 200, dict(phones_answer(), **out)
    return 404, {'ok': False, 'error': 'unknown call'}
# (1.1.1) what each device is (ble_ident.h): an iPhone and AirPods on rotating addresses, an AirTag, a
# Windows PC, iBeacons, a Mi thermometer on PVVX, a Tile, a Govee, a band, a keyboard, an unnamed device.
# Every address, UUID and name here is made up.
ADDR_TXT = {'public': 'public address', 'static': 'static random address', 'rpa': 'rotating private address',
            'nrpa': 'non-resolvable random address'}


def bp(mac, rssi, packets, addr, title='', **kw):
    x = {'kind': 'mac', 'mac': mac, 'rssi': rssi, 'packets': packets, 'addr': addr, 'rotating': addr == 'rpa',
         'title': title, 'label': title or mac, 'detail': ADDR_TXT[addr], 'category': 'unknown', 'known': False}
    x.update(kw)
    return x


BP_FOUND = [
    {'kind': 'ibeacon', 'uuid': 'fda50693-a4e2-4fb1-afcf-c6eb07647825', 'major': 10, 'minor': 7, 'rssi': -61, 'packets': 188, 'mac': '5D:21:9A:0C:44:31',
     'label': 'iBeacon', 'detail': 'fda50693\u2026 major 10 minor 7', 'known': True, 'known_as': "Anna's phone",
     'title': 'iBeacon', 'what': 'iBeacon', 'info': 'fda50693\u2026 major 10 minor 7 \u00b7 -59 dBm at 1 m', 'maker': 'Apple', 'ident': 'ibeacon',
     'category': 'beacon', 'addr': 'rpa', 'rotating': True},
    bp('4E:8A:13:C2:77:01', -57, 64, 'rpa', 'Apple device (nearby info)', what='Apple device (nearby info)', maker='Apple', ident='apple',
       category='phone', tx=12),
    bp('6B:02:9F:11:3C:A4', -64, 39, 'rpa', 'AirPods Pro', what='AirPods Pro', maker='Apple', ident='airpods', category='audio'),
    bp('A4:C1:38:5A:21:0F', -66, 52, 'public', 'ATC_5A210F', ble_name='ATC_5A210F', what='Thermometer (PVVX)', maker='Xiaomi', ident='sensor',
       category='sensor', info='22.5 \u00b0C \u00b7 42 % \u00b7 87 % \u00b7 2.94 V', services=['Environmental sensing']),
    {'kind': 'ibeacon', 'uuid': 'e2c56db5-dffb-48d2-b060-d0f5a71096e0', 'major': 1, 'minor': 2, 'rssi': -70, 'packets': 95, 'mac': '6A:10:22:91:4F:03',
     'label': 'iBeacon', 'detail': 'e2c56db5\u2026 major 1 minor 2', 'known': False,
     'title': 'iBeacon', 'what': 'iBeacon', 'info': 'e2c56db5\u2026 major 1 minor 2 \u00b7 -59 dBm at 1 m', 'maker': 'Apple', 'ident': 'ibeacon',
     'category': 'beacon', 'addr': 'rpa', 'rotating': True},
    bp('D9:4C:77:20:5E:13', -72, 21, 'static', 'AirTag / Find My', what='AirTag / Find My', info='Find My, away from its owner', maker='Apple',
       ident='findmy', category='tag'),
    bp('5A:30:C4:88:12:6F', -74, 30, 'rpa', 'Windows PC', what='Windows PC', maker='Microsoft', ident='ms_cdp', category='computer'),
    bp('C8:FD:19:4A:0B:77', -76, 41, 'static', 'Tile', ble_name='Tile', what='Tile tracker', maker='Tile', ident='tile', category='tag',
       services=['0xFEED'], known=True, known_as='Car keys'),
    bp('D1:6E:42:0B:93:C8', -78, 12, 'static', 'Desk Keys', ble_name='Desk Keys', what='Swift Pair accessory', maker='Microsoft',
       ident='swiftpair', category='keyboard', appearance='Keyboard', services=['HID', 'Battery']),
    bp('E3:60:59:88:41:07', -80, 18, 'public', 'GVH5075_4107', ble_name='GVH5075_4107', what='Thermometer (Govee H5075)', maker='Govee',
       ident='sensor', category='sensor', info='21.3 \u00b0C \u00b7 45 % \u00b7 100 %'),
    bp('F4:5E:AB:20:C1:9E', -84, 17, 'static', 'Mi Smart Band 6', ble_name='Mi Smart Band 6', maker='Huami (Amazfit)', category='watch',
       services=['0xFEE0']),
    bp('F2:7D:0A:93:4B:E6', -88, 9, 'static', company_id='0x0F2C'),
    bp('47:C1:05:6D:E2:9A', -91, 4, 'rpa', 'Samsung device', maker='Samsung', category='unknown'),
]
if PH_MODE == 'ble-phones':   # (phones) the iPhone resolved with Anna's key; a Samsung phone not added yet
    BP_FOUND[1].update(known=True, known_as="Anna's phone", phone=True, rotating=False)
    BP_FOUND[-1].update(title='Samsung phone', what='Samsung phone', category='phone', rssi=-69, packets=31)
BP_LEARN = {'start': 0.0}

# (PROTOCOL.md 11.11) "ble-known": what ZIGMon pushed (POST /zigmon/v1/known), and the rows it annotates the way
# core_known.cpp does (ble_known.h's rules: the same MAC for zigbee/ble; Wi-Fi + 2 for shelly/gateway, + 1 / + 3 likely)
KNOWN_ON = MODE == 'ble-known'
KNOWN = [
    {'mac': 'C02CED2126A8', 'name': 'Temp-Obyvak', 'via': 'zigbee', 'model': 'SBHT-203C', 'match': 'exact'},
    {'mac': 'C02CED3301B4', 'name': 'Button-Hall', 'via': 'zigbee', 'model': 'SBBT-102C', 'match': 'exact'},
    {'mac': 'C02CED44197F', 'name': 'Kids-Temp', 'via': 'zigbee', 'model': 'SBHT-203C', 'match': 'exact'},
    {'mac': '3C6105A1B210', 'name': 'Kitchen plug', 'via': 'shelly', 'model': 'S3PL-00112EU', 'match': 'exact'},
    {'mac': 'E86BEA304108', 'name': 'Boiler relay', 'via': 'shelly', 'model': 'SPSW-202XE16EU', 'match': 'exact'},
    {'mac': 'A4C13877104E', 'name': 'Bedroom', 'via': 'ble', 'model': 'LYWSD03MMC', 'match': 'exact', 'gw': 'Attic gateway'},
    {'mac': 'C8FD194A0B77', 'name': 'Car keys', 'via': 'ble', 'match': 'exact', 'gw': 'Attic gateway'},
    {'mac': 'F412FA0A1B20', 'name': 'Attic gateway', 'via': 'gateway', 'match': 'exact'},
] if KNOWN_ON else []
KNOWN_TEXT_VIA = {'zigbee': 'Zigbee', 'shelly': 'Shelly Wi-Fi', 'ble': 'Bluetooth', 'gateway': 'gateway'}


def known_of(mac):
    """(entry, match) for a BLE address, or (None, None)."""
    n = int(mac.replace(':', ''), 16)
    best = (None, None)
    for k in KNOWN:
        base = int(k['mac'], 16)
        if k['via'] in ('zigbee', 'ble'):
            offs = {0: k['match']}
        else:
            offs = {2: k['match'], 1: 'likely', 3: 'likely'}
        for off, m in offs.items():
            last = (base & ~0xFF) | ((base + off) & 0xFF)
            if n in (last, base + off) and (best[0] is None or (best[1] == 'likely' and m == 'exact')):
                best = (k, m)
    return best


def zk(x):
    k, m = known_of(x['mac']) if KNOWN and x.get('mac') else (None, None)
    if not k:
        return x
    lk = m == 'likely'
    if k['via'] == 'gateway':
        text = ('Probably' if lk else 'This is') + ' the gateway ' + k['name']
    elif k['via'] == 'ble':
        text = '%s added on %s as %s' % ('Probably' if lk else 'Already', k['gw'], k['name'])
    else:
        text = '%s in ZIGMon as %s (%s)' % ('Probably' if lk else 'Already', k['name'], KNOWN_TEXT_VIA[k['via']])
    z = {'name': k['name'], 'via': k['via'], 'match': m, 'text': text}
    z.update({f: k[f] for f in ('model', 'gw') if k.get(f)})
    return dict(x, zigmon=z)


if KNOWN_ON:
    BS_FOUND += [
        {'mac': 'C0:2C:ED:21:26:A8', 'rssi': -58, 'format': 'bthome', 'format_label': 'BTHome v2', 'model': 'Shelly BLU H&T', 'readable': True,
         'detail': '21.9 \u00b0C \u00b7 47 % \u00b7 100 %', 'label': 'Shelly BLU H&T', 'name': 'BLU H&T 26A8', 'ble_name': 'SBHT-203C',
         'title': 'SBHT-203C', 'what': 'Shelly BLU H&T', 'maker': 'Shelly', 'category': 'sensor', 'addr': 'public', 'rotating': False, 'services': ['BTHome']},
        {'mac': 'A4:C1:38:77:10:4E', 'rssi': -72, 'format': 'pvvx', 'format_label': 'PVVX firmware', 'model': 'LYWSD03MMC', 'readable': True,
         'detail': '19.4 \u00b0C \u00b7 51 % \u00b7 64 % \u00b7 2.81 V', 'label': 'LYWSD03MMC', 'name': 'LYWSD03MMC 104E',
         'title': 'Thermometer (PVVX)', 'what': 'Thermometer (PVVX)', 'maker': 'Xiaomi', 'category': 'sensor', 'addr': 'public', 'rotating': False}]
    BP_FOUND += [
        bp('C0:2C:ED:33:01:B4', -60, 14, 'public', 'SBBT-102C', ble_name='SBBT-102C', what='Shelly BLU Button1', maker='Shelly', ident='sensor',
           category='input', services=['BTHome']),
        bp('3C:61:05:A1:B2:12', -63, 58, 'public', 'ShellyPlugSG3-A1B210', ble_name='ShellyPlugSG3-A1B210', maker='Espressif', category='unknown'),
        bp('E8:6B:EA:30:41:0B', -79, 21, 'public', 'ShellyPro2PM-304108', ble_name='ShellyPro2PM-304108', maker='Espressif', category='unknown'),
        bp('F4:12:FA:0A:1B:22', -67, 33, 'public', 'zigmon-gw-0a1b20', ble_name='zigmon-gw-0a1b20', maker='Espressif', category='unknown')]
    SENSORS += [
        {'id': 'kids_room', 'name': 'Kids room', 'mac': 'C0:2C:ED:44:19:7F', 'format': 'bthome', 'model': 'Shelly BLU H&T', 'age': 9, 'rssi': -70,
         'packets': 2210, 'v': {'temperature': 22.1, 'humidity': 46, 'battery': 93}}]


def learn_state(st, found, total):
    left = max(0.0, st['start'] + BLE_LEARN_S - time.time()) if st['start'] else 0.0
    running = left > 0
    shown = found if not running else found[:max(1, int(len(found) * (1 - left / BLE_LEARN_S)) + 1)]
    return {'running': running, 'left': int(left * total / BLE_LEARN_S + 0.999), 'results': shown if st['start'] else []}


def bs_known(x):
    k = next((s for s in SENSORS if s['mac'] == x['mac']), None)
    return dict(x, known=bool(k), **({'known_as': k['name']} if k else {}))


def bs_states():
    out = {}
    for s in SENSORS:
        st = {'available': not s.get('stale'), 'value': s['v'].get('temperature'), 'busy': False, 'last': None,
              'attrs': dict(s['v'], rssi=s['rssi'])}
        out['blesense.' + s['id']] = st
    return out


def bs_entities():
    return [{'id': 'blesense.' + s['id'], 'module': 'blesense', 'type': 'sensor', 'name': s['name'], 'actions': [], 'confirm': [],
             'unit': '°C', 'attrs': [{'key': k, 'label': k.capitalize(), 'type': 'number', 'unit': QUNITS[i]} for i, k in enumerate(QKEYS) if k in s['v']]
             + [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'}]} for s in SENSORS]


def bs_items():
    return [dict({k: s[k] for k in ('id', 'name', 'mac', 'format', 'model', 'age', 'rssi', 'packets')}, entity='blesense.' + s['id'],
                 key=s.get('key', ''), key_set=bool(s.get('key_set')), entities=s.get('entities', []),
                 **{k: s[k] for k in ('binary', 'last_press') if k in s}) for s in SENSORS]


def bs_overview():
    n = len(SENSORS)
    stale = sum(1 for s in SENSORS if s.get('stale'))
    return {'text': '%d sensors, some not heard' % n if stale else ('%d sensors, all reporting' % n if n else 'No sensors yet: use Find sensors'),
            'level': 'warn' if stale else ('ok' if n else 'info'), 'count': n}


def bp_states():
    return {'blepresence.' + t['id']: {'available': True, 'value': t['here'], 'busy': False, 'last': None,
                                       'attrs': {'rssi': t.get('rssi'), 'last_seen': NOW() - t['age'] if 'age' in t else None}} for t in TAGS}


def bp_entities():
    return [{'id': 'blepresence.' + t['id'], 'module': 'blepresence', 'type': 'binary_sensor', 'name': t['name'], 'actions': [], 'confirm': [],
             'device_class': 'presence', 'attrs': [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'},
                                                   {'key': 'last_seen', 'label': 'Last seen', 'type': 'number', 'unit': 's'}]} for t in TAGS]


def bp_items():
    return [dict(t, entity='blepresence.' + t['id']) for t in TAGS]


def bp_overview():
    n, here = len(TAGS), sum(1 for t in TAGS if t['here'])
    return {'text': '%d of %d tags here' % (here, n) if n else 'No tags yet: use Find nearby', 'level': 'ok' if n else 'info', 'count': n, 'here': here}


def slug(name, taken):
    base = re.sub(r'[^a-z0-9]+', '_', name.lower()).strip('_')[:16] or 'item'
    s, i = base, 2
    while s in taken:
        s, i = '%s_%d' % (base, i), i + 1
    return s


def ble_api(p, body):
    """(status, answer) for /m/blesense* and /m/blepresence*, or None."""
    for mid, mod, schema, sets, items_fn, ents, states, found, learn, total, rows in (
            ('blesense', BS_MOD, BS_SCHEMA, BS_SET, bs_items, bs_entities, bs_states, BS_FOUND, BS_LEARN, 30, SENSORS),
            ('blepresence', BP_MOD, BP_SCHEMA, BP_SET, bp_items, bp_entities, bp_states, BP_FOUND, BP_LEARN, 20, TAGS)):
        if not p.startswith('/m/' + mid):
            continue
        sub = p[len('/m/' + mid):]
        on = ENABLED.get(mid)
        scan = {'scanning': on, 'window': sets['scan_window'], 'period': sets['scan_period'], 'packets': 18342, 'dropped': 0,
                # (1.3.0) the radio's share: all of it on Ethernet with Wi-Fi idle, when allowed
                'duty_pct': 100 if MAX else 40, 'duty_why': 'ethernet' if MAX else 'coexistence', 'full_duty': MAX}
        if sub == '' and body is None:
            disc = dict(learn_state(learn, found, total), scan=scan)
            if mid == 'blesense':
                disc['results'] = [bs_known(x) for x in disc['results']]
            disc['results'] = [zk(x) for x in disc['results']]   # (11.11)
            settings = dict(sets, **({'devices': [{k: s[k] for k in ('name', 'mac', 'format', 'id')} for s in rows]} if mid == 'blesense' else
                                     {'tags': [{k: t.get(k) for k in ('name', 'kind', 'uuid', 'major', 'minor', 'mac', 'threshold', 'away', 'id')}
                                               for t in rows]}))
            return 200, module_answer({'ok': True, 'module': dict(mod), 'schema': schema, 'settings': settings, 'items': [zk(x) for x in items_fn()],
                                       'entities': ents(), 'states': states(), 'discover': disc})
        if not on and not sub.startswith('/items'):
            return 409, {'ok': False, 'error': 'the module is switched off'}
        if mid == 'blepresence' and sub.startswith('/x/'):   # (phones) Add a phone
            return phones_call(sub[3:], body)
        if sub == '/discover':
            if body is not None:
                learn['start'] = time.time()
            d = dict(learn_state(learn, found, total), scan=scan)
            if mid == 'blesense':
                d['results'] = [bs_known(x) for x in d['results']]
            d['results'] = [zk(x) for x in d['results']]   # (11.11)
            return 200, dict({'ok': True}, **d)
        if sub == '/settings' and body is not None:
            for k in ('scan_window', 'scan_period'):
                if k in body:
                    sets[k] = int(body[k])
            return 200, {'ok': True, 'enabled': True, 'reboot': False}
        if sub == '/items' and body is not None:
            new = {'id': body.get('id') or slug(body.get('name', ''), {r['id'] for r in rows}), 'name': body.get('name', '')}
            if mid == 'blesense':
                x = next((f for f in found if f['mac'] == body.get('mac')), None)
                new.update({'mac': body.get('mac', ''), 'format': body.get('format', 'auto'), 'model': x['model'] if x else '', 'age': 3,
                            'rssi': x['rssi'] if x else -70, 'packets': 1,
                            'v': {'temperature': 21.3, 'humidity': 45, 'battery': 100} if x else {}})
            else:
                new.update({k: body.get(k) for k in ('kind', 'uuid', 'major', 'minor', 'mac', 'threshold', 'away') if k in body})
                new.setdefault('threshold', -85)
                new.setdefault('away', 120)
                new.update({'here': True, 'rssi': -70, 'raw_rssi': -70, 'age': 1})
            rows.append(new)
            return 200, {'ok': True, 'id': new['id']}
        m = re.match(r'^/items/([\w-]+)(/delete)?$', sub)
        if m and body is not None:
            row = next((r for r in rows if r['id'] == m.group(1)), None)
            if row is None:
                return 404, {'ok': False, 'error': 'no such item'}
            if m.group(2):
                rows.remove(row)
            else:
                row.update({k: v for k, v in body.items() if k != 'id'})
            return 200, {'ok': True, 'id': row['id']}
        return 404, {'ok': False, 'error': 'not found'}
    return None


def all_modules():
    mods = [{'id': 'yeelock', 'name': 'Yeelock locks', 'version': '1.0.0', 'icon': 'lock', 'overview': overview()}, LED_MOD]
    mods += [DEMO_MOD] if MODE == 'generic' else []
    mods += [dict(TUYA_MOD, overview={'text': '1 lock', 'level': 'ok', 'count': 1})] if MODE in ('tuya', 'lockswitch') else []
    mods += [dict(BS_MOD, overview=bs_overview()), dict(BP_MOD, overview=bp_overview())]
    mods += [dict(SCR_MOD, overview={'text': 'on, backlight 60%', 'level': 'ok'})] if MODE == 'core2' else []
    mods += [dict(AUD_MOD, overview={'text': 'Speaker: the built-in speaker, idle', 'level': 'ok'})] if MODE == 'core2' else []
    mods += [dict(BTN_MOD, overview=btn_overview()), dict(HEALTH_MOD, overview={'text': 'Chip 47.3 \u00b0C' + (', diagnostics on' if HEALTH_SET['diagnostics'] else ''), 'level': 'ok'})]
    return [with_switch(m) for m in mods] + irrf_modules() + gen.modules() + ([EFR.module_entry()] + SUBS.entries() if SLZB else []) + [WS.module_entry()] + ([BZ.module_entry()] if BZ.listed else []) + [HID.module_entry()]


# CHURN=1: the live numbers move on every answer (uptime, heap, counters...), so every poll of the page draws
# something new, as a busy gateway does (test/review562_esp32_ui_refresh.py).
CHURN = os.environ.get('CHURN') == '1'
PAIR_AFTER_S = float(os.environ.get('PAIR_AFTER_S') or 0)   # (1.15.5, tests)
STARTED = time.time()
CHURN_N = [0]
CHURN_KEYS = ('uptime', 'heap', 'packets', 'adverts', 'requests', 'int_free', 'age', 'seen', 'count')


def churn(o):
    CHURN_N[0] += 1
    n = CHURN_N[0]

    def walk(x):
        if isinstance(x, dict):
            return {k: (v + n if k in CHURN_KEYS and isinstance(v, int) and not isinstance(v, bool) else walk(v)) for k, v in x.items()}
        if isinstance(x, list):
            return [walk(v) for v in x]
        return x
    return walk(o)


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def send(self, code, body, ctype='application/json'):
        if CHURN and not isinstance(body, bytes):
            body = churn(body)
        b = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(b)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Security-Policy', CSP)
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        p = self.path.split('?')[0]
        if not p.startswith('/api/'):
            f = WEB / ('index.html' if p == '/' else p.lstrip('/'))
            if f.is_file() and WEB in f.resolve().parents:
                t = {'.html': 'text/html; charset=utf-8', '.js': 'application/javascript', '.css': 'text/css', '.svg': 'image/svg+xml'}[f.suffix]
                return self.send(200, f.read_bytes(), t)
            return self.send(404, b'nope', 'text/plain')
        if p.startswith('/api/dl/'):   # (1.3.0) a download's bytes, once
            t = DL['tickets'].pop(p[8:], None)
            if t is None or t['until'] < time.time():
                return self.send(404, {'ok': False, 'error': 'no such download (it is used once, within 60 s)'})
            DL['log'].append(t)
            body = t['body'] if 'body' in t else (b'\xe9' + bytes(t['size'] - 1)) if t['what'] == 'image' else bytes(t['size'])
            self.send_response(200)
            self.send_header('Content-Type', 'text/plain' if t['what'] == 'log' else 'application/octet-stream')
            self.send_header('Content-Disposition', 'attachment; filename="%s"' % t['name'])
            self.send_header('Content-Length', str(len(body)))
            self.send_header('X-Gw-Size', str(t['size']))
            self.end_headers()
            self.wfile.write(body)
            return None
        return self.api(p[4:], None)

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        raw = self.rfile.read(n)
        if self.path.startswith('/api/fw/chunk'):
            return self.send(*fw_api('/fw/chunk', None, raw, self.path.partition('?')[2]))
        if self.path.startswith('/api/backup/chunk'):
            return self.send(*gen.api('/backup/chunk', {}, raw))
        if self.path.startswith('/api/sdcard/upload') and MODE == 'core2':   # (sdcard 1.1.0)
            return self.send(*sdfm_upload(self.path.partition('?')[2], raw))
        body = json.loads(raw or b'{}')
        return self.api(self.path[4:].split('?')[0], body)

    def api(self, p, body):
        # (1.15.5, tests) a restart that leaves a request hanging: POST /api/__test/reboot {secs, hang}
        if p == '/__test/reboot' and body is not None:
            FW['state'] = 'rebooting'
            FWX['next'] = {'version': FW['running']['version'], 'build': FW['running'].get('build', '')}
            FWX['reboot_until'] = time.time() + float(body.get('secs') or 8)
            FWX['hang'] = bool(body.get('hang'))
            FWX['hang_from'] = time.time() + float(body.get('after') or 0)   # the page loads before it goes away
            return self.send(200, {'ok': True})
        if p == '/session' and FWX.get('hang') and FW['state'] == 'rebooting' and FWX.get('hang_from', 0) <= time.time() < FWX['reboot_until']:
            time.sleep(120)             # the request sent on the socket of the gateway that went away: never answered
            return None
        if p == '/session' and FW['state'] == 'rebooting' and FWX['reboot_until'] - 4 < time.time() < FWX['reboot_until']:
            return self.send(503, {'ok': False, 'error': 'restarting'})       # "away" while it restarts
        if p == '/fw/boot-other' and body is not None:   # (1.3.0)
            oth = FW['other'] or {}
            if not oth.get('foreign'):
                return self.send(409, {'ok': False, 'error': 'the other slot holds this firmware: use Roll back'})
            if body.get('confirm') is not True:
                return self.send(400, {'ok': False, 'error': 'confirm: true'})
            FW['state'] = 'rebooting'
            FWX['reboot_until'] = time.time() + 3600
            return self.send(200, {'ok': True, 'rebooting': True})
        if p == '/fw' or p.startswith('/fw/'):
            return self.send(*fw_api(p, body or {}))
        if p == '/session':
            fw_status()                                   # a restart may just have finished
            return self.send(200, {'ok': True, 'v': 1, 'password_set': MODE != 'setup', 'setup_open': True, 'setup_left': 540,
                                   'logged_in': MODE not in ('login', 'setup') or SSO['in'], 'csrf': 'c' * 32, 'lockout': 0,
                                   'name': 'Hall gateway', 'fw': FW['running']['version'], 'fmt': {'date': TIME['date'], 'h12': TIME['h12'], 'tz_off': TZ_OFF}})
        if p in ('/login', '/setup'):
            return self.send(200, {'ok': True, 'csrf': 'c' * 32})
        if p == '/sso':   # (1.15.5) the sign-in from ZIGMon
            if (body or {}).get('token') == SSO_GOOD and not SSO['used'] and MODE != 'setup':
                SSO.update(used=True, **{'in': True})
                return self.send(200, {'ok': True, 'csrf': 'c' * 32})
            return self.send(401, {'ok': False, 'error': 'the sign-in from ZIGMon expired or was already used', 'wait': 0})
        r = webmock_console.api(p, body, self.headers, MODE not in ('login', 'setup'))   # (PROTOCOL.md 11.12)
        if r is not None:
            return self.send(*r)
        if SLZB and p.startswith('/m/') and p.split('/')[2] in SUBS.on:   # (1.5.0) the EFR32 radio's submodules
            r = SUBS.api(p, body, ENABLED_FIELD)
            if r is not None:
                return self.send(*r)
        if BZ.listed and (p == '/m/blesniff' or p.startswith('/m/blesniff/')):   # (1.11.0) the Bluetooth sniffer
            return self.send(*BZ.api(p, body, ENABLED_FIELD))
        m = re.match(r'^/m/(\w+)/enabled$', p)
        if m and body is not None and not (SLZB and m.group(1) == 'efr32radio') and m.group(1) not in gen.INFO and m.group(1) not in ('wifisniff', 'blehid'):   # (EFR32, 1.3 generic, the Wi-Fi sniffer: the Wi-Fi mode, blehid) their own, below
            ENABLED[m.group(1)] = bool(body.get('enabled'))
            if m.group(1) in ('ir', 'rf433', 'lightremote'):   # those keep their switch with their settings
                {'ir': IR, 'rf433': RF, 'lightremote': LR}[m.group(1)]['enabled'] = bool(body.get('enabled'))
            return self.send(200, {'ok': True, 'enabled': ENABLED[m.group(1)], 'reboot': m.group(1) == 'yeelock' and not body.get('enabled')})
        if p == '/modules':
            return self.send(200, {'ok': True, 'modules': all_modules()})
        r = ble_api(p, body)
        if r is not None:
            return self.send(*r)
        r = gen.api(p, body)
        if r is not None:
            return self.send(*r)
        r = small_module(p, body)
        if r is not None:
            return self.send(*r)
        r = screen_api(p, body)   # (PROTOCOL.md 26) state "core2"
        if r is not None:
            return self.send(*r)
        r = sdfm_api(p, body)     # (sdcard 1.1.0) state "core2": the System page's microSD card
        if r is not None:
            return self.send(*r)
        r = audio_api(p, body)    # (audio 1.3.0) state "core2": the microSD card
        if MODE == 'core2' and p == '/system/reboot' and body is not None:   # (audio 1.4.0) the restart: Bluetooth's memory kept now
            AUD_BT.update(released=not aud_bt_wanted(), reboots=AUD_BT['reboots'] + 1)
            return self.send(200, {'ok': True})
        if r is not None:
            return self.send(*r)
        if p == '/dl' and body is not None:
            return self.send(*dl_offer(body))
        if p == '/system/datafs' and body is not None:
            if body.get('clear_log'):
                DATAFS['log'] = 0
            elif body.get('enabled') is True:
                if body.get('confirm') != 'erase':
                    return self.send(400, {'ok': False, 'error': 'type erase to confirm: the partition\'s contents are erased'})
                DATAFS.update(on=True, queue=0, log=2048)
            elif body.get('enabled') is False:
                DATAFS['on'] = False
            return self.send(200, {'ok': True, 'data': storage()['data']})
        if p == '/system/coredump/clear' and body is not None:
            COREDUMP['present'] = False
            return self.send(200, {'ok': True, 'coredump': {'present': False, 'supported': True}})
        if p == '/overview':
            es = eth_status()
            return self.send(200, {'ok': True, 'identify': True, 'identify_left': max(0, int(IDENT['until'] - NOW())), 'gateway': {'name': 'Hall gateway', 'id': 'a1b2c3d4e5f6', 'fw': FW['running']['version'], 'model': 'esp32s3', 'uptime': 93784, 'heap': 187392, 'psram': True,
                                                           'board': BOARD['id'], 'board_name': BOARD['name']},
                                   'wifi': {'configured': WIFI_SET, 'ssid': 'Home Wi-Fi' if WIFI_SET else '', 'connected': wifi_up(), 'ip': '192.168.1.50' if wifi_up() else '',
                                            'rssi': -58 if wifi_up() else 0, 'hostname': 'zigmon-gw-d4e5f6', 'dhcp': True, 'off': ETH['priority'] == 'eth_only', 'mode': 'off' if WS.off else 'sniffer' if WS.on else 'client'},
                                   'net': {'connected': wifi_up() or es['connected'], 'active': 'eth' if es['connected'] else 'wifi' if wifi_up() else '',
                                           'ip': es.get('ip') or ('192.168.1.50' if wifi_up() else ''), 'priority': ETH['priority']},
                                   'eth': {'available': True, 'board': BOARD['ethernet'], 'enabled': ETH['priority'] != 'wifi', 'dhcp': ETH['mode'] == 'dhcp', 'status': es},
                                   'time': {'set': True, 'now': NOW()}, 'zigmon': {'paired': MODE != 'pairing', 'name': 'ZIGMon (home)'},
                                   'modules': all_modules(), 'safe_mode': MODE == 'safemode',
                                   'jobs': JOBS if LOCKS else []})
        if p == '/state':
            ents = {k: v for k, v in STATES.items() if any(l['entity'] == k and l.get('enabled', True) for l in LOCKS)}
            ents.update(led_states())
            ents.update(DEMO_STATES)
            if ENABLED['blesense']:
                ents.update(bs_states())
            if ENABLED['blepresence']:
                ents.update(bp_states())
            ents.update(ir_states())
            ents.update(rf_states())
            ents.update(lr_states())
            ents.update(gen.states())
            ents.update(EFR.states() if SLZB else {})
            ents.update(WS.states())
            ents.update(HID.states())
            return self.send(200, {'ok': True, 'seq': 42, 'entities': ents, 'jobs': JOBS})
        if p == '/command' and body is not None:
            eid = body.get('entity', '')
            if eid.startswith('ir.'):
                ir_command(eid, body.get('action', ''), body.get('args'))
            elif eid.startswith('rf433.'):
                rf_command(eid, body.get('action', ''))
            elif eid.startswith('lightremote.'):
                lr_command(eid, body.get('action', ''), body.get('args'))
            led_command(eid, body.get('action', ''), body.get('args'))
            return self.send(202, {'ok': True, 'job': 'jdeadbeef'})
        if p == '/system/ble':                        # (1.15.8) the Bluetooth TX power
            if body is not None:
                v = body.get('tx_dbm')
                if not isinstance(v, int) or isinstance(v, bool) or v not in (-12, -9, -6, -3, 0, 3, 6, 9):
                    return self.send(400, {'ok': False, 'error': 'tx_dbm: -12, -9, -6, -3, 0, 3, 6 or 9'})
                BLE_TX[0] = v
            return self.send(200, {'ok': True, 'available': True, 'up': True, 'tx_dbm': BLE_TX[0], 'max': 9,
                                   'steps': [-12, -9, -6, -3, 0, 3, 6, 9]})
        if p == '/system/silent' and body is None:   # (1.6.4) GET
            return self.send(200, dict({'ok': True, 'rj45_on': BOARD.get('settings', {}).get('rj45_leds', True)}, **SILENT))
        if p == '/system/silent' and body is not None and 'led' in body:   # (1.7.2) one LED's polarity
            one = next((x for x in SILENT['leds'].get('polarity', []) if x['key'] == body.get('led')), None)
            if one is None: return self.send(400, {'ok': False, 'error': 'led: this board has no %s' % body.get('led')})
            if body.get('lit_at') not in ('low', 'high'): return self.send(400, {'ok': False, 'error': 'lit_at: low or high'})
            one['lit_at'] = body['lit_at']
            return self.send(200, dict({'ok': True, 'rj45_on': BOARD.get('settings', {}).get('rj45_leds', True)}, **SILENT))
        if p == '/system/silent' and body is not None:   # (1.6.4)
            for k in ('mode', 'from', 'to', 'keep_status', 'keep_link', 'keep_rj45', 'keep_brief'):
                if k in body: SILENT[k] = body[k]
            if SILENT['mode'] not in ('off', 'always', 'window'): return self.send(400, {'ok': False, 'error': 'mode: off, always or window'})
            SILENT['active'] = SILENT['mode'] == 'always'
            return self.send(200, dict({'ok': True, 'rj45_on': BOARD.get('settings', {}).get('rj45_leds', True)}, **SILENT))
        if p == '/system/identify' and body is not None:
            IDENT['posts'] = IDENT.get('posts', []) + [body.get('seconds')]
            IDENT['until'] = NOW() + int(body.get('seconds', 10))
            return self.send(200, {'ok': True, 'seconds': int(body.get('seconds', 10))})
        if p == '/m/ir' or p.startswith('/m/ir/'):
            return self.send(*ir_api(p, body))
        if p == '/m/rf433' or p.startswith('/m/rf433/'):
            return self.send(*rf_api(p, body))
        if p == '/m/lightremote' or p.startswith('/m/lightremote/'):
            return self.send(*lr_api(p, body))
        if p == '/m/blehid' or p.startswith('/m/blehid/'):
            return self.send(*HID.api(p, body, ENABLED_FIELD))
        if p == '/m/wifisniff' or p.startswith('/m/wifisniff/'):
            return self.send(*WS.api(p, body, ENABLED_FIELD, eth_status()['connected']))
        if SLZB and (p == '/m/efr32radio' or p.startswith('/m/efr32radio/')):
            return self.send(*EFR.api(p, body, ENABLED_FIELD))
        if p == '/m/demo':
            return self.send(200, module_answer({'ok': True, 'module': {k: DEMO_MOD[k] for k in ('id', 'name', 'version', 'icon')}, 'schema': {'settings': []},
                                                 'settings': {}, 'items': [], 'entities': DEMO_ENTS, 'states': DEMO_STATES, 'discover': {}}))
        if p == '/m/led/settings' and body is not None:
            if 'pin2' in body:
                if body['pin2'] in (0, 3, 19, 20, 43, 44, 45, 46) or 26 <= body['pin2'] <= 37:
                    return self.send(400, {'ok': False, 'error': 'pin2 %d: refused (strapping, flash/PSRAM, USB or console pin)' % body['pin2']})
                LED2['pin'] = int(body['pin2'])
            if 'pin2_active_low' in body:
                LED2['low'] = bool(body['pin2_active_low'])
            if 'mode2' in body:
                LED2['mode'] = body['mode2']
            for k in ('mode', 'color'):
                if body.get(k):
                    LED[k] = body[k]
            if 'brightness' in body:
                LED['brightness'] = int(body['brightness'])
            if 'pin' in body:
                LED['pin'] = int(body['pin'])
            return self.send(200, {'ok': True})
        if p == '/m/led/x/find':
            if body is not None:
                FIND['stopped'] = bool(body.get('stop'))
                FIND['start'] = time.time()
                FIND['step'] = float(body.get('step') or 2.0)
            return self.send(200, {'ok': True, **find_state()})
        if p == '/m/led/x/test2':
            return self.send(200, {'ok': True, 'seconds': 3})
        if p == '/m/tuyalock':
            return self.send(200, module_answer({'ok': True, 'module': dict(TUYA_MOD), 'schema': TUYA_SCHEMA,
                                                 'settings': {'scan_s': 8, 'conn_s': 10, 'battery_h': 12}, 'items': TUYA_LOCKS,
                                                 'entities': [tuya_entity(l) for l in TUYA_LOCKS if l.get('enabled', True)],
                                                 'states': {k: v for k, v in TUYA_STATES.items() if any(l['entity'] == k and l.get('enabled', True) for l in TUYA_LOCKS)},
                                                 'discover': {'running': False, 'at': 0, 'results': []}}))
        if p == '/m/tuyalock/discover':
            return self.send(200, {'ok': True, 'running': False, 'at': NOW(), 'results': TUYA_FOUND})
        if p == '/test/tuya_posts':
            return self.send(200, {'ok': True, 'posts': TUYA_POSTS})
        if p == '/m/tuyalock/x/cloud':
            if body is not None:
                TUYA_POSTS.append({'call': 'cloud', 'body': body})
                if body.get('region') not in ('eu', 'we', 'us', 'ue', 'in', 'cn', 'sg'):
                    return self.send(400, {'ok': False, 'error': 'data centre: eu, we, us, ue, in, cn or sg'})
                if body.get('access_secret') == 'wrongsecret00000000':
                    return self.send(202, {'ok': True, 'running': False, 'results': [],
                                           'error': 'the Tuya cloud said: "sign invalid" (code 1004) - the Access Secret is wrong'})
                return self.send(202, {'ok': True, 'running': False, 'from': 'cloud', 'age': 0, 'keep': 600, 'results': tuya_results(TUYA_CLOUD)})
            return self.send(200, {'ok': True, 'running': False, 'from': 'cloud', 'age': 2, 'keep': 600, 'results': tuya_results(TUYA_PICK)})
        if p == '/m/tuyalock/x/keys' and body is not None:
            TUYA_POSTS.append({'call': 'keys', 'body': body})
            devs = [d for d in (body.get('devices') or []) if isinstance(d, dict) and d.get('id')][:30]
            if not devs:
                return self.send(400, {'ok': False, 'error': 'no device with an id in the file'})
            return self.send(200, {'ok': True, 'running': False, 'from': 'file', 'age': 0, 'keep': 600, 'results': tuya_results(devs)})
        if p == '/m/tuyalock/x/cloud_import' and body is not None:
            TUYA_POSTS.append({'call': 'cloud_import', 'body': body})
            sns = body.get('sns') or []
            if not sns:
                return self.send(400, {'ok': False, 'error': 'choose at least one lock'})
            return self.send(200, {'ok': True, 'added': len(sns)})
        if p == '/m/tuyalock/x/cloud_clear' and body is not None:
            TUYA_POSTS.append({'call': 'cloud_clear', 'body': body})
            return self.send(200, {'ok': True})
        if p == '/m/yeelock':
            return self.send(200, module_answer({'ok': True, 'module': {'id': 'yeelock', 'name': 'Yeelock locks', 'version': '1.0.0', 'icon': 'lock'},
                                                 'schema': SCHEMA, 'settings': {'scan_s': 5, 'conn_s': 10, 'battery_h': 12}, 'items': LOCKS,
                                                 'entities': [entity(l) for l in LOCKS if l.get('enabled', True)],
                                                 'states': {l['entity']: STATES[l['entity']] for l in LOCKS if l.get('enabled', True) and l['entity'] in STATES},
                                                 'discover': {'running': False, 'at': 0, 'results': []}}))
        if p == '/m/led':
            return self.send(200, module_answer({'ok': True, 'module': {k: LED_MOD[k] for k in ('id', 'name', 'version', 'icon')},
                                                 'schema': LED_SCHEMA, 'settings': {'pin': LED['pin'], 'mode': LED['mode'], 'brightness': LED['brightness'], 'color': LED['color'],
                                                                                    'test': '', 'pin2': LED2['pin'], 'pin2_active_low': LED2['low'], 'mode2': LED2['mode'],
                                                                                    **({'link_mode': LINK['mode']} if SLZB else {})},
                                                 'items': [], 'entities': LED_ENTS, 'states': led_states(), 'discover': {}}))
        if p == '/m/yeelock/discover':
            return self.send(200, {'ok': True, 'running': False, 'at': NOW(), 'results': FOUND})
        if p == '/m/yeelock/x/cloud':
            return self.send(200 if body is None else 202, {'ok': True, 'running': False, 'age': 3, 'keep': 600, 'results': CLOUD})
        # (lock switch) a lock's own switch, the Yeelock key file, the pick of it, an edit
        lm = re.match(r'^/m/(yeelock|tuyalock)/(x/(enable|keys|cloud_import|cloud_clear)|items/([\w-]+))$', p)
        if lm and body is not None and (lm.group(1) == 'yeelock' or lm.group(3) == 'enable' or lm.group(4)):
            LOCK_POSTS.append({'module': lm.group(1), 'call': lm.group(3) or 'item', 'item': lm.group(4), 'body': body})
            rows = LOCKS if lm.group(1) == 'yeelock' else TUYA_LOCKS
            if lm.group(3) == 'enable' or lm.group(4):
                row = next((r for r in rows if r['id'] == (lm.group(4) or body.get('id'))), None)
                if row is None:
                    return self.send(404, {'ok': False, 'error': 'no such lock'})
                if lm.group(3) == 'enable' and not isinstance(body.get('enabled'), bool):
                    return self.send(400, {'ok': False, 'error': 'enabled: true or false'})
                if isinstance(body.get('enabled'), bool):
                    row['enabled'] = body['enabled']
                if lm.group(4) and body.get('name'):
                    row['name'] = body['name']
                return self.send(200, {'ok': True, 'id': row['id'], 'enabled': row['enabled']})
            if lm.group(3) == 'keys':
                devs = body.get('devices')
                if not isinstance(devs, list) or not devs:
                    return self.send(400, {'ok': False, 'error': 'no lock in the file'})
                res = []
                for i, d in enumerate(devs):
                    if not isinstance(d, dict) or not re.match(r'^[A-Za-z0-9]{4,20}$', str(d.get('sn', ''))) \
                            or not re.match(r'^[0-9a-f]{16,64}$', str(d.get('sign_key', ''))):
                        return self.send(400, {'ok': False, 'error': 'lock %d in the file: not right' % (i + 1)})
                    known = next((l for l in LOCKS if l['sn'].lower() == d['sn'].lower()), None)
                    r = {'sn': d['sn'], 'name': d.get('name') or 'Yeelock ' + d['sn'], 'key': 'set (..%s)' % d['sign_key'][-2:],
                         'has_key': True, 'known': bool(known), 'in_range': d['sn'] == 'TEST0005'}
                    if known:
                        r['known_as'] = known['name']
                    res.append(r)
                return self.send(200, {'ok': True, 'running': False, 'age': 0, 'keep': 600, 'results': res})
            if lm.group(3) == 'cloud_import':
                if not body.get('sns'):
                    return self.send(400, {'ok': False, 'error': 'choose at least one lock'})
                return self.send(200, {'ok': True, 'added': len(body['sns'])})
            return self.send(200, {'ok': True})
        if p == '/test/lock_posts':
            return self.send(200, {'ok': True, 'posts': LOCK_POSTS})
        if p == '/wifi':
            eu = eth_status()['connected']
            if body is not None and list(body) == ['mode']:   # (1.3.0) the Wi-Fi mode
                code, r = WS.set_mode(body.get('mode'), eu)
                if code == 200:
                    ETH['priority'] = 'eth_only' if WS.off else ('eth_first' if ETH['priority'] == 'eth_only' else ETH['priority'])
                return self.send(code, r)
            if body is not None:
                PENDING['until'] = NOW() + 60
                return self.send(200, {'ok': True, 'pending': pend()})
            con = wifi_up() if SLZB else True
            return self.send(200, {'ok': True, 'configured': True, 'ssid': 'Home Wi-Fi', 'connected': con, 'ip': '192.168.1.50' if con else '',
                                   'rssi': -58 if con else 0, 'off': WS.off, 'mode': WS.wifi_mode(eu)['mode'],
                                   'hostname': 'zigmon-gw-d4e5f6', 'dhcp': True, 'password': 'set (..42)', 'pending': pend(),
                                   'wifi_mode': WS.wifi_mode(eu), 'ble_full': MODE == 'wifi-off',
                                   'static': {'ip': '0.0.0.0', 'mask': '0.0.0.0', 'gw': '0.0.0.0', 'dns': '0.0.0.0'}})
        if p == '/wifi/scan':
            return self.send(200, {'ok': True, 'running': False, 'networks': [
                {'ssid': 'Home Wi-Fi', 'rssi': -58, 'secure': True, 'ch': 6}, {'ssid': 'Home Wi-Fi 5G-less IoT', 'rssi': -63, 'secure': True, 'ch': 11},
                {'ssid': 'Neighbour', 'rssi': -81, 'secure': True, 'ch': 1}, {'ssid': 'Cafe guest', 'rssi': -88, 'secure': False, 'ch': 3}]})
        fp = 'ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89'.upper()
        if p.startswith('/zigmon/announce') and body is not None:
            # (PROTOCOL.md 15) the opt-in "Tell ZIGMon when my address changes" and ZIGMon's address
            if p == '/zigmon/announce':
                if not isinstance(body.get('on'), bool):
                    return self.send(400, {'ok': False, 'error': 'on is true or false'})
                url = str(body.get('url') or '').strip()
                if url and not re.match(r'^(https?://)?[A-Za-z0-9._-]+(:\d{1,5})?(/[^\s"\\#]*)?$', url):
                    return self.send(400, {'ok': False, 'error': "ZIGMon's address is not https://host[:port][/path]"})
                if body['on'] and not url:
                    return self.send(400, {'ok': False, 'error': "ZIGMon's address is needed, like https://192.168.1.10"})
                ANNOUNCE.update(on=body['on'], url=url)
                if body['on']:
                    ANNOUNCE['state'] = {'ip': '192.168.1.50', 'told': '192.168.1.50', 'sending': False, 'next_in': 0, 'gave_up': False,
                                         'tries': 0, 'last_ok': True, 'last_msg': 'ZIGMon got 192.168.1.50 (it knew it)', 'last_ago': 0}
            body = None
        if p.startswith('/zigmon'):
            # (1.15.5, tests) PAIR_AFTER_S: ZIGMon takes the code this long after the mock started
            active = MODE == 'pairing' and not (PAIR_AFTER_S and time.time() - STARTED >= PAIR_AFTER_S)
            return self.send(200, {'ok': True, 'paired': not active, 'zigmon': 'ZIGMon (home)', 'fingerprint': fp.replace(':', '').lower(), 'fingerprint_pretty': fp,
                                   'announce': ANNOUNCE,
                                   'id': 'a1b2c3d4e5f6', 'ip': '192.168.1.50', 'hostname': 'zigmon-gw-d4e5f6',
                                   'pairing': {'active': active, 'code': '482913', 'expires_in': 512, 'locked_for': 0} if active else {'active': False, 'locked_for': 0}})
        if p == '/system/board' and body is not None:
            for k, v in body.items():
                if k in BOARD['settings']:
                    if k.startswith('eth_') and v not in (-1,) and not (0 <= v <= 48):
                        return self.send(400, {'ok': False, 'error': '%s: -1 (none) or a GPIO 0-48' % k})
                    if k.startswith('eth_') and BOARD['settings'][k] != v:
                        BOARD['restart_needed'] = True
                    BOARD['settings'][k] = v
            return self.send(200, {'ok': True, 'board': BOARD})
        if p.startswith('/log') and body is None:   # (1.5.1) GET /api/log?since=N
            from urllib.parse import urlparse, parse_qs
            q = parse_qs(urlparse(self.path).query)
            try:
                since = int((q.get('since') or ['0'])[0])
            except ValueError:
                since = 0
            if os.environ.get('WEBMOCK_LOG_TICK'):   # (tests) a new line with every fetch, one of them long
                LOG.append('%8.1f I efr32: tick %d%s' % (1000 + len(LOG), len(LOG),
                           ' - ZIGMon radio 1.1.1 restarted after a bus fault at pc 0x0800F00D lr 0x0800ABCD (CFSR 0x00008200 HFSR 0x40000000 addr 0x20090000), while handling SET_RADIO (crash 2)' if len(LOG) % 3 == 0 else ''))
            nxt = LOG_BASE[0] + len(LOG)
            oldest = nxt - len(LOG)
            a = since if oldest <= since <= nxt else oldest
            a = max(a, nxt - 300)
            return self.send(200, {'ok': True, 'lines': LOG[a - oldest:], 'first': a, 'next': nxt})
        if p == '/system':
            return self.send(200, {'ok': True, 'fw': FW['running']['version'], 'model': 'esp32s3', 'cores': 2, 'revision': 2 if not SLZB else 0, 'flash': 16777216,
                                   'psram': MEM['psram_total'], 'board': dict(BOARD, id='m5stack-core2', name='M5Stack Core2') if MODE == 'core2' else BOARD, 'sd_slot': MODE == 'core2',
                                   'heap': 187392, 'heap_min': 151000, 'uptime': 93784, 'hostname': 'zigmon-gw-d4e5f6', 'name': 'Hall gateway', 'id': 'a1b2c3d4e5f6',
                                   'fingerprint': fp.replace(':', '').lower(), 'fingerprint_pretty': fp, 'time_set': True, 'now': NOW(), 'log_level': 'info',
                                   'sdk': 'v5.3.2', 'log': LOG, 'identify': True, 'identify_left': max(0, int(IDENT['until'] - NOW())), 'silent': SILENT['active'], 'silent_set': SILENT, 'mem': MEM, 'storage': storage(),
                                   'console': {'state': 'ready', 'serial_prompt': False},   # (PROTOCOL.md 11.12)
                                   'coredump': ({'present': True, 'supported': True, 'size': COREDUMP['size'], 'task': 'loopTask', 'pc': '0x42019a7c',
                                                 'cause': 28, 'cause_name': 'LoadProhibited', 'vaddr': '0x00000014',
                                                 'backtrace': '0x42019a79 0x4201a3c2 0x42008d51 0x4037c1e9', 'bt_corrupted': False,
                                                 'reason': 'Guru Meditation Error: Core 1 panic\'ed (LoadProhibited). Exception was unhandled.',
                                                 'app_sha': '5e1f0c2a9b7d4e38', 'ours': False}
                                                if COREDUMP['present'] else {'present': False, 'supported': True})})
        if p == '/net' and body is not None and 'eth' in body:
            e = body['eth']
            if e.get('priority') not in ('wifi', 'eth_first', 'eth_only'):
                return self.send(400, {'ok': False, 'error': 'priority: wifi, eth_first or eth_only'})
            if e.get('mode') == 'static' and not re.match(r'^\d+\.\d+\.\d+\.\d+$', e.get('ip') or ''):
                return self.send(400, {'ok': False, 'error': 'IP address: an IPv4 address such as 192.168.1.50'})
            changed = any(e.get(k) != ETH.get(k) for k in e)
            ETH.update(e)
            if changed:
                PENDING['until'] = NOW() + 60
            return self.send(200, {'ok': True, 'pending': pend()})
        if p == '/net':
            if body is not None:
                changed = any(body.get(k) != NET.get(k) for k in ('mode', 'ip', 'mask', 'gw', 'dns_mode', 'dns1', 'dns2', 'tx_power') if k in body)
                NET.update(body)
                if changed:
                    PENDING['until'] = NOW() + 60
                return self.send(200, {'ok': True, 'pending': pend()})
            st = {'connected': True, 'ssid': 'Home Wi-Fi', 'hostname': NET['hostname'], 'mac': 'A1:B2:C3:D4:E5:F6', 'ip': '192.168.1.50',
                  'mask': '255.255.255.0', 'gw': '192.168.1.1', 'dns1': NET['dns1'] if NET['dns_mode'] == 'manual' else '192.168.1.1',
                  'dns2': NET['dns2'] if NET['dns_mode'] == 'manual' else '', 'rssi': -58, 'channel': 6, 'bssid': '3C:84:6A:12:34:56',
                  'tx_dbm': 19.5, 'sleep': True}
            if ETH_ON and not wifi_up():
                st = {'connected': False, 'ssid': 'Home Wi-Fi' if WIFI_SET else '', 'hostname': NET['hostname'], 'mac': 'A1:B2:C3:D4:E5:F6',
                      'active': 'eth', 'wifi_off': ETH['priority'] == 'eth_only'}
            else:
                st['active'] = 'wifi'
            return self.send(200, {'ok': True, 'settings': NET, 'status': st, 'pending': pend(), 'test': TEST, 'eth': eth_json(),
                                   'tx_steps': ['19.5', '19', '18.5', '17', '15', '13', '11', '8.5', '7', '5', '2'],
                                   'sleep_forced': True, 'redirect_running': NET['http_redirect']})
        if p == '/net/test':
            if body is not None:
                k = body.get('kind', 'dns')
                ok, summ, det = RESULTS.get(k, RESULTS['dns'])
                tgt = body.get('url') or (body.get('host', '') + (':' + body['port'] if body.get('port') else '')) or ('the router' if k == 'ping' else 'pool.ntp.org')
                TEST.clear()
                TEST.update({'running': True, 'kind': k, 'target': tgt, 'elapsed': 0, 'seq': 4, '_done': time.time() + 1.2,
                             '_r': {'ok': ok, 'summary': summ, 'details': det, 'ms': 184}})
                return self.send(202, {'ok': True, **{a: b for a, b in TEST.items() if not a.startswith('_')}})
            if TEST.get('running') and time.time() >= TEST['_done']:
                TEST.update(TEST.pop('_r'))
                TEST['running'] = False
                TEST['age'] = 0
                TEST.pop('_done', None)
            elif TEST.get('running'):
                TEST['elapsed'] = int((1.2 - (TEST['_done'] - time.time())) * 1000)
            return self.send(200, {'ok': True, **{a: b for a, b in TEST.items() if not a.startswith('_')}})
        if p == '/time':
            if body is not None:
                for k in ('ntp', 'ntp_interval', 'date', 'h12'):
                    if k in body:
                        TIME[k] = body[k]
                if 'tz' in body:
                    hit = [z for z in ZONES if z[0] == body['tz']]
                    TIME['tz'], TIME['tz_name'] = (hit[0][1], hit[0][0]) if hit else (body['tz'], '')
            return self.send(200, {'ok': True, 'settings': TIME, 'now': NOW(), 'set': True, 'local': '', 'tz_off': TZ_OFF,
                                   'last_sync': NOW() - 1260, 'syncs': 23, 'zones': ZONES})
        if body is not None:
            return self.send(200 if '/x/check' not in p and p != '/command' else 202, {'ok': True, 'job': 'jdeadbeef', 'added': 1, 'id': 'new'})
        return self.send(404, {'ok': False, 'error': 'not found'})


if __name__ == '__main__':
    print('web UI mock on http://127.0.0.1:%d (%s)' % (PORT, MODE), flush=True)
    ThreadingHTTPServer(('127.0.0.1', PORT), H).serve_forever()
