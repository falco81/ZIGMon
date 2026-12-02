// The page half of test/review568_bridge_look.py. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const [w, hgt, dev] of [[1400, 1000, 'desktop'], [390, 844, 'phone']]) {
    for (const st of ['ncp', 'rcp']) {
      const W = dev + ' ' + st + ': ';
      const ctx = await b.newContext({viewport: {width: w, height: hgt}, deviceScaleFactor: 2});
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
      try {
        await p.goto('http://127.0.0.1:' + cfg.ports[st] + '/#/m/efr32radio');
        await p.waitForSelector('.efr-look .efr-blog-r', {timeout: 20000});
        const r = await p.evaluate(() => {
          const c = document.querySelector('.efr-look');
          const txt = (s) => [...c.querySelectorAll(s)].map((e) => e.textContent.trim());
          return {
            visible: !!(c.offsetParent), title: c.querySelector('h2').textContent, sum: c.querySelector('.efr-look-sum').textContent,
            up: c.querySelectorAll('.efr-traffic-svg rect.up').length, down: c.querySelectorAll('.efr-traffic-svg rect.down').length,
            hits: c.querySelectorAll('.efr-traffic-svg rect.hit').length, empty: txt('.efr-traffic-empty'),
            ticks: txt('.efr-traffic-ticks span'), tiles: txt('.efr-ftile .l'), tileVals: txt('.efr-ftile .v'),
            warnTiles: txt('.efr-ftile.warn .l'), banner: txt('.banner'), log: txt('.efr-blog-r .t'), when: txt('.efr-blog-r .w'),
            tip: (c.querySelector('.efr-traffic-svg .min title') || {}).textContent || '',
            foot: document.querySelector('.efr-bridge .foot, .efr-bridge footer') ? document.querySelector('.efr-bridge').textContent : document.querySelector('.efr-bridge').textContent,
            scroll: document.documentElement.scrollWidth - innerWidth,
          };
        });
        ok(r.visible, W + 'the card is not shown');
        ok(r.title.includes('What went over the bridge'), W + 'title ' + r.title);
        ok(r.hits === 60, W + '60 minutes: ' + r.hits);
        ok(r.ticks.join('|') === '60 min|30 min|now', W + 'ticks ' + r.ticks);
        ok(/^59 min ago\nto the client/.test(r.tip), W + 'a minute\'s tip: ' + r.tip);
        ok(r.foot.includes('No console in this mode'), W + 'the bridge card says nothing of the console');
        ok(r.scroll <= 0, W + 'scrolls sideways by ' + r.scroll);
        if (st === 'ncp') {
          ok(r.up === 56 && r.down === 56, W + 'bars ' + r.up + '/' + r.down);
          ok(/The last hour: \d+ KB to the client, \d+ KB to the radio/.test(r.sum) && r.sum.includes('busiest minute'), W + 'sum ' + r.sum);
          ok(!r.empty.length, W + 'said empty');
          ok(r.tiles.join('|') === 'Data from the radio|Data to the radio|ACK|NAK|Resets|Errors', W + 'tiles ' + r.tiles);
          ok(r.tileVals.join('|') === '9130|9174|18308|3|3|0', W + 'values ' + r.tileVals);
          ok(r.warnTiles.join('|') === 'NAK', W + 'warn tiles ' + r.warnTiles);
          ok(r.banner.some((x) => x.startsWith('The link is clean.') && x.includes('3 NAK in 18304 data frames')), W + 'health ' + r.banner);
          ok(r.log.length === 7, W + 'log rows ' + r.log.length);
          ok(r.log[0] === '198.51.100.7 refused: not on the allow-list', W + 'newest first: ' + r.log[0]);
          ok(r.log[1] === '192.0.2.10 took over (the client before was closed)', W + 'handover ' + r.log[1]);
          ok(r.log.includes('192.0.2.10 left · 18 KB to it, 8.8 KB to the radio'), W + 'leave ' + r.log);
          ok(r.log.includes('The radio restarted (what waited for the client was dropped)'), W + 'reset ' + r.log);
          ok(/15m 0s ago/.test(r.when[0]), W + 'when ' + r.when[0]);
        } else {
          ok(r.up === 0 && r.down === 0, W + 'bars on a quiet hour');
          ok(r.empty.some((x) => x.includes('nothing went over the bridge in the last hour')), W + 'the empty hour: ' + r.empty);
          ok(r.tiles.join('|') === 'Frames from the radio|Frames to the radio|Cancelled', W + 'tiles ' + r.tiles);
          ok(!r.banner.some((x) => /link is clean|NAK/.test(x)), W + 'ASH words for the RCP');
          ok(r.log.length === 3 && r.log[2].includes('refused'), W + 'log ' + r.log);
        }
        const c = await p.$('.efr-look');
        await c.scrollIntoViewIfNeeded();
        await c.screenshot({path: cfg.shots + '/' + dev + '-' + st + '.png'});
      } catch (e) {
        ok(false, W + String(e).slice(0, 300));
      }
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
