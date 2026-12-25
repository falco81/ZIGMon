#!/usr/bin/env python3
"""(5.89) The search words of every list, the same in the page and in the daemon.

  * the page's core (qsParse/qsCompile/qsWords, from between web/index.php's "qsearch core" lines, run by
    test/qsearch_core.js on made-up rows): a word anywhere, AND, OR and |, brackets, -word and NOT, a group
    not, field:value and field:a,b, a field's other name, * in a word and in a field, a subnet, "quoted
    words", a field the list has not (a word, as a MAC with its colons), and whatever cannot be read never
    throws and never empties a list for nothing; quick enough to redraw a list of 2 000 as it is typed;
  * phrase (a list that always took what was typed as one piece of text): plain words still are, and the
    words of the syntax are read as everywhere else - on the page and in the daemon alike;
  * the daemon's qs_sql, over the same rows in SQLite: the same queries find the same rows (Events, the
    presses, the story of the blocked addresses and the requests at the server in front are searched there);
  * Storage.events / events_count / block_events / tap_log / proxy_requests_list take the words: a OR b,
    -word, field:value - and a plain word as before.

    python3 test/qsearch_core.py < /dev/null

Every name and address is made up.
"""
import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


got = subprocess.run(['node', str(HERE / 'test' / 'qsearch_core.js'), str(HERE / 'web' / 'index.php')],
                     capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
try:
    res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
except ValueError:
    res = {'bad': ['the page half: ' + (got.stdout + got.stderr)[-1500:]]}
for b in res.get('bad') or []:
    check(False, 'page: ' + b)
for s in res.get('said') or []:
    print('     ' + s)
check(res.get('checked', 0) > 100 and not res.get('bad'), 'the page core: %d checks' % res.get('checked', 0))

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

# ---- the same rows, the same answers --------------------------------------------------------------------------
ROWS = [(1, 'Kitchen sensor', 'Kitchen', 'temperature', '10.1.2.3'), (2, 'Hall door', 'Hall', 'door', '10.1.9.9'),
        (3, 'Garage door', 'Garage', 'door', '10.2.0.5'), (4, 'Living room lamp', 'Living room', 'light', '192.168.7.20'),
        (5, 'Bedroom motion', 'Bedroom', 'motion', ''), (6, 'Hall motion', 'Hall', 'motion', '10.1.200.1')]
db = sqlite3.connect(':memory:')
db.execute('CREATE TABLE t (id INTEGER, name TEXT, room TEXT, kind TEXT, ip TEXT)')
db.executemany('INSERT INTO t VALUES (?,?,?,?,?)', ROWS)
F = {k: ["%s LIKE ? ESCAPE '\\'" % k] for k in ('name', 'room', 'kind', 'ip')}
ANY = [F[k][0] for k in ('name', 'room', 'kind', 'ip')]


def found(q):
    cond, args = zigmon.qs_sql(q, F, ANY)
    sql = 'SELECT id FROM t' + (' WHERE ' + cond if cond else '') + ' ORDER BY id'
    return ','.join(str(r[0]) for r in db.execute(sql, args))


for q, page in sorted((res.get('parity') or {}).items()):
    check(found(q) == page, 'the daemon reads %r as the page does: %s / %s' % (q, found(q), page))
check(len(res.get('parity') or {}) >= 20, 'the page gave its answers to compare')
for q, page in sorted((res.get('phrase') or {}).items()):
    cond, args = zigmon.qs_sql(q, F, ANY, phrase=True)
    got = ','.join(str(r[0]) for r in db.execute('SELECT id FROM t' + (' WHERE ' + cond if cond else '') + ' ORDER BY id', args))
    check(got == page, 'phrase: the daemon reads %r as the page does: %s / %s' % (q, got, page))
for q in ['(', ')', 'OR', '-', '-(', '"', 'room:', '::', 'a:b:c', '*', '\\', '%', '_', "'", "'; DROP TABLE t; --",
          'x' * 5000, ' '.join(['w%d' % i for i in range(200)]), '(' * 300 + 'door']:
    try:
        found(q)
        check(True, 'the daemon takes %r' % q[:40])
    except Exception as e:                                  # noqa: BLE001
        check(False, 'the daemon took %r: %s' % (q[:40], e))
check(db.execute('SELECT COUNT(*) FROM t').fetchone()[0] == 6, 'nothing in the table was touched')
cond, args = zigmon.qs_sql(' '.join('w%d' % i for i in range(200)), F, ANY)
check(cond.count('LIKE') <= 16 * 4, 'at most sixteen words are asked: %d LIKEs' % cond.count('LIKE'))

# ---- the lists the daemon searches -------------------------------------------------------------------------------
W = Path(tempfile.mkdtemp(prefix='zigmon-qscore-'))
zigmon.log = lambda *a, **k: None
zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'state_dir': str(W), 'log_file': ''})
st = zigmon.Storage(str(W / 'z.db'))
now = int(time.time())
for i, (kind, level, detail) in enumerate([('rule', 'info', 'Hall light turned on'), ('rule', 'warn', 'Hall light stuck'),
                                           ('plug', 'info', 'Kettle turned off'), ('alert', 'crit', 'Garage door open'),
                                           ('scene', 'info', 'Evening scene ran')]):
    st._write_event(kind, detail, level, None, now - 100 + i)


def ev(q):
    return sorted(r['detail'] for r in st.events(100, text=q))


check(ev('hall') == ['Hall light stuck', 'Hall light turned on'], 'events: a word as before: %s' % ev('hall'))
check(ev('hall turned') == ['Hall light turned on'], 'events: two words, both')
check(ev('kettle OR garage') == ['Garage door open', 'Kettle turned off'], 'events: OR: %s' % ev('kettle OR garage'))
check(ev('-kind:rule -kind:alert') == ['Evening scene ran', 'Kettle turned off'], 'events: not a kind: %s' % ev('-kind:rule -kind:alert'))
check(ev('level:warn,crit') == ['Garage door open', 'Hall light stuck'], 'events: any of the levels')
check(ev('level:info -hall') == ['Evening scene ran', 'Kettle turned off'], 'events: an unset level is info')
check(st.events_count('kettle OR garage') == 2 and st.events_count('-(hall)') == 3, 'events: counted the same way')
check(ev('100%') == [] and ev('_') == [], 'events: % and _ are themselves, not patterns')
for i, (ip, what, why) in enumerate([('203.0.113.7', 'blocked', 'a wrong secret'), ('203.0.113.8', 'blocked', 'too many tries'),
                                     ('198.51.100.4', 'unblocked', 'by hand')]):
    st._write_block_event(now + i, ip, what, why, 1, '')
rows, matched, total = st.block_events(50, 'address:203.0.113.* -why:secret')
check([r['ip'] for r in rows] == ['203.0.113.8'] and matched == 1 and total == 3, 'the story: %r' % [r['ip'] for r in rows])
rows, matched, total = st.block_events(50, 'secret OR hand')
check(sorted(r['ip'] for r in rows) == ['198.51.100.4', '203.0.113.7'], 'the story: OR')
rows, matched, total = st.block_events(50, '203.0.113')
check(matched == 2, 'the story: a plain word as before')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
