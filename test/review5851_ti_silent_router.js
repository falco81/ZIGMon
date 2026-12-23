// The page half of test/review5851_ti_silent_router.py. Prints {bad, checked}.
// (gateway 1.10.1) The SLZB-06U's router with its console silent: the EFR32 router's cards all the same - Zigbee router,
// Children and neighbors, Around it, Router console with Raw UART listen - filled from ZIGMon's network map; Refresh asks
// its console again. Every name and address is made up.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (c, w) => { out.checked++; if (!c) out.bad.push(w); return c; };
const AROUND = {from: 'zigmon', names: 6, gen: 3, known: true,
  center: {eui64: '00124B0000000001', name: 'Router-Test', type: 'Router', node_id: '0x4F21', parent: {eui64: '00124B0000000A01', name: 'Coordinator', node_id: '0x0000', lqi: 220}},
  children: {used: 1, list: [{node_id: '0x1A2B', eui64: 'A4C1380000000C01', type: 'End device', name: 'PIR-Test'}]},
  neighbors: {used: 1, list: [{node_id: '0x5E6F', eui64: '00124B0000000B01', lqi: 150, name: 'Router-Hall'}]}};
(async () => {
  const b = await chromium.launch();
  for (const [w, hg, dev] of [[1400, 1000, 'desktop'], [390, 844, 'phone']]) {
    const W = dev + ': ';
    const ctx = await b.newContext({viewport: {width: w, height: hg}, colorScheme: 'dark'});
    const json = (route, o) => route.fulfill({status: 200, contentType: 'application/json', body: JSON.stringify(o)});
    // (5.85.1) a call still on its way when the page closes is dropped, not a crash of the whole script
  const via = async (route, f) => { try { const r = await route.fetch(); let o = {}; try { o = await r.json(); } catch (e) { return await route.fulfill({response: r}); } await json(route, f(o)); } catch (e) { /* the page closed */ } };
    let refreshes = 0;
    await ctx.route('**/api/m/efr32radio/x/around', (route) => json(route, AROUND));
    await ctx.route('**/api/modules', (route) => via(route, (o) => { for (const m of o.modules || []) if (m.id === 'efr32radio') m.name = 'CC2652P radio'; return o; }));
    await ctx.route('**/api/m/efr32radio/x/status', (route) => via(route, (o) => { o.chip = 'cc2652p'; delete o.bootloader; o.state = 'router'; return o; }));
    await ctx.route('**/api/m/efr32radio/x/mode', (route) => via(route, (o) => { o.chip = 'CC2652P'; o.bootloader_kind = 'ti_rom'; o.ieee = '00:12:4B:00:00:00:00:01';
      o.router_cli = false; o.firmware_label = 'Z-Stack router 20250403 (64 children, console)'; return o; }));
    // the console silent: what core_efr32's routerJson says then
    await ctx.route('**/api/m/efr32radio/x/router', (route) => json(route, {ok: true, running: true, console: false, busy: false, confirm_leave: 'LEAVE', events: [], network: null}));
    await ctx.route('**/api/m/efr32radio/x/router_refresh', (route) => { refreshes++; json(route, {ok: true, running: true, console: false, busy: false, events: []}); });
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    try {
      await p.goto('http://127.0.0.1:' + cfg.port + '/#/m/efr32radio');
      await p.waitForSelector('.efr-mode .efr-tile', {timeout: 20000});
      await p.waitForTimeout(2500);
      const t = await p.evaluate(() => document.querySelector('#view').innerText);
      const cards = await p.evaluate(() => [...document.querySelectorAll('#view .card')].filter((c) => c.offsetParent).map((c) => (c.querySelector('h2') || {}).textContent || ''));
      ok(cards.some((x) => /^Zigbee router/.test(x) && !/Z-Stack/.test(x)), W + 'the Zigbee router card (the EFR32\'s): ' + cards.join(' | '));
      ok(!cards.some((x) => /Zigbee router \(Z-Stack\)/.test(x)), W + 'no other router card: ' + cards.join(' | '));
      ok(cards.some((x) => /Children and neighbors/.test(x)), W + 'Children and neighbors');
      ok(cards.some((x) => /Around it/.test(x)), W + 'the map');
      ok(cards.some((x) => /Router console/.test(x)), W + 'the router console');
      ok(/Raw UART listen/.test(t) && /Reset the CC2652P first/.test(t), W + 'the raw listen');
      ok(/PIR-Test/.test(t) || /0x1A2B/.test(t), W + 'the child from ZIGMon\'s map');
      ok(/0x5E6F/.test(t), W + 'the neighbour from ZIGMon\'s map');
      ok(/0x4F21/.test(t) && /00124B0000000001/.test(t), W + 'its node and EUI64 from the map');
      ok(/from ZIGMon's network map/.test(t), W + 'said to be from ZIGMon\'s map');
      ok(/Its console does not answer/.test(t), W + 'the console said silent');
      ok(!/Its console does not answer\.\s*$/m.test(t.split('Children and neighbors')[1] || ''), W + 'the tables filled, not "does not answer"');
      for (const name of ['Refresh', 'Identify', 'Restart router', 'Join a network']) ok(await p.locator('.efr-router button:has-text("' + name + '")').count() > 0, W + 'the button ' + name);
      ok(!(await p.locator('.efr-router button:has-text("Refresh")').first().isDisabled()), W + 'Refresh enabled (asks its console again)');
      const before = refreshes;
      await p.locator('.efr-router button:has-text("Refresh")').first().click();
      await p.waitForTimeout(800);
      ok(refreshes > before, W + 'Refresh asked the gateway');
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
      if (cfg.shots) await p.screenshot({path: cfg.shots + '/ti-silent-' + dev + '.png', fullPage: true});
    } catch (e) {
      ok(false, W + String(e).slice(0, 300));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
