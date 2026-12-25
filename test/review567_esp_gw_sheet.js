// The page half of test/review567_esp_gw_sheet.py: Settings → Devices → ESP32 gateways as equal tiles, the sheet of
// one gateway (large, its sections, every control of the old card, Escape and Tab), its modules (equal tiles, one
// opened, a switched-off one in one line, a long list folded), a deep link, 100 gateways - on a 1920 x 1080 desktop
// and a phone, screenshots (device scale 2) into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
const N = cfg.names, I = cfg.ids;
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1920, 1080, 'desktop'], [390, 844, 'phone']]) {
    const desk = vw[2] === 'desktop';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    const shot = async (name, sel) => {
      try {
        const path = cfg.shots + '/' + vw[2] + '-' + name + '.png';
        if (sel) { const e = await p.$(sel); await e.scrollIntoViewIfNeeded(); await e.screenshot({path}); } else await p.screenshot({path});
      } catch (e) { out.said.push('shot ' + name + ': ' + String(e).slice(0, 160)); }
    };
    const sheetOpen = () => p.evaluate(() => { const s = document.getElementById('esp-sheet'); return !!s && !s.hidden; });
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length === 3, null, {timeout: 20000});

      // ---- the overview: equal tiles, the essentials only ----
      const ov = await p.evaluate((c) => {
        const tiles = Array.from(document.querySelectorAll('#esp-host .esp-gwt'));
        const one = (id) => {
          const t = document.querySelector('#esp-host .esp-gwt[data-gw="' + id + '"]');
          const r = t.getBoundingClientRect();
          return {h: Math.round(r.height), top: Math.round(r.top), left: Math.round(r.left), w: Math.round(r.width), text: t.textContent,
                  cls: t.className, status: t.querySelector('.esp-status').textContent, sub: t.querySelector('.esp-gwt-n .esp-mono').textContent, model: (t.querySelector('.esp-gwt-model') || {}).textContent || '',
                  fw: t.querySelector('.esp-gwt-c.fw .v').textContent, up: !!t.querySelector('.esp-gwt-c.fw .esp-gwt-up'),
                  link: t.querySelector('.esp-gwt-c.link').textContent, use: t.querySelector('.esp-gwt-c.use .v').textContent,
                  radio: t.querySelector('.esp-gwt-r').textContent, mods: t.querySelectorAll('.esp-gwt-mod').length,
                  modsWords: (t.querySelector('.esp-gwt-off') || {}).textContent || '',
                  // (5.90, design B) the status rows over the foot: each "kind:words"
                  badges: Array.from(t.querySelectorAll('.esp-gwt-f .esp-gwb')).map((x) => x.className.replace('esp-gwb ', '') + ':' + x.textContent)
                    .concat(Array.from(t.querySelectorAll('.esp-gwt-st .esp-gwt-sl')).map((x) => x.className.replace('esp-gwt-sl ', '') + ':' + x.querySelector('.esp-gwt-sw').textContent)),
                  // nothing of the details: no device, no switch, no firmware or radio block, no button
                  heavy: t.querySelectorAll('.esp-ent, .sw, input, button:not(.esp-identify):not(.esp-gwt-sbtn), .esp-mod-sec, .espfw-row, .esp-rmode, .esp-led, .esp-fact, .esp-mtile').length,
                  ident: !!t.querySelector('.esp-gwt-f .esp-identify')};
        };
        const hs = tiles.map((t) => Math.round(t.getBoundingClientRect().height));
        const bar = document.querySelector('#esp-host .esp-gwbar');
        return {n: tiles.length, hs, slzb: one(c.ids.slzb), esp: one(c.ids.esp), gone: one(c.ids.gone),
                counts: Array.from(bar.querySelectorAll('.esp-gwf-b')).filter((x) => !x.hidden).map((x) => x.dataset.f + '=' + x.querySelector('.n').textContent),
                wide: document.documentElement.scrollWidth > window.innerWidth + 1,
                past: Array.from(document.querySelectorAll('#esp-card *')).filter((x) => x.getBoundingClientRect().right > window.innerWidth + 1 && x.getBoundingClientRect().width > 0).length};
      }, cfg);
      // (5.90.1) the tiles of one row as tall as its tallest (on a phone each is a row of its own)
      if (desk) ok(ov.n === 3 && Math.max(...ov.hs) - Math.min(...ov.hs) <= 1, W + 'the tiles of a row are not of one height: ' + JSON.stringify(ov.hs));
      else ok(ov.n === 3, W + 'the tiles: ' + ov.n);
      if (desk) ok(ov.slzb.top === ov.esp.top && ov.esp.top === ov.gone.top && ov.slzb.w === ov.esp.w && ov.esp.w === ov.gone.w,
        W + 'the tiles not lined up in a row of equal widths: ' + JSON.stringify([ov.slzb, ov.esp, ov.gone].map((x) => [x.left, x.top, x.w])));
      else ok(ov.slzb.left === ov.esp.left && ov.slzb.w === ov.esp.w && ov.esp.top > ov.slzb.top, W + 'the tiles not one column: ' + JSON.stringify([ov.slzb, ov.esp].map((x) => [x.left, x.top, x.w])));
      for (const k of ['slzb', 'esp', 'gone']) {
        const t = ov[k];
        ok(t.text.indexOf(N[k]) >= 0 && /127\.0\.0\.1:2167/.test(t.sub), W + k + ': the name, the address: ' + t.text.slice(0, 120));
        ok(t.heavy === 0, W + k + ': the tile carries details (' + t.heavy + ' devices, switches, blocks or buttons)');
        ok(k === 'gone' || t.ident, W + k + ': (5.82.0) no Identify next to its web page');
        ok(/^\d+ of \d+$/.test(t.use), W + k + ': in use: ' + t.use);
      }
      ok(ov.slzb.status === 'Online' && /SMLIGHT|SLZB/.test(ov.slzb.model)   /* (5.86) the whole model on its own line */ && /Ethernet/.test(ov.slzb.link) && /ZIGMon radio/.test(ov.slzb.radio) && /runs/.test(ov.slzb.radio),
         W + 'the SLZB tile: ' + JSON.stringify(ov.slzb));
      ok(ov.slzb.mods >= 3 && ov.slzb.mods <= 8 && /^\d+ on · \d+ off$/.test(ov.slzb.modsWords), W + 'the SLZB tile\'s modules: ' + ov.slzb.mods + ' ' + ov.slzb.modsWords);
      ok(ov.esp.status === 'Online' && /^1\.2\.0/.test(ov.esp.fw) && ov.esp.up && ov.esp.badges.indexOf('info:Update 1.3.0') >= 0 && /dBm/.test(ov.esp.link)
         && /No second radio/.test(ov.esp.radio), W + 'the module gateway\'s tile: ' + JSON.stringify(ov.esp));
      ok(ov.gone.status === 'Offline' && /\boff\b/.test(ov.gone.cls), W + 'the gone gateway\'s tile: ' + JSON.stringify([ov.gone.status, ov.gone.cls]));
      ok(JSON.stringify(ov.counts) === JSON.stringify(['all=3', 'online=2', 'offline=1', 'attention=1', 'update=1']), W + 'the bar\'s counts: ' + JSON.stringify(ov.counts));
      ok(!ov.wide && !ov.past, W + 'the gateways run past the page: ' + JSON.stringify([ov.wide, ov.past]));
      // (5.80) each tile opens the gateway's own web page in a new tab - without opening the details
      const wp = await p.evaluate(() => {
        const out = Array.from(document.querySelectorAll('#esp-host .esp-gwt')).map((t) => {
          const a = t.querySelector('a.esp-gwt-web');
          return a ? {href: a.getAttribute('href'), target: a.target, rel: a.rel, words: a.textContent.trim(), inFoot: !!a.closest('.esp-gwt-f')} : null;
        });
        const stop = (e) => e.preventDefault();          // no navigation in the test
        document.addEventListener('click', stop, true);
        document.querySelector('#esp-host .esp-gwt a.esp-gwt-web').click();
        document.removeEventListener('click', stop, true);
        const sheet = document.getElementById('esp-sheet');
        return {out, sheetOpen: !!(sheet && !sheet.hidden)};
      });
      ok(wp.out.length === 3 && wp.out.every((x) => x && /^https:\/\/127\.0\.0\.1:\d+\/$/.test(x.href) && x.target === '_blank' && /noopener/.test(x.rel)
         && x.words === 'Web page' && x.inFoot), W + 'the tiles\' web page links: ' + JSON.stringify(wp.out));
      ok(!wp.sheetOpen, W + 'the web page link opened the details too');
      await p.evaluate(() => document.getElementById('esp-card').scrollIntoView());
      await shot('overview');
      await shot('overview-card', '#esp-card');
      // the filter: Offline
      const fo = await p.evaluate(() => {
        document.querySelector('#esp-host .esp-gwf-b[data-f="offline"]').click();
        const a = Array.from(document.querySelectorAll('#esp-host .esp-gwt')).map((t) => t.dataset.gw);
        const cnt = (document.querySelector('#esp-host .esp-gwcount') || {}).textContent;
        document.querySelector('#esp-host .esp-gwf-b[data-f="all"]').click();
        return {a, cnt, back: document.querySelectorAll('#esp-host .esp-gwt').length};
      });
      ok(fo.a.length === 1 && fo.a[0] === I.gone && /1 of 3/.test(fo.cnt) && fo.back === 3, W + 'Offline: ' + JSON.stringify(fo));

      // ---- the sheet: large, its sections, every control ----
      await p.click('#esp-host .esp-gwt[data-gw="' + I.esp + '"]');
      await p.waitForSelector('#esp-sheet:not([hidden]) .esp-sh-box', {timeout: 5000});
      await p.waitForTimeout(350);
      // (5.80) the sheet's head: the web page link too
      const shWeb = await p.evaluate(() => { const a = document.querySelector('#esp-sheet .esp-sh-h a.esp-sh-web'); return a ? [a.getAttribute('href'), a.target] : null; });
      ok(shWeb && /^https:\/\/127\.0\.0\.1:\d+\/$/.test(shWeb[0]) && shWeb[1] === '_blank', W + 'the sheet\'s web page link: ' + JSON.stringify(shWeb));
      const sh = await p.evaluate((c) => {
        const box = document.querySelector('#esp-sheet .esp-sh-box'), r = box.getBoundingClientRect();
        const all = (sel) => Array.from(box.querySelectorAll(sel));
        const sec = (id) => box.querySelector('.esp-sh-sec[data-sec="' + id + '"]');
        const btn = (root, re) => root && Array.from(root.querySelectorAll('button')).filter((x) => re.test(x.textContent.trim()));
        return {w: r.width, h: r.height, vw: innerWidth, vh: innerHeight, title: box.querySelector('#esp-sh-title').textContent,
                hash: location.hash, role: box.getAttribute('role'), modal: box.getAttribute('aria-modal'),
                focusIn: box.contains(document.activeElement),
                nav: all('.esp-sh-nav button').map((x) => x.textContent.replace(/\d+\/\d+$/, '').trim()),
                acts: all('.esp-sh-acts button').map((x) => x.textContent.trim()),
                dangerApart: !!box.querySelector('.esp-sh-acts .esp-sh-dz .esp-unpair-btn.danger'),
                shown: all('.esp-sh-sec').filter((x) => !x.hidden).map((x) => x.dataset.sec),
                fwUpd: (btn(sec('firmware'), /^Update…$/) || []).length, fwBack: (btn(sec('firmware'), /^Roll back$/) || []).length,
                fwRow: !!sec('firmware').querySelector('.espfw-row'),
                led: !!sec('overview').querySelector('.esp-led .esp-seg'), ledIdentify: !!sec('overview').querySelector('.esp-led .esp-identify'),
                alerts: all('.esp-sh-alert').map((x) => x.textContent),
                modTiles: sec('modules').querySelectorAll('.esp-mtile').length, modSw: sec('modules').querySelectorAll('.esp-mtile .esp-mod-swi').length,
                addr: !!btn(sec('address'), /^Change address…$/).length, advanced: all('.esp-sh-sec[data-sec="advanced"] .esp-sh-row b').map((x) => x.textContent),
                body: (() => { const b = box.querySelector('.esp-sh-body'); return getComputedStyle(b).overflowY; })()};
      }, cfg);
      if (desk) ok(sh.w >= 0.85 * sh.vw && sh.h >= 0.85 * sh.vh, W + 'the sheet is small: ' + Math.round(sh.w) + ' x ' + Math.round(sh.h) + ' of ' + sh.vw + ' x ' + sh.vh);
      else ok(sh.w >= sh.vw - 1 && sh.h >= sh.vh - 1, W + 'the sheet is not the whole phone: ' + Math.round(sh.w) + ' x ' + Math.round(sh.h));
      ok(sh.title === N.esp && sh.role === 'dialog' && sh.modal === 'true' && sh.focusIn, W + 'the sheet\'s head, role, focus: ' + JSON.stringify([sh.title, sh.role, sh.modal, sh.focusIn]));
      ok(sh.hash === '#control/dev-devices/gw-' + I.esp, W + 'the hash: ' + sh.hash);
      ok(JSON.stringify(sh.nav) === JSON.stringify(['Overview', 'Firmware', 'Radio', 'Modules', 'Fallback', 'Address & key', 'Advanced']), W + 'the nav: ' + JSON.stringify(sh.nav));
      ok(JSON.stringify(sh.shown) === '["overview"]' && sh.body === 'auto', W + 'one section shown, on its own scroll: ' + JSON.stringify([sh.shown, sh.body]));
      for (const a of ['Detect again', 'Rename', 'Change address…', 'Configure', 'Switch off', 'Unpair…']) ok(sh.acts.indexOf(a) >= 0, W + 'no ' + a + ' in the head: ' + JSON.stringify(sh.acts));
      ok(sh.dangerApart, W + 'Unpair… not apart and red');
      ok(sh.fwRow && sh.fwUpd === 1 && sh.fwBack === 1, W + 'the firmware\'s Update… and Roll back: ' + JSON.stringify([sh.fwRow, sh.fwUpd, sh.fwBack]));
      ok(sh.led && sh.ledIdentify, W + 'the Status LED');
      ok(sh.alerts.some((x) => /Update 1\.3\.0/.test(x)), W + 'the update said on the overview: ' + JSON.stringify(sh.alerts));
      ok(sh.modTiles >= 5 && sh.modSw === sh.modTiles, W + 'the modules\' switches: ' + sh.modTiles + ' tiles, ' + sh.modSw + ' switches');
      ok(sh.addr && ['Configure', 'Detect again', 'Unpair'].every((x) => sh.advanced.indexOf(x) >= 0), W + 'Address & key, Advanced: ' + JSON.stringify([sh.addr, sh.advanced]));
      await shot('sheet');
      // the firmware section, from the alert
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-sh-alert').click());
      const fs1 = await p.evaluate(() => ({shown: Array.from(document.querySelectorAll('#esp-sheet .esp-sh-sec')).filter((x) => !x.hidden).map((x) => x.dataset.sec), hash: location.hash}));
      ok(JSON.stringify(fs1.shown) === '["firmware"]' && /\/firmware$/.test(fs1.hash), W + 'the alert to Firmware: ' + JSON.stringify(fs1));
      await shot('sheet-firmware');
      // Tab stays in the sheet
      const tabs = [];
      for (let i = 0; i < 40; i++) { await p.keyboard.press('Tab'); tabs.push(await p.evaluate(() => document.querySelector('#esp-sheet .esp-sh-box').contains(document.activeElement))); }
      ok(tabs.every(Boolean), W + 'Tab left the sheet');
      // a popup over it: Escape closes the popup only, then the sheet
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-rename-btn').click());
      await p.waitForSelector('#zmodal:not([hidden])', {timeout: 5000});
      const zIdx = await p.evaluate(() => [Number(getComputedStyle(document.getElementById('zmodal')).zIndex), Number(getComputedStyle(document.getElementById('esp-sheet')).zIndex)]);
      ok(zIdx[0] > zIdx[1], W + 'the popup is not over the sheet: ' + JSON.stringify(zIdx));
      await p.keyboard.press('Escape');
      await p.waitForTimeout(200);
      ok(await p.evaluate(() => document.getElementById('zmodal').hidden) && await sheetOpen(), W + 'Escape on Rename closed the sheet too, or not the popup');
      await p.keyboard.press('Escape');
      await p.waitForTimeout(200);
      const closed = await p.evaluate((c) => ({open: !document.getElementById('esp-sheet').hidden, hash: location.hash,
        focus: (document.activeElement && document.activeElement.dataset && document.activeElement.dataset.gw) || ''}), cfg);
      ok(!closed.open && closed.hash === '#control/dev-devices' && closed.focus === I.esp, W + 'Escape: ' + JSON.stringify(closed));
      // Enter on a focused tile opens it
      await p.focus('#esp-host .esp-gwt[data-gw="' + I.slzb + '"]');
      await p.keyboard.press('Enter');
      await p.waitForSelector('#esp-sheet:not([hidden])', {timeout: 5000});
      const rd = await p.evaluate(() => {
        const box = document.querySelector('#esp-sheet .esp-sh-box');
        box.querySelector('.esp-sh-nav button[data-sec="radio"]').click();
        const sec = box.querySelector('.esp-sh-sec[data-sec="radio"]');
        const btns = Array.from(sec.querySelectorAll('button')).map((x) => x.textContent.trim());
        return {title: box.querySelector('#esp-sh-title').textContent, btns, rrow: !!sec.querySelector('.espfw-rrow'), rmode: !!sec.querySelector('.esp-rmode'),
                noise: sec.querySelectorAll('.esp-r2-noise .c').length, visible: !sec.hidden};
      });
      ok(rd.title === N.slzb && rd.visible && rd.rrow && rd.rmode && rd.btns.indexOf('Switch mode…') >= 0 && rd.btns.indexOf('Refresh') >= 0
         && rd.btns.filter((x) => x === 'Update…').length === 1 && rd.noise === 16, W + 'the radio section: ' + JSON.stringify(rd));
      await shot('sheet-radio');
      // ---- the modules: equal tiles; the EFR32 radio's long list folded ----
      const md = await p.evaluate(() => {
        const box = document.querySelector('#esp-sheet .esp-sh-box');
        box.querySelector('.esp-sh-nav button[data-sec="modules"]').click();
        const ts = Array.from(box.querySelectorAll('.esp-mtile'));
        return {n: ts.length, hs: ts.map((t) => Math.round(t.getBoundingClientRect().height)), ents: box.querySelectorAll('.esp-sh-sec[data-sec="modules"] .esp-ent').length,
                words: ts.map((t) => t.dataset.module + ':' + t.querySelector('.esp-mtile-s').textContent)};
      });
      ok(md.n >= 6 && Math.max(...md.hs) - Math.min(...md.hs) <= 1, W + 'the module tiles are not of one height: ' + JSON.stringify(md.hs));
      ok(md.ents === 0, W + 'devices listed before a module is opened: ' + md.ents);
      await shot('sheet-modules');
      await p.click('#esp-sheet .esp-mtile[data-module="efr32radio"] .esp-mtile-n');
      const ef = await p.evaluate(() => {
        const pn = document.querySelector('#esp-sheet .esp-mpanel[data-module="efr32radio"]');
        const more = pn && pn.querySelector('.esp-ents-more');
        const r = {open: !!pn, ents: pn ? pn.querySelectorAll('.esp-ent').length : 0, more: more ? more.textContent : '', focus: document.activeElement && document.activeElement.textContent};
        return r;
      });
      ok(ef.open && ef.ents === 8 && /^Show all 18/.test(ef.more), W + 'the EFR32 radio\'s list folded: ' + JSON.stringify(ef));
      await shot('sheet-module-open');
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-mpanel .esp-ents-more').click());
      const ef2 = await p.evaluate(() => ({ents: document.querySelectorAll('#esp-sheet .esp-mpanel .esp-ent').length, more: document.querySelector('#esp-sheet .esp-mpanel .esp-ents-more').textContent}));
      ok(ef2.ents === 18 && ef2.more === 'Show fewer', W + 'Show all: ' + JSON.stringify(ef2));
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-mpanel-back').click());
      ok(await p.evaluate(() => !document.querySelector('#esp-sheet .esp-mpanel') && document.querySelectorAll('#esp-sheet .esp-mtile').length > 5), W + 'All modules did not go back');
      if (desk) {
        // a module switched off from its tile: the gateway asked, then one line - no list of what it does not carry
        await p.evaluate((c) => { espSheetClose(); espGwOpen(c.ids.esp, 'modules'); }, cfg);
        await p.click('#esp-sheet .esp-mtile[data-module="rf433"] .esp-mod-swi');
        await p.waitForFunction(() => { const t = document.querySelector('#esp-sheet .esp-mtile[data-module="rf433"]'); return t && t.classList.contains('off'); }, null, {timeout: 30000}).catch(() => {});
        await p.click('#esp-sheet .esp-mtile[data-module="rf433"] .esp-mtile-n');
        const off = await p.evaluate(() => {
          const pn = document.querySelector('#esp-sheet .esp-mpanel[data-module="rf433"]');
          if (!pn) return null;
          return {note: (pn.querySelector('.esp-mod-offnote') || {}).textContent || '', notes: pn.querySelectorAll('.esp-mod-offnote').length,
                  ents: pn.querySelectorAll('.esp-ent').length, lists: pn.querySelectorAll('.esp-ents').length, tile: document.querySelector('#esp-sheet .esp-mpanel-c').textContent};
        });
        ok(off && off.notes === 1 && /Switched off: it does not run, uses no radio and carries no device\./.test(off.note) && off.ents === 0 && off.lists === 0,
           W + 'the switched-off module: ' + JSON.stringify(off));
        await shot('sheet-module-off');
        await p.evaluate(() => espSheetClose());
      }
      // ---- a deep link opens a gateway's section ----
      await p.goto(cfg.base + '/?r=2#control/dev-devices/gw-' + I.slzb + '/radio');
      await p.waitForSelector('#esp-sheet:not([hidden])', {timeout: 20000});
      const dl = await p.evaluate(() => ({title: document.getElementById('esp-sh-title').textContent,
        shown: Array.from(document.querySelectorAll('#esp-sheet .esp-sh-sec')).filter((x) => !x.hidden).map((x) => x.dataset.sec)}));
      ok(dl.title === N.slzb && JSON.stringify(dl.shown) === '["radio"]', W + 'the deep link: ' + JSON.stringify(dl));
      if (!desk) {
        const ph = await p.evaluate(() => {
          const box = document.querySelector('#esp-sheet .esp-sh-box');
          return Array.from(box.querySelectorAll('*')).filter((x) => !x.closest('.esp-sh-nav') && x.getBoundingClientRect().width > 0 && x.getBoundingClientRect().right > innerWidth + 1)
            .slice(0, 5).map((x) => x.tagName + '.' + x.className + ' ' + Math.round(x.getBoundingClientRect().right));
        });
        ok(!ph.length, W + 'the sheet runs past the phone: ' + JSON.stringify(ph));
        await p.evaluate(() => espSheetSec('overview'));
        await shot('sheet-overview');
      }
      await p.evaluate(() => espSheetClose());

      // ---- 100 gateways: a list, found by name, filtered ----
      const big = await p.evaluate((c) => {
        const gws = ESP.d.gateways, b0 = gws.filter((g) => g.id === c.ids.esp)[0];
        for (let i = 1; i <= 100; i++) {
          const g = JSON.parse(JSON.stringify(b0));
          g.id = 'f00000000' + String(i).padStart(3, '0'); g.name = 'Field gw ' + String(i).padStart(3, '0');
          g.address = '10.0.' + Math.floor(i / 50) + '.' + (i % 250) + ':443';
          if (i % 7 === 0) { g.online = false; g.error = 'no answer'; }
          if (i % 3 === 0) g.fw = Object.assign({}, g.fw, {update: null});
          gws.push(g);
        }
        ESP.view = {q: '', f: 'all', board: '', radio: '', dense: null};
        ESP.sig = '';
        drawEsp();
        const host = document.getElementById('esp-host'), grid = host.querySelector('.esp-gwgrid');
        const rows = Array.from(grid.querySelectorAll('.esp-gwl'));
        const res = {list: grid.classList.contains('list'), rows: rows.length, tiles: grid.querySelectorAll('.esp-gwt').length,
                     maxRow: Math.max(...rows.map((r) => r.getBoundingClientRect().height)), gridH: grid.getBoundingClientRect().height,
                     heavy: grid.querySelectorAll('.esp-ent, .sw, button, .esp-mod-sec, .espfw-row').length,
                     qShown: !host.querySelector('.esp-gwq').hidden};
        const q = host.querySelector('.esp-gwq input');
        q.value = 'field gw 05'; q.dispatchEvent(new Event('input'));
        res.rowWeb = rows.filter((r) => /^https:\/\//.test((r.querySelector('a.esp-gwl-web') || {}).href || '')).length;   // (5.80)
        res.found = Array.from(grid.querySelectorAll('.esp-gwl')).map((r) => r.querySelector('b').textContent);
        res.cnt = (host.querySelector('.esp-gwcount') || {}).textContent;
        q.value = ''; q.dispatchEvent(new Event('input'));
        host.querySelector('.esp-gwf-b[data-f="offline"]').click();
        res.offline = grid.querySelectorAll('.esp-gwl').length;
        res.offN = host.querySelector('.esp-gwf-b[data-f="offline"] .n').textContent;
        host.querySelector('.esp-gwf-b[data-f="all"]').click();
        res.wide = document.documentElement.scrollWidth > window.innerWidth + 1;
        res.past = Array.from(host.querySelectorAll('*')).filter((x) => x.getBoundingClientRect().width > 0 && x.getBoundingClientRect().right > window.innerWidth + 1)
          .slice(0, 4).map((x) => x.tagName + '.' + x.className + ' ' + Math.round(x.getBoundingClientRect().right));
        return res;
      }, cfg);
      ok(big.list && big.rows === 103 && big.tiles === 0, W + '103 gateways not a list: ' + JSON.stringify([big.list, big.rows, big.tiles]));
      ok(big.rowWeb === big.rows, W + 'not every row has its web page link: ' + big.rowWeb + ' of ' + big.rows);
      ok(big.maxRow <= (desk ? 56 : 70) && big.gridH <= 103 * (desk ? 56 : 70), W + 'the list is not compact: ' + JSON.stringify([big.maxRow, big.gridH]));
      ok(big.heavy === 0 && big.qShown, W + 'the list carries details, or no search: ' + JSON.stringify([big.heavy, big.qShown]));
      ok(big.found.length === 10 && big.found[0] === 'Field gw 050' && /10 of 103/.test(big.cnt), W + 'found by name: ' + JSON.stringify([big.found, big.cnt]));
      ok(big.offline === 15 && big.offN === '15', W + 'Offline among 103: ' + JSON.stringify([big.offline, big.offN]));
      ok(!big.wide && !big.past.length, W + '103 gateways run past the page: ' + JSON.stringify(big.past));
      await p.evaluate(() => document.getElementById('esp-card').scrollIntoView());
      await shot('overview-100-list');
      // as tiles: still of one height
      const bt = await p.evaluate(() => {
        document.querySelector('#esp-host .esp-gwd button[data-v="tiles"]').click();
        const ts = Array.from(document.querySelectorAll('#esp-host .esp-gwt'));
        const hs = ts.map((t) => Math.round(t.getBoundingClientRect().height));
        const r = {n: ts.length, min: Math.min(...hs), max: Math.max(...hs)};
        document.querySelector('#esp-host .esp-gwd button[data-v="list"]').click();
        return r;
      });
      ok(bt.n === 103 && bt.max - bt.min <= 1, W + '103 tiles not of one height: ' + JSON.stringify(bt));
      // a row opens its sheet
      await p.click('#esp-host .esp-gwl[data-gw="f00000000007"]');
      await p.waitForSelector('#esp-sheet:not([hidden])', {timeout: 5000});
      ok(await p.evaluate(() => document.getElementById('esp-sh-title').textContent === 'Field gw 007'), W + 'a row did not open its sheet');
      await p.evaluate(() => espSheetClose());
      await p.evaluate(() => { try { localStorage.removeItem('zigmon.espDense'); } catch (e) {} });
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      ok(false, W + 'threw: ' + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
