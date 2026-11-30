// The page half of test/review566_efr32_radio_images.py: the EFR32 page's firmware as the Firmware page - one check per
// source, Images from ZIGMon / Images from GitHub / Upload a .gbl, a per-row action for every image (the router's other
// build installable), the radio images' own source. Prints one JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };

async function open(b, port, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
  const p = await ctx.newPage();
  p.errors = [];
  p.calls = [];
  p.on('pageerror', (e) => p.errors.push(String(e).slice(0, 300)));
  p.on('request', (r) => { if (r.method() === 'POST') p.calls.push([r.url().replace(/^.*\/api/, ''), JSON.parse(r.postData() || '{}')]); });
  p.setDefaultTimeout(20000);
  await p.goto('http://127.0.0.1:' + port + '/#/m/efr32radio');
  await p.waitForSelector('.efr-fw-gh .fw-item', {timeout: 20000});
  await p.waitForTimeout(1800);
  return p;
}
const get = (p, port, path) => p.evaluate((u) => fetch(u, {cache: 'no-store'}).then((r) => r.json()), 'http://127.0.0.1:' + port + '/api' + path);
// what the page shows: the buttons named Check…, the section heads, the rows of each list with their badges and button
const look = (p) => p.evaluate(() => {
  const vis = (e) => !!e && (e.checkVisibility ? e.checkVisibility() : e.getClientRects().length > 0);
  const rows = (sel) => Array.from(document.querySelectorAll(sel)).filter(vis).map((x) => ({
    mode: x.dataset.mode, variant: x.dataset.variant, src: x.dataset.src, title: (x.querySelector('.t') || {}).textContent || '',
    badges: Array.from(x.querySelectorAll('.badge')).map((b) => b.textContent),
    btn: Array.from(x.querySelectorAll(':scope > button')).map((b) => b.textContent)}));
  return {
    checks: Array.from(document.querySelectorAll('#view button')).filter(vis).map((b) => b.textContent.trim()).filter((t) => /Check/.test(t)),
    modeChecks: Array.from(document.querySelectorAll('.efr-mode button')).filter(vis).map((b) => b.textContent.trim()).filter((t) => /Check/.test(t)),
    heads: Array.from(document.querySelectorAll('.efr-fw-area .section')).filter(vis).map((s) => [s.querySelector('h3').textContent, Array.from(s.querySelectorAll('button')).map((b) => b.textContent.trim())]),
    zig: rows('.efr-fw-zig .fw-item'), gh: rows('.efr-fw-gh .fw-item'),
    drop: vis(document.querySelector('.efr-fw-up label.fw-drop')) && /Drop a \.gbl here/.test(document.querySelector('.efr-fw-up').innerText),
    all: document.querySelector('#view').innerText, wide: document.documentElement.scrollWidth > window.innerWidth + 1,
  };
});
async function rowButton(p, sel) { const b = await p.$(sel + ' > button'); await b.click(); await p.waitForSelector('#sheet:not([hidden]) .panel'); }

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 1500, 'phone']]) {
    const W = vw[2] + ': ';
    try {
      // ---------------- the Zigbee router (the report's case) ----------------
      const port = cfg.ports[vw[2] + '/router'];
      let p = await open(b, port, vw);
      let t = await look(p);
      ok(!/Check pinned images/.test(t.all), W + 'router: "Check pinned images" still there');
      ok(t.checks.length === 3 && t.checks.filter((x) => x === 'Check GitHub').length === 1 && t.checks.filter((x) => x === 'Check for updates').length === 1 &&
         t.checks.filter((x) => x === 'Check again').length === 1, W + 'router: one check each: ' + JSON.stringify(t.checks));
      ok(t.modeChecks.length === 1 && t.modeChecks[0] === 'Check again', W + 'router: the mode card only asks the radio again: ' + JSON.stringify(t.modeChecks));
      ok(JSON.stringify(t.heads) === JSON.stringify([['Images from ZIGMon', ['Check for updates']], ['Images from GitHub', ['Check GitHub']], ['Upload a .gbl', []]]),
         W + 'router: the sections and their header buttons: ' + JSON.stringify(t.heads));
      ok(t.drop, W + 'router: the upload drop zone');
      ok(!t.wide, W + 'router: the page is wider than the screen');
      const r = (mode, v) => t.gh.find((x) => x.mode === mode && x.variant === v);
      const std = r('zigbee_router', ''), r64 = r('zigbee_router', '64children'), ncp = r('zigbee_ncp', ''), zr = r('zigmon', '');
      ok(std && std.badges.includes('Installed') && std.badges.includes('Signed') && std.btn.length === 1 && /Install again…/.test(std.btn[0]),
         W + 'router: the running build Installed, Install again…: ' + JSON.stringify(std));
      ok(r64 && /EmberZNet router 8\.0\.3\.0 \(64 children\)/.test(r64.title) && r64.badges.includes('Other build') && r64.btn.length === 1 && /^Install…$/.test(r64.btn[0]),
         W + 'router: the 64-children build has its own Install…: ' + JSON.stringify(r64));
      ok(ncp && ncp.btn.length === 1 && /Switch…/.test(ncp.btn[0]) && ncp.badges.includes('Coordinator'), W + 'router: the coordinator Switch…: ' + JSON.stringify(ncp));
      ok(zr && zr.btn.length === 1 && /Switch…/.test(zr.btn[0]), W + 'router: ZIGMon radio of the release Switch…: ' + JSON.stringify(zr));
      ok(t.gh.every((x) => x.btn.length === 1), W + 'router: a button on every GitHub row: ' + JSON.stringify(t.gh));
      ok(t.zig.length >= 2 && t.zig.every((x) => x.btn.length === 1 && /Switch…/.test(x.btn[0])) && t.zig.some((x) => x.src === 'builtin'),
         W + 'router: ZIGMon\'s images, each a Switch…: ' + JSON.stringify(t.zig));
      // one check of GitHub: one request
      p.calls = [];
      await p.click('.efr-fw-area .section button:has-text("Check GitHub")');
      await p.waitForTimeout(900);
      const checks = p.calls.filter((c) => /check/.test(c[0]));
      ok(checks.length === 1 && checks[0][0] === '/m/efr32radio/x/fw_github_check', W + 'router: Check GitHub asked once: ' + JSON.stringify(p.calls));
      // the radio images' source: refused, saved, used
      await p.click('.efr-fw-gh details.fw-gh-src summary');
      let src = await p.$eval('.efr-fw-gh details.fw-gh-src', (d) => d.innerText);
      ok(/Folder with firmware\.json/.test(src) && /Default: https:\/\/raw\.githubusercontent\.com\/falco81\/ZIGMon\/main\/esp32\/dist\//.test(src),
         W + 'source: the field and the default: ' + src.slice(0, 300));
      await p.fill('.efr-fw-gh input[aria-label="Folder with firmware.json"]', 'http://fork.example/zigmon/dist/');
      await p.click('.efr-fw-gh details.fw-gh-src button:has-text("Save")');
      await p.waitForTimeout(700);
      let md = await get(p, port, '/m/efr32radio/x/mode');
      ok(md.github.radio_url === '' && /^https:\/\/raw\.githubusercontent\.com/.test(md.github.url), W + 'source: an http:// folder taken: ' + JSON.stringify(md.github.radio_url));
      ok(/github_radio_url/.test(await p.$eval('#toast', (e) => e.textContent)), W + 'source: the refusal said');
      await p.fill('.efr-fw-gh input[aria-label="Folder with firmware.json"]', 'https://fork.example/zigmon/dist/');
      await p.click('.efr-fw-gh details.fw-gh-src button:has-text("Save")');
      await p.waitForTimeout(1200);
      md = await get(p, port, '/m/efr32radio/x/mode');
      ok(md.github.radio_url === 'https://fork.example/zigmon/dist/' && md.github.url === 'https://fork.example/zigmon/dist/', W + 'source: saved: ' + JSON.stringify(md.github));
      const sum = await p.$eval('.efr-fw-gh details.fw-gh-src summary', (s) => s.textContent);
      ok(/fork\.example\/zigmon\/dist\//.test(sum), W + 'source: shown: ' + sum);
      await p.click('.efr-fw-area .section button:has-text("Check GitHub")');
      await p.waitForTimeout(900);
      const fw = await get(p, port, '/m/efr32radio/x/fw');
      ok(fw.checks && fw.checks[fw.checks.length - 1] === 'https://fork.example/zigmon/dist/', W + 'source: the check used it: ' + JSON.stringify(fw.checks));
      // the 64-children build installed from its row
      p.calls = [];
      await rowButton(p, '.efr-fw-gh .fw-item[data-mode="zigbee_router"][data-variant="64children"]');
      const sh = await p.evaluate(() => ({ text: document.querySelector('#sheet .panel').innerText,
        on: Array.from(document.querySelectorAll('#sheet .efr-variants button.on')).map((x) => x.textContent) }));
      ok(/Install Zigbee router/.test(sh.text) && sh.on.length === 1 && /64 children/.test(sh.on[0]), W + 'router: the sheet opened on the 64-children build: ' + JSON.stringify(sh.on));
      await p.fill('#sheet input[aria-label="Type REPLACE"]', 'REPLACE');
      await p.click('#sheet button.primary');
      await p.waitForTimeout(800);
      const ms = p.calls.filter((c) => c[0] === '/m/efr32radio/x/mode_set');
      ok(ms.length === 1 && ms[0][1].mode === 'zigbee_router' && ms[0][1].source === 'github' && ms[0][1].variant === '64children',
         W + 'router: mode_set asked for the 64-children build: ' + JSON.stringify(ms));
      ok(!p.errors.length, W + 'router: page errors: ' + p.errors.join(' | '));
      await p.context().close();

      // ---------------- ZIGMon radio ----------------
      const zport = cfg.ports[vw[2] + '/zigmon'];
      p = await open(b, zport, vw);
      t = await look(p);
      ok(!/Check pinned images/.test(t.all) && t.checks.filter((x) => x === 'Check GitHub').length === 1 && t.checks.filter((x) => x === 'Check for updates').length === 1,
         W + 'zigmon: one check each: ' + JSON.stringify(t.checks));
      const bi = t.zig.find((x) => x.src === 'builtin'), o2 = t.zig.find((x) => /1\.0\.2/.test(x.title)), o0 = t.zig.find((x) => /1\.0\.0/.test(x.title));
      ok(bi && bi.badges.includes('Installed') && bi.badges.includes('Built in') && /Install again/.test(bi.btn[0] || ''), W + 'zigmon: the built-in one: ' + JSON.stringify(bi));
      ok(o2 && o2.badges.includes('Newer') && /^Install$/.test(o2.btn[0] || ''), W + 'zigmon: ZIGMon\'s 1.0.2 Install: ' + JSON.stringify(o2));
      ok(o0 && o0.badges.includes('Older') && /Downgrade/.test(o0.btn[0] || ''), W + 'zigmon: ZIGMon\'s 1.0.0 Downgrade: ' + JSON.stringify(o0));
      const pins = t.gh.filter((x) => x.mode !== 'zigmon');
      ok(pins.length === 3 && pins.every((x) => x.btn.length === 1 && /Switch…/.test(x.btn[0])), W + 'zigmon: every pinned image Switch…: ' + JSON.stringify(pins));
      ok(t.gh.some((x) => x.mode === 'zigmon' && x.badges.includes('Installed') && x.badges.includes('Signed')), W + 'zigmon: GitHub\'s ZIGMon radio Installed, Signed');
      ok(!t.wide, W + 'zigmon: the page is wider than the screen');
      // a Zigbee .gbl dropped on the upload: installed as the router (a switch with an upload)
      p.calls = [];
      await p.setInputFiles('.efr-fw-up input[type=file]', cfg.gbl);
      await p.waitForSelector('#sheet:not([hidden]) .panel');
      const segs = await p.$$eval('#sheet .tabs.seg button', (xs) => xs.map((x) => x.textContent));
      ok(segs.length === 2 && /coordinator/i.test(segs[0]) && /router/i.test(segs[1]), W + 'upload: installed as the coordinator or the router: ' + JSON.stringify(segs));
      for (const x of await p.$$('#sheet .tabs.seg button')) if (/router/i.test(await x.textContent())) await x.click();
      await p.fill('#sheet input[aria-label="Type REPLACE"]', 'REPLACE');
      await p.click('#sheet button.primary');
      await p.waitForTimeout(1500);
      const up = p.calls.filter((c) => c[0] === '/m/efr32radio/x/mode_set');
      ok(p.calls.some((c) => c[0] === '/m/efr32radio/x/upload_begin') && up.length === 1 && up[0][1].mode === 'zigbee_router' && up[0][1].source === 'upload' && up[0][1].name === 'router.gbl',
         W + 'upload: sent, then switched to the router: ' + JSON.stringify(p.calls.map((c) => c[0])) + ' ' + JSON.stringify(up));
      ok(await p.$eval('#sheet', (e) => e.hidden), W + 'upload: the sheet closed');
      ok(!p.errors.length, W + 'zigmon: page errors: ' + p.errors.join(' | '));
      await p.context().close();
    } catch (e) {
      ok(false, W + 'threw: ' + String(e).slice(0, 400));
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
