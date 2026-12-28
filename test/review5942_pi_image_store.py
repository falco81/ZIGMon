#!/usr/bin/env python3
"""5.94.2: the Raspberry Pi Zero 2 W's whole SD card image kept in ZIGMon's storage.

Get latest from GitHub (and Fetch SD image on the Firmware section) brings the newest release's .img.gz into
<data>/esp-firmware/pi-image in the background: written to disk a piece at a time, its size and SHA-256 checked
against the .sha256 beside it in the release, then it replaces the one kept (the old file goes). A wrong hash or a
short file is refused and nothing is kept; a second fetch while one runs says so; one already kept is not fetched
again. The Firmware view says what is kept, how far a fetch is, the last problem; the file is served to an
administrator from /api/esp/firmware/pi-image (the page's ?api=esp-pi-image).

Fails before: there was no fw_pi_fetch, nothing was kept - the page only linked to GitHub.

    python3 test/review5942_pi_image_store.py < /dev/null
"""
import hashlib
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
W = Path(tempfile.mkdtemp(prefix='zigmon-5942-'))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'state_dir': str(W), 'token_file': str(W / 'token'), 'mqtt_host': '',
                      'log_file': '', 'sensors': [], 'plugs': [], 'debug': 0, 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None

IMG = b'\x1f\x8b' + bytes(range(256)) * 4000          # about 1 MB, a gzip's first bytes
SHA = hashlib.sha256(IMG).hexdigest()
rel = {'ok': True, 'version': '1.15.6', 'name': 'zigmon-gw-pi-1.15.6.img.gz', 'url': 'https://github.com/o/r/releases/download/v1/x',
       'size': len(IMG), 'sha256': SHA, 'release': 'v5.94.2'}
served = {'body': IMG, 'asked': 0, 'delay': 0.0}
d.notifier_pi_image = lambda: dict(rel)


def fake_get(url, limit=0, accept='', timeout=0, into=None):
    served['asked'] += 1
    time.sleep(served['delay'])
    Path(into).write_bytes(served['body'])
    return None, 'application/octet-stream', url


zigmon._online_get = fake_get


def wait_idle(s=10):
    end = time.time() + s
    while time.time() < end:
        if not d.esp_pi_image_state()['fetching']:
            return True
        time.sleep(0.05)
    return False


# nothing kept yet
st = d.esp_fw_view()['pi_image']
check(st['kept'] is None and st['fetching'] is None, 'nothing kept at first: %r' % st)
try:
    d.esp_pi_image_file()
    check(False, 'a file before any was kept')
except ValueError as e:
    check('Get latest' in str(e), 'no file yet: %s' % e)

# a wrong hash: refused, nothing kept, said
served['body'] = IMG[:-1] + b'\x00'
r = d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
check(r.get('ok') and 'fetching' in r['message'], 'started: %r' % r)
check(wait_idle(), 'the fetch did not end')
st = d.esp_pi_image_state()
check(st['kept'] is None and 'SHA-256' in st['error'], 'a wrong hash: %r' % st)
check(not any((d.esp_pi_image_dir()).iterdir()), 'a refused image left a file: %r' % list(d.esp_pi_image_dir().iterdir()))

# a short one: refused
served['body'] = IMG[:1000]
d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
wait_idle()
check(d.esp_pi_image_state()['kept'] is None and 'bytes' in d.esp_pi_image_state()['error'], 'a short image: %r' % d.esp_pi_image_state())

# the right one: kept; a second Fetch while it runs says so
served['body'], served['delay'] = IMG, 0.6
d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
time.sleep(0.1)
st = d.esp_pi_image_state()
check(st['fetching'] and st['fetching']['version'] == '1.15.6' and st['fetching']['size'] == len(IMG), 'how far: %r' % st)
r2 = d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
check('already' in r2.get('message', ''), 'a second fetch while one runs: %r' % r2)
check(wait_idle(), 'the fetch did not end')
st = d.esp_pi_image_state()
check(st['kept'] and st['kept']['sha256'] == SHA and st['kept']['version'] == '1.15.6' and st['kept']['release'] == 'v5.94.2'
      and not st['error'], 'kept: %r' % st)
path, name = d.esp_pi_image_file()
check(name == rel['name'] and path.read_bytes() == IMG, 'the file kept: %s' % name)
asked = served['asked']
r3 = d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
check('kept here already' in r3.get('message', '') and served['asked'] == asked, 'fetched again: %r' % r3)

# a newer release: replaces it, the old file gone
IMG2 = IMG + b'newer'
rel.update(version='1.15.7', name='zigmon-gw-pi-1.15.7.img.gz', size=len(IMG2), sha256=hashlib.sha256(IMG2).hexdigest())
served['body'], served['delay'] = IMG2, 0
d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
wait_idle()
files = sorted(p.name for p in d.esp_pi_image_dir().iterdir())
check(files == ['zigmon-gw-pi-1.15.7.img.gz'] and d.esp_pi_image_state()['kept']['version'] == '1.15.7', 'replaced: %r' % files)

# no room on the disk: refused before anything is fetched
real_du = zigmon.shutil.disk_usage
zigmon.shutil.disk_usage = lambda p: real_du(p)._replace(free=len(IMG2) + 1000)
rel.update(version='1.15.8', name='zigmon-gw-pi-1.15.8.img.gz', sha256='aa' * 32)
try:
    d.esp_admin_post({'action': 'fw_pi_fetch'}, 'pin')
    check(False, 'fetched without room')
except ValueError as e:
    check('not enough room' in str(e), 'no room: %s' % e)
zigmon.shutil.disk_usage = real_du

print('review5942 SD card image kept in ZIGMon: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
