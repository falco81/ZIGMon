"""Bug hunt round 3: the energy card's thirty days are those of the socket clicked last.

Clicking one socket's name and then another's asked for both; whichever answer came last was drawn, so when the
first socket's answer was the slower one, its thirty days stood under the second socket that was open.
loadEnergyDaily() is taken out of web/index.php and run under node with answers that come back out of order.

    python3 test/hunt3_energy_daily_ui.py < /dev/null

No ports.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
page = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
m = re.search(r'\nfunction loadEnergyDaily\(name, quiet\) \{.*?\n\}\n', page, re.S)
if not m:
    print('FAILED: loadEnergyDaily() not found in web/index.php')
    sys.exit(1)
harness = r'''
var ENERGY = {open: null, daily: null}, WAITING = {}, PAINTED = [];
function api(what) {
  var name = decodeURIComponent(what.split('plug=')[1]);
  return new Promise(function (res) { WAITING[name] = function () { res({plug: name, days: []}); }; });
}
function paintEnergyDaily() { PAINTED.push(ENERGY.daily && ENERGY.daily.plug); }
function toast() {}
%s
loadEnergyDaily('Boiler');
loadEnergyDaily('Fridge');
WAITING['Fridge']();
setTimeout(function () {
  WAITING['Boiler']();
  setTimeout(function () { console.log(JSON.stringify({open: ENERGY.open, shown: ENERGY.daily && ENERGY.daily.plug, painted: PAINTED})); }, 20);
}, 20);
''' % m.group(0)
r = subprocess.run(['node', '-e', harness], capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
if r.returncode != 0:
    print('FAILED: node: ' + r.stderr[-800:])
    sys.exit(1)
got = json.loads(r.stdout.strip().splitlines()[-1])
print(got)
if got['open'] != 'Fridge' or got['shown'] != 'Fridge' or 'Boiler' in got['painted']:
    print('FAILED: the socket open is %s but the days shown are %s' % (got['open'], got['shown']))
    sys.exit(1)
print('all good')
