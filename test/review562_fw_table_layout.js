// The page half of test/review562_fw_table_layout.py: the two repository tables of the Firmware card (the gateway
// firmware and the Radio firmware) with a mixed repository, measured at 2560 … 360 px. For every row: no cell's
// content (what is drawn, after its own clipping) reaches into a neighbouring cell, the cells do not overlap, nothing
// sticks out of the row; where the header shows, each header cell spans exactly its column in every row and its label
// fits; the SHA-256 is cut short with the whole of it in its title; the page never scrolls sideways.
// Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

const now = Math.floor(Date.now() / 1000);
const sha = n => Array.from({length: 64}, (_, i) => '0123456789abcdef'[(i * 7 + n) % 16]).join('');
const REPO = [
  {id: 'fw-gen', version: '1.2.0', chip: 'esp32s3', board: 'generic', size: 2201000, sha256: sha(1), notes: '', origin: 'github',
   signed_by: 'zigmon-release-2026', running_on: ['Hall', 'Kitchen'], build: now - 86400, uploaded_at: now - 3600, kind: 'gateway'},
  {id: 'fw-slzb', version: '1.2.0', chip: 'esp32s3', board: 'slzb-06mg26u', board_name: 'SMLIGHT SLZB-06Mg26U', size: 2210000, sha256: sha(2),
   notes: '', origin: 'github', signed_by: 'zigmon-release-2026', running_on: ['Garage stick'], build: now - 86400, uploaded_at: now - 3600, kind: 'gateway'},
  {id: 'fw-long', version: '1.1.0', chip: 'esp32c6', board: 'some-very-long-board-name', board_name: 'Waveshare ESP32-C6 Zigbee and Thread development board (rev. 2)',
   size: 1985000, sha256: sha(3), notes: 'A hand-built image with the long notes somebody typed when uploading it to the repository, for the attic',
   origin: 'upload', uploaded_by: 'owner', running_on: [], build: now - 864000, uploaded_at: now - 86400, kind: 'gateway'},
  {id: 'fw-old', version: '1.0.12', chip: 'esp32', board: 'generic', size: 1650000, sha256: sha(4), notes: '', origin: 'upload',
   uploaded_by: 'owner', running_on: ['Living room', 'Bedroom', 'A gateway with a long name'], build: now - 8640000, uploaded_at: now - 864000, kind: 'gateway'},
];
const RADIO = [
  {id: 'rfw-gh', version: '1.0.3', target: 'efr32mg26', board: 'slzb-06mg26u', board_name: 'SMLIGHT SLZB-06Mg26U', size: 233000, sha256: sha(5),
   notes: '', origin: 'github', signed_by: 'zigmon-release-2026', running_on: ['Garage stick'], uploaded_at: now - 3600, kind: 'radio'},
  {id: 'rfw-up', version: '1.0.2', target: 'efr32mg26', board: 'slzb-06mg26u', board_name: 'SMLIGHT SLZB-06Mg26U', size: 231000, sha256: sha(6),
   notes: 'The one before, kept for a rollback by hand', origin: 'upload', uploaded_by: 'owner', running_on: [], uploaded_at: now - 86400, kind: 'radio'},
];

(async () => {
  const b = await chromium.launch();
  let signedIn = null;
  for (const vw of [[2560, 'wide'], [1920, 'desktop'], [1280, 'laptop'], [1024, 'small'], [860, 'tablet'], [390, 'phone'], [360, 'narrow']].filter(v => !process.env.ONLY_VW || process.env.ONLY_VW.split(',').indexOf(String(v[0])) >= 0)) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: 1400}, colorScheme: 'dark', deviceScaleFactor: vw[0] < 500 ? 2 : 1});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[0] + ' px: ';
    // the daemon's own answer, with the mixed repository in it
    await p.route(u => /[?&]api=esp-admin(&|$)/.test(u.search), async route => {
      if (route.request().method() !== 'GET') return route.continue();
      const r = await route.fetch();
      let body = {};
      try { body = await r.json(); } catch (e) { return route.fulfill({response: r}); }
      const fw = Object.assign({settings: {}, batches: []}, body.firmware || {});
      fw.repo = REPO; fw.radio = RADIO;
      fw.radio_names = Object.assign({efr32mg26: 'EFR32MG26'}, fw.radio_names || {});
      fw.boards = Object.assign({'slzb-06mg26u': 'SMLIGHT SLZB-06Mg26U'}, fw.boards || {});
      body.firmware = fw;
      return route.fulfill({response: r, contentType: 'application/json', body: JSON.stringify(body)});
    });
    if (!signedIn) {           // one sign-in, its cookie taken to every width (signing in again and again gets throttled)
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      signedIn = await ctx.cookies();
    } else await ctx.addCookies(signedIn);
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    // the gateways' card is loaded when the section shows; asked again if that first answer is slow to come
    let shown = false;
    for (let i = 0; i < 6 && !shown; i++) {
      try { await p.waitForSelector('#esp-fw-host .espfw-rrepo .espfw-tr[data-rfw]', {timeout: 5000}); shown = true; }
      catch (e) { await p.evaluate(() => { if (typeof loadEsp === 'function') loadEsp(true); }); }
    }
    if (!shown) { await p.screenshot({path: cfg.shots + '/no-table-' + vw[0] + '.png'}); throw new Error('the Firmware card never showed its tables'); }
    await p.waitForTimeout(400);
    const m = await p.evaluate(() => {
      const R = r => ({l: r.left, r: r.right, t: r.top, b: r.bottom});
      const inter = (a, c) => Math.max(0, Math.min(a.r, c.r) - Math.max(a.l, c.l)) * Math.max(0, Math.min(a.b, c.b) - Math.max(a.t, c.t));
      // what a cell draws: every element and every piece of text in it, cut by any clipping box up to the cell
      function drawn(cell) {
        const boxes = [];
        const clipOf = node => {
          let c = null;
          for (let e = node.nodeType === 1 ? node.parentElement : node.parentElement; e && e !== cell.parentElement; e = e.parentElement) {
            const s = getComputedStyle(e);
            if (s.overflowX !== 'visible' || s.overflowY !== 'visible') {
              const r = R(e.getBoundingClientRect());
              c = c ? {l: Math.max(c.l, r.l), r: Math.min(c.r, r.r), t: Math.max(c.t, r.t), b: Math.min(c.b, r.b)} : r;
            }
          }
          return c;
        };
        const add = (rect, node) => {
          if (rect.width < 0.5 || rect.height < 0.5) return;
          let r = R(rect);
          const c = clipOf(node);
          if (c) r = {l: Math.max(r.l, c.l), r: Math.min(r.r, c.r), t: Math.max(r.t, c.t), b: Math.min(r.b, c.b)};
          if (r.r - r.l > 0.5 && r.b - r.t > 0.5) boxes.push(r);
        };
        const walk = n => {
          for (const k of n.childNodes) {
            if (k.nodeType === 3 && k.textContent.trim()) {
              const rg = document.createRange(); rg.selectNodeContents(k);
              for (const rr of rg.getClientRects()) add(rr, k);
            } else if (k.nodeType === 1 && getComputedStyle(k).display !== 'none') {
              add(k.getBoundingClientRect(), k);
              walk(k);
            }
          }
        };
        walk(cell);
        return boxes;
      }
      const tables = Array.from(document.querySelectorAll('#esp-fw-host .espfw-repo')).map(tbl => {
        const head = tbl.querySelector('.espfw-th');
        const headShown = head && getComputedStyle(head).display !== 'none';
        const rows = Array.from(tbl.querySelectorAll('.espfw-tr:not(.espfw-th)'));
        const T = {name: tbl.classList.contains('espfw-rrepo') ? 'radio' : 'gateway', tbl: R(tbl.getBoundingClientRect()), headShown,
                   head: [], rows: [], problems: []};
        if (headShown) T.head = Array.from(head.children).map(c => {
          const r = R(c.getBoundingClientRect());
          const rg = document.createRange(); rg.selectNodeContents(c);
          const tr = Array.from(rg.getClientRects()).map(R);
          return {box: r, text: c.textContent, fits: c.scrollWidth <= c.clientWidth + 1 && tr.every(x => x.l >= r.l - 1 && x.r <= r.r + 1),
                  lines: new Set(tr.map(x => Math.round(x.t))).size};
        });
        rows.forEach((row, ri) => {
          const rr = R(row.getBoundingClientRect());
          const cells = Array.from(row.children).filter(c => getComputedStyle(c).display !== 'none');
          const cb = cells.map(c => R(c.getBoundingClientRect()));
          const name = i => (cells[i].className || cells[i].tagName) + ' of row ' + (ri + 1);
          T.rows.push(cb);
          cells.forEach((c, i) => {
            const mine = drawn(c);
            mine.forEach(x => {
              if (x.l < rr.l - 1 || x.r > rr.r + 1) T.problems.push(name(i) + ' sticks out of its row: ' + JSON.stringify([Math.round(x.l), Math.round(x.r)]) + ' row ' + JSON.stringify([Math.round(rr.l), Math.round(rr.r)]));
              cb.forEach((o, j) => {
                if (j !== i && inter(x, o) > 2) T.problems.push(name(i) + ' is drawn into ' + name(j) + ' (' + Math.round(inter(x, o)) + ' px²) "' + c.textContent.slice(0, 40) + '"');
              });
            });
            cb.forEach((o, j) => { if (j > i && inter(cb[i], o) > 2) T.problems.push(name(i) + ' overlaps ' + name(j)); });
          });
          const s = row.querySelector('.espfw-sha');
          const full = s && (s.title || s.dataset.said || s.getAttribute('aria-label') || '');
          if (s && !(full.indexOf(s.textContent.replace(/[….\s]+$/, '')) === 0 && full.length === 64 && s.textContent.replace(/[….\s]+$/, '').length < 64)) T.problems.push('the SHA-256 of row ' + (ri + 1) + ' is not cut short with the whole in its title: ' + s.textContent + ' / ' + full);
        });
        return T;
      });
      return {tables, overflow: document.documentElement.scrollWidth > window.innerWidth + 1, sw: document.documentElement.scrollWidth};
    });
    ok(m.tables.length === 2, W + 'the two tables are not there: ' + m.tables.length);
    ok(!m.overflow, W + 'the page scrolls sideways (' + m.sw + ')');
    for (const T of m.tables) {
      const N = W + T.name + ' table: ';
      ok(T.rows.length === (T.name === 'radio' ? RADIO.length : REPO.length), N + 'rows ' + T.rows.length);
      ok(!T.problems.length, N + T.problems.slice(0, 6).join(' | '));
      if (T.headShown) {
        // the header's columns are the cells' columns, in every row
        const mis = [];
        T.rows.forEach((cb, ri) => {
          if (cb.length !== T.head.length) { mis.push('row ' + (ri + 1) + ' has ' + cb.length + ' cells, the header ' + T.head.length); return; }
          cb.forEach((c, i) => {
            const h = T.head[i].box;
            if (Math.abs(c.l - h.l) > 1 || Math.abs(c.r - h.r) > 1)
              mis.push('"' + T.head[i].text + '" ' + [Math.round(h.l), Math.round(h.r)] + ' vs row ' + (ri + 1) + ' ' + [Math.round(c.l), Math.round(c.r)]);
          });
        });
        ok(!mis.length, N + 'the header does not line up: ' + mis.slice(0, 4).join(' | '));
        ok(T.head.every(h => h.fits && h.lines === 1 || !h.text), N + 'a header label is crammed: ' + T.head.filter(h => !(h.fits && h.lines === 1) && h.text).map(h => h.text + ' (' + h.lines + ' lines)').join(', '));
        ok(T.head.slice(0, -1).every(h => h.box.r - h.box.l >= 48), N + 'a column narrower than 48 px: ' + T.head.map(h => Math.round(h.box.r - h.box.l)).join(','));
      }
      // the columns while the table has room for them (900 px), the stacked cards below that
      const tw = T.tbl.r - T.tbl.l;
      if (Math.abs(tw - 901) > 3) ok(T.headShown === tw >= 901, N + 'the header ' + (T.headShown ? 'shown' : 'hidden') + ' in a table ' + Math.round(tw) + ' px wide');
    }
    // at a desktop width the two tables keep the same columns
    const [g, r] = m.tables;
    if (g && r && g.headShown && r.headShown && Math.abs((g.tbl.r - g.tbl.l) - (r.tbl.r - r.tbl.l)) < 1)
      ok(g.head.every((h, i) => r.head[i] && Math.abs(h.box.l - r.head[i].box.l) <= 1 && Math.abs(h.box.r - r.head[i].box.r) <= 1),
         W + 'the gateway and the radio table have different columns: ' + g.head.map(h => Math.round(h.box.l)) + ' / ' + r.head.map(h => Math.round(h.box.l)));
    const repo = await p.$('#esp-fw-host .espfw-repo:not(.espfw-rrepo)');
    if (repo) await repo.screenshot({path: cfg.shots + '/fw-repo-' + vw[0] + '.png'});
    const radio = await p.$('#esp-fw-host .espfw-radio');
    if (radio) await radio.screenshot({path: cfg.shots + '/fw-radio-' + vw[0] + '.png'});
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
