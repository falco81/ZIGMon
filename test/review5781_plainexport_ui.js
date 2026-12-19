// The page half of test/review5781_plainexport_ui.py: the plain-text export sheet and a plain file's restore preview
// (gateway firmware 1.6.1). Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const byText = (p, t) => p.evaluateHandle((t) => Array.from(document.querySelectorAll('button')).find((x) => x.textContent.trim() === t) || null, t);

setTimeout(() => { out.bad.push('the page script took over 200 s at: ' + (global.STEP || '?')); console.log(JSON.stringify(out)); process.exit(0); }, 200000);
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', acceptDownloads: true});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error' && !/40[0-9]/.test(m.text())) errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';
    global.STEP = W + 'goto';
    await p.goto(cfg.base + '/#/system', {timeout: 20000});
    await wait(1500);
    const px = await byText(p, 'Export in plain text...');
    if (!ok(await px.evaluate((x) => !!x), W + 'the Export in plain text button')) { await ctx.close(); continue; }
    ok(await px.evaluate((x) => x.classList.contains('danger')), W + 'the button is red (danger)');
    await px.evaluate((x) => x.scrollIntoView({block: 'center'}));
    global.STEP = W + 'card shot';
    await p.screenshot({timeout: 15000, path: path.join(cfg.shots, 'card-' + vw[2] + '.png')});
    global.STEP = W + 'open the sheet';
    await px.click({timeout: 5000});
    await wait(400);
    const sheet = await p.evaluate(() => {
      const hs = Array.from(document.querySelectorAll('h2')).find((x) => x.textContent.includes('Export in plain text'));
      const root = hs ? hs.parentElement : null;
      return root ? {warn: !!root.querySelector('.banner, [class*=warn]'), pw: !!root.querySelector('input[type=password]'),
                     cf: !!root.querySelector('input[placeholder=plaintext]')} : null;
    });
    ok(sheet && sheet.warn && sheet.pw && sheet.cf, W + 'the sheet: a warning, the password, plaintext: ' + JSON.stringify(sheet));
    const go = await byText(p, 'Download unencrypted');
    const sheetIn = (sel) => p.evaluateHandle((sel) => {
      const hs = Array.from(document.querySelectorAll('h2')).find((x) => x.textContent.includes('Export in plain text'));
      return hs ? hs.parentElement.querySelector(sel) : null;
    }, sel);
    const pwIn = await sheetIn('input[type=password]'), cfIn = await sheetIn('input[placeholder=plaintext]');
    const type = async (el, v) => { await el.fill(v, {timeout: 5000}); };
    ok(await go.evaluate((x) => x && x.disabled), W + 'Download is off before anything is typed');
    await type(pwIn, 'wrong one');
    ok(await go.evaluate((x) => x.disabled), W + 'Download still off without "plaintext"');
    await type(cfIn, 'plaintext');
    ok(await go.evaluate((x) => !x.disabled), W + 'Download on with both');
    await p.screenshot({timeout: 15000, path: path.join(cfg.shots, 'sheet-' + vw[2] + '.png')});
    global.STEP = W + 'wrong password';
    let dl = null;
    p.once('download', (d) => { dl = d; });
    await go.click({timeout: 5000});
    await wait(800);
    ok(dl === null, W + 'a wrong password downloads nothing');
    ok(await p.evaluate(() => /wrong password/i.test(document.body.innerText)), W + 'a wrong password is said');
    global.STEP = W + 'download';
    await type(pwIn, 'correct horse');
    const [d2] = await Promise.all([p.waitForEvent('download', {timeout: 5000}).catch(() => null), go.click({timeout: 5000})]);
    ok(d2 && /-PLAINTEXT\.json$/.test(d2.suggestedFilename()), W + 'downloaded as ...-PLAINTEXT.json: ' + (d2 && d2.suggestedFilename()));
    let file = null;
    if (d2) {
      file = path.join(cfg.shots, 'plain-' + vw[2] + '.json');
      await d2.saveAs(file);
      const j = JSON.parse(fs.readFileSync(file, 'utf8'));
      ok(j.plain === true && j.zgw_backup === 1, W + 'the file says plain');
    }
    await wait(400);
    ok(!(await p.evaluate(() => Array.from(document.querySelectorAll('h2')).some((x) => x.textContent.includes('Export in plain text')))), W + 'the sheet closed');
    // (5.78.1 / 1.6.1) pasting: a JSON line's quotes and comma go, a limited box is not cut, a one-digit box is left alone
    const pasted = await p.evaluate(() => {
      const paste = (box, text) => {
        const dt = new DataTransfer(); dt.setData('text/plain', text);
        box.focus(); box.setSelectionRange(box.value.length, box.value.length);
        const ev = new ClipboardEvent('paste', {clipboardData: dt, bubbles: true, cancelable: true});
        box.dispatchEvent(ev);
        return ev.defaultPrevented;
      };
      const mk = (max, type) => { const i = document.createElement('input'); i.type = type || 'password'; if (max) i.maxLength = max;
        document.body.appendChild(i); return i; };
      const a = mk(16), b = mk(0, 'text'), c = mk(1, 'text'), d2 = mk(16);
      paste(a, '"Ab1xY9=fakeKEy7",');
      paste(b, '  spaced value  ');
      const cTook = paste(c, '"123456"');
      paste(d2, 'Ab1xY9=fakeKEy7!!');
      const out = {a: a.value, b: b.value, c: cTook, d: d2.value};
      [a, b, c, d2].forEach((x) => x.remove());
      return out;
    });
    ok(pasted.a === 'Ab1xY9=fakeKEy7' && pasted.b === 'spaced value' && pasted.c === false && pasted.d === 'Ab1xY9=fakeKEy7!!',
       W + 'pasting: ' + JSON.stringify(pasted));
    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 1, W + 'nothing wider than the window: ' + wide);
    if (file) {
      global.STEP = W + 'restore';
      await p.setInputFiles('input[type=file][accept=".json,application/json"]', file, {timeout: 5000});
      await wait(1200);
      const pv = await p.evaluate(() => ({plain: /plain/i.test(document.body.innerText) && /restore/i.test(document.body.innerText),
        pass: !!Array.from(document.querySelectorAll('input[type=password]')).find((x) => x.placeholder && x.placeholder.includes('passphrase') && x.offsetParent)}));
      ok(pv.plain, W + 'the restore preview says it is a plain file');
      ok(!pv.pass, W + 'no passphrase asked for a plain file');
      await p.screenshot({timeout: 15000, path: path.join(cfg.shots, 'restore-' + vw[2] + '.png')});
    }
    ok(errors.length === 0, W + 'no page errors: ' + errors.join(' | '));
    global.STEP = W + 'close';
    await Promise.race([ctx.close(), wait(10000)]);
  }
  console.log(JSON.stringify(out));
  await Promise.race([b.close(), wait(10000)]);
  process.exit(0);
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
