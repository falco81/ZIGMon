// The page half of test/qsearch_ui.py: the one search box on Events, the contacts and Settings > The Sensors page.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (c, w) => { out.checked++; if (!c) out.bad.push(w); return c; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
setTimeout(() => { out.bad.push('over 380 s'); console.log(JSON.stringify(out)); process.exit(0); }, 380000);

// what the open suggestions show
const pop = (p) => p.evaluate(() => {
  const q = document.querySelector('.qs-pop');
  if (!q || q.hidden || getComputedStyle(q).display === 'none') return null;
  const r = q.getBoundingClientRect();
  return {head: (q.querySelector('.qs-head') || {}).textContent || '',
    rows: Array.from(q.querySelectorAll('.qs-row')).map((x) => ({k: (x.querySelector('.qs-k') || {}).textContent || '',
      l: (x.querySelector('.qs-l') || {}).textContent || '', ex: (x.querySelector('.qs-ex') || {}).textContent || '',
      v: (x.querySelector('.qs-val') || {}).textContent || '', n: (x.querySelector('.qs-n') || {}).textContent || '',
      mark: (x.querySelector('.qs-val mark') || {}).textContent || '', on: x.classList.contains('on')})),
    foot: (q.querySelector('.qs-foot') || {}).textContent || '', left: r.left, right: r.right, top: r.top, width: r.width,
    vw: window.innerWidth};
});
const boxRect = (p, sel) => p.evaluate((s) => {
  const i = document.querySelector(s), w = i && i.closest('.qs');
  if (!w) return null;
  const r = w.getBoundingClientRect(), f = w.querySelector('.qs-f').getBoundingClientRect(), x = w.querySelector('.qs-x');
  const ir = i.getBoundingClientRect();
  return {left: r.left, right: r.right, bottom: r.bottom, width: r.width, fIn: f.left >= ir.left && f.right <= ir.right + 0.5
    && f.top >= ir.top - 0.5 && f.bottom <= ir.bottom + 0.5, xShown: !x.hidden, inW: ir.width};
}, sel);
const settle = async (p) => { await wait(260); };

(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, colorScheme: 'dark', deviceScaleFactor: 2});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.setDefaultTimeout(15000);
  await p.goto(cfg.base + '/');
  await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
    headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
  await p.goto(cfg.base + '/');
  await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.devices || []).length >= 4, null, {timeout: 20000});
  ok(await p.evaluate(() => typeof qsAttach === 'function' && typeof qsCompile === 'function'), 'the page has the search box');

  // ---- Events: the funnel, a column's values, a value taken, OR and not - searched by the daemon -------------
  await p.evaluate(() => showTab('events'));
  await p.waitForFunction(() => document.querySelectorAll('#events-table tbody tr').length >= 7, null, {timeout: 15000});
  const EV = '#events-filter input[type=search]';
  const evRows = () => p.evaluate(() => Array.from(document.querySelectorAll('#events-table tbody tr'))
    .map((r) => r.textContent).filter((t) => /Fake/.test(t)));
  let box = await boxRect(p, EV);
  ok(box && box.fIn && !box.xShown && box.inW >= 200, 'events: the funnel inside the box, no x while empty: ' + JSON.stringify(box));
  ok(await pop(p) === null, 'events: nothing open at first');
  await p.click('#events-filter .qs-f');
  await wait(150);
  let P = await pop(p);
  ok(P && /the columns of this list/i.test(P.head), 'events: the funnel opens the columns: ' + JSON.stringify(P && P.head));
  ok(P && ['device:', 'kind:', 'level:', 'text:'].every((k) => P.rows.some((r) => r.k === k)), 'events: its columns: ' + (P ? P.rows.map((r) => r.k).join(' ') : ''));
  ok(P && P.rows[0].on && P.rows.some((r) => r.k === 'level:' && /info, warn, crit/.test(r.ex)), 'events: the first taken first, examples shown');
  ok(P && /field:a,b/.test(P.foot) && /-field:value/.test(P.foot) && /\(a OR b\)/.test(P.foot) && /Ctrl\+Space/.test(P.foot) && /Esc/.test(P.foot),
     'events: the help at the foot: ' + (P && P.foot));
  ok(P && Math.abs(P.left - box.left) < 2 && P.width >= box.width - 1 && P.top >= box.bottom, 'events: under the box, as wide as it: ' + JSON.stringify([P && P.left, P && P.width, box.left, box.width]));
  await p.screenshot({path: path.join(cfg.shots, 'events-columns.png'), clip: {x: Math.max(0, box.left - 30), y: Math.max(0, box.bottom - 70), width: 720, height: 420}});
  await p.keyboard.press('Escape');
  await wait(100);
  ok(await pop(p) === null, 'events: Esc closes it');
  // Ctrl+Space, then a column by its name: what it holds, most first, with how many
  await p.focus(EV);
  await p.keyboard.press('Control+Space');
  await wait(120);
  ok((await pop(p)) !== null, 'events: Ctrl+Space opens it');
  await p.keyboard.type('kind:');
  await wait(200);
  P = await pop(p);
  ok(P && /what kind holds/i.test(P.head), 'events: kind: shows what it holds: ' + JSON.stringify(P && P.head));
  const kinds = P ? P.rows.map((r) => r.v + '=' + r.n) : [];
  const counts = P ? P.rows.map((r) => +r.n) : [];
  ok(kinds.indexOf('rule=3') >= 0 && kinds.indexOf('plug=2') >= 0 && kinds.indexOf('alert=1') >= 0
     && counts.every((n, i) => !i || counts[i - 1] >= n), 'events: most first, counted: ' + kinds.join(' '));
  await p.keyboard.type('pl');
  await wait(200);
  P = await pop(p);
  ok(P && P.rows.length === 1 && P.rows[0].v === 'plug' && P.rows[0].mark === 'pl', 'events: narrowed, the typed part marked: ' + JSON.stringify(P && P.rows));
  await p.keyboard.press('Enter');
  await wait(100);
  ok(await p.inputValue(EV) === 'kind:plug ', 'events: Enter takes it: ' + JSON.stringify(await p.inputValue(EV)));
  ok(await pop(p) === null, 'events: and closes');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('#events-table tbody tr')).filter((r) => /Fake/.test(r.textContent)).length === 2, null, {timeout: 8000}).catch(() => {});
  let R = await evRows();
  ok(R.length === 2 && R.every((t) => /kettle/.test(t)), 'events: kind:plug asked of the daemon: ' + R.length);
  box = await boxRect(p, EV);
  ok(box.xShown, 'events: the x once something is typed');
  await p.click('#events-filter .qs-x');
  await wait(100);
  ok(await p.inputValue(EV) === '', 'events: the x clears it');
  await p.fill(EV, 'kettle OR garage');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('#events-table tbody tr')).filter((r) => /Fake/.test(r.textContent)).length === 3, null, {timeout: 8000}).catch(() => {});
  R = await evRows();
  ok(R.length === 3 && R.every((t) => /kettle|garage/.test(t)), 'events: a OR b: ' + R.length);
  await p.fill(EV, 'fake -kind:rule');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('#events-table tbody tr')).filter((r) => /Fake/.test(r.textContent)).length === 4, null, {timeout: 8000}).catch(() => {});
  R = await evRows();
  ok(R.length === 4 && !R.some((t) => /light/.test(t)), 'events: -kind:rule: ' + R.length);
  await p.fill(EV, 'light -(porch OR stuck)');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('#events-table tbody tr')).filter((r) => /Fake/.test(r.textContent)).length === 1, null, {timeout: 8000}).catch(() => {});
  R = await evRows();
  ok(R.length === 1 && /hall light turned on/.test(R[0]), 'events: a group not: ' + R.length);
  await p.fill(EV, 'hall');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('#events-table tbody tr')).filter((r) => /Fake/.test(r.textContent)).length === 2, null, {timeout: 8000}).catch(() => {});
  ok((await evRows()).length === 2, 'events: a plain word as before');
  ok(await pop(p) === null, 'events: a whole word filled in at once does not open it');
  await p.fill(EV, '');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('#events-table tbody tr')).filter((r) => /Fake/.test(r.textContent)).length === 7, null, {timeout: 8000}).catch(() => {});
  // a first letter typed into the empty box opens it, on what is typed
  await p.focus(EV);
  await p.keyboard.type('l');
  await wait(200);
  P = await pop(p);
  ok(P && P.rows.some((r) => r.k === 'level:') && !P.rows[0].on, 'events: a first letter opens it, nothing taken for Enter: ' + JSON.stringify(P && P.rows.slice(0, 3)));
  await p.keyboard.press('Tab');
  await wait(150);
  ok(await p.inputValue(EV) === 'level:', 'events: Tab takes the first: ' + JSON.stringify(await p.inputValue(EV)));
  P = await pop(p);
  ok(P && P.rows[0].v === 'info' && P.rows.some((r) => r.v === 'warn') && P.rows.some((r) => r.v === 'crit'),
     'events: and goes on to its values: ' + JSON.stringify(P && P.rows.map((r) => r.v + r.n)));
  await p.keyboard.press('ArrowDown');
  const second = P && P.rows[1] ? P.rows[1].v : '?';
  await p.keyboard.press('Enter');
  await wait(100);
  ok(await p.inputValue(EV) === 'level:' + second + ' ', 'events: arrow down, Enter: ' + JSON.stringify(await p.inputValue(EV)));
  await p.mouse.click(5, 5);
  await p.fill(EV, '');
  await wait(300);

  // ---- the contacts: Ctrl+Space, a group with a space taken quoted, a OR b, -x --------------------------------
  await p.evaluate(() => { showTab('sms'); showSmsSub('contacts'); });
  await p.waitForFunction(() => document.querySelectorAll('#ct-list .ct-name').length === 4, null, {timeout: 15000})
    .catch(async (e) => { out.said.push('contacts: ' + JSON.stringify(await p.evaluate(() => [STATE.tab, (CT.book || []).length, CT.failed, document.getElementById('ct-list') && document.getElementById('ct-list').textContent.slice(0, 300)]))); throw e; });
  const names = () => p.evaluate(() => Array.from(document.querySelectorAll('#ct-list .ct-name')).map((c) => c.textContent).sort().join(','));
  box = await boxRect(p, '#ct-find');
  ok(box && box.fIn, 'contacts: the funnel inside the box: ' + JSON.stringify(box));
  await p.focus('#ct-find');
  await p.keyboard.press('Control+Space');
  await wait(150);
  P = await pop(p);
  ok(P && ['name:', 'number:', 'group:', 'note:'].every((k) => P.rows.some((r) => r.k === k)), 'contacts: its columns: ' + (P ? P.rows.map((r) => r.k).join(' ') : ''));
  await p.keyboard.type('group:');
  await wait(200);
  P = await pop(p);
  ok(P && P.rows.map((r) => r.v + '=' + r.n).join(' ') === 'Rodina=2 Práce=1', 'contacts: the groups, most first: ' + JSON.stringify(P && P.rows.map((r) => r.v + '=' + r.n)));
  await p.screenshot({path: path.join(cfg.shots, 'contacts-values.png'), clip: {x: Math.max(0, box.left - 30), y: Math.max(0, box.bottom - 80), width: 700, height: 340}});
  await p.keyboard.press('Enter');
  await wait(200);
  ok(await p.inputValue('#ct-find') === 'group:Rodina ', 'contacts: taken: ' + JSON.stringify(await p.inputValue('#ct-find')));
  ok(await names() === 'Jana Fakeová,Petr Fake', 'contacts: group:Rodina: ' + await names());
  await p.fill('#ct-find', 'jana OR karel');
  await wait(150);
  ok(await names() === 'Jana Fakeová,Karel Smyšlený', 'contacts: a OR b: ' + await names());
  await p.fill('#ct-find', '-group:rodina');
  await wait(150);
  ok(await names() === 'Eva Testová,Karel Smyšlený', 'contacts: -group: ' + await names());
  await p.fill('#ct-find', 'testova');
  await wait(150);
  ok(await names() === 'Eva Testová', 'contacts: as before, without the accents: ' + await names());
  await p.fill('#ct-find', '000 402');
  await wait(150);
  ok(await names() === 'Petr Fake', 'contacts: a number with a space, as before: ' + await names());
  await p.fill('#ct-find', 'number:*403 OR label:mobil -fake');
  await wait(150);
  ok(await names() === 'Eva Testová,Karel Smyšlený', 'contacts: number:, label:, not: ' + await names());
  await p.fill('#ct-find', 'name:"jana fakeova"');
  await wait(150);
  ok(await names() === 'Jana Fakeová', 'contacts: a quoted name: ' + await names());
  await p.fill('#ct-find', '((');
  await wait(150);
  ok(await names() === 'Eva Testová,Jana Fakeová,Karel Smyšlený,Petr Fake', 'contacts: what cannot be read hides nothing: ' + await names());
  // a value with a space is put in quoted
  await p.fill('#ct-find', '');
  await p.focus('#ct-find');
  await p.keyboard.type('n');
  await wait(100);
  await p.keyboard.press('Backspace');
  await p.keyboard.type('name:karel');
  await wait(200);
  P = await pop(p);
  ok(P && P.rows.length === 1 && P.rows[0].v === 'Karel Smyšlený', 'contacts: name:karel: ' + JSON.stringify(P && P.rows));
  await p.keyboard.press('Tab');
  await wait(150);
  ok(await p.inputValue('#ct-find') === 'name:"Karel Smyšlený" ', 'contacts: quoted: ' + JSON.stringify(await p.inputValue('#ct-find')));
  ok(await names() === 'Karel Smyšlený', 'contacts: and found: ' + await names());
  await p.fill('#ct-find', '');
  await p.mouse.click(5, 5);
  await wait(100);
  ok(await pop(p) === null, 'contacts: a click elsewhere closes it');

  // ---- Settings > The Sensors page: the funnel, kind:, OR, not --------------------------------------------------
  await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
  await p.waitForFunction(() => document.querySelectorAll('#sensorkinds .abk-r').length >= 1, null, {timeout: 15000})
    .catch(async (e) => { out.bad.push('kinds: ' + JSON.stringify(await p.evaluate(() => [document.getElementById('sensorkinds').textContent.slice(0, 300), sensorCandidates(STATE.status).length, (STATE.status.devices || []).map((d) => d.name + '/' + d.kind)]))); throw e; });
  const kindRows = () => p.evaluate(() => Array.from(document.querySelectorAll('#sensorkinds .abk-r .t')).map((t) => t.textContent).sort().join(','));
  const allKinds = await kindRows();
  out.said.push('the kinds: ' + allKinds);
  await (await p.$('#sensorkinds-card')).scrollIntoViewIfNeeded();
  box = await boxRect(p, '#sensorkinds-find');
  ok(box && box.fIn, 'kinds: the funnel inside the box: ' + JSON.stringify(box));
  await p.click('#sensorkinds-card .qs-f');
  await wait(150);
  P = await pop(p);
  ok(P && ['kind:', 'group:', 'name:', 'shown:'].every((k) => P.rows.some((r) => r.k === k)), 'kinds: its columns: ' + (P ? P.rows.map((r) => r.k).join(' ') : ''));
  await p.keyboard.type('name:');
  await wait(200);
  P = await pop(p);
  ok(P && P.rows.length >= 3 && P.rows.every((r) => /^Fake/.test(r.v) && /^\d+$/.test(r.n)), 'kinds: the cards\' names: ' + JSON.stringify(P && P.rows.map((r) => r.v + '=' + r.n)));
  await p.keyboard.press('Escape');
  await p.fill('#sensorkinds-find', 'name:"fake door" OR name:nothing');
  await wait(200);
  ok(await kindRows() === allKinds, 'kinds: a OR b keeps the kind with a door in it: ' + await kindRows());
  await p.fill('#sensorkinds-find', '-name:"fake door"');
  await wait(200);
  ok(await kindRows() === '', 'kinds: -x leaves it out: ' + await kindRows());
  await p.fill('#sensorkinds-find', '');
  await wait(200);
  ok(await kindRows() === allKinds, 'kinds: all again');

  // ---- a thing's object view: its members, name:, kind:proc OR kind:func, -x ----------------------------------
  const ref = await p.evaluate(() => loadObjects().then(() => {
    const o = (OBJ.list || []).find((x) => /Fake climate Kitchen/.test(x.name));
    return o ? o.ref : '';
  }));
  if (ok(ref, 'objects: the climate sensor is an object')) {
    await p.evaluate((r) => openObject(r), ref);
    await p.waitForSelector('#objpop .op-find', {timeout: 8000});
    await wait(500);
    const members = () => p.evaluate(() => Array.from(document.querySelectorAll('#objpop .op-row')).map((r) => {
      const b = r.querySelector('.op-b'); return (b ? b.className.replace('op-b ', '') : '') + ':' + r.querySelector('.op-n').textContent.replace('()', '').replace('\ud83d\udd12', '');
    }));
    const allM = await members();
    out.said.push('members: ' + allM.join(' '));
    await p.click('#objpop .qs-f');
    await wait(150);
    P = await pop(p);
    ok(P && ['name:', 'kind:', 'value:'].every((k) => P.rows.some((r) => r.k === k)), 'objects: its columns: ' + (P ? P.rows.map((r) => r.k).join(' ') : ''));
    await p.keyboard.type('kind:');
    await wait(200);
    P = await pop(p);
    const byKind = {};
    allM.forEach((m) => { const k = m.split(':')[0]; byKind[k] = (byKind[k] || 0) + 1; });
    ok(P && P.rows.length >= 2 && P.rows.every((r) => +r.n === byKind[r.v]), 'objects: the kinds counted: ' + JSON.stringify(P && P.rows.map((r) => r.v + '=' + r.n)) + ' ' + JSON.stringify(byKind));
    await p.keyboard.press('Escape');
    await p.fill('#objpop .op-find', 'kind:proc OR kind:func');
    await wait(200);
    let M = await members();
    ok(M.length === (byKind.proc || 0) + (byKind.func || 0) && M.every((m) => /^(proc|func):/.test(m)), 'objects: a OR b: ' + M.join(' '));
    await p.fill('#objpop .op-find', '-kind:prop');
    await wait(200);
    ok((await members()).join() === M.join(), 'objects: -x the same: ' + (await members()).join(' '));
    await p.fill('#objpop .op-find', 'temp');
    await wait(200);
    M = await members();
    ok(M.length >= 1 && M.every((m) => /temp/i.test(m)) && M.length < allM.length, 'objects: a plain word as before: ' + M.join(' '));
    await p.fill('#objpop .op-find', '');
    await p.screenshot({path: path.join(cfg.shots, 'object-members.png')});
  }
  ok(!errors.length, 'desktop: page errors: ' + errors.join(' | '));
  await ctx.close();

  // ---- a phone: 420 wide, a finger -----------------------------------------------------------------------------
  const ph = await b.newContext({viewport: {width: 420, height: 860}, colorScheme: 'dark', deviceScaleFactor: 2, hasTouch: true, isMobile: true});
  const q = await ph.newPage();
  const perr = [];
  q.on('pageerror', (e) => perr.push(String(e).slice(0, 300)));
  await q.goto(cfg.base + '/');
  await q.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
    headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
  await q.goto(cfg.base + '/');
  await q.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
  await q.evaluate(() => { showTab('sms'); showSmsSub('contacts'); });
  await q.waitForFunction(() => document.querySelectorAll('#ct-list .ct-name').length === 4, null, {timeout: 15000});
  await (await q.$('#ct-find')).scrollIntoViewIfNeeded();
  await q.tap('#ct-bar .qs-f, .ct-find-wrap .qs-f');
  await wait(250);
  P = await pop(q);
  ok(P && P.left >= 0 && P.right <= P.vw && P.width <= 420, 'phone: the list fits the screen: ' + JSON.stringify(P && [P.left, P.right, P.vw]));
  ok(P && P.rows.some((r) => r.k === 'group:'), 'phone: a tap on the funnel opens it');
  const g = await q.$$('.qs-pop .qs-row');
  const gi = P ? P.rows.findIndex((r) => r.k === 'group:') : -1;
  if (gi >= 0) await g[gi].tap();
  await wait(250);
  ok(await q.inputValue('#ct-find') === 'group:', 'phone: a tap takes a column: ' + JSON.stringify(await q.inputValue('#ct-find')));
  P = await pop(q);
  ok(P && P.rows.some((r) => r.v === 'Rodina'), 'phone: and shows its values');
  await q.screenshot({path: path.join(cfg.shots, 'phone-contacts.png')});
  const wide = await q.evaluate(() => [document.documentElement.scrollWidth, window.innerWidth]);
  ok(wide[0] <= wide[1] + 1, 'phone: nothing wider than the window: ' + wide);
  ok(!perr.length, 'phone: page errors: ' + perr.join(' | '));
  await b.close();
  console.log(JSON.stringify(out));
  process.exit(0);
})().catch((e) => { out.bad.push('the script: ' + (e && e.stack || e)); console.log(JSON.stringify(out)); process.exit(0); });
