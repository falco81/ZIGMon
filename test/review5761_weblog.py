"""Gateway firmware 1.5.1: the web UI's log on the System page, kept longer in the browser only (a user's request: the
log's lines whole, a longer history in the web UI - but not in the gateway's small memory).

Against esp32/tests/webmock.py ("app", WEBMOCK_LOG_TICK: one new line with every GET /api/log?since=N, some of them
longer than the 120 characters a line used to be cut at):

  * the System page shows the lines and fetches only the new ones (since=N), every few seconds, appending them;
  * a long line is shown whole;
  * the lines are kept in this browser (localStorage, per gateway): a reload shows them all again, more than the
    gateway's own ring would give;
  * lines gone from the gateway before the browser fetched them are marked, not silently skipped;
  * Save log gives the kept lines as a text file; Forget empties what the browser kept.

    python3 test/review5761_weblog.py < /dev/null

Port 20761. Every line is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-gwlog-'))
PORT = int(os.environ.get('ZIGMON_TEST_PORT', '20761'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


JS = r"""
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = { bad: [], checked: 0 };
const ok = (c, what) => { out.checked++; if (!c) out.bad.push(what); };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
(async () => {
  const b = await chromium.launch();
  try {
    const c = await b.newContext({ viewport: { width: 1280, height: 900 }, acceptDownloads: true });
    const p = await c.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    const gets = [];
    p.on('request', (r) => { if (r.url().includes('/api/log')) gets.push(r.url().replace(/^.*\/api/, '')); });
    await p.goto(cfg.base + '/#/system');
    await p.waitForSelector('.log > div', { timeout: 15000 });
    await wait(500);
    const lines = async () => p.evaluate(() => Array.from(document.querySelectorAll('.log > div')).map((d) => d.textContent));
    const first = await lines();
    ok(first.length > 0, 'the log shows lines');
    ok(new Set(first).size === first.length, 'no line twice: ' + first.length + ' lines, ' + new Set(first).size + ' different');
    ok(gets.length >= 1 && /^\/log\?since=\d+$/.test(gets[0]), 'it asks for the new lines only: ' + JSON.stringify(gets.slice(0, 2)));
    await wait(7000);
    const later = await lines();
    ok(later.length >= first.length + 2, 'new lines appended every few seconds: ' + first.length + ' -> ' + later.length);
    ok(first.every((l, i) => later[i] === l), 'the lines already shown stay as they were');
    ok(gets.slice(1).every((g) => /^\/log\?since=([1-9]\d*)$/.test(g)), 'each later fetch starts where the last ended: ' + JSON.stringify(gets.slice(0, 4)));
    const long = later.find((l) => l.length > 120);
    ok(!!long && /while handling SET_RADIO \(crash 2\)$/.test(long), 'a long line is shown whole: ' + (long || '').length);
    const info = await p.evaluate(() => { const s = Array.from(document.querySelectorAll('.section, h2, .sec')).map((e) => e.textContent).join(' | '); return s; });
    ok(/lines kept in this browser/.test(info), 'it says how many lines this browser keeps');
    // a reload: what the browser kept comes back (more than one fetch from the gateway would give)
    const stored = await p.evaluate(() => Object.keys(localStorage).filter((k) => k.startsWith('zgw-log-')).map((k) => [k, JSON.parse(localStorage.getItem(k)).lines.length]));
    ok(stored.length === 1 && stored[0][1] === later.length, 'kept in localStorage, per gateway: ' + JSON.stringify(stored));
    await p.reload();
    await p.waitForSelector('.log > div', { timeout: 15000 });
    await wait(800);
    const again = await lines();
    ok(again.length >= later.length && later.every((l, i) => again[i] === l), 'after a reload the kept lines are all there: ' + again.length);
    // lines gone from the gateway before this browser fetched them: a mark
    await p.evaluate(() => { const k = Object.keys(localStorage).find((x) => x.startsWith('zgw-log-')); const v = JSON.parse(localStorage.getItem(k)); v.next = 3; localStorage.setItem(k, JSON.stringify(v)); });
    await p.goto(cfg.base + '/#/');
    await wait(300);
    await p.evaluate(() => { location.reload(); });
    await wait(300);
    await p.goto(cfg.base + '/#/system');
    await p.waitForSelector('.log > div', { timeout: 15000 });
    await wait(1500);
    const marked = await lines();
    ok(marked.some((l) => /lines? gone from the gateway before this browser fetched them/.test(l)), 'a gap is marked');
    // Save: a text file of the kept lines
    const dl = p.waitForEvent('download', { timeout: 5000 });
    await p.locator('button', { hasText: 'Save log' }).first().click();
    const d = await dl.catch(() => null);
    ok(!!d && /-log\.txt$/.test(d.suggestedFilename()), 'Save gives a text file: ' + (d && d.suggestedFilename()));
    if (d) {
      const path = await d.path();
      const txt = require('fs').readFileSync(path, 'utf8');
      ok(txt.split('\n').filter(Boolean).length >= marked.length, 'the file has the kept lines');
    }
    // Forget: what the browser kept is gone (the gateway's own lines come again with the next fetch)
    await p.locator('button', { hasText: 'Forget' }).first().click();
    await wait(200);
    const after = await p.evaluate(() => { const k = Object.keys(localStorage).find((x) => x.startsWith('zgw-log-')); return k ? JSON.parse(localStorage.getItem(k)).lines.length : -1; });
    ok(after === 0, 'Forget empties what the browser kept: ' + after);
    ok(!errors.length, 'page errors: ' + errors.join(' / '));
    await c.close();
  } finally {
    await b.close();
  }
  console.log(JSON.stringify(out));
})().catch((e) => { console.log(JSON.stringify({ bad: ['the page script: ' + String(e).slice(0, 400)], checked: 0 })); });
"""

proc = None
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'app'],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, WEB_DIR=str(web), WEBMOCK_LOG_TICK='1'))
    end = time.time() + 15
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 't.js').write_text(JS)
        got = subprocess.run(['node', str(W / 't.js')], capture_output=True, text=True, timeout=300, cwd=str(W),
                             stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PORT})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 14, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    if proc:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
