// The page half of test/esp_fallback_ui.py: the gateway sheet's Fallback section (esp32/PROTOCOL.md 20) - on and in
// sync with what runs on the gateway and what was not translated (and why), a gateway whose firmware is too old, and
// switched off from the page (its empty state) - on a large desktop, a laptop and a phone (ZIGMon's page has one theme, dark). Screenshots into
// cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const look = () => {
  const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="fallback"]');
  if (!s || s.hidden) return null;
  const r = (q) => Array.from(s.querySelectorAll(q));
  const past = r('*').filter((x) => { const b = x.getBoundingClientRect(); return b.width > 0 && b.right > window.innerWidth + 1; }).length;
  // text that overflows its box (clipped): a name or a reason cut off
  const clipped = r('.esp-fb-name, .esp-fb-why, .esp-sh-row .t span, .esp-fact .v').filter((x) => x.scrollWidth > x.clientWidth + 1).length;
  return {
    state: (s.querySelector('.esp-fb-state') || {}).textContent || '',
    sw: !!s.querySelector('.esp-fb-switch input[type=checkbox]'), on: !!(s.querySelector('.esp-fb-switch input') || {}).checked,
    facts: r('.esp-fact').map((f) => f.querySelector('.k').textContent + '=' + f.querySelector('.v').textContent),
    runs: r('.esp-fb-list:not(.many)').length ? r('.esp-fb-list:not(.many)')[0].querySelectorAll('.esp-fb-item:not(.skip)').length : 0,
    skips: r('.esp-fb-item.skip').map((x) => x.textContent),
    empty: (s.querySelector('.esp-fb-empty') || {}).textContent || '', note: (s.querySelector('.esp-fb-note') || {}).textContent || '',
    more: (s.querySelector('.esp-fb-more summary') || {}).textContent || '',
    past, clipped, wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    navOn: (document.querySelector('#esp-sheet .esp-sh-nav button.on') || {}).textContent || ''};
};

(async () => {
  const b = await chromium.launch();
  const views = [[1440, 1000, 'desktop', 'dark'], [390, 844, 'phone', 'dark'], [1280, 900, 'laptop', 'dark']];
  for (const vw of views) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: vw[3], deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    const shot = async (name) => {
      try {
        await wait(300);
        await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-' + name + '.png'});
      } catch (e) { out.said.push('shot ' + name + ': ' + String(e).slice(0, 160)); }
    };
    const open = async (id) => {
      await p.evaluate((g) => { espGwOpen(g, 'fallback'); }, id);
      await p.waitForFunction(() => { const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="fallback"]'); return s && !s.hidden; });
      await wait(400);
    };
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length === 2, null, {timeout: 20000});
      await p.waitForFunction((g) => ((ESP.d.gateways || []).filter((x) => x.id === g)[0] || {}).fallback, cfg.gw);

      // on, in sync: the lists
      await open(cfg.gw);
      let s = await p.evaluate(look);
      ok(s && /Fallback/.test(s.navOn), W + 'the nav: ' + JSON.stringify(s && s.navOn));
      ok(s && s.sw && s.on && s.state === 'In sync', W + 'on and in sync: ' + JSON.stringify(s && [s.state, s.on]));
      ok(s && s.facts.some((f) => /^On the gateway=4 of 32 rules$/.test(f)) && s.facts.some((f) => /^Last sync=\d+ (s|min) ago$/.test(f)),
        W + 'the facts: ' + JSON.stringify(s && s.facts));
      ok(s && s.runs === 4, W + 'four run on the gateway: ' + (s && s.runs));
      ok(s && s.skips.some((x) => /Study heater has a password - it is not given to the gateway/.test(x))
        && s.skips.some((x) => /"pulse" is not on, off or toggle/.test(x)) && s.skips.some((x) => /A clock window/.test(x)),
        W + 'what was not translated, and why: ' + JSON.stringify(s && s.skips));
      ok(s && /1 other rule needs ZIGMon \(Zigbee devices, other gateways\)/.test(s.more), W + 'the Zigbee rule folded away: ' + JSON.stringify(s && s.more));
      ok(s && !s.past && !s.wide, W + 'nothing past the window: ' + JSON.stringify(s && [s.past, s.wide]));
      ok(s && s.clipped === 0, W + 'no text clipped: ' + (s && s.clipped));
      await shot('fallback-on');
      // the folded list opened
      await p.evaluate(() => { const d = document.querySelector('#esp-sheet .esp-fb-more'); if (d) { d.open = true; d.scrollIntoView({block: 'center'}); } });
      s = await p.evaluate(look);
      ok(s && s.skips.some((x) => /Bedroom sensor is a Zigbee device - only ZIGMon's coordinator reaches it/.test(x)), W + 'the Zigbee rule\'s reason: ' + JSON.stringify(s && s.skips));
      ok(s && !s.past && s.clipped === 0, W + 'opened: nothing past the window or clipped');
      await shot('fallback-more');

      // a gateway whose firmware does not take them
      await p.evaluate(() => espSheetClose());
      await open(cfg.old);
      s = await p.evaluate(look);
      ok(s && s.state === 'Needs newer firmware' && /firmware does not take fallback rules yet/.test(s.note), W + 'an older firmware: ' + JSON.stringify(s && [s.state, s.note]));
      ok(s && !s.past && !s.wide && s.clipped === 0, W + 'older firmware: the layout');
      await shot('fallback-old-firmware');
      await p.evaluate(() => espSheetClose());

      // switched off from the page (the last view): the empty state
      if (vw === views[views.length - 1]) {
        await open(cfg.gw);
        await p.click('#esp-sheet .esp-fb-switch label.sw');
        await p.waitForFunction(() => { const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="fallback"] .esp-fb-empty'); return s && /Off for this gateway/.test(s.textContent); }, null, {timeout: 15000});
        s = await p.evaluate(look);
        ok(s && !s.on && s.state === 'Off' && /Switch it on and ZIGMon picks the rules/.test(s.empty), W + 'off: the empty state: ' + JSON.stringify(s && [s.state, s.empty]));
        await shot('fallback-off');
        // and on a phone, the off state
        await p.setViewportSize({width: 390, height: 844});
        await wait(400);
        s = await p.evaluate(look);
        ok(s && !s.past && !s.wide && s.clipped === 0, W + 'off on a phone: the layout');
        await shot('fallback-off-phone');
      }
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      out.bad.push(W + String(e).slice(0, 400));
      try { await shot('error'); } catch (x) { /* nothing */ }
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
