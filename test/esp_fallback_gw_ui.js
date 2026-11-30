// The page half of test/esp_fallback_gw_ui.py: the Local rules page's "Fallback rules from ZIGMon" (PROTOCOL.md 20) in
// each state, desktop and phone. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

const look = () => {
  const box = document.querySelector('#app .fb20');
  const own = document.querySelectorAll('#app .item.rule13').length;
  if (!box) return {box: false, own};
  const r = (q) => Array.from(box.querySelectorAll(q));
  return {
    box: true, own,
    badge: (box.querySelector('h2 .badge') || {}).textContent || '',
    rows: r('.fb20-item').map((x) => ({t: x.querySelector('.t').textContent, s: x.querySelector('.s').textContent,
      tags: Array.from(x.querySelectorAll('.badge')).map((b) => b.textContent)})),
    buttons: r('button, input, select').length,
    help: (box.querySelector('.fb20-help') || {}).textContent || '',
    empty: (box.querySelector('.fb20-empty') || {}).textContent || '',
    log: r('.fb20-log-r').map((x) => x.textContent), facts: (box.querySelector('.fb20-meta') || {}).textContent || '',
    wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    past: Array.from(box.querySelectorAll('*')).filter((x) => { const b = x.getBoundingClientRect(); return b.width > 0 && b.right > window.innerWidth + 1; }).length,
    clipped: r('.t, .s, .fb20-log-m, .badge').filter((x) => x.scrollWidth > x.clientWidth + 1).length,
  };
};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    for (const state of Object.keys(cfg.ports)) {
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      const W = vw[2] + ' ' + state + ': ';
      try {
        await p.goto('http://127.0.0.1:' + cfg.ports[state] + '/#/m/localrules');
        await p.waitForSelector('#app .item.rule13', {timeout: 15000});
        await p.waitForTimeout(1800);
        const s = await p.evaluate(look);
        ok(s.own === 4, W + 'the user\'s own four rules are there: ' + s.own);
        if (state === 'generic-modules') {
          ok(!s.box, W + 'a firmware\'s answer without them: no section');
        } else {
          ok(s.box && !s.wide && !s.past && s.clipped === 0, W + 'the layout: ' + JSON.stringify([s.wide, s.past, s.clipped]));
          ok(s.buttons === 0, W + 'read-only: no button or field among them: ' + s.buttons);
        }
        if (state === 'fallback-rules' || state === 'fallback-running') {
          ok(s.rows.length === 5, W + 'five from ZIGMon: ' + s.rows.length);
          const t = s.rows.map((x) => x.t + ' ' + x.s + ' [' + x.tags.join(',') + ']');
          ok(/^Doorbell button: single press → toggle Garden pump/.test(t[0]), W + 'a press in the gateway\'s names: ' + t[0]);
          ok(/^Doorbell button: double press → toggle Shelly plug 192\.0\.2\.31 \[over the LAN\]/.test(t[1]), W + 'a Shelly plug: ' + t[1]);
          ok(/^Front door opens → switch on Sofa lamp \[cooldown 1 min\]/.test(t[2]), W + 'a state with its cooldown: ' + t[2]);
          ok(/^Front door closes → switch off Sofa lamp \[waits 2 min\]/.test(t[3]), W + 'a wait: ' + t[3]);
          ok(/^Living room temperature becomes ≥ 26 → switch off Shelly plug heater-plug\.lan \(switch 1\) \[cooldown 15 min,over the LAN\]/.test(t[4]),
            W + 'a threshold on a Gen1 plug\'s second switch: ' + t[4]);
          ok(/read-only here, change them in ZIGMon/.test(s.help) && /unreachable for 1 min/.test(s.help) && /Your own rules above are not touched/.test(s.help),
            W + 'the help: ' + s.help);
          ok(/5 of 32 rules/.test(s.facts), W + 'the count: ' + s.facts);
        }
        if (state === 'fallback-rules') {
          ok(s.badge === 'Standing by' && !s.log.length, W + 'standing by, nothing done: ' + JSON.stringify([s.badge, s.log]));
        }
        if (state === 'fallback-running') {
          ok(s.badge === 'Running: ZIGMon is offline', W + 'running: ' + s.badge);
          ok(s.log.length === 3 && /Living room temperature becomes ≥ 26 → switch off Shelly plug heater-plug\.lan \(switch 1\): no answer from heater-plug\.lan/.test(s.log[0])
            && /Doorbell button: double press → toggle Shelly plug 192\.0\.2\.31$/.test(s.log[2]), W + 'what they did, the newest first: ' + JSON.stringify(s.log));
        }
        if (state === 'fallback-none') {
          ok(s.badge === 'None' && /None from ZIGMon/.test(s.empty) && /Fallback rules from ZIGMon/.test(s.empty) && !s.rows.length,
            W + 'none: the empty state: ' + JSON.stringify([s.badge, s.empty]));
        }
        ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
        if (state !== 'generic-modules') {
          await p.evaluate(() => { const x = document.querySelector('#app .fb20'); if (x) x.scrollIntoView({block: 'start'}); window.scrollBy(0, -70); });
          await p.waitForTimeout(250);
          await p.screenshot({path: cfg.shots + '/gateway-' + vw[2] + '-' + state + '.png'});
        }
      } catch (e) {
        out.bad.push(W + String(e).slice(0, 400));
      }
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
