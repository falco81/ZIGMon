"""Bug hunt round 3: the History tab draws every reading a device has.

The page drew a chart for each of a device's keys but asked the daemon for all of them in one request, and the daemon
answers at most twelve keys a request (HISTORY_KEYS): on a Shelly socket or a gateway with more readings than that,
every chart past the twelfth said "No data for this range yet" for readings that were recorded. loadHistory() is taken
out of web/index.php and run under node with a fake daemon that answers as the real one does.

    python3 test/hunt3_history_ui.py < /dev/null

No ports.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
page = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
m = re.search(r'\nfunction loadHistory\(\) \{.*?\n\}\n', page, re.S)
if not m:
    print('FAILED: loadHistory() not found in web/index.php')
    sys.exit(1)
KEYS = ['k%02d' % i for i in range(1, 18)] + ['switch.aenergy.total', 'linkquality']
harness = r'''
var KEYS = %s, ASKED = [], DRAWN = {};
function node() { return {children: [], innerHTML: '', textContent: '', appendChild: function (c) { this.children.push(c); return c; }}; }
var NODES = {'h-charts': node(), 'h-note': node()};
function $(id) { return NODES[id]; }
var STATE = {hDevice: 'plug:Desk', hRange: '24h'}, CHART_STATE = {}, PROXY_TILE_ID = 'proxy', PROXY_CHART_ORDER = [];
var COLORS = ['#111'], CHART_OUTAGES = false, OBJ_GLYPH = '';
function deviceById(id) { return {id: id, name: 'Desk'}; }
function devRef(d) { return d.id; }
function esc(s) { return String(s); }
function el(tag, cls, text) { var n = node(); n.tag = tag; return n; }
function spanSeconds() { return 86400; }
function drawChart(box, series, opts) { DRAWN[box.id] = series[0].points.length; }
function api(what) {
  if (/^device&/.test(what)) return Promise.resolve({keys: KEYS, values: {}});
  var q = {};
  what.split('&').slice(1).forEach(function (kv) { var i = kv.indexOf('='); q[kv.slice(0, i)] = kv.slice(i + 1); });
  // as the daemon does: the address decoded, split at commas, the first twelve
  var keys = decodeURIComponent(String(q.keys || '').replace(/\+/g, ' ')).split(',').filter(Boolean).slice(0, 12);
  ASKED.push(keys);
  var rows = [1000, 2000, 3000].map(function (ts) { var r = {ts: ts}; keys.forEach(function (k) { r[k] = ts / 100; }); return r; });
  return Promise.resolve({ok: true, keys: keys, rows: rows});
}
%s
loadHistory();
setTimeout(function () {
  var order = KEYS.filter(function (k) { return k !== 'linkquality'; }).concat(['linkquality']);
  var out = {asked: ASKED, drawn: order.map(function (k, i) { return [k, DRAWN['h-chart-' + i]]; })};
  console.log(JSON.stringify(out));
}, 50);
''' % (json.dumps(KEYS), m.group(0))
r = subprocess.run(['node', '-e', harness], capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
if r.returncode != 0:
    print('FAILED: node: ' + r.stderr[-800:])
    sys.exit(1)
got = json.loads(r.stdout.strip().splitlines()[-1])
bad = [k for k, n in got['drawn'] if not n]
print('asked:', got['asked'])
if bad:
    print('FAILED: charts drawn with no readings although the device has them: %s' % ', '.join(bad))
    sys.exit(1)
if any(len(a) > 12 for a in got['asked']):
    print('FAILED: more keys asked in one request than the daemon answers')
    sys.exit(1)
print('all good: %d charts, %d requests' % (len(got['drawn']), len(got['asked'])))
