"""(5.67) The desktop app's key and Stream Deck's token rotated, and the app told at once of a change to what it may do.

  * off as it comes: hello says {"every_days": 0, "due": false}; set to 30 days (an administrator's, PIN-locked
    road), a key older than that is due; "change it now" makes it due whatever its age;
  * the new key is made by the computer and comes in X-Zigmon-Notifier-Next / X-Zigmon-Deck-Next, never in a body:
    only its hash is kept; until the new one is used the old one goes on working (a computer that was off for long
    carries on), the first use of the new one makes it the key, and the old one works 14 days more - its use shown on
    the row and said once as a security event; after that it is refused;
  * the old key cannot make a new one (409); a malformed new key is 400; one already known is 409;
  * a write that read the rows before a rotation (the last use, an edit of the key, a deck seen) does not put the old
    secret back;
  * the wait carries the mark of the key's permissions; an app waiting with the old mark is answered within a second or
    two of a change, with no events and the new mark - a change in ZIGMon reaches the app at once;
  * Stream Deck: the same through /api/deck/rotate; its boot changes when a rotation is due for a plugin that can make
    one, so a waiting plugin hears it at once; revoked, every token it had is refused as revoked;
  * no secret in the log, the events or the meta.

    python3 test/review5670_keyrot.py < /dev/null

Ports 20570-20571. Every secret here is made up.
"""
import hashlib
import json
import os
import secrets
import shutil
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-keyrot-'))
API_PORT = 20570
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
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 1, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, key=None, deck=None, headers=None, client='192.168.40.10', timeout=60):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': client}
    if session:
        h['X-Zigmon-Session'] = session
    if key is not None:
        h['X-Zigmon-Notifier'] = key
    if deck is not None:
        h['X-Zigmon-Deck'], h['X-Zigmon-Deck-Install'] = deck
    h.update(headers or {})
    if body is not None and session:
        body = dict(body, session=session)
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def new_key(prefix):
    return prefix + secrets.token_urlsafe(30)


SECRETS = []
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    call('/api/notifier/keys', {'action': 'enable'}, session=S)
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC', 'devices': []}, session=S)
    KEY, KID = out.get('key') or '', out.get('id')
    SECRETS.append(KEY)
    check(code == 200 and KEY.startswith('zmn_'), 'the key made: %s %r' % (code, out))

    print('off as it comes')
    code, out = call('/api/notifier/hello', key=KEY)
    check(code == 200 and out.get('rotate') == {'every_days': 0, 'due': False}, 'hello: %r' % out.get('rotate'))
    check(isinstance(out.get('perms'), str) and len(out['perms']) == 16, 'hello carries the mark: %r' % out.get('perms'))
    code, out = call('/api/notifier/keys', session=S)
    check(out.get('rotation', {}).get('every_days') == 0 and out['rotation'].get('choices') == [0, 30, 90, 180, 365],
          'the settings: %r' % out.get('rotation'))
    rot = out['keys'][0].get('rotation') or {}
    check(rot.get('can') is False and rot.get('due') is False and rot.get('count') == 0, 'the row: %r' % rot)

    print('an operator may not set it; the administrator sets 30 days')
    code, out = call('/api/notifier/keys', {'action': 'rotation', 'every_days': 30}, session=SO)
    check(code == 403, 'an operator: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', {'action': 'rotation', 'every_days': 31}, session=S)
    check(code == 400, 'a choice not offered: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', {'action': 'rotation', 'every_days': 30}, session=S)
    check(code == 200 and d.keyrot_days('notifier') == 30, 'set: %s %r' % (code, out))
    code, out = call('/api/notifier/hello', key=KEY, headers={'X-Zigmon-Rotate': '1'})
    check(out.get('rotate') == {'every_days': 30, 'due': False}, 'a new key is not due yet: %r' % out.get('rotate'))
    check(d.notifier_key_by_id(KID).get('rot_can') is True, 'the app said it can')

    print('older than that: due; the app waiting hears it at once')
    MARK = out.get('perms')
    got = {}

    def waiter():
        a = time.time()
        got['answer'] = call('/api/notifier/wait?after=%d&boot=%s&perms=%s' % (out['seq'], out['boot'], MARK), key=KEY)
        got['took'] = time.time() - a
    th = threading.Thread(target=waiter)
    th.start()
    time.sleep(0.5)
    rows = d.notifier_keys()
    rows[0]['created'] = time.time() - 31 * 86400
    d._ntf_put(rows)
    with d._ntf_cond:
        d._ntf_cond.notify_all()
    th.join(30)
    code, ans = got.get('answer') or (0, {})
    check(code == 200 and ans.get('perms') and ans['perms'] != MARK and ans.get('events') == [] and got['took'] < 5,
          'the wait answered with the new mark: %s %r in %.1f s' % (code, ans, got.get('took', 99)))
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('rotate', {}).get('due') is True, 'due: %r' % out.get('rotate'))

    print('the new key: in a header, kept by its hash; the old one works until the new one is used')
    NEW = new_key('zmn_')
    SECRETS.append(NEW)
    code, out = call('/api/notifier/rotate', {}, key=KEY, headers={'X-Zigmon-Notifier-Next': 'zmn_short'})
    check(code == 400, 'a malformed new key: %s %r' % (code, out))
    code, out = call('/api/notifier/rotate', {}, key=KEY, headers={'X-Zigmon-Notifier-Next': KEY})
    check(code == 409, 'the same key again: %s %r' % (code, out))
    code, out = call('/api/notifier/rotate', key=KEY, headers={'X-Zigmon-Notifier-Next': NEW})
    check(code == 405, 'asked by GET: %s' % code)
    code, out = call('/api/notifier/rotate', {}, key=KEY, headers={'X-Zigmon-Notifier-Next': NEW})
    check(code == 200 and out.get('use_next') is True, 'taken: %s %r' % (code, out))
    code, out = call('/api/notifier/rotate', {}, key=KEY, headers={'X-Zigmon-Notifier-Next': NEW})
    check(code == 200, 'the answer lost, asked again: %s %r' % (code, out))
    raw = d.store.get_meta('notifier_keys') or ''
    check(NEW not in raw and hashlib.sha256(NEW.encode()).hexdigest() in raw, 'only the hash is kept')
    code, out = call('/api/notifier/hello', key=KEY)
    check(code == 200 and (out.get('key') or {}).get('hint') == KEY[-2:], 'the old one still works: %s' % code)
    check(out.get('rotate', {}).get('due') is True, 'still due until the new one is used')
    view = call('/api/notifier/keys', session=S)[1]['keys'][0]['rotation']
    check(view.get('pending') is True and view.get('can') is True, 'the row says a new key is on its way: %r' % view)

    print('the new one used: it is the key; the old one works 14 days more, its use shown')
    STALE = d.notifier_keys()                       # read by somebody else before the change
    code, out = call('/api/notifier/hello', key=NEW)
    check(code == 200 and out['key']['hint'] == NEW[-2:] and out['rotate'] == {'every_days': 30, 'due': False},
          'the new one: %s %r' % (code, out.get('rotate')))
    d._ntf_put(STALE)                                # an edit that read the rows a moment before
    d.notifier_seen(dict(STALE[0], last_at=0), '192.168.40.10')
    code, out = call('/api/notifier/hello', key=NEW)
    check(code == 200, 'a stale write did not put the old key back: %s' % code)
    code, out = call('/api/notifier/hello', key=KEY, client='192.168.40.66')
    check(code == 200, 'the old one in its grace: %s' % code)
    code, out = call('/api/notifier/rotate', {}, key=KEY, headers={'X-Zigmon-Notifier-Next': new_key('zmn_')},
                     client='192.168.40.66')
    check(code == 409, 'the old one cannot make a new one: %s %r' % (code, out))
    view = call('/api/notifier/keys', session=S)[1]['keys'][0]['rotation']
    check(view.get('count') == 1 and view.get('old_used_from') == '192.168.40.66' and view.get('old_until')
          and not view.get('pending'), 'the row: %r' % view)
    evs = d.store.events(limit=50)
    check(any(e['kind'] == 'security' and 'two computers' in e['detail'] for e in evs), 'said once as security')
    check(sum(1 for e in evs if 'changed its key' in e['detail']) == 1, 'the change said once')

    print('after the grace: refused')
    rows = d.notifier_keys()
    rows[0]['prev_until'] = time.time() - 1
    d._ntf_put(rows, own=True)
    code, out = call('/api/notifier/hello', key=KEY)
    check(code == 401, 'the old one after its grace: %s' % code)
    code, out = call('/api/notifier/hello', key=NEW)
    check(code == 200, 'the new one: %s' % code)

    print('change it now')
    code, out = call('/api/notifier/keys', {'action': 'rotate_now', 'id': KID}, session=S)
    check(code == 200 and call('/api/notifier/hello', key=NEW)[1]['rotate']['due'] is True, 'asked: %s %r' % (code, out))

    print('a permission changed: the waiting app hears it at once')
    code, out = call('/api/notifier/hello', key=NEW)
    MARK = out['perms']
    got = {}

    def waiter2():
        a = time.time()
        got['answer'] = call('/api/notifier/wait?after=%d&boot=%s&perms=%s' % (out['seq'], out['boot'], MARK), key=NEW)
        got['took'] = time.time() - a
    th = threading.Thread(target=waiter2)
    th.start()
    time.sleep(0.6)
    code, o2 = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'sms': {'read': True}}, session=S)
    check(code == 200, 'the edit: %s %r' % (code, o2))
    th.join(30)
    code, ans = got.get('answer') or (0, {})
    check(code == 200 and ans.get('perms') not in (None, MARK) and got['took'] < 4,
          'answered with the new mark: %s %r in %.1f s' % (code, ans, got.get('took', 99)))
    code, ans = call('/api/notifier/wait?after=%d&boot=%s&perms=%s&' % (out['seq'], out['boot'], ans['perms']), key=NEW,
                     timeout=60)
    check(code == 200 and ans.get('perms'), 'every answer carries the mark: %r' % ans)

    print('Stream Deck: the same')
    d.store.set_meta('deck_enabled', '1')
    d._deck_setup()
    IID = secrets.token_hex(16)
    TOK = new_key('zsd_')
    SECRETS.append(TOK)
    d._deck_put([{'id': IID, 'name': 'Desk', 'computer': 'DESK', 'plugin': '1.4.0',
                  'hash': hashlib.sha256(TOK.encode()).hexdigest(), 'hint': TOK[-2:], 'caps': d.deck_default_caps(),
                  'decks': [], 'approved_by': 'owner', 'approved_at': time.time() - 100 * 86400,
                  'created': time.time() - 100 * 86400, 'last_at': None, 'last_from': None}], fresh=(IID,))
    code, out = call('/api/deck/hello', deck=(TOK, IID))
    check(code == 200 and out.get('rotate') == {'every_days': 0, 'due': False}, 'off: %s %r' % (code, out.get('rotate')))
    boot0 = out.get('boot')
    code, out = call('/api/deck/admin', {'action': 'rotation', 'every_days': 90}, session=S)
    check(code == 200 and d.keyrot_days('deck') == 90, 'set: %s %r' % (code, out))
    code, out = call('/api/deck/hello', deck=(TOK, IID), headers={'X-Zigmon-Rotate': '1'})
    check(out.get('rotate') == {'every_days': 90, 'due': True} and out.get('boot') != boot0,
          'due, and its boot changed so a waiting plugin hears it: %r' % out.get('rotate'))
    NEWT = new_key('zsd_')
    SECRETS.append(NEWT)
    code, out = call('/api/deck/rotate', {}, deck=(TOK, IID), headers={'X-Zigmon-Deck-Next': 'zmn_' + 'a' * 40})
    check(code == 400, 'the wrong kind of key: %s %r' % (code, out))
    code, out = call('/api/deck/rotate', {}, deck=(TOK, IID), headers={'X-Zigmon-Deck-Next': NEWT})
    check(code == 200 and out.get('use_next'), 'taken: %s %r' % (code, out))
    code, out = call('/api/deck/hello', deck=(TOK, IID))
    check(code == 200, 'the old one until the new one is used: %s' % code)
    STALE = d.deck_installs()
    code, out = call('/api/deck/hello', deck=(NEWT, IID))
    check(code == 200 and out['rotate']['due'] is False and out['install']['hint'] == NEWT[-2:],
          'the new one: %s %r' % (code, out.get('rotate')))
    d._deck_put(STALE)
    code, out = call('/api/deck/hello', deck=(NEWT, IID))
    check(code == 200, 'a stale write did not put the old token back: %s' % code)
    view = call('/api/deck/admin', session=S)[1]
    r0 = [x for x in view['installs'] if x['id'] == IID][0]['rotation']
    check(view.get('rotation', {}).get('every_days') == 90 and r0.get('count') == 1 and r0.get('old_until'),
          'the admin view: %r %r' % (view.get('rotation'), r0))
    code, out = call('/api/deck/admin', {'action': 'revoke', 'install': IID}, session=S)
    check(code == 200, 'revoked: %s %r' % (code, out))
    for t in (TOK, NEWT):
        code, out = call('/api/deck/hello', deck=(t, IID))
        check(code == 401 and out.get('revoked') is True, 'every token it had is revoked: %s %r' % (code, out))

    print('no secret anywhere')
    d.store.flush(10)
    every = '\n'.join(LOG) + json.dumps(d.store.events(limit=500))
    with d.store.lock:
        every += json.dumps([tuple(r) for r in d.store.db.execute('SELECT key, value FROM meta').fetchall()])
    for x in SECRETS:
        check(x not in every, 'a secret is written down: ...%s' % x[-4:])
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('review5670_keyrot: %s' % ('all passed' if not bad else '%d failed' % len(bad)))
os._exit(1 if bad else 0)
