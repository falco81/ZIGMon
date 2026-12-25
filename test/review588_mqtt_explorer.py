#!/usr/bin/env python3
"""The MQTT tab's daemon side (5.88) - MQTT Wall's job in ZIGMon - against test/mockbroker.py, a small MQTT broker
in this process, with a name and a password like a real one.

  * off as it comes (mqtt_explorer 0): GET /api/mqtt/explorer answers "off" and nothing connects to the broker;
    a viewer and somebody not signed in are refused whatever the switch says; switched on, still nothing connects
    until a page asks - nothing at start, nothing kept;
  * the first ask opens a connection of its own (client id zigmon-explorer-..., the daemon's broker name and
    password, subscribed to the filter, '#' by default) and never the daemon's own;
  * every topic with its newest payload, a count, R for a retained one (kept while it is updated live, gone when
    its retained message is cleared), QoS, first and last time; ?since= hands back only what changed, a look the
    page does not know (another sid) everything again with reset; ?peek=1 the state only;
  * the bounds: a payload kept to 4 KB with its whole size said (in the list and the drawer), 20 earlier messages per
    topic each cut at 1 KB, topics kept up to the most (then said: truncated, dropped), a binary payload as hex,
    broken UTF-8 replaced;
  * a filter with + only the topics it matches; a bad filter refused (400); at most three looks at once;
  * (5.88.1) one look subscribed to up to three filters (one a line), the same set in any order the same look, a
    fourth or a bad one refused;
  * the lease: no ask for MQX_LEASE_S and the connection is closed, the table gone; switched off, every look ends
    at once; nothing is ever published from here.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review588_mqtt_explorer.py < /dev/null

Fails before 5.88 (no /api/mqtt/explorer). Ports 25880 (the API) and 25881 (the broker). Every topic, name and
password is made up.
"""
import json
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-mqx-'))
API_PORT, MQ_PORT = 25880, 25881
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.05):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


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


for p in (API_PORT, MQ_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
from mockbroker import Broker                               # noqa: E402

if zigmon.mqtt is None:
    print('python3-paho-mqtt is not installed here (pip install paho-mqtt) - this test needs it')
    sys.exit(2)

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'mqtt_host': '127.0.0.1', 'mqtt_port': MQ_PORT, 'mqtt_username': 'zigtest', 'mqtt_password': 'fake broker pass',
    'mqtt_tls': False, 'mqtt_ca': ''})
zigmon.CONFIG['mqtt_explorer'] = zigmon.DEFAULTS['mqtt_explorer']   # whatever this machine's file says: the default
zigmon.MQX_LEASE_S = 2.0
zigmon.MQX_REAP_S = 0.3

broker = Broker(MQ_PORT, user='zigtest', password='fake broker pass').start()
# what is on the broker before anybody looks: retained states, as Zigbee2MQTT and the Shellys leave them
broker.publish('fakehome/bridge/state', '{"state":"online"}', retain=True)
broker.publish('fakehome/kitchen/plug', '{"state":"ON","power":12.5,"linkquality":120}', retain=True)
broker.publish('fakehome/hall/door', 'false', retain=True)
broker.publish('fakehome/hall/temp', '21.5', retain=True)

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
MAIN_CLIENT = d.__dict__.get('client')


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def mqx(session=None, **q):
    return call('/api/mqtt/explorer?' + urllib.parse.urlencode(q), session=session or S)


def topic(t, filt='#'):
    return call('/api/mqtt/explorer/topic?' + urllib.parse.urlencode({'filter': filt, 'topic': t}), session=S)


def ours():
    return [c for c in broker.clients() if c['id'].startswith('zigmon-explorer-')]


def rows(out):
    return {r['topic']: r for r in out.get('topics') or []}


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('vera', 'viewer', 'vera pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    V = call('/api/auth/login', {'name': 'vera', 'password': 'vera pass 1234'})[1].get('token') or ''
    check(S and V, 'the sign-ins')

    print('off as it comes: nothing connects')
    rc = d.runtime_config()
    check(rc.get('mqtt_explorer', {}).get('value') in (0, False) and rc['mqtt_explorer']['kind'] == 'switch'
          and rc['mqtt_explorer']['default'] == 0, 'a switch, off by default: %r' % rc.get('mqtt_explorer'))
    code, out = mqx()
    check(code == 404 and out.get('off') is True and 'off' in (out.get('error') or ''), 'off: %s %r' % (code, out))
    time.sleep(0.5)
    check(not ours() and d.mqx_looks() == 0, 'off, something connected: %r' % broker.clients())
    code, out = mqx(session=V)
    check(code == 403 and 'administrator' in (out.get('error') or ''), 'a viewer, off: %s %r' % (code, out))
    code, out = call('/api/mqtt/explorer')
    check(code == 403, 'nobody signed in: %s %r' % (code, out))

    print('switched on: still nothing until a page asks')
    code, out = call('/api/config', {'mqtt_explorer': 1, 'session': S}, session=S)
    check(code == 200 and 'mqtt_explorer' in (out.get('changed') or []), 'switched on: %s %r' % (code, out))
    time.sleep(0.6)
    check(not ours() and d.mqx_looks() == 0, 'on, connected before any page asked: %r' % broker.clients())
    code, out = mqx(session=V)
    check(code == 403, 'a viewer, on: %s %r' % (code, out))
    code, out = topic('fakehome/hall/temp')
    check(code == 404, 'a topic asked before any look: %s %r' % (code, out))
    check(not ours(), 'the topic road started a look: %r' % broker.clients())

    print('the first ask: a connection of its own')
    code, out = mqx()
    check(code == 200 and out.get('ok') and out.get('sid') and out['status']['filter'] == '#'
          and out['status']['broker'] == '127.0.0.1:%d' % MQ_PORT, 'the first ask: %s %r' % (code, out))
    c = until(lambda: [x for x in ours() if x['subs'] == ['#']], 8)
    check(c and c[0]['user'] == 'zigtest', 'connected as the daemon\'s account and subscribed to #: %r' % broker.clients())
    check(d.__dict__.get('client') is MAIN_CLIENT, 'the daemon\'s own connection was touched')
    SID = out.get('sid')
    got = until(lambda: (lambda o: o if len(o.get('topics') or []) >= 4 else None)(mqx(sid=SID, since=0)[1]), 8) or {}
    r = rows(got)
    check(set(r) >= {'fakehome/bridge/state', 'fakehome/kitchen/plug', 'fakehome/hall/door', 'fakehome/hall/temp'},
          'the retained topics: %r' % sorted(r))
    st = got.get('status') or {}
    check(st.get('connected') is True and st.get('topics') == 4 and not st.get('truncated'), 'the state: %r' % st)
    one = r.get('fakehome/hall/temp') or {}
    check(one.get('payload') == '21.5' and one.get('retained') is True and one.get('count') == 1
          and one.get('size') == 4 and one.get('binary') is False and one.get('first') and one.get('last'),
          'a retained topic: %r' % one)
    seq = got.get('seq')

    print('incremental: only what changed')
    code, out = mqx(sid=SID, since=seq)
    check(code == 200 and out.get('topics') == [] and out.get('reset') is False and out.get('seq') == seq,
          'nothing changed, nothing sent: %r' % out)
    broker.publish('fakehome/hall/temp', '21.7', qos=1)
    broker.publish('fakehome/garden/new', 'online')
    out = until(lambda: (lambda o: o if len(o.get('topics') or []) >= 2 else None)(mqx(sid=SID, since=seq)[1]), 8) or {}
    r = rows(out)
    check(set(r) == {'fakehome/hall/temp', 'fakehome/garden/new'}, 'only the changed topics: %r' % sorted(r))
    one = r.get('fakehome/hall/temp') or {}
    check(one.get('payload') == '21.7' and one.get('count') == 2 and one.get('retained') is True and one.get('qos') == 1,
          'a retained topic updated live keeps its R, counts two: %r' % one)
    check((r.get('fakehome/garden/new') or {}).get('retained') is False, 'a live topic is not retained')
    check(out['topics'][0]['seq'] >= out['topics'][-1]['seq'], 'newest first')
    code, out = mqx(sid='0123456789ab', since=out.get('seq'))
    check(code == 200 and out.get('reset') is True and len(out.get('topics') or []) == 5, 'another sid: all again: %r'
          % {k: out.get(k) for k in ('reset', 'seq')})
    code, out = mqx(sid=SID, since=10 ** 9)
    check(out.get('reset') is True, 'a seq from the future: all again')
    code, out = mqx(sid=SID, since=0, peek=1)
    check(code == 200 and out.get('peek') and out.get('topics') == [] and out['status']['topics'] == 5, 'peek: %r' % out)
    # a retained message taken away: the R goes
    broker.publish('fakehome/hall/door', b'', retain=True)
    until(lambda: (rows(mqx(sid=SID, since=0)[1]).get('fakehome/hall/door') or {}).get('count') == 2, 8)
    one = rows(mqx(sid=SID, since=0)[1]).get('fakehome/hall/door') or {}
    check(one.get('retained') is False and one.get('payload') == '' and one.get('size') == 0, 'cleared: %r' % one)

    print('the bounds: payload, history, binary, broken UTF-8')
    big = ('{"data":"' + 'x' * 9000 + '"}').encode()
    for i in range(25):
        broker.publish('fakehome/big', big if i == 24 else ('{"n":%d,"pad":"%s"}' % (i, 'y' * 1500)).encode())
    until(lambda: (rows(mqx(sid=SID, since=0)[1]).get('fakehome/big') or {}).get('count') == 25, 8)
    one = rows(mqx(sid=SID, since=0)[1]).get('fakehome/big') or {}
    check(one.get('size') == len(big) and one.get('cut') is True and len(one.get('payload', '').encode()) == 4096,
          'the list: 4 KB of it, its whole size: %r' % {k: one.get(k) for k in ('size', 'cut')})
    code, out = topic('fakehome/big')
    t = out.get('topic') or {}
    check(code == 200 and len(t.get('payload', '').encode()) == 4096 and t.get('size') == len(big) and t.get('cut')
          and len(t.get('history') or []) == 20, 'the drawer: 4 KB and the history: %s %r' % (code, {k: t.get(k) for k in ('size', 'cut')}))
    h = t.get('history') or []
    check(len(h) == 20 and t.get('history_most') == 20, 'twenty earlier messages kept: %d' % len(h))
    check(h and h[0]['payload'].startswith('{"n":23,') and h[-1]['payload'].startswith('{"n":4,'),
          'newest first, the oldest dropped: %r' % [x['payload'][:8] for x in h[:1] + h[-1:]])
    check(all(len(x['payload'].encode()) <= 1024 and x['cut'] and x['size'] > 1500 and x.get('t') for x in h),
          'each cut at 1 KB, its size and time said')
    broker.publish('fakehome/bin', bytes(range(256)) * 2)
    until(lambda: rows(mqx(sid=SID, since=0)[1]).get('fakehome/bin'), 8)
    one = rows(mqx(sid=SID, since=0)[1]).get('fakehome/bin') or {}
    check(one.get('binary') is True and one.get('payload') == '' and one.get('hex', '').startswith('000102')
          and len(one['hex']) == 2 * 256 and one.get('size') == 512, 'binary as hex: %r' % {k: one.get(k) for k in
                                                                                            ('binary', 'size')})
    broker.publish('fakehome/latin', 'teplota \xb0C'.encode('latin-1'))
    until(lambda: rows(mqx(sid=SID, since=0)[1]).get('fakehome/latin'), 8)
    one = rows(mqx(sid=SID, since=0)[1]).get('fakehome/latin') or {}
    check(one.get('binary') is False and one.get('payload') == 'teplota \ufffdC', 'broken UTF-8 replaced: %r' % one)
    # the topic count: kept up to the most, then said
    look = d.mqx_get('#')
    was = zigmon.MQX_TOPICS_MOST
    zigmon.MQX_TOPICS_MOST = len(look.topics) + 3
    for i in range(10):
        look.take('fakehome/many/%d' % i, b'1')
    zigmon.MQX_TOPICS_MOST = was
    st = mqx(sid=SID, since=0)[1].get('status') or {}
    check(st.get('truncated') is True and st.get('dropped') == 7 and st.get('topics') == len(look.topics),
          'past the most: %r' % st)
    check(isinstance(st.get('rate'), float) and st.get('messages', 0) >= 30, 'a rate and a count: %r' % st)

    print('filters')
    code, out = mqx(filter='fakehome/#/x')
    check(code == 400 and '#' in out.get('error', ''), 'a bad filter: %s %r' % (code, out))
    code, out = mqx(filter='fake+/a')
    check(code == 400, 'a bad +: %s %r' % (code, out))
    code, out = mqx(filter='fakehome/hall/+')
    check(code == 200 and out['status']['filter'] == 'fakehome/hall/+', 'a + filter: %r' % out.get('status'))
    until(lambda: [x for x in ours() if x['subs'] == ['fakehome/hall/+']], 8)
    out = until(lambda: (lambda o: o if o.get('topics') else None)(mqx(filter='fakehome/hall/+', sid=out['sid'])[1]), 8) or {}
    check(set(rows(out)) == {'fakehome/hall/temp'}, 'only its topics: %r' % sorted(rows(out)))
    check(d.mqx_looks() == 2 and len(ours()) == 2, 'two looks: %d %r' % (d.mqx_looks(), ours()))
    for f in ('fakehome/a/#', 'fakehome/b/#'):
        mqx(filter=f)
    check(d.mqx_looks() == 3, 'at most three looks: %d' % d.mqx_looks())
    check(until(lambda: len(ours()) == 3, 8), 'the oldest closed: %r' % ours())

    print('(5.88.1) up to three filters in one look')
    check(getattr(zigmon, 'MQX_FILTERS_MOST', None) == 3, 'three filters at most: %r' % getattr(zigmon, 'MQX_FILTERS_MOST', None))
    looks_before = d.mqx_looks()
    code, out = mqx(filter='fakehome/hall/temp\nfakehome/kitchen/#')
    st = out.get('status') or {}
    check(code == 200 and st.get('filters') == ['fakehome/hall/temp', 'fakehome/kitchen/#'] and st.get('filters_most') == 3,
          'two filters: %s %r' % (code, st))
    c = until(lambda: [x for x in ours() if x['subs'] == ['fakehome/hall/temp', 'fakehome/kitchen/#']], 8)
    check(c, 'one connection subscribed to both: %r' % ours())
    out = until(lambda: (lambda o: o if len(o.get('topics') or []) >= 2 else None)(
        mqx(filter='fakehome/hall/temp\nfakehome/kitchen/#', sid=out.get('sid'))[1]), 8) or {}
    check(set(rows(out)) == {'fakehome/hall/temp', 'fakehome/kitchen/plug'}, 'the topics of both: %r' % sorted(rows(out)))
    # the same set in another order is the same look
    code, out2 = mqx(filter='fakehome/kitchen/#\nfakehome/hall/temp\nfakehome/kitchen/#')
    check(code == 200 and out2.get('sid') == out.get('sid'), 'another order, a repeat: the same look: %r %r' % (out2.get('sid'), out.get('sid')))
    code, one = topic('fakehome/kitchen/plug', 'fakehome/kitchen/#\nfakehome/hall/temp')
    check(code == 200 and one['topic']['topic'] == 'fakehome/kitchen/plug', 'the drawer of a look of two: %s %r' % (code, one))
    code, out = mqx(filter='a/#\nb/#\nc/#\nd/#')
    check(code == 400 and 'at most 3' in out.get('error', ''), 'four filters refused: %s %r' % (code, out))
    code, out = mqx(filter='a/#\nb/#x')
    check(code == 400 and 'b/#x' in out.get('error', ''), 'one bad filter of two refused, named: %s %r' % (code, out))
    check(zigmon.mqtt_filter_ok('a\rb') and zigmon.mqtt_filter_ok('a/b') is None, 'a line break in a filter is refused')
    check(d.mqx_looks() <= 3, 'still three looks at most: %d (was %d)' % (d.mqx_looks(), looks_before))

    print('the lease: no ask, no connection')
    check(until(lambda: d.mqx_looks() == 0, 10), 'the looks did not end: %d' % d.mqx_looks())
    check(until(lambda: not ours(), 8), 'still connected after the lease: %r' % broker.clients())
    check(any(g['id'].startswith('zigmon-explorer-') for g in broker.gone), 'never went away: %r' % broker.gone)
    code, out = topic('fakehome/hall/temp')
    check(code == 404, 'after the lease nothing is kept: %s %r' % (code, out))
    code, out = mqx()
    check(code == 200 and out.get('sid') != SID, 'a new look, a new sid')
    check(until(lambda: ours(), 8), 'connected again')
    # kept alive by asking: past twice the lease it is still there
    end = time.time() + 2 * zigmon.MQX_LEASE_S + 1
    while time.time() < end:
        mqx(sid=out['sid'], since=0, peek=1)
        time.sleep(0.4)
    check(d.mqx_looks() == 1 and ours(), 'a page that keeps asking keeps it')

    print('switched off: every look ends at once')
    code, _ = call('/api/config', {'mqtt_explorer': 0, 'session': S}, session=S)
    check(code == 200 and d.mqx_looks() == 0, 'off: %d' % d.mqx_looks())
    check(until(lambda: not ours(), 5), 'still connected after off: %r' % broker.clients())
    code, out = mqx()
    check(code == 404 and out.get('off'), 'off again: %s %r' % (code, out))
    time.sleep(0.5)
    check(not ours(), 'an ask while off connected')

    print('read-only')
    check(not [p for p in broker.published if p[0].startswith('zigmon-explorer-')], 'published: %r' % broker.published)
    check(not broker.refused, 'refused by the broker: %r' % broker.refused)
finally:
    try:
        d.mqx_stop_all()
    except Exception:                                       # noqa: BLE001
        pass
    broker.stop()

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
