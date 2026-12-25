#!/usr/bin/env python3
"""5.62: what the firewall lets in for the TVs and the ESP32 gateways.

A Samsung or LG TV answers ZIGMon's SSDP search by unicast FROM port 1900 to the port the
search went out of - not an answer conntrack knows, so INPUT dropped it and the search found
nothing. A gateway that tells ZIGMon its address (PROTOCOL.md 15.3) POSTs to 443 from its own
address, which the page lists' networks need not cover. The mDNS answers serve the gateways'
and the Apple TVs' legacy-unicast questions too. And a house with none of these sees nothing new.

    python3 test/review562_fw_inbound.py < /dev/null
"""
import importlib.util
import json
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-review562fw-'))
sys.path.insert(0, str(HERE))
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

spec = importlib.util.spec_from_file_location('zigmon_root_t', str(HERE / 'deploy' / 'zigmon_root.py'))
root = importlib.util.module_from_spec(spec)
spec.loader.exec_module(root)

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


BASE_KEYS = ['ssh', 'icmp', 'dhcpv6', 'web', 'mqtt', 'mdns']
OLD_MDNS_WHY = ('udp 5353: how a Shelly box on the network is found by its name - questions to port 5353 '
                'and the answers from it')
PRIV4 = [n for n in zigmon.MDNS_ANSWER_FROM if ':' not in n]

zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': 21711, 'token_file': str(W / 'token'),
                      'plugs': [], 'sensors': [], 'weather': False, 'state_dir': str(W), 'sensor_listen': False})
d = zigmon.Daemon()


def item(key):
    return next((x for x in d.fw_auto() if x['key'] == key), None)


def tvs(*rows):
    d.store.set_meta('samsung_tvs', json.dumps([dict(r, id='%012x' % (i + 1)) for i, r in enumerate(rows)]))


def gws(*rows):
    d.store.set_meta('esp_gateways', json.dumps([dict(r, id='a1b2c3d4e5%02x' % i) for i, r in enumerate(rows)]))


def fw(on=False, off=()):
    d.store.set_meta('firewall', json.dumps({'on': on, 'off': list(off), 'rules': []}))


def every_backend(rules, sport=None, port='443'):
    for r in rules:
        c = root.fw_rule_checked(r)
        a = root.fw_args(c)
        rr = root.rich(c, 0)
        if sport:
            check('--sport %s' % sport in a and '--dport' not in a and '-p udp' in a and '-s ' in a,
                  'iptables: %s' % a)
            check(len(rr) == 1 and 'source-port port="%s" protocol="udp"' % sport in rr[0]
                  and 'source address=' in rr[0], 'firewalld: %r' % rr)
        else:
            check('--dport %s' % port in a and '-s %s' % c['source'] in a and '-p tcp' in a, 'iptables: %s' % a)
            check(len(rr) == 1 and 'port port="%s" protocol="tcp"' % port in rr[0], 'firewalld: %r' % rr)


try:
    # -- a house without TVs or gateways: nothing new ----------------------------------------
    plain = d.fw_auto()
    check([x['key'] for x in plain] == BASE_KEYS, 'a plain house got %r' % [x['key'] for x in plain])
    check(item('mdns')['why'] == OLD_MDNS_WHY, 'the mDNS words changed: %r' % item('mdns')['why'])
    out = d.fw_rules_out()
    check(not [r for r in out if r.get('sport') == '1900' or r.get('port') == '443'],
          'a plain house is handed new rules: %r' % out)

    # -- SSDP answers: once a Samsung or LG TV is there ---------------------------------------
    tvs({'brand': 'apple', 'host': '192.168.1.60'})
    check(item('ssdp') is None, 'an Apple TV alone (mDNS) lets SSDP answers in')
    check('Apple TV' in item('mdns')['why'], 'the mDNS words do not say the Apple TV: %r' % item('mdns')['why'])
    check(any(r.get('sport') == '5353' for r in item('mdns')['rules']), 'the Apple TV\'s mDNS answers are not let in')
    for brand in ('samsung', 'lg'):
        tvs({'brand': brand, 'host': '192.168.1.50'})
        it = item('ssdp')
        check(it is not None and it['on'], 'a %s TV: no SSDP answers item' % brand)
        if it:
            check(all(r['proto'] == 'udp' and r.get('sport') == '1900' and not r['port'] and r['action'] == 'accept'
                      for r in it['rules']), 'the SSDP rules: %r' % it['rules'])
            check(sorted(r['source'] for r in it['rules']) == sorted(PRIV4) and {r['family'] for r in it['rules']} == {4},
                  'SSDP answers are let in from beyond the private networks: %r' % [r['source'] for r in it['rules']])
            every_backend(it['rules'], sport='1900')
            check([r for r in d.fw_rules_out() if r.get('sport') == '1900'] == it['rules'],
                  'the SSDP answers are not among the rules root is handed')
    # off by its switch: its rules go
    fw(True, ['ssdp'])
    check(not item('ssdp')['on'] and not [r for r in d.fw_rules_out() if r.get('sport') == '1900'],
          'SSDP answers switched off are still handed to root')
    fw()
    # an older helper: never a sport rule it would read as all of UDP
    old = W / 'zigmon_root.py'
    old.write_text('# a helper from before 5.53.3\n')
    real_helper = d.helper_file
    d.helper_file = lambda name: old
    d.__dict__.pop('_fw_sport', None)
    check(item('ssdp') is None, 'an older helper is handed the SSDP answers')
    d.helper_file = real_helper
    d.__dict__.pop('_fw_sport', None)

    # -- the first search, before any TV is there --------------------------------------------
    tvs()
    check(item('ssdp') is None, 'no TV, never searched: SSDP answers let in')
    asked = []
    d.root_installed = lambda: True
    d.root_apply = lambda pem=None, quiet=False: asked.append(quiet)
    real_ssdp = zigmon.tv_ssdp
    zigmon.tv_ssdp = lambda *a, **k: {}
    try:
        # the firewall left alone: marked, root not asked, nothing said
        r = d.tv_discover(0.5)
        check(item('ssdp') is not None and not asked and 'firewall' not in r,
              'a search with the firewall left alone: %r %r' % (asked, r))
        d.store.set_meta('tv_ssdp_used', '')
        fw(True)
        r = d.lg_discover(0.5)
        check(asked == [True] and 'search again' in (r.get('firewall') or ''),
              'the first search with zigmon looking after the firewall: %r %r' % (asked, r))
        r = d.tv_discover(0.5)
        check(asked == [True] and 'firewall' not in r, 'root asked again on the next search: %r %r' % (asked, r))
    finally:
        zigmon.tv_ssdp = real_ssdp
    fw()
    d.store.set_meta('tv_ssdp_used', '')
    check(item('ssdp') is None, 'the mark taken away, SSDP answers still let in')

    # -- ESP32 gateways: mDNS for finding them again; 443 for the ones that announce -------------
    gws({'address': '192.168.50.8', 'announce': False})
    check(item('espannounce') is None, 'a gateway that does not announce opens 443')
    check('ESP32 gateway' in item('mdns')['why'] and item('mdns')['on'],
          'the mDNS item does not say the gateways: %r' % item('mdns')['why'])
    check(any(r.get('sport') == '5353' for r in item('mdns')['rules']), 'the gateways\' mDNS answers are not let in')
    gws({'address': '192.168.50.7', 'announce': True},
        {'address': '192.168.50.8', 'announce': False},
        {'address': '192.168.50.9', 'announce': True, 'enabled': False},
        {'address': '[fd00::5]:8443', 'announce': True},
        {'address': 'zigmon-gw-d4e5f6.local', 'announce': True},
        {'address': '192.168.50.7:443', 'announce': True})
    it = item('espannounce')
    check(it is not None and it['on'], 'announcing gateways: no item')
    if it:
        got = sorted((r['family'], r['source']) for r in it['rules'])
        check(got == [(4, '192.168.50.7'), (6, 'fd00::5')], 'the announcing gateways\' hosts: %r' % got)
        check(all(r['proto'] == 'tcp' and r['port'] == '443' and not r.get('sport') for r in it['rules']),
              'the announce rules: %r' % it['rules'])
        every_backend(it['rules'])
        check('gateways' in it['why'], 'its words: %r' % it['why'])
    fw(True, ['espannounce'])
    check(not [r for r in d.fw_rules_out() if r.get('source') in ('192.168.50.7', 'fd00::5')],
          'the announce rules switched off are still handed to root')
    fw()
    gws({'address': '192.168.50.7', 'announce': True})
    check([r['source'] for r in item('espannounce')['rules']] == ['192.168.50.7'], 'one gateway: %r'
          % item('espannounce')['rules'])
    # -- (5.90.1) the audio of an ESP32-WROOM-32: its plain-HTTP port, from such gateways only -------------
    gws({'address': '192.168.50.20', 'board': 'esp32-wroom32'},
        {'address': '192.168.50.21', 'board': 'esp32s3'},
        {'address': '192.168.50.22', 'board': 'esp32-wroom32', 'enabled': False},
        {'address': 'zigmon-gw-aabbcc.local', 'board': 'esp32-wroom32'})
    zigmon.CONFIG.update({'audio': False, 'audio_url': '', 'audio_http_port': 8008})
    check(item('audiohttp') is None, 'the Audio tab off, its port let in')
    zigmon.CONFIG['audio'] = True
    it = item('audiohttp')
    check(it is not None and it['on'], 'a WROOM-32 with the Audio tab on: no firewall item')
    if it:
        got = sorted((r['family'], r['proto'], r['port'], r['source']) for r in it['rules'])
        check(got == [(4, 'tcp', '8008', '192.168.50.20')], 'the audio rules: %r' % got)
        every_backend(it['rules'], port='8008')
        check('8008' in it['why'] and 'one-use token' in it['why'], 'its words: %r' % it['why'])
    zigmon.CONFIG['audio_http_port'] = 8010
    check([r['port'] for r in (item('audiohttp') or {}).get('rules', [])] == ['8010'], 'another port not followed')
    zigmon.CONFIG['audio_url'] = 'https://zigmon.example'
    check(item('audiohttp') is None, 'an audio_url of its own, and the plain port still let in')
    zigmon.CONFIG.update({'audio_url': '', 'audio_http_port': 8008})
    fw(True, ['audiohttp'])
    check(not [r for r in d.fw_rules_out() if r.get('source') == '192.168.50.20'],
          'the audio rules switched off are still handed to root')
    fw()
    gws({'address': '192.168.50.21', 'board': 'esp32s3'})
    check(item('audiohttp') is None, 'no WROOM-32, the audio port still let in')
    zigmon.CONFIG['audio'] = False
    gws()
    check([x['key'] for x in d.fw_auto()] == BASE_KEYS, 'the gateways gone, items stay: %r'
          % [x['key'] for x in d.fw_auto()])

    # -- the dashboard shows where an answer comes from ----------------------------------------
    page = (HERE / 'web' / 'index.php').read_text()
    check("(r.sport ? ' from port ' + r.sport : '')" in page, 'the firewall card does not say the source port')
    check('r.firewall' in page, 'the TV search does not say what the firewall is doing')
finally:
    try:
        d.store.close()
    except Exception:                                    # noqa: BLE001
        pass
    shutil.rmtree(W, ignore_errors=True)
print('review562_fw_inbound: ' + ('all good' if not bad else '%d FAILED' % len(bad)))
sys.exit(1 if bad else 0)
