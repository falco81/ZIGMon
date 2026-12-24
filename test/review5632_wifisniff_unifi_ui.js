// The page half of test/review5632_wifisniff_unifi_ui.py: the Wi-Fi sniffer's lines for "your network from ZIGMon
// (UniFi)" (esp32/PROTOCOL.md 18.5) on the gateway's own page - the Security tab and Settings, the access points marked
// tagged "Yours" (UniFi <AP> below; 23.8: a Shelly's soft AP and a client ZIGMon has), "Trusted" ones, an alert cleared because its access point turned out to be yours - and nothing of it without.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const base = (state) => 'http://127.0.0.1:' + cfg.ports[state];

const ownBox = () => {
  const e = document.querySelector('#view .ws-own');
  return e ? {shown: !e.hidden && e.offsetParent !== null, text: e.textContent, none: e.classList.contains('none')} : null;
};
const apRows = () => Array.from(document.querySelectorAll('#view tr.ws-row')).map((r) => ({
  text: r.textContent, sub: (r.querySelector('td .s') || {}).textContent || '',
  tags: Array.from(r.querySelectorAll('td .own-tag')).map((t) => t.className.replace('own-tag ', '') + ':' + t.textContent + (t.querySelector('svg') ? '+icon' : '')) }));
const alerts = () => Array.from(document.querySelectorAll('#view .ws-alert')).map((a) => ({
  text: (a.querySelector('.t') || {}).textContent || '', cleared: a.classList.contains('cleared'),
  note: (a.querySelector('.ws-cleared') || {}).textContent || '', noteShown: !!(a.querySelector('.ws-cleared') && !a.querySelector('.ws-cleared').hidden) }));
const wide = () => document.documentElement.scrollWidth > innerWidth + 1;

async function tab(p, state, t) {
  await p.goto(base(state) + '/#/m/wifisniff/' + t);
  await p.waitForSelector('#view .ws-card', {timeout: 15000});
  await wait(2600);   // the 2 s tick has the status and the tab's list
}

async function run(b, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: vw[3] || 'dark'});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const W = vw[2] + ': ';
  try {
    // the Security tab: the line, the alert cleared, the real twins not
    await tab(p, 'sniffer-unifi', 'security');
    const ob = await p.evaluate(ownBox);
    ok(ob && ob.shown, W + 'the Security tab shows the line: ' + JSON.stringify(ob));
    ok(ob && /^Your network from ZIGMon \(UniFi\): 2 SSIDs, 2 access points, updated 4 min ago\./.test(ob.text), W + 'its words: ' + (ob && ob.text));
    ok(ob && /4 of their access points heard here/.test(ob.text) && /2\.4 GHz channels in use: 1, 6, 11/.test(ob.text) && /1 earlier alert about them cleared/.test(ob.text),
      W + 'its details: ' + (ob && ob.text));
    const help = await p.evaluate(() => (document.querySelector('#view .ws-card .help:not(.ws-own)') || {}).textContent || '');
    ok(/the SSIDs from ZIGMon \(UniFi\)/.test(help), W + 'the learn line says where your networks come from: ' + help);
    const al = await p.evaluate(alerts);
    const cl = al.filter((a) => a.cleared);
    ok(cl.length === 1 && /06:00:5E:10:20:32/.test(cl[0].text) && cl[0].noteShown && /Your access point Attic AP \(from ZIGMon, UniFi\): cleared automatically/.test(cl[0].note),
      W + 'the evil-twin alert of an access point of yours: cleared, with the note: ' + JSON.stringify(cl));
    const twins = al.filter((a) => /02:5E:AD:0B:EE:F/.test(a.text));
    ok(twins.length === 2 && twins.every((a) => !a.cleared && !a.noteShown), W + 'the real twins still alert: ' + JSON.stringify(twins));
    ok(!await p.evaluate(wide), W + 'Security: nothing wider than the window');
    await p.screenshot({path: cfg.shots + '/security-' + vw[2] + '.png', fullPage: true});
    // the access points: a "Yours" tag (a pill with an icon), the UniFi AP's name below
    await tab(p, 'sniffer-unifi', 'aps');
    const rows = await p.evaluate(apRows);
    const mine = rows.filter((r) => /^UniFi /.test(r.sub));
    ok(mine.length === 4 && mine.every((r) => JSON.stringify(r.tags) === '["yours:Yours+icon"]'), W + 'four access points tagged Yours: ' + JSON.stringify(rows.map((r) => [r.tags, r.sub])));
    ok(rows.every((r) => !/yours/.test(r.sub)), W + 'no "yours" words left in the lines: ' + JSON.stringify(rows.map((r) => r.sub)));
    ok(rows.some((r) => /06:00:5E:10:20:32/.test(r.text) && /^UniFi Attic AP/.test(r.sub)), W + 'with the UniFi AP\'s name');
    ok(rows.filter((r) => /^UniFi Hall AP/.test(r.sub)).length === 2, W + 'both radios of the Hall AP');
    ok(rows.filter((r) => /02:5E:AD:0B:EE:F/.test(r.text)).every((r) => !r.tags.length && /not trusted/.test(r.sub)), W + 'the twins are not yours');
    // (23.8) a Shelly's setup access point ZIGMon has (its soft AP): Yours, ZIGMon's name for it
    const sp = rows.find((r) => /Smart plug setup/.test(r.text));
    ok(sp && JSON.stringify(sp.tags) === '["yours:Yours+icon"]' && /^in ZIGMon: Garage relay/.test(sp.sub), W + 'a Shelly\'s soft AP ZIGMon has: ' + JSON.stringify(sp));
    const tg = await p.evaluate(() => { const t = document.querySelector('#view .own-tag.yours'); const c = getComputedStyle(t); return {color: c.color, title: t.title}; });
    ok(tg.color === 'rgb(86, 211, 100)' && /ZIGMon \(UniFi\)/.test(tg.title), W + 'the tag: green, its title says where from: ' + JSON.stringify(tg));
    if (vw[2] === 'desktop') {
      await p.evaluate(() => { const r = Array.from(document.querySelectorAll('#view tr.ws-row')).find((x) => /06:00:5E:10:20:32/.test(x.textContent)); if (r) r.click(); });
      await wait(300);
      const det = await p.evaluate(() => (document.querySelector('#view tr.ws-detail') || {}).textContent || '');
      ok(/Yoursby your network from ZIGMon \(UniFi\): access point Attic AP/.test(det) && /your access point/.test(det), W + 'the detail says so: ' + det.slice(0, 400));
      ok(!/Trust this access point|Do not trust/.test(det), W + 'no trust button for one of yours');
    }
    ok(!await p.evaluate(wide), W + 'Access points: nothing wider than the window');
    await p.screenshot({path: cfg.shots + '/aps-' + vw[2] + '.png', fullPage: true});
    // (23.8) the clients: a Shelly ZIGMon has
    await tab(p, 'sniffer-unifi', 'clients');
    const cl2 = await p.evaluate(apRows);
    const shc = cl2.find((r) => /00:00:5E:00:53:43/.test(r.text));
    ok(shc && JSON.stringify(shc.tags) === '["yours:Yours+icon"]' && /^in ZIGMon: Kitchen plug · Espressif/.test(shc.sub), W + 'a client ZIGMon has: ' + JSON.stringify(shc));
    ok(cl2.filter((r) => r.tags.length).length === 1, W + 'only that one tagged: ' + JSON.stringify(cl2.filter((r) => r.tags.length).map((r) => r.text.slice(0, 20))));
    ok(!await p.evaluate(wide), W + 'Clients: nothing wider than the window');
    await p.screenshot({path: cfg.shots + '/clients-' + vw[2] + '.png', fullPage: true});
    // Settings: the same line on top
    await tab(p, 'sniffer-unifi', 'settings');
    const os = await p.evaluate(ownBox);
    ok(os && os.shown && /^Your network from ZIGMon \(UniFi\): 2 SSIDs, 2 access points, updated/.test(os.text), W + 'Settings shows the line: ' + JSON.stringify(os));
    ok(!await p.evaluate(wide), W + 'Settings: nothing wider than the window');
    await p.screenshot({path: cfg.shots + '/settings-' + vw[2] + '.png', fullPage: true});
    // (1.5.6) one choice instead of Fill in / Follow / Ask: where your networks come from
    const src = () => {
      const seg = document.querySelector('#view .ws-ownseg');
      const f = (k) => document.querySelector('#view [data-key="' + k + '"]');
      const btns = Array.from(document.querySelectorAll('#view .ws-owntools button')).map((b) => b.textContent.trim());
      return seg ? {on: (seg.querySelector('button.on') || {}).textContent || '', btns,
        ro: !!(f('watch_ssids') && f('watch_ssids').readOnly && f('trusted_bssids').readOnly),
        ssids: f('watch_ssids') ? f('watch_ssids').value : null, help: (document.querySelector('#view .ws-ownhelp') || {}).textContent || ''} : null;
    };
    let sr = await p.evaluate(src);
    ok(sr && sr.on === 'From ZIGMon (UniFi)' && sr.ro && sr.ssids === '' && /stay current by themselves/.test(sr.help),
      W + 'Settings: from ZIGMon by default, the fields greyed: ' + JSON.stringify(sr));
    ok(sr && sr.btns.join('|') === 'From ZIGMon (UniFi)|My own list|Refresh now', W + 'Settings: the choice and Refresh now, nothing else: ' + JSON.stringify(sr && sr.btns));
    await p.click('#view .ws-ownseg button[data-v="own"]');
    await wait(300);
    sr = await p.evaluate(src);
    ok(sr && sr.on === 'My own list' && !sr.ro && sr.ssids && sr.ssids.length > 0 && /stays as typed/.test(sr.help),
      W + 'My own list: filled in from ZIGMon to edit: ' + JSON.stringify(sr));
    await p.click('#view .ws-ownseg button[data-v="zigmon"]');
    await wait(1500);
    sr = await p.evaluate(src);
    ok(sr && sr.on === 'From ZIGMon (UniFi)' && sr.ro && sr.ssids === '', W + 'back to ZIGMon: emptied and greyed: ' + JSON.stringify(sr));
    // without it: no line, nothing marked, nothing cleared
    await tab(p, 'sniffer-alerts', 'security');
    // (1.3.4) without it: a grey line saying nothing came and where it is switched on (in ZIGMon)
    const where = /not received.*Settings → Devices → ESP32 gateways → “Tell the gateways’ Wi-Fi sniffers my UniFi network”/;
    const no = await p.evaluate(ownBox);
    ok(no && no.shown && no.none && where.test(no.text), W + 'without ZIGMon\'s description: the line says where to switch it on: ' + JSON.stringify(no));
    await p.screenshot({path: cfg.shots + '/none-' + vw[2] + '.png', fullPage: true});
    ok((await p.evaluate(alerts)).every((a) => !a.cleared), W + 'without it: nothing cleared');
    await tab(p, 'sniffer-alerts', 'aps');
    const noRows = await p.evaluate(apRows);
    ok(noRows.every((r) => !/yours/i.test(r.sub) && !r.tags.some((t) => /^yours/.test(t))), W + 'without it: nothing marked as yours');
    // a trusted access point of yours (not from UniFi): its own "Trusted" tag, violet
    const tr = noRows.filter((r) => r.tags.length);
    ok(tr.length === 2 && tr.every((r) => JSON.stringify(r.tags) === '["trusted:Trusted+icon"]' && /Home Wi-Fi/.test(r.text) && !/trusted/.test(r.sub)), W + 'without it: the trusted ones tagged Trusted: ' + JSON.stringify(tr.map((r) => [r.tags, r.sub])));
    const tc = await p.evaluate(() => getComputedStyle(document.querySelector('#view .own-tag.trusted')).color);
    ok(tc === 'rgb(188, 140, 255)', W + 'the Trusted tag is violet: ' + tc);
    await tab(p, 'sniffer-alerts', 'settings');
    const ns = await p.evaluate(ownBox);
    ok(ns && ns.shown && ns.none && where.test(ns.text), W + 'without it: Settings says where to switch it on: ' + JSON.stringify(ns));
    ok(!await p.evaluate(wide), W + 'without it: nothing wider than the window');
  } catch (e) {
    ok(false, W + 'threw ' + String(e).slice(0, 300));
  }
  ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
  await ctx.close();
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone'], [1280, 900, 'light', 'light']]) await run(b, vw);
  await b.close();
  console.log(JSON.stringify(out));
})();
