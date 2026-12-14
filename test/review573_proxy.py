#!/usr/bin/env python3
"""5.73: what the front server's logs of 4-14 December 2026 said about the
weighing of break-ins, and what was changed for it. Every check marked
"(new)" fails on 5.72; the rest say what is left alone still is.

    python3 test/review573_proxy.py

Every address is from the documentation ranges (192.0.2.0/24,
198.51.100.0/24, 203.0.113.0/24, 2001:db8::/32) - except 192.0.80.60, which
stands for one of Automattic's own servers and is in its published range on
purpose. Every name and agent is made up or a public tool's own; none of it is
from the logs. No network, no broker, no web server.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-review573-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    else:
        print('  ok: ' + what.split(' - ')[0])
    return ok


sys.path.insert(0, os.environ.get('REVIEW573_DAEMON') or str(HERE))
sys.argv = ['zigmon']
import zigmon                                           # noqa: E402

zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': 20240, 'api_host': '127.0.0.1',
                      'token_file': str(W / 'token'), 'pin': '', 'plugs': [], 'sensors': [],
                      'mqtt_host': '', 'log_file': '', 'log_to_journal': False,
                      'state_dir': str(W / 'state'), 'never_block': '', 'block_ladder': '',
                      'block_private': 'gently', 'block_mode': 'temporary', 'blacklist': 1,
                      'block_score': 15, 'block_sensitivity': 'normal', 'feeds_ban': 0, 'feeds': '',
                      'feeds_weight': 3, 'intel_shodan': 0, 'intel_on_block': 0,
                      'mikrotik_host': '', 'mikrotik_list': '', 'trusted_proxies': '', 'proxy_host': '',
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
TAP = 'tap.example.net'
BROWSER = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/141.0'
PHONE = 'BackgroundShortcutRunner/3607.0.2 CFNetwork/3860.100.1 Darwin/25.0.0'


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


def access(ip, ago, request, status, agent=BROWSER):
    """One line of the one-tap road's access log, as nginx writes it."""
    return '%s - - [%s] "%s" %d 0 "-" "%s"' % (ip, stamp(ago), request, status, agent)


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


def alert(ip, ago, signature, severity=2, category='Misc Attack', answered=False, sid=2400001):
    return json.dumps({
        'timestamp': time.strftime('%Y-%m-%dT%H:%M:%S.000000+0000', time.gmtime(time.time() - ago)),
        'event_type': 'alert', 'src_ip': ip, 'src_port': 40000, 'dest_ip': '10.9.0.2', 'dest_port': 443,
        'proto': 'TCP', 'flow': {'pkts_toserver': 3 if answered else 1, 'pkts_toclient': 2 if answered else 0},
        'alert': {'severity': severity, 'signature': signature, 'category': category,
                  'signature_id': sid, 'rev': 1}}, separators=(',', ':'))


def kinds_of(ip):
    rows = [x for x in d.anomaly_state() if x['ip'] == ip]
    return [k['kind'] for k in (rows[0]['kinds'] if rows else [])]


def blocked(ip):
    return d.store.blocked_until(ip) is not None


try:
    # 1. One request that says three things.
    print('1. a break-in asked for at the bare address, by a tool that names itself')
    fresh()
    zg = '203.0.113.10'
    d.proxy_weigh([access(zg, 30, 'GET /owa/auth/logon.aspx HTTP/1.1', 444, 'Mozilla/5.0 zgrab/0.x')])
    got = kinds_of(zg)
    check('proxy-exploit' in got and 'proxy-wrong-name' in got and 'proxy-scanner' in got,
          '(new) the 444 and the tool\'s name - not written down beside the break-in: %r' % got)
    check(blocked(zg), '(new) ProxyShell\'s login page at the bare address, as zgrab - let go at 8 of 15')
    fresh()
    for n, request in enumerate(('GET /.git/config HTTP/1.1', 'GET /.env HTTP/1.1',
                                 'GET /developmentserver/metadatauploader HTTP/1.1',
                                 'GET /cgi-bin/luci/;stok=/locale HTTP/1.1')):
        ip = '203.0.113.%d' % (20 + n)
        d.proxy_weigh([access(ip, 30, request, 444)])
        check(blocked(ip), '(new) %s once, at the bare address - let go: %r' % (request.split(' H')[0], kinds_of(ip)))

    # 2. A break-in and something else, from two readings.
    print('2. a break-in in the access log, and plain HTTP at the TLS port in the full log')
    fresh()
    two = '198.51.100.30'
    d.proxy_weigh([access(two, 30, 'GET /manager/html HTTP/1.1', 400, 'Mozilla/5.0 zgrab/0.x')])
    d.full_weigh([full(two, 30, path='/manager/html', status=400, agent='Mozilla/5.0 zgrab/0.x',
                       host='192.0.2.1', scheme='http')])
    check(blocked(two), '(new) Tomcat\'s manager, in plain HTTP at the TLS port - let go: %r' % kinds_of(two))

    # 3. What one sign alone still is.
    print('3. one sign on its own is still not a block')
    fresh()
    one = '198.51.100.40'
    d.proxy_weigh([access(one, 30, 'GET /.git/config HTTP/1.1', 400)])
    check(not blocked(one), 'a single .git/config and nothing else said about it - is a block now: %r' % kinds_of(one))
    fresh()
    knock = '198.51.100.41'
    d.proxy_weigh([access(knock, 30, 'GET / HTTP/1.1', 444)])
    check(not blocked(knock), 'one look at the bare address - is a block now: %r' % kinds_of(knock))
    fresh()
    zmap = '198.51.100.42'
    d.proxy_weigh([access(zmap, 30, 'GET / HTTP/1.1', 444, 'Mozilla/5.0 zgrab/0.x')])
    check(not blocked(zmap), 'a named scanner opening the front page - is a block now: %r' % kinds_of(zmap))
    # ...and "forgiving" still asks for more
    fresh()
    zigmon.CONFIG['block_sensitivity'] = 'forgiving'
    soft = '198.51.100.43'
    d.proxy_weigh([access(soft, 30, 'GET /.git/config HTTP/1.1', 444)])
    check(not blocked(soft), 'forgiving - one .git/config at the bare address is a block: %r' % kinds_of(soft))
    zigmon.CONFIG['block_sensitivity'] = 'normal'

    # 4. A borrowed agent.
    print('4. "Jetpack" and "WordPress.com" are believed from Automattic only')
    fresh()
    fake = '203.0.113.50'
    d.proxy_weigh([access(fake, 30, 'POST /xmlrpc.php HTTP/1.1', 444, 'Jetpack/12.1; WordPress/6.3')])
    check('proxy-exploit' in kinds_of(fake) and blocked(fake),
          '(new) the WordPress round in Jetpack\'s agent, from anywhere - let off: %r' % kinds_of(fake))
    fresh()
    fake2 = '203.0.113.51'
    d.full_weigh([full(fake2, 30, method='POST', path='/xmlrpc.php', status=444, agent='WordPress.com; https://wordpress.com',
                       host=NTFY, which='ntfy')])
    check('proxy-exploit' in kinds_of(fake2),
          '(new) the same, read from the full log - let off: %r' % kinds_of(fake2))
    fresh()
    real = '192.0.80.60'
    d.proxy_weigh([access(real, 60, 'POST /xmlrpc.php HTTP/1.1', 444,
                          'Jetpack by WordPress.com (Jetpack 12.0; WordPress 6.4)')])
    check('proxy-exploit' not in kinds_of(real) and not blocked(real),
          'WordPress.com\'s own server - weighed as a break-in: %r' % kinds_of(real))

    # 5. The house.
    print('5. the house is left alone')
    fresh()
    phone = '192.168.1.20'
    d.proxy_weigh([access(phone, 30, 'GET /.git/config HTTP/1.1', 444, 'Mozilla/5.0 zgrab/0.x')])
    check(not blocked(phone), 'an address at home - kept out: %r' % kinds_of(phone))
finally:
    shutil.rmtree(str(W), ignore_errors=True)

print('review573_proxy: %s' % ('%d failed' % len(bad) if bad else 'all good'))
os._exit(1 if bad else 0)
