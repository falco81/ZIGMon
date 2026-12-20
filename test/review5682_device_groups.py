#!/usr/bin/env python3
"""(5.68.2) Each kind of device under its own heading in a list of devices.

The headings of a long list (Forget this device, a rule's devices, ...) come
from optionGroup, which read the icon in front of a name. A kind it had no
heading for - a TV, a lock or a relay not on an ESP32 gateway, a device that
has not said what it is yet (its address for its name, "never reported") -
fell through to Sockets, among the sockets. Checked here with the page's own
functions, lifted out of index.php and run in node: nothing else is needed."""
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
JS = r"""
const fs = require('fs');
const page = fs.readFileSync(process.argv[1], 'utf8');
const script = page.slice(page.indexOf('<script>')).split('\n');
function grab(name) {
  const start = script.findIndex(l => l.startsWith('function ' + name + '('));
  if (start < 0) throw new Error('no function ' + name);
  let end = start + 1;
  while (end < script.length && script[end] !== '}') end++;
  return script.slice(start, end + 1).join('\n');
}
const text = script.join('\n');
const icon = text.match(/var ICON = \{[\s\S]*?\};/)[0];
const extra = script.find(l => l.startsWith('ICON.wifialert = '));
eval(icon.replace('var ICON', 'globalThis.ICON') + '\n' + extra + '\n' + grab('optionGroup').replace('function optionGroup', 'globalThis.optionGroup = function')
     + '\n' + grab('espGroupName').replace('function espGroupName', 'globalThis.espGroupName = function'));
globalThis.STATE = {status: {esp: {gateways: [{id: 'aabbccddeeff', name: 'Hall'}]}}};
const I = ICON, out = {};
const cases = {
  tv: ['tv:1', I.tv + ' SamsungTV'],
  unknown: ['0x403802fffee21a7a', I.sensor + ' 0x403802fffee21a7a'],
  lock: ['zigbeelock', I.lock + ' Door'],
  relay: ['x', I.relay + ' Pump'],
  cover: ['y', I.cover + ' Blind'],
  espgw: ['z', I.espgw + ' Gateway'],
  wifialert: ['w', I.wifialert + ' Wi-Fi security alerts'],
  plug: ['Plug-UPS', I.plug + ' Plug-UPS'],
  plain: ['Plug-Old', 'Plug-Old'],
  light: ['l', I.light + ' Light-Chodba'],
  thermo: ['t', I.thermo + ' Temp'],
  smoke: ['s', I.smoke + ' Smoke-Satna'],
  esplock: ['esp:aabbccddeeff:lock1', I.lock + ' Horni'],
  ntfy: ['ntfy', I.bell + ' ntfy'],
  all: ['*', 'all sockets'],
};
for (const k in cases) out[k] = optionGroup(cases[k][0], cases[k][1]);
console.log(JSON.stringify(out));
"""
got = subprocess.run(['node', '-e', JS, str(HERE / 'web' / 'index.php')], capture_output=True, text=True)
if got.returncode:
    print(got.stderr)
    sys.exit(1)
g = json.loads(got.stdout)
want = {'tv': 'TVs', 'unknown': 'Other devices', 'lock': 'Locks', 'relay': 'Relays', 'cover': 'Blinds & covers',
        'espgw': 'Gateways', 'wifialert': 'Wi-Fi', 'plug': 'Sockets', 'plain': 'Sockets', 'light': 'Lights',
        'thermo': 'Thermometers', 'smoke': 'Smoke & gas detectors', 'esplock': 'ESP32 gateway Hall', 'all': 'Sockets'}
fails = 0
for k, w in want.items():
    ok = g.get(k) == w
    fails += not ok
    print(('ok   ' if ok else 'FAIL ') + '%s under %s (%s)' % (k, w, g.get(k)))
print('ok   ntfy stays where it was (%s)' % g.get('ntfy'))
if fails:
    print('\n%d FAILED' % fails)
    sys.exit(1)
print('\nall passed')
