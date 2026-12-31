#!/usr/bin/env python3
"""5.97: what the front server's logs of 21-31 December 2026 said about the
weighing of what comes in from the internet, and what was changed for it.
Every check marked "(new)" fails on 5.96.5; the rest say what is left alone
still is.

    python3 test/review597_proxy.py

Every address is from the documentation ranges (192.0.2.0/24,
198.51.100.0/24, 203.0.113.0/24, 2001:db8::/32), every name is made up and
every payload is written for the test; none of it is from the logs. No
network, no broker, no web server.
"""
import ipaddress
import json
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-review597-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    else:
        print('  ok: ' + what.split(' - ')[0])
    return ok


sys.path.insert(0, os.environ.get('REVIEW597_DAEMON') or str(HERE))
sys.argv = ['zigmon']
import zigmon                                           # noqa: E402

zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': 20241, 'api_host': '127.0.0.1',
                      'token_file': str(W / 'token'), 'pin': '', 'plugs': [], 'sensors': [],
                      'mqtt_host': '', 'log_file': '', 'log_to_journal': False,
                      'state_dir': str(W / 'state'), 'never_block': '', 'block_ladder': '',
                      'block_private': 'gently', 'block_mode': 'temporary', 'blacklist': 1,
                      'block_score': 15, 'block_sensitivity': 'normal', 'feeds_ban': 0, 'feeds': '',
                      'feeds_weight': 3, 'intel_shodan': 0, 'intel_on_block': 0,
                      'mikrotik_host': '', 'mikrotik_list': '', 'trusted_proxies': '', 'proxy_host': '',
                      'proxy_full_watch': 0, 'proxy_full_log': '', 'ntfy_full_log': '',
                      'suricata_least': 2, 'suricata_tls': 0, 'block_window_min': 10})
(W / 'state').mkdir()
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.mikrotik_after_change = lambda *a, **k: None
d.feed_wanted = lambda: []
d.proxy_run = lambda command: ''          # the server in front: nothing over SSH, ever

DOCS = [ipaddress.ip_network(n) for n in ('192.0.2.0/24', '198.51.100.0/24', '203.0.113.0/24', '2001:db8::/32')]
_own = zigmon.Daemon.own_house


def own_house(addr):
    try:
        one = ipaddress.ip_address(addr)
    except ValueError:
        return True
    if any(one in net for net in DOCS if net.version == one.version):
        return False                      # the documentation ranges stand in for the internet
    return _own(addr)


d.own_house = own_house

NTFY = 'push.example.net'
BROWSER = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/141.0'


def fresh():
    d.store.unblock()
    d.forget_anomaly()
    d._blocked_times.clear()
    d.__dict__.pop('_seen_friends', None)
    d.__dict__.pop('_friends', None)


def stamp(ago):
    return time.strftime('%d/%b/%Y:%H:%M:%S +0000', time.gmtime(time.time() - ago))


def iso(ago):
    return time.strftime('%Y-%m-%dT%H:%M:%S+00:00', time.gmtime(time.time() - ago))


def access(ip, ago, request, status, agent=BROWSER, when=None):
    """One line of the one-tap road's access log, as nginx writes it."""
    return '%s - - [%s] "%s" %d 0 "-" "%s"' % (ip, when or stamp(ago), request, status, agent)


def full(ip, ago, method='GET', path='/', status=444, host='', agent=BROWSER, which='', scheme='https', **more):
    """One line of the full JSON log, with only what the weighing reads."""
    one = {'ip': ip, 't': iso(ago), 'm': method, 'u': path, 'proto': 'HTTP/1.1' if method else '', 's': status,
           'bytes': 0, 'took': 0.0, 'host': host, 'ua': agent, 'ref': '', 'ct': '', 'clen': '',
           'body': '', 'secret': 'none', 'code': 'none', 'xff': '', 'xfh': '', 'xou': '', 'xru': '',
           'auth': 'none', 'cookie': 'none', 'ctlen': '', 'scheme': scheme,
           'ssl': 'TLSv1.3/TLS_AES_128_GCM_SHA256' if scheme == 'https' else '/'}
    if which:
        one['which'] = which
    one.update(more)
    return json.dumps(one, separators=(',', ':'))


def kinds_of(ip):
    rows = [x for x in d.anomaly_state() if x['ip'] == ip]
    return [k['kind'] for k in (rows[0]['kinds'] if rows else [])]


def blocked(ip):
    return d.store.blocked_until(ip) is not None


try:
    # 1. What a path asks for is read over the whole of it.
    print('1. a climb three hundred characters into the path')
    fresh()
    far = '203.0.113.10'
    long_one = '/(X(A))/q:' + '%E2%80%A8'.join(['If%20N=0', 'End%20Sub'] * 12) + "'ab12/.../.../.../Windows/x/default.aspx/..?x"
    check(len(long_one) > 200 and '../' not in long_one[:120], 'the test path keeps its climb past 120 characters')
    d.proxy_weigh([access(far, 30, 'GET %s HTTP/1.1' % long_one, 444, 'curl/8.5.0')])
    check('proxy-payload' in kinds_of(far), '(new) the climb past the 120th character - not seen: %r' % kinds_of(far))
    check(blocked(far), '(new) ...and the one request at the bare address that carried it - let go: %r' % kinds_of(far))
    fresh()
    slash = '203.0.113.11'
    d.proxy_weigh([access(slash, 30, 'GET /static/..\\x5C..\\x5C..\\x5Cboot.ini HTTP/1.1', 404)])
    check('proxy-payload' in kinds_of(slash), '"..\\" as nginx writes it, \\x5C - not seen: %r' % kinds_of(slash))
    fresh()
    net = '203.0.113.12'
    d.proxy_weigh([access(net, 30, 'GET /(X(A))/a:%E2%80%A8Dim%20r=HttpContext.Current.Response HTTP/1.1', 404)])
    check('proxy-payload' in kinds_of(net), '(new) ASP.NET code written into the path - not seen: %r' % kinds_of(net))
    # ...the same, at the notification server, where it was answered 307
    fresh()
    nt = '203.0.113.13'
    d.full_weigh([full(nt, 30, path=long_one, status=307, host=NTFY, which='ntfy')])
    got = kinds_of(nt)
    check('proxy-payload' in got and 'proxy-aimed' in got and blocked(nt),
          '(new) the long climb at the notification server\'s own name - let go: %r' % got)
    # ...and the error log's request line
    fresh()
    er = '203.0.113.14'
    err = ('%s [error] 10#10: *5 open() "/srv/x" failed, client: %s, server: _, '
           'request: "GET %s HTTP/1.1", host: "192.0.2.1"' % (time.strftime('%Y/%m/%d %H:%M:%S', time.localtime(time.time() - 30)),
                                                         er, long_one))
    d.proxy_weigh_errors([err])
    check('proxy-payload' in kinds_of(er), '(new) the same climb in the error log - not seen: %r' % kinds_of(er))
    # what is kept and shown is still short
    fresh()
    d.proxy_weigh([access(far, 30, 'GET %s HTTP/1.1' % long_one, 444, 'curl/8.5.0')])
    rows = [x for x in d.anomaly_state() if x['ip'] == far]
    check(rows and all(len(str(k['kind'])) < 40 for k in rows[0]['kinds']), 'the card still reads')
    # a long path with nothing in it is still a page that is not there
    fresh()
    plain = '198.51.100.15'
    d.proxy_weigh([access(plain, 30, 'GET /files/%s.html HTTP/1.1' % ('abcdef' * 60), 404)])
    check('proxy-payload' not in kinds_of(plain) and not blocked(plain),
          'a long path that asks for nothing - read as a payload: %r' % kinds_of(plain))

    # 2. Asking to be passed on, with the whole address.
    print('2. "GET http://somebody-else/" - an open proxy being looked for')
    fresh()
    pr = '203.0.113.20'
    d.proxy_weigh([access(pr, 30, 'GET http://echo.example.org/ HTTP/1.1', 400, 'zmap-proxy-probe/1.0')])
    got = kinds_of(pr)
    check('proxy-open-proxy' in got, '(new) an absolute address in the request line - not seen: %r' % got)
    check(blocked(pr), '(new) ...asked by a tool that says it is a proxy probe - let go: %r' % got)
    fresh()
    pr2 = '198.51.100.21'
    d.proxy_weigh([access(pr2, 30, 'GET http://echo.example.org/ HTTP/1.1', 400)])
    check('proxy-open-proxy' in kinds_of(pr2) and not blocked(pr2),
          '(new) the same in a browser\'s agent: said, and on its own not a block: %r' % kinds_of(pr2))
    # two neighbours, the same second
    fresh()
    same = stamp(30)
    d.proxy_weigh([access('203.0.113.30', 30, 'CONNECT echo-a.example.org:443 HTTP/1.1', 400, '-', when=same),
                   access('203.0.113.31', 30, 'CONNECT echo-b.example.org:443 HTTP/1.1', 400, '-', when=same)])
    check(blocked('203.0.113.31'),
          '(new) two neighbours asking to be connected on in the same second - neither counted: %r'
          % kinds_of('203.0.113.31'))
    fresh()
    d.proxy_weigh([access('203.0.113.40', 30, 'CONNECT echo-a.example.org:443 HTTP/1.1', 400, '-')])
    d.proxy_weigh([access('198.51.100.40', 30, 'CONNECT echo-b.example.org:443 HTTP/1.1', 400, '-')])
    check(not blocked('198.51.100.40') and not blocked('203.0.113.40'),
          'two strangers in different streets, once each - kept out: %r' % kinds_of('198.51.100.40'))

    # 3. What the round asked for by name.
    print('3. the Vite dev server, shells left behind, an AI agent\'s keys, Nextcloud')
    fresh()
    vi = '203.0.113.50'
    d.proxy_weigh([access(vi, 30, 'GET /@id/__vite-browser-external:probe?import HTTP/1.1', 444)])
    check('proxy-exploit' in kinds_of(vi) and blocked(vi),
          '(new) Vite\'s virtual module, at the bare address - let go: %r' % kinds_of(vi))
    fresh()
    vc = '198.51.100.51'
    d.proxy_weigh([access(vc, 30, 'GET /@vite/client HTTP/1.1', 404)])
    check('proxy-fingerprint' in kinds_of(vc), '(new) "is this a Vite dev server" - not seen: %r' % kinds_of(vc))
    for n, path in enumerate(('/classwithtostring.php', '/wp-content/admin.php', '/alfa.php', '/images/images/cache.php')):
        fresh()
        ip = '203.0.113.%d' % (60 + n)
        d.proxy_weigh([access(ip, 30, 'GET %s HTTP/1.1' % path, 444)])
        check('proxy-exploit' in kinds_of(ip) and blocked(ip),
              '(new) a shell somebody else left, %s - let go: %r' % (path, kinds_of(ip)))
    for n, path in enumerate(('/.claude/.credentials.json', '/.codex/auth.json', '/.local/share/opencode/auth.json',
                              '/.streamlit/secrets.toml')):
        fresh()
        ip = '198.51.100.%d' % (70 + n)
        d.proxy_weigh([access(ip, 30, 'GET %s HTTP/1.1' % path, 404)])
        check('proxy-secret-hunt' in kinds_of(ip), '(new) an AI agent\'s keys, %s - not seen: %r' % (path, kinds_of(ip)))
    fresh()
    nc = '198.51.100.80'
    d.proxy_weigh([access(nc, 30, 'GET /status.php HTTP/1.1', 404)])
    check('proxy-fingerprint' in kinds_of(nc), '(new) Nextcloud\'s version page - not seen: %r' % kinds_of(nc))
    fresh()
    sp = '198.51.100.81'
    d.proxy_weigh([access(sp, 30, 'POST /stalker_portal/storage/rest.php?q=x HTTP/1.1', 444)])
    check('proxy-fingerprint' in kinds_of(sp), '(new) the IPTV middleware\'s portal - not seen: %r' % kinds_of(sp))

    # 4. A multipart body at a name this machine does not carry.
    print('4. a multipart body, closed with a 444')
    fresh()
    mp = '203.0.113.90'
    d.proxy_weigh([access(mp, 30, 'POST / HTTP/1.1', 444, '')])
    d.full_weigh([full(mp, 30, method='POST', path='/', status=444, host='mail.example.net', agent='',
                       ct='multipart/form-data; boundary=----x', clen='12770')])
    check('proxy-multipart' in kinds_of(mp) and blocked(mp),
          '(new) the same body posted once at a name not carried here - let go at 12 of 15: %r' % kinds_of(mp))
    fresh()
    mine = '203.0.113.91'
    d._friend_seen(mine, time.time() - 3600)
    d.proxy_weigh([access(mine, 30, 'POST / HTTP/1.1', 444)])
    d.full_weigh([full(mine, 30, method='POST', path='/', status=444, host='mail.example.net',
                       ct='multipart/form-data; boundary=----x', clen='900')])
    check(not blocked(mine), 'a caller of the house posting a form at a stale name - kept out: %r' % kinds_of(mine))

    # 5. A credential checker at the house's own topic.
    print('5. a credential checker, once, at the notification server')
    fresh()
    kf = '203.0.113.100'
    d.full_weigh([full(kf, 30, path='/house-topic', status=404, host=NTFY, which='ntfy',
                       agent='kingfisher-scanner/5.0.1 Mozilla/5.0')])
    check('proxy-leak-check' in kinds_of(kf) and blocked(kf),
          '(new) a Kingfisher at the house\'s own topic, once - let go at 8 of 15: %r' % kinds_of(kf))

    # 6. Tools that name themselves.
    print('6. tools naming themselves, or the CVE they carry')
    for n, agent in enumerate(('gravity-cve-2026-0001-async/1.0', 'opendir-credhunt/gen2', 'RouterHub-SecurityScan/1.0',
                               'CGrab/v8.0')):
        fresh()
        ip = '198.51.100.%d' % (110 + n)
        d.proxy_weigh([access(ip, 30, 'GET / HTTP/1.1', 444, agent)])
        check('proxy-scanner' in kinds_of(ip), '(new) %s - not seen as a tool: %r' % (agent, kinds_of(ip)))
    check(not zigmon.Daemon._scanning_tool(BROWSER), 'a browser is not a tool')
    check(not zigmon.Daemon._scanning_tool('ntfy/1.9.0 (build 11; iOS 27.3.1)'), 'the phone\'s app is not a tool')

    # 7. The house.
    print('7. the house is left alone')
    fresh()
    pub = '203.0.113.120'
    d.full_weigh([full(pub, 30, path='/house-topic/publish?message=' + 'union%20select%20' * 12 + '/etc/passwd',
                       status=200, host=NTFY, which='ntfy', agent='Python-urllib/3.14', auth='Basic *')])
    check(not kinds_of(pub), '(new) the house publishing at the notification server, whatever its message says - '
                             'weighed: %r' % kinds_of(pub))
    fresh()
    poll = '203.0.113.121'
    d.full_weigh([full(poll, 30, path='/house-topic/json?poll=1&since=' + 'a' * 300, status=200, host=NTFY,
                       which='ntfy', agent='ntfy/1.9.0 (build 11; iOS 27.3.1)', auth='Bearer *')])
    check(not kinds_of(poll), 'a phone polling its topic - weighed: %r' % kinds_of(poll))
    fresh()
    phone = '192.168.1.20'
    d.proxy_weigh([access(phone, 30, 'GET %s HTTP/1.1' % long_one, 444)])
    check(not blocked(phone), 'an address at home - kept out: %r' % kinds_of(phone))
    fresh()
    acme = '198.51.100.130'
    d.proxy_weigh([access(acme, 30, 'GET /.well-known/acme-challenge/%s HTTP/1.1' % ('Ab9' * 30), 444)])
    check(not kinds_of(acme), 'a certificate being proved - weighed: %r' % kinds_of(acme))
finally:
    shutil.rmtree(str(W), ignore_errors=True)

print('review597_proxy: %s' % ('%d failed' % len(bad) if bad else 'all good'))
os._exit(1 if bad else 0)
