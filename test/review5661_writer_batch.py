#!/usr/bin/env python3
"""5.66.1: the database writer lands its queued writes together - less written to the disk, nothing lost.

A house of 80 devices wrote ~76 kB/s for ~4 readings a second: every reading, every device's row of the latest
readings, every meta key was a transaction of its own, the same pages written to the log again and again. Now:

  * the writes of a moment land in one transaction; every row is there, in order (a later reading of the same
    series wins, as it did);
  * a device's latest-readings row and a meta key written many times in that moment are written once - the
    newest; a meta key deleted after it is written stays deleted, written after it is deleted stays written;
  * far fewer pages go to the write-ahead log for the same readings (what the disk wears by);
  * one write that fails is the only one lost: the rest of its batch lands, the trouble is said, and it is over
    when a write lands again;
  * flush() (a backup, a VACUUM, a restore) does not wait out the gathering, and returns only once the batch is
    committed - another connection sees every row;
  * a write still lands on its own when the writer finds a transaction already open.

Fails on 5.66.0. Every name here is made up.

    python3 test/review5661_writer_batch.py
"""
import os
import shutil
import sqlite3
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-writer-'))
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                                # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
zigmon.CONFIG.update({'sample_interval': 0, 'sample_anchor_s': 0})
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)
    return ok


def frames(st):
    """Pages in the write-ahead log since the last checkpoint (no checkpoint runs in between)."""
    with st.lock:
        r = st.db.execute('PRAGMA wal_checkpoint(PASSIVE)').fetchone()
    return r[1]


def wal_pages_for(st, n_readings):
    with st.lock:
        st.db.execute('PRAGMA wal_checkpoint(TRUNCATE)')
    t0 = int(time.time()) - 100000
    for i in range(n_readings):
        st.store_sample('0x%04x' % (i % 40), t0 + i, {'temperature': 20 + i % 7 * 0.1, 'humidity': 40 + i % 5})
        st.store_snapshot('0x%04x' % (i % 40), t0 + i, {'temperature': 20 + i % 7 * 0.1, 'linkquality': i % 255})
        # readings come in over a moment, not all at once
        if i % 25 == 24:
            time.sleep(0.05)
    st.flush(30)
    return frames(st)


try:
    st = zigmon.Storage(str(W / 'h.db'))
    with st.lock:
        st.db.execute('PRAGMA wal_autocheckpoint=0')
    check(hasattr(st, 'WRITER_GATHER_S') and hasattr(st, '_writer_take'), 'the writer gathers its writes')

    print('every reading lands, in order')
    n = wal_pages_for(st, 600)
    with st.lock:
        rows = st.db.execute('SELECT count(*) FROM samples').fetchone()[0]
        snap = st.db.execute("SELECT payload FROM snapshots WHERE device='0x0027'").fetchone()[0]
    check(rows == 1200, 'every reading written: %d' % rows)
    check('"linkquality": %d' % (599 % 255) in snap, 'the latest-readings row is the newest: %s' % snap[:80])
    other = sqlite3.connect(str(W / 'h.db'))
    check(other.execute('SELECT count(*) FROM samples').fetchone()[0] == 1200, 'another connection sees them after flush()')
    other.close()

    print('what it costs the disk')
    print('      %d pages to the write-ahead log for 600 readings and 600 latest-readings rows' % n)
    check(n < 400, 'far fewer pages than one transaction each (5.66.0 wrote well over 1500 here): %d' % n)

    print('a meta key written many times in a moment: once, the newest; a delete after it stays')
    writes = []
    st.db.set_trace_callback(lambda q: writes.append(q) if 'INTO meta' in q and 'made-up-key' in q else None)
    for i in range(50):
        st.set_meta('made-up-key', '{"n": %d}' % i, deferred=True)
    st.flush(10)
    st.db.set_trace_callback(None)
    with st.lock:
        v = st.db.execute("SELECT value FROM meta WHERE key='made-up-key'").fetchone()[0]
    check(v == '{"n": 49}', 'the newest: %s' % v)
    check(len(writes) <= 3, 'written %d time(s), not 50' % len(writes))
    st.set_meta('gone-key', 'x', deferred=True)
    st._defer(st._delete_meta, 'gone-key')
    st.flush(10)
    with st.lock:
        check(st.db.execute("SELECT count(*) FROM meta WHERE key='gone-key'").fetchone()[0] == 0, 'deleted after written: gone')
    st._defer(st._delete_meta, 'back-key')
    st.set_meta('back-key', 'y', deferred=True)
    st.flush(10)
    with st.lock:
        check(st.db.execute("SELECT value FROM meta WHERE key='back-key'").fetchone()[0] == 'y', 'written after deleted: there')

    print('one write fails: only it is lost')

    def boom():
        raise sqlite3.OperationalError('made-up failure')
    t0 = int(time.time())
    st.store_sample('0xaaaa', t0, {'v': 1})
    st._defer(boom)
    st.store_sample('0xaaaa', t0 + 1, {'v': 2})
    st.flush(10)
    with st.lock:
        got = st.db.execute("SELECT count(*) FROM samples WHERE device='0xaaaa'").fetchone()[0]
    check(got == 2, 'the writes around it landed: %d' % got)
    check(st.write_trouble and st.write_trouble.get('lost') == 1 and 'made-up failure' in st.write_trouble.get('error', ''),
          'the trouble is said: %r' % st.write_trouble)
    st.store_sample('0xaaaa', t0 + 2, {'v': 3})
    st.flush(10)
    check(st.write_trouble is None, 'over once a write lands again')

    print('flush() does not wait out the gathering')
    st.store_sample('0xbbbb', t0, {'v': 1})
    a = time.time()
    st.flush(10)
    took = time.time() - a
    check(took < 0.5, 'flush took %.2f s' % took)
    with st.lock:
        check(st.db.execute("SELECT count(*) FROM samples WHERE device='0xbbbb'").fetchone()[0] == 1, 'and it landed')

    print('an event is in the table at once, a reading still waiting beside it (the log page, the guard read it back)')
    st.store_sample('0xcccc', t0, {'v': 1})           # the writer now gathers...
    time.sleep(0.05)
    st.add_event('review5661-check', 'read back at once')
    seen_at = None
    a = time.time()
    while time.time() - a < 2:
        if any(e.get('kind') == 'review5661-check' for e in st.events(limit=20)):
            seen_at = time.time() - a
            break
        time.sleep(0.01)
    check(seen_at is not None and seen_at < 0.3,
          'the event read back within 0.3 s (5.66.1 before the fix: a second later): %r' % seen_at)
    st.flush(10)

    print('a chart and an energy count see the reading just taken (what is gathering is written first)')
    tn = int(time.time())
    st.store_sample('0xdddd', tn - 5, {'power': 11, 'energy': 100})
    st.flush(10)
    st.store_sample('0xdddd', tn, {'power': 42, 'energy': 130})
    a = time.time()
    h = st.history('0xdddd', ['power'], 3600, 100)
    took = time.time() - a
    check(h and h[-1].get('power') == 42, 'the history holds the reading at once: %r' % (h[-1:] if h else h))
    check(took < 0.5, 'and asked it quickly: %.2f s' % took)
    st.store_sample('0xdddd', tn + 1, {'energy': 150})
    check(st.counter_delta('0xdddd', 'energy', tn - 10, tn + 10) == 50,
          'the energy count holds it at once: %r' % st.counter_delta('0xdddd', 'energy', tn - 10, tn + 10))

    print('a reader never waits long behind the writer, even in a burst')
    import threading
    waits, stop = [], threading.Event()

    def reader():
        while not stop.is_set():
            a = time.monotonic()
            with st.lock:
                st.db.execute('SELECT 1').fetchone()
            waits.append(time.monotonic() - a)
            time.sleep(0.001)
    th = threading.Thread(target=reader, daemon=True)
    th.start()
    t1 = int(time.time()) - 50000
    for i in range(4000):
        st.store_sample('0x%04x' % (i % 80), t1 + i, {'power': i % 300, 'voltage': 230 + i % 3})
        st.store_snapshot('0x%04x' % (i % 80), t1 + i, {'power': i % 300})
    st.flush(60)
    stop.set()
    th.join(5)
    waits.sort()
    worst = waits[-1] if waits else 9
    p99 = waits[int(len(waits) * 0.99)] if waits else 9
    print('      %d reads during 8000 writes: 99 %% within %.1f ms, the worst %.1f ms' % (len(waits), p99 * 1000, worst * 1000))
    check(st.WRITER_HOLD_S <= 0.01, 'the writer holds the lock a few ms at a time: %r' % st.WRITER_HOLD_S)
    check(p99 < 0.03, 'a reader waits little behind the writer: 99 %% within %.1f ms' % (p99 * 1000))

    print('a transaction already open: the writes land on their own')
    with st.lock:
        st.db.execute('BEGIN')
        st._writer_run([(st._write_meta, ('open-key', 'z'))])
        check(st.db.in_transaction, 'the transaction someone else opened is left to them')
        st.db.execute('COMMIT')
        check(st.db.execute("SELECT value FROM meta WHERE key='open-key'").fetchone()[0] == 'z', 'written')
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('%d failed' % len(bad) if bad else 'all passed')
os._exit(1 if bad else 0)
