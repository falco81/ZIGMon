#!/usr/bin/env python3
"""5.66.1: the upgrade does not stop at a moment's trouble of the disk.

The dashboard's upgrade to 5.66.0 stopped at its first step: the backup of the whole installation failed once (the
disk refused a single write) and nothing was tried again; what the page said was a slice of a traceback. Now
deploy/zigmon_upgrade.py's before_backup

  * tries the backup again after a pause, and goes on as soon as one works (said: "at try 2");
  * refuses - nothing changed - only when every try failed, with the error itself (the traceback's last line),
    and where to look when it was the disk;
  * says nothing new when the first try works.

Fails on 5.66.0. Every name here is made up.

    python3 test/review5661_upgrade_backup_retry.py
"""
import importlib.util
import os
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-upbackup-'))
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)
    return ok


spec = importlib.util.spec_from_file_location('zigmon_upgrade_t', HERE / 'deploy' / 'zigmon_upgrade.py')
up = importlib.util.module_from_spec(spec)
spec.loader.exec_module(up)
TRACE = '''Traceback (most recent call last):
  File "/usr/local/lib/zigmon/zigmon_root.py", line 7498, in <module>
    sys.exit(main(sys.argv[1:]))
  File "/usr/local/lib/zigmon/zigmon_root.py", line 2294, in full_make
    src.backup(dst)
sqlite3.OperationalError: disk I/O error'''

try:
    up.LIB_DIR = str(W)
    helper = W / 'zigmon_root.py'
    count = W / 'count'

    def make_helper(fail_first):
        """A stand-in for root's helper: fails its first `fail_first` runs with the traceback, then makes the backup."""
        helper.write_text('''import sys, os
c = %r
n = int(open(c).read()) if os.path.exists(c) else 0
open(c, 'w').write(str(n + 1))
if n < %d:
    sys.stderr.write(%r)
    sys.exit(1)
print('/var/backups/zigmon/zigmon-full-made-up.tar.gz (67 MB): database, configuration')
''' % (str(count), fail_first, TRACE))
        if count.exists():
            count.unlink()

    print('the disk refuses once: tried again, and the upgrade goes on')
    make_helper(1)
    said = []
    up.before_backup('9.9.9', said.append, tries=3, pause=0)
    check(int(count.read_text()) == 2, 'two runs of the helper: %s' % count.read_text())
    check(any('trying again' in s and 'disk I/O error' in s for s in said), 'the first failure said, briefly: %r' % said)
    check(any('at try 2' in s for s in said), 'the backup made at the second try: %r' % said)

    print('every try fails: refused, the error itself and where to look')
    make_helper(9)
    said = []
    try:
        up.before_backup('9.9.9', said.append, tries=3, pause=0)
        check(False, 'it went on without a backup')
    except up.Refused as e:
        m = str(e)
        check(m.startswith('the backup before the upgrade failed 3 times, so nothing was changed: disk I/O error'),
              'the words: %r' % m)
        check('Traceback' not in m and 'line 7498' not in m, 'no slice of a traceback: %r' % m)
        check('journalctl -k' in m and 'df -h' in m, 'where to look: %r' % m)
    check(int(count.read_text()) == 3, 'three tries: %s' % count.read_text())

    print('the first try works: as before')
    make_helper(0)
    said = []
    up.before_backup('9.9.9', said.append, tries=3, pause=0)
    check(said == ['a backup of the whole installation first: /var/backups/zigmon/zigmon-full-made-up.tar.gz (67 MB): database, configuration'],
          'one line, as before: %r' % said)
    check(up.BACKUP_TRIES >= 3 and up.BACKUP_PAUSE_S >= 10, 'tried 3 times, a real pause between: %r %r' % (up.BACKUP_TRIES, up.BACKUP_PAUSE_S))
    check(up.backup_words('Refused: no room') == 'no room' or up.backup_words('no room') == 'no room', 'a plain line stays a line')
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
