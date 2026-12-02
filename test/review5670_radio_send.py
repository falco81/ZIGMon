"""(5.67) A radio mode's image sent to a gateway never stays "sending" for ever.

  * an unexpected failure while sending (not only a refusal or the network) ends the send as failed, aborts the
    gateway's upload, is said in the events and to the gateway (its request's answer) - before, the thread died, the
    send stayed "sending", the gateway's page stood at "writing 0 %" and every new try was refused as "switching its
    radio already";
  * a send that moved nothing for ESP_RMODE_STALL_S no longer blocks a new one (and is said failed);
  * one that moves is still "sending".

    python3 test/review5670_radio_send.py < /dev/null

No ports. Every name here is made up.
"""
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-rsend-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
try:
    d = zigmon.Daemon()
    GW = 'a1b2c3d4e5f6'
    row = {'id': GW, 'name': 'Stick', 'address': '192.0.2.40:8443', 'key': 'k' * 64, 'enabled': True}
    img = {'id': 'rimg-t', 'mode': 'thread_rcp', 'product': 'OpenThread RCP', 'version': '2.5.3.0', 'variant': '',
           'variant_label': '', 'size': 1000, 'sha256': 'ab' * 32, 'target': 'efr32mg26', 'board': 'slzb-06mg26u'}
    calls = []
    d._esp_call = lambda r, method, path, body=None, **kw: (calls.append((method, path)) or (200, {'ok': True, 'chunk': 512}))
    d._esp_call_quiet = lambda r, path, *a, **k: calls.append(('POST', path))
    d._esp_rmode_read = lambda r: {}
    failed = []
    d._esp_req_failed = lambda gwid, kind, why: failed.append((gwid, kind, why))

    def boom(i):
        raise KeyError('a made-up slip')
    d._esp_rimg_file = boom

    print('an unexpected failure while sending: failed, aborted, said - never "sending" for ever')
    rt = d._esp_rt_of(GW)
    rt['rmode_push'] = {'id': img['id'], 'mode': img['mode'], 'state': 'sending', 'sent': 0, 'size': img['size'], 'at': int(time.time())}
    d._esp_rimg_send(row, img, 'test')
    push = rt['rmode_push']
    check(push.get('state') == 'failed' and 'stumbled' in push.get('error', ''), 'the send: %r' % push)
    check(('POST', '/radio-firmware/abort') in calls, 'the gateway\'s upload aborted: %r' % calls)
    check(failed and failed[0][1] == 'rmode', 'the gateway told: %r' % failed)
    d.store.flush(10)
    check(any('not sent' in e['detail'] for e in d.store.events(limit=20)), 'said in the events')
    check(not d._esp_rmode_pushing(rt), 'a new one is not blocked')

    print('a send that stopped moving no longer blocks a new one')
    rt['rmode_push'] = {'state': 'sending', 'at': int(time.time()) - d.ESP_RMODE_STALL_S - 30, 'sent': 0}
    check(not d._esp_rmode_pushing(rt) and rt['rmode_push']['state'] == 'failed', 'stalled: %r' % rt['rmode_push'])
    rt['rmode_push'] = {'state': 'sending', 'at': int(time.time()) - 900, 'beat': time.time() - 5, 'sent': 4096}
    check(d._esp_rmode_pushing(rt), 'one moving a moment ago is still sending')
    rt['rmode_push'] = {'state': 'finishing', 'at': int(time.time())}
    check(d._esp_rmode_pushing(rt), 'finishing just now')
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('review5670_radio_send: %s' % ('all passed' if not bad else '%d failed' % len(bad)))
os._exit(1 if bad else 0)
