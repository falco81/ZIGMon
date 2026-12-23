// The page half of test/review585_ti_same_page.py: the SLZB-06U's CC2652P page against the SLZB-06Mg26U's EFR32 page in
// each radio mode. The EFR32 page is webmock's (its efr32radio scenario); the CC2652P page is the same scenario answered as
// an SLZB-06U's gateway answers (mod_tiradio.cpp efrModeJson, core_radiofw.cpp's CC2652P status, core_zbnames aroundJson,
// the router console of ZIGMon's Z-Stack router build). Each page's shape - its cards in order, their titles, rows,
// section heads and buttons, the chip's words made one - must be the same. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
const sha = (c) => c.repeat(64);
const TI_PINS = [
  {mode: 'zigbee_ncp', product: 'Z-Stack coordinator', version: '20250321', file: 'CC1352P2_CC2652P_launchpad_coordinator_20250321.bin', kind: 'zstack_coordinator', size: 360448, sha256: sha('a'), source: 'Koenkk/Z-Stack-firmware', license: 'TI', variant: ''},
  {mode: 'zigbee_router', product: 'Z-Stack router', version: '20250403', file: 'CC1352P2_CC2652P_launchpad_router_20250403.bin', kind: 'zstack_router', size: 360448, sha256: sha('b'), source: 'Koenkk/Z-Stack-firmware', license: 'TI', variant: ''},
  {mode: 'zigbee_router', product: 'Z-Stack router', version: '20250403', file: 'CC1352P2_CC2652P_launchpad_router_64children_20250403.bin', kind: 'zstack_router', size: 360448, sha256: sha('c'), source: 'ZIGMon', license: 'TI', variant: '64children', variant_label: '64 children'},
  {mode: 'thread_rcp', product: 'OpenThread RCP', version: '20250325', file: 'ot-rcp-SLZB-06-20250325.hex', kind: 'openthread_rcp', size: 240386, sha256: sha('d'), source: 'SMLIGHT', license: 'SMLIGHT', variant: '', maker: 'updates.example'},
  {mode: 'zigmon', product: 'ZIGMon radio', version: '1.1.4', file: 'zigmon-radio-cc2652p-1.1.4.bin', kind: 'zigmon_radio', size: 360448, sha256: sha('e'), source: 'ZIGMon', license: 'ZIGMon', variant: ''},
];
const TI_LABEL = {zigmon: 'ZIGMon radio', zigbee_ncp: 'Zigbee coordinator (Z-Stack ZNP)', zigbee_router: 'Zigbee router (Z-Stack)', thread_rcp: 'Thread RCP (OpenThread)'};
const TI_PRODUCT = {zigmon: 'ZIGMon radio', zigbee_ncp: 'Z-Stack coordinator', zigbee_router: 'Z-Stack router', thread_rcp: 'OpenThread RCP'};
// an EFR32 answer turned into the CC2652P's (what the SLZB-06U's gateway says differently)
function tiMode(o) {
  o = JSON.parse(JSON.stringify(o));
  o.chip = 'CC2652P'; o.bootloader = ''; o.bootloader_kind = 'ti_rom'; o.chip_detail = 'CC26x2/CC13x2 (PG3) · 352 KB flash'; o.ieee = '00:12:4B:00:00:00:00:01';
  o.label = TI_LABEL[o.mode] || o.label;
  o.router_cli = o.mode === 'zigbee_router';
  if (o.detail && /EmberZNet/.test(o.detail)) o.detail = 'Z-Stack 3.x.0 20250403 + ZIGMon CLI';
  if (o.uart) o.uart = {tx: 17, rx: 18, swapped: false, image_swapped: false, layout: 'image TX DIO13 -> ESP GPIO 18, image RX DIO12 <- ESP GPIO 17'};
  if (o.image_pins) o.image_pins = {tx: 'DIO13', rx: 'DIO12', source: 'the image\'s SysConfig (CC1352P2_CC2652P_launchpad)'};
  if (o.zigmon_pins) o.zigmon_pins = {rx: 'DIO12', tx: 'DIO13', fixed: true};
  delete o.pins_hint;
  if (o.image && o.image.product) { o.image.product = TI_PRODUCT[o.mode] || o.image.product; o.image.version = o.mode === 'zigbee_ncp' ? '20250321' : '20250403'; delete o.image.sha256; o.image.file = ''; }
  for (const m of o.modes || []) { m.label = TI_LABEL[m.id] || m.label; m.product = TI_PRODUCT[m.id] || m.product; if (m.flow) delete m.flow; }
  if (o.github) { o.github.images = o.github.known ? TI_PINS : []; }
  return o;
}
function tiFw(o) {
  o = JSON.parse(JSON.stringify(o));
  o.target = 'cc2652p'; o.board = 'slzb-06u';
  if (o.builtin) o.builtin = {version: '1.1.4', size: 360448, sha256: sha('e')};
  o.kept = null;
  o.offer = [];
  o.offer_images = (o.offer_images || []).map((x) => Object.assign({}, x, {target: 'cc2652p', board: 'slzb-06u', product: TI_PRODUCT[x.mode] || x.product,
    version: x.mode === 'zigbee_ncp' ? '20250321' : '20250403', size: 360448}));
  return o;
}
const AROUND = {from: 'zigmon', names: 6, known: true, center: {eui64: '00124B0000000A01', name: 'Coordinator', node_id: '0x0000'},
  children: {used: 2, list: [{node_id: '0x1A2B', eui64: 'A4C1380000000C01', type: 'End device', name: 'PIR-Test'}, {node_id: '0x3C4D', eui64: 'A4C1380000000C02', type: 'End device', name: 'Door-Test'}]},
  neighbors: {used: 1, list: [{node_id: '0x5E6F', eui64: '00124B0000000B01', lqi: 201, name: 'Router-Hall'}]}};

async function routes(ctx, ti) {
  const json = (route, o) => route.fulfill({status: 200, contentType: 'application/json', body: JSON.stringify(o)});
  // (5.85.1) a call still on its way when the page closes is dropped, not a crash of the whole script
  const via = async (route, f) => { try { const r = await route.fetch(); let o = {}; try { o = await r.json(); } catch (e) { return await route.fulfill({response: r}); } await json(route, f(o)); } catch (e) { /* the page closed */ } };
  await ctx.route('**/api/m/efr32radio/x/around', (route) => json(route, AROUND));
  if (!ti) return;
  await ctx.route('**/api/modules', (route) => via(route, (o) => { for (const m of o.modules || []) if (m.id === 'efr32radio') m.name = 'CC2652P radio'; return o; }));
  await ctx.route(/\/api\/m\/efr32radio$/, (route) => route.request().method() !== 'GET' ? route.continue() : via(route, (o) => { if (o.module) o.module.name = 'CC2652P radio'; return o; }));
  await ctx.route('**/api/m/efr32radio/x/status', (route) => via(route, (o) => { o.chip = 'cc2652p'; delete o.bootloader; return o; }));
  await ctx.route('**/api/m/efr32radio/x/fw', (route) => via(route, tiFw));
  await ctx.route('**/api/m/efr32radio/x/mode', (route) => via(route, tiMode));
  await ctx.route('**/api/m/efr32radio/x/router', (route) => via(route, (o) => { if (o.network && o.network.stack) o.network.stack = 'Z-Stack 3.x.0 20250403 + ZIGMon CLI'; return o; }));
}

// the page's shape: its visible cards in order, each one's title, rows, section heads and buttons - the chip's words made one
function shape() {
  const vis = (e) => !!e && (e.checkVisibility ? e.checkVisibility() : e.getClientRects().length > 0);
  const norm = (t) => String(t || '').replace(/\s+/g, ' ').trim()
    .replace(/EFR32MG26|CC2652P|EFR32/g, 'CHIP').replace(/\.hex or \.bin|\.gbl|\.hex/g, 'IMG').replace(/Z-Stack ZNP|EmberZNet NCP/g, 'STACK-NCP')
    .replace(/Z-Stack|EmberZNet/g, 'STACK');
  const cards = [];
  for (const c of document.querySelectorAll('#view .card')) {
    if (!vis(c)) continue;
    const h2 = c.querySelector('h2');
    cards.push({
      cls: Array.from(c.classList).filter((x) => /^efr-|^fw-/.test(x)).sort().join('.'),
      title: norm(h2 && vis(h2) ? (h2.firstChild && h2.childNodes.length ? Array.from(h2.childNodes).filter((n) => n.nodeType === 3 || (n.tagName !== 'SPAN')).map((n) => n.textContent).join('') : h2.innerText) : ''),
      rows: Array.from(c.querySelectorAll('dl.kv > dt')).filter(vis).map((x) => norm(x.textContent)),
      subs: Array.from(c.querySelectorAll('.sub-h')).filter(vis).map((x) => norm(x.textContent).replace(/ · .*$/, '')),
      // an image list's rows are the images each chip has: their buttons are compared as "one per row"
      buttons: Array.from(c.querySelectorAll('button')).filter((x) => vis(x) && !x.closest('.fw-item')).map((x) => norm(x.innerText)).filter((x) => x),
      items: Array.from(c.querySelectorAll('.fw-item')).filter(vis).map((x) => !!Array.from(x.querySelectorAll('button')).find(vis)),
    });
  }
  const sections = Array.from(document.querySelectorAll('#view .section, #view .sec-h')).filter(vis).map((x) => norm(x.innerText.replace(/\.HEX|\.GBL/g, (m) => m.toLowerCase())));
  return {cards, sections};
}

async function page(b, scenarioPort, ti, name, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
  await routes(ctx, ti);
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.setDefaultTimeout(20000);
  await p.goto('http://127.0.0.1:' + scenarioPort + '/#/m/efr32radio');
  await p.waitForSelector('.efr-mode .efr-tile', {timeout: 20000});
  await p.waitForTimeout(2500);
  const s = await p.evaluate(shape);
  const text = await p.evaluate(() => document.querySelector('#view').innerText);
  await p.screenshot({path: cfg.shots + '/' + name + (ti ? '-cc2652p' : '-efr32') + '.png', fullPage: true});
  await ctx.close();
  return {s, text, errors};
}

(async () => {
  const b = await chromium.launch();
  for (const [scen, port] of cfg.scenarios) {
    const W = scen + ': ';
    try {
      const efr = await page(b, port, false, scen, [1440, 1400]);
      const ti = await page(b, port, true, scen, [1440, 1400]);
      ok(!efr.errors.length && !ti.errors.length, W + 'page errors: ' + efr.errors.concat(ti.errors).join(' | '));
      // the same cards, in the same order, with the same rows, heads and buttons
      const allow = (c) => !(c.cls === 'efr-status' );   // (ZIGMon radio's status card: "Bootloader version" is the Gecko's own)
      const ec = efr.s.cards, tc = ti.s.cards;
      ok(JSON.stringify(ec.map((c) => c.cls + '|' + c.title)) === JSON.stringify(tc.map((c) => c.cls + '|' + c.title)),
         W + 'the cards differ:\n EFR32   ' + ec.map((c) => c.title || c.cls).join(' / ') + '\n CC2652P ' + tc.map((c) => c.title || c.cls).join(' / '));
      for (let i = 0; i < Math.min(ec.length, tc.length); i++) {
        const e = ec[i], t = tc[i];
        if (e.cls !== t.cls) continue;
        ok(JSON.stringify(e.rows) === JSON.stringify(t.rows), W + (e.title || e.cls) + ': rows ' + JSON.stringify(e.rows) + ' vs ' + JSON.stringify(t.rows));
        ok(JSON.stringify(e.subs) === JSON.stringify(t.subs), W + (e.title || e.cls) + ': heads ' + JSON.stringify(e.subs) + ' vs ' + JSON.stringify(t.subs));
        if (allow(e)) ok(JSON.stringify(e.buttons) === JSON.stringify(t.buttons), W + (e.title || e.cls) + ': buttons ' + JSON.stringify(e.buttons) + ' vs ' + JSON.stringify(t.buttons));
        ok(e.items.every((x) => x) === t.items.every((x) => x) && (!e.items.length) === (!t.items.length), W + (e.title || e.cls) + ': image rows ' + e.items.length + ' vs ' + t.items.length);
      }
      ok(JSON.stringify(efr.s.sections) === JSON.stringify(ti.s.sections), W + 'sections ' + JSON.stringify(efr.s.sections) + ' vs ' + JSON.stringify(ti.s.sections));
      ok(/Images from ZIGMon/i.test(ti.text), W + 'the CC2652P has Images from ZIGMon');
      // the map: in the router's and the coordinator's mode, on both chips; never in the others
      const mapped = scen === 'efr32-router' || scen === 'efr32-ncp';
      for (const [nm, x] of [['EFR32', efr], ['CC2652P', ti]]) {
        const has = x.s.cards.some((c) => c.title === 'Around it');
        ok(has === mapped, W + nm + ': the Around it map ' + (mapped ? 'missing' : 'shown'));
        if (scen === 'efr32-ncp') ok(/This coordinator/.test(x.text) && /PIR-Test/.test(x.text) && /Router-Hall/.test(x.text) && /3 of 3 named by ZIGMon/.test(x.text), W + nm + ': the coordinator\'s map from ZIGMon');
      }
      if (scen === 'efr32-router') {
        ok(/Router console/.test(ti.text) && /Reset the CHIP first|Reset the CC2652P first/.test(ti.text) && /Children and neighbors/.test(ti.text), W + 'the CC2652P router\'s cards');
        ok(/Runs · its console answers/i.test(ti.text), W + 'the CC2652P router answers on its console');
        ok(!/EFR32|EmberZNet|Gecko/.test(ti.text.replace(/Settings of other modes[\s\S]*$/, '')), W + 'the EFR32\'s words on the CC2652P page');
      }
      out.said.push(W + ec.length + ' cards on each');
    } catch (e) {
      ok(false, W + 'stopped: ' + String(e).slice(0, 400));
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
