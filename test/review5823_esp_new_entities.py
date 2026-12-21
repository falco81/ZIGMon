"""(5.82.3) A thing an ESP32 gateway carries that came after somebody chose what to use is not used until it is ticked.

The report: the gateway's LEDs module, switched on for a while (to set silent mode), had its Status LED, brightness,
colour and mode recorded at once - nobody ticked them - then "gone, 13 readings" once it was off again. Now:
  * after Detect -> Use these, a thing described later is not used: no device, nothing recorded; the gateway says how
    many wait (new_n, its card's badge), Detect again lists them as new and unticked;
  * ticking it (Use these) makes it a device, and it is not new any more;
  * a thing already used without a tick before this version stays used (a lock added on its page under 5.82.2);
  * a gateway nobody chose for keeps using everything, as before.

    python3 test/review5823_esp_new_entities.py < /dev/null

No ports. Every name and address is made up.
"""
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-espnew-'))
bad = []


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
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
GW, FREE = 'c0ffee582301', 'c0ffee582302'
LOCK = {'id': 'tuyalock.front', 'name': 'Front', 'type': 'lock', 'actions': ['open']}
LOCK2 = {'id': 'tuyalock.cellar', 'name': 'Cellar', 'type': 'lock', 'actions': ['open']}
LEDS = [{'id': 'led.status', 'name': 'Status LED', 'type': 'light', 'actions': ['turn_on', 'turn_off']},
        {'id': 'led.mode', 'name': 'LED mode', 'type': 'select'}]
DESC = {'modules': [{'id': 'tuyalock', 'name': 'Tuya', 'enabled': True, 'entities': [LOCK]},
                    {'id': 'led', 'name': 'LEDs', 'enabled': False, 'entities': []}]}


def fake_call(row, method, path, body=None, **kw):
    if path == '/describe':
        return 200, DESC
    if path == '/state':
        return 200, {'entities': {}}
    return 200, {'ok': True}


try:
    d = zigmon.Daemon()
    d._esp_init()
    d._esp_call = fake_call
    d._esp_full_state = lambda row: None
    d._esp_put([{'id': GW, 'name': 'Hall', 'address': '192.0.2.40:8443', 'key': 'k' * 64, 'enabled': True, 'hello': {'fw': '1.7.4'}},
                {'id': FREE, 'name': 'Attic', 'address': '192.0.2.41:8443', 'key': 'k' * 64, 'enabled': True, 'hello': {'fw': '1.7.4'}}])
    ui = lambda g: next(x for x in d.esp_admin_view()['gateways'] if x['id'] == g)
    used = lambda g: {e['id'] for e in d.esp_used(d.esp_row(g))}

    print('Detect, then Use these: the lock ticked')
    d.esp_detect(GW)
    d.esp_use(GW, {'tuyalock.front': True})
    check(used(GW) == {'tuyalock.front'}, 'the ticked lock is used: %s' % used(GW))

    print('the LEDs module switched on, a second lock added on the gateway\'s page')
    DESC['modules'][0]['entities'] = [LOCK, LOCK2]
    DESC['modules'][1] = {'id': 'led', 'name': 'LEDs', 'enabled': True, 'entities': LEDS}
    r = d.esp_detect(GW)
    check(used(GW) == {'tuyalock.front'}, 'what came after the choice is not used: %s' % sorted(used(GW)))
    check(sorted(r.get('pending') or []) == ['led.mode', 'led.status', 'tuyalock.cellar'],
          'Detect again says what is new: %s' % r.get('pending'))
    check(ui(GW).get('new_n') == 3, 'the card counts them: %s' % ui(GW).get('new_n'))
    ents = {e['id']: e for m in ui(GW)['modules'] for e in m['entities']}
    check(ents['led.status'].get('pending') is True and ents['led.status'].get('used') is False
          and ents['tuyalock.front'].get('pending') is False, 'each marked new and unused')
    d._esp_apply(d.esp_row(GW), 'led.status', {'value': 'on', 'available': True})
    check(d.store.device(d.esp_device_id(GW, 'led.status')) is None and d.esp_device_id(GW, 'led.status') not in d.live,
          'nothing of a new LED is recorded')

    print('ticked in Detect again')
    d.esp_use(GW, {'tuyalock.front': True, 'tuyalock.cellar': True, 'led.status': False, 'led.mode': False})
    check(used(GW) == {'tuyalock.front', 'tuyalock.cellar'}, 'the second lock used now: %s' % sorted(used(GW)))
    check(ui(GW).get('new_n') == 0, 'nothing new left: %s' % ui(GW).get('new_n'))
    d.esp_detect(GW)
    check(ui(GW).get('new_n') == 0 and used(GW) == {'tuyalock.front', 'tuyalock.cellar'}, 'a later Detect keeps the choice')

    print('used without a tick before this version: stays used')
    row = d.esp_row(GW)
    rows = d.esp_rows()
    for x in rows:
        if x['id'] == GW:
            x['use'] = {'tuyalock.front': True}       # 5.82.2: the cellar lock used by default, no tick
            x.pop('pending_new', None)
    d._esp_put(rows)
    check('tuyalock.cellar' in used(GW), 'used by default under 5.82.2')
    d.esp_detect(GW)
    check('tuyalock.cellar' in used(GW) and ui(GW).get('new_n') == 0, 'and still used after a Detect: %s' % sorted(used(GW)))

    print('a gateway nobody chose for: everything used, as before')
    DESC['modules'][0]['entities'] = [LOCK]
    d.esp_detect(FREE)
    DESC['modules'][0]['entities'] = [LOCK, LOCK2]
    d.esp_detect(FREE)
    check({'tuyalock.front', 'tuyalock.cellar', 'led.status', 'led.mode'} <= used(FREE) and ui(FREE).get('new_n') == 0,
          'no choice, nothing held back: %s' % sorted(used(FREE)))
finally:
    shutil.rmtree(W, ignore_errors=True)

print('review5823 new ESP entities: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
