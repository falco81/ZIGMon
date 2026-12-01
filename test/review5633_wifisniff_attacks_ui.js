// The page half of test/review5633_wifisniff_attacks_ui.py: the Wi-Fi sniffer's "Attacks and jamming" card on the gateway's
// own page (esp32/PROTOCOL.md 18.6) - off, jammed, normal with a few channels raised, learning - its alerts, its settings.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const base = (state) => 'http://127.0.0.1:' + cfg.ports[state];

const card = () => {
  const c = Array.from(document.querySelectorAll('#view .ws-card')).find((x) => /Attacks and jamming/.test((x.querySelector('h2') || {}).textContent || ''));
  if (!c) return null;
  const vis = (e) => !!(e && e.offsetParent !== null);
  return {shown: vis(c), text: c.textContent.replace(/\s+/g, ' '),
    empty: vis(c.querySelector('.empty')),
    banner: vis(c.querySelector('.banner.crit')),
    head: (c.querySelector('.ws-jam-t') || {}).textContent || '', sub: (c.querySelector('.ws-jam-s') || {}).textContent || '',
    chips: Array.from(c.querySelectorAll('.ws-atk-h .badge')).map((b) => b.textContent + '/' + b.className),
    cells: Array.from(c.querySelectorAll('.ws-jam-c')).map((e) => e.className.replace('ws-jam-c ', '')),
    meter: vis(c.querySelector('.ws-jam-meter')),
    // anything that spills out of its box
    spill: Array.from(c.querySelectorAll('*')).filter((e) => e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).overflowX === 'visible' && e.clientWidth > 0).map((e) => e.className).slice(0, 5)};
};
const kinds = () => Array.from(document.querySelectorAll('#view .ws-kind')).map((k) => k.textContent + (k.classList.contains('crit') ? '!' : ''));
const alerts = () => Array.from(document.querySelectorAll('#view .ws-alert')).map((a) => (a.querySelector('.badge') || {}).textContent + ': ' + ((a.querySelector('.t') || {}).textContent || ''));
const wide = () => document.documentElement.scrollWidth > innerWidth + 1;

async function tab(p, state, t) {
  await p.goto(base(state) + '/#/m/wifisniff/' + t);
  await p.waitForSelector('#view .ws-card', {timeout: 15000});
  await wait(2600);   // the 2 s tick has the status and the tab's list
}

async function shot(p, state, name) {
  const el = await p.$$('#view .ws-card');
  for (const e of el) {
    const t = await e.evaluate((x) => (x.querySelector('h2') || {}).textContent || '');
    if (/Attacks and jamming/.test(t)) { await e.screenshot({path: cfg.shots + '/' + name + '-card.png'}); break; }
  }
  await p.screenshot({path: cfg.shots + '/' + name + '.png', fullPage: true});
}

async function run(b, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const W = vw[2] + ': ';
  try {
    // both off: the empty state, the way to Settings, none of the new counters
    await tab(p, 'sniffer', 'security');
    let c = await p.evaluate(card);
    ok(c && c.shown && c.empty && /Both are off/.test(c.text) && /Open Settings/.test(c.text), W + 'off: the empty state: ' + JSON.stringify(c));
    let k = await p.evaluate(kinds);
    ok(!k.some((x) => /Attack on your network|Possible jamming|Spoofed/.test(x)), W + 'off: no new counters: ' + JSON.stringify(k));
    ok(!await p.evaluate(wide), W + 'off: nothing wider than the window');
    await shot(p, 'sniffer', 'gw-attacks-off-' + vw[2]);

    // jammed
    await tab(p, 'sniffer-jam', 'security');
    c = await p.evaluate(card);
    ok(c && c.banner && c.head === '13 of 13 channels affected', W + 'jammed: the banner and the head: ' + JSON.stringify(c && [c.banner, c.head]));
    ok(c && /^For 2m \d+s so far: /.test(c.sub) && /beacons lost, your access points unheard, noise floor up, the EFR32 sees the whole band raised \(\+23 dB\)\./.test(c.sub),
      W + 'jammed: how long and why: ' + (c && c.sub));
    ok(c && c.cells.length === 13 && c.cells.every((x) => x === 'bad'), W + 'jammed: every channel red: ' + JSON.stringify(c && c.cells));
    ok(c && c.chips.length === 2 && /^Watching\/badge ok/.test(c.chips[0]) && /^Jamming\/badge crit/.test(c.chips[1]), W + 'jammed: the chips: ' + JSON.stringify(c && c.chips));
    ok(c && !c.meter && !c.spill.length, W + 'jammed: no meter, nothing spills: ' + JSON.stringify(c && c.spill));
    k = await p.evaluate(kinds);
    ok(k.some((x) => /^1Attack on your network!$/.test(x)) && k.some((x) => /^1Spoofed deauthentication!$/.test(x)) && k.some((x) => /^1Possible jamming!$/.test(x))
      && k.some((x) => /^0Jamming over$/.test(x)), W + 'jammed: the counters: ' + JSON.stringify(k));
    const al = await p.evaluate(alerts);
    ok(/^Possible jamming: Possible jamming on 2\.4 GHz for 30 s/.test(al[0] || ''), W + 'jammed: the newest alert: ' + al[0]);
    ok(al.some((a) => /^Spoofed deauthentication: Spoofed deauthentication: 9 frames/.test(a)) && al.some((a) => /^Attack on your network: Deauthentication attack on your network "Home Wi-Fi"/.test(a)),
      W + 'jammed: the attack alerts: ' + JSON.stringify(al.slice(0, 4)));
    ok(!await p.evaluate(wide), W + 'jammed: nothing wider than the window');
    await shot(p, 'sniffer-jam', 'gw-attacks-jammed-' + vw[2]);

    // normal, three channels raised (a microwave oven)
    await tab(p, 'sniffer-watch', 'security');
    c = await p.evaluate(card);
    ok(c && !c.banner && c.head === 'Something on 3 channels' && /microwave oven/.test(c.sub), W + 'watch: the words: ' + JSON.stringify(c && [c.head, c.sub]));
    ok(c && c.cells.filter((x) => x === 'bad').length === 3 && c.cells[8] === 'bad' && c.cells[0] === 'ok', W + 'watch: the strip: ' + JSON.stringify(c && c.cells));
    ok(c && /^Suspicious\/badge warn/.test(c.chips[1]), W + 'watch: the chip: ' + JSON.stringify(c && c.chips));
    await shot(p, 'sniffer-watch', 'gw-attacks-watch-' + vw[2]);

    // learning, no description yet
    await tab(p, 'sniffer-learn', 'security');
    c = await p.evaluate(card);
    ok(c && c.head === 'Learning what is normal' && /2 of 13 channels learned/.test(c.sub), W + 'learn: the words: ' + JSON.stringify(c && [c.head, c.sub]));
    ok(c && /^Waiting\/badge warn/.test(c.chips[0]) && /UniFi/.test(c.text), W + 'learn: waiting for ZIGMon: ' + JSON.stringify(c && c.chips));
    ok(c && c.cells.filter((x) => x === 'learn').length === 11 && c.cells[0] === 'ok' && c.cells[5] === 'ok', W + 'learn: the strip grey but 1 and 6: ' + JSON.stringify(c && c.cells));
    await shot(p, 'sniffer-learn', 'gw-attacks-learning-' + vw[2]);

    // Settings: the switches and thresholds
    await tab(p, 'sniffer-jam', 'settings');
    const labels = await p.evaluate(() => document.querySelector('#view').textContent);
    for (const l of ['Attacks on your network', 'Attack on your network from', 'Possible jamming on 2.4 GHz', 'Jamming said after', 'Jamming over after', 'Noise floor rise', 'Beacons lost', 'EFR32 band rise'])
      ok(labels.indexOf(l) >= 0, W + 'settings: ' + l);
    ok(!await p.evaluate(wide), W + 'settings: nothing wider than the window');
    if (vw[2] === 'desktop') {
      const f = await p.$('#view .ws-card');
      if (f) await p.screenshot({path: cfg.shots + '/gw-attacks-settings-' + vw[2] + '.png', fullPage: true});
    }
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
  } finally {
    await ctx.close();
  }
}

(async () => {
  const b = await chromium.launch();
  try {
    for (const vw of [[1440, 1000, 'desktop'], [390, 900, 'phone']]) await run(b, vw);
  } catch (e) {
    out.bad.push('the run: ' + String(e).slice(0, 500));
  } finally {
    await b.close();
  }
  console.log(JSON.stringify(out));
})();
