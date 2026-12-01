// The page half of test/spot_prices_ui.py: Settings - Automation - Spot prices at a desktop's
// width and a phone's, in one of the stages the Python half set up (off, on, pending, error).
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const shot = async (loc, name) => {
  if (!shots || !loc) return;
  try { await loc.scrollIntoViewIfNeeded(); await loc.page().evaluate(() => { if (window.hideSettingHelp) hideSettingHelp(); });
        await loc.screenshot({path: shots + '/' + name}); out.said.push('shot ' + name); }
  catch (e) { out.said.push('no shot ' + name + ': ' + e); }
};
let b = null;
(async () => {
  b = await chromium.launch();
  for (const vw of [[1440, 1600, 'desktop'], [390, 2400, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2,
                                    timezoneId: 'Europe/Prague'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.plugs || []).length >= 3, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('auto-spot'); });
    await p.waitForSelector('#sp-hero', {timeout: 15000});
    await wait(700);
    const V = vw[2] + ' ' + cfg.stage + ': ';
    const card = p.locator('#sp-card');
    const main = p.locator('.ctl-main');
    const geo = await p.evaluate(() => ({doc: document.documentElement.scrollWidth, win: window.innerWidth,
      over: Array.from(document.querySelectorAll('#sp-card *')).filter(x => { const r = x.getBoundingClientRect();
        return r.width && (r.right > window.innerWidth + 1); }).map(x => x.className || x.tagName).slice(0, 5)}));
    ok(geo.doc <= geo.win + 1 && !geo.over.length, V + 'wider than the window: ' + JSON.stringify(geo));
    if (cfg.stage === 'off') {
      const st = await p.evaluate(() => ({sw: document.getElementById('sp-switch-input').checked,
        empty: (document.querySelector('#sp-chart .sp-empty') || {}).textContent || '',
        none: (document.querySelector('#sp-list .sp-none') || {}).textContent || '',
        head: !!document.querySelector('.sp-head-now'), nav: !!document.querySelector('#control-nav button[data-sec="auto-spot"]')}));
      ok(!st.sw && /are off/.test(st.empty) && /No plug follows/.test(st.none) && !st.head && st.nav, V + JSON.stringify(st));
      await shot(main, vw[2] + '-off.png');
      if (vw[2] === 'desktop') {
        // an entry added from the page and saved: it comes back from the daemon with an id
        await p.click('#sp-add');
        await p.locator('#sp-list .sp-ent').first().locator('input[type=number]').first().fill('2.5');
        await p.click('#sp-save');
        await p.waitForFunction(() => SP.d && (SP.d.entries || []).length === 1 && SP.d.entries[0].id && !SP.dirty, null, {timeout: 10000});
        const e = await p.evaluate(() => SP.d.entries[0]);
        ok(e.hours === 2.5 && e.from === '22:00' && e.to === '06:00' && e.target, V + 'the entry saved: ' + JSON.stringify(e));
        await p.evaluate(() => post('spot-do', {action: 'save', entries: []}));
      }
    }
    if (cfg.stage === 'on') {
      await p.waitForSelector('#sp-chart svg rect.sp-b');
      const st = await p.evaluate(() => ({
        head: (document.querySelector('.sp-head-now') || {}).textContent || '',
        bars: document.querySelectorAll('#sp-chart rect.sp-b').length,
        cheap: document.querySelectorAll('#sp-chart rect.sp-b.sp-cheap').length,
        now: document.querySelectorAll('#sp-chart rect.sp-b.sp-now').length,
        nowl: !!document.querySelector('#sp-chart .sp-nowl'), avg: (document.querySelector('#sp-chart .sp-avgt') || {}).textContent,
        ents: document.querySelectorAll('#sp-list .sp-ent').length,
        chips: Array.from(document.querySelectorAll('#sp-list .sp-chip')).map(x => x.textContent),
        plan: Array.from(document.querySelectorAll('#sp-list .sp-plan-row')).map(x => x.textContent),
        facts: Array.from(document.querySelectorAll('#sp-facts .sp-fact')).map(x => x.textContent)}));
      ok(/^now \d+\.\d\d CZK\/kWh$/.test(st.head), V + 'the price now in the title: ' + st.head);
      ok(st.bars >= 92 && st.now === 1 && st.nowl && /^avg \d/.test(st.avg || ''), V + 'the chart: ' + JSON.stringify(st).slice(0, 300));
      ok(st.ents === 3 && st.chips.length >= 2, V + 'the plugs and their plans: ' + JSON.stringify(st.chips));
      ok(st.plan.some(t => /avg \d+\.\d\d CZK\/kWh/.test(t)), V + 'a plan with its average: ' + JSON.stringify(st.plan));
      ok(st.facts.length === 4 && /EURrate24\.215/.test(st.facts[3].replace(/\s/g, '')), V + 'the tiles: ' + JSON.stringify(st.facts));
      out.said.push(V + 'plans: ' + st.plan.join(' | '));
      await shot(main, vw[2] + '-on.png');
      await shot(p.locator('#sp-prices'), vw[2] + '-on-chart-today.png');
      // the tooltip on a bar
      const bar = p.locator('#sp-chart rect.sp-b').nth(10);
      const bb = await bar.boundingBox();
      await p.mouse.move(bb.x + bb.width / 2, bb.y + Math.max(2, bb.height / 2));
      await wait(200);
      const tip = await p.evaluate(() => { const t = document.querySelector('#sp-chart .sp-tip');
        const r = t.getBoundingClientRect(), c = document.getElementById('sp-chart').getBoundingClientRect();
        return {hidden: t.hidden, text: t.textContent, inside: r.left >= c.left - 1 && r.right <= c.right + 1}; });
      ok(!tip.hidden && /02:30–02:45/.test(tip.text) && /CZK\/kWh/.test(tip.text) && /EUR\/MWh/.test(tip.text) && tip.inside,
         V + 'the tooltip: ' + JSON.stringify(tip));
      await shot(p.locator('#sp-prices'), vw[2] + '-on-chart-tooltip.png');
      await p.mouse.move(vw[0] - 2, 2);
      // tomorrow
      await p.click('#sp-prices .sp-seg button:nth-child(2)');
      await wait(250);
      const tm = await p.evaluate(() => ({bars: document.querySelectorAll('#sp-chart rect.sp-b').length,
        cheap: document.querySelectorAll('#sp-chart rect.sp-b.sp-cheap').length, now: document.querySelectorAll('#sp-chart rect.sp-b.sp-now').length}));
      ok(tm.bars >= 92 && tm.cheap > 0 && tm.now === 0, V + 'tomorrow: ' + JSON.stringify(tm));
      await shot(p.locator('#sp-prices'), vw[2] + '-on-chart-tomorrow.png');
      await shot(p.locator('#sp-entries'), vw[2] + '-on-plugs.png');
      await p.click('#sp-prices .sp-seg button:nth-child(1)');
    }
    if (cfg.stage === 'pending') {
      await p.click('#sp-prices .sp-seg button:nth-child(2)');
      await wait(250);
      const em = await p.evaluate(() => (document.querySelector('#sp-chart .sp-empty') || {}).textContent || '');
      ok(/not out yet/.test(em) && /Next look at \d\d:\d\d/.test(em), V + 'tomorrow not out: ' + em);
      await shot(p.locator('#sp-prices'), vw[2] + '-pending.png');
    }
    if (cfg.stage === 'error') {
      const em = await p.evaluate(() => (document.querySelector('#sp-chart .sp-empty') || {}).textContent || '');
      ok(/No prices for today/.test(em) && /connection timed out/.test(em), V + 'OTE not answering: ' + em);
      await shot(p.locator('#sp-prices'), vw[2] + '-error.png');
      await shot(p.locator('#sp-facts'), vw[2] + '-error-facts.png');
    }
    ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  if (cfg.stage === 'off') {
    // a viewer: the sign-in offered, no prices
    const ctx = await b.newContext({viewport: {width: 1280, height: 1000}, colorScheme: 'dark', timezoneId: 'Europe/Prague'});
    const p = await ctx.newPage();
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'vera', password: 'vera pass 1234'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('auto-spot'); });
    await wait(1200);
    const v = await p.evaluate(() => ({locked: (document.getElementById('sp-host') || {}).dataset.locked,
      hero: !!document.getElementById('sp-hero'), text: (document.getElementById('sp-host') || {}).textContent || ''}));
    ok(v.locked === '1' && !v.hero && /administrator/.test(v.text), 'a viewer: ' + JSON.stringify(v));
    await shot(p.locator('#sp-card'), 'desktop-viewer.png');
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(async e => { out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600)); if (b) await b.close(); console.log(JSON.stringify(out)); });
