"""Bug hunt round 3: the page's relay passes a device id and a reading's name on as they are.

index.php cut the Overview charts' list of devices down to ASCII letters, digits and a few signs before handing it to
the daemon. A device id is "sensor:<its name>" (and "shellies:<name>", "mqtt:<name>"), and a name may hold a space or
a letter with a diacritic: "sensor:Obývák" went on as "sensor:Obvk", was found nowhere, and the thermometer was left
off the Overview's temperature chart. The History tab's keys were cut the same way. Only control characters go now;
the rest is percent-encoded on the way, as before.

    python3 test/hunt3_relay_chars.py < /dev/null

Ports 20941-20942. Every name here is made up.
"""
import json
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-relaychars-'))
API_PORT, PHP_PORT = 20941, 20942
bad = []
PROCS = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'weather': False, 'debug': 0, 'blacklist': 0, 'public_view': True, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
try:
    d = zigmon.Daemon()
    d.notify = lambda *a, **k: None
    SENSOR = 'sensor:Obývák (sever)'
    d.store.upsert_device({'id': SENSOR, 'name': 'Obývák (sever)', 'source': 'shelly', 'kind': 'wifi', 'exposes': {}})
    d.store.upsert_device({'id': 'mqtt:meter', 'name': 'meter', 'source': 'mqtt', 'kind': 'wifi', 'exposes': {}})
    now = int(time.time())
    for i in range(5):
        d.store.store_sample(SENSOR, now - 600 + i * 60, {'tC': 21.0 + i})
        d.store.store_sample('mqtt:meter', now - 600 + i * 60, {'Power Factor': 0.9})
    d.store.flush()
    api = zigmon.ApiServer(d)
    api.start()
    shutil.copytree(HERE / 'web', W / 'web')
    api_php = (W / 'web' / 'zigmon-api.php').read_text()
    api_php = api_php.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    api_php = api_php.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (W / 'web' / 'zigmon-api.php').write_text(api_php)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(W / 'web' / 'index.php')], cwd=str(W / 'web'),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    PROCS.append(php)
    for _ in range(50):
        try:
            socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)

    def page(query):
        with urllib.request.urlopen('http://127.0.0.1:%d/index.php?api=%s' % (PHP_PORT, query), timeout=30) as r:
            return json.loads(r.read())

    print('the Overview charts, by the relay')
    items = urllib.parse.quote('%s|tC;mqtt:meter|Power Factor' % SENSOR)
    R = page('history-multi&items=%s&range=24h&points=400' % items)
    series = R.get('series') or {}
    check(series.get(SENSOR), 'a sensor whose name has a diacritic and a space: %r' % str(R)[:300])
    check(series.get('mqtt:meter'), 'a reading whose name has a space: %r' % list(series))
    print('the History tab, by the relay')
    R = page('history&device=mqtt%%3Ameter&keys=%s&range=24h&points=600' % urllib.parse.quote('Power Factor'))
    check(R.get('keys') == ['Power Factor'] and R.get('rows'), 'its key as it is: %r' % str(R)[:300])
    print('a control character is still taken out')
    R = page('history-multi&items=%s&range=24h' % urllib.parse.quote('%s|t\x01C' % SENSOR))
    check((R.get('series') or {}).get(SENSOR), 'the key with a control character in it: %r' % str(R)[:300])
finally:
    for p_ in PROCS:
        p_.terminate()
    shutil.rmtree(str(W), ignore_errors=True)

if bad:
    print('FAILED: %d' % len(bad))
    sys.exit(1)
print('all good')
