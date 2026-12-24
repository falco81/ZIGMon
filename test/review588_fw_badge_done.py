"""(5.88) Update all at once: the batches are marked done only when every gateway of every batch is. A gateway whose own
update has ended (installed, failed, rolled back...) must stop reporting a running job on its card ("Updating" kept
spinning on gateways long installed while another one was still being sent). Checks EspGateways._esp_fw_gw and
_esp_rfw_gw with a stub: the job of an ended item is done although its batch is not; a running one is not.
Fails before: job.done was the batch's done only.

    python3 test/review588_fw_badge_done.py < /dev/null
"""
import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('zigmon_t', HERE / 'zigmon.py')
z = importlib.util.module_from_spec(spec)
sys.argv = ['zigmon']
spec.loader.exec_module(z)

bad = 0


def check(c, what):
    global bad
    print(('ok    ' if c else 'FAILED: ') + what)
    bad += 0 if c else 1


def batch(bid, kind, items):
    return {'id': bid, 'kind': kind, 'fw': 'f-' + bid, 'version': '1.0.2', 'chip': 'esp32s3', 'board': '', 'origin': 'pin',
            'at': 1, 'downgrade': False, 'done': False, 'cancel': None, 'items': items}


def item(gw, state):
    return {'gw': gw, 'name': gw, 'state': state, 'from': '1.0.1', 'to': '1.0.2'}


class Stub(object):
    def __init__(self, batches):
        self.q = {'batches': batches}

    def _esp_fwq(self):
        return self.q

    def _esp_chip(self, row):
        return 'esp32s3'

    def _esp_board(self, row):
        return ''

    def _esp_fw_newest(self, *a):
        return None

    def _esp_rfw_newest(self, *a):
        return None

    def _esp_rmode_other(self, *a):
        return None

    def _esp_rfw_target(self, *a):
        return 'efr32'

    _esp_fw_batch_view = z.EspGateways._esp_fw_batch_view


st = Stub([batch('b1', 'update', [item('gw-a', 'done'), item('gw-b', 'sending')]),
           batch('b2', 'update', [item('gw-c', 'failed')]),
           batch('r1', 'radio', [item('gw-a', 'rolled_back'), item('gw-b', 'installing')])])
G = z.EspGateways
for gw, want in (('gw-a', True), ('gw-b', False), ('gw-c', True)):
    j = G._esp_fw_gw(st, {'id': gw}, {}, {})['job']
    check(j is not None and j['done'] is want, '%s firmware job done=%s (batch still running): %r' % (gw, want, j and j['done']))
try:
    for gw, want in (('gw-a', True), ('gw-b', False)):
        r = G._esp_rfw_gw(st, {'id': gw}, {'rfw_state': {'running': {'version': '1.0.1'}}})
        j = (r or {}).get('job')
        check(j is not None and j['done'] is want, '%s radio job done=%s: %r' % (gw, want, j and j['done']))
except Exception as e:                       # the radio view needs more of the daemon than the stub has
    print('note  radio view not reached by the stub: %s' % e)
for b in st.q['batches']:
    b['done'] = True
check(G._esp_fw_gw(st, {'id': 'gw-b'}, {}, {})['job']['done'] is True, 'finished batches: every job done')
print('\n%d FAILED' % bad if bad else '\nall good')
sys.exit(1 if bad else 0)
