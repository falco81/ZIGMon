// The page half of test/review567_efr32_running_build.py: the EFR32 page names the router build that runs (64 children)
// and marks exactly it Installed, also when its record lost the variant; Images from ZIGMon lists ZIGMon's radio-mode
// images (each Switch… / Install… / Install again…, installed through ZIGMon); the switch sheet's segments never clip.
// Prints one JSON line: {bad, said, checked}.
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
  await p.waitForTimeout(2200);
  return p;
}
const look = (p) => p.evaluate(() => {
  const vis = (e) => !!e && (e.checkVisibility ? e.checkVisibility() : e.getClientRects().length > 0);
  const rows = (sel) => Array.from(document.querySelectorAll(sel)).filter(vis).map((x) => ({
    mode: x.dataset.mode, variant: x.dataset.variant, src: x.dataset.src, title: (x.querySelector('.t') || {}).textContent || '',
    badges: Array.from(x.querySelectorAll('.badge')).map((b) => b.textContent),
    btn: Array.from(x.querySelectorAll(':scope > button')).map((b) => b.textContent)}));
  const kv = {};
  const dl = document.querySelector('.efr-mode dl.kv');
  if (dl) for (const dt of dl.querySelectorAll('dt')) if (!dt.hidden) kv[dt.textContent] = dt.nextElementSibling.textContent;
  const tile = Array.from(document.querySelectorAll('.efr-tile.on')).map((t) => t.innerText.replace(/\s+/g, ' '));
  return { zig: rows('.efr-fw-zig .fw-item'), gh: rows('.efr-fw-gh .fw-item'), kv, tile, fwRun: (document.querySelector('.efr-fw .fw-ver') || {}).textContent || '',
    wide: document.documentElement.scrollWidth > window.innerWidth + 1 };
});
// the sheet's segment buttons: none clips its text, none sticks out of the sheet
const segs = (p) => p.evaluate(() => {
  const panel = document.querySelector('#sheet .panel').getBoundingClientRect();
  return Array.from(document.querySelectorAll('#sheet .tabs.seg button')).filter((b) => b.getClientRects().length).map((b) => {
    const r = b.getBoundingClientRect();
    return { text: b.innerText.replace(/\s+/g, ' '), on: b.classList.contains('on'), sw: b.scrollWidth, cw: b.clientWidth,
      inside: r.left >= panel.left - 0.5 && r.right <= panel.right + 0.5,
      kids: Array.from(b.querySelectorAll('span')).every((s) => s.scrollWidth <= s.clientWidth + 1 || s.getBoundingClientRect().right <= r.right + 0.5) };
  });
});
const row = (rs, mode, v) => rs.find((x) => x.mode === mode && x.variant === v);
async function rowButton(p, sel) { await p.click(sel + ' > button:not([disabled])', {timeout: 15000});   // re-found when the list is redrawn
 await p.waitForSelector('#sheet:not([hidden]) .panel'); await p.waitForTimeout(150); }
async function closeSheet(p) {
  const c = await p.$('#sheet .actions button:has-text("Cancel")');
  if (c) await c.click();
  await p.waitForFunction(() => { const x = document.querySelector('#sheet'); return !x || x.hidden; }, null, {timeout: 5000}).catch(() => {});
  await p.waitForTimeout(400);
}

function checkSegs(W, s) {
  ok(s.length >= 2, W + 'segments shown: ' + JSON.stringify(s));
  for (const x of s) {
    ok(x.sw <= x.cw + 1, W + 'a segment clips its text (' + x.sw + ' > ' + x.cw + '): ' + x.text);
    ok(x.inside, W + 'a segment sticks out of the sheet: ' + x.text);
  }
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [400, 1500, 'phone']]) {
    const W = vw[2] + ': ';
    try {
      // ---------------- the report: the 64-children build, its record without the variant (only the file's name says it) ----------------
      for (const st of ['64file', '64sha']) {
        const S = W + st + ': ';
        const port = cfg.ports[vw[2] + '/' + st];
        const p = await open(b, port, vw);
        const t = await look(p);
        const std = row(t.gh, 'zigbee_router', ''), r64 = row(t.gh, 'zigbee_router', '64children');
        ok(r64 && r64.badges.includes('Installed') && /^Install again…$/.test(r64.btn[0] || ''), S + 'GitHub: the 64-children build Installed: ' + JSON.stringify(r64));
        ok(std && !std.badges.includes('Installed') && std.badges.includes('Other build') && /^Install…$/.test(std.btn[0] || ''), S + 'GitHub: the standard build not Installed: ' + JSON.stringify(std));
        ok(t.gh.filter((x) => x.badges.includes('Installed')).length === 1, S + 'GitHub: exactly one row Installed: ' + JSON.stringify(t.gh.map((x) => [x.mode, x.variant, x.badges])));
        ok(/EmberZNet router 8\.0\.3\.0 \(64 children\)/.test(t.kv.Image || ''), S + 'the mode card\'s Image names the build: ' + JSON.stringify(t.kv));
        ok(t.tile.length === 1 && /Chosen: EmberZNet router 8\.0\.3\.0 \(64 children\)/.test(t.tile[0]), S + 'the chosen tile names the build: ' + JSON.stringify(t.tile));
        ok(/\(64 children\)/.test(t.fwRun), S + 'Radio firmware names the build: ' + t.fwRun);
        // (diagnostics) the UART pins ZIGMon radio found, kept while the router runs, against the image's
        ok(/ZIGMon radio found its UART on: RX PA05 · TX PA06 · RTS PC01 · CTS PC02/.test(t.kv['UART (ZIGMon radio)'] || ''), S + 'ZIGMon radio\'s pins: ' + JSON.stringify(t.kv));
        ok(/^TX PA05 · RX PA06/.test(t.kv['UART (the image)'] || ''), S + 'the image\'s pins: ' + JSON.stringify(t.kv));
        const pinBanner = await p.evaluate(() => (document.querySelector('.efr-mode .banner.info, .efr-mode .banner.warn') || {}).textContent || '');
        ok(/swapped/.test(pinBanner) && /the other way round/.test(pinBanner), S + 'the swapped pins said: ' + pinBanner);
        ok(/^image TX PA05 → ESP GPIO 17, image RX PA06 ← ESP GPIO 18 \(swapped for this board\)/.test(t.kv.UART || ''), S + 'the UART layout said: ' + JSON.stringify(t.kv));
        if (st === '64file') {   // the raw listen: the ESP32's other lines watched in the same listen
          await p.click('.efr-rt-console button:has-text("Raw UART listen")');
          await p.waitForFunction(() => /GPIO 17/.test((document.querySelector('.efr-rt-raw') || {}).textContent || ''), null, {timeout: 8000});
          const raw = await p.evaluate(() => document.querySelector('.efr-rt-raw').textContent);
          ok(/GPIO 17 \(the ESP's TX line\): floating before, driven high after · 912 changes · 37 bytes decoded at 115200 baud/.test(raw) &&
             /GPIO 14 \(the ESP's RTS line\)/.test(raw) && /GPIO 15 \(the ESP's CTS line\)/.test(raw), S + 'the raw listen lists the lines: ' + raw);
          ok(/Bytes on GPIO 17 \(the ESP's TX line\): the image's TX is on the EFR32 pin wired to the ESP32's TX \(PA05/.test(raw) && /swapped layout/.test(raw),
             S + 'the raw listen says the layout is swapped: ' + raw);
        }
        // Images from ZIGMon: ZIGMon radio, and every radio mode's image ZIGMon offers
        const zm = t.zig.filter((x) => x.src === 'zigmon-mode');
        const z64 = row(zm, 'zigbee_router', '64children'), zstd = row(zm, 'zigbee_router', ''), zncp = row(zm, 'zigbee_ncp', ''), zrcp = row(zm, 'thread_rcp', '');
        ok(zm.length === 4, S + 'ZIGMon: its four radio-mode images listed: ' + JSON.stringify(zm));
        ok(z64 && z64.badges.includes('Installed') && z64.badges.includes('From ZIGMon') && /^Install again…$/.test(z64.btn[0] || ''), S + 'ZIGMon: the 64-children build Installed: ' + JSON.stringify(z64));
        ok(zstd && zstd.badges.includes('Other build') && /^Install…$/.test(zstd.btn[0] || ''), S + 'ZIGMon: the standard router Install…: ' + JSON.stringify(zstd));
        ok(zncp && /^Switch…$/.test(zncp.btn[0] || '') && zrcp && /^Switch…$/.test(zrcp.btn[0] || ''), S + 'ZIGMon: the coordinator and the RCP Switch…: ' + JSON.stringify([zncp, zrcp]));
        ok(t.zig.some((x) => x.src === 'builtin'), S + 'ZIGMon: ZIGMon radio built in still listed');
        ok(!t.wide, S + 'the page is wider than the screen');
        // the sheet from the 64-children row: its build marked installed, no clipped segment
        await rowButton(p, '.efr-fw-gh .fw-item[data-mode="zigbee_router"][data-variant="64children"]');
        let s = await segs(p);
        checkSegs(S + 'GitHub sheet: ', s);
        const on = s.filter((x) => x.on).map((x) => x.text);
        ok(on.some((x) => /^From GitHub/.test(x)) && on.some((x) => /64 children/.test(x)), S + 'GitHub sheet: GitHub and 64 children chosen: ' + JSON.stringify(on));
        ok(s.filter((x) => /· installed/.test(x.text)).length === 1 && /64 children/.test(s.find((x) => /· installed/.test(x.text)).text),
           S + 'GitHub sheet: only the 64-children build marked installed: ' + JSON.stringify(s.map((x) => x.text)));
        ok(s.some((x) => /^From ZIGMon$/.test(x.text)), S + 'GitHub sheet: From ZIGMon offered: ' + JSON.stringify(s.map((x) => x.text)));
        await closeSheet(p);
        if (st === '64file') {
          // the standard router from ZIGMon: asked of ZIGMon (fw_mode_request), the typed confirm with it
          p.calls = [];
          await rowButton(p, '.efr-fw-zig .fw-item[data-src="zigmon-mode"][data-mode="zigbee_router"][data-variant=""]');
          s = await segs(p);
          checkSegs(S + 'ZIGMon sheet: ', s);
          const on2 = s.filter((x) => x.on).map((x) => x.text);
          ok(on2.includes('From ZIGMon') && on2.some((x) => /^Standard/.test(x)), S + 'ZIGMon sheet: From ZIGMon, the standard build: ' + JSON.stringify(on2));
          await p.fill('#sheet input[aria-label="Type REPLACE"]', 'REPLACE');
          await p.click('#sheet button.primary');
          await p.waitForTimeout(900);
          await closeSheet(p);
          const rq = p.calls.filter((c) => c[0] === '/m/efr32radio/x/fw_mode_request');
          ok(rq.length === 1 && rq[0][1].mode === 'zigbee_router' && !rq[0][1].variant && rq[0][1].confirm === 'REPLACE', S + 'ZIGMon: asked for the standard router: ' + JSON.stringify(p.calls));
          ok(!p.calls.some((c) => c[0] === '/m/efr32radio/x/mode_set'), S + 'ZIGMon: no mode_set (ZIGMon sends it)');
          await p.waitForTimeout(1500);
          const txt = await p.$eval('.efr-fw-zig', (e) => e.innerText);
          ok(/Zigbee router \(EmberZNet\) 8\.0\.3\.0 asked/.test(txt) && /waiting for ZIGMon/.test(txt), S + 'ZIGMon: the request shown: ' + txt.slice(0, 300));
          // the 64-children build from ZIGMon: its variant asked
          await p.click('.efr-fw-zig .fw-req button:has-text("Cancel")');
          await p.waitForTimeout(1500);
          p.calls = [];
          await rowButton(p, '.efr-fw-zig .fw-item[data-src="zigmon-mode"][data-mode="zigbee_router"][data-variant="64children"]');
          await p.fill('#sheet input[aria-label="Type REPLACE"]', 'REPLACE');
          await p.click('#sheet button.primary');
          await p.waitForTimeout(900);
          const rq2 = p.calls.filter((c) => c[0] === '/m/efr32radio/x/fw_mode_request');
          ok(rq2.length === 1 && rq2[0][1].variant === '64children', S + 'ZIGMon: the 64-children build asked: ' + JSON.stringify(p.calls));
        }
        ok(!p.errors.length, S + 'page errors: ' + p.errors.join(' | '));
        await p.context().close();
      }

      // ---------------- nothing recorded: no build marked Installed, the header says so ----------------
      {
        const S = W + 'unrecorded: ';
        const p = await open(b, cfg.ports[vw[2] + '/unrecorded'], vw);
        const t = await look(p);
        ok(!t.gh.some((x) => x.mode === 'zigbee_router' && x.badges.includes('Installed')), S + 'no router build Installed: ' + JSON.stringify(t.gh));
        ok(t.gh.filter((x) => x.mode === 'zigbee_router').every((x) => /^Install…$/.test(x.btn[0] || '') && x.badges.includes('This mode')), S + 'each router build Install…: ' + JSON.stringify(t.gh));
        ok(/build not recorded/.test(t.kv.Image || ''), S + 'the Image says the build is not recorded: ' + JSON.stringify(t.kv));
        await rowButton(p, '.efr-fw-gh .fw-item[data-mode="zigbee_router"][data-variant=""]');
        const s = await segs(p);
        checkSegs(S, s);
        ok(!s.some((x) => /· installed/.test(x.text)), S + 'no build marked installed in the sheet: ' + JSON.stringify(s.map((x) => x.text)));
        ok(!p.errors.length, S + 'page errors: ' + p.errors.join(' | '));
        await p.context().close();
      }

      // ---------------- the standard build (its record complete): still Installed ----------------
      {
        const S = W + 'standard: ';
        const p = await open(b, cfg.ports[vw[2] + '/router'], vw);
        const t = await look(p);
        const std = row(t.gh, 'zigbee_router', ''), r64 = row(t.gh, 'zigbee_router', '64children');
        ok(std && std.badges.includes('Installed') && r64 && !r64.badges.includes('Installed'), S + 'the standard build Installed: ' + JSON.stringify([std, r64]));
        ok(/^EmberZNet router 8\.0\.3\.0$/.test(t.kv.Image || ''), S + 'Image: ' + JSON.stringify(t.kv));
        ok(!t.kv['UART (ZIGMon radio)'] && !(await p.$('.efr-mode .banner.warn')), S + 'no pins said when none are known: ' + JSON.stringify(t.kv));
        await rowButton(p, '.efr-fw-gh .fw-item[data-mode="zigbee_router"][data-variant=""]');
        const s = await segs(p);
        checkSegs(S, s);
        const ins = s.filter((x) => /· installed/.test(x.text));
        ok(ins.length === 1 && /^Standard/.test(ins[0].text), S + 'the standard build marked installed: ' + JSON.stringify(s.map((x) => x.text)));
        ok(!p.errors.length, S + 'page errors: ' + p.errors.join(' | '));
        await p.context().close();
      }
    } catch (e) {
      ok(false, W + 'threw: ' + String(e).slice(0, 400));
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
