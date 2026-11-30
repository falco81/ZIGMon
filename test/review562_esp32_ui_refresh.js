// The page half of test/review562_esp32_ui_refresh.py: on every page of the gateway's web UI (firmware 1.3.0), while
// its polls draw the page again (webmock with CHURN=1: the live numbers move on every answer), the user's typing,
// focus, caret, selections, open selects and <details>, and scroll positions stay. Then the typed confirmations
// (REPLACE on the EFR32 page and in its .gbl sheet, erase for the data partition, FACTORY RESET with the password).
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };

// [state, hash, poll interval of that page in ms (0: it does not poll), drawn again on every poll (its numbers move)]
const PAGES = [
  ['app', '#/', 10000, 1], ['app', '#/wifi', 0], ['app', '#/net', 0], ['app', '#/zigmon', 0], ['app', '#/system', 0],
  ['app', '#/firmware', 0], ['app', '#/m/yeelock', 2000, 1], ['app', '#/m/led', 2000], ['app', '#/m/blesense', 3000, 1],
  ['app', '#/m/blepresence', 2000, 1], ['app', '#/m/ir', 2000], ['app', '#/m/rf433', 2000], ['app', '#/m/lightremote', 2500],
  ['app', '#/m/button', 2000, 1], ['app', '#/m/health', 2000, 1],
  ['efr', '#/m/efr32radio', 1500, 1], ['efr', '#/', 10000, 1], ['efrok', '#/m/efr32radio', 1500, 1],
  ['slzb', '#/', 10000, 1], ['slzb', '#/net', 0], ['slzb', '#/system', 0], ['slzb', '#/m/led', 2000], ['slzb', '#/firmware', 0],
  // (5.62) GPIO, I2C sensors, 1-Wire, local rules (their poll patches the live cards only); the fallback Wi-Fi
  // networks (#/wifi) and the backup / restarts and recovery cards (#/system)
  ['gen', '#/m/gpio', 2000], ['gen', '#/m/i2c', 5000], ['gen', '#/m/onewire', 5000], ['gen', '#/m/localrules', 5000, 1],
  ['gen', '#/wifi', 0], ['gen', '#/system', 0], ['gen', '#/', 10000, 1],
  // (1.3.0) the Wi-Fi mode, the Wi-Fi sniffer's tabs (its own 2 s timer patches the tables; the filters keep working)
  ['wifioff', '#/wifi', 0], ['sniff', '#/wifi', 0], ['sniff', '#/m/wifisniff/aps', 2000, 1], ['sniff', '#/m/wifisniff/clients', 2000, 1],
  ['sniff', '#/m/wifisniff/channels', 2000, 1], ['sniff', '#/m/wifisniff/security', 2000], ['sniff', '#/m/wifisniff/export', 2000],
  ['sniff', '#/m/wifisniff/settings', 2000],
];

// in the page: the fields a user types into, in document order
// (1.3.1) not one in a closed <details> (Chrome gives it boxes, but it cannot take the focus: the EFR32 page's radio source)
const FIELDS = () => Array.from(document.querySelectorAll('#view input, #view textarea')).filter((e) =>
  !e.disabled && !e.readOnly && e.getClientRects().length && !e.closest('details:not([open])') && (e.tagName === 'TEXTAREA' || /^(text|number|password|search|email|url|tel)$/.test(e.type)));

async function onePage(b, [state, hash, poll, live]) {
  const W = state + ' ' + hash + ': ';
  const wait = poll ? 3 * poll + 700 : 2500;      // three refreshes
  const ctx = await b.newContext({viewport: {width: 1280, height: 720}});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  try {
    await p.goto('http://127.0.0.1:' + cfg.ports[state] + '/' + hash);
    await p.waitForSelector('#view .card', {timeout: 15000});
    await p.waitForTimeout(poll ? Math.min(poll, 2500) : 600);
    await p.evaluate(() => {
      window.__redraws = 0;
      new MutationObserver((ms) => { for (const m of ms) if (m.removedNodes.length) window.__redraws++; })
        .observe(document.querySelector('#view'), {childList: true, subtree: true});
    });

    // 1. typed but not saved, then the focus elsewhere; the window scrolled, <details> open, a list scrolled
    const n = await p.evaluate((F) => eval(F)().length, '(' + FIELDS + ')');
    const want = [];
    for (let i = 0; i < Math.min(n, 8); i++) {
      const v = await p.evaluate(([F, i]) => {
        const e = eval(F)()[i];
        e.dataset.typed = String(i);   // found again by this after the refreshes (a <details> opened adds fields)
        e.focus();
        return e.type === 'number' ? 'n' : 't';
      }, ['(' + FIELDS + ')', i]);
      await p.keyboard.press('End');
      await p.keyboard.type(v === 'n' ? '7' : 'zq' + i);
      want.push(await p.evaluate(([F, i]) => eval(F)()[i].value, ['(' + FIELDS + ')', i]));
    }
    const before = await p.evaluate(() => {
      if (document.activeElement) document.activeElement.blur();
      document.querySelectorAll('#view details').forEach((d) => { d.open = true; });
      let list = null;
      for (const e of document.querySelectorAll('#view *')) {
        const cs = getComputedStyle(e);
        if (/(auto|scroll)/.test(cs.overflowY) && e.scrollHeight > e.clientHeight + 30) { list = e; break; }
      }
      if (list) { list.scrollTop = Math.round((list.scrollHeight - list.clientHeight) / 2); list.dataset.probe = 'list'; }
      const max = document.documentElement.scrollHeight - innerHeight;
      if (max > 40) window.scrollTo(0, Math.round(max / 2));
      return {y: window.scrollY, list: list ? list.scrollTop : -1, listSel: list ? list.className : '',
        details: document.querySelectorAll('#view details[open]').length, redraws: window.__redraws};
    });
    await p.waitForTimeout(Math.max(wait, 1200));
    const after = await p.evaluate((F) => {
      const list = Array.from(document.querySelectorAll('#view *')).find((e) => /(auto|scroll)/.test(getComputedStyle(e).overflowY) && e.scrollHeight > e.clientHeight + 30);
      return {vals: Array.from(document.querySelectorAll('#view [data-typed]')).sort((a, b) => a.dataset.typed - b.dataset.typed).map((e) => e.value), y: window.scrollY, list: list ? list.scrollTop : -1,
        details: document.querySelectorAll('#view details[open]').length, redraws: window.__redraws};
    }, '(' + FIELDS + ')');
    if (live) ok(after.redraws > before.redraws, W + 'the page was not drawn again while idle (the test needs refreshes)');
    for (let i = 0; i < want.length; i++) ok(after.vals[i] === want[i], W + 'field ' + i + ' typed "' + want[i] + '", after the refreshes "' + after.vals[i] + '"');
    ok(Math.abs(after.y - before.y) <= 2, W + 'the window scrolled from ' + before.y + ' to ' + after.y);
    if (before.list >= 0) ok(Math.abs(after.list - before.list) <= 2, W + 'the list (' + before.listSel + ') scrolled from ' + before.list + ' to ' + after.list);
    ok(after.details >= before.details, W + 'an open <details> closed');

    // 2. the focus in a field: it stays, with its value and caret, and typing goes on
    if (n) {
      const idx = await p.evaluate((F) => { const f = eval(F)(); return Math.max(0, f.findIndex((e) => e.type !== 'number' && e.type !== 'password')); }, '(' + FIELDS + ')');
      const el = await p.evaluateHandle(([F, i]) => eval(F)()[i], ['(' + FIELDS + ')', idx]);
      await el.focus();
      const num = await el.evaluate((e) => e.type === 'number');
      await p.keyboard.press('End');
      await p.keyboard.type(num ? '12' : 'AB');
      const t0 = await el.evaluate((e) => { try { e.setSelectionRange(1, 1); } catch (x) { /* number */ } return e.value; });
      await p.waitForTimeout(wait);
      const r = await el.evaluate((e) => ({same: document.activeElement === e, there: e.isConnected, v: e.value, ss: (() => { try { return e.selectionStart; } catch (x) { return null; } })()}));
      ok(r.there && r.same, W + 'the focused field lost its focus (or was replaced) during the refreshes');
      ok(r.v === t0, W + 'the focused field: typed "' + t0 + '", now "' + r.v + '"');
      ok(r.ss === null || r.ss === 1, W + 'the caret moved from 1 to ' + r.ss);
      await p.keyboard.type(num ? '3' : 'C');
      const v2 = await el.evaluate((e) => e.value);
      ok(v2.length === t0.length + 1 && v2.includes(num ? '3' : 'C'), W + 'typing on after the refreshes: "' + v2 + '"');
      await el.evaluate((e) => e.blur());
    }

    // 3. a select with the focus (as when its list is open) stays the same element, focused
    const hasSel = await p.evaluate(() => !!Array.from(document.querySelectorAll('#view select')).find((s) => !s.disabled && s.getClientRects().length));
    if (hasSel) {
      const s = await p.evaluateHandle(() => Array.from(document.querySelectorAll('#view select')).find((x) => !x.disabled && x.getClientRects().length));
      await s.focus();
      await p.waitForTimeout(wait);
      ok(await s.evaluate((e) => e.isConnected && document.activeElement === e), W + 'a focused select was replaced during the refreshes');
      await s.evaluate((e) => e.blur());
    }

    // 4. a text selection in a status card survives the refreshes, and the text can be selected at all
    const sel = await p.evaluate(() => {
      const cands = Array.from(document.querySelectorAll('#view .card dd, #view .card .ent-sub, #view .card .help, #view .card .dim, #view .card h2'));
      for (const e of cands) {
        const w = document.createTreeWalker(e, NodeFilter.SHOW_TEXT);
        for (let t = w.nextNode(); t; t = w.nextNode()) {
          if (t.nodeValue.trim().length >= 6 && t.parentElement.getClientRects().length) {
            const r = document.createRange();
            r.setStart(t, 0); r.setEnd(t, Math.min(t.nodeValue.length, 24));
            getSelection().removeAllRanges(); getSelection().addRange(r);
            return {text: getSelection().toString(), us: getComputedStyle(t.parentElement).userSelect};
          }
        }
      }
      return null;
    });
    if (ok(!!sel, W + 'no text in a card to select')) {
      ok(sel.us !== 'none', W + 'the card text cannot be selected (user-select: none)');
      await p.waitForTimeout(wait);
      const now = await p.evaluate(() => { const s = getSelection(); return {text: s.toString(), there: !!(s.anchorNode && s.anchorNode.isConnected)}; });
      ok(now.text === sel.text && now.there, W + 'the selection "' + sel.text + '" became "' + now.text + '" during the refreshes');
      await p.evaluate(() => getSelection().removeAllRanges());
      if (live) {
        const r0 = await p.evaluate(() => window.__redraws);
        await p.waitForTimeout(poll + 1200);
        ok(await p.evaluate(() => window.__redraws) > r0, W + 'refreshes did not come back after the selection ended');
      }
    }
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    out.said.push(W + n + ' fields, ' + (hasSel ? 'a select, ' : '') + (before.list >= 0 ? 'a list, ' : '') + (before.details ? 'details, ' : '')
      + 'drawn again ' + (await p.evaluate(() => window.__redraws)) + ' times');
  } catch (e) {
    ok(false, W + 'the page: ' + String(e).slice(0, 300));
  }
  await ctx.close();
}

async function confirms(b) {
  const ctx = await b.newContext({viewport: {width: 1280, height: 900}});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const api = (state, path) => p.evaluate(([u]) => fetch(u, {cache: 'no-store'}).then((r) => r.json()), ['http://127.0.0.1:' + cfg.ports[state] + '/api' + path]);
  try {
    // the EFR32 page: REPLACE typed into the firmware card, through refreshes; then Install
    await p.goto('http://127.0.0.1:' + cfg.ports.efr + '/#/m/efr32radio');
    const conf = await p.waitForSelector('input[aria-label="Type REPLACE"]', {timeout: 15000});
    await conf.click();
    await p.keyboard.type('REPL');
    await p.waitForTimeout(3 * 1500 + 600);
    await p.keyboard.type('ACE');
    ok(await conf.evaluate((e) => e.isConnected && e.value === 'REPLACE' && document.activeElement === e), 'efr32: REPLACE typed across refreshes: ' + await conf.evaluate((e) => e.value));
    await p.click('#title');                                           // the focus elsewhere: the page refreshes again
    await p.waitForTimeout(3 * 1500 + 600);
    ok(await p.$eval('input[aria-label="Type REPLACE"]', (e) => e.value) === 'REPLACE', 'efr32: REPLACE kept after the focus left');
    await p.click('button:has-text("Install ZIGMon radio")');
    await p.waitForTimeout(1500);
    const st = await api('efr', '/m/efr32radio/x/status');
    ok(st.install && (st.install.running || st.install.at), 'efr32: Install with REPLACE did not start: ' + JSON.stringify(st.install));
    // the .gbl sheet (1.3.1: a Zigbee .gbl dropped on Upload a .gbl): REPLACE typed, the sheet stays while the page polls behind it
    await p.goto('http://127.0.0.1:' + cfg.ports.efr2 + '/#/m/efr32radio');
    await p.waitForSelector('.efr-fw-up label.fw-drop', {timeout: 15000});
    await p.setInputFiles('.efr-fw-up input[type=file]', cfg.gbl);
    const c2 = await p.waitForSelector('#sheet input[placeholder="REPLACE"]', {timeout: 5000});
    await c2.click();
    await p.keyboard.type('REPLACE');
    await p.waitForTimeout(3 * 1500 + 600);
    ok(await c2.evaluate((e) => e.isConnected && e.value === 'REPLACE'), 'efr32 .gbl sheet: REPLACE lost');
    await p.click('#sheet button.primary:has-text("Install")');
    await p.waitForTimeout(2500);
    ok(await p.$eval('#sheet', (e) => e.hidden), 'efr32 .gbl sheet: Install with REPLACE did not finish');
    // (1.3.1) a Zigbee image goes in as a radio mode's (the coordinator here): a switch with the upload
    const md2 = await api('efr2', '/m/efr32radio/x/mode');
    ok(md2.switch && md2.switch.to === 'zigbee_ncp', 'efr32 .gbl: no install: ' + JSON.stringify(md2.switch));

    // the data partition: "erase" typed in its sheet
    await p.goto('http://127.0.0.1:' + cfg.ports.slzboff + '/#/system');
    await p.click('button:has-text("Use the data partition")');
    const er = await p.waitForSelector('#sheet input[placeholder="erase"]');
    await er.click();
    await p.keyboard.type('era');
    await p.waitForTimeout(2500);
    await p.keyboard.type('se');
    ok(await er.evaluate((e) => e.value === 'erase' && e.isConnected), 'erase: the typed word was lost');
    await p.click('#sheet button.danger');
    await p.waitForTimeout(1000);
    const sys = await api('slzboff', '/system');
    ok(sys.storage && sys.storage.data && sys.storage.data.state !== 'off' && sys.storage.data.state !== 'unmounted', 'erase: the data partition was not switched on: ' + JSON.stringify((sys.storage || {}).data || {}).slice(0, 200));

    // factory reset: FACTORY RESET and the password typed; not pressed
    await p.goto('http://127.0.0.1:' + cfg.ports.app + '/#/system');
    await p.click('button:has-text("Factory reset")');
    const fr = await p.waitForSelector('#sheet input[placeholder="FACTORY RESET"]');
    await fr.click();
    await p.keyboard.type('FACTORY RESET');
    await p.click('#sheet input[type=password]');
    await p.keyboard.type(cfg.password);
    await p.waitForTimeout(2500);
    ok(await fr.evaluate((e) => e.value === 'FACTORY RESET') && await p.$eval('#sheet input[type=password]', (e, pw) => e.value === pw, cfg.password),
      'factory reset: the typed confirm or the password was lost');
    ok(await p.$eval('#sheet button.danger', (e) => !e.disabled), 'factory reset: the button stays disabled with FACTORY RESET typed');
    await p.click('#sheet button:has-text("Cancel")');

    // the password asked again (a backup with NVS): typed, kept
    const dl = await p.$('button:has-text("Full backup"), button:has-text("Back up"), button:has-text("flash")');
    if (dl) {
      await dl.click();
      const pw = await p.waitForSelector('#sheet input[type=password]', {timeout: 3000}).catch(() => null);
      if (pw) {
        await pw.click();
        await p.keyboard.type(cfg.password);
        await p.waitForTimeout(2500);
        ok(await pw.evaluate((e, x) => e.value === x && e.isConnected, cfg.password), 'the password asked again: lost while typing');
        await p.keyboard.press('Escape');
      }
    }
    // the Overview: text selected in a card is not a click that opens the card
    await p.goto('http://127.0.0.1:' + cfg.ports.app + '/#/');
    await p.waitForSelector('#view .card.link dd');
    const box = await p.$eval('#view .card.link dd', (e) => { const r = document.createRange(); r.selectNodeContents(e); const q = r.getBoundingClientRect(); return [q.left, q.top + q.height / 2, q.width]; });
    await p.mouse.move(box[0] + 1, box[1]);
    await p.mouse.down();
    await p.mouse.move(box[0] + box[2] - 1, box[1], {steps: 6});
    await p.mouse.up();
    await p.waitForTimeout(400);
    ok(await p.evaluate(() => location.hash === '#/' && getSelection().toString().length > 0), 'overview: selecting text in a card opened the card: ' + await p.evaluate(() => location.hash));
  } catch (e) {
    ok(false, 'the typed confirms: ' + String(e).slice(0, 400));
  }
  ok(!errors.length, 'confirms: page errors: ' + errors.join(' | '));
  await ctx.close();
}

// (5.62) the editors of the generic modules while their pages poll behind them, the backup's passphrase and the
// restore sheet's "restore"
async function confirms13(b) {
  const ctx = await b.newContext({viewport: {width: 1280, height: 900}});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const base = 'http://127.0.0.1:' + cfg.ports.gen + '/';
  try {
    for (const [hash, btn, text] of [['#/m/localrules', 'Add a rule', 'Porch light at dusk'], ['#/m/gpio', 'Add a pin', 'Garage door relay']]) {
      await p.goto(base + hash);
      await p.click('text=' + btn);
      const nm = await p.waitForSelector('#sheet input:not([type=checkbox])', {timeout: 8000});
      await p.waitForTimeout(500);   // the sheet slides in
      await nm.focus();
      await p.keyboard.type(text.slice(0, 6));
      await p.waitForTimeout(2 * 5000 + 600);
      await p.keyboard.type(text.slice(6));
      ok(await nm.evaluate((e, t) => e.isConnected && e.value === t && document.activeElement === e, text), hash + ': the editor lost "' + text + '": ' + await nm.evaluate((e) => e.value));
      // a select of the editor changed (it draws the editor again): the name stays
      const sel = await p.$('#sheet select');
      if (sel) {
        const opts = await sel.evaluate((e) => Array.from(e.options).map((o) => o.value));
        await sel.selectOption(opts[opts.length - 1]);
        await p.waitForTimeout(400);
        ok(await p.$eval('#sheet input:not([type=checkbox])', (e, t) => e.value === t, text), hash + ': the name was lost when the editor changed its fields');
      }
      await p.keyboard.press('Escape');
      await p.waitForTimeout(300);
    }
    // the backup card: the passphrase typed twice, kept
    await p.goto(base + '#/system');
    const pw = await p.waitForSelector('#recovery13 input[type=password]', {timeout: 15000});
    await p.click('#recovery13 >> text=Include the secrets');   // the passphrase fields open with it
    await p.waitForTimeout(200);
    await pw.focus();
    await p.keyboard.type('correct horse');
    await p.waitForTimeout(2500);
    ok(await pw.evaluate((e) => e.isConnected && e.value === 'correct horse'), 'backup: the passphrase was lost');
    // the restore sheet: the passphrase opens the secrets, "restore" typed and kept
    await p.setInputFiles('#recovery13 input[type=file]', cfg.backup);
    const pass = await p.waitForSelector('#sheet input[type=password]', {timeout: 8000});
    await pass.fill('correct horse');
    await p.click('#sheet button:has-text("Open the secrets")');
    await p.waitForTimeout(1200);
    const conf = await p.waitForSelector('#sheet input[aria-label="type restore"]', {timeout: 5000});
    await conf.focus();
    await p.keyboard.type('rest');
    await p.waitForTimeout(2500);
    await p.keyboard.type('ore');
    ok(await conf.evaluate((e) => e.isConnected && e.value === 'restore'), 'restore: the typed word was lost: ' + await conf.evaluate((e) => e.value));
    ok(await p.$eval('#sheet button.danger', (e) => !e.disabled), 'restore: the button stays disabled with "restore" typed');
    await p.keyboard.press('Escape');
  } catch (e) {
    ok(false, 'the generic modules\' editors and the restore: ' + String(e).slice(0, 400));
  }
  ok(!errors.length, 'confirms13: page errors: ' + errors.join(' | '));
  await ctx.close();
}

(async () => {
  const b = await chromium.launch();
  const queue = PAGES.slice();
  const workers = Array.from({length: 8}, async () => { while (queue.length) await onePage(b, queue.shift()); });
  await Promise.all(workers.concat([confirms(b), confirms13(b)]));
  await b.close();
  console.log(JSON.stringify(out));
})();
