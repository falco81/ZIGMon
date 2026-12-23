// The page half of test/review562_radio_fw.py: Settings → Devices → ESP32 gateways → Firmware, its Radio firmware table
// (the radio images: version, radio and board, "from GitHub, signed", running on), the Update radios… dialog (only the
// gateways with the radio, a downgrade asked to be confirmed), the switch of the automatic radio updates, a gateway's
// radio row - at a desktop's width and a phone's, with screenshots into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1200, 'desktop'], [390, 1400, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForSelector('#esp-fw-host .espfw-radio .espfw-rrepo', {timeout: 20000});
    await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach(x => {
      const c = getComputedStyle(x).position;
      if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && x.id !== 'toast') x.style.position = 'static';
    }));
    const t = await p.evaluate(() => {
      const box = document.querySelector('#esp-fw-host .espfw-radio');
      const rows = Array.from(box.querySelectorAll('.espfw-tr:not(.espfw-th)')).map(r => r.textContent.replace(/\s+/g, ' ').trim());
      const card = document.querySelector('#esp-fw-host .espfw');
      return {head: box.querySelector('.espfw-ht').textContent, rows,
              settings: Array.from(card.querySelectorAll('.espfw-set-t b')).map(x => x.textContent),
              // (5.62.1) each gateway's radio row is in its sheet's Radio section
              gwRows: (ESP.d.gateways || []).map(g => { espGwOpen(g.id, 'radio'); const r = document.querySelector('#esp-sheet .espfw-rrow'); espSheetClose(); return r; })
                .filter(Boolean).map(r => r.textContent.replace(/\s+/g, ' ').trim()),
              overflow: document.documentElement.scrollWidth > window.innerWidth + 1};
    });
    ok(/Radio firmware/.test(t.head), W + 'the radio table\'s head: ' + t.head);
    ok(t.rows.some(r => /from GitHub, signed/.test(r) && /EFR32MG26/.test(r)) && t.rows.some(r => /^1\.0\.3/.test(r) && /Garage stick/.test(r)),
       W + 'the radio rows: ' + JSON.stringify(t.rows));
    ok(t.settings.indexOf('Automatic radio firmware updates') >= 0, W + 'the settings: ' + t.settings);
    ok(t.gwRows.length === 2 && t.gwRows.every(r => /Radio firmware/.test(r)), W + 'the gateways\' radio rows: ' + JSON.stringify(t.gwRows));
    ok(!t.overflow, W + 'the page scrolls sideways');
    const card = await p.$('#esp-fw-host .espfw');
    await card.screenshot({path: cfg.shots + '/zigmon-firmware-card-' + vw[2] + '.png'});
    const radio = await p.$('#esp-fw-host .espfw-radio');
    await radio.screenshot({path: cfg.shots + '/zigmon-radio-table-' + vw[2] + '.png'});
    // Update radios…: only the gateways with the radio; an older version asks for the confirmation
    await p.click('#esp-fw-host .espfw-radio-h button.primary');   // (5.86) Update all radios… sits before it
    await p.waitForSelector('#zmodal .espfw-pick');
    const dlg = await p.evaluate(() => ({title: document.querySelector('#zmodal').textContent.slice(0, 80),
      gws: Array.from(document.querySelectorAll('#zmodal .espfw-gw')).map(g => g.textContent.replace(/\s+/g, ' ').trim())}));
    ok(dlg.gws.length === 2 && dlg.gws.every(g => /stick/i.test(g)) && !dlg.gws.some(g => /Hall/.test(g)), W + 'the dialog\'s gateways: ' + JSON.stringify(dlg.gws));
    await p.evaluate(() => { const s = document.querySelector('#zmodal .espfw-sel'); const o = Array.from(s.options).find(x => /^1\.0\.2/.test(x.textContent)); if (o) { s.value = o.value; s.dispatchEvent(new Event('change')); } });
    await p.evaluate(() => { const c = document.querySelector('#zmodal .espfw-gw input'); if (c && !c.checked) c.click(); });
    await p.waitForTimeout(300);
    const down = await p.evaluate(() => { const w = document.querySelector('#zmodal .espfw-down'); return w && !w.hidden ? w.textContent : ''; });
    ok(/downgrade/i.test(down), W + 'no downgrade warning in the dialog: ' + down);
    const modal = await p.$('#zmodal .zmodal-box, #zmodal');
    await modal.screenshot({path: cfg.shots + '/zigmon-radio-update-' + vw[2] + '.png'});
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
