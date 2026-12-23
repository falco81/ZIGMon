// The page half of test/review5852_radio_mem.py: the System page's radio card, from a ZIGMon radio 1.1.5 that reports its
// memory (EFR32MG26) and from a Z-Stack router on the CC2652P that reports none, at a desktop's width and a phone's.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const ZIGMON = {chip: 'efr32mg26', firmware: 'zigmon', firmware_label: 'ZIGMon radio',
  info: {version: '1.1.5', uptime: 3725, part: '0x1A0004', flash_kb: 3200,
    memory: {ram_kb: 512, ram_used: 21800, stack_size: 8192, stack_free: 6144, image_bytes: 95900}}};
const ROUTER = {chip: 'cc2652p', firmware: 'other', firmware_label: 'Zigbee router'};
const ROUTER_MD = {mode: 'zigbee_router', chip: 'CC2652P', firmware_label: 'Z-Stack router 20250403 (64 children)', image_bytes: 207220};
const ROUTER_RT = {ok: true, running: true, console: true, memory: {heap_total: 16384, heap_free: 4096, heap_largest: 2048, stack_size: 2048, stack_used: 1700, ram_kb: 80, flash_kb: 352}};
const NCP = {chip: 'cc2652p', firmware: 'zstack', firmware_label: 'Z-Stack coordinator'};
const NCP_MD = {mode: 'zigbee_ncp', chip: 'CC2652P', firmware_label: 'Z-Stack coordinator 20250321', image_bytes: 180780};

(async () => {
  const b = await chromium.launch();
  for (const [name, st, md, rt] of [['zigmon', ZIGMON, {firmware_label: 'ZIGMon radio 1.1.5'}, null], ['router', ROUTER, ROUTER_MD, ROUTER_RT], ['coordinator', NCP, NCP_MD, null]]) {
    for (const [w, hg, dev] of [[1400, 1000, 'desktop'], [390, 844, 'phone']]) {
      const W = name + ' ' + dev + ': ';
      const ctx = await b.newContext({viewport: {width: w, height: hg}, colorScheme: 'dark'});
      const json = (route, o) => route.fulfill({status: 200, contentType: 'application/json', body: JSON.stringify(o)});
      await ctx.route('**/api/m/efr32radio/x/status', (route) => json(route, st).catch(() => {}));
      await ctx.route('**/api/m/efr32radio/x/mode', (route) => json(route, md).catch(() => {}));
      if (rt) await ctx.route('**/api/m/efr32radio/x/router', (route) => json(route, rt).catch(() => {}));
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      try {
        await p.goto('http://127.0.0.1:' + cfg.port + '/#/system');
        await p.waitForFunction(() => [...document.querySelectorAll('#view .card h2')].some((x) => / radio/.test(x.textContent) && x.offsetParent), null, {timeout: 20000});
        const card = await p.evaluate(() => {
          const h = [...document.querySelectorAll('#view .card h2')].find((x) => / radio/.test(x.textContent) && x.offsetParent);
          const c = h && h.closest('.card');
          return c ? {top: !!c.closest('.grid.g3') && [...c.closest('.grid.g3').children].indexOf(c.parentElement) === 2, text: c.innerText, bars: [...c.querySelectorAll('.mem-bar i')].map((i) => i.style.width), wide: document.documentElement.scrollWidth > window.innerWidth + 1} : null;
        });
        if (!ok(!!card, W + 'the radio card')) { await ctx.close(); continue; }
        ok(card.top, W + 'in the top row, next to Memory');
        if (name === 'zigmon') {
          ok(/EFR32MG26 radio/.test(card.text) && /OK/.test(card.text) && /ZIGMon radio 1\.1\.5/.test(card.text), W + 'its chip and what runs: ' + card.text.slice(0, 200));
          ok(/Flash: the program\s*94 KB of 3200 KB/.test(card.text), W + 'the program in the flash: ' + card.text);
          ok(/RAM kept by the program\s*21 KB of 512 KB/.test(card.text), W + 'the RAM it keeps');
          ok(/Stack, deepest use\s*2 KB of 8 KB/.test(card.text), W + 'the stack');
          ok(/Free RAM\s*491 KB/.test(card.text) && /Stack never touched\s*6 KB/.test(card.text), W + 'free RAM and stack');
          ok(card.bars.length === 3 && card.bars[2] === '25%', W + 'three bars, the stack at 25 %: ' + card.bars.join(','));
        } else if (name === 'router') {
          ok(/CC2652P radio/.test(card.text) && /Z-Stack router 20250403 \(64 children\)/.test(card.text), W + 'its chip and image: ' + card.text.slice(0, 300));
          ok(/Flash: the program\s*202 KB of 352 KB/.test(card.text), W + 'the router in the flash: ' + card.text);
          ok(/Heap in use\s*12 KB of 16 KB/.test(card.text) && /Stack, deepest use\s*1\.7 KB of 2 KB/.test(card.text), W + 'its heap and stack');
          ok(/Low/.test(card.text) && card.bars.length === 3 && card.bars[2] === '83%', W + 'the stack over 75 %: Low, its bar ' + card.bars.join(','));
          ok(/Heap free\s*4 KB \(largest block 2 KB\)/.test(card.text), W + 'the free heap');
        } else {
          ok(/CC2652P radio/.test(card.text) && /Z-Stack coordinator 20250321/.test(card.text), W + 'its chip and image');
          ok(/Flash: the program\s*177 KB of 352 KB/.test(card.text) && card.bars.length === 1, W + 'only the flash bar: ' + card.bars.join(','));
          ok(/does not report its memory/.test(card.text), W + 'why no RAM');
        }
        ok(/The radio page/.test(card.text), W + 'the link to the radio page');
        ok(!card.wide, W + 'nothing wider than the screen');
        ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
        if (cfg.shots) await p.screenshot({path: cfg.shots + '/radio-mem-' + name + '-' + dev + '.png', fullPage: true});
      } catch (e) {
        ok(false, W + String(e).slice(0, 300));
      }
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
