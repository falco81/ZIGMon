#!/usr/bin/env python3
"""The audio actions record:N and stop-record of a rule, a button or a schedule ("record until the PIR clears"):

  * record:N on audio:* (or on a list) records on every gateway: one that does not answer (offline, its microphone
    refused) is said in the events and the others still record - the first failure ended the whole loop;
  * stop-record ends the recording; while somebody listens to that gateway live, only the recording is closed (kept as a
    recording of its own) and the listening goes on - it stopped the whole capture, the listener's sound with it;
  * stop-record with nobody listening still stops the gateway's capture.

    python3 test/review5964_audio_stop_record.py

Fails before the fix.
"""
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


A = zigmon.AudioMixin
ROWS = [{'id': 'aaaaaaaaaaa1', 'name': 'Hall'}, {'id': 'aaaaaaaaaaa2', 'name': 'Garage'}, {'id': 'aaaaaaaaaaa3', 'name': 'Attic'}]


class Store(object):
    def __init__(self):
        self.ev = []

    def add_event(self, kind, text, level='info', *a):
        self.ev.append((kind, text, level))


class Fake(object):
    audio_fire = A.audio_fire
    _aud_row = A._aud_row
    audio_capture_stop = A.audio_capture_stop
    _aud_cap_end = A._aud_cap_end
    _aud_stop_record = getattr(A, '_aud_stop_record', None)

    def __init__(self, offline=()):
        self.st = {'lock': threading.RLock(), 'cond': threading.Condition(), 'caps': {}}
        self.offline = set(offline)
        self.calls, self.captures, self.closed = [], [], []
        self.store = Store()

    def audio_enabled(self):
        return True

    def audio_rows(self):
        return [dict(r) for r in ROWS]

    def _aud(self):
        return self.st

    def _aud_call(self, row, method, path, obj=None, timeout=None):
        self.calls.append((row['id'], path))
        if row['id'] in self.offline:
            raise zigmon.EspError('net', 'no answer within 10 s')
        return 200, {'ok': True}

    def audio_capture(self, gwid, seconds, **kw):
        self._aud_row(gwid)                              # as the real one: a gateway without audio is refused
        if gwid in self.offline:
            raise zigmon.EspError('net', 'no answer within 10 s')
        self.captures.append((gwid, seconds))
        return {'id': 'r-000000000001'}

    def _aud_rec_close(self, cap, keep=True):
        self.closed.append(dict(cap))
        cap['fh'] = None
        return {'id': cap['id']} if keep else None


# record:N on every gateway, the first offline
f = Fake(offline={'aaaaaaaaaaa1'})
f.audio_fire('*', 'record:3600', 'rule: PIR hall')
check(sorted(g for g, _s in f.captures) == ['aaaaaaaaaaa2', 'aaaaaaaaaaa3'],
      'record on audio:*: the gateways after an offline one still record: %r' % f.captures)
check(any('no answer' in t for _k, t, _l in f.store.ev), 'the offline one is said in the events: %r' % f.store.ev)
f = Fake()
f.audio_fire('zzzzzzzzzzzz,aaaaaaaaaaa2', 'record:30', 'button: Rec')
check([g for g, _s in f.captures] == ['aaaaaaaaaaa2'], 'record on a list: a gateway without audio does not stop the rest: %r' % f.captures)

# stop-record while somebody listens live: the recording closed on its own, the capture goes on
f = Fake()
now = time.time()
cap = {'id': 'r-aaaaaaaaaaaa', 'gw': 'aaaaaaaaaaa2', 'gw_name': 'Garage', 'ended': False, 'live': True, 'listen_at': now,
       'record': True, 'fh': object(), 'path': Path('/nonexistent/r-aaaaaaaaaaaa.wav.part'), 'rec_bytes': 32000, 'at': now}
f.st['caps'][cap['id']] = cap
f.audio_fire('aaaaaaaaaaa2', 'stop-record', 'rule: PIR clear')
check(not cap['ended'] and cap['id'] in f.st['caps'], 'stop-record while listened to: the capture goes on: %r' % {
    k: cap[k] for k in ('ended', 'record')})
check(('aaaaaaaaaaa2', '/m/audio/capture/stop') not in f.calls and 'capture/stop' not in [p for _g, p in f.calls],
      'stop-record while listened to: the gateway is not told to stop: %r' % f.calls)
check(cap['record'] is False and cap.get('fh') is None, 'stop-record: the capture records no more')
check(len(f.closed) == 1 and f.closed[0]['id'] != cap['id'] and f.closed[0]['id'].startswith('r-')
      and f.closed[0].get('rec_bytes') == 32000, 'the recording so far kept as one of its own: %r' % [c.get('id') for c in f.closed])

# stop-record with nobody listening: the capture stopped, on the gateway too
f = Fake()
cap = {'id': 'r-bbbbbbbbbbbb', 'gw': 'aaaaaaaaaaa2', 'gw_name': 'Garage', 'ended': False, 'live': False, 'listen_at': now,
       'record': True, 'fh': object(), 'path': Path('/nonexistent/x'), 'rec_bytes': 10, 'at': now}
f.st['caps'][cap['id']] = cap
f.audio_fire('aaaaaaaaaaa2', 'stop-record', 'rule: PIR clear')
check(cap['ended'] and ('aaaaaaaaaaa2', 'capture/stop') in f.calls, 'stop-record, nobody listening: the capture stopped: %r' % f.calls)
# a recording onto the card (nothing here): the gateway is told
f = Fake()
f.audio_fire('*', 'stop-record', 'rule: PIR clear')
check(sorted(g for g, p in f.calls if p == 'capture/stop') == [r['id'] for r in ROWS], 'stop-record on audio:*: every gateway told: %r' % f.calls)

print('review5964 audio record / stop-record: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
