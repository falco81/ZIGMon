// The page half of test/review597_core2_sdfiles.py: the System page's microSD card on a Core2 (esp32/tests/webmock.py
// "core2") - the card, its use and partitions, the file manager (browse, filter, sort, new folder, upload, download,
// rename / move, delete) and Format with its progress. A desktop and a phone. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const calls = (p) => p.evaluate(async () => (await (await fetch('/api/sdcard/__calls')).json()).calls);
const look = () => ({
  badge: ((document.querySelector('.sd-card h2 .badge') || {}).textContent) || '',
  use: ((document.querySelector('.sd-use') || {}).innerText) || '',
  bar: (() => { const i = document.querySelector('.sd-use-bar i'); return i ? parseFloat(i.style.width) : -1; })(),
  map: [...document.querySelectorAll('.sd-map i')].map((i) => i.className + ':' + (i.textContent || '')),
  parts: ((document.querySelector('.sd-parts') || {}).innerText) || '',
  kv: ((document.querySelector('.sd-card dl.kv') || {}).innerText) || '',
  crumbs: [...document.querySelectorAll('.sd-crumbs .sd-crumb')].map((b) => b.textContent + (b.classList.contains('on') ? '*' : '')),
  rows: [...document.querySelectorAll('.sd-files .sd-row')].map((r) => r.dataset.name),
  sum: ((document.querySelector('.sd-sum') || {}).textContent) || '',
  fmt: (() => { const b = document.querySelector('.sd-fmt'); return b && !b.hidden ? b.innerText : ''; })(),
  wide: document.documentElement.scrollWidth > window.innerWidth + 1,
});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2, acceptDownloads: true});
    const p = await ctx.newPage();
    const errors = [], raws = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/sdcard\/upload\?/.test(r.url())) raws.push({url: r.url(), n: (r.postDataBuffer() || Buffer.alloc(0)).length}); });
    const T = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/#/', {waitUntil: 'load'});
      await wait(600);
      await p.evaluate(() => fetch('/api/sdcard/__reset', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-Gw-Csrf': '1'}, body: '{}'}));
      await p.goto(cfg.base + '/#/system', {waitUntil: 'load'});
      await p.waitForSelector('.sd-files .sd-row', {timeout: 15000});
      await wait(900);
      let l = await p.evaluate(look);
      ok(l.badge === 'mounted', T + 'the card mounted: ' + l.badge);
      ok(/used of 14\.\d GB/.test(l.use) && /Free/.test(l.use) && l.bar >= 0.5 && l.bar < 5, T + 'how full: ' + JSON.stringify([l.use, l.bar]));
      ok(l.map.length === 2 && /k-gap/.test(l.map[0]) && /k-fat:FAT32/.test(l.map[1]), T + 'the map: reserved, then FAT32: ' + JSON.stringify(l.map));
      ok(/Partition 1 · FAT32/.test(l.parts) && /type 0x0c/.test(l.parts) && /from sector 8192/.test(l.parts), T + 'the partition: ' + l.parts);
      ok(/ZIGMON/.test(l.kv) && /5A1E-0C2D/.test(l.kv) && /32 KB/.test(l.kv) && /MBR/.test(l.kv) && /SDHC/.test(l.kv), T + 'label, serial, cluster, table: ' + l.kv);
      ok(JSON.stringify(l.crumbs) === '["microSD*"]', T + 'at the root: ' + JSON.stringify(l.crumbs));
      ok(l.rows[0] === 'photos' && l.rows.includes('rec') && l.rows.includes('sounds') && l.rows.includes('zigmon') && l.rows.includes('notes.txt') && !l.rows.includes('..'),
        T + 'the root: folders first: ' + JSON.stringify(l.rows));
      ok(!l.wide, T + 'nothing wider than the screen');
      await p.screenshot({path: cfg.shots + '/' + vw[2] + '-root.png', fullPage: true});
      // into /photos/2026, the breadcrumbs, Up
      await p.click('.sd-files .sd-row[data-name="photos"] button.sd-open');
      await p.waitForSelector('.sd-files .sd-row[data-name="2026"]', {timeout: 5000});
      await p.click('.sd-files .sd-row[data-name="2026"] button.sd-open');
      await p.waitForSelector('.sd-files .sd-row[data-name="garden.jpg"]', {timeout: 5000});
      l = await p.evaluate(look);
      ok(JSON.stringify(l.crumbs) === '["microSD","photos","2026*"]' && l.rows[0] === '..', T + 'in /photos/2026 with Up: ' + JSON.stringify([l.crumbs, l.rows]));
      await p.click('.sd-crumbs .sd-crumb[data-path="/"]');
      await p.waitForSelector('.sd-files .sd-row[data-name="notes.txt"]', {timeout: 5000});
      // the shared filter: field syntax
      await p.fill('.sd-fm input[type=search]', 'kind:folder');
      await wait(300);
      l = await p.evaluate(look);
      ok(l.rows.length === 4 && !l.rows.includes('notes.txt') && /4 shown/.test(l.sum), T + 'kind:folder: ' + JSON.stringify([l.rows, l.sum]));
      ok(!!(await p.$('.sd-fm .qs-wrap, .sd-fm .qs-x, .sd-fm [class*="qs"]')), T + 'the shared filter (qsAttach)');
      await p.fill('.sd-fm input[type=search]', '');
      await wait(200);
      // sort by size, descending: within the folders first
      await p.selectOption('.sd-fm select.sd-sort', 'size');
      await p.click('.sd-fm button.sd-dir');
      await wait(200);
      l = await p.evaluate(look);
      ok(l.rows.indexOf('notes.txt') === l.rows.length - 1, T + 'sorted by size, largest first: ' + JSON.stringify(l.rows));
      // a new folder, then into it
      await p.click('.sd-fm button[data-act="sd-mkdir"]');
      await p.fill('#sheet input[data-key="sd_name"]', 'bad/name');
      ok(await p.evaluate(() => document.querySelector('#sheet button[type=submit]').disabled), T + 'a name with / refused in the page');
      await p.fill('#sheet input[data-key="sd_name"]', 'Holiday ' + vw[2]);
      await p.click('#sheet button[type=submit]');
      await p.waitForSelector('.sd-files .sd-row[data-name="Holiday ' + vw[2] + '"]', {timeout: 5000});
      await p.click('.sd-files .sd-row[data-name="Holiday ' + vw[2] + '"] button.sd-open');
      await p.waitForFunction((n) => (document.querySelector('.sd-crumbs .sd-crumb.on') || {}).textContent === n, 'Holiday ' + vw[2], {timeout: 5000});
      // an upload into it: 40 000 bytes in 3 raw pieces of at most 16 KB
      const data = Buffer.alloc(40000);
      for (let i = 0; i < data.length; i++) data[i] = (i * 7) & 255;
      raws.length = 0;
      await p.setInputFiles('.sd-fm input[type=file]', {name: 'clip one.bin', mimeType: 'application/octet-stream', buffer: data});
      await p.waitForSelector('.sd-files .sd-row[data-name="clip one.bin"]', {timeout: 10000});
      ok(raws.length === 3 && raws.every((r) => r.n <= 16384) && /path=%2FHoliday%20/.test(raws[0].url) && /offset=0&total=40000/.test(raws[0].url) && /offset=16384/.test(raws[1].url) && /offset=32768/.test(raws[2].url),
        T + 'uploaded in 3 raw pieces: ' + JSON.stringify(raws.map((r) => [r.url.split('?')[1], r.n])));
      // download: a one-time link with the file's bytes
      const [dl] = await Promise.all([p.waitForEvent('download', {timeout: 10000}), p.click('.sd-files .sd-row[data-name="clip one.bin"] button[data-act="sd-download"]')]);
      const got = fs.readFileSync(await dl.path());
      ok(dl.suggestedFilename() === 'clip one.bin' && got.equals(data), T + 'downloaded the same 40 000 bytes: ' + dl.suggestedFilename() + ' ' + got.length);
      // rename and move to /rec
      await p.click('.sd-files .sd-row[data-name="clip one.bin"] button[data-act="sd-rename"]');
      await p.fill('#sheet input[data-key="sd_name"]', 'clip two.bin');
      await p.fill('#sheet input[data-key="sd_folder"]', '/rec');
      await p.click('#sheet button[type=submit]');
      await wait(900);
      let c = await calls(p);
      ok(c.some((x) => x[0] === '/rename' && x[1].path === '/Holiday ' + vw[2] + '/clip one.bin' && x[1].to === '/rec/clip two.bin'), T + 'renamed and moved: ' + JSON.stringify(c.filter((x) => x[0] === '/rename')));
      l = await p.evaluate(look);
      ok(!l.rows.includes('clip one.bin'), T + 'gone from here: ' + JSON.stringify(l.rows));
      // back to the root: delete the folder (asked first: everything in it)
      await p.click('.sd-crumbs .sd-crumb[data-path="/"]');
      await p.waitForSelector('.sd-files .sd-row[data-name="photos"]', {timeout: 5000});
      await p.click('.sd-files .sd-row[data-name="photos"] button[data-act="sd-delete"]');
      await p.waitForSelector('#sheet h2', {timeout: 5000});
      const said = await p.evaluate(() => document.querySelector('#sheet').innerText);
      ok(/everything in it/.test(said), T + 'a folder: asked about everything in it: ' + said.slice(0, 120));
      await p.evaluate(() => [...document.querySelectorAll('#sheet button')].find((x) => /^Delete$/.test(x.textContent.trim())).click());
      await p.waitForFunction(() => !document.querySelector('.sd-files .sd-row[data-name="photos"]'), null, {timeout: 5000});
      c = await calls(p);
      ok(c.some((x) => x[0] === '/delete' && x[1].path === '/photos' && x[1].recursive === true), T + 'deleted with everything in it');
      await p.screenshot({path: cfg.shots + '/' + vw[2] + '-files.png', fullPage: true});
      // Format: off until FORMAT is typed, then the progress, then an empty card
      await p.click('.sd-card button[data-act="sd-format"]');
      await p.waitForSelector('#sheet input[data-key="sd_confirm"]', {timeout: 5000});
      const dis = () => p.evaluate(() => document.querySelector('#sheet button[data-act="sd-format-go"]').disabled);
      ok(await dis(), T + 'Format off before FORMAT');
      await p.fill('#sheet input[data-key="sd_confirm"]', 'format');
      ok(await dis(), T + 'still off for "format"');
      await p.fill('#sheet input[data-key="sd_confirm"]', 'FORMAT');
      ok(!(await dis()), T + 'on once FORMAT is typed');
      await p.click('#sheet button[data-act="sd-format-go"]');
      await p.waitForFunction(() => /Formatting: Writing the file allocation table/.test((document.querySelector('.sd-fmt') || {}).innerText || ''), null, {timeout: 5000});
      l = await p.evaluate(look);
      const pct = +((/(\d+) %/.exec(l.fmt) || [])[1] || -1);
      ok(pct > 5 && pct < 93 && /File allocation table/.test(l.fmt) && /Root folder/.test(l.fmt) && /\d+\.\d s/.test(l.fmt) && l.badge === 'formatting…', T + 'the progress: ' + JSON.stringify([l.fmt, l.badge]));
      await p.screenshot({path: cfg.shots + '/' + vw[2] + '-format.png', fullPage: true});
      await p.waitForFunction(() => /Formatted \(FAT32\)/.test((document.querySelector('.sd-fmt') || {}).innerText || ''), null, {timeout: 8000});
      await wait(800);
      l = await p.evaluate(look);
      ok(/100 %/.test(l.fmt) && l.badge === 'mounted' && JSON.stringify(l.rows) === '["rec","sounds"]', T + 'done, the card empty: ' + JSON.stringify([l.fmt, l.badge, l.rows]));
      c = await calls(p);
      ok(c.filter((x) => x[0] === '/format').length === 1 && c.find((x) => x[0] === '/format')[1].confirm === 'FORMAT', T + 'format posted once with FORMAT');
      ok(!errors.length, T + 'no page errors: ' + errors.join(' | '));
    } catch (e) {
      try { await p.screenshot({path: cfg.shots + '/' + vw[2] + '-fail.png', fullPage: true}); } catch (e2) { /* */ }
      out.bad.push(T + String(e).slice(0, 400) + (errors.length ? ' - page errors: ' + errors.join(' | ') : ''));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push(String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
