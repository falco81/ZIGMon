#!/usr/bin/env python3
"""The ntfy topics are secrets, and a viewer - or anybody, with the view public - is never given one.

Each check failed on 5.96.3:

  * the object view of the settings (GET /api/object?ref=settings:settings) and a message preview of
    {Settings.notify_ntfy} handed the notification topic over whole to anybody the dashboard is shown to
    (the status already said "(kept)" for it): whoever has that address reads every notification;
  * the presence topic saved on the dashboard (Wi-Fi presence) is kept in the Wi-Fi settings, not in
    config.json - and the status's wifi_config carried it whole to every viewer. Its messages are
    "<state> <a person's token>", so reading the topic hands out the tokens a phone reports with.

...and what held: an administrator still sees both topics.

    PYTHONNOUSERSITE=1 python3 test/sec_ntfy_topics.py < /dev/null
"""
import json
import os
import shutil
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(os.environ.get('ZIGMON_HUNT_HERE') or Path(__file__).resolve().parent.parent)
W = Path(tempfile.mkdtemp(prefix='zigmon-sec-ntfy-'))
API_PORT = 19961
bad = []
NOTIFY = 'https://ntfy.sh/zq-notify-topic-7f3a9c'
PRESENCE = 'https://ntfy.sh/zq-presence-topic-4b8e21'


def check(ok, what):
    print('  %s: %s' % ('ok' if ok else 'FAILED', what))
    if not ok:
        bad.append(what)


def finish():
    shutil.rmtree(str(W), ignore_errors=True)
    print('sec_ntfy_topics: %s' % ('%d failed' % len(bad) if bad else 'all good'))
    sys.stdout.flush()
    os._exit(1 if bad else 0)


sys.path.insert(0, str(HERE))
sys.argv = ['zigmon']
import zigmon                                           # noqa: E402

zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1',
                      'token_file': str(W / 'run' / 'api-token'), 'pin': '', 'plugs': [], 'sensors': [],
                      'mqtt_host': '', 'log_file': str(W / 'zigmon.log'), 'log_to_journal': False,
                      'state_dir': str(W / 'state'), 'public_view': True, 'notify_ntfy': NOTIFY})
(W / 'state').mkdir()
try:
    d = zigmon.Daemon()
    api = zigmon.ApiServer(d)
    api.start()
    time.sleep(0.3)
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('petr', 'viewer', 'petr pass 12', must_change=False, quiet=True)
    d.save_wifi_config({'presence_ntfy': PRESENCE})
except Exception as e:                                  # noqa: BLE001
    check(False, 'the daemon could not be started: %s' % e)
    finish()


def call(path, body=None, sess=None):
    h = {'X-Zigmon-Client': '192.168.40.10'}
    if body is not None:
        h.update({'X-Zigmon-Token': d.token, 'Content-Type': 'application/json'})
    if sess:
        h['X-Zigmon-Session'] = sess
    r = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                               data=None if body is None else json.dumps(body).encode())
    try:
        with urllib.request.urlopen(r, timeout=60) as x:
            return x.status, x.read().decode('utf-8', 'replace')
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode('utf-8', 'replace')


try:
    owner = json.loads(call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1]).get('token')
    viewer = json.loads(call('/api/auth/login', {'name': 'petr', 'password': 'petr pass 12'})[1]).get('token')
    check(owner and viewer, 'the accounts of the test sign in')
    topic_n = NOTIFY.rsplit('/', 1)[1]
    topic_p = PRESENCE.rsplit('/', 1)[1]
    for who, sess in (('nobody signed in', None), ('a viewer', viewer)):
        print('as %s' % who)
        st, text = call('/api/status', sess=sess)
        check(st == 200 and topic_n not in text, 'the status does not carry the notification topic')
        check(st == 200 and topic_p not in text, 'the status does not carry the presence topic (wifi_config)')
        st, text = call('/api/object?ref=settings:settings', sess=sess)
        check(st == 200 and topic_n not in text, 'the object view of the settings does not carry the notification topic')
        st, text = call('/api/message-preview?title=t&text=' + urllib.parse.quote('{Settings.notify_ntfy}'), sess=sess)
        check(st == 200 and topic_n not in text, 'a message preview does not fill in the notification topic')
    print('as an administrator')
    st, text = call('/api/status', sess=owner)
    check(st == 200 and topic_n in text and topic_p in text, 'the administrator\'s status has both topics')
    st, text = call('/api/object?ref=settings:settings', sess=owner)
    check(st == 200 and topic_n in text, 'the administrator\'s object view has the notification topic')
except Exception as e:                                  # noqa: BLE001
    check(False, 'the test broke: %s: %s' % (type(e).__name__, e))
finish()
