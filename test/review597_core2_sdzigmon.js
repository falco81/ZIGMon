// The page half of test/review597_core2_sdzigmon.py: a Core2's microSD card in ZIGMon (web/index.php through php -S) -
// the gateway sheet's microSD card section (its use, partition, label, the folders, an upload through ZIGMon, the
// download link, the shared filter) and the Audio tab's tape log with the recordings on the card (On the card, Copy to
// ZIGMon). A desktop and a phone. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const look = () => {
  const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="sdcard"]');
  if (!s) return null;
  return {
    nav: Array.from(document.querySelectorAll('#esp-sheet .esp-sh-nav button')).map((b) => b.textContent),
    pill: ((s.querySelector('.esp-sd-h .esp-status') || {}).textContent) || '',
    used: ((s.querySelector('.esp-sd-h') || {}).textContent) || '',
    bar: !!s.querySelector('.esp-sd-bar i'),
    map: Array.from(s.querySelectorAll('.esp-sd-map i')).map((i) => i.className + ':' + i.textContent),
    parts: ((s.querySelector('.esp-sd-parts') || {}).textContent) || '',
    facts: Array.from(s.querySelectorAll('.esp-fact')).map((f) => f.querySelector('.k').textContent + '=' + f.querySelector('.v').textContent),
    crumbs: Array.from(s.querySelectorAll('.esp-sd-crumb')).map((b) => b.textContent + (b.classList.contains('on') ? '*' : '')),
    rows: Array.from(s.querySelectorAll('.esp-sd-rows .esp-sd-row')).map((r) => r.dataset.name),
    dl: Array.from(s.querySelectorAll('.esp-sd-rows a.esp-sd-dl')).map((a) => a.getAttribute('href')),
    qs: !!s.querySelector('.esp-sd-bar2 input[data-key="sd-q"]') && !!s.querySelector('.esp-sd-bar2 [class*="qs"]'),
    up: ((s.querySelector('.esp-sd-up') || {}).textContent) || '',
    wide: document.documentElement.scrollWidth > window.innerWidth + 1,
  };
};
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length >= 1, null, {timeout: 20000});
      await p.evaluate((g) => { ESP_SD.gw = null; espGwOpen(g, 'sdcard'); }, cfg.gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-sd-rows .esp-sd-row'), null, {timeout: 20000});
      await wait(500);
      let s = await p.evaluate(look);
      ok(s && s.nav.some((t) => /microSD card/.test(t)), W + 'the sheet has microSD card: ' + JSON.stringify(s && s.nav));
      ok(s && /Mounted/.test(s.pill) && /used of 14\.8 GB/.test(s.used) && s.bar, W + 'mounted, how full: ' + JSON.stringify(s && [s.pill, s.used]));
      ok(s && s.map.length === 2 && /gap/.test(s.map[0]) && /fat:FAT32/.test(s.map[1]) && /Partition 1 · FAT32/.test(s.parts) && /from sector 8192/.test(s.parts),
        W + 'the partitions: ' + JSON.stringify(s && [s.map, s.parts]));
      ok(s && s.facts.includes('Volume label=CORE2') && s.facts.includes('Cluster size=32 KB') && s.facts.includes('Partition table=MBR'),
        W + 'label, cluster, table: ' + JSON.stringify(s && s.facts));
      ok(s && s.qs, W + 'the shared filter (qsAttach)');
      ok(s && s.rows.includes('rec') && s.rows.includes('notes.txt') && s.rows.indexOf('notes.txt') > s.rows.indexOf('rec'), W + 'folders first: ' + JSON.stringify(s && s.rows));
      ok(s && !s.wide, W + 'nothing wider than the window');
      // (5.96.4) the sheet redraws by itself: the card's content stays (it showed, then went blank)
      await p.evaluate(() => espSheetDraw());
      await wait(400);
      await p.evaluate(() => espSheetDraw());
      await wait(400);
      const kept = await p.evaluate(() => !!document.querySelector('#esp-sheet .esp-sd .esp-sd-ov') && document.querySelectorAll('#esp-sheet .esp-sd .esp-sd-row').length > 0);
      ok(kept, W + 'the card and its files still there after the sheet redrew');
      await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-sdcard.png'});
      // into /rec: the download links go through ZIGMon
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-sd-row[data-name="rec"] .esp-sd-open').click());
      await p.waitForFunction(() => Array.from(document.querySelectorAll('#esp-sheet .esp-sd-crumb')).some((b) => b.classList.contains('on') && /rec/.test(b.textContent)), null, {timeout: 10000});
      await wait(400);
      s = await p.evaluate(look);
      ok(s && s.rows[0] === '..' && s.dl.some((h) => h === '?api=esp-sdfile&id=' + cfg.gw + '&path=%2Frec%2Frec-20261230-174502.wav&dl=1'),
        W + 'in /rec, Up, a download through ZIGMon: ' + JSON.stringify(s && [s.rows, s.dl]));
      // an upload through ZIGMon into /rec
      const data = Buffer.alloc(20000, 7);
      await p.setInputFiles('#esp-sheet input.esp-sd-file', {name: vw[2] + ' note.bin', mimeType: 'application/octet-stream', buffer: data});
      await p.waitForFunction((n) => !!document.querySelector('#esp-sheet .esp-sd-row[data-name="' + n + '"]'), vw[2] + ' note.bin', {timeout: 15000});
      ok(true, W + 'uploaded through ZIGMon, listed');
      const got = await p.evaluate(async (u) => { const r = await fetch(u); return [r.status, (await r.arrayBuffer()).byteLength]; },
        '?api=esp-sdfile&id=' + cfg.gw + '&path=' + encodeURIComponent('/rec/' + vw[2] + ' note.bin') + '&dl=1');
      ok(got[0] === 200 && got[1] === 20000, W + 'and downloaded back through ZIGMon: ' + JSON.stringify(got));
      // the Audio tab: the card's recording in the tape log, Copy to ZIGMon
      await p.evaluate(() => { espSheetClose(); showTab('audio'); });
      await p.waitForFunction(() => document.querySelector('#aud-rows .aud-tr.card'), null, {timeout: 20000});
      await wait(500);
      const t = await p.evaluate(() => Array.from(document.querySelectorAll('#aud-rows .aud-tr')).map((r) => ({card: r.classList.contains('card'), text: r.innerText,
        copy: !!r.querySelector('.aud-copy'), dl: (r.querySelector('a.aud-ib') || {}).getAttribute ? r.querySelector('a.aud-ib').getAttribute('href') : ''})));
      const card = t.filter((r) => r.card);
      ok(card.length === 1 && /On the card/.test(card[0].text) && /Hall Core2/.test(card[0].text) && card[0].copy &&
        /api=esp-sdfile&id=/.test(card[0].dl), W + 'the card\'s recording in the tape log: ' + JSON.stringify(card));
      await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-tapelog.png'});
      const before = t.filter((r) => !r.card).length;
      await p.evaluate(() => document.querySelector('#aud-rows .aud-tr.card .aud-copy').click());
      await p.waitForFunction((n) => Array.from(document.querySelectorAll('#aud-rows .aud-tr')).filter((r) => !r.classList.contains('card')).length > n, before, {timeout: 20000});
      const after = await p.evaluate(() => Array.from(document.querySelectorAll('#aud-rows .aud-tr:not(.card)')).map((r) => r.innerText));
      ok(after.some((x) => /Copied from the card/.test(x)), W + 'Copy to ZIGMon: a ZIGMon recording now: ' + JSON.stringify(after));
      // the filter: kept:card
      await p.fill('#aud-q', 'kept:card');
      await wait(300);
      const fl = await p.evaluate(() => Array.from(document.querySelectorAll('#aud-rows .aud-tr')).map((r) => r.classList.contains('card')));
      ok(fl.length === 1 && fl[0], W + 'kept:card shows the card\'s only: ' + JSON.stringify(fl));
      await p.fill('#aud-q', '');
      ok(!errors.length, W + 'no page errors: ' + errors.join(' | '));
    } catch (e) {
      try { await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-fail.png'}); } catch (e2) { /* */ }
      out.bad.push(W + String(e).slice(0, 400) + (errors.length ? ' - page errors: ' + errors.join(' | ') : ''));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push(String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
