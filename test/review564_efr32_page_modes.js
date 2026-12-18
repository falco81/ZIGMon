// The page half of test/review564_efr32_page_modes.py: the gateway's EFR32 radio page follows the chosen radio mode. For
// ZIGMon radio, the Zigbee router (its console answering, and silent), the Zigbee coordinator (a client, and nobody allowed)
// and the Thread RCP, at a desktop's width and a phone's: what is shown and what is hidden, the texts of the mode (never the
// "not ZIGMon radio" alarm in a chosen mode), the router's buttons, the settings grouped by mode; screenshots into cfg.shots.
// Prints one JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

// in the page: what is visible
function look() {
  // shown: rendered, not in a hidden card or a closed <details> (a checkbox counts by its label: the toggle draws it)
  const vis = (e) => { if (!e) return false; const t = e.closest('label.field') || e; return t.checkVisibility ? t.checkVisibility() : t.getClientRects().length > 0; };
  const q = (s) => document.querySelector(s);
  const txt = (s) => { const e = q(s); return vis(e) ? e.innerText : ''; };
  const keys = Array.from(document.querySelectorAll('.efr-set [data-key]')).filter(vis).map((e) => e.dataset.key);
  const folded = Array.from(document.querySelectorAll('.efr-set-other [data-key]')).map((e) => e.dataset.key);
  const view = q('#view');
  return {
    status: vis(q('.efr-status')), diag: vis(q('.efr-diag')), spec: vis(q('.efr-spec')), router: vis(q('.efr-router')),
    tables: vis(q('.efr-rt-tables')), console: vis(q('.efr-rt-console')), bridge: vis(q('.efr-bridge')),
    mode: txt('.efr-mode'), routerT: txt('.efr-router'), tablesT: txt('.efr-rt-tables'), bridgeT: txt('.efr-bridge'), fw: txt('.efr-fw'), area: txt('.efr-fw-area'),
    fwVer: txt('.efr-fw .fw-ver'), diagT: txt('.efr-diag'), all: view.innerText, keys, folded, other: vis(q('.efr-set-other')),
    setT: txt('.efr-set'), wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    addr: txt('.efr-bridge .efr-addr'), snip: txt('.efr-bridge .efr-snip'),
  };
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 1500, 'phone']]) {
    for (const [name, port] of Object.entries(cfg.ports)) {
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      p.setDefaultTimeout(20000);
      const W = vw[2] + ' ' + name + ': ';
      try {
        await p.goto('http://127.0.0.1:' + port + '/#/m/efr32radio');
        await p.waitForSelector('.efr-mode .efr-tile', {timeout: 20000});
        await p.waitForFunction(() => document.querySelector('.efr-set .card-foot'), null, {timeout: 20000});
        await p.waitForTimeout(1800);   // two polls: the mode's cards patched
        const t = await p.evaluate(look);
        ok(!t.wide, W + 'the page is wider than the screen');
        ok(!/It does not run ZIGMon radio|not ZIGMon's radio firmware|now: nothing answers|(?:Runs|Firmware)\s*nothing answers/.test(t.all) || name === 'zigmon',
           W + 'the "not ZIGMon radio" alarm in a chosen mode');
        if (name === 'zigmon') {
          ok(t.status && t.diag && t.spec, W + 'ZIGMon radio: its status, diagnostics and spectrum shown');
          ok(!t.router && !t.bridge && !t.console, W + 'ZIGMon radio: the router / bridge cards hidden');
          ok(t.keys.includes('ble_rx') && t.keys.includes('spectrum') && t.keys.includes('beacon') && t.keys.includes('tx_power'), W + 'its settings: ' + t.keys);
          ok(!t.keys.includes('bridge_allow') && t.folded.includes('bridge_allow') && t.folded.includes('thread_port'), W + 'the bridge\'s settings folded away: ' + t.folded);
          ok(/BLE receiver/.test(t.setT) && /Beacon/.test(t.setT) && /Settings of other modes/.test(t.setT), W + 'the groups: ' + t.setT.slice(0, 200));
        }
        if (name.startsWith('router')) {
          ok(!t.status && !t.diag && !t.spec && !t.bridge, W + 'the router: ZIGMon radio\'s cards, the spectrum and the bridge hidden');
          ok(t.router && t.tables && t.console, W + 'the router\'s cards shown');
          ok(/Firmware\s*Zigbee router \(EmberZNet\)/.test(t.mode), W + 'the header says what runs: ' + t.mode.slice(0, 300));
          ok(/Image\s*EmberZNet router 8\.0\.3\.0/.test(t.mode), W + 'the header names the image: ' + t.mode.slice(0, 300));
          ok(t.fwVer === 'EmberZNet router 8.0.3.0', W + 'the firmware card names the image: ' + t.fwVer);
          ok(/Installed the Zigbee router: 304 KB written/.test(t.fw), W + 'the install said as the mode\'s: ' + t.fw.slice(0, 300));
          // (1.3.1) the note on the mode card; the firmware laid out as the Firmware page: ZIGMon radio a Switch… away (Images
          // from ZIGMon), the installed pin Installed with Install again… (Images from GitHub), one check (no Check pinned images)
          ok(/ZIGMon radio's features are off in this mode/.test(t.mode) && /ZIGMon radio [\d.]+\s*Built in[\s\S]*Switch…/.test(t.area) && !/Type REPLACE/.test(t.area),
             W + 'a neutral note, ZIGMon radio a switch away, no REPLACE field: ' + t.area.slice(0, 400));
          ok(/Install again…/.test(t.area) && !/Check pinned images/.test(t.all) && /EmberZNet router 8\.0\.3\.0\s*Installed\s*Signed/.test(t.area), W + 'Install again and the pinned image');
          ok(!t.keys.includes('ble_rx') && !t.keys.includes('tx_power') && !t.keys.includes('bridge_allow'), W + 'no settings of other modes shown: ' + t.keys);
          ok(/Nothing to set here for the router/.test(t.setT) && t.folded.includes('ble_rx') && t.folded.includes('bridge_allow'), W + 'the others folded away');
        }
        if (name === 'router') {
          ok(/Joined/.test(t.routerT) && /0x4F21/.test(t.routerT) && /8C65A3FFFE0A1B2C/.test(t.routerT) && /0x1A62/.test(t.routerT) &&
             /15 \(2425 MHz\)/.test(t.routerT) && /EmberZNet 8\.0\.3\.0 GA build 413/.test(t.routerT), W + 'the router\'s network: ' + t.routerT.slice(0, 500));
          ok(/Children · 2 of 32/i.test(t.tablesT) && /00124B0012345600/.test(t.tablesT) && /Sleepy end device/.test(t.tablesT), W + 'the children: ' + t.tablesT.slice(0, 300));
          ok(/0xB1C4/.test(t.tablesT) && /LQI 212/.test(t.tablesT) && /Mac Rx Bcast/.test(t.tablesT), W + 'the neighbors and counters');
          ok(/runs · its console answers/i.test(t.mode), W + 'the mode\'s state: ' + t.mode.slice(0, 200));
          ok(/Router · running/.test(t.mode), W + 'the badge');
          // Identify: the router blinks; the result shown
          await p.click('.efr-router button:has-text("Identify")');
          await p.waitForFunction(() => /Identify:/.test((document.querySelector('.efr-router') || {}).innerText || ''), null, {timeout: 8000});
          ok(true, W + 'Identify answered');
          // the console: one line, its answer shown (not logged)
          await p.fill('input[aria-label="Console command"]', 'version');
          await p.click('.efr-rt-console button:has-text("Send")');
          await p.waitForFunction(() => /stack ver\. \[8\.0\.3\.0/.test((document.querySelector('.efr-rt-ans') || {}).textContent || ''), null, {timeout: 8000});
          ok(true, W + 'the console answered');
          // Leave: a typed confirm first
          await p.click('.efr-router button:has-text("Leave network")');
          await p.waitForSelector('#sheet:not([hidden]) input[aria-label="Type LEAVE"]');
          await p.waitForTimeout(250);
          if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/router-leave-' + vw[2] + '.png'});
          await p.click('#sheet button.danger');
          await p.waitForTimeout(300);
          ok(await p.evaluate(() => !document.querySelector('#sheet').hidden), W + 'Leave went on without LEAVE');
          await p.fill('#sheet input[aria-label="Type LEAVE"]', 'LEAVE');
          await p.click('#sheet button.danger');
          await p.waitForFunction(() => /Not joined/.test((document.querySelector('.efr-router') || {}).innerText || ''), null, {timeout: 8000});
          const t2 = await p.evaluate(look);
          const btns = await p.evaluate(() => Array.from(document.querySelectorAll('.efr-router button')).filter((x) => x.checkVisibility()).map((x) => x.textContent));
          ok(btns.some((x) => /Join a network/.test(x)) && !btns.some((x) => /Leave network/.test(x)), W + 'after leaving: Join offered, Leave hidden: ' + btns);
          await p.click('.efr-router button:has-text("Join a network")');
          await p.waitForFunction(() => /Joined/.test((document.querySelector('.efr-router .badge') || {}).textContent || ''), null, {timeout: 8000});
          ok(true, W + 'joined again');
          await p.reload();
          await p.waitForSelector('.efr-rt-tables .efr-rt-row', {timeout: 20000});
          await p.waitForTimeout(1500);
        }
        if (name === 'router_assumed') {
          ok(/Firmware\s*Zigbee router \(EmberZNet\), assumed/.test(t.mode), W + 'assumed: ' + t.mode.slice(0, 300));
          ok(/Console silent/.test(t.routerT) && /Its console does not answer/.test(t.routerT), W + 'the router card says its console is silent');
          ok(/Router · assumed/.test(t.mode), W + 'the badge');
          // the console silent: Send and the raw listen still work (the admin's diagnostics); Identify needs the console
          const dis = await p.evaluate(() => ({
            send: document.querySelector('.efr-rt-console button:has(+ *), .efr-rt-console .efr-addr-row button').disabled,
            listen: Array.from(document.querySelectorAll('.efr-rt-console button')).find((x) => /Raw UART listen/.test(x.textContent)).disabled,
            ident: Array.from(document.querySelectorAll('.efr-router button')).find((x) => /Identify/.test(x.textContent)).disabled }));
          ok(!dis.send && !dis.listen && dis.ident, W + 'silent: Send and the raw listen enabled, Identify not: ' + JSON.stringify(dis));
          await p.fill('input[aria-label="Console command"]', 'version');
          await p.click('.efr-rt-console button:has-text("Send")');
          await p.waitForFunction(() => /nothing heard in 4 s/.test((document.querySelector('.efr-rt-ans') || {}).textContent || ''), null, {timeout: 8000});
          ok(true, W + 'silent: the line sent, "nothing heard" shown');
          await p.click('.efr-rt-console button:has-text("Raw UART listen")');
          await p.waitForFunction(() => /00 F0 FF 80/.test((document.querySelector('.efr-rt-raw') || {}).textContent || ''), null, {timeout: 8000});
          ok(/4 bytes heard in 5 s after a reset/.test(await p.evaluate(() => document.querySelector('.efr-rt-console').innerText)), W + 'silent: the raw listen\'s bytes said');
        }
        if (name === 'router') {
          await p.click('.efr-rt-console button:has-text("Raw UART listen")');
          await p.waitForFunction(() => /3E 20/.test((document.querySelector('.efr-rt-raw') || {}).textContent || ''), null, {timeout: 8000});
          ok(/> /.test(await p.evaluate(() => document.querySelector('.efr-rt-raw').textContent)), W + 'the raw listen shows the prompt as text');
        }
        if (name.startsWith('ncp')) {
          ok(t.bridge && !t.status && !t.diag && !t.spec && !t.router, W + 'the coordinator: the bridge only');
          ok(/Zigbee coordinator bridge/.test(t.bridgeT) && t.addr === 'tcp://127.0.0.1:6638' && /adapter: ember/.test(t.snip), W + 'the bridge: ' + t.addr + ' ' + t.snip);
          ok(/socket:\/\/127\.0\.0\.1:6638/.test(t.bridgeT) && /No console in this mode: the radio belongs to the bridge's client/.test(t.bridgeT), W + 'the ZHA hint and the note');
          ok(t.keys.includes('bridge_allow') && t.keys.includes('bridge_port') && t.keys.includes('bridge_eth_only') && !t.keys.includes('thread_port') && !t.keys.includes('ble_rx'),
             W + 'its settings: ' + t.keys);
          ok(/Restart radio/.test(t.bridgeT) && /EmberZNet NCP: ASH v2/.test(t.bridgeT), W + 'restart and the NCP\'s answer');
        }
        if (name === 'ncp') {
          ok(/192\.0\.2\.10:51234 since/.test(t.bridgeT) && /Last activity/.test(t.bridgeT) && /Client connected/.test(t.bridgeT), W + 'the client: ' + t.bridgeT.slice(0, 400));
          ok(!/Nobody can connect yet/.test(t.bridgeT), W + 'no "nobody" warning with an allow-list');
        }
        if (name === 'ncp_nobody') ok(/Nobody can connect yet/.test(t.bridgeT) && /Bridge: allowed clients/.test(t.bridgeT) && /Nobody allowed/.test(t.bridgeT), W + 'the empty allow-list said');
        if (name === 'rcp') {
          ok(t.bridge && !t.diag && !t.spec, W + 'the RCP: the bridge only');
          ok(/Thread RCP bridge/.test(t.bridgeT) && t.addr === 'tcp://127.0.0.1:6639' && /otbr-agent/.test(t.snip) && /spinel\+hdlc\+uart/.test(t.snip), W + 'the RCP bridge: ' + t.snip);
          ok(t.keys.includes('thread_port') && !t.keys.includes('bridge_port') && !t.keys.includes('ble_rx'), W + 'its settings: ' + t.keys);
          ok(/OpenThread RCP: SL-OPENTHREAD/.test(t.bridgeT), W + 'the RCP\'s version');
        }
        await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach((x) => {
          const c = getComputedStyle(x).position;
          if ((c === 'sticky' || c === 'fixed') && x.id !== 'toast' && x.id !== 'sheet') x.style.position = 'static';
        }));
        await p.screenshot({path: cfg.shots + '/efr32-' + name + '-' + vw[2] + '.png', fullPage: true});
      } catch (e) {
        ok(false, W + String(e).slice(0, 400));
      }
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
