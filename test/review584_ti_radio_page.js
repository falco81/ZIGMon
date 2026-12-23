// The page half of test/review584_ti_radio_page.py: the SLZB-06U's CC2652P on the EFR32's radio page - the same cards,
// the chip's own words, a switch with a .hex upload, the router's own card. The efr32radio calls are answered as an
// SLZB-06U's gateway answers them (mod_tiradio.cpp efrModeJson, mod_efr32radio.cpp tiFwJson); the rest is webmock's.
// Prints one JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

const now = Math.floor(Date.now() / 1000);
const sha = (c) => c.repeat(64);
const PINS = [
  {mode: 'zigbee_ncp', product: 'Z-Stack coordinator', version: '20250321', file: 'CC1352P2_CC2652P_launchpad_coordinator_20250321.bin', kind: 'zstack_coordinator', size: 360448, sha256: sha('a'), source: 'Koenkk/Z-Stack-firmware', license: 'TI BSD', variant: ''},
  {mode: 'zigbee_router', product: 'Z-Stack router', version: '20250403', file: 'CC1352P2_CC2652P_launchpad_router_20250403.bin', kind: 'zstack_router', size: 360448, sha256: sha('b'), source: 'Koenkk/Z-Stack-firmware', license: 'TI BSD', variant: ''},
  {mode: 'zigbee_router', product: 'Z-Stack router', version: '20250403', file: 'CC1352P2_CC2652P_launchpad_router_64children_20250403.bin', kind: 'zstack_router', size: 360448, sha256: sha('c'), source: 'ZIGMon (Koenkk\'s, 64 children)', license: 'TI BSD', variant: '64children', variant_label: '64 children'},
  {mode: 'thread_rcp', product: 'OpenThread RCP', version: '20250325', file: 'ot-rcp-SLZB-06-20250325.hex', kind: 'openthread_rcp', size: 240386, sha256: sha('d'), source: 'SMLIGHT', license: 'SMLIGHT', variant: ''},
  {mode: 'zigmon', product: 'ZIGMon radio', version: '1.1.4', file: 'zigmon-radio-cc2652p-1.1.4.bin', kind: 'zigmon_radio', size: 360448, sha256: sha('e'), source: 'ZIGMon', license: 'ZIGMon', variant: ''},
];
const MODES = [
  {id: 'zigmon', label: 'ZIGMon radio', product: 'ZIGMon radio', third_party: false, bridge: false, baud: 460800, image: 'pinned', warning: ''},
  {id: 'zigbee_ncp', label: 'Zigbee coordinator (Z-Stack ZNP)', product: 'Z-Stack coordinator', third_party: true, bridge: true, port: 6638, baud: 115200, image: 'pinned', warning: ''},
  {id: 'zigbee_router', label: 'Zigbee router (Z-Stack)', product: 'Z-Stack router', third_party: true, bridge: false, baud: 115200, image: 'pinned',
   warning: 'the coordinator\'s network is in the radio: Zigbee2MQTT loses its adapter until it is a coordinator again'},
  {id: 'thread_rcp', label: 'Thread RCP (OpenThread)', product: 'OpenThread RCP', third_party: true, bridge: true, port: 6639, baud: 460800, image: 'pinned',
   warning: 'the coordinator\'s network is in the radio: Zigbee2MQTT loses its adapter until it is a coordinator again'},
];
let cur = 'coordinator';
const sent = [];
function modeJson(bridge) {
  const coord = cur === 'coordinator';
  return {available: true, module_on: true, mode: coord ? 'zigbee_ncp' : 'zigbee_router', label: coord ? MODES[1].label : MODES[2].label,
    state: 'running', mode_state: 'running', firmware: coord ? 'zstack' : 'known',
    firmware_label: coord ? 'Z-Stack coordinator 20250321' : 'Z-Stack router 20250403 (64 children)', detail: coord ? 'Z-Stack 3.x.0 20250321' : 'Z-Stack router 20250403 (64 children)',
    note: coord ? 'a Z-Stack coordinator answers' : 'a router: told by its fingerprint', radio_resets: 0, zigmon_features: false,
    chip: 'CC2652P', bootloader: '', bootloader_kind: 'ti_rom', ieee: '00:12:4B:00:01:02:03:04', chip_detail: 'CC26x2/CC13x2 (PG3) · 352 KB flash',
    fingerprint: coord ? '28eee284' : '398582f2', looked_at: now - 60,
    image: coord ? {product: 'Z-Stack coordinator', version: '20250321', file: PINS[0].file, variant: '', sha256: PINS[0].sha256, build_known: true}
      : {product: 'Z-Stack router', version: '20250403', file: PINS[2].file, variant: '64children', variant_label: '64 children', sha256: PINS[2].sha256, build_known: true},
    switch: null, last: {ok: true, msg: 'installed and running', at: now - 3600, restored: false},
    github: {enabled: true, url: 'https://raw.githubusercontent.com/example/ZIGMon/main/esp32/dist/', radio_url: '', gateway_url: 'https://raw.githubusercontent.com/example/ZIGMon/main/esp32/dist/',
      default_url: 'https://raw.githubusercontent.com/example/ZIGMon/main/esp32/dist/', available: true, state: 'idle', known: true, checked_at: now - 120, images: PINS},
    modes: MODES, bridge: Object.assign({}, bridge || {}, {running: coord}), upload: {size: 0, got: 0}, confirm_word: 'REPLACE'};
}
const FW = {target: 'cc2652p', board: 'slzb-06u', state: 'idle', github: {enabled: true, url: 'https://raw.githubusercontent.com/example/ZIGMon/main/esp32/dist/', available: true, state: 'idle'},
  offer: [], offer_images: []};

async function routes(ctx) {
  const json = (route, o) => route.fulfill({status: 200, contentType: 'application/json', body: JSON.stringify(o)});
  await ctx.route('**/api/modules', async (route) => {
    const r = await route.fetch().catch(() => null); if (!r) return; const o = await r.json();
    for (const m of o.modules || []) if (m.id === 'efr32radio') m.name = 'CC2652P radio';
    json(route, o);
  });
  await ctx.route(/\/api\/m\/efr32radio$/, async (route) => {
    if (route.request().method() !== 'GET') return route.continue();
    const r = await route.fetch().catch(() => null); if (!r) return; const o = await r.json(); if (o.module) o.module.name = 'CC2652P radio'; json(route, o);
  });
  await ctx.route('**/api/m/efr32radio/x/status', async (route) => {
    const r = await route.fetch().catch(() => null); if (!r) return; const o = await r.json(); o.chip = 'cc2652p';
    // (5.85.1) after the switch the gateway runs the CC2652P's router: what its status then says
    if (cur === 'router') { o.state = 'router'; o.running = true; o.note = 'a router: told by its fingerprint'; o.detail = ''; o.firmware = 'other'; delete o.bootloader; }
    json(route, o);
  });
  await ctx.route('**/api/m/efr32radio/x/fw', (route) => json(route, FW));
  // (5.85.1) the CC2652P's router answers as the gateway answers a Z-Stack router whose console is silent
  await ctx.route('**/api/m/efr32radio/x/router', (route) => json(route, {ok: true, running: true, console: false, busy: false, confirm_leave: 'LEAVE', events: [], network: null}));
  await ctx.route('**/api/m/efr32radio/x/around', (route) => json(route, {ok: true, from: 'zigmon', names: 0, gen: 0, known: false, children: {used: 0, list: []}, neighbors: {used: 0, list: []}}));
  await ctx.route('**/api/m/efr32radio/x/mode', async (route) => {
    const r = await route.fetch().catch(() => null); if (!r) return; const o = await r.json(); json(route, modeJson(o.bridge));
  });
  for (const call of ['upload_begin', 'upload_chunk', 'upload_cancel', 'mode_set']) {
    await ctx.route('**/api/m/efr32radio/x/' + call, (route) => {
      const body = JSON.parse(route.request().postData() || '{}');
      sent.push([call, call === 'upload_chunk' ? {offset: body.offset, n: Buffer.from(body.data || '', 'base64').length} : body]);
      if (call === 'mode_set') { cur = 'router'; return json(route, modeJson()); }
      return json(route, call === 'upload_begin' ? {chunk: 4096} : {got: 1});
    });
  }
}

function look() {
  const vis = (e) => !!e && (e.checkVisibility ? e.checkVisibility() : e.getClientRects().length > 0);
  const q = (s) => Array.from(document.querySelectorAll(s)).find(vis) || document.querySelector(s);   // (1.10.0) the shown one
  const txt = (s) => { const e = q(s); return vis(e) ? e.innerText : ''; };
  return {
    title: (q('h1') || {}).innerText || document.title, top: txt('.efr-top-w'), mode: txt('.efr-mode'), bridge: vis(q('.efr-bridge')), bridgeT: txt('.efr-bridge'),
    snip: txt('.efr-bridge .efr-snip'), fw: txt('.efr-fw'), area: txt('.efr-fw-area'), router: vis(q('.efr-router')), routerT: txt('.efr-router'),
    console: vis(q('.efr-rt-console')), tiNote: !!q('.efr-ti'), status: vis(q('.efr-status')),
    tiles: Array.from(document.querySelectorAll('.efr-mode .efr-tile b')).map((x) => x.textContent),
    secs: Array.from(document.querySelectorAll('#view .sec-h, #view .section, #view h3')).map((x) => x.innerText).join(' | '),
    all: q('#view').innerText, wide: document.documentElement.scrollWidth > window.innerWidth + 1,
  };
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1400, 'desktop'], [390, 1600, 'phone']]) {
    cur = 'coordinator';
    sent.length = 0;
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
    await routes(ctx);
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    try {
      await p.goto('http://127.0.0.1:' + cfg.port + '/#/m/efr32radio');
      await p.waitForSelector('.efr-mode .efr-tile', {timeout: 20000});
      await p.waitForTimeout(1800);
      const t = await p.evaluate(look);
      await p.screenshot({path: cfg.shots + '/coordinator-' + vw[2] + '.png', fullPage: true});
      ok(!t.wide, W + 'the page is wider than the screen');
      ok(/^CC2652P radio/.test(await p.evaluate(() => document.querySelector('#title').innerText)) && /CC2652P radio is on/.test(t.all), W + 'the page\'s name');
      ok(!t.tiNote && !/Zigbee radio page/.test(t.all), W + 'the 1.8.0 note pointing at a separate Zigbee radio page');
      ok(JSON.stringify(t.tiles) === JSON.stringify(['ZIGMon radio', 'Zigbee coordinator (Z-Stack ZNP)', 'Zigbee router (Z-Stack)', 'Thread RCP (OpenThread)']), W + 'the mode tiles: ' + t.tiles);
      ok(/Coordinator · running/.test(t.mode), W + 'the badge: ' + t.mode.slice(0, 200));
      ok(/Chip\s*CC2652P · CC26x2\/CC13x2 \(PG3\) · 352 KB flash/.test(t.mode), W + 'the chip row: ' + t.mode.slice(0, 400));
      ok(/Bootloader\s*TI ROM bootloader/.test(t.mode), W + 'the bootloader row');
      ok(/over the TI ROM bootloader/.test(t.mode), W + 'the switch note names the TI ROM bootloader');
      ok(/Image\s*Z-Stack coordinator 20250321/.test(t.mode), W + 'the image row: ' + t.mode.slice(0, 400));
      ok(/Chosen: Z-Stack coordinator 20250321 · TCP 6638 · pinned image/.test(t.mode), W + 'the chosen tile');
      ok(t.bridge && /adapter: zstack/.test(t.snip) && /radio type ZNP/.test(t.bridgeT) && /Z-Stack: Z-Stack 3\.x\.0 20250321/.test(t.bridgeT), W + 'the bridge: ' + t.snip + ' / ' + t.bridgeT.slice(0, 300));
      ok(!t.status && !t.router && !t.console, W + 'ZIGMon radio\'s and the router\'s cards hidden for the coordinator');
      // the firmware card and the image lists
      ok(/Z-Stack coordinator 20250321/.test(t.fw) && /on the CC2652P/.test(t.fw), W + 'the firmware card: ' + t.fw.slice(0, 300));
      ok(/Images from ZIGMon/i.test(t.all) && /ZIGMon radio 1\.1\.4/.test(t.area), W + '(1.10.0) Images from ZIGMon as on the EFR32: ' + t.area.slice(0, 300));
      ok(/Images from GitHub/i.test(t.all) && /Upload a \.hex/i.test(t.all), W + 'the sections: Images from GitHub, Upload a .hex');
      ok(/ZIGMon radio 1\.1\.4[\s\S]*Switch…/.test(t.area), W + 'ZIGMon radio\'s CC2652P image among the pins: ' + t.area.slice(0, 600));
      ok(/Z-Stack coordinator 20250321\s*Installed\s*Signed/.test(t.area), W + 'the installed pin');
      ok(/Z-Stack router 20250403 \(64 children\)/.test(t.area) && /OpenThread RCP 20250325/.test(t.area), W + 'every pin, every build');
      ok(/Drop a \.hex or \.bin here/.test(t.area) && /CC2652P of the SLZB-06U/.test(t.area), W + 'the upload zone');
      ok(await p.evaluate(() => document.querySelector('.efr-fw-up input[type=file]').accept === '.hex,.bin'), W + 'the upload takes .hex and .bin');
      // the chip's words only (the settings come from webmock's schema: not looked at)
      const words = (t.top + '\n' + t.area).match(/EFR32|Gecko|EmberZNet|\.gbl|adapter: ember|EZSP/g);
      ok(!words, W + 'the EFR32\'s words on the CC2652P\'s page: ' + words);
      // the switch: to the router, with an uploaded .hex
      await p.click('.efr-mode .efr-tile:has-text("Zigbee router (Z-Stack)") button');
      await p.waitForSelector('#sheet:not([hidden]) .seg');
      const sh = await p.evaluate(() => document.querySelector('#sheet').innerText);
      ok(/From GitHub \(pinned\)/.test(sh) && /Upload a \.hex/.test(sh) && /Already installed/.test(sh), W + 'the sources: ' + sh.slice(0, 300));
      ok(/The CC2652P becomes a Zigbee router/.test(sh) && /TI Z-Stack/.test(sh) && !/EFR32|Silicon Labs|EmberZNet/.test(sh), W + 'the sheet\'s words: ' + sh.slice(0, 500));
      ok(/Before you switch:/.test(sh), W + 'the coordinator\'s warning');
      await p.click('#sheet .seg button:has-text("Upload a .hex")');
      ok(await p.evaluate(() => document.querySelector('#sheet input[type=file]').accept === '.hex,.bin'), W + 'the sheet takes .hex and .bin');
      const hex = ':020000040000FA\n' + Array.from({length: 600}, (_, i) => ':10' + (i * 16).toString(16).toUpperCase().padStart(4, '0') + '00' + 'FF'.repeat(16) + '00').join('\n') + '\n:00000001FF\n';
      await p.setInputFiles('#sheet input[type=file]', {name: 'router.hex', mimeType: 'text/plain', buffer: Buffer.from(hex)});
      await p.waitForFunction(() => /Intel hex for the CC2652P/.test(document.querySelector('#sheet').innerText));
      ok(true, W + 'the .hex read as Intel hex for the CC2652P');
      await p.fill('#sheet input[aria-label="Type REPLACE"]', 'REPLACE');
      if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/switch-' + vw[2] + '.png'});
      await p.click('#sheet .actions button.primary');
      await p.waitForFunction(() => document.querySelector('#sheet').hidden, null, {timeout: 15000});
      const begin = sent.find((x) => x[0] === 'upload_begin'), chunks = sent.filter((x) => x[0] === 'upload_chunk'), set = sent.find((x) => x[0] === 'mode_set');
      ok(begin && begin[1].size === hex.length && begin[1].name === 'router.hex', W + 'upload_begin: ' + JSON.stringify(begin));
      ok(chunks.length >= 2 && chunks.reduce((a, c) => a + c[1].n, 0) === hex.length, W + 'the chunks: ' + chunks.length);
      ok(set && set[1].mode === 'zigbee_router' && set[1].source === 'upload' && set[1].confirm === 'REPLACE', W + 'mode_set: ' + JSON.stringify(set));
      // the router: its own card, no console
      await p.waitForSelector('.efr-panel:not([hidden]) .efr-router', {state: 'visible', timeout: 15000});
      await p.waitForTimeout(1500);
      const r = await p.evaluate(look);
      if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/router-' + vw[2] + '.png', fullPage: true});
      // (5.85.1) the EFR32's router page: the same cards, its console said silent
      ok(r.router && r.console && !r.bridge, W + 'the router: the EFR32\'s router page with its console, no bridge');
      ok(/Zigbee router/.test(r.routerT) && /Its console does not answer/.test(r.routerT), W + 'the router card: ' + r.routerT.slice(0, 400));
      ok(/Restart router/.test(r.routerT) && /Join a network/.test(r.routerT) && /Identify/.test(r.routerT), W + 'its buttons as on the EFR32');
      ok(/Router · running/.test(r.mode) && /runs · told by its image/i.test(r.mode), W + 'the router\'s mode: ' + r.mode.slice(0, 300));
      ok(/Z-Stack router 20250403 \(64 children\)\s*Installed/.test(r.area), W + 'the 64-children pin Installed');
      ok(!/EFR32|Gecko|EmberZNet|\.gbl/.test(r.top + r.area), W + 'the router\'s page in the EFR32\'s words');
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      ok(false, W + 'stopped: ' + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
