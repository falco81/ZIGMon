// The page half of test/review5841_devices_refresh.py: Settings -> Devices left open, nothing touched. The gateway
// answered Connecting... for 12 s and Online after must show Online on its own; the page keeps asking for the
// gateways and for the TVs (each on its own timer). Prints {bad, said, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1600, height: 1200}, colorScheme: 'dark'});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
  let t0 = 0, gws = 0, tvs = 0;
  await p.route(u => /[?&]api=tv-admin(&|$)/.test(u.search), route => { if (t0) tvs++; return route.continue(); });
  await p.route(u => /[?&]api=esp-admin(&|$)/.test(u.search), async route => {
    if (route.request().method() !== 'GET') return route.continue();
    if (t0) gws++;
    const r = await route.fetch();
    let body = {};
    try { body = await r.json(); } catch (e) { return route.fulfill({response: r}); }
    const online = t0 && Date.now() - t0 > 12000 ? true : null;
    body.gateways = [{id: 'gw-test', name: 'Hall-Test', host: '127.0.0.9', enabled: true, online: online, version: '1.8.0', modules: [], entities: []}];
    return route.fulfill({response: r, contentType: 'application/json', body: JSON.stringify(body)});
  });
  await p.goto(cfg.base + '/');
  await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
    headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
  await p.goto(cfg.base + '/');
  await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 30000});
  t0 = Date.now();
  await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
  const tile = () => p.evaluate(() => { const h = document.getElementById('esp-host'); return h ? h.innerText : ''; });
  let first = '';
  for (let i = 0; i < 20 && !/Hall-Test/.test(first); i++) { await p.waitForTimeout(500); first = await tile(); }
  ok(/Hall-Test/.test(first) && /Connecting/.test(first), 'the gateway was first drawn Connecting…: ' + first.slice(0, 160));
  let now = '';
  const end = Date.now() + 30000;
  while (Date.now() < end) { await p.waitForTimeout(1000); now = await tile(); if (/Hall-Test[\s\S]*Online/.test(now) && !/Connecting/.test(now)) break; }
  out.said.push('after ' + Math.round((Date.now() - t0) / 1000) + ' s: ' + gws + ' asks for the gateways, ' + tvs + ' for the TVs');
  ok(/Online/.test(now) && !/Connecting/.test(now), 'the gateway that came online still not shown Online without F5: ' + now.slice(0, 200));
  ok(gws >= 3, 'the gateways asked for only ' + gws + ' times in ' + Math.round((Date.now() - t0) / 1000) + ' s (every 6 s expected)');
  ok(tvs >= 3, 'the TVs asked for only ' + tvs + ' times (their own timer, every 6 s expected)');
  ok(!errors.length, 'page errors: ' + errors.join(' | '));
  console.log(JSON.stringify(out));
  await b.close();
})().catch(e => { out.bad.push('the page script: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
