// The page half of test/esp32_qsearch_ui.py: the one search box (qsAttach) on the gateway's own pages, against the
// web mock - the Wi-Fi sniffer's tables (access points, clients, channels), the Bluetooth sniffer's devices, the
// "Add from heard devices" picker and the AC unit's brand filter: the funnel and Ctrl+Space open the suggestions, a
// column's values with their counts after "field:", Tab / Enter take one, Esc closes, and a OR b, -word and field:value
// change the rows; a plain word finds what it found before; a phone's width (420 px).
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const base = (state) => 'http://127.0.0.1:' + cfg.ports[state];

// a row: the text of its first two cells (unique: an address is among them, the rest changes by the tick); first(): the first
const tableRows = () => Array.from(document.querySelectorAll('#view .ws-table tbody tr.ws-row')).map((tr) => Array.from(tr.querySelectorAll('td .v')).map((x) => x.textContent).slice(0, 2).join('|'));
const first = (row) => row.split('|')[0];
const pop = () => {
  const p = document.querySelector('.qs-pop');
  if (!p || p.hidden) return null;
  const r = p.getBoundingClientRect();
  return {head: (p.querySelector('.qs-head') || {}).textContent || '', foot: (p.querySelector('.qs-foot') || {}).textContent || '',
    rows: Array.from(p.querySelectorAll('.qs-row')).map((x) => ({k: (x.querySelector('.qs-k') || {}).textContent || '',
      v: (x.querySelector('.qs-val') || {}).textContent || '', n: (x.querySelector('.qs-n') || {}).textContent || '',
      l: (x.querySelector('.qs-l') || {}).textContent || '', on: x.classList.contains('on')})),
    left: r.left, right: r.right, width: r.width, vw: innerWidth};
};
const FOOT = 'field:a,b any of them·-field:value not·* anything·(a OR b) either·↑↓ and Tab or Enter take one·Esc closes·Ctrl+Space opens it';

async function typeIn(p, sel, text) {
  await p.fill(sel, '');
  await p.focus(sel);
  await p.keyboard.type(text, {delay: 5});
  await wait(250);
}
async function setBox(p, sel, text) {
  await p.fill(sel, text);
  await wait(250);
}
// the box: the funnel and the x in it, the funnel opens and closes, Ctrl+Space opens, Esc closes
async function boxBasics(p, sel, W, fieldsWanted) {
  const shape = await p.evaluate((s) => {
    const i = document.querySelector(s);
    const w = i && i.closest('.qs');
    return w ? {f: !!w.querySelector('.qs-btns .qs-f svg'), x: !!w.querySelector('.qs-btns .qs-x'), xHidden: w.querySelector('.qs-x').hidden} : null;
  }, sel);
  ok(shape && shape.f && shape.x && shape.xHidden, W + 'the box is the one search box (funnel, x hidden while empty): ' + JSON.stringify(shape));
  if (!shape) return;
  await p.click(sel);
  await p.evaluate((s) => document.querySelector(s).closest('.qs').querySelector('.qs-f').click(), sel);
  await wait(200);
  let pp = await p.evaluate(pop);
  ok(pp && /The columns of this list/i.test(pp.head), W + 'the funnel opens the suggestions: ' + JSON.stringify(pp && pp.head));
  const keys = pp ? pp.rows.map((r) => r.k) : [];
  ok(fieldsWanted.every((k) => keys.includes(k + ':')), W + 'the fields ' + fieldsWanted.join(' ') + ' offered: ' + keys.join(' '));
  ok(pp && pp.foot.replace(/\s+/g, ' ') === FOOT.replace(/\s+/g, ' '), W + 'the footer as ZIGMon\'s: ' + JSON.stringify(pp && pp.foot));
  ok(pp && pp.rows.length && pp.rows[0].on, W + 'the first one picked');
  await p.evaluate((s) => document.querySelector(s).closest('.qs').querySelector('.qs-f').click(), sel);
  await wait(150);
  ok(!(await p.evaluate(pop)), W + 'the funnel again closes them');
  await p.focus(sel);
  await p.keyboard.press('Control+Space');
  await wait(200);
  pp = await p.evaluate(pop);
  ok(pp && /The columns of this list/i.test(pp.head), W + 'Ctrl+Space opens them');
  await p.keyboard.press('Escape');
  await wait(150);
  ok(!(await p.evaluate(pop)), W + 'Esc closes them');
  const sheetOpen = await p.evaluate(() => !document.querySelector('#sheet').hidden);
  return sheetOpen;
}
// field: and its values, most first, with their counts; Tab takes the first
async function values(p, sel, W, field, wantVal) {
  await typeIn(p, sel, field + ':');
  let pp = await p.evaluate(pop);
  ok(pp && pp.head.indexOf(field + ':') >= 0, W + field + ': the values of the column: ' + JSON.stringify(pp && pp.head));
  const vals = pp ? pp.rows.filter((r) => r.v) : [];
  ok(vals.length > 0 && vals.every((r) => /^\d+$/.test(r.n)), W + field + ': values with counts: ' + JSON.stringify(vals.slice(0, 5)));
  const ns = vals.map((r) => +r.n);
  ok(ns.every((n, i) => !i || ns[i - 1] >= n), W + field + ': most first: ' + ns.join(','));
  if (wantVal) ok(vals.some((r) => r.v === wantVal), W + field + ': ' + wantVal + ' among them: ' + vals.map((r) => r.v + '=' + r.n).join(' '));
  return vals;
}

async function sniffer(b) {
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, colorScheme: 'dark', deviceScaleFactor: 2});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const SEL = '#view .ws-bar input.ws-filter';
  try {
    // ---- access points
    await p.goto(base('sniffer') + '/#/m/wifisniff/aps');
    await p.waitForSelector('#view .ws-table tbody tr.ws-row', {timeout: 15000});
    await wait(2500);
    let W = 'Wi-Fi sniffer, access points: ';
    const all = await p.evaluate(tableRows);
    ok(all.length >= 4, W + 'rows to search: ' + all.length);
    await boxBasics(p, SEL, W, ['ssid', 'bssid', 'ch', 'rssi', 'sec', 'tag']);
    const sec = await values(p, SEL, W, 'sec');
    // Enter takes the first value: the rows are those of that security
    await p.keyboard.press('Enter');
    await wait(300);
    let v = await p.inputValue(SEL);
    ok(sec.length && v === 'sec:' + (/[\s,]/.test(sec[0].v) ? '"' + sec[0].v + '"' : sec[0].v) + ' ', W + 'Enter takes the first value: ' + JSON.stringify(v));
    ok(!(await p.evaluate(pop)), W + 'and closes the suggestions');
    let r = await p.evaluate(tableRows);
    // (a value is looked for as a piece of the column: WPA2 is in WPA2/WPA3 too)
    ok(sec.length && r.length >= +sec[0].n && r.length < all.length, W + 'sec: at least as many rows as its count: ' + r.length + ' vs ' + (sec[0] && sec[0].n));
    // a plain word, as before; OR; a minus
    const one = all[0], two = all[1];
    const w1 = first(one).split(/\s+/)[0], w2 = first(all.find((x) => first(x).toLowerCase().indexOf(w1.toLowerCase()) < 0)).split(/\s+/)[0];
    await setBox(p, SEL, w1);
    const r1 = await p.evaluate(tableRows);
    ok(r1.includes(one) && r1.length < all.length, W + 'a plain word: ' + w1 + ' -> ' + r1.join(' | '));
    await setBox(p, SEL, w2);
    const r2 = await p.evaluate(tableRows);
    await setBox(p, SEL, w1 + ' OR ' + w2);
    r = await p.evaluate(tableRows);
    const union = new Set(r1.concat(r2));
    ok(r.length === union.size && r.length > r1.length, W + 'a OR b: ' + r.length + ' rows (' + r1.length + ' + ' + r2.length + ')');
    await setBox(p, SEL, '-' + w1);
    r = await p.evaluate(tableRows);
    ok(r.length === all.length - r1.length && !r.includes(one), W + '-word: ' + r.length + ' of ' + all.length);
    await setBox(p, SEL, '-sec:' + sec[0].v.split(/\s/)[0]);
    r = await p.evaluate(tableRows);
    ok(r.length < all.length && r.length <= all.length - +sec[0].n, W + '-field:value: ' + r.length);
    const count = await p.evaluate(() => document.querySelector('#view .ws-count').textContent);
    ok(count === r.length + ' of ' + all.length, W + 'the count says it: ' + count);
    // the x clears it
    await p.evaluate(() => document.querySelector('#view .ws-bar .qs-x').click());
    await wait(250);
    ok((await p.inputValue(SEL)) === '' && (await p.evaluate(tableRows)).length === all.length, W + 'the x clears the search');
    // the box drawn again by the 2 s tick keeps what is typed and the suggestions stay put
    await typeIn(p, SEL, 'ch:');
    await wait(2600);
    const still = await p.evaluate(pop);
    ok(still && still.rows.some((x) => x.v) && (await p.inputValue(SEL)) === 'ch:', W + 'a tick later the suggestions are still there: ' + JSON.stringify(still && still.head));
    await p.screenshot({path: cfg.shots + '/gw-qsearch-sniffer-aps.png'});
    await p.keyboard.press('Escape');

    // ---- clients
    await p.goto(base('sniffer') + '/#/m/wifisniff/clients');
    await p.waitForSelector('#view .ws-table tbody tr.ws-row', {timeout: 15000});
    await wait(2500);
    W = 'Wi-Fi sniffer, clients: ';
    const call = await p.evaluate(tableRows);
    await boxBasics(p, SEL, W, ['mac', 'net', 'rssi', 'probes', 'tag']);
    const nets = await values(p, SEL, W, 'net');
    await p.keyboard.press('Tab');
    await wait(300);
    r = await p.evaluate(tableRows);
    ok(nets.length && r.length >= +nets[0].n && r.length < call.length, W + 'Tab takes the commonest network: ' + r.length + ' rows');
    // the label's word is a name for the field too
    await setBox(p, SEL, 'network:' + JSON.stringify(nets[0].v));
    ok((await p.evaluate(tableRows)).length === r.length, W + 'network: is net:');
    await setBox(p, SEL, '');

    // ---- channels
    await p.goto(base('sniffer') + '/#/m/wifisniff/channels');
    await p.waitForSelector('#view .ws-table tbody tr.ws-row', {timeout: 15000});
    await wait(2500);
    W = 'Wi-Fi sniffer, channels: ';
    await boxBasics(p, SEL, W, ['ch', 'util', 'aps']);
    const chs = await p.evaluate(tableRows);
    await setBox(p, SEL, 'ch:' + first(chs[0]) + ' OR ch:' + first(chs[1]));
    r = await p.evaluate(tableRows);
    ok(r.length >= 2 && r.map(first).includes(first(chs[0])) && r.map(first).includes(first(chs[1])), W + 'ch:a OR ch:b: ' + r.join(','));

    // ---- the picker (settings)
    await p.goto(base('sniffer') + '/#/m/wifisniff/settings');
    await p.waitForSelector('[data-ws-pick]', {timeout: 15000});
    await wait(300);
    await p.click('[data-ws-pick]');
    await p.waitForSelector('#sheet .ws-pick .ws-pick-row', {timeout: 8000});
    W = 'the heard-devices picker: ';
    const PSEL = '#sheet .ws-pick-bar input';
    const pick = () => Array.from(document.querySelectorAll('#sheet .ws-pick .ws-pick-row')).map((x) => x.dataset.mac);
    const pall = await p.evaluate(pick);
    const sheetStill = await boxBasics(p, PSEL, W, ['mac', 'vendor', 'ssid', 'probes', 'addr']);
    ok(sheetStill, W + 'Esc closes the suggestions, not the sheet');
    const kinds = await values(p, PSEL, W, 'addr', 'stable');
    await setBox(p, PSEL, 'addr:random');
    let pr = await p.evaluate(pick);
    ok(pr.length && pr.every((m) => /^.[26AE]/i.test(m)), W + 'addr:random: ' + pr.join(' '));
    await setBox(p, PSEL, '-addr:random');
    const stable = await p.evaluate(pick);
    ok(stable.length + pr.length === pall.length && stable.every((m) => !/^.[26AE]/i.test(m)), W + '-addr:random: ' + stable.length);
    await setBox(p, PSEL, 'brother');
    const bro = await p.evaluate(pick);
    ok(bro.includes('00:00:5E:00:53:21') && bro.length < pall.length, W + 'a plain word as before: ' + bro.join(' '));
    await setBox(p, PSEL, 'brother OR addr:random');
    ok((await p.evaluate(pick)).length === bro.length + pr.length, W + 'a OR b');
    ok(kinds.length === 2, W + 'stable and random counted: ' + JSON.stringify(kinds));
    await p.keyboard.press('Escape');
    ok(errors.length === 0, 'sniffer: no page error: ' + errors.join(' | '));
  } catch (e) {
    ok(false, 'sniffer: ' + String(e.stack || e).slice(0, 600));
  }
  await ctx.close();
}

async function blesniff(b, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const W = 'Bluetooth sniffer (' + vw[2] + '): ';
  const SEL = '#view .ws-bar input.ws-filter';
  try {
    await p.goto(base('blesniff') + '/#/m/blesniff/devices');
    await p.waitForSelector('#view .ws-table tbody tr.ws-row', {timeout: 15000});
    await wait(2600);
    const all = await p.evaluate(tableRows);
    await boxBasics(p, SEL, W, ['name', 'mac', 'kind', 'rssi', 'svc', 'tag']);
    const kinds = await values(p, SEL, W, 'kind');
    const pp = await p.evaluate(pop);
    ok(pp && pp.left >= 0 && pp.right <= pp.vw + 0.5, W + 'the suggestions fit the window: ' + JSON.stringify(pp && [pp.left, pp.right, pp.vw]));
    ok(!(await p.evaluate(() => document.documentElement.scrollWidth > innerWidth + 1)), W + 'nothing wider than the window');
    await p.screenshot({path: cfg.shots + '/gw-qsearch-blesniff-' + vw[2] + '.png'});
    await setBox(p, SEL, 'kind:' + JSON.stringify(kinds[0].v));
    let r = await p.evaluate(tableRows);
    ok(r.length === +kinds[0].n, W + 'kind:' + kinds[0].v + ' = its count: ' + r.length);
    await setBox(p, SEL, '-kind:' + JSON.stringify(kinds[0].v));
    ok((await p.evaluate(tableRows)).length === all.length - r.length, W + '-kind:');
    await setBox(p, SEL, 'tag:yours');
    const yours = await p.evaluate(tableRows);
    ok(yours.length > 0 && yours.length < all.length, W + 'tag:yours: ' + yours.length);
    await setBox(p, SEL, 'tag:yours OR kind:' + JSON.stringify(kinds[0].v));
    r = await p.evaluate(tableRows);
    ok(r.length >= Math.max(yours.length, +kinds[0].n) && r.length <= yours.length + +kinds[0].n, W + 'a OR b: ' + r.length);
    ok(errors.length === 0, W + 'no page error: ' + errors.join(' | '));
  } catch (e) {
    ok(false, W + String(e.stack || e).slice(0, 600));
  }
  await ctx.close();
}

async function ir(b) {
  const ctx = await b.newContext({viewport: {width: 1280, height: 900}, colorScheme: 'dark', deviceScaleFactor: 2});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const W = 'the AC unit\'s brands: ';
  const SEL = '#sheet input[aria-label="Filter the brands"]';
  try {
    await p.goto(base('irrf') + '/#/m/ir');
    await p.waitForFunction(() => Array.from(document.querySelectorAll('#view button')).some((x) => x.textContent.trim() === 'Add AC unit'), null, {timeout: 15000});
    await p.evaluate(() => Array.from(document.querySelectorAll('#view button')).find((x) => x.textContent.trim() === 'Add AC unit').click());
    await p.waitForSelector(SEL, {timeout: 8000});
    await wait(600);
    const opts = () => Array.from(document.querySelectorAll('#sheet select[aria-label="Brand / protocol"] option')).map((o) => o.value).filter(Boolean);
    const all = await p.evaluate(opts);
    ok(all.length > 20, W + 'the brands: ' + all.length);
    await boxBasics(p, SEL, W, ['brand']);
    await values(p, SEL, W, 'brand', 'GREE');
    await p.keyboard.press('Escape');
    // as before: letters and digits only, the underscores left out
    await setBox(p, SEL, 'daikin');
    const dk = await p.evaluate(opts);
    ok(dk.length > 3 && dk.every((x) => /^DAIKIN/.test(x)), W + 'daikin: ' + dk.join(' '));
    await setBox(p, SEL, 'haier ac');
    const ha = await p.evaluate(opts);
    ok(ha.length && ha.every((x) => /^HAIER_AC/.test(x)), W + '"haier ac" as HAIERAC, as before: ' + ha.join(' '));
    await setBox(p, SEL, 'gree OR midea');
    ok(JSON.stringify(await p.evaluate(opts)) === JSON.stringify(all.filter((x) => /GREE|MIDEA/.test(x))), W + 'gree OR midea');
    await setBox(p, SEL, 'daikin -daikin2');
    const nd = await p.evaluate(opts);
    ok(nd.length === dk.length - dk.filter((x) => /DAIKIN2/.test(x)).length && !nd.some((x) => /DAIKIN2/.test(x)), W + 'daikin -daikin2: ' + nd.join(' '));
    ok(errors.length === 0, W + 'no page error: ' + errors.join(' | '));
  } catch (e) {
    ok(false, W + String(e.stack || e).slice(0, 600));
  }
  await ctx.close();
}

(async () => {
  const b = await chromium.launch();
  try {
    await sniffer(b);
    await blesniff(b, [1440, 1000, 'desktop']);
    await blesniff(b, [420, 860, 'phone']);
    await ir(b);
  } catch (e) {
    ok(false, 'run: ' + String(e.stack || e).slice(0, 600));
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
