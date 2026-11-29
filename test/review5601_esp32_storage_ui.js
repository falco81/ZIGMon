// The page half of test/review5601_esp32_storage.py: the gateway's System page, its Storage card in five
// webmock states (fw-6mb: the 2 x 6 MB layout), at a desktop's width and a phone's, with a screenshot of the card into cfg.shots.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

const read = () => {
  const c = document.querySelector('.st-card');
  if (!c) return null;
  // the shown text nodes, each trimmed, joined with one space (textContent runs "Storage" into its badge)
  const t = (e) => {
    if (!e) return '';
    const w = document.createTreeWalker(e, NodeFilter.SHOW_TEXT), parts = [];
    for (let n = w.nextNode(); n; n = w.nextNode()) { const x = n.nodeValue.replace(/\s+/g, ' ').trim(); if (x && n.parentElement.getClientRects().length) parts.push(x); }
    return parts.join(' ');
  };
  const boxes = Array.from(c.querySelectorAll('.st-box'));
  return {
    title: t(c.querySelector('h2')),
    map: Array.from(c.querySelectorAll('.st-map i')).map((i) => i.className + ':' + t(i)),
    legend: Array.from(c.querySelectorAll('.st-legend > span')).map(t),
    apps: Array.from(c.querySelectorAll('.st-app')).map((a) => ({text: t(a), run: a.classList.contains('run'),
      bar: (a.querySelector('.st-bar i') || {}).style.width, low: a.querySelector('.st-bar').classList.contains('low')})),
    appsHelp: t(boxes[0] && boxes[0].querySelector(':scope > .help')),
    nvs: t(boxes[1]), nvsLow: !!(boxes[1] && boxes[1].querySelector('.mem-bar.low')),
    nvsBar: boxes[1] && (boxes[1].querySelector('.mem-bar i') || {}).style.width,
    others: Array.from(c.querySelectorAll('.st-item')).map(t),
    rows: Array.from(c.querySelectorAll('.st-table tbody tr')).map((r) => Array.from(r.cells).map(t)),
    tableFits: (() => { const w = c.querySelector('.st-tw'); return w.scrollWidth <= w.clientWidth + 1; })(),
    cardInGrid: !!c.closest('.grid'),
    after: c.previousElementSibling && c.previousElementSibling.classList.contains('grid'),
    overflow: document.documentElement.scrollWidth > window.innerWidth + 1,
  };
};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1100, 'desktop'], [390, 900, 'phone']]) {
    for (const state of Object.keys(cfg.ports)) {
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
      const W = vw[2] + ' ' + state + ': ';
      await p.goto('http://127.0.0.1:' + cfg.ports[state] + '/#/system');
      try { await p.waitForSelector('.st-card', {timeout: 15000}); } catch (e) { ok(false, W + 'no Storage card'); await ctx.close(); continue; }
      await p.evaluate(() => { document.querySelector('.st-table').open = true; });
      const r = await p.evaluate(read);
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
      ok(!r.overflow, W + 'the page is wider than the window');
      ok(r.tableFits, W + 'the partition table is wider than the card');
      ok(!r.cardInGrid && r.after, W + 'the card should be a full-width row under the top cards');
      ok(/^Storage 16 MB flash · QIO 80 MHz$/.test(r.title), W + 'the head: ' + r.title);
      if (state === 'app') {
        ok(JSON.stringify(r.map.map((m) => m.split(':')[0])) === JSON.stringify(['k-boot', 'k-nvs', 'k-otadata', 'k-app', 'k-app', 'k-fs k-off', 'k-coredump']),
          W + 'the map: ' + r.map);
        ok(r.map.some((m) => m === 'k-app:app0') && r.map.some((m) => m === 'k-fs k-off:ffat'), W + 'the map labels: ' + r.map);
        ok(r.legend.join('|') === 'boot 36 KB|nvs 20 KB|otadata 8 KB|app0 3 MB|app1 3 MB|ffat 9.9 MB|coredump 64 KB', W + 'the legend: ' + r.legend);
        ok(r.apps.length === 2, W + 'two app slots');
        ok(r.apps[0].run && /^app0 ota_0 Running Valid v1\.0\.3 1\.2 MB of 3 MB \(42%\)$/.test(r.apps[0].text), W + 'app0: ' + r.apps[0].text);
        ok(r.apps[0].bar === '42%' && !r.apps[0].low, W + 'app0 bar: ' + r.apps[0].bar);
        ok(!r.apps[1].run && /^app1 ota_1 Next update Valid v1\.0\.2 1\.2 MB of 3 MB \(40%\)$/.test(r.apps[1].text), W + 'app1: ' + r.apps[1].text);
        ok(/Entries used 214 of 630 \(34%\)/.test(r.nvs) && /Free entries 416 \(290 usable\)/.test(r.nvs) && /Namespaces 9/.test(r.nvs)
          && /Partition nvs, 20 KB/.test(r.nvs), W + 'NVS: ' + r.nvs);
        ok(r.nvsBar === '34%' && !r.nvsLow, W + 'the NVS bar: ' + r.nvsBar);
        ok(r.others.join('|') === 'otadata Which app slot boots 8 KB|ffat FAT file system 9.9 MB not used|coredump Crash dump 64 KB', W + 'others: ' + r.others);
        ok(r.rows.length === 6, W + 'six table rows');
        const want = vw[2] === 'desktop'
          ? [['nvs', 'data/nvs', '0x9000', '0x5000 20 KB'], ['otadata', 'data/ota', '0xe000', '0x2000 8 KB'], ['app0', 'app/ota_0', '0x10000', '0x300000 3 MB'],
            ['app1', 'app/ota_1', '0x310000', '0x300000 3 MB'], ['ffat', 'data/fat', '0x610000', '0x9e0000 9.9 MB'], ['coredump', 'data/coredump', '0xff0000', '0x10000 64 KB']]
          : null;
        if (want) ok(JSON.stringify(r.rows) === JSON.stringify(want), W + 'the table: ' + JSON.stringify(r.rows));
        else ok(r.rows[4][0] === 'ffat data/fat' && r.rows[4][2] === '0x610000', W + 'the table on a phone: ' + JSON.stringify(r.rows[4]));
      } else if (state === 'fw-pending') {
        ok(r.apps.length === 2 && r.apps[1].run && /^app1 ota_1 Running On trial v1\.0\.4/.test(r.apps[1].text), W + 'app1 on trial: ' + (r.apps[1] || {}).text);
        ok(/^app0 ota_0 Next update Valid v1\.0\.3/.test(r.apps[0].text), W + 'app0: ' + r.apps[0].text);
      } else if (state === 'fw-nota') {
        ok(r.apps.length === 1 && /^factory factory Running Valid/.test(r.apps[0].text) && /6 MB/.test(r.apps[0].text), W + 'one factory slot: ' + (r.apps[0] || {}).text);
        ok(/One app partition: updates over the network need two/.test(r.appsHelp), W + 'the factory help: ' + r.appsHelp);
        ok(r.others.some((o) => o === 'spiffs SPIFFS file system 9.9 MB not used'), W + 'spiffs: ' + r.others);
      } else if (state === 'fw-6mb') {
        ok(r.legend.join('|') === 'boot 36 KB|nvs 20 KB|otadata 8 KB|app0 6 MB|app1 6 MB|ffat 3.9 MB|coredump 64 KB', W + 'the legend: ' + r.legend);
        ok(r.apps.length === 2 && r.apps[0].run && /^app0 ota_0 Running Valid v1\.0\.3 1\.2 MB of 6 MB \(21%\)$/.test(r.apps[0].text), W + 'app0: ' + (r.apps[0] || {}).text);
        ok(r.apps[0].bar === '21%', W + 'app0 bar: ' + r.apps[0].bar);
        ok(/^app1 ota_1 Next update Valid v1\.0\.2 1\.2 MB of 6 MB/.test((r.apps[1] || {}).text), W + 'app1: ' + (r.apps[1] || {}).text);
        ok(r.others.some((o) => o === 'ffat FAT file system 3.9 MB not used'), W + 'ffat: ' + r.others);
        if (vw[2] === 'desktop') ok(JSON.stringify(r.rows.slice(2, 5)) === JSON.stringify([['app0', 'app/ota_0', '0x10000', '0x600000 6 MB'],
          ['app1', 'app/ota_1', '0x610000', '0x600000 6 MB'], ['ffat', 'data/fat', '0xc10000', '0x3e0000 3.9 MB']]), W + 'the table: ' + JSON.stringify(r.rows));
      } else if (state === 'lowmem') {
        ok(/Entries used 571 of 630 \(91%\)/.test(r.nvs) && r.nvsLow, W + 'NVS nearly full, warned: ' + r.nvs + ' ' + r.nvsLow);
        ok(/Free entries 59 \(0 usable\)/.test(r.nvs), W + 'NVS free: ' + r.nvs);
      }
      try {
        await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach((x) => {
          const c = getComputedStyle(x).position; if (c === 'sticky' || c === 'fixed') x.style.position = 'static'; }));
        await (await p.$('.st-card')).screenshot({path: cfg.shots + '/' + vw[2] + '-storage-' + state + '.png'});
      } catch (e) { out.said.push('shot ' + state + ': ' + String(e).slice(0, 120)); }
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
