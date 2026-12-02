#!/usr/bin/env python3
"""5.66.1: the backup before an upgrade copies the database even when SQLite's own backup says "disk I/O error".

The dashboard's upgrade to 5.66.0 stopped at the backup of the whole installation: SQLite's read-only backup of the
live database said "disk I/O error" once, and nothing went on. Root's helper (deploy/zigmon_root.py) now

  * copies the live database - a writer holding it open, rows still only in its write-ahead log - as before;
  * tries SQLite's own backup again after a pause, then a plain copy of the file and its log in a folder of its
    own, opened there and checked (quick_check) - every row there, the log's too;
  * refuses, saying what each attempt said and where to look, when even the plain copy is not sound;
  * puts its working copy where there is room for it (the backups' folder, /var/tmp, /tmp - not a full RAM disk),
    and says the room each has when none has it;
  * full_make goes through both.

Fails on 5.66.0 (none of it is there). Every name here is made up.

    python3 test/review5661_backup_io.py
"""
import importlib.util
import os
import shutil
import sqlite3
import sys
import tempfile
import types
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-backupio-'))
os.environ['ZIGMON_FULL_DIR'] = str(W / 'full')
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)
    return ok


spec = importlib.util.spec_from_file_location('zigmon_root_t', HERE / 'deploy' / 'zigmon_root.py')
zr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(zr)

try:
    print('a live database, rows still in its write-ahead log')
    live = str(W / 'history.db')
    w = sqlite3.connect(live)
    w.execute('PRAGMA journal_mode=WAL')
    w.execute('PRAGMA wal_autocheckpoint=0')
    w.execute('CREATE TABLE readings (id INTEGER PRIMARY KEY, v TEXT)')
    w.executemany('INSERT INTO readings (v) VALUES (?)', [('made up %d' % i,) for i in range(5000)])
    w.commit()
    check(os.path.getsize(live + '-wal') > 0, 'the rows are in the log, not yet in the file')

    def rows(p):
        c = sqlite3.connect(p)
        try:
            return c.execute('SELECT count(*) FROM readings').fetchone()[0]
        finally:
            c.close()

    check(hasattr(zr, 'db_snapshot'), 'root\'s helper has db_snapshot')
    dest = str(W / 'copy1.db')
    how = zr.db_snapshot(live, dest, pause=0)
    check(rows(dest) == 5000 and how == 'SQLite backup', 'SQLite\'s own backup, as before: %r' % how)

    print('SQLite\'s own backup says "disk I/O error" every time: a plain copy, checked')
    real = sqlite3.connect
    calls = {'ro': 0}

    def flaky(target, *a, **k):
        if 'mode=ro' in str(target):
            calls['ro'] += 1
            raise sqlite3.OperationalError('disk I/O error')
        return real(target, *a, **k)
    zr_sqlite = types.SimpleNamespace(**{n: getattr(sqlite3, n) for n in dir(sqlite3) if not n.startswith('__')})
    zr_sqlite.connect = flaky
    sys.modules['sqlite3'] = zr_sqlite
    try:
        dest = str(W / 'copy2.db')
        how = zr.db_snapshot(live, dest, pause=0)
    finally:
        sys.modules['sqlite3'] = sqlite3
    check(calls['ro'] == 3, 'tried three times first: %d' % calls['ro'])
    check(how.startswith('a plain copy, checked') and 'disk I/O error' in how, 'said how: %r' % how)
    check(rows(dest) == 5000, 'every row, the log\'s too: %d' % rows(dest))
    check(not os.path.exists(dest + '.plain'), 'its folder is gone')
    check(rows(live) == 5000 and os.path.getsize(live + '-wal') > 0, 'the live database untouched, its log still there')

    print('once, then it works: SQLite\'s backup at the second try')
    calls['ro'] = 0

    def once(target, *a, **k):
        if 'mode=ro' in str(target) and calls['ro'] == 0:
            calls['ro'] += 1
            raise sqlite3.OperationalError('disk I/O error')
        return real(target, *a, **k)
    zr_sqlite.connect = once
    sys.modules['sqlite3'] = zr_sqlite
    try:
        how = zr.db_snapshot(live, str(W / 'copy3.db'), pause=0)
    finally:
        sys.modules['sqlite3'] = sqlite3
    check(how == 'SQLite backup (at try 2)' and rows(str(W / 'copy3.db')) == 5000, 'at the second try: %r' % how)

    print('not even a plain copy is sound: refused, saying why and where to look')
    broken = str(W / 'broken.db')
    with open(broken, 'wb') as f:
        f.write(b'SQLite format 3\x00' + os.urandom(8192))
    zr_sqlite.connect = flaky
    sys.modules['sqlite3'] = zr_sqlite
    try:
        try:
            zr.db_snapshot(broken, str(W / 'copy4.db'), pause=0)
            check(False, 'a broken database was taken')
        except zr.Refused as e:
            m = str(e)
            check('disk I/O error' in m and '3 times' in m and 'df -h' in m, 'the words: %r' % m)
    finally:
        sys.modules['sqlite3'] = sqlite3

    print('the working copy where there is room')
    os.makedirs(zr.FULL_DIR, exist_ok=True)
    real_du = shutil.disk_usage
    room = {zr.FULL_DIR: 10 << 20, '/var/tmp': 900 << 20}
    shutil.disk_usage = lambda d: types.SimpleNamespace(free=room.get(d, 1 << 20), total=0, used=0)
    try:
        check(zr.work_room(500 << 20) == '/var/tmp', 'the backups\' folder is full: /var/tmp')
        room[zr.FULL_DIR] = 2 << 30
        check(zr.work_room(500 << 20) == zr.FULL_DIR, 'the backups\' folder first')
        room.clear()
        try:
            zr.work_room(500 << 20)
            check(False, 'no room anywhere, and nothing said')
        except zr.Refused as e:
            check('501 MB' in str(e) and '/var/tmp 1 MB' in str(e), 'says the room each has: %r' % str(e))
    finally:
        shutil.disk_usage = real_du
    check(zr.db_bytes(live) == os.path.getsize(live) + os.path.getsize(live + '-wal'), 'the database and its log counted')

    print('full_make goes through both')
    src = (HERE / 'deploy' / 'zigmon_root.py').read_text()
    body = src[src.index('def full_make('):src.index('def ', src.index('def full_make(') + 10)]
    check('db_snapshot(live_db, db_copy)' in body and 'work_room(' in body and 'src.backup(dst)' not in body,
          'full_make copies the database through db_snapshot, its work where there is room')
    w.close()
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
