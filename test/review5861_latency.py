"""(5.86.1) The reaction path from a button or a sensor to a plug or a light - nothing on it waits, nothing is lost:

  * "this message is the broker's retained replay" is the broker thread's own: set as a plain attribute, a press from
    an ESP32 gateway, a webhook or a poll on another thread during the retained flood after a reconnect was taken for
    a replay and dropped;
  * the first presses from several threads at once make one queue and one worker (two made two, and a press was lost);
  * a scene that toggles several plugs and lights decides from what was just asked of them, not the state from before
    a command still on its way (a quick second press decided the same again and did nothing);
  * a toggle of a plug with a command to it still on its way goes through set_plug_output (its lock, its count),
    not as a bare HTTP Switch.Toggle beside it;
  * an ESP32 gateway's commands and its events each go on one kept connection, not a TLS handshake each (some
    hundreds of ms on the ESP32 before every command and every batch of presses); a second command while one is out
    goes on its own connection.

    python3 test/review5861_latency.py < /dev/null

No ports. Every name and address here is made up.
"""
import json
import shutil
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-lat5861-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
try:
    d = zigmon.Daemon()
    print('the retained flag is the broker thread\'s own')
    seen = {}
    go = threading.Event()

    def broker():
        d._retained_msg = True
        go.set()
        time.sleep(0.3)
        seen['broker'] = d._retained_msg
        d._retained_msg = False

    def gateway():
        go.wait(2)
        seen['gateway'] = d._retained_msg
    a, b = threading.Thread(target=broker), threading.Thread(target=gateway)
    a.start(); b.start(); a.join(); b.join()
    check(seen.get('broker') is True and seen.get('gateway') is False, 'per thread: %r' % seen)
    check(getattr(d, '_retained_msg', None) is False, 'read with getattr as before')

    print('the first presses from several threads: one queue, none lost')
    got = []
    d.bindings = lambda: [{'enabled': True, 'device': 'btn', 'action': 'single', 'plug': 'x'}]
    d._fire_bindings_now = lambda hits, name, action: got.append(name)
    zigmon.CONFIG['binding_debounce_ms'] = 0
    start = threading.Barrier(12)

    def press(i):
        start.wait()
        d.fire_bindings('btn', 'b%d' % i, 'single')
    ts = [threading.Thread(target=press, args=(i,)) for i in range(12)]
    [t.start() for t in ts]; [t.join() for t in ts]
    deadline = time.time() + 5
    while len(got) < 12 and time.time() < deadline:
        time.sleep(0.05)
    workers = [t for t in threading.enumerate() if t.name == 'presses']
    check(len(got) == 12 and len(workers) == 1, '12 presses, %d acted on, %d workers' % (len(got), len(workers)))

    print('an ESP32 gateway: kept connections')
    gw = 'a1b2c3d4e5f6'
    d.store.set_meta('esp_gateways', json.dumps([{'id': gw, 'name': 'Shed', 'address': '10.9.8.7', 'enabled': True,
        'key': '00' * 32, 'fingerprint': 'ab' * 32,
        'described': {'modules': [{'id': 'gpio', 'enabled': True, 'entities': [
            {'id': 'gpio.lamp', 'name': 'Lamp', 'type': 'switch', 'actions': ['on', 'off', 'toggle']}]}]}}]))
    keeps = []

    def call(row, method, path, obj=None, timeout=None, raw=None, keep=None):
        keeps.append(keep)
        if len(keeps) == 2:                    # a command out while another one comes
            d.esp_command(gw, 'gpio.lamp', 'off', 'test')
        return 200, {'job': 'j1'}
    d._esp_call = call
    ok1 = d.esp_command(gw, 'gpio.lamp', 'on', 'test')
    ok2 = d.esp_command(gw, 'gpio.lamp', 'on', 'test')
    check(ok1[0] and ok2[0], 'the commands asked: %r %r' % (ok1, ok2))
    check(len(keeps) == 3 and isinstance(keeps[0], zigmon.EspKeep) and keeps[1] is keeps[0] and keeps[2] is None,
          'one kept connection; the one beside it on its own: %r' % keeps)
    src = (HERE / 'zigmon.py').read_text(encoding='utf-8')
    check("keep=keep_ev if rt.get('keep_ev') is keep_ev else None" in src, 'the events on a kept connection')

    print('a toggle behind a command still on its way')
    asked = []

    class P:
        name, device_id, wanted, output, cfg = 'Lamp', 'plug:lamp', True, False, {}
    d._monitor_guard = lambda p: (True, '')
    d.set_plug_output = lambda p, on, origin='x': asked.append(on) or (True, 'ok')
    r = d.toggle_plug(P())
    check(asked == [False], 'set off (the opposite of what was asked), not a bare toggle: %r %r' % (asked, r))
    sc = src[src.index('            flipping = [t for action, targets in expanded'):]
    sc = sc[:sc.index('            rest = []')]
    check("t[1].wanted if getattr(t[1], 'wanted', None) is not None else t[1].output" in sc and "_zb_sent" in sc,
          'a scene\'s toggle decides from what was just asked')
finally:
    shutil.rmtree(W, ignore_errors=True)
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
