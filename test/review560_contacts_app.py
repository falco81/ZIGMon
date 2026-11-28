#!/usr/bin/env python3
"""5.59.6: the contacts edited from the desktop app (windows/PROTOCOL-SMS.md, section 2a).

  * a desktop app key's new flag sms.contacts_edit - off until an administrator grants it (an
    operator cannot), editing implies seeing (contacts comes on with it), hello says it;
  * POST /api/notifier/contacts (save, delete, import with dry and merge / replace) and
    GET /api/notifier/contacts/export?format=vcf|csv, each 403 without the flag, with the
    administrator's own checks and limits (a name, 1-5 numbers, 2 MB a file), the backup a
    replace keeps (contacts_before_replace), 60 changes a minute for each key (429);
  * the events say "contacts changed from the desktop app 'X' (1 added)" - never a name or a
    number - and the log file holds neither;
  * the relay: api=notifier&do=contacts-save (POST only) and do=contacts-export (GET, a download),
    and the home network lock on both;
  * the page: the "Contacts: edit" card in the key's dialog, switched on with "Contacts" coming on
    by itself, the fourth switch in the key's row, saved; screenshots into $ZIGMON_SHOTS (or a
    temporary folder, kept).

    python3 test/review560_contacts_app.py < /dev/null

Ports 20440-20441. Every name, number and key here is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-ctapp-'))
API_PORT, PHP_PORT = 20440, 20441
SHOTS = Path(os.environ.get('ZIGMON_SHOTS') or tempfile.mkdtemp(prefix='zigmon-ctapp-shots-'))
bad = []
PROCS = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


for p_ in (API_PORT, PHP_PORT):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
_real_log = zigmon.log
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 1, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'notifier_dir': str(W / 'noapp'),
    'sms_enabled': 1, 'sms_host': '192.0.2.1', 'sms_api': 'rest', 'sms_modem': '1-1', 'sms_send_gap_s': 0,
    'sms_daily_cap': 0, 'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda message, *a, **k: None
d.sms_status_poll = lambda *a, **k: None
d._rest = lambda *a, **k: {'success': True, 'data': []}
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, key=None, client='192.168.40.10', timeout=60, method=None, raw=False):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': client}
    if session:
        headers['X-Zigmon-Session'] = session
    if key is not None:
        headers['X-Zigmon-Notifier'] = key
    if body is not None and session:
        body = dict(body, session=session)
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method=method or ('GET' if body is None else 'POST'))
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            data = r.read()
            return (r.status, data, dict(r.headers)) if raw else (r.status, json.loads(data or b'{}'))
    except urllib.error.HTTPError as e:
        data = e.read()
        return (e.code, data, dict(e.headers)) if raw else (e.code, json.loads(data or b'{}'))


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


CONTACTS = [
    {'id': 'c_5f2a9e', 'name': 'Jana Nováková', 'numbers': [{'label': 'mobile', 'number': '+420777123456'}],
     'group': 'Family', 'note': '', 'favourite': True},
    {'id': 'c_0b1c2d', 'name': 'Petr Novák', 'numbers': [{'label': 'mobile', 'number': '+420602111222'}],
     'group': 'Family', 'note': 'brother', 'favourite': False}]
VCF = ('BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Žofie Malá\r\nTEL;TYPE=CELL:+420 731 555 101\r\nCATEGORIES:Neighbours\r\nEND:VCARD\r\n'
       'BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Petr Novák\r\nTEL;TYPE=WORK:+420 602 111 333\r\nEND:VCARD\r\n'
       'BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Bez čísla\r\nEND:VCARD\r\n')
CSV = 'Name,Group Membership,Phone 1 - Type,Phone 1 - Value\r\nOldřich Veselý,Work,Mobile,+420 608 222 404\r\n'
SECRETS = ('777123456', '602111222', '602111333', '731555101', '608222404', '739000777', 'Nováková', 'Novák',
           'Žofie', 'Oldřich', 'Kamil', 'Bez čísla')

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'could not sign in')
    d.store.set_meta('contacts', json.dumps(CONTACTS))
    d.store.set_meta('notifier_enabled', '1')
    d._ntf_on = None

    print('the flag: off until granted, editing implies seeing')
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'OFFICE-PC'}, session=S)
    KEY, KID = out['key'], out['id']
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Reader',
                                            'sms': {'read': False, 'send': False, 'contacts': True}}, session=S)
    KEYR, KIDR = out['key'], out['id']
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Nothing'}, session=S)
    KEYN = out['key']
    code, out = call('/api/notifier/keys', session=S)
    rows = {k['id']: k for k in out.get('keys') or []}
    check(rows[KID]['sms'] == {'read': False, 'send': False, 'contacts': False, 'contacts_edit': False},
          'a new key: %r' % rows[KID]['sms'])
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('sms', {}).get('contacts_edit') is False, 'hello without: %r' % out.get('sms'))
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'sms': {'contacts_edit': True}}, session=SO)
    check(code == 403, 'an operator granted contacts_edit: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'sms': {'contacts_edit': 'yes'}}, session=S)
    check(code == 400, 'contacts_edit not a bool: %s %r' % (code, out))
    for path, body in (('/api/notifier/contacts', {'action': 'delete', 'id': 'c_5f2a9e'}),
                       ('/api/notifier/contacts/export?format=vcf', None)):
        for k in (KEY, KEYR, KEYN):
            code, out = call(path, body, key=k)
            check(code == 403 and 'Contacts: edit' in out.get('error', ''), 'without the flag %s: %s %r' % (path, code, out))
    check(len(d.contacts()) == 2, 'a refused delete deleted')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'sms': {'contacts_edit': True}}, session=S)
    check(code == 200, 'grant: %s %r' % (code, out))
    check(d.notifier_key_by_id(KID)['sms'] == {'read': False, 'send': False, 'contacts': True, 'contacts_edit': True},
          'kept: %r' % d.notifier_key_by_id(KID).get('sms'))
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('sms') == {'read': False, 'send': False, 'contacts': True, 'contacts_edit': True, 'ready': True},
          'hello with: %r' % out.get('sms'))
    code, out = call('/api/notifier/contacts', key=KEY)
    check(code == 200 and len(out.get('contacts') or []) == 2, 'the read with edit: %s %r' % (code, out))
    # a key kept with the flag alone (by hand, or an older write) still reads
    check(d.notifier_sms_flags({'sms': {'contacts_edit': True}})['contacts'] is True, 'editing does not imply seeing')

    print('save')
    n_ev = len(events())
    code, out = call('/api/notifier/contacts', {'action': 'save', 'contact': {
        'name': 'Kamil Dvořák', 'numbers': [{'label': 'mobile', 'number': '+420 739 000 777'}], 'group': 'Work',
        'note': 'two\nlines', 'favourite': True}}, key=KEY)
    new = out.get('contact') or {}
    check(code == 200 and out.get('ok') and zigmon.CONTACT_ID.match(new.get('id', '')) and new['numbers'][0]['number'] == '+420739000777'
          and new['note'] == 'two\nlines' and len(out.get('contacts') or []) == 3 and 'Work' in (out.get('groups') or []),
          'save new: %s %r' % (code, out))
    NEW = new.get('id')
    ev = events()[n_ev:]
    check(ev == ["contacts changed from the desktop app 'OFFICE-PC' (1 added)"], 'the event of a save: %r' % ev)
    code, out = call('/api/notifier/contacts', {'action': 'save', 'contact': dict(new, group='Family', favourite=False)}, key=KEY)
    check(code == 200 and out['contact']['id'] == NEW and out['contact']['group'] == 'Family', 'save again: %s %r' % (code, out))
    check(events()[-1] == "contacts changed from the desktop app 'OFFICE-PC' (1 changed)", 'the event of a change: %r' % events()[-1:])
    for wrong, why in (({'name': '', 'numbers': ['+420777000111']}, 'no name'),
                       ({'name': 'x' * 81, 'numbers': ['+420777000111']}, '80'),
                       ({'name': 'Y', 'numbers': []}, 'no phone number'),
                       ({'name': 'Y', 'numbers': ['hello']}, 'does not look like a phone number'),
                       ({'name': 'Y', 'numbers': ['+42077700011%d' % i for i in range(6)]}, 'at most 5'),
                       ({'name': 'Y', 'numbers': [{'label': 'l' * 21, 'number': '+420777000111'}]}, '20'),
                       ({'name': 'Y', 'numbers': ['+420777000111'], 'group': 'g' * 41}, '40'),
                       ({'name': 'Y', 'numbers': ['+420777000111'], 'note': 'n' * 201}, '200'),
                       ({'name': 'jana nováková', 'numbers': ['+420777000111']}, 'already a contact')):
        code, out = call('/api/notifier/contacts', {'action': 'save', 'contact': wrong}, key=KEY)
        check(code == 400 and why in out.get('error', ''), 'a wrong save (%s): %s %r' % (why, code, out))
    code, out = call('/api/notifier/contacts', {'action': 'save', 'contact': {'id': 'c_000000', 'name': 'Y',
                                                                              'numbers': ['+420777000111']}}, key=KEY)
    check(code == 404, 'an unknown id: %s %r' % (code, out))
    code, out = call('/api/notifier/contacts', {'action': 'save', 'contact': 'Y'}, key=KEY)
    check(code == 400, 'contact not an object: %s %r' % (code, out))
    code, out = call('/api/notifier/contacts', {'action': 'nonsense'}, key=KEY)
    check(code == 400, 'an unknown action: %s %r' % (code, out))
    check(len(d.contacts()) == 3, 'a refused save changed the book')

    print('delete')
    code, out = call('/api/notifier/contacts', {'action': 'delete', 'id': NEW}, key=KEY)
    check(code == 200 and len(out.get('contacts') or []) == 2 and all(c['id'] != NEW for c in out['contacts']),
          'delete: %s %r' % (code, out))
    check(events()[-1] == "contacts changed from the desktop app 'OFFICE-PC' (1 removed)", 'the event of a delete: %r' % events()[-1:])
    code, out = call('/api/notifier/contacts', {'action': 'delete', 'id': NEW}, key=KEY)
    check(code == 404, 'deleted twice: %s %r' % (code, out))

    print('import: dry, merge, replace')
    before = json.dumps(d.contacts(), sort_keys=True)
    code, out = call('/api/notifier/contacts', {'action': 'import', 'format': 'vcf', 'text': VCF, 'dry': True}, key=KEY)
    plan = {p['name']: p['action'] for p in out.get('plan') or []}
    check(code == 200 and out.get('dry') is True and out.get('added') == 1 and out.get('updated') == 1
          and plan.get('Žofie Malá') == 'add' and plan.get('Petr Novák') == 'update' and out.get('skipped_n') == 1
          and any(s.get('why') for s in out.get('skipped') or []) and len(out.get('contacts') or []) == 2,
          'dry: %s %r' % (code, out))
    check(json.dumps(d.contacts(), sort_keys=True) == before, 'a dry import changed the book')
    code, out = call('/api/notifier/contacts', {'action': 'import', 'format': 'vcf', 'text': VCF, 'dry': True,
                                                'mode': 'replace'}, key=KEY)
    check(code == 200 and out.get('removed') == 1 and out.get('mode') == 'replace', 'dry replace: %s %r' % (code, out))
    code, out = call('/api/notifier/contacts', {'action': 'import', 'format': 'vcf', 'text': VCF}, key=KEY)
    names = sorted(c['name'] for c in out.get('contacts') or [])
    check(code == 200 and out.get('added') == 1 and names == ['Jana Nováková', 'Petr Novák', 'Žofie Malá'] and 'plan' not in out,
          'merge: %s %r' % (code, out))
    petr = next(c for c in d.contacts() if c['name'] == 'Petr Novák')
    check(len(petr['numbers']) == 2, 'merge did not add the number: %r' % petr)
    check(events()[-1].startswith("contacts changed from the desktop app 'OFFICE-PC' (imported: 1 added, 1 updated"),
          'the event of an import: %r' % events()[-1:])
    check(d.store.get_meta('contacts_before_replace') in (None, ''), 'a merge kept a backup')
    kept = d.contacts()
    code, out = call('/api/notifier/contacts', {'action': 'import', 'format': 'csv', 'text': CSV, 'mode': 'replace'}, key=KEY)
    check(code == 200 and [c['name'] for c in out.get('contacts') or []] == ['Oldřich Veselý'] and out.get('removed') == 3,
          'replace: %s %r' % (code, out))
    back = json.loads(d.store.get_meta('contacts_before_replace') or '[]')
    check(sorted(c['id'] for c in back) == sorted(c['id'] for c in kept), 'the backup of a replace: %r' % back)
    check('3 removed' in events()[-1] and events()[-1].startswith("contacts changed from the desktop app 'OFFICE-PC'"),
          'the event of a replace: %r' % events()[-1:])
    for body, why in (({'action': 'import', 'format': 'xls', 'text': CSV}, 'vcf or csv'),
                      ({'action': 'import', 'format': 'csv', 'text': CSV, 'mode': 'all'}, 'merge or replace'),
                      ({'action': 'import', 'format': 'vcf', 'text': 'x' * (2 * 1024 * 1024 + 1)}, '2 MB')):
        code, out = call('/api/notifier/contacts', body, key=KEY)
        check(code == 400 and why in out.get('error', ''), 'a wrong import (%s): %s %r' % (why, code, str(out)[:200]))
    d.store.set_meta('contacts', json.dumps(CONTACTS))

    print('export')
    code, data, hdr = call('/api/notifier/contacts/export?format=vcf', key=KEY, raw=True)
    check(code == 200 and data.startswith(b'BEGIN:VCARD') and 'Jana Nováková'.encode() in data
          and 'contacts.vcf' in hdr.get('Content-Disposition', ''), 'vcf: %s %r' % (code, data[:80]))
    code, data, hdr = call('/api/notifier/contacts/export?format=csv', key=KEY, raw=True)
    check(code == 200 and data.lstrip(b'\xef\xbb\xbf').startswith(b'Name,') and b'+420602111222' in data, 'csv: %s %r' % (code, data[:80]))
    code, out = call('/api/notifier/contacts/export?format=xls', key=KEY)
    check(code == 400, 'a wrong format: %s %r' % (code, out))
    code, out = call('/api/notifier/contacts/export', {}, key=KEY)
    check(code == 405, 'export by POST: %s %r' % (code, out))

    print('the rate: 60 changes a minute for each key')
    d._ntf_contacts_rates.clear()
    codes = [call('/api/notifier/contacts', {'action': 'delete', 'id': 'c_ffffff'}, key=KEY)[0] for _ in range(60)]
    code, out = call('/api/notifier/contacts', {'action': 'delete', 'id': 'c_5f2a9e'}, key=KEY)
    check(set(codes) == {404} and code == 429 and 'a minute' in out.get('error', '') and len(d.contacts()) == 2,
          'the rate: %r %s %r' % (sorted(set(codes)), code, out))
    code, out = call('/api/notifier/contacts', key=KEY)
    check(code == 200, 'a read is not counted: %s' % code)
    d._ntf_contacts_rates.clear()

    print('the relay')
    shutil.copytree(HERE / 'web', W / 'web')
    api_php = (W / 'web' / 'zigmon-api.php').read_text()
    api_php = api_php.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    api_php = api_php.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (W / 'web' / 'zigmon-api.php').write_text(api_php)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(W / 'web' / 'index.php')], cwd=str(W / 'web'),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
    PROCS.append(php)
    for _ in range(50):
        try:
            socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)

    def relay(query, key=None, body=None, method=None, headers=None, raw=False):
        h = {'User-Agent': 'ZigmonNotifier/1.4.2 (Windows)', 'Content-Type': 'application/json'}
        h.update(headers or {})
        if key is not None:
            h['X-Zigmon-Notifier'] = key
        req = urllib.request.Request('http://127.0.0.1:%d/index.php?%s' % (PHP_PORT, query), headers=h,
                                     data=None if body is None else (body if isinstance(body, bytes) else json.dumps(body).encode()),
                                     method=method or ('GET' if body is None else 'POST'))
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                data = r.read()
                return (r.status, data, dict(r.headers)) if raw else (r.status, json.loads(data or b'{}'))
        except urllib.error.HTTPError as e:
            data = e.read()
            return (e.code, data, dict(e.headers)) if raw else (e.code, json.loads(data or b'{}'))

    code, out = relay('api=notifier&do=contacts-save', key=KEY, body={'action': 'save', 'contact': {
        'name': 'Relay Ráda', 'numbers': ['+420 777 555 909']}})
    check(code == 200 and any(c['name'] == 'Relay Ráda' for c in out.get('contacts') or []), 'save through the relay: %s %r' % (code, out))
    code, out = relay('api=notifier&do=contacts-save', key=KEY, body={'action': 'import', 'format': 'vcf', 'text': VCF, 'dry': True})
    check(code == 200 and out.get('dry') is True and out.get('plan'), 'a dry import through the relay: %s %r' % (code, out))
    code, out = relay('api=notifier&do=contacts-save', key=KEYR, body={'action': 'delete', 'id': 'c_5f2a9e'})
    check(code == 403 and 'Contacts: edit' in out.get('error', ''), 'without the flag through the relay: %s %r' % (code, out))
    code, out = relay('api=notifier&do=contacts-save', key=KEY)
    check(code == 405, 'contacts-save by GET: %s %r' % (code, out))
    code, out = relay('api=notifier&do=contacts-save', key=KEY, body=b'not json')
    check(code == 400 and out.get('error'), 'contacts-save not JSON: %s %r' % (code, out))
    code, out = relay('api=notifier&do=contacts-export&format=csv', key=KEY, body={})
    check(code == 405, 'contacts-export by POST: %s %r' % (code, out))
    code, data, hdr = relay('api=notifier&do=contacts-export&format=vcf', key=KEY, raw=True)
    check(code == 200 and data.startswith(b'BEGIN:VCARD') and b'Relay R' in data
          and 'contacts.vcf' in hdr.get('Content-Disposition', ''), 'export through the relay: %s %r %r' % (code, data[:60], hdr))
    code, data, hdr = relay('api=notifier&do=contacts-export&format=csv', key=KEY, raw=True)
    check(code == 200 and b'Name,' in data[:10] and 'contacts.csv' in hdr.get('Content-Disposition', ''),
          'csv through the relay: %s %r' % (code, data[:60]))
    code, out = relay('api=notifier&do=contacts-export&format=vcf', key=KEYN)
    check(code == 403 and 'Contacts: edit' in out.get('error', ''), 'export without the flag through the relay: %s %r' % (code, out))
    n = len(d.contacts())
    for q, body in (('api=notifier&do=contacts-save', {'action': 'delete', 'id': 'c_5f2a9e'}),
                    ('api=notifier&do=contacts-export&format=vcf', None)):
        for hdr in ({'X-Forwarded-For': '203.0.113.9'}, {'X-Real-IP': '198.51.100.7'},
                    {'Forwarded': 'for=192.168.1.5, for="[2001:db8::1]"'}):
            code, out = relay(q, key=KEY, body=body, headers=hdr)
            check(code == 403 and 'home network' in out.get('error', ''), 'the home network lock, %s %r: %s %r' % (q, hdr, code, out))
    check(len(d.contacts()) == n, 'the home lock let a delete through')

    print('nothing of a contact in the log or the events')
    d.store.flush(10)
    said = '\n'.join(LOG) + '\n' + '\n'.join(events())
    for s in SECRETS:
        check(s not in said, '%r is in the log or the events' % s)

    print('the page (Playwright)')
    SHOTS.mkdir(parents=True, exist_ok=True)
    js = r'''
const { chromium } = require('playwright');
const job = %(job)s;
(async () => {
  const b = await chromium.launch();
  const r = {errors: []};
  const ctx = await b.newContext({viewport: {width: 1400, height: 1100}, colorScheme: 'dark'});
  await ctx.addCookies([{name: 'zigmon_session', value: job.s, url: 'http://127.0.0.1:' + job.port + '/'}]);
  const p = await ctx.newPage();
  p.on('pageerror', e => r.errors.push(String(e)));
  p.setDefaultTimeout(10000);
  await p.goto('http://127.0.0.1:' + job.port + '/#control/msg-desktop');
  await p.waitForTimeout(1500);
  try { await p.evaluate(() => showControlSection('msg-desktop')); } catch (e) {}
  await p.waitForSelector('#ntf-host .ntf-key .ntf-smsrow', {timeout: 15000});
  await p.waitForTimeout(400);
  const row = '#ntf-host .ntf-key[data-id="' + job.kidr + '"]';
  r.rowFlags = await p.evaluate((row) => Array.from(document.querySelectorAll(row + ' .ntf-smsrow input[data-sms]')).map(i => i.dataset.sms), row);
  await (await p.$(row)).screenshot({path: job.dir + '/contacts-edit-row.png'});
  await p.click('#ntf-host .ntf-key[data-id="' + job.kidr + '"] .ntf-edit');
  await p.waitForSelector('#zmodal:not([hidden]) .ntf-caps', {timeout: 5000});
  await p.waitForTimeout(300);
  const card = '#zmodal .dk-cap[data-cap="sms-contacts-edit"]';
  r.before = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .dk-cap.on')).map(c => c.dataset.cap));
  r.title = await p.evaluate((c) => (document.querySelector(c) || {}).textContent || '', card);
  await p.evaluate(() => document.querySelector('#zmodal .dk-cap[data-cap="sms-contacts"] .dk-cap-sw input').click());
  await p.evaluate((c) => document.querySelector(c + ' .dk-cap-sw input').click(), card);
  r.after = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .dk-cap.on')).map(c => c.dataset.cap));
  r.summary = await p.evaluate(() => document.querySelector('#ntf-summary').textContent);
  await (await p.$(card)).screenshot({path: job.dir + '/contacts-edit-card.png'});
  await (await p.$('#zmodal .ntf-caps')).screenshot({path: job.dir + '/contacts-edit-cards.png'});
  await p.click('#zmodal-foot button:has-text("Save")');
  await p.waitForTimeout(900);
  await p.evaluate((row) => document.querySelector(row + ' .ntf-smsrow input[data-sms="contacts"]').click(), row);
  await p.waitForTimeout(900);
  r.rowAfter = await p.evaluate((row) => Array.from(document.querySelectorAll(row + ' .ntf-smsrow input[data-sms]'))
    .filter(i => i.checked).map(i => i.dataset.sms), row);
  console.log(JSON.stringify(r));
  await b.close();
})().catch(e => { console.log(JSON.stringify({error: String(e && e.stack || e)})); });
'''
    npm_root = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout.strip()
    (W / 'page.js').write_text(js % {'job': json.dumps({'s': S, 'port': PHP_PORT, 'dir': str(SHOTS), 'kidr': KIDR})})
    keep = []
    try:
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=200,
                             env=dict(os.environ, NODE_PATH=npm_root))
    except subprocess.TimeoutExpired:
        got = subprocess.CompletedProcess([], 1, '', 'timed out')
    try:
        r = json.loads(got.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        r = {'error': (got.stdout + got.stderr)[-600:]}
    if r.get('error') and ('Executable doesn' in r['error'] or 'Cannot find module' in r['error']):
        print('  SKIPPED (no browser here): %s' % r['error'][:200])
    else:
        check(not r.get('error'), 'the page: %r' % r.get('error'))
        check(not r.get('errors'), 'the page threw: %r' % r.get('errors'))
        check(r.get('rowFlags') == ['read', 'send', 'contacts', 'contacts_edit'], 'the row: %r' % r.get('rowFlags'))
        check('Contacts: edit' in (r.get('title') or ''), 'the card: %r' % r.get('title'))
        check('sms-contacts' in (r.get('before') or []) and 'sms-contacts-edit' not in (r.get('before') or []), 'before: %r' % r.get('before'))
        # "Contacts" switched off, then "Contacts: edit" on: both on again
        check({'sms-contacts', 'sms-contacts-edit'} <= set(r.get('after') or []) and 'edits the contacts' in (r.get('summary') or ''),
              'after: %r %r' % (r.get('after'), r.get('summary')))
        # the row's "contacts" switched off takes the edit with it
        check(r.get('rowAfter') == [] and d.notifier_key_by_id(KIDR)['sms'].get('contacts_edit') is False,
              'the row: %r %r' % (r.get('rowAfter'), d.notifier_key_by_id(KIDR).get('sms')))
        keep.append(str(SHOTS))
    print('  screenshots: %s' % SHOTS)
finally:
    for p in PROCS:
        p.terminate()
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass

zigmon.log = _real_log
shutil.rmtree(W, ignore_errors=True)
if bad:
    print('%d FAILED' % len(bad))
    sys.exit(1)
print('all good')
