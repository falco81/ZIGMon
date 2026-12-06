#!/usr/bin/env python3
"""(5.70.1) What the broker must allow: every prefix ZIGMon listens on, not only the ones it sends commands down.

A Shelly switched over HTTP still reports its state on its own MQTT prefix, and ZIGMon subscribes to it
(topics()). The ACL review only asked for the prefixes of boxes switched over MQTT - so a broker whose ACL let
ZIGMon read none of them (the subscription dropped without a word, every change heard only at the next poll)
was "all covered". Now:

  * each plug's and sensor's prefix: read for ZIGMon, readwrite for the boxes' user;
  * <prefix>/rpc and zigmon/rpc only where commands go over MQTT;
  * a feed set in extra_topics (shellies/#): read for ZIGMon;
  * an ACL that has them all is all covered; "Add them for me" adds exactly what is missing.

    python3 test/review5701_acl.py < /dev/null

Every name here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-acl-'))
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': 20720, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0,
    'mqtt_username': 'zigmon', 'plug_mqtt_user': 'plug', 'extra_topics': ['shellies/#'], 'base_topic': 'zigbee2mqtt'})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'Light-Hall', 'host': '10.9.9.1', 'switch_id': 0, 'kind': 'plug', 'mqtt_name': 'light-hall', 'enabled': True},
    {'name': 'Plug-Desk', 'host': '10.9.9.2', 'switch_id': 0, 'kind': 'plug', 'mqtt_name': 'plug-desk', 'mqtt': True,
     'enabled': True},
    {'name': 'Plug-Quiet', 'host': '10.9.9.3', 'switch_id': 0, 'kind': 'plug', 'enabled': True}], 'sensors': []}))
d.reload_devices()

acl = W / 'acl'
acl.write_text('user zigmon\ntopic read zigbee2mqtt/#\ntopic write zigbee2mqtt/+/set\ntopic readwrite zigmon/#\n'
               'topic read shellies/#\n\nuser plug\ntopic readwrite plug-desk/#\ntopic write zigmon/rpc\n')
r = d.acl_review(str(acl))
lines = {(w['user'], w['access'], w['topic']) for w in r['wanted']}
miss = {(w['user'], w['access'], w['topic']) for w in r['missing']}
check(('zigmon', 'read', 'light-hall/#') in lines and ('plug', 'readwrite', 'light-hall/#') in lines,
      'a box switched over HTTP: ZIGMon reads its prefix, the box writes it: %r' % sorted(lines))
check(('zigmon', 'write', 'light-hall/rpc') not in lines, 'no command line for it - nothing is sent there')
check(('zigmon', 'write', 'plug-desk/rpc') in lines and ('plug', 'write', 'zigmon/rpc') in lines,
      'a box switched over MQTT: its commands and their answers')
check(('zigmon', 'read', 'shellies/#') in lines, 'a feed in extra_topics')
check(not any('Plug-Quiet' == w.get('plug') for w in r['wanted']), 'a box with no MQTT name asks for nothing')
check(miss == {('zigmon', 'read', 'light-hall/#'), ('plug', 'readwrite', 'light-hall/#'),
               ('zigmon', 'read', 'plug-desk/#'), ('zigmon', 'write', 'plug-desk/rpc')},
      'what is missing, and only that: %r' % sorted(miss))
zigmon.Daemon.broker_reload = lambda self: (True, 'told')
ok, said = d.acl_mend(str(acl))
r2 = d.acl_review(str(acl))
check(ok and not r2['missing'], 'added for me: all covered after - %r %r' % (said, r2['missing']))
text = acl.read_text()
check(text.count('user zigmon') == 1 and text.count('user plug') == 1 and 'topic read light-hall/#' in text,
      'into each user\'s own block, nothing else touched')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
