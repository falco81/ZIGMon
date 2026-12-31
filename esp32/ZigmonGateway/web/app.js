/* ZIGMon Gateway web UI: one page, hash routes, no external resources.
 * Module pages are drawn generically from each module's settings schema (see README.md). */
'use strict';
(function () {
  // ---- tiny DOM helpers ------------------------------------------------------------------
  const $ = (s, el) => (el || document).querySelector(s);
  function h(tag, attrs, ...kids) {
    const m = tag.match(/^([a-z0-9]+)((?:[.#][\w-]+)*)$/i);
    const el = document.createElement(m ? m[1] : 'div');
    if (m && m[2]) m[2].replace(/([.#])([\w-]+)/g, (_, k, v) => { if (k === '.') el.classList.add(v); else el.id = v; });
    if (attrs && (typeof attrs !== 'object' || attrs instanceof Node || Array.isArray(attrs))) { kids.unshift(attrs); attrs = null; }
    for (const k in attrs || {}) {
      const v = attrs[k];
      if (v === undefined || v === null || v === false) continue;
      if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
      else if (k === 'class') el.className += ' ' + v;
      else if (k === 'style') el.setAttribute('style', v);
      else if (k === 'value') el.value = v;
      else if (k === 'checked' || k === 'disabled' || k === 'hidden') el[k] = !!v;
      else el.setAttribute(k, v === true ? '' : v);
    }
    add(el, kids);
    return el;
  }
  function add(el, kids) {
    for (const k of [].concat(kids).flat(Infinity)) {
      if (k === null || k === undefined || k === false) continue;
      el.appendChild(k instanceof Node ? k : document.createTextNode(String(k)));
    }
    return el;
  }
  // ---- live refresh that leaves the user alone (1.3.0) --------------------------------------------------
  // Pages poll the gateway (startPoll) and draw their cards again from the answer. Drawing again must never
  // take away what the user is doing, so every page and every new card follows these rules:
  //   * isBusy(el): true while the user is at work in el (default: the page) - focus in a text field, a select
  //     or a textarea, a pointer held down, a text selection, an open sheet, a key typed in the last 1.5 s.
  //     startPoll skips a tick then (the next one tries again), and so does interacting(ctx), which the module
  //     views' own refresh functions ask. A card with a refresh loop of its own asks isBusy(card) first.
  //   * clear(el): use it instead of el.textContent = '' for anything that is drawn again. It notes what the
  //     user had there - values typed but not saved (matched by name / data-key / aria-label / placeholder /
  //     field label, and order), the focused field and its caret, open <details>, scroll positions (a list
  //     scrolled to its end stays at its end), the window's scroll, a text selection whose text is unchanged -
  //     and puts it back on the new content once the synchronous draw is done (a microtask).
  //   * patch(el, text): set a live value only when it changed (a text node that stays keeps a selection).
  //   * A value saved (its form submitted) is no longer "typed": the gateway's answer is drawn from then on.
  //     A password field's typing is kept only while it has the focus.
  //   * A click on a link card that ends a text selection does not follow the link.
  const UI = { down: null, typed: 0, edited: new WeakSet() };
  const TEXTY = /^(text|search|number|password|email|url|tel|date|time|datetime-local|month|week)$/;
  function isEditable(a) {
    if (!a || a.nodeType !== 1) return false;
    if (a.isContentEditable || a.tagName === 'SELECT' || a.tagName === 'TEXTAREA') return true;
    return a.tagName === 'INPUT' && TEXTY.test(a.type || 'text');
  }
  function selIn(el) {
    const s = window.getSelection && window.getSelection();
    if (!s || s.isCollapsed || !s.rangeCount) return false;
    try { return s.getRangeAt(0).intersectsNode(el); } catch (e) { return false; }
  }
  function isBusy(el) {
    el = el || $('#view');
    if (!el) return false;
    const sh = $('#sheet');
    if (sh && !sh.hidden && !sh.contains(el)) return true;
    const a = document.activeElement;
    if (a && el.contains(a) && isEditable(a)) return true;
    if (UI.down && UI.down.isConnected && el.contains(UI.down)) return true;
    if (Date.now() - UI.typed < 1500 && a && el.contains(a)) return true;
    return selIn(el);
  }
  document.addEventListener('pointerdown', (e) => { UI.down = e.target; }, true);
  for (const t of ['pointerup', 'pointercancel', 'dragend']) document.addEventListener(t, () => { UI.down = null; }, true);
  window.addEventListener('blur', () => { UI.down = null; });
  const markEdited = (e) => {
    const t = e.target;
    if (t && /^(INPUT|TEXTAREA|SELECT)$/.test(t.tagName) && t.type !== 'file' && t.type !== 'range') { UI.edited.add(t); UI.typed = Date.now(); }
  };
  document.addEventListener('input', markEdited, true);
  document.addEventListener('change', markEdited, true);
  document.addEventListener('submit', (e) => { for (const c of e.target.querySelectorAll('input,textarea,select')) UI.edited.delete(c); }, true);
  // a drag that selects text inside a link card ends with a click on it: keep the selection, do not navigate
  document.addEventListener('click', (e) => {
    const card = e.target && e.target.closest && e.target.closest('.card.link');
    if (card && !e.target.closest('button,a,input,select,textarea,label') && selIn(card)) { e.stopPropagation(); e.preventDefault(); }
  }, true);

  function ctlKey(c) {
    const f = c.closest('.field'), l = f && f.querySelector('span,.lbl');
    return c.tagName + '|' + (c.type || '') + '|' + (c.name || c.dataset.key || c.getAttribute('aria-label') || c.placeholder || (l ? l.textContent.slice(0, 40) : ''));
  }
  const detKey = (d) => { const s = d.querySelector('summary'); return s ? s.textContent.slice(0, 60) : ''; };
  const scrollKey = (el) => el.tagName + '.' + (typeof el.className === 'string' ? el.className : '');
  function keyed(root, sel, keyf) {
    const n = new Map(), out = [];
    for (const el of root.querySelectorAll(sel)) { const k = keyf(el), i = n.get(k) || 0; n.set(k, i + 1); out.push([k + '#' + i, el]); }
    return out;
  }
  function nodePath(root, node) {
    const p = [];
    for (let n = node; n && n !== root; n = n.parentNode) { if (!n.parentNode) return null; p.unshift(Array.prototype.indexOf.call(n.parentNode.childNodes, n)); }
    return p;
  }
  function atPath(root, p) { let n = root; for (const i of p || []) n = n && n.childNodes[i]; return n || null; }
  // What the user has in el, to put back on what replaces it (see the rules above).
  function keep(el) {
    const st = { el, vals: [], focus: null, open: [], scroll: [], win: window.scrollY, sel: null };
    const a = document.activeElement;
    for (const [k, c] of keyed(el, 'input,textarea,select', ctlKey)) {
      if (UI.edited.has(c) && (c.type !== 'password' || c === a)) st.vals.push([k, c.type === 'checkbox' || c.type === 'radio' ? { checked: c.checked } : { value: c.value }]);
      if (c === a) {
        st.focus = { k };
        try { st.focus.ss = c.selectionStart; st.focus.se = c.selectionEnd; st.focus.sd = c.selectionDirection; } catch (e) { /* no caret */ }
      }
    }
    if (a && !st.focus && a !== el && el.contains(a) && a.tagName === 'BUTTON') st.focus = { k: a.textContent.trim().slice(0, 40), btn: true };
    for (const [k, d] of keyed(el, 'details', detKey)) if (d.open) st.open.push(k);
    for (const [k, s] of keyed(el, '*', scrollKey).concat([['root', el]])) {
      if (s.scrollTop > 0 || s.scrollLeft > 0) st.scroll.push([k, s.scrollTop, s.scrollLeft, s.scrollTop + s.clientHeight >= s.scrollHeight - 4]);
    }
    const s = window.getSelection && window.getSelection();
    if (s && !s.isCollapsed && s.rangeCount && el.contains(s.anchorNode) && el.contains(s.focusNode)) {
      const ap = nodePath(el, s.anchorNode), fp = nodePath(el, s.focusNode);
      if (ap && fp) st.sel = { ap, ao: s.anchorOffset, at: s.anchorNode.nodeValue, fp, fo: s.focusOffset, ft: s.focusNode.nodeValue };
    }
    return st;
  }
  function restore(st) {
    const el = st.el;
    if (!el.isConnected) return;
    const ctl = new Map(keyed(el, 'input,textarea,select', ctlKey));
    for (const [k, v] of st.vals) {
      const c = ctl.get(k);
      if (!c) continue;
      if ('checked' in v) { if (c.checked !== v.checked) { c.checked = v.checked; UI.edited.add(c); } }
      else if (c.value !== v.value) { c.value = v.value; UI.edited.add(c); }
    }
    for (const [k, d] of keyed(el, 'details', detKey)) if (st.open.includes(k)) d.open = true;
    if (st.scroll.length) {
      const sc = new Map(keyed(el, '*', scrollKey).concat([['root', el]]));
      for (const [k, top, left, end] of st.scroll) {
        const s = sc.get(k);
        if (s) { s.scrollTop = end && k !== 'root' ? s.scrollHeight : top; s.scrollLeft = left; }
      }
    }
    const now = document.activeElement;
    if (st.focus && !(now && now !== el && el.contains(now))) {
      const c = st.focus.btn ? Array.from(el.querySelectorAll('button')).find((b) => b.textContent.trim().slice(0, 40) === st.focus.k) : ctl.get(st.focus.k);
      if (c && !c.disabled) {
        try { c.focus({ preventScroll: true }); } catch (e) { c.focus(); }
        if (st.focus.ss !== undefined && st.focus.ss !== null) { try { c.setSelectionRange(st.focus.ss, st.focus.se, st.focus.sd); } catch (e) { /* no caret */ } }
      }
    }
    if (st.sel) {
      const an = atPath(el, st.sel.ap), fn = atPath(el, st.sel.fp);
      if (an && fn && an.nodeValue === st.sel.at && fn.nodeValue === st.sel.ft) { try { window.getSelection().setBaseAndExtent(an, st.sel.ao, fn, st.sel.fo); } catch (e) { /* gone */ } }
    }
    if (Math.abs(window.scrollY - st.win) > 1) window.scrollTo(window.scrollX, st.win);
  }
  // el.textContent = '', keeping what the user had there (put back once the caller has drawn it again).
  function clear(el) {
    if (!el) return el;
    const st = el.firstChild ? keep(el) : null;
    el.textContent = '';
    if (st) queueMicrotask(() => restore(st));
    return el;
  }
  // A live value: changed only when it differs, so a selection in it (or its node) survives.
  function patch(el, text) { if (el && el.textContent !== String(text)) el.textContent = String(text); return el; }

  // Icons: constant SVG paths (never user data).
  const P = {
    copy: 'M9 9h11v11H9zM5 15H4V4h11v1',
    chevron: 'M9 6l6 6-6 6',
    mesh: 'M12 3a2 2 0 1 1 0 4 2 2 0 0 1 0-4zM5 15a2 2 0 1 1 0 4 2 2 0 0 1 0-4zM19 15a2 2 0 1 1 0 4 2 2 0 0 1 0-4zM12 7v4M12 11l-5.6 4.4M12 11l5.6 4.4M7 17h10',
    leaf: 'M5 19c0-9 6-14 15-14 0 9-5 15-14 15M5 19l7-7',
    target: 'M12 3a9 9 0 1 1 0 18 9 9 0 0 1 0-18zM12 7a5 5 0 1 1 0 10 5 5 0 0 1 0-10zM12 11a1 1 0 1 1 0 2 1 1 0 0 1 0-2z',
    history: 'M3 12a9 9 0 1 0 3-6.7M3 4v4h4M12 7v5l3 2',
    bluetooth: 'M7 7l10 10-5 5V2l5 5L7 17',
    longrange: 'M2 12h3M19 12h3M7 8a6 6 0 0 0 0 8M17 8a6 6 0 0 1 0 8M4.5 5.5a10 10 0 0 0 0 13M19.5 5.5a10 10 0 0 1 0 13M12 11a1 1 0 1 1 0 2 1 1 0 0 1 0-2z',
    btlink: 'M7 7l10 10-5 5V2l5 5L7 17M3 12h1M20 12h1',
    home: 'M3 10.5 12 3l9 7.5V20a1 1 0 0 1-1 1h-5v-6H9v6H4a1 1 0 0 1-1-1z',
    wifi: 'M2 8.5a15 15 0 0 1 20 0M5 12a10 10 0 0 1 14 0M8.5 15.5a5 5 0 0 1 7 0M12 19h.01',
    link: 'M10 14a4.5 4.5 0 0 0 6.4 0l3-3a4.5 4.5 0 0 0-6.4-6.4l-1 1M14 10a4.5 4.5 0 0 0-6.4 0l-3 3a4.5 4.5 0 0 0 6.4 6.4l1-1',
    lock: 'M6 10h12a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1H6a1 1 0 0 1-1-1v-9a1 1 0 0 1 1-1zM8 10V7a4 4 0 0 1 8 0v3M12 14v3',
    unlock: 'M6 10h12a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1H6a1 1 0 0 1-1-1v-9a1 1 0 0 1 1-1zM8 10V7a4 4 0 0 1 7.7-1.5M12 14v3',
    open: 'M4 21h16M6 21V4a1 1 0 0 1 1-1h10a1 1 0 0 1 1 1v17M14 12h.01M10 3v18',
    refresh: 'M20 11a8 8 0 0 0-14.6-4.5L3 9M3 4v5h5M4 13a8 8 0 0 0 14.6 4.5L21 15M21 20v-5h-5',
    cog: 'M12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1.1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1.1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9a1.7 1.7 0 0 0 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z',
    box: 'M21 8 12 3 3 8v8l9 5 9-5zM3 8l9 5 9-5M12 13v8',
    terminal: 'M4 4h16a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2zM6.5 9l3 3-3 3M12 15h5',   // (PROTOCOL.md 11.12) the console
    bolt: 'M13 2 4 14h7l-1 8 9-12h-7z',
    sensor: 'M12 3v10M8 7a5 5 0 1 0 8 0',
    switch: 'M7 7h10a5 5 0 0 1 0 10H7A5 5 0 0 1 7 7zM7 12h.01',
    check: 'M20 6 9 17l-5-5',
    x: 'M18 6 6 18M6 6l12 12',
    alert: 'M12 9v4M12 17h.01M10.3 3.9 1.8 18a2 2 0 0 0 1.7 3h17a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z',
    info: 'M12 16v-4M12 8h.01M12 22a10 10 0 1 0 0-20 10 10 0 0 0 0 20z',
    plus: 'M12 5v14M5 12h14',
    search: 'M11 19a8 8 0 1 0 0-16 8 8 0 0 0 0 16zM21 21l-4.3-4.3',
    edit: 'M12 20h9M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4z',
    trash: 'M3 6h18M8 6V4h8v2M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6',
    cloud: 'M17.5 19a4.5 4.5 0 1 0-1.4-8.8A6 6 0 0 0 4.5 12 3.5 3.5 0 0 0 6 19z',
    key: 'M15 7a4 4 0 1 1-3.9 4.9L3 20v-3h3v-3h3l1.2-1.2A4 4 0 0 1 15 7zM16 10h.01',
    power: 'M12 2v10M18.4 6.6a9 9 0 1 1-12.8 0',
    clock: 'M12 22a10 10 0 1 0 0-20 10 10 0 0 0 0 20zM12 6v6l4 2',
    logout: 'M9 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h4M16 17l5-5-5-5M21 12H9',
    user: 'M12 12a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM4 21a8 8 0 0 1 16 0',
    shield: 'M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z',
    globe: 'M12 22a10 10 0 1 0 0-20 10 10 0 0 0 0 20zM2 12h20M12 2a15 15 0 0 1 0 20M12 2a15 15 0 0 0 0 20',
    eth: 'M3 5h18v11H3zM7 16v3h10v-3M7.5 9v2.5M10.5 9v2.5M13.5 9v2.5M16.5 9v2.5',
    gauge: 'M12 14l4-4M3.3 17a10 10 0 1 1 17.4 0M12 14h.01',
    play: 'M7 4v16l13-8z',
    upload: 'M12 16V4M7 9l5-5 5 5M4 15v4a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-4',
    thermo: 'M14 14.8V4.5a2 2 0 0 0-4 0v10.3a4 4 0 1 0 4 0zM12 17.5v-6',
    presence: 'M12 11a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM5 21a7 7 0 0 1 14 0M18.5 5.5a5 5 0 0 1 0 7M20.8 3.2a8.5 8.5 0 0 1 0 11.6',
    chip: 'M9 3v2M15 3v2M9 19v2M15 19v2M3 9h2M3 15h2M19 9h2M19 15h2M7 5h10a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2zM9 9h6v6H9z',
    // (1.1.0) infrared, 433 MHz, climate
    remote: 'M8 2h8a2 2 0 0 1 2 2v16a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2zM12 6h.01M9.5 10h.01M14.5 10h.01M12 13h.01M9.5 16h5',
    radio: 'M4.9 19.1a10 10 0 0 1 0-14.2M19.1 4.9a10 10 0 0 1 0 14.2M7.8 16.2a6 6 0 0 1 0-8.4M16.2 7.8a6 6 0 0 1 0 8.4M12 13a1 1 0 1 0 0-2 1 1 0 0 0 0 2z',
    snow: 'M12 2v20M4.9 6l14.2 12M19.1 6 4.9 18M9 4l3 2 3-2M9 20l3-2 3 2M2.5 9.5 5 12l-2.5 2.5M21.5 9.5 19 12l2.5 2.5',
    flame: 'M12 22a7 7 0 0 0 7-7c0-4-3-6-4-9-1 2-2 3-3.5 3.5C11 7 11 4 9 2c0 4-4 7-4 13a7 7 0 0 0 7 7z',
    drop: 'M12 2.7 6.3 9.4a7.5 7.5 0 1 0 11.4 0z',
    fan: 'M12 12a3 3 0 1 0 0-.01M12 9c0-4 1-7 4-7 2 0 3 2 2 4l-3 4M15 12c4 0 7 1 7 4 0 2-2 3-4 2l-4-3M12 15c0 4-1 7-4 7-2 0-3-2-2-4l3-4M9 12c-4 0-7-1-7-4 0-2 2-3 4-2l4 3',
    minus: 'M5 12h14',
    thermo: 'M14 14.8V4a2 2 0 0 0-4 0v10.8a4 4 0 1 0 4 0z',
    wave: 'M2 12c2-4 4-4 6 0s4 4 6 0 4-4 6 0M2 18c2-4 4-4 6 0s4 4 6 0 4-4 6 0',
    disk: 'M12 8c4.4 0 8-1.3 8-3s-3.6-3-8-3-8 1.3-8 3 3.6 3 8 3zM4 5v14c0 1.7 3.6 3 8 3s8-1.3 8-3V5M4 12c0 1.7 3.6 3 8 3s8-1.3 8-3',
    // (1.1.1) BLE device categories (Find nearby)
    phone: 'M8 2h8a2 2 0 0 1 2 2v16a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2zM11 18h2',
    laptop: 'M5 5h14a1 1 0 0 1 1 1v10H4V6a1 1 0 0 1 1-1zM2 19h20',
    watch: 'M9 2h6l1 5M9 22h6l1-5M8 7l1-5M8 17l1 5M12 17a5 5 0 1 0 0-10 5 5 0 0 0 0 10zM12 10v2l1 1',
    headphones: 'M3 18v-6a9 9 0 0 1 18 0v6M21 19a2 2 0 0 1-2 2h-1v-6h3zM3 19a2 2 0 0 0 2 2h1v-6H3z',
    keyboard: 'M3 6h18a1 1 0 0 1 1 1v10a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1zM6 10h.01M10 10h.01M14 10h.01M18 10h.01M7 14h10',
    mouse: 'M12 2a6 6 0 0 1 6 6v8a6 6 0 0 1-12 0V8a6 6 0 0 1 6-6zM12 6v4',
    tag: 'M20.6 13.4 13.4 20.6a2 2 0 0 1-2.8 0L2 12V2h10l8.6 8.6a2 2 0 0 1 0 2.8zM7 7h.01',
    bt: 'M7 7l10 10-5 5V2l5 5L7 17',
    heart: 'M20.8 4.6a5.5 5.5 0 0 0-7.8 0L12 5.7l-1-1.1a5.5 5.5 0 0 0-7.8 7.8l1 1L12 21l7.8-7.6 1-1a5.5 5.5 0 0 0 0-7.8z',
    bulb: 'M9 18h6M10 22h4M12 2a7 7 0 0 0-4 12.7V17h8v-2.3A7 7 0 0 0 12 2z',
    monitor: 'M3 4h18a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zM8 21h8M12 17v4',
    tv: 'M3 6h18a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1zM8 2l4 4 4-4',
    bell: 'M18 8a6 6 0 0 0-12 0c0 7-3 9-3 9h18s-3-2-3-9M13.7 21a2 2 0 0 1-3.4 0',
    // (1.2.0) light remotes
    bulb: 'M9 18h6M10 21h4M12 3a6 6 0 0 0-3.6 10.8c.6.5 1.1 1.3 1.1 2.2h5c0-.9.5-1.7 1.1-2.2A6 6 0 0 0 12 3z',
    sun: 'M12 16a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4',
    moon: 'M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8z',
    battery: 'M3 8a2 2 0 0 1 2-2h12a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2zM21 10v4M7 10v4M11 10v4',
    // (1.3.0) downloads, the core dump
    download: 'M12 4v12M7 11l5 5 5-5M4 15v4a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-4',
    folder: 'M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z',   // (sdcard 1.1.0)
    file: 'M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8zM14 3v5h5',
    sdcard: 'M8 3h8l4 4v12a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V7zM9 3v4M12 3v4M15 3v4',
    up: 'M12 19V5M5 12l7-7 7 7',
    bug: 'M8 8a4 4 0 0 1 8 0v6a4 4 0 0 1-8 0zM8 12H3M21 12h-5M5 6l3 2M19 6l-3 2M5 19l3-2M19 19l-3-2M12 4v16',
    // (1.12.0) audio
    speaker: 'M4 9h4l5-4v14l-5-4H4zM16.5 8.5a5 5 0 0 1 0 7M19 6a8.5 8.5 0 0 1 0 12',
    mic: 'M12 3a3 3 0 0 1 3 3v6a3 3 0 0 1-6 0V6a3 3 0 0 1 3-3zM5 11a7 7 0 0 0 14 0M12 18v3M8 21h8',
    stop: 'M6 6h12v12H6z',
    wave2: 'M3 12h2M7 8v8M11 5v14M15 9v6M19 7v10',
    eye: 'M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12zM12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6',
  };
  function icon(name) {
    const s = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    s.setAttribute('viewBox', '0 0 24 24');
    s.setAttribute('fill', 'none');
    s.setAttribute('stroke', 'currentColor');
    s.setAttribute('stroke-width', '1.8');
    s.setAttribute('stroke-linecap', 'round');
    s.setAttribute('stroke-linejoin', 'round');
    s.setAttribute('aria-hidden', 'true');
    const p = document.createElementNS('http://www.w3.org/2000/svg', 'path');
    p.setAttribute('d', P[name] || P.box);
    s.appendChild(p);
    return s;
  }

  // ==== qsearch: the one search box of every list (as ZIGMon 5.89) ====================================================
  // EVERY search or filter box over a list on these pages is this one, and a new one must be too - the same box as
  // ZIGMon's own pages (test/qsearch_inputs.py fails on a box with a "Filter"/"Find"/"Search" placeholder or
  // type=search here that is not given to qsAttach). A funnel and an x at the box's right edge; the funnel, or
  // Ctrl+Space in the box, opens the suggestions (the columns, then what a column holds, most first); a space is AND,
  // OR or | either, -word or NOT word not, ( ) a group, field:a,b any of them, * anything, "quoted words" as they are.
  // The core and the box below are ZIGMon's, byte for byte (web/index.php, between the same marker lines):
  // change them there and copy them here - test/qsearch_inputs.py fails while the two differ. Their look is in
  // app.css (.qs-*), on this page's colours. Everything runs here in the browser: values are counted only while
  // the suggestions are open, and capped.
// ---- qsearch core (begin) ----
function qsLex(s) {
  var out = [], i = 0, n = s.length, c, sep = /[\s()|]/;
  while (i < n) {
    c = s.charAt(i);
    if (/\s/.test(c)) { i++; continue; }
    if (c === '(') { out.push({t: '('}); i++; continue; }
    if (c === ')') { out.push({t: ')'}); i++; continue; }
    if (c === '|') { while (s.charAt(i) === '|') i++; out.push({t: 'or'}); continue; }
    if (c === '&' && (s.charAt(i + 1) === '&' || /\s/.test(s.charAt(i + 1)) || i + 1 >= n)) { while (s.charAt(i) === '&') i++; continue; }
    var neg = false;
    while (s.charAt(i) === '-' && i + 1 < n && !/[\s)|]/.test(s.charAt(i + 1))) {
      if (neg) out.push({t: 'not'});                   // --word: not not
      neg = true; i++;
    }
    if (neg && s.charAt(i) === '(') { out.push({t: 'not'}); continue; }
    var raw = '', quoted = false;
    while (i < n) {
      c = s.charAt(i);
      if (c === '"') {
        var e = s.indexOf('"', i + 1);
        if (e < 0) e = n;
        raw += s.slice(i, Math.min(e + 1, n)); quoted = true; i = e + 1;
        continue;
      }
      if (sep.test(c)) break;
      raw += c; i++;
    }
    if (!quoted && raw === '-') continue;              // a minus with nothing after it yet
    if (!neg && !quoted && (raw === 'OR')) { out.push({t: 'or'}); continue; }
    if (!neg && !quoted && (raw === 'AND')) continue;
    if (!neg && !quoted && (raw === 'NOT')) { out.push({t: 'not'}); continue; }
    if (neg) out.push({t: 'not'});
    var term = {t: 'term', raw: raw.replace(/"/g, ''), f: '', v: []};
    var m = /^([A-Za-z_][\w.-]*):([\s\S]*)$/.exec(raw);
    if (m) {
      term.f = m[1].toLowerCase();
      // a,b,"c,d" - the commas outside the quotes part them
      var parts = [], cur = '', q = false;
      for (var j = 0; j < m[2].length; j++) {
        var ch = m[2].charAt(j);
        if (ch === '"') { q = !q; continue; }
        if (ch === ',' && !q) { parts.push(cur); cur = ''; continue; }
        cur += ch;
      }
      parts.push(cur);
      term.v = parts.filter(function (x) { return x !== ''; });
    } else {
      term.v = term.raw === '' ? [] : [term.raw];
    }
    if (!term.v.length && !term.f) continue;           // "" alone: nothing
    out.push(term);
  }
  return out;
}
// The tree of what is typed: {t: 'and'|'or', c: [...]}, {t: 'not', c: node}, {t: 'term', f, v, raw} - or null for
// nothing. Never throws: a bracket not closed is closed at the end, one too many is passed over, an OR or a
// minus with nothing after it is left out (it is still being typed).
function qsParse(text) {
  var toks, at = 0;
  try { toks = qsLex(String(text === null || text === undefined ? '' : text)); } catch (e) { return null; }
  var both = function (t, parts) {
    parts = parts.filter(Boolean);
    return !parts.length ? null : parts.length === 1 ? parts[0] : {t: t, c: parts};
  };
  var unary = function () {
    var tk = toks[at];
    if (tk.t === 'not') {
      at++;
      if (at >= toks.length || toks[at].t === 'or' || toks[at].t === ')') return null;
      var u = unary();
      return u ? {t: 'not', c: u} : null;
    }
    if (tk.t === '(') {
      at++;
      var g = orx();
      if (at < toks.length && toks[at].t === ')') at++;
      return g;
    }
    at++;
    return tk.t === 'term' ? tk : null;
  };
  var andx = function () {
    var parts = [];
    while (at < toks.length && toks[at].t !== 'or' && toks[at].t !== ')') parts.push(unary());
    return both('and', parts);
  };
  var orx = function () {
    var parts = [andx()];
    while (at < toks.length && toks[at].t === 'or') { at++; parts.push(andx()); }
    return both('or', parts);
  };
  try {
    var res = orx();
    while (at < toks.length) { at++; res = both('and', [res, orx()]); }   // a ")" too many
    return res;
  } catch (e) {
    return both('and', String(text).split(/\s+/).filter(Boolean).map(function (w) { return {t: 'term', f: '', raw: w, v: [w]}; }));
  }
}
function qsLower(s) { return String(s).toLowerCase(); }
function qsList(v) {
  if (v === null || v === undefined || v === false) return [];
  if (Array.isArray(v)) {
    var out = [];
    v.forEach(function (x) { if (x !== null && x !== undefined && x !== '') out.push(String(x)); });
    return out;
  }
  return v === '' ? [] : [String(v)];
}
function qsIp4(s) {
  var m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.exec(s);
  if (!m || +m[1] > 255 || +m[2] > 255 || +m[3] > 255 || +m[4] > 255) return null;
  return ((+m[1] * 16777216) + (+m[2] << 16) + (+m[3] << 8) + (+m[4])) >>> 0;
}
// one value looked for: as a piece of the text, as a pattern with * in it (the whole value), as a subnet
function qsPattern(v, norm) {
  var cidr = /^(\d{1,3}(?:\.\d{1,3}){3})\/(\d{1,2})$/.exec(v);
  if (cidr && qsIp4(cidr[1]) !== null && +cidr[2] <= 32) {
    var bits = +cidr[2], mask = bits ? (0xffffffff << (32 - bits)) >>> 0 : 0, net = (qsIp4(cidr[1]) & mask) >>> 0;
    return {cidr: true, test: function (x) {
      var all = String(x).match(/\d{1,3}(?:\.\d{1,3}){3}/g) || [];
      for (var i = 0; i < all.length; i++) {
        var ip = qsIp4(all[i]);
        if (ip !== null && ((ip & mask) >>> 0) === net) return true;
      }
      return false;
    }};
  }
  var lv = norm(v);
  if (v.indexOf('*') >= 0) {
    if (/^\*+$/.test(v)) return {any: true, test: function (x) { return x !== ''; }};
    var re = new RegExp('^' + lv.split('*').map(function (p) { return p.replace(/[.+?^${}()|[\]\\]/g, '\\$&'); }).join('[^\\n]*') + '$', 'm');
    return {glob: true, test: function (x) { return re.test(x); }};
  }
  return {test: function (x) { return x.indexOf(lv) >= 0; }};
}
// A function that says whether a row is wanted, or null when nothing is asked (the list is shown whole).
function qsCompile(text, spec) {
  spec = spec || {};
  var ast = typeof text === 'object' && text !== null ? text : qsParse(text);
  if (!ast) return null;
  var norm = spec.norm || qsLower;
  var byKey = {};
  (spec.fields || []).forEach(function (f) {
    byKey[f.k.toLowerCase()] = f;
    (f.also || []).forEach(function (a) { byKey[String(a).toLowerCase()] = f; });
  });
  var fields = spec.fields || [];
  // phrase: a list that always read what was typed as one piece of text keeps doing so for plain words
  // ("field gw 05" is not "Field gw 005"); the moment a word of the syntax is in it, it is read as the rest are
  if (spec.phrase && typeof text === 'string' && !/["*()|]/.test(text)) {
    var plain = (ast.t === 'term' ? [ast] : ast.t === 'and' ? ast.c : []).every(function (n) {
      return n.t === 'term' && (!n.f || !byKey[n.f]) && n.v.length === 1;
    });
    if (plain && (ast.t === 'term' || ast.t === 'and')) {
      var whole = text.trim();
      ast = {t: 'term', f: '', raw: whole, v: [whole]};
    }
  }
  var valsOf = function (ctx, f) {
    var k = f.k;
    if (!ctx.vals[k]) {
      var fn = f.norm || norm;
      ctx.vals[k] = qsList(f.get(ctx.row)).map(function (x) { return fn(x); });
    }
    return ctx.vals[k];
  };
  var hayOf = function (ctx) {
    if (ctx.hay === undefined) {
      if (spec.text) ctx.hay = norm(String(spec.text(ctx.row) || ''));
      else {
        var all = [];
        fields.forEach(function (f) { if (f.any !== false) all = all.concat(qsList(f.get(ctx.row))); });
        ctx.hay = norm(all.join('\n'));
      }
    }
    return ctx.hay;
  };
  var build = function (node) {
    if (node.t === 'and' || node.t === 'or') {
      var kids = node.c.map(build);
      return node.t === 'and'
        ? function (ctx) { for (var i = 0; i < kids.length; i++) if (!kids[i](ctx)) return false; return true; }
        : function (ctx) { for (var i = 0; i < kids.length; i++) if (kids[i](ctx)) return true; return false; };
    }
    if (node.t === 'not') { var inner = build(node.c); return function (ctx) { return !inner(ctx); }; }
    var f = node.f ? byKey[node.f] : null;
    if (f) {
      if (!node.v.length) return function () { return true; };       // "room:" - still being typed
      var pats = node.v.map(function (v) { return qsPattern(v, f.norm || norm); });
      return function (ctx) {
        var vals = valsOf(ctx, f);
        for (var p = 0; p < pats.length; p++) {
          for (var i = 0; i < vals.length; i++) if (pats[p].test(vals[i])) return true;
        }
        return false;
      };
    }
    // a word, or a field this list has not: the whole of it, looked for anywhere
    var word = node.f ? node.raw : node.v[0];
    var pat = qsPattern(word, norm);
    var lw = norm(word);
    return function (ctx) {
      if (spec.word && spec.word(ctx.row, word, lw)) return true;
      if (!pat.glob && !pat.cidr && !pat.any) return hayOf(ctx).indexOf(lw) >= 0;
      if (pat.test(hayOf(ctx))) return true;
      for (var i = 0; i < fields.length; i++) {
        var vals = valsOf(ctx, fields[i]);
        for (var j = 0; j < vals.length; j++) if (pat.test(vals[j])) return true;
      }
      return false;
    };
  };
  var fn;
  try { fn = build(ast); } catch (e) {
    var words = String(text).toLowerCase().split(/\s+/).filter(Boolean);
    fn = function (ctx) { var h = hayOf(ctx); return words.every(function (w) { return h.indexOf(w) >= 0; }); };
  }
  return function (row) {
    try { return !!fn({row: row, vals: {}, hay: undefined}); } catch (e) { return true; }
  };
}
// the words looked for (not those after a minus): what a list may mark in what it shows
function qsWords(text) {
  var out = [];
  var walk = function (n, neg) {
    if (!n) return;
    if (n.t === 'not') return walk(n.c, !neg);
    if (n.c) return n.c.forEach(function (x) { walk(x, neg); });
    if (!neg) n.v.forEach(function (v) { if (v.indexOf('*') < 0) out.push(v.toLowerCase()); });
  };
  walk(typeof text === 'object' ? text : qsParse(text), false);
  return out;
}
// ---- qsearch core (end) ----
// ---- qsearch box (begin) ----
var QS = {pop: null, input: null, spec: null, sel: -1, items: [], cache: {}, cacheRows: null, timer: 0, watch: 0};
var QS_SVG = {
  funnel: '<svg viewBox="0 0 24 24" width="15" height="15" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4 5h16l-6.2 7.4V18l-3.6 2v-7.6z"/></svg>',
  close: '<svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" aria-hidden="true"><path d="M6.5 6.5l11 11M17.5 6.5l-11 11"/></svg>'
};
function qsIsOpen() { return !!(QS.pop && !QS.pop.hidden && QS.input); }
// one set of page-wide listeners for the one suggestion box, put on once here
function qsOutside(e) {
  if (!qsIsOpen()) return;
  if (QS.pop.contains(e.target) || (QS.input._qs && QS.input._qs.wrap.contains(e.target))) return;
  qsClose();
}
function qsAgain() { if (qsIsOpen()) qsPlace(); }
document.addEventListener('mousedown', qsOutside, true);
window.addEventListener('resize', qsAgain);
document.addEventListener('scroll', qsAgain, true);
function qsEl(tag, cls, text) {
  var e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined && text !== null) e.textContent = String(text);
  return e;
}
// Wraps the box (where it stands, if it stands anywhere) and returns what to put on the page in its place.
function qsAttach(input, spec) {
  if (!input) return input;
  spec = spec || {};
  if (input._qs) { input._qs.spec = spec; return input._qs.wrap; }
  var wrap = qsEl('span', 'qs');
  var btns = qsEl('span', 'qs-btns');
  var x = qsEl('button', 'qs-x');
  x.type = 'button'; x.tabIndex = -1; x.innerHTML = QS_SVG.close;
  x.title = 'Clear'; x.setAttribute('aria-label', 'Clear the search');
  var f = qsEl('button', 'qs-f');
  f.type = 'button'; f.tabIndex = -1; f.innerHTML = QS_SVG.funnel;
  f.title = 'What to search by, and how (Ctrl+Space)'; f.setAttribute('aria-label', 'Search help and suggestions');
  btns.appendChild(x); btns.appendChild(f);
  if (input.parentNode) input.parentNode.replaceChild(wrap, input);
  wrap.appendChild(input);
  wrap.appendChild(btns);
  input.classList.add('qs-in');
  input.setAttribute('autocomplete', 'off');
  input.setAttribute('aria-autocomplete', 'list');
  if (!input.title) input.title = 'A space is AND, OR either, -word not, field:value - Ctrl+Space or the funnel shows what there is';
  var me = {wrap: wrap, input: input, spec: spec, prev: input.value || '', fitted: false};
  input._qs = me;
  var mark = function () {
    x.hidden = !input.value;
    wrap.classList.toggle('qs-has', !!input.value);
  };
  mark();
  me.mark = mark;
  // the box keeps the size and place it had on the row: what its own rules gave it goes to the wrap
  var fit = function () {
    if (me.fitted || !wrap.isConnected || !window.getComputedStyle) return me.fitted;
    if (!wrap.getClientRects().length) return false;
    me.fitted = true;
    try {
      wrap.classList.add('qs-m');                      // measured as it stood, without the wrap
      var live = getComputedStyle(input), p = wrap.parentNode, ps = getComputedStyle(p), cs = {};
      ['display', 'flexGrow', 'flexShrink', 'flexBasis', 'alignSelf', 'order', 'minWidth', 'maxWidth', 'paddingRight',
       'marginTop', 'marginRight', 'marginBottom', 'marginLeft'].forEach(function (k) { cs[k] = live[k]; });
      var flexy = /flex|grid/.test(ps.display);
      var wide = input.getBoundingClientRect().width;
      var room = p.clientWidth - (parseFloat(ps.paddingLeft) || 0) - (parseFloat(ps.paddingRight) || 0);
      var block = /^(block|flex|grid)$/.test(cs.display) || (!flexy && room > 0 && wide >= room - 1);
      var s = wrap.style;
      wrap.classList.remove('qs-m');
      s.display = block && !flexy ? 'flex' : '';
      if (block && !flexy) s.width = '100%';
      if (flexy) { s.flexGrow = cs.flexGrow; s.flexShrink = cs.flexShrink; s.flexBasis = cs.flexBasis; s.alignSelf = cs.alignSelf; s.order = cs.order; }
      if (cs.minWidth && cs.minWidth !== 'auto') s.minWidth = cs.minWidth;
      if (cs.maxWidth && cs.maxWidth !== 'none') s.maxWidth = cs.maxWidth;
      ['marginTop', 'marginRight', 'marginBottom', 'marginLeft'].forEach(function (k) { if (parseFloat(cs[k])) s[k] = cs[k]; });
      // a box that had a width of its own keeps it (and may still shrink); one that grew, grows
      var across = /flex/.test(ps.display) && !/column/.test(ps.flexDirection);
      if (across && cs.flexBasis === 'auto' && !(parseFloat(cs.flexGrow) > 0) && wide) s.flexBasis = wide + 'px';
      if (flexy && !across && block) s.width = 'auto';
      if (!flexy && !block && wide) s.width = wide + 'px';
      var is = input.style;
      is.margin = '0'; is.minWidth = '0'; is.maxWidth = 'none'; is.width = '100%'; is.flex = '1 1 auto';
      var coarse = window.matchMedia && window.matchMedia('(pointer:coarse)').matches;
      is.paddingRight = ((parseFloat(cs.paddingRight) || 0) + (coarse ? 62 : 46)) + 'px';
    } catch (e) { wrap.classList.remove('qs-m'); }
    return true;
  };
  if (!fit() && typeof ResizeObserver === 'function') {
    var ro = new ResizeObserver(function () { if (fit()) ro.disconnect(); });
    ro.observe(wrap);
  }
  x.addEventListener('mousedown', function (e) { e.preventDefault(); });
  x.addEventListener('click', function (e) {
    e.preventDefault(); e.stopPropagation();
    input.value = ''; qsChanged(input);
    qsClose();
    try { input.focus(); } catch (er) {}
  });
  f.addEventListener('mousedown', function (e) { e.preventDefault(); });
  f.addEventListener('click', function (e) {
    e.preventDefault(); e.stopPropagation();
    if (qsIsOpen() && QS.input === input) { qsClose(); return; }
    try { input.focus(); } catch (er) {}
    qsOpen(input);
  });
  input.addEventListener('keydown', function (e) {
    if ((e.key === ' ' || e.code === 'Space') && (e.ctrlKey || e.metaKey) && !e.altKey) {
      e.preventDefault(); e.stopImmediatePropagation();
      qsOpen(input);
      return;
    }
    if (!qsIsOpen() || QS.input !== input) return;
    var k = e.key, stop = function () { e.preventDefault(); e.stopImmediatePropagation(); };
    if (k === 'ArrowDown' || k === 'ArrowUp') {
      stop();
      var pick = qsPickable();
      if (!pick.length) return;
      var at = pick.indexOf(QS.sel);
      at = k === 'ArrowDown' ? (at < 0 ? 0 : Math.min(pick.length - 1, at + 1)) : (at <= 0 ? 0 : at - 1);
      qsSelect(pick[at], true);
    } else if (k === 'Escape') {
      stop(); qsClose();
    } else if (k === 'Tab' && !e.shiftKey) {
      var pk = qsPickable();
      if (!pk.length) { qsClose(); return; }
      stop(); qsTake(QS.sel >= 0 ? QS.sel : pk[0]);
    } else if (k === 'Enter') {
      if (QS.sel >= 0 && QS.items[QS.sel] && QS.items[QS.sel].take) { stop(); qsTake(QS.sel); }
      else qsClose();
    }
  }, true);
  input.addEventListener('keyup', function (e) { if (e.key === ' ' && e.ctrlKey) e.preventDefault(); });
  input.addEventListener('input', function (e) {
    var was = me.prev;
    me.prev = input.value;
    mark();
    if (qsIsOpen() && QS.input === input) { qsSoon(); return; }
    if (document.activeElement !== input || !e || e.isTrusted === false) return;
    // a first letter typed into an empty box, or a column's name and its colon: what there is, at once
    // (a whole word put in at once - pasted, or filled in - is left alone)
    if (!was && input.value.length === 1) { qsOpen(input); return; }
    if (e.data === ':' && qsTokenAt(input).field) qsOpen(input);
  });
  input.addEventListener('keyup', function (e) {
    if (qsIsOpen() && QS.input === input && /^(ArrowLeft|ArrowRight|Home|End)$/.test(e.key)) qsSoon();
  });
  input.addEventListener('focus', function () {
    // drawn again under the hand (a list that redraws its own box): the suggestions go with it
    if (qsIsOpen() && QS.input !== input && !QS.input.isConnected && QS.input.dataset.keep
        && QS.input.dataset.keep === input.dataset.keep) { QS.input = input; QS.spec = input._qs.spec; qsPlace(); }
  });
  input.addEventListener('blur', function () {
    setTimeout(function () {
      if (QS.input === input && document.activeElement !== input) qsClose();
    }, 120);
  });
  input.addEventListener('click', function () { if (qsIsOpen() && QS.input === input) qsSoon(); });
  return wrap;
}
// what is typed was changed here: the list hears it as it hears typing
function qsChanged(input) {
  if (input._qs) { input._qs.prev = input.value; input._qs.mark(); }
  var ev;
  try { ev = new Event('input', {bubbles: true}); } catch (e) { ev = document.createEvent('Event'); ev.initEvent('input', true, true); }
  input.dispatchEvent(ev);
}
// the word the cursor is in: where it starts and ends, a minus before it, a column named in it
function qsTokenAt(input) {
  var v = input.value || '', caret = input.selectionStart === null || input.selectionStart === undefined ? v.length : input.selectionStart;
  var start = 0, q = false, i, c;
  for (i = 0; i < caret; i++) {
    c = v.charAt(i);
    if (c === '"') q = !q;
    else if (!q && /[\s()|]/.test(c)) start = i + 1;
  }
  var end = caret;
  for (i = caret; i < v.length; i++) {
    c = v.charAt(i);
    if (c === '"') q = !q;
    else if (!q && /[\s()|]/.test(c)) break;
    end = i + 1;
  }
  var tok = v.slice(start, end), neg = '', body = tok;
  if (/^-/.test(body)) { neg = '-'; body = body.slice(1); }
  var out = {start: start, end: end, neg: neg, word: body.replace(/"/g, ''), field: null, vstart: start + neg.length};
  var m = /^([A-Za-z_][\w.-]*):([\s\S]*)$/.exec(body);
  var spec = input._qs && input._qs.spec;
  if (m && spec) {
    var key = m[1].toLowerCase();
    var f = (spec.fields || []).filter(function (x) { return x.k.toLowerCase() === key || (x.also || []).map(qsLower).indexOf(key) >= 0; })[0];
    if (f) {
      var rest = m[2], seg = 0, qq = false;
      for (i = 0; i < rest.length; i++) {
        c = rest.charAt(i);
        if (c === '"') qq = !qq;
        else if (c === ',' && !qq) seg = i + 1;
      }
      out.field = f;
      out.vstart = start + neg.length + m[1].length + 1 + seg;
      out.word = rest.slice(seg).replace(/"/g, '');
    }
  }
  return out;
}
function qsQuote(v) {
  v = String(v);
  return /[\s,()"|]/.test(v) || v === 'OR' || v === 'AND' || v === 'NOT' || /^-/.test(v) ? '"' + v.replace(/"/g, '') + '"' : v;
}
// a column's values in what is shown, most first; worked out once per opening
function qsValues(spec, f) {
  var seen = {}, list = [], rows = [];
  try { rows = (spec.rows && spec.rows()) || []; } catch (e) { rows = []; }
  // what is shown has changed under it (a list asked again of the daemon): counted afresh
  if (rows !== QS.cacheRows) { QS.cache = {}; QS.cacheRows = rows; }
  if (QS.cache[f.k]) return QS.cache[f.k];
  for (var i = 0; i < rows.length && list.length < 5000; i++) {
    var vals;
    try { vals = qsList(f.get(rows[i])); } catch (e) { vals = []; }
    var once = {};
    for (var j = 0; j < vals.length; j++) {
      var v = vals[j].trim();
      if (!v || v.length > 120) continue;
      var key = v.toLowerCase();
      if (once[key]) continue;
      once[key] = 1;
      if (seen[key]) seen[key].n++;
      else { seen[key] = {v: v, n: 1, lc: key}; list.push(seen[key]); }
    }
  }
  list.sort(function (a, b) { return b.n - a.n || (a.lc < b.lc ? -1 : a.lc > b.lc ? 1 : 0); });
  QS.cache[f.k] = list;
  return list;
}
function qsOpen(input) {
  var me = input._qs;
  if (!me) return;
  if (me.spec.off && me.spec.off()) return;
  if (!QS.pop) {
    QS.pop = qsEl('div', 'qs-pop');
    QS.pop.hidden = true;
    QS.pop.setAttribute('role', 'listbox');
    QS.pop.addEventListener('mousedown', function (e) { e.preventDefault(); });
    document.body.appendChild(QS.pop);
  }
  if (!qsIsOpen() || QS.input !== input) QS.cache = {};
  QS.input = input; QS.spec = me.spec;
  me.wrap.classList.add('qs-on');
  input.setAttribute('aria-expanded', 'true');
  QS.pop.hidden = false;
  qsPaint();
  clearInterval(QS.watch);
  // a box taken off the page (its list drawn anew without it) takes its suggestions with it
  QS.watch = setInterval(function () {
    if (!qsIsOpen()) { clearInterval(QS.watch); return; }
    if (!QS.input.isConnected || !QS.input.getClientRects().length) {
      var keep = QS.input.dataset.keep, now = keep && document.activeElement && document.activeElement._qs
        && document.activeElement.dataset.keep === keep ? document.activeElement : null;
      if (now) { QS.input = now; QS.spec = now._qs.spec; qsPlace(); } else qsClose();
    }
  }, 300);
}
function qsClose() {
  clearTimeout(QS.timer);
  clearInterval(QS.watch);
  if (QS.input && QS.input._qs) { QS.input._qs.wrap.classList.remove('qs-on'); QS.input.setAttribute('aria-expanded', 'false'); }
  if (QS.pop) { QS.pop.hidden = true; QS.pop.textContent = ''; }
  QS.input = null; QS.items = []; QS.sel = -1;
}
function qsSoon() {
  clearTimeout(QS.timer);
  QS.timer = setTimeout(function () { if (qsIsOpen()) qsPaint(); }, 60);
}
function qsPickable() {
  var out = [];
  QS.items.forEach(function (it, i) { if (it.take) out.push(i); });
  return out;
}
function qsSelect(i, scroll) {
  QS.sel = i;
  Array.prototype.forEach.call(QS.pop.querySelectorAll('.qs-row'), function (r) {
    var on = +r.dataset.i === i;
    r.classList.toggle('on', on);
    r.setAttribute('aria-selected', on ? 'true' : 'false');
    if (on && scroll && r.scrollIntoView) r.scrollIntoView({block: 'nearest'});
  });
}
function qsHit(text, word) {
  var s = qsEl('span', 'qs-val');
  var at = word ? String(text).toLowerCase().indexOf(word.toLowerCase()) : -1;
  if (at < 0) { s.textContent = text; return s; }
  s.appendChild(document.createTextNode(text.slice(0, at)));
  s.appendChild(qsEl('mark', '', text.slice(at, at + word.length)));
  s.appendChild(document.createTextNode(text.slice(at + word.length)));
  return s;
}
function qsPaint() {
  var input = QS.input, spec = QS.spec, pop = QS.pop;
  if (!input || !pop) return;
  var t = qsTokenAt(input), fields = spec.fields || [];
  var items = [], head = '', note = '';
  var word = t.word, lw = word.toLowerCase();
  if (t.field) {
    var f = t.field;
    head = 'What ' + f.label + ' holds' + (spec.partial ? ' in what is shown' : '') + ', most first \u2014 ' + f.k + ':';
    if (f.suggest === false) note = 'Type what to look for in ' + f.label + (f.ex ? ' \u2014 e.g. ' + f.ex : '');
    else {
      var vals = qsValues(spec, f).filter(function (x) { return !lw || x.lc.indexOf(lw) >= 0; });
      vals.slice(0, 200).forEach(function (x) { items.push({value: x, take: true}); });
      if (!vals.length) note = lw ? 'Nothing shown has \u201c' + word + '\u201d in ' + f.label + ' \u2014 it is looked for all the same'
        : 'Nothing shown has a ' + f.label + ' yet';
    }
  } else {
    head = 'The columns of this list \u2014 or type a word to find it anywhere';
    fields.forEach(function (x) {
      if (!lw || x.k.toLowerCase().indexOf(lw) === 0 || String(x.label).toLowerCase().indexOf(lw) >= 0
          || (x.also || []).some(function (a) { return String(a).toLowerCase().indexOf(lw) === 0; })) items.push({field: x, take: true});
    });
    if (lw && lw.length >= 1) {
      var more = [];
      fields.forEach(function (x) {
        if (x.suggest === false) return;
        qsValues(spec, x).forEach(function (v) { if (v.lc.indexOf(lw) >= 0 && more.length < 400) more.push({field: x, value: v, take: true}); });
      });
      more.sort(function (a, b) {
        var pa = a.value.lc.indexOf(lw) === 0 ? 0 : 1, pb = b.value.lc.indexOf(lw) === 0 ? 0 : 1;
        return pa - pb || b.value.n - a.value.n;
      });
      if (more.length) {
        items.push({head: 'Columns that hold \u201c' + word + '\u201d, most first'});
        items = items.concat(more.slice(0, 12));
      }
      if (!items.length) note = 'Enter looks for \u201c' + word + '\u201d anywhere in a row';
    }
  }
  QS.items = items;
  pop.textContent = '';
  pop.appendChild(qsEl('div', 'qs-head', head));
  var list = qsEl('div', 'qs-list');
  items.forEach(function (it, i) {
    if (it.head) { list.appendChild(qsEl('div', 'qs-head qs-sub', it.head)); return; }
    var r = qsEl('div', 'qs-row' + (it.value ? ' qs-v' : ''));
    r.dataset.i = i;
    r.setAttribute('role', 'option');
    if (it.field && !it.value) {
      r.appendChild(qsEl('b', 'qs-k', it.field.k + ':'));
      r.appendChild(qsEl('span', 'qs-l', it.field.label));
      if (it.field.ex) r.appendChild(qsEl('span', 'qs-ex', it.field.ex));
    } else {
      if (it.field) r.appendChild(qsEl('b', 'qs-k', it.field.k + ':'));
      r.appendChild(qsHit(it.value.v, word));
      r.appendChild(qsEl('span', 'qs-n', it.value.n));
    }
    r.addEventListener('click', function () { qsTake(i); });
    list.appendChild(r);
  });
  pop.appendChild(list);
  if (note) pop.appendChild(qsEl('div', 'qs-none', note));
  var foot = qsEl('div', 'qs-foot');
  [[['field:a,b'], ' any of them'], [['-field:value'], ' not'], [['*'], ' anything'], [['(a OR b)'], ' either'],
   [['\u2191\u2193', ' and ', 'Tab', ' or ', 'Enter'], ' take one'], [['Esc'], ' closes'], [['Ctrl+Space'], ' opens it']]
    .forEach(function (p, i) {
      var s = qsEl('span', 'qs-tip' + (i >= 4 ? ' qs-kb' : ''));
      if (i) foot.appendChild(qsEl('span', 'qs-dot' + (i >= 4 ? ' qs-kb' : ''), '\u00b7'));
      p[0].forEach(function (w, j) { s.appendChild(j % 2 ? document.createTextNode(w) : qsEl(i < 4 ? 'code' : 'kbd', '', w)); });
      s.appendChild(document.createTextNode(p[1]));
      foot.appendChild(s);
    });
  pop.appendChild(foot);
  // the first of them is the one Enter takes - unless a word is being typed, which Enter keeps as it is
  var pick = qsPickable();
  QS.sel = pick.length && (t.field || !lw) ? pick[0] : -1;
  qsSelect(QS.sel, false);
  qsPlace();
}
function qsPlace() {
  var input = QS.input, pop = QS.pop;
  if (!input || !pop || !input._qs) return;
  var r = input._qs.wrap.getBoundingClientRect();
  if (!r.width && !r.height) return;
  var vw = window.innerWidth || document.documentElement.clientWidth, vh = window.innerHeight || document.documentElement.clientHeight;
  var w = Math.min(vw - 16, Math.max(r.width, 380));
  var left = Math.max(8, Math.min(r.left, vw - 8 - w));
  pop.style.width = w + 'px';
  pop.style.left = left + 'px';
  var below = vh - r.bottom - 10, above = r.top - 10;
  var up = below < 220 && above > below;
  var room = Math.max(140, Math.min(440, up ? above : below));
  pop.style.maxHeight = room + 'px';
  if (up) { pop.style.top = ''; pop.style.bottom = (vh - r.top + 4) + 'px'; }
  else { pop.style.bottom = ''; pop.style.top = (r.bottom + 4) + 'px'; }
}
function qsTake(i) {
  var it = QS.items[i], input = QS.input;
  if (!it || !it.take || !input) return;
  var t = qsTokenAt(input), v = input.value;
  var put, from, to = t.end, close = false;
  if (it.field && !it.value) {
    from = t.start; put = t.neg + it.field.k + ':';
  } else if (t.field && !it.field) {
    from = t.vstart; put = qsQuote(it.value.v); close = true;
  } else {
    from = t.start; put = t.neg + it.field.k + ':' + qsQuote(it.value.v); close = true;
  }
  var after = v.slice(to);
  if (close && !/^\s/.test(after)) put += ' ';
  input.value = v.slice(0, from) + put + after;
  var caret = from + put.length;
  try { input.setSelectionRange(caret, caret); } catch (e) {}
  qsChanged(input);
  if (close) qsClose(); else qsPaint();
  try { input.focus(); } catch (e) {}
}
// ---- qsearch box (end) ----

  // ---- state and API -----------------------------------------------------------------------
  const S = { session: null, csrf: '', modules: [], poll: null, jobs: {}, pageToken: 0, fmt: { date: 'dmy', h12: false, tz_off: 0 }, pendTimer: null };

  class ApiError extends Error {
    constructor(status, body) { super((body && body.error) || ('HTTP ' + status)); this.status = status; this.body = body; }
  }
  async function api(path, body, method) {
    const opts = { method: method || (body === undefined ? 'GET' : 'POST'), credentials: 'same-origin', cache: 'no-store', headers: {} };
    if (opts.method === 'POST') {
      opts.headers['Content-Type'] = 'application/json';
      opts.headers['X-Gw-Csrf'] = S.csrf || '1';
      opts.body = JSON.stringify(body || {});
    }
    let r;
    try { r = await fetch('/api' + path, opts); } catch (e) { throw new ApiError(0, { error: 'the gateway does not answer' }); }
    let j = null;
    try { j = await r.json(); } catch (e) { j = null; }
    if (r.status === 401 && path !== '/login' && path !== '/session' && path !== '/sso') { S.csrf = ''; setTimeout(boot, 0); }
    if (!r.ok) throw new ApiError(r.status, j);
    return j || {};
  }

  let toastTimer = null;
  // (1.5.6) a toast: an icon of its kind, the words, and it fades away (not a bare box that vanishes)
  function toast(msg, kind) {
    const t = $('#toast');
    t.className = 'toast ' + (kind || '');
    t.replaceChildren(h('span.toast-ic', icon(kind === 'ok' ? 'check' : kind === 'crit' || kind === 'warn' ? 'alert' : 'info')), h('span.toast-t', msg));
    t.setAttribute('role', kind === 'crit' ? 'alert' : 'status');
    t.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => {
      t.classList.add('out');
      toastTimer = setTimeout(() => { t.hidden = true; t.classList.remove('out'); }, 220);
    }, kind === 'crit' ? 6000 : 3200);
  }
  function fail(e) { toast(e && e.message ? e.message : String(e), 'crit'); }
  /* (5.78.1 / gateway 1.6.1) Pasting always works and never cuts silently: a value copied out of a JSON file
     ("QY1z...",) loses its double quotes and the comma after them, line breaks in a one-line box become spaces, and a
     box with a length limit gets the whole cleaned value (the check on saving says when it is too long) - before, a
     key pasted with its quotes was cut to the limit and looked as if nothing had been pasted. Only plain one-line
     boxes; a box that handles its own paste (the PIN, the codes) is left alone. */
  function pasteClean(t) {
    t = String(t || '').replace(/[\r\n\t]+/g, ' ').trim();
    if (t.charAt(0) === '"') {
      t = t.replace(/\s*,$/, '');                                   // "value", as a JSON line has it
      if (t.length >= 2 && t.charAt(t.length - 1) === '"') t = t.slice(1, -1).trim();
    }
    return t;
  }
  document.addEventListener('paste', function (e) {
    var box = e.target;
    if (e.defaultPrevented || !box || box.tagName !== 'INPUT' || box.readOnly || box.disabled) return;
    var type = (box.getAttribute('type') || 'text').toLowerCase();
    if (['text', 'password', 'search', 'url', 'email', 'tel', ''].indexOf(type) < 0) return;
    var max = box.maxLength > 0 ? box.maxLength : 0;
    if (max && max < 8) return;
    var raw = ((e.clipboardData || window.clipboardData) || {getData: function () { return ''; }}).getData('text') || '';
    var t = pasteClean(raw);
    if (t === raw && !(max && raw.length + box.value.length > max)) return;   // the browser's own paste does it
    var a = box.selectionStart, b = box.selectionEnd;
    if (typeof a !== 'number' || typeof b !== 'number') return;
    e.preventDefault();
    box.setRangeText(t, a, b, 'end');
    box.dispatchEvent(new Event('input', {bubbles: true}));
  });


  async function withBusy(btn, fn) {
    if (btn) { btn.classList.add('busy'); btn.disabled = true; }
    try { return await fn(); } catch (e) { fail(e); } finally { if (btn) { btn.classList.remove('busy'); btn.disabled = false; } }
  }

  function ago(ts) {
    if (!ts) return '';
    const s = Math.max(0, Math.round(Date.now() / 1000 - ts));
    if (s < 45) return 'just now';
    if (s < 3600) return Math.round(s / 60) + ' min ago';
    if (s < 86400) return Math.round(s / 3600) + ' h ago';
    return Math.round(s / 86400) + ' d ago';
  }
  function dur(s) {
    s = s | 0;
    const d = Math.floor(s / 86400), hh = Math.floor(s / 3600) % 24, mm = Math.floor(s / 60) % 60;
    return d ? d + 'd ' + hh + 'h' : hh ? hh + 'h ' + mm + 'm' : mm + 'm ' + (s % 60) + 's';
  }
  function bytes(n) { return n >= 1048576 ? (n / 1048576).toFixed(n >= 10485760 ? 0 : 1) + ' MB' : Math.round(n / 1024) + ' KB'; }
  // (1.0.2) Times in the gateway's zone and formats (System > Network > Time). The gateway sends
  // UTC epoch seconds and its current offset; the browser's own zone is not used.
  const z2 = (n) => String(n).padStart(2, '0');
  function tparts(ts) {
    const d = new Date((ts + (S.fmt.tz_off || 0)) * 1000);
    return { y: d.getUTCFullYear(), m: d.getUTCMonth() + 1, d: d.getUTCDate(), H: d.getUTCHours(), M: d.getUTCMinutes(), s: d.getUTCSeconds() };
  }
  function fmtDate(ts) {
    const p = tparts(ts);
    return S.fmt.date === 'mdy' ? z2(p.m) + '/' + z2(p.d) + '/' + p.y : S.fmt.date === 'ymd' ? p.y + '-' + z2(p.m) + '-' + z2(p.d) : p.d + '.' + p.m + '.' + p.y;
  }
  function fmtTime(ts, sec) {
    const p = tparts(ts), tail = sec === false ? '' : ':' + z2(p.s);
    return S.fmt.h12 ? ((p.H % 12) || 12) + ':' + z2(p.M) + tail + ' ' + (p.H < 12 ? 'AM' : 'PM') : z2(p.H) + ':' + z2(p.M) + tail;
  }
  function fmtDT(ts) { return fmtDate(ts) + ' ' + fmtTime(ts); }
  function setFmt(f) { if (f) S.fmt = { date: f.date || 'dmy', h12: !!f.h12, tz_off: f.tz_off | 0 }; }
  function bars(rssi) {
    const l = !rssi ? 0 : rssi > -60 ? 4 : rssi > -70 ? 3 : rssi > -80 ? 2 : 1;
    return h('span.bars.l' + l, { title: rssi ? rssi + ' dBm' : 'no signal' }, h('i'), h('i'), h('i'), h('i'));
  }
  function badge(text, kind) { return h('span.badge.' + (kind || 'plain'), text); }
  function banner(kind, ic, ...kids) { return h('div.banner.' + kind, icon(ic), h('div', kids)); }
  // (1.3.3) an install asked of ZIGMon on this page, and ZIGMon's answer to it (the request's "view" and "answer",
  // PROTOCOL.md 10.2): waiting, not answered in 2 minutes (an older ZIGMon, or offline), refused with its reason (waiting
  // for an administrator there when ZIGMon does not allow install requests from gateways), queued, sending, failed - each
  // with what can be done here. o: { again(btn), cancel(btn), help } (help: the words while it waits).
  const REQ_HELP = 'ZIGMon (Settings \u2192 Devices \u2192 Firmware)';
  function reqBanner(rq, title, o) {
    const v = rq.view || 'waiting', a = rq.answer || {};
    const asked = rq.at ? h('span.dim', ' (asked ' + ago(rq.at) + ')') : null;
    const again = () => h('button.small', { 'data-act': 'again', onclick: (e) => o.again(e.currentTarget) }, icon('refresh'), 'Ask again');
    const stop = (w) => h('button.small', { 'data-act': 'cancel', onclick: (e) => o.cancel(e.currentTarget) }, w);
    const acts = (...b) => h('div.fw-req-acts', b);
    let kind = 'info', ic = 'clock', head, help = null, btns = null;
    if (v === 'no_answer') {
      [kind, ic] = ['warn', 'alert'];
      head = [h('b', title + ' asked'), ' · ZIGMon has not answered'];
      help = 'ZIGMon has not answered \u2014 it may be older than 5.63 or offline. Ask again once it is up, or install the image another way.';
      btns = acts(again(), stop('Cancel'));
    } else if (v === 'awaiting_admin') {
      [kind, ic] = ['warn', 'lock'];
      head = [h('b', 'ZIGMon ignores install requests from gateways'), ' · ' + title + ' not sent'];
      help = ['Allow them in ' + REQ_HELP + ' or press ', h('b', 'Send now'), ' there \u2014 ZIGMon keeps this request for an administrator for 24 hours.'];
      btns = acts(again(), stop('Dismiss'));
    } else if (v === 'refused' || v === 'failed') {
      [kind, ic] = [v === 'failed' ? 'crit' : 'warn', v === 'failed' ? 'alert' : 'x'];
      head = [h('b', (v === 'failed' ? 'ZIGMon could not send ' : 'ZIGMon did not send ') + title)];
      help = a.reason || (a.code === 'ignored' ? 'An administrator ignored the request in ZIGMon.' : 'ZIGMon gave no reason.');
      btns = acts(again(), stop('Dismiss'));
    } else if (v === 'queued') {
      head = [h('b', title), ' · queued in ZIGMon'];
      help = 'ZIGMon sends it as soon as the update it is running now is done; the progress shows here.';
    } else if (v === 'sending') {
      head = [h('b', 'ZIGMon is sending it\u2026'), ' ' + title];
      help = 'The progress shows here as soon as the first bytes arrive.';
    } else {
      head = [h('b', title + ' asked'), ' · waiting for ZIGMon to send it'];
      help = o.help;
      btns = stop('Cancel');
    }
    return h('div.banner.fw-req.' + kind, { 'data-view': v }, v === 'sending' ? h('span.spin.fw-req-spin') : icon(ic),
      h('div', head, asked, help ? h('div.help', help) : null), btns);
  }
  function section(title, ...right) { return h('div.section', h('h3', title), h('div.grow'), right); }
  // (1.0.2) A card's actions: pinned to its foot, the primary one bottom-right.
  function foot(...kids) { return h('div.card-foot', kids); }
  function kv(pairs) {
    const dl = h('dl.kv');
    for (const [k, v] of pairs) if (v !== undefined && v !== null && v !== '') add(dl, [h('dt', k), h('dd', v)]);
    return dl;
  }

  // ---- sheet (dialog) ------------------------------------------------------------------------
  function openSheet(build) {
    const sh = $('#sheet');
    sh.textContent = '';
    const panel = h('div.panel', { role: 'dialog', 'aria-modal': 'true' });
    sh.appendChild(panel);
    sh.hidden = false;
    const close = () => { sh.hidden = true; sh.textContent = ''; document.removeEventListener('keydown', esc); };
    const esc = (e) => { if (e.key === 'Escape') close(); };
    document.addEventListener('keydown', esc);
    sh.onclick = (e) => { if (e.target === sh) close(); };
    build(panel, close);
    const f = panel.querySelector('input:not([type=hidden]):not([type=checkbox]), button.primary');
    if (f && window.innerWidth > 820) setTimeout(() => f.focus(), 50);
    return close;
  }
  function confirmSheet(title, text, okText, kind) {
    return new Promise((resolve) => {
      openSheet((p, close) => {
        add(p, [h('h2', title), h('p.lead', text),
          h('div.actions',
            h('button', { onclick: () => { close(); resolve(false); } }, 'Cancel'),
            h('button.' + (kind || 'primary'), { onclick: () => { close(); resolve(true); } }, okText))]);
      });
    });
  }

  // ---- forms ----------------------------------------------------------------------------------
  // FIELD: {key,label,type:text|number|bool|select|secret|password|slug,required,min,max,unit,pattern,help,placeholder,options}
  function fieldEl(f, value, mode) {
    const id = 'f_' + f.key + '_' + Math.random().toString(36).slice(2, 7);
    let input;
    if (f.type === 'bool') {
      // (lock switch) a new item takes the field's default ("enabled": on)
      input = h('input', { type: 'checkbox', id, checked: value === undefined || value === null ? !!f.default : !!value });
      // readForm finds a field by its data-key: without it every switch of every form was left out of the save
      input.dataset.key = f.key;
      input.dataset.type = f.type;
      return h('label.field.switch', { for: id }, input, h('span', f.label), f.help && h('div.help', f.help));
    }
    if (f.type === 'select') {
      input = h('select', { id }, (f.options || []).map((o) => {
        const v = typeof o === 'object' ? o.value : o;
        const opt = h('option', { value: v }, typeof o === 'object' ? (o.label || v) : v);
        if (String(v) === String(value)) opt.selected = true;
        return opt;
      }));
    } else {
      const secret = f.type === 'secret' || f.type === 'password';
      const attrs = {
        id, name: f.key,
        type: f.type === 'number' ? 'number' : secret ? 'password' : 'text',
        autocomplete: secret ? (f.type === 'password' ? 'current-password' : 'off') : 'off',
        autocapitalize: 'off', spellcheck: 'false',
      };
      if (f.type === 'number') { attrs.inputmode = 'numeric'; if (f.min !== undefined) attrs.min = f.min; if (f.max !== undefined) attrs.max = f.max; }
      if (f.max && f.type !== 'number') attrs.maxlength = f.max;
      if (f.placeholder) attrs.placeholder = f.placeholder;
      if (secret && mode === 'edit') attrs.placeholder = 'unchanged' + (value ? ' (' + value + ')' : '');
      else if (!secret && value !== undefined && value !== null) attrs.value = value;
      input = h('input', attrs);
    }
    input.dataset.key = f.key;
    input.dataset.type = f.type;
    const label = h('span', f.label, f.unit ? ' (' + f.unit + ')' : '', f.required && mode !== 'edit' ? h('span.req', '*') : null);
    return h('label.field', { for: id }, label, input, f.help && h('div.help', f.help));
  }
  function readForm(root, fields, mode) {
    const out = {};
    for (const f of fields) {
      const el = root.querySelector('[data-key="' + f.key + '"]');
      if (!el) continue;
      el.classList.remove('bad');
      let v;
      if (f.type === 'bool') v = el.checked;
      else if (f.type === 'number') v = el.value === '' ? null : Number(el.value);
      else v = el.value.trim();
      const secret = f.type === 'secret' || f.type === 'password';
      if (f.type === 'password') v = el.value;  // passwords are taken as typed
      if (f.required && (v === '' || v === null) && !(secret && mode === 'edit')) { el.classList.add('bad'); el.focus(); throw new Error(f.label + ': required'); }
      if (f.pattern && v && !new RegExp(f.pattern).test(v)) { el.classList.add('bad'); el.focus(); throw new Error(f.label + ': not valid'); }
      if (f.type === 'number' && v !== null && ((f.min !== undefined && v < f.min) || (f.max !== undefined && v > f.max))) {
        el.classList.add('bad'); el.focus(); throw new Error(f.label + ': ' + f.min + ' to ' + f.max);
      }
      if (secret && mode === 'edit' && v === '') continue;  // keep the stored secret
      if (v !== null) out[f.key] = v;
    }
    return out;
  }

  // ---- shell ------------------------------------------------------------------------------------
  function setTitle(t, ...right) {
    $('#title').textContent = t;
    document.title = t + ' - ZIGMon Gateway';
    const tr = $('#topRight');
    tr.textContent = '';
    add(tr, right);
  }
  // (1.6.4) The led module's page holds every LED setting (silent mode, the Ethernet jack's LEDs too): "LEDs" in the
  // web UI; the module keeps its name ("Status LED") for ZIGMon and its switch.
  function modLabel(m) { return m && m.id === 'led' ? 'LEDs' : (m || {}).name; }
  function navLink(hash, ic, text, dot) {
    const a = h('a', { href: '#' + hash }, icon(ic), h('span', text), dot ? h('span.dot.' + dot) : null);
    a.dataset.route = hash;
    return a;
  }
  function drawNav() {
    const nav = $('#nav');
    nav.textContent = '';
    add(nav, [navLink('/', 'home', 'Overview'), navLink('/wifi', 'wifi', 'Wi-Fi'), navLink('/net', 'globe', 'Network'), navLink('/zigmon', 'link', 'ZIGMon'),
      h('div.sep'),
      navModules().map((m) => {
        const a = navLink('/m/' + m.id, m.icon || 'box', shortName(modLabel(m)), m.enabled === false ? null : (m.overview || {}).level);
        if (m.enabled === false) a.classList.add('off');
        if (m.parent) { a.classList.add('sub'); a.title = m.name + ' - part of ' + ((S.modules.find((x) => x.id === m.parent) || {}).name || m.parent); }
        return a;
      }),
      h('div.sep'), navLink('/system', 'cog', 'System'), navLink('/console', 'terminal', 'Console'), navLink('/firmware', 'upload', 'Firmware', S.fwDot)]);
    const foot = $('#sideFoot');
    foot.textContent = '';
    add(foot, [h('div', S.session ? S.session.name : ''), h('div', 'Firmware ' + (S.session ? S.session.fw : '')),
      h('button.small.ghost', { onclick: logout }, icon('logout'), 'Log out')]);
    markNav();
  }
  function shortName(n) { return String(n || '').replace(/ locks$/i, ''); }
  // (1.5.0) the modules in menu order: each submodule right under its parent (a parent this build lacks: at the end)
  function navModules() {
    const out = [], ids = new Set(S.modules.map((m) => m.id));
    for (const m of S.modules) {
      if (m.parent && ids.has(m.parent)) continue;
      out.push(m);
      for (const c of S.modules) if (c.parent === m.id) out.push(c);
    }
    return out;
  }
  function childrenOf(id) { return S.modules.filter((m) => m.parent === id); }
  function markNav() {
    const r = route();
    for (const a of document.querySelectorAll('#nav a')) a.classList.toggle('on', a.dataset.route === r.path || (a.dataset.route.startsWith('/m/') && r.path.startsWith(a.dataset.route + '/')));   // (1.3.0) a module page's tab
    // (1.5.0) the page shown stays in sight in a long, scrolling list
    const on = document.querySelector('#nav a.on');
    if (on && on.offsetParent && on.scrollIntoView) on.scrollIntoView({ block: 'nearest' });
  }
  function route() {
    const p = (location.hash || '#/').slice(1) || '/';
    return { path: p, parts: p.split('/').filter(Boolean) };
  }
  function stopPoll() { if (S.poll) { clearInterval(S.poll); S.poll = null; } }
  function startPoll(fn, ms) {
    stopPoll();
    // a tick while the user is at work on the page (isBusy) is skipped: the next one tries again
    S.poll = setInterval(() => { if (!document.hidden && $('#sheet').hidden && !isBusy($('#view'))) fn(); }, ms || 2500);
  }

  // (1.5.1) the web log's history, in this browser only: per gateway (its id), the lines and the number of the next one
  const LOG_KEEP = 3000;
  function logHistory(id) {
    const key = 'zgw-log-' + (id || 'gw');
    if (S.logHist && S.logHist.key === key) return S.logHist;
    let saved = null;
    try { saved = JSON.parse(localStorage.getItem(key) || 'null'); } catch (e) { saved = null; }
    S.logHist = { key, lines: saved && Array.isArray(saved.lines) ? saved.lines.slice(-LOG_KEEP).map(String) : [], next: saved && Number.isFinite(saved.next) ? saved.next : 0 };
    return S.logHist;
  }
  function logHistorySave(lh) {
    try { localStorage.setItem(lh.key, JSON.stringify({ lines: lh.lines, next: lh.next })); } catch (e) { /* full or blocked: memory only */ }
  }

  async function logout() {
    try { await api('/logout', {}); } catch (e) { /* gone anyway */ }
    S.csrf = '';
    boot();
  }

  // ---- gate: first run and login -------------------------------------------------------------------
  function gate(build) {
    stopPoll();
    $('#app').hidden = true;
    let g = $('#gate');
    if (!g) { g = h('div.gate#gate'); document.body.appendChild(g); }
    g.textContent = '';
    const card = h('div.card');
    g.appendChild(card);
    build(card);
  }
  function strength(pw) {
    let s = 0;
    if (pw.length >= 8) s++;
    if (pw.length >= 12) s++;
    if (/[a-z]/.test(pw) && /[A-Z]/.test(pw)) s++;
    if (/\d/.test(pw)) s++;
    if (/[^A-Za-z0-9]/.test(pw)) s++;
    return Math.min(4, s);
  }
  function setupView() {
    gate((c) => {
      const pw = h('input', { type: 'password', autocomplete: 'new-password', placeholder: 'At least 8 characters' });
      const pw2 = h('input', { type: 'password', autocomplete: 'new-password', placeholder: 'The same again' });
      const meter = h('i');
      pw.addEventListener('input', () => {
        const s = strength(pw.value);
        meter.style.width = (s * 25) + '%';
        meter.style.background = ['var(--crit)', 'var(--crit)', 'var(--warn)', 'var(--info)', 'var(--ok)'][s];
      });
      const btn = h('button.primary', { type: 'submit' }, 'Set the password');
      const pair = pwPair({ a: pw, b: pw2, label: 'Admin password', label2: 'Repeat it' });   // (1.15.3) the shared pair
      pair.bind(btn);
      const form = h('form', pair.el, h('div.meter', meter), btn);
      form.addEventListener('submit', (e) => {
        e.preventDefault();
        if (pw.value.length < 8) return toast('At least 8 characters, please', 'crit');
        if (pw.value !== pw2.value) return toast('The two passwords differ', 'crit');
        withBusy(btn, async () => {
          const r = await api('/setup', { password: pw.value });
          S.csrf = r.csrf;
          pw.value = pw2.value = '';
          toast('Password set', 'ok');
          boot();
        });
      });
      add(c, [h('div.logo'), h('h1', 'Set the admin password'),
        h('p', 'This gateway is new. Choose the password that protects its web page. It is stored only as a PBKDF2 hash.'),
        form]);
    });
  }
  function closedView() {
    gate((c) => add(c, [h('div.logo'), h('h1', 'Set the admin password first'),
      h('p', 'No password is set, and the first-run page is closed (it is open for 10 minutes after a boot).'),
      banner('info', 'info', 'On the serial console (115200 baud) run ', h('code', 'password'), ' to set it, or ',
        h('code', 'webinit'), ' to open this page again for 10 minutes.'),
      h('div', { style: 'height:16px' }), h('button', { onclick: boot }, icon('refresh'), 'Try again')]));
  }
  function loginView(wait) {
    gate((c) => {
      const pw = h('input', { type: 'password', autocomplete: 'current-password', placeholder: 'Admin password' });
      const btn = h('button.primary', { type: 'submit' }, 'Log in');
      const note = h('div.help');
      let left = wait | 0;
      const tick = () => {
        btn.disabled = left > 0;
        note.textContent = left > 0 ? 'Too many attempts: try again in ' + left + ' s' : '';
        if (left > 0) { left--; setTimeout(tick, 1000); }
      };
      tick();
      const form = h('form', h('label.field', h('span', 'Password'), pw), btn, note);
      form.addEventListener('submit', (e) => {
        e.preventDefault();
        withBusy(btn, async () => {
          try {
            const r = await api('/login', { password: pw.value });
            S.csrf = r.csrf;
            pw.value = '';
            boot();
          } catch (err) {
            pw.value = '';
            if (err.body && err.body.wait) { left = err.body.wait; setTimeout(tick, 0); }
            throw err;
          }
        });
      });
      // (1.15.5, PROTOCOL.md 27) a sign-in from ZIGMon that did not work: said once, above the password
      const ssoNote = S.ssoNote ? banner('warn', 'alert', S.ssoNote) : null;
      S.ssoNote = '';
      add(c, [h('div.logo'), h('h1', S.session ? S.session.name : 'ZIGMon Gateway'), h('p', 'Log in to manage this gateway.'), ssoNote, form]);
      setTimeout(() => pw.focus(), 50);
    });
  }

  // ---- (1.15.5, PROTOCOL.md 27) single sign-on from ZIGMon ----------------------------------------------
  // ZIGMon opens https://<gateway>/#sso=<token>[&to=<route>]: the token is in the fragment, so it never reaches a server
  // log or a Referer. It leaves the address bar at once (history.replaceState), is traded for a session (POST /api/sso)
  // and the page asked for is shown; when it does not work, the password login says why.
  function ssoTake() {
    const hs = location.hash || '';
    if (!/^#sso=/.test(hs)) return null;
    let tok = '', to = '/', back = '';
    try {
      const q = new URLSearchParams(hs.slice(1));
      tok = q.get('sso') || '';
      to = q.get('to') || '/';
      back = q.get('back') || '';
    } catch (e) { tok = ''; }
    // (1.16.1) where ZIGMon signs in again (its own page, "#esp-sso=<gateway>"): kept for after a restart, only that shape
    if (!/^https?:\/\/[^\s#]{1,200}#esp-sso=[0-9a-f]{12}$/.test(back)) back = '';
    if (!/^\/[A-Za-z0-9_\/-]{0,80}$/.test(to) || to.indexOf('//') >= 0) to = '/';
    try { history.replaceState(null, '', location.pathname + location.search + '#' + to); } catch (e) { location.hash = '#' + to; }
    return { tok, to, back };
  }
  // (1.16.1) signed in from ZIGMon before a restart: after it, ZIGMon is asked to sign in again (the session lived in the
  // gateway's RAM) instead of the password page
  function ssoBack() {
    try { return sessionStorage.getItem('zgw_sso_back') || ''; } catch (e) { return ''; }
  }
  async function ssoBoot() {
    const x = ssoTake();
    if (x) {
      const expired = 'The sign-in from ZIGMon expired; log in with the password';
      if (!/^[A-Za-z0-9_-]{43}$/.test(x.tok)) S.ssoNote = expired;
      else {
        try {
          S.csrf = (await api('/sso', { token: x.tok })).csrf;
          try { if (x.back) sessionStorage.setItem('zgw_sso_back', x.back); else sessionStorage.removeItem('zgw_sso_back'); } catch (e2) {}
        } catch (e) {
          S.ssoNote = e.status === 429 ? 'Too many sign-in attempts: wait, then log in with the password' : expired;
        }
      }
      x.tok = '';
    }
    return boot();
  }

  // ---- boot ---------------------------------------------------------------------------------------------
  async function boot() {
    let s;
    try { s = await api('/session'); } catch (e) {
      gate((c) => add(c, [h('div.logo'), h('h1', 'No answer'), h('p', e.message), h('button', { onclick: boot }, 'Retry')]));
      return;
    }
    S.session = s;
    setFmt(s.fmt);
    if (!s.password_set) return s.setup_open ? setupView() : closedView();
    if (!s.logged_in) return loginView(s.lockout);
    S.ssoNote = '';   // (1.15.5) still logged in from before: a failed sign-in from ZIGMon needs no words
    S.csrf = s.csrf;
    const g = $('#gate');
    if (g) g.remove();
    $('#app').hidden = false;
    try { S.modules = (await api('/modules')).modules || []; } catch (e) { S.modules = []; }
    efrTI = S.modules.some((m) => m.id === 'efr32radio' && m.name === 'CC2652P radio');   // (1.9.0) the SLZB-06U's radio page
    // (1.0.3) a dot on Firmware: on trial (warn), or ZIGMon offers a newer version (info)
    try {
      const f = await api('/fw'), run = f.running || {};
      S.fwDot = f.state === 'pending_verify' ? 'warn' : (f.offer || []).some((o) => o.chip === run.chip && sameBoard(o.board, run.board) && vcmp(o.version, run.version) > 0) ? 'info' : '';
    } catch (e) { S.fwDot = ''; }
    try { S.safe = await api('/recovery'); } catch (e) { S.safe = null; }   // (1.3) safe mode
    drawNav();
    render();
    // (1.15.3) the menu's dots follow the modules: re-read every 15 s while the page is shown (they were read once, at
    // load: a speaker that connected later left the Audio dot amber while its card said Connected)
    if (!S.navTimer) S.navTimer = setInterval(refreshNavDots, 15000);
  }
  function navSig(list) { return (list || []).map((m) => m.id + ':' + (m.enabled === false ? 'off' : (m.overview || {}).level || '')).join('|'); }
  async function refreshNavDots() {
    if (document.hidden || $('#app').hidden || !S.modules) return;
    let r;
    try { r = await api('/modules'); } catch (e) { return; }
    const list = (r && r.modules) || null;
    if (!list || navSig(list) === navSig(S.modules)) { if (list) S.modules = list; return; }
    S.modules = list;
    const nav = $('#nav'), side = nav && nav.parentElement, y1 = nav ? nav.scrollTop : 0, y2 = side ? side.scrollTop : 0;
    drawNav();
    if (nav) nav.scrollTop = y1;   // where the menu was scrolled to stays
    if (side) side.scrollTop = y2;
  }
  function safeBanner13(x) {
    const leave = h('button.primary', { type: 'button' }, icon('power'), 'Restart normally');
    leave.addEventListener('click', () => withBusy(leave, async () => { await api('/recovery/leave-safe', {}); awaitReboot('The gateway restarts normally, with its modules.', 'Safe mode', '#/'); }));
    const b = banner('crit', 'shield', h('b', 'Safe mode. '), 'The gateway started with the network and this page only - no module runs - because ' + (x.safe_reason || 'it crashed early three times in a row') +
      '. Look at the log (System) and its crash (Console: coredump); switch off the module that crashed it with its switch (it stays off), then restart normally.', h('div', { style: 'margin-top:10px' }, leave));
    b.style.marginBottom = 'var(--gap)';
    return b;
  }

  async function render() {
    stopPoll();
    markNav();
    const token = ++S.pageToken;
    const view = $('#view');
    const r = route();
    const page = h('div');
    try {
      if (r.path === '/') await overviewPage(page, token);
      else if (r.path === '/wifi') await wifiPage(page, token);
      else if (r.path === '/net') await networkPage(page, token);
      else if (r.path === '/zigmon') await zigmonPage(page, token);
      else if (r.path === '/system') await systemPage(page, token);
      else if (r.path === '/console') consolePage(page);   // (PROTOCOL.md 11.12) no request until a command is run
      else if (r.path === '/firmware') await firmwarePage(page, token);
      else if (r.parts[0] === 'm' && r.parts[1]) await modulePage(page, r.parts[1], token);
      else { location.hash = '#/'; return; }
    } catch (e) {
      if (e.status === 401) return;
      add(page, banner('crit', 'alert', e.message));
    }
    if (token !== S.pageToken) return;
    if (S.safe && S.safe.safe_mode) page.prepend(safeBanner13(S.safe));   // (1.3)
    // the same page drawn again (a poll, an action's answer): what the user had stays (clear), no fade-in
    const again = view.dataset.path === r.path;
    view.dataset.path = r.path;
    if (again) { clear(view); view.appendChild(page); return; }
    view.textContent = '';
    view.appendChild(page);
    view.style.animation = 'none';
    void view.offsetWidth;
    view.style.animation = '';
  }

  // (1.7.3) Identify as a toggle: on, its LEDs blink fast (silent mode or not) until pressed again - or 4 min
  const IDENT_MAX_S = 240;
  const identLocal = { until: 0, at: 0 };   // a press here wins over a page drawn from an answer fetched before it
  function identToggle(left) {
    let until = Date.now() - identLocal.at < 6000 ? identLocal.until : left > 0 ? Date.now() + left * 1000 : 0, timer = null;
    const label = h('span', ''), b = h('button.ident', { type: 'button' }, icon('bulb'), label);
    const draw = () => {
      const s = until ? Math.max(0, Math.round((until - Date.now()) / 1000)) : 0;
      if (until && !s) until = 0;
      b.classList.toggle('on', !!until);
      b.setAttribute('aria-pressed', until ? 'true' : 'false');
      b.title = until ? 'Its LEDs blink - press to stop' : 'Blink its LEDs fast until pressed again (4 min at most), to find this board';
      label.textContent = until ? 'Identifying ' + Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0') : 'Identify';
      if (!until && timer) { clearInterval(timer); timer = null; }
    };
    const tick = () => { if (!document.body.contains(b)) { clearInterval(timer); timer = null; return; } draw(); };
    b.onclick = () => withBusy(b, async () => {
      const on = !until;
      await api('/system/identify', { seconds: on ? IDENT_MAX_S : 0 });
      until = on ? Date.now() + IDENT_MAX_S * 1000 : 0;
      identLocal.until = until; identLocal.at = Date.now();
      for (const o of document.querySelectorAll('button.ident')) if (o !== b && o._identSet) o._identSet(until);
      if (until && !timer) timer = setInterval(tick, 1000);
      draw();
      toast(on ? 'Its LEDs blink until you press it again' : 'Identify stopped', 'ok');
    });
    b._identSet = (u) => { until = u; if (until && !timer) timer = setInterval(tick, 1000); draw(); };
    if (until) timer = setInterval(tick, 1000);
    draw();
    return b;
  }

  // ---- Overview -------------------------------------------------------------------------------------------
  async function overviewPage(page, token) {
    const o = await api('/overview');
    const online = o.net ? o.net.connected : o.wifi.connected;
    setTitle('Overview', o.identify ? identToggle(o.identify_left || 0) : null, badge(online ? 'Online' : 'Offline', online ? 'ok' : 'crit'));
    const g = o.gateway, w = o.wifi, z = o.zigmon, e = o.eth || {};
    const showEth = e.available && (e.board || e.enabled);
    const cards = h('div.grid.g4');
    const es = e.status || {};
    // (Ethernet) the wired network's card: on a board with a W5500, or when it is in use
    const ethCard = showEth ? h('div.card.link', { onclick: () => { location.hash = '#/net'; } },
      h('h2', icon('eth'), 'Ethernet', h('span.right', badge(!e.enabled ? 'Off' : es.connected ? 'Connected' : es.link ? 'No address' : es.started ? 'No cable' : 'Not running',
        !e.enabled ? 'plain' : es.connected ? 'ok' : 'warn'))),
      es.connected ? h('div.row', h('div.big.mono', es.ip), h('div.spacer'), es.speed ? h('span.dim.small', es.speed + ' Mbit/s') : null)
        : h('div.dim', !e.enabled ? 'Network priority: Wi-Fi only.' : es.error || (es.link ? 'Link up, waiting for DHCP...' : 'Plug in the network cable (PoE powers the board too).')),
      h('div', { style: 'height:10px' }),
      kv([['Router', es.gw && h('span.mono', es.gw)], ['Address', e.dhcp ? 'DHCP' : 'static'], ['Carries', o.net && o.net.active === 'eth' ? 'this gateway' : ''], ['MAC', es.mac && h('span.mono', es.mac)]]),
      footLink('Network priority and address')) : null;
    add(cards, [
      h('div.card.link', { onclick: () => { location.hash = '#/system'; } }, h('h2', icon('chip'), g.name), kv(g.host
        ? piRows(g.host).concat([['Firmware', g.fw], ['Up', dur(g.uptime)], ['ID', h('span.mono', g.id)]])
        : [['Model', g.model.toUpperCase()],
        ['Board', g.board && g.board !== 'generic' ? g.board_name : ''], ['Firmware', g.fw], ['Up', dur(g.uptime)],
        ['Free heap', bytes(g.heap)], ['PSRAM', g.psram ? 'yes' : 'no'], ['ID', h('span.mono', g.id)]]), footLink('System, memory, log')),
      ethCard,
      h('div.card.link', { onclick: () => { location.hash = '#/wifi'; } },
        h('h2', icon('wifi'), 'Wi-Fi', h('span.right', badge(w.off ? 'Off' : w.mode === 'sniffer' && !w.connected ? 'Sniffer' : w.connected ? 'Connected' : !w.configured ? 'Not set' : showEth && es.connected ? 'Standby' : 'Connecting',
          w.connected ? 'ok' : w.mode === 'sniffer' ? 'info' : w.off || (showEth && es.connected) ? 'plain' : 'warn'))),
        w.connected ? h('div.row', h('div.big', w.ssid), h('div.spacer'), bars(w.rssi)) : h('div.dim', w.off ? 'The radio is off: Ethernet only.' : w.mode === 'sniffer' ? 'The radio is the Wi-Fi sniffer\'s: it listens to the channels around.' : !w.configured ? (showEth ? 'Optional: a fallback when Ethernet has no address.' : 'Use the CLI: wifi set "<ssid>" <password>')
          : showEth && es.connected ? 'Joins "' + w.ssid + '" only if Ethernet loses its address.' : 'Joining "' + w.ssid + '"...'),
        h('div', { style: 'height:10px' }),
        kv([['IP', w.ip && h('span.mono', w.ip)], ['Signal', w.connected ? w.rssi + ' dBm' : ''], ['Name', w.hostname + '.local'], ['Address', w.dhcp ? 'DHCP' : 'static']]),
        footLink('Network and address')),
      h('div.card.link', { onclick: () => { location.hash = '#/zigmon'; } },
        h('h2', icon('link'), 'ZIGMon', h('span.right', badge(z.paired ? 'Paired' : 'Not paired', z.paired ? 'ok' : 'warn'))),
        z.paired ? h('div', h('div.big', z.name || 'ZIGMon'), h('div.dim.small', 'controls this gateway')) :
          h('div.dim', 'Pair this gateway with ZIGMon to control its modules from your dashboard.'),
        z.paired ? footLink('Pairing and fingerprint') : foot(h('button.primary', { onclick: (e) => { e.stopPropagation(); location.hash = '#/zigmon'; } }, icon('link'), 'Pair with ZIGMon'))),
      timeCard(o.time),
    ]);
    page.appendChild(cards);
    page.appendChild(section('Modules'));
    const nm = o.modules.length;
    const mods = h(nm % 3 === 0 || nm >= 5 ? 'div.grid.g3' : 'div.grid.g2');   // no empty third column
    for (const m of o.modules) {
      const ov = m.overview || {}, on = m.enabled !== false;
      const st = !on ? badge(m.pending === 'on' ? 'Restarting' : 'Off', 'plain')
        : badge(ov.level === 'ok' ? 'OK' : ov.level === 'crit' ? 'Attention' : ov.level === 'warn' ? 'Check' : 'Set up', ov.level || 'info');
      add(mods, h('div.card.link' + (on ? '' : '.mod-off'), { onclick: () => { location.hash = '#/m/' + m.id; } },
        h('h2', icon(m.icon), modLabel(m), h('span.right', st, moduleToggle(m))),
        h('div' + (on ? '' : '.dim'), ov.text || ''), footLink('version ' + m.version)));
    }
    if (!o.modules.length) mods.appendChild(h('div.empty', 'No modules in this firmware.'));
    page.appendChild(mods);
    if (o.jobs && o.jobs.length) {
      page.appendChild(section('Recent activity'));
      page.appendChild(jobList(o.jobs));
    }
    startPoll(() => { if (token === S.pageToken) render(); }, 10000);
  }
  function footLink(text) { return h('div.card-foot.between', { style: 'padding-top:14px' }, h('span.dim.small', text), h('span.dim.small', 'Open ›')); }
  function timeCard(t) {
    const c = h('div.card' + (t.set ? '.link' : ''), { onclick: t.set ? () => { location.hash = '#/net'; } : null },
      h('h2', icon('clock'), 'Time', h('span.right', badge(t.set ? 'Set' : 'Not set', t.set ? 'ok' : 'warn'))));
    if (t.set) add(c, [h('div.big', fmtTime(t.now, false)), h('div.dim.small', fmtDate(t.now) + ' (from NTP or ZIGMon)'), footLink('Time zone and NTP')]);
    else {
      const b = h('button', { onclick: () => withBusy(b, async () => { await api('/system/time', { unix: Math.floor(Date.now() / 1000) }); toast('Clock set', 'ok'); render(); }) }, icon('clock'), "Use this browser's time");
      add(c, [h('div.dim', 'Yeelock needs the time. NTP sets it when there is internet; ZIGMon sets it when it connects.'), foot(b)]);
    }
    return c;
  }
  function jobList(jobs) {
    const l = h('div.list');
    for (const j of jobs) {
      const state = j.status !== 'done' ? badge(j.status === 'running' ? 'Running' : 'Queued', 'info') : badge(j.ok ? 'OK' : 'Failed', j.ok ? 'ok' : 'crit');
      add(l, h('div.item', h('div', h('div.t', cap(j.action) + ' - ' + j.entity), h('div.s', j.msg || '')), h('div.spacer'), h('span.dim.small.hide-phone', ago(j.at)), state));
    }
    return l;
  }
  // "AB:CD:..." as four lines of eight bytes, so two screens are easy to compare.
  function fpLines(fp) { return String(fp || '').split(':').reduce((a, x, i) => a + (i ? (i % 8 ? ':' : '\n') : '') + x, ''); }
  // (1.4.1) a collection's import forms: `imports` (several tabs), or the older single `import`
  function importsOf(col) { return col.imports && col.imports.length ? col.imports : col.import ? [col.import] : []; }
  // (1.4.1) The Tuya devices in a key file: tinytuya's devices.json / snapshot.json, the Tuya API's answers
  // ({result: [...]}, {result: {devices|list: [...]}}), the lock kit's dump - any object with an id and a key.
  // (1.6.1) A key listing as text, as a computer's script prints it: a device's name on a line of its own, then its
  // fields indented ("  local_key   <value>", "-" for none) - read into the same records a JSON file gives.
  function tuyaKeyText(t) {
    const FIELDS = ['id', 'local_key', 'sec_key', 'uuid', 'category', 'ble_unlock_check', 'mac'];
    const out = [];
    let cur = null;
    for (const raw of String(t).split(/\r?\n/)) {
      const line = raw.replace(/\x1b\[[0-9;]*m/g, '');   // a terminal's colours, copied along
      if (!line.trim()) continue;
      const m = /^\s+([a-z_]+)\s+(\S+)\s*$/.exec(line);
      if (m && FIELDS.includes(m[1])) {
        if (cur && m[2] !== '-') cur[m[1]] = m[2];
        continue;
      }
      if (/^\S/.test(line) && !/^(===|Saved |The file |Some |ble_unlock_check |[A-Za-z]:\\|\$ |> )/.test(line.trim())) {
        cur = { name: line.trim().slice(0, 40) };
        out.push(cur);
      }
    }
    const got = out.filter((x) => x.id && x.local_key);
    return got.length ? got : null;
  }
  function tuyaKeyFile(t) {
    t = String(t || '').trim();
    if (!t) throw new Error('Choose the file, or paste it');
    let j;
    try { j = JSON.parse(t); } catch (e) { j = tuyaKeyText(t); }
    if (!j) throw new Error('That is neither JSON nor a key listing: choose devices.json, the API Explorer\'s answer, or paste the listing');
    const out = [], seen = new Set();
    const str = (v) => (typeof v === 'string' || typeof v === 'number' ? String(v).trim() : '');
    const walk = (v, depth) => {
      if (!v || typeof v !== 'object' || depth > 8 || out.length >= 30) return;
      if (Array.isArray(v)) { for (const x of v) walk(x, depth + 1); return; }
      const did = str(v.id || v.device_id || v.devId || v.dev_id || v.deviceId);
      const key = str(v.local_key || v.localKey || v.key);
      if (did && key && !seen.has(did)) {
        seen.add(did);
        out.push({ name: str(v.name || v.device_name || '').slice(0, 40), id: did.slice(0, 32), local_key: key.slice(0, 32),
          uuid: str(v.uuid || '').slice(0, 32), category: str(v.category || '').slice(0, 16) });
        // (1.5.7) the lock's Bluetooth address, only when it is one (six hex bytes): it finds the lock by address
        const mac = str(v.mac || v.mac_address || v.bt_mac || '');
        if (/^[0-9a-f]{2}([:-]?[0-9a-f]{2}){5}$/i.test(mac)) out[out.length - 1].mac = mac;
        // (1.5.8) a lock's ble_unlock_check (a status item, or a field), only when it looks like one: 28 base64 characters
        let ck = str(v.ble_unlock_check || '');
        if (!ck && Array.isArray(v.status)) for (const x of v.status) if (x && x.code === 'ble_unlock_check') ck = str(x.value);
        if (/^[A-Za-z0-9+/]{26}==$/.test(ck)) out[out.length - 1].ble_unlock_check = ck;
        // (1.5.9) its Security V2 key (secKey in the Smart Life app's own data), only 16 printable characters
        const sk = str(v.sec_key || v.secKey || '');
        if (/^[\x21-\x7e]{16}$/.test(sk)) out[out.length - 1].sec_key = sk;
      }
      for (const k of Object.keys(v)) if (v[k] && typeof v[k] === 'object') walk(v[k], depth + 1);
    };
    walk(j, 0);
    if (!out.length) throw new Error('No device with an id and a local_key in it');
    return out;
  }
  // (lock switch) A Yeelock key file: zigmon-yeelock-keys.json as tools/yeelock_key_dump.py writes it - a list of
  // {name, sn, sign_key} (or {locks: [...]}), or the Yeelock cloud's own lock list (lock_name, lock_sn, ble_sign_key).
  // Strict: a record that is not a lock refuses the file, and says which (never its key). Only name, sn and sign_key go on.
  function yeelockKeyFile(t) {
    t = String(t || '').trim();
    if (!t) throw new Error('Choose the file, or paste it');
    let j;
    try { j = JSON.parse(t); } catch (e) { throw new Error('That is not JSON: choose zigmon-yeelock-keys.json'); }
    const list = Array.isArray(j) ? j : j && typeof j === 'object' && Array.isArray(j.locks) ? j.locks : null;
    if (!list) throw new Error('Not a Yeelock key file: a list of locks (name, sn, sign_key) was expected');
    if (!list.length) throw new Error('No lock in the file');
    if (list.length > 20) throw new Error('Too many locks in the file (at most 20)');
    const out = [], seen = new Set();
    list.forEach((v, i) => {
      const at = 'Lock ' + (i + 1) + ' in the file: ';
      if (!v || typeof v !== 'object' || Array.isArray(v)) throw new Error(at + 'not an object');
      const pick = (a, b) => (v[a] !== undefined ? v[a] : v[b]);
      const name = pick('name', 'lock_name'), sn = pick('sn', 'lock_sn'), key = pick('sign_key', 'ble_sign_key');
      if (name !== undefined && name !== null && typeof name !== 'string') throw new Error(at + 'its name is not text');
      if (typeof sn !== 'string' || !/^(EL_)?[A-Za-z0-9]{4,20}$/.test(sn.trim())) throw new Error(at + 'serial number (sn): 4 to 20 letters and digits');
      const hex = typeof key === 'string' ? key.replace(/[\s:-]/g, '') : '';
      if (!/^[0-9A-Fa-f]{16,64}$/.test(hex) || hex.length % 2) throw new Error(at + 'sign key (sign_key): hex of 8 to 32 bytes');
      const s = sn.trim().replace(/^EL_/, '');
      if (seen.has(s.toUpperCase())) throw new Error(at + 'serial number ' + s + ' is in the file twice');
      seen.add(s.toUpperCase());
      out.push({ name: String(name || '').replace(/[\x00-\x1f\x7f]/g, '').trim().slice(0, 40), sn: s, sign_key: hex.toLowerCase() });
    });
    return out;
  }
  const KEY_FILES = { tuya: tuyaKeyFile, yeelock: yeelockKeyFile };
  function keyShort(k) { const m = /\(\.\.(\w+)\)/.exec(k || ''); return m ? '..' + m[1] : k; }
  function cap(s) { s = String(s || ''); return s.charAt(0).toUpperCase() + s.slice(1); }

  // ---- Wi-Fi ------------------------------------------------------------------------------------------------
  async function wifiPage(page) {
    const w = await api('/wifi');
    const wm = (w.wifi_mode || {}).mode;
    setTitle('Wi-Fi', wm === 'off' ? badge('Off · Ethernet only', 'plain') : wm === 'sniffer' && !w.connected ? badge('Sniffer', 'info') : badge(w.connected ? 'Connected' : 'Not connected', w.connected ? 'ok' : 'warn'));
    const ssid = h('input', { value: w.ssid || '', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', maxlength: 32 });
    const pass = h('input', { type: 'password', autocomplete: 'new-password', placeholder: w.configured ? 'unchanged (' + w.password + ')' : 'Wi-Fi password', maxlength: 63 });

    const nets = h('div.list');
    nets.hidden = true;
    const netsHint = h('div.empty', icon('wifi'), 'Scan to list the Wi-Fi networks in range; pick one to fill in its name.');
    const scanBtn = h('button', { onclick: () => scan() }, icon('search'), 'Scan');
    async function scan() {
      await withBusy(scanBtn, async () => {
        await api('/wifi/scan', {});
        for (let i = 0; i < 20; i++) {
          await new Promise((r) => setTimeout(r, 700));
          const r = await api('/wifi/scan');
          if (!r.running) { showNets(r.networks || []); return; }
        }
      });
    }
    function showNets(list) {
      clear(nets);
      nets.hidden = false;
      netsHint.hidden = true;
      if (!list.length) nets.appendChild(h('div.item', h('span.dim', 'No networks found')));
      for (const n of list) {
        add(nets, h('div.item.pick', { onclick: () => { ssid.value = n.ssid; pass.value = ''; pass.placeholder = n.secure ? 'Wi-Fi password' : 'open network'; pass.focus(); } },
          bars(n.rssi), h('div', h('div.t', n.ssid), h('div.s', (n.secure ? 'WPA' : 'Open') + ' - channel ' + n.ch + ' - ' + n.rssi + ' dBm')),
          h('div.spacer'), n.ssid === w.ssid ? badge('current', 'ok') : null));
      }
    }
    const save = h('button.primary', { type: 'submit' }, 'Save and connect');
    const form = h('form.card', h('h2', icon('wifi'), 'Network'),
      h('label.field', h('span', 'Network name (SSID)'), ssid), h('label.field', h('span', 'Password'), pass),
      h('div.help', { style: 'margin:-6px 0 0' }, 'The address (DHCP or static) and DNS are on the ', h('a', { href: '#/net' }, 'Network'), ' page.'),
      foot(save));
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      const body = { ssid: ssid.value, password: pass.value };
      withBusy(save, async () => {
        const ok = await confirmSheet('Change the Wi-Fi?', 'The gateway tries the new network. If it is not connected within 60 seconds, it goes back to the current one by itself.', 'Save and connect');
        if (!ok) return;
        const r = await api('/wifi', body);
        pass.value = '';
        if (r.pending && r.pending.active) watchPending(r.pending, null);
        else toast('Saved: the gateway connects now', 'ok');
      });
    });
    if (w.pending && w.pending.active) watchPending(w.pending, null);
    if (w.wifi_mode) add(page, await wifiModeCard(w));
    add(page, h('div.grid.g2',
      h('div.card', h('h2', icon('wifi'), 'Now', h('span.right', w.connected ? bars(w.rssi) : null)), kv([['Network', w.ssid || 'not set'], ['Status', w.connected ? 'connected' : wm === 'off' ? 'radio off (Ethernet only)' : wm === 'sniffer' ? 'the sniffer has the radio' : 'not connected'], ['IP', w.ip], ['Signal', w.connected ? w.rssi + ' dBm' : ''], ['Name', w.hostname + '.local'], ['Address', w.dhcp ? 'DHCP' : 'static']])),
      form));
    // (1.15.8) the radios' power: Wi-Fi's (TX power, power save) and Bluetooth's (TX power), side by side
    const wr = wm !== 'off' ? await wifiRadioCard() : null, br = await bleRadioCard();
    if (wr || br) add(page, h('div.grid.g2', wr, br));
    add(page, [section('Networks around', scanBtn), netsHint, nets]);
    await wifiNetsCard(page);   // (1.3) the fallback networks
  }

  // (1.15.8) Bluetooth's TX power: the strongest by default (locks in drawers are behind wood); lower only against a weak
  // supply or to keep a nearby radio quieter. Applied at once; none on a gateway without Bluetooth LE of its own.
  async function bleRadioCard() {
    const b = await api('/system/ble').catch(() => null);
    if (!b || !b.available) return null;
    const sel = h('select', { 'aria-label': 'Bluetooth TX power' }, (b.steps || []).slice().reverse().map((v) => {
      const o = h('option', { value: v }, (v > 0 ? '+' : '') + v + ' dBm' + (v === b.max ? ' (maximum)' : ''));
      if (v === b.tx_dbm) o.selected = true;
      return o;
    }));
    const save = h('button.primary', { type: 'button', 'data-act': 'ble-radio' }, 'Save');
    save.addEventListener('click', () => withBusy(save, async () => {
      const r = await api('/system/ble', { tx_dbm: Number(sel.value) });
      toast('Bluetooth TX power ' + (r.tx_dbm > 0 ? '+' : '') + r.tx_dbm + ' dBm', 'ok');
      render();
    }));
    return h('div.card', h('h2', icon('bluetooth'), 'Bluetooth radio',
      h('span.right', badge((b.tx_dbm > 0 ? '+' : '') + b.tx_dbm + ' dBm' + (b.up ? '' : ' · not started'), 'plain'))),
      fld('TX power', sel, 'The strongest by default: locks in drawers are often behind wood. Lower it only on a weak power supply, '
        + 'or when the locks and sensors are close. Taken at once.'),
      foot(save));
  }

  // (1.15.8) The Wi-Fi radio on the Wi-Fi page: its TX power and power save - the same settings as the Network page's,
  // saved the same way (POST /net with every other setting as it is, tried first and undone in 60 s if it lost the network)
  async function wifiRadioCard() {
    const n = await api('/net').catch(() => null);
    if (!n || !n.settings) return null;
    const st = n.status || {}, cfg = n.settings;
    const tx = h('select', { 'aria-label': 'Wi-Fi TX power' }, (n.tx_steps || []).concat(['auto']).reverse().map((v) => {
      const o = h('option', { value: v }, v === 'auto' ? 'Automatic (maximum)' : v + ' dBm');
      if (String(v) === String(cfg.tx_power)) o.selected = true;
      return o;
    }));
    const ps = h('input.toggle', { type: 'checkbox', checked: !!cfg.power_save });
    const save = h('button.primary', { type: 'button', 'data-act': 'wifi-radio' }, 'Save');
    save.addEventListener('click', () => withBusy(save, async () => {
      const body = { mode: cfg.mode, dns_mode: cfg.dns_mode, hostname: cfg.hostname, tx_power: tx.value, power_save: ps.checked,
                     http_redirect: cfg.http_redirect };
      if (cfg.mode === 'static') Object.assign(body, { ip: cfg.ip, mask: cfg.mask, gw: cfg.gw });
      if (cfg.dns_mode === 'manual') Object.assign(body, { dns1: cfg.dns1, dns2: cfg.dns2 });
      if (String(tx.value) !== String(cfg.tx_power) && !await confirmSheet('Try the new TX power?',
        'The gateway reconnects with it. If it is not connected again within 60 seconds, it goes back to the current power by itself.', 'Try it')) return;
      const r = await api('/net', body);
      if (r.pending && r.pending.active) watchPending(r.pending, null);
      else { toast('Saved', 'ok'); render(); }
    }));
    return h('div.card', h('h2', icon('wifi'), 'Wi-Fi radio', h('span.right', st.tx_dbm ? badge(st.tx_dbm + ' dBm now', 'plain') : null)),
      fld('TX power', tx, 'Lower it when the router is close, or the gateway is on a weak power supply (its log says the power dipped): '
        + 'less current at each send. Automatic is the most the chip sends.'),
      switchFld(ps, 'Power save', n.sleep_forced ? 'Off is stored, but Bluetooth is running: power save stays on until a reboot (Bluetooth needs it).'
        : 'Wi-Fi modem sleep between beacons: less power, a little more delay. On by itself while Bluetooth runs.'),
      foot(save));
  }

  // (1.3.0) The Wi-Fi mode: Off (= the network priority "Ethernet only"), Client, Sniffer. Off and the sniffer's
  // hopping need Ethernet with an address; the gateway says why a choice is not possible now.
  const WIFI_MODES = [
    ['client', 'Client', 'wifi', 'Joins your Wi-Fi network (today\'s behaviour). With Ethernet first, Wi-Fi waits as the fallback.'],
    ['off', 'Off', 'power', 'The Wi-Fi radio is switched off and its driver unloaded: its memory is free and BLE gets the whole radio. Only while Ethernet carries the network.'],
    ['sniffer', 'Sniffer', 'search', 'The radio listens to the Wi-Fi around: access points, stations, channel load, attack alerts. Hops the channels while Ethernet carries the network.'],
  ];
  async function wifiModeCard(w) {
    const m = w.wifi_mode, mode = m.mode || 'client';
    const st = mode === 'sniffer' ? await api('/m/wifisniff/x/status').catch(() => null) : null;
    const chip = mode === 'off' ? 'Wi-Fi off (Ethernet only)' : mode === 'sniffer' ? (st && st.chip) || 'Sniffer' : w.connected ? 'Client · connected' : 'Client';
    const why = { off: m.off_ok ? '' : m.off_why, sniffer: m.sniffer_ok ? '' : m.sniffer_why, client: '' };
    const tiles = h('div.wm-tiles');
    for (const [v, label, ic, help] of WIFI_MODES) {
      const on = v === mode, blocked = !on && !!why[v];
      const extra = v === 'sniffer' && !blocked && !on && m.sniffer_kind === 'same' ? 'No Ethernet carries the network here: the sniffer would listen on the station\'s channel only (no hopping).' : '';
      const b = h('button.wm-tile' + (on ? '.on' : ''), { type: 'button', disabled: blocked || on, 'aria-pressed': on ? 'true' : 'false' },
        h('span.wm-ic', icon(ic)), h('span.wm-t', label, on ? badge('now', 'ok') : null), h('span.wm-s', help),
        blocked ? h('span.wm-why', icon('alert'), why[v]) : extra ? h('span.wm-why.info', icon('info'), extra) : null);
      b.addEventListener('click', () => withBusy(b, async () => {
        const text = v === 'off' ? 'The Wi-Fi radio goes off. Ethernet stays the only way to the gateway: if it has no address within 60 seconds, Wi-Fi comes back by itself. On the serial console, `wifi mode client` always switches it on again.'
          : v === 'sniffer' ? (m.sniffer_kind === 'same' ? 'The station stays connected; the sniffer listens on its channel only.' : 'The radio leaves your Wi-Fi network and listens to all channels. Ethernet carries the gateway; with "Ethernet first", Wi-Fi rejoins as the fallback if the cable is pulled.')
          : 'The radio joins your Wi-Fi network again (with Ethernet first: as the fallback).';
        if (!await confirmSheet('Wi-Fi mode: ' + label + '?', text, label)) return;
        const r = await api('/wifi', { mode: v });
        if (r.pending && r.pending.active) watchPending(r.pending, null);
        else { toast('Wi-Fi mode: ' + label, 'ok'); setTimeout(render, 600); }
      }));
      tiles.appendChild(b);
    }
    const notes = [];
    if (mode === 'off') notes.push(h('div.help', icon('info'), ' BLE scanning can now use the whole radio: ', w.ble_full ? h('b', '"Full radio time on Ethernet" is on.') : ['switch on ', h('b', '"Full radio time on Ethernet"'), ' in ', h('a', { href: '#/m/blesense' }, 'BLE sensors'), ' or ', h('a', { href: '#/m/blepresence' }, 'BLE presence'), '.']));
    if (mode === 'sniffer') notes.push(h('div.help', icon('info'), ' What it hears is on the ', h('a', { href: '#/m/wifisniff' }, 'Wi-Fi sniffer'), ' page. BLE shares the radio with it (40 % of the time).'));
    notes.push(h('div.help.dim', 'One setting with the network priority: Off is "Ethernet only" on the ', h('a', { href: '#/net' }, 'Network'), ' page. Changes are tried first and undone after 60 s unless the gateway has an address.'));
    return h('div.card.wm-card', h('h2', icon('wifi'), 'Wi-Fi mode', h('span.right', badge(chip, mode === 'off' ? 'plain' : mode === 'sniffer' ? 'info' : w.connected ? 'ok' : 'warn'))), tiles, notes);
  }

  // ---- safe apply (1.0.2): a network change is tried and reverted after 60 s unless connected ------------
  function watchPending(p, newUrl) {
    let bar = $('#pending');
    if (!bar) { bar = h('div.pending#pending', { role: 'status' }); document.body.appendChild(bar); }
    const end = Date.now() + (p.left || p.timeout || 60) * 1000;
    clearInterval(S.pendTimer);
    let busy = false, done = false;
    const draw = (kind, ...kids) => {
      bar.className = 'pending ' + kind;
      clear(bar);
      add(bar, [icon(kind === 'ok' ? 'check' : kind === 'crit' ? 'alert' : 'clock'), h('div', kids)]);
      bar.hidden = false;
    };
    const finish = (outcome) => {
      done = true;
      clearInterval(S.pendTimer);
      if (outcome === 'reverted') draw('crit', h('b', 'Reverted. '), 'The gateway did not connect with the new settings, so the previous ones are back.');
      else draw('ok', h('b', 'Kept. '), 'The new network settings work and are saved.');
      setTimeout(() => { bar.hidden = true; }, 7000);
      if (!$('#app').hidden) render();
    };
    const tick = async () => {
      if (done) return;
      const left = Math.max(0, Math.round((end - Date.now()) / 1000));
      if (left === 0 && Date.now() - end > 20000) {
        clearInterval(S.pendTimer);
        draw('warn', h('b', 'No answer from the gateway. '), newUrl ? ['If its address changed, open ', h('a', { href: newUrl }, newUrl), '. '] : null,
          'Otherwise it went back to the previous settings; reload this page.');
        return;
      }
      draw('info', h('b', 'Trying the new network settings. '), left ? 'Reverting in ' + left + ' s unless the gateway is reachable on its network.' : 'Waiting for the gateway...',
        newUrl ? [' New address: ', h('a', { href: newUrl }, newUrl)] : null);
      if (busy) return;
      busy = true;
      try {
        const r = await api('/net');
        const q = r.pending || {};
        if (!q.active) finish(q.outcome);
      } catch (e) { /* offline while it reconnects */ } finally { busy = false; }
    };
    S.pendTimer = setInterval(tick, 1000);
    tick();
  }

  // ---- Network (1.0.2): address, DNS, name and radio, time, tests -------------------------------------------
  function segmented(options, value, onchange) {
    const el = h('div.tabs.seg');
    const state = { value };
    for (const [v, label] of options) {
      const b = h('button', { type: 'button', onclick: () => { state.value = v; for (const x of el.children) x.classList.toggle('on', x === b); if (onchange) onchange(v); } }, label);
      if (v === value) b.classList.add('on');
      el.appendChild(b);
    }
    state.el = el;
    return state;
  }
  function textIn(value, attrs) {
    return h('input', Object.assign({ value: value || '', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false' }, attrs || {}));
  }
  function fld(label, input, help) { return h('label.field', h('span', label), input, help ? h('div.help', help) : null); }
  // (1.15.3) A new password typed twice: the pair, a show/hide eye, a live hint (too short, differs, matches) and the
  // buttons bound to it kept disabled until both agree and the length is right. o.a / o.b: inputs already on the page
  // (else made here); o.min, o.max; o.noColon (chpasswd takes no ":"). Every field on this web that SETS a password uses it.
  function pwPair(o) {
    o = o || {};
    const min = o.min || 8, max = o.max || 128;
    const a = o.a || h('input', { type: 'password', autocomplete: 'new-password', maxlength: max, placeholder: o.placeholder || (min + '-' + max + ' characters') });
    const b = o.b || h('input', { type: 'password', autocomplete: 'new-password', maxlength: max, placeholder: 'The same again' });
    a.setAttribute('aria-label', a.getAttribute('aria-label') || o.label || 'New password');
    b.setAttribute('aria-label', b.getAttribute('aria-label') || 'Repeat the password');
    a.classList.add('pw-a');
    b.classList.add('pw-b');
    const hint = h('div.help.pw-hint', { 'aria-live': 'polite' });
    const eye = h('button.icon.pw-eye', { type: 'button', title: 'Show the password', 'aria-label': 'Show the password', 'aria-pressed': 'false' }, icon('eye'));
    eye.addEventListener('click', () => {
      const show = a.type === 'password';
      a.type = b.type = show ? 'text' : 'password';
      eye.setAttribute('aria-pressed', String(show));
      eye.title = show ? 'Hide the password' : 'Show the password';
    });
    const btns = [];
    const check = () => {
      const v = a.value, w = b.value;
      if (!v && !w) return { ok: false, msg: '', kind: '' };
      if (v.length < min) return { ok: false, msg: 'At least ' + min + ' characters', kind: 'warn' };
      if (v.length > max) return { ok: false, msg: 'At most ' + max + ' characters', kind: 'warn' };
      if (o.noColon && v.includes(':')) return { ok: false, msg: 'No ":" in it', kind: 'warn' };
      if (!w) return { ok: false, msg: 'Type it once more below', kind: '' };
      if (v !== w) return { ok: false, msg: 'The two passwords differ', kind: 'crit' };
      return { ok: true, msg: 'The two match', kind: 'ok' };
    };
    const upd = () => {
      const c = check();
      hint.textContent = c.msg;
      hint.className = 'help pw-hint' + (c.kind ? ' ' + c.kind : '');
      b.classList.toggle('bad', c.kind === 'crit');
      for (const x of btns) if (!x.classList.contains('busy')) x.disabled = !c.ok;
    };
    a.addEventListener('input', upd);
    b.addEventListener('input', upd);
    const el = h('div.pw-pair',
      h('label.field', h('span', o.label || 'New password'), h('div.pw-wrap', a, eye)),
      h('label.field', h('span', o.label2 || 'Repeat the password'), b), hint);
    const me = {
      a, b, el, hint,
      ok: () => check().ok,
      value: () => a.value,
      clear: () => { a.value = b.value = ''; upd(); },
      bind: (btn) => { btns.push(btn); upd(); return btn; },
    };
    upd();
    return me;
  }
  function switchFld(input, label, help) { return h('label.field.switch', input, h('div', h('span', label), help ? h('div.help', { style: 'margin-top:2px' }, help) : null)); }

  async function networkPage(page, token) {
    const n = await api('/net');
    const t = await api('/time');   // one after the other: one connection to the gateway
    setFmt({ date: t.settings.date, h12: t.settings.h12, tz_off: t.tz_off });
    const st = n.status || {}, cfg = n.settings || {};
    const eth = n.eth && n.eth.available ? n.eth : null;   // (Ethernet)
    const est = (eth && eth.status) || {};
    const online = st.connected || est.connected;
    setTitle('Network', badge(online ? 'Online' + (eth ? (est.connected ? ' · Ethernet' : ' · Wi-Fi') : '') : 'Offline', online ? 'ok' : 'crit'));
    if (n.pending && n.pending.active) watchPending(n.pending, null);

    // -- address and DNS
    const ip = textIn(cfg.ip, { placeholder: '192.168.1.50', inputmode: 'decimal' });
    const mask = textIn(cfg.mask || '255.255.255.0', { inputmode: 'decimal' });
    const gw = textIn(cfg.gw, { placeholder: '192.168.1.1', inputmode: 'decimal' });
    const staticBox = h('div', h('div.inline', fld('IP address', ip), fld('Mask', mask)), fld('Router (gateway)', gw));
    const mode = segmented([['dhcp', 'DHCP (automatic)'], ['static', 'Static IP']], cfg.mode, (v) => { staticBox.hidden = v !== 'static'; });
    staticBox.hidden = cfg.mode !== 'static';
    const dns1 = textIn(cfg.dns1, { placeholder: '1.1.1.1', inputmode: 'decimal' });
    const dns2 = textIn(cfg.dns2, { placeholder: 'optional, e.g. 8.8.8.8', inputmode: 'decimal' });
    const dnsBox = h('div', h('div.inline', fld('DNS 1', dns1), fld('DNS 2', dns2)));
    const dnsHelp = h('div.help', { style: 'margin:0 0 14px' });
    const dnsMode = segmented([['auto', 'Automatic'], ['manual', 'Manual']], cfg.dns_mode, (v) => { dnsBox.hidden = v !== 'manual'; drawDnsHelp(); });
    function drawDnsHelp() {
      dnsHelp.textContent = dnsMode.value === 'manual' ? (mode.value === 'dhcp' ? 'These replace the DNS servers DHCP hands out.' : '') :
        (mode.value === 'dhcp' ? 'The DNS servers DHCP hands out.' : 'The router (gateway) answers DNS.');
    }
    dnsBox.hidden = cfg.dns_mode !== 'manual';
    drawDnsHelp();
    mode.el.addEventListener('click', drawDnsHelp);

    // -- name and radio
    const host = textIn(cfg.hostname, { maxlength: 32 });
    // (1.15.8) the radio's settings sent as they are stored (they are set on the Wi-Fi page)
    const tx = { value: cfg.tx_power === undefined || cfg.tx_power === null ? 'auto' : String(cfg.tx_power) };
    const ps = { checked: !!cfg.power_save };
    const rd = h('input', { type: 'checkbox', checked: cfg.http_redirect });

    const saveNet = h('button.primary', { type: 'button' }, 'Save network settings');
    saveNet.addEventListener('click', () => withBusy(saveNet, async () => {
      const body = { mode: mode.value, dns_mode: dnsMode.value, hostname: host.value.trim().toLowerCase(), tx_power: tx.value, power_save: ps.checked, http_redirect: rd.checked };
      if (mode.value === 'static') Object.assign(body, { ip: ip.value.trim(), mask: mask.value.trim(), gw: gw.value.trim() });
      if (dnsMode.value === 'manual') Object.assign(body, { dns1: dns1.value.trim(), dns2: dns2.value.trim() });
      const addrChange = body.mode !== cfg.mode || body.dns_mode !== cfg.dns_mode || String(body.tx_power) !== String(cfg.tx_power) ||
        (body.mode === 'static' && (body.ip !== cfg.ip || body.mask !== cfg.mask || body.gw !== cfg.gw)) ||
        (body.dns_mode === 'manual' && (body.dns1 !== cfg.dns1 || body.dns2 !== cfg.dns2));
      if (addrChange && !await confirmSheet('Try the new network settings?',
        'The gateway reconnects with them. If it is not connected again within 60 seconds, it goes back to the current settings by itself.', 'Try them')) return;
      const r = await api('/net', body);
      if (r.pending && r.pending.active) {
        const newUrl = body.mode === 'static' && body.ip !== st.ip ? 'https://' + body.ip + '/' : null;
        watchPending(r.pending, newUrl);
      } else { toast('Saved', 'ok'); render(); }
    }));

    // -- status
    const stats = (pairs) => h('div.stats', pairs.filter(([, v]) => v !== undefined && v !== null && v !== '').map(([k, v]) => h('div.stat', h('span', k), h('b', v))));
    const now = h('div.card', h('h2', icon(eth ? 'wifi' : 'globe'), eth ? 'Wi-Fi now' : 'Now', h('span.right', st.wifi_off ? badge(st.wifi_parked ? 'Radio idle' : 'Radio off', 'plain') : bars(st.rssi))),
      stats([['IP address', st.ip && h('span.mono', st.ip)], ['Mask', st.mask && h('span.mono', st.mask)], ['Router', st.gw && h('span.mono', st.gw)],
        ['DNS', st.dns1 && h('span.mono', st.dns1 + (st.dns2 ? ', ' + st.dns2 : ''))], ['Wi-Fi', st.ssid], ['Signal', st.connected ? st.rssi + ' dBm' : st.wifi_parked ? 'radio idle: Ethernet carries the gateway' : st.wifi_off ? 'radio off (Ethernet only)' : !st.ssid ? 'not set up' : est.connected ? 'standby: Ethernet carries the gateway' : 'not connected'],
        ['Channel', st.channel], ['Access point', st.bssid && h('span.mono', st.bssid)], ['MAC', st.mac && h('span.mono', st.mac)],
        ['TX power', st.tx_dbm ? st.tx_dbm + ' dBm' : ''], ['Power save', st.connected ? (st.sleep ? 'on' : 'off') : '']]));

    if (eth) add(page, ethSection(eth, token));
    add(page, now);
    add(page, [section(eth ? 'Wi-Fi settings' : 'Settings'), h('div.card',
      h('div.split',
        h('div', h('h2', icon('link'), eth ? 'Wi-Fi address and DNS' : 'Address and DNS'),
          h('div.field', h('span.lbl', 'Address'), mode.el), staticBox,
          h('div.field', { style: 'margin-bottom:8px' }, h('span.lbl', 'DNS servers'), dnsMode.el), dnsHelp, dnsBox),
        h('div', h('h2', icon('chip'), 'Name'),
          fld('Hostname', host, cfg.hostname + '.local - a-z, 0-9 and -'),
          switchFld(rd, 'Redirect http:// to https://', 'A small server on port 80 that sends browsers to HTTPS. Off frees its memory.'),
          // (1.15.8) the Wi-Fi radio (TX power, power save) is on the Wi-Fi page: one place, not two
          h('div.help', 'The Wi-Fi radio - its TX power and power save - is on the ', h('a', { href: '#/wifi' }, 'Wi-Fi'), ' page.'))),
      h('div.card-foot.between', h('div.help', 'Address and DNS changes are tried first: the gateway keeps them only if it is connected again within 60 s.'), saveNet))]);

    // -- time
    const ts = t.settings || {};
    const zoneSel = h('select');
    let matched = false;
    for (const [name, tz] of t.zones || []) {
      // (Pi) the zone's IANA name, its POSIX rule as the tooltip
      const o = t.system ? h('option', { value: name, title: tz }, name.replace(/_/g, ' ')) : h('option', { value: name }, name.replace(/_/g, ' ') + '  (' + tz + ')');
      if (!matched && (name === ts.tz_name || (!ts.tz_name && tz === ts.tz))) { o.selected = true; matched = true; }
      zoneSel.appendChild(o);
    }
    const custom = h('option', { value: '' }, 'Custom POSIX string...');
    if (!matched) custom.selected = true;
    zoneSel.appendChild(custom);
    const tzIn = textIn(ts.tz, { maxlength: 63, placeholder: 'CET-1CEST,M3.5.0,M10.5.0/3' });
    const tzBox = fld('POSIX TZ', tzIn, 'Name, offset WEST of UTC, summer name, start and end rule. Europe/Prague: CET-1CEST,M3.5.0,M10.5.0/3');
    tzBox.hidden = matched;
    zoneSel.addEventListener('change', () => { tzBox.hidden = zoneSel.value !== ''; });
    const ntp = [0, 1, 2].map((i) => textIn((ts.ntp || [])[i], { maxlength: 63, placeholder: i ? 'optional' : 'pool.ntp.org' }));
    const ivl = h('input', { type: 'number', min: 5, max: 1440, value: ts.ntp_interval, inputmode: 'numeric' });
    const sample = 1795867385;   // 28 Nov 2026 14:03:05 UTC, shown in UTC
    const ex = (o) => { const keep = S.fmt; S.fmt = { date: o, h12: false, tz_off: 0 }; const r = fmtDate(sample); S.fmt = keep; return r; };
    const dateSel = h('select', { style: 'min-width:0' }, ['dmy', 'mdy', 'ymd'].map((o) => { const e = h('option', { value: o }, o.toUpperCase() + '  ' + ex(o)); if (o === ts.date) e.selected = true; return e; }));
    const clock = segmented([['24', '24 h  (14:03)'], ['12', '12 h  (2:03 PM)']], ts.h12 ? '12' : '24');
    const saveTime = h('button.primary', { type: 'button' }, 'Save time settings');
    saveTime.addEventListener('click', () => withBusy(saveTime, async () => {
      const r = await api('/time', { tz: zoneSel.value || tzIn.value.trim(), ntp: ntp.map((x) => x.value.trim()), ntp_interval: Number(ivl.value),
        date: dateSel.value, h12: clock.value === '12' });
      setFmt({ date: r.settings.date, h12: r.settings.h12, tz_off: r.tz_off });
      toast('Saved', 'ok');
      render();
    }));
    const localNow = h('div.big', t.set ? fmtTime(t.now) : 'Not set');
    const localDate = h('div.dim.small', t.set ? fmtDate(t.now) + ' · ' + (ts.tz_name || ts.tz).replace(/_/g, ' ') : 'NTP sets it once the gateway is online');
    const t0 = Date.now();
    const tick = () => { if (token !== S.pageToken || !t.set) return; localNow.textContent = fmtTime(t.now + Math.round((Date.now() - t0) / 1000)); setTimeout(tick, 1000); };
    setTimeout(tick, 1000);
    const syncBtn = h('button', { type: 'button', onclick: () => runTest('ntp', {}, syncBtn) }, icon('refresh'), 'Sync now');
    const offset = (t.tz_off >= 0 ? '+' : '-') + z2(Math.floor(Math.abs(t.tz_off) / 3600)) + ':' + z2(Math.abs(t.tz_off) / 60 % 60);
    const stat = (k, v) => h('div.stat', h('span', k), h('b', v));
    tzBox.classList.add('wide');
    add(page, [section('Time'), h('div.card',
      h('div.clock-strip',
        h('div.clock-now', h('span.ic', icon('clock')), h('div', localNow, localDate)),
        h('div.facts', t.system
          ? stat('Raspberry Pi OS', h('span', { title: t.system.ntp_service + (t.system.server ? ': ' + t.system.server : '') }, t.system.synced ? 'synchronised' : t.system.ntp_on ? 'not synchronised yet' : 'NTP off'))
          : stat('Last NTP sync', t.last_sync ? fmtDT(t.last_sync) : 'none since boot'), stat('UTC offset now', offset),
          stat('Status', badge(t.set ? 'Set' : 'Not set', t.set ? 'ok' : 'warn'))),
        h('div.acts2', syncBtn)),
      h('div.form-grid',
        fld('Time zone', zoneSel, t.system ? 'Saved, it is Raspberry Pi OS\'s time zone too' + (t.system.timezone ? ' (now ' + t.system.timezone.replace(/_/g, ' ') + ')' : '') + '.' : null),
        fld('Date format', dateSel), tzBox,
        h('div.field', h('span.lbl', 'Clock'), clock.el),
        t.system ? null : fld('Sync every (minutes)', ivl, '5 to 1440 minutes. Sync now asks at once.'),
        t.system
          ? h('div.field.wide', h('span.lbl', 'NTP'), h('div.help', 'Raspberry Pi OS keeps the clock (' + t.system.ntp_service + (t.system.server ? ', now from ' + t.system.server : '') + '). Its servers are set in /etc/systemd/timesyncd.conf.'))
          : h('div.field.wide', h('span.lbl', 'NTP servers (host names or IPv4 addresses, up to 3)'), h('div.ntp-list', ntp))),
      h('div.card-foot', { style: 'padding-top:4px' }, saveTime))]);

    // -- tests
    const result = h('div.card.result');
    const tiles = {};
    const dnsHost = textIn('api.yeeloc.com', { maxlength: 63 });
    const tcpHost = textIn('api.yeeloc.com', { maxlength: 63 });
    const tcpPort = textIn('443', { inputmode: 'numeric', maxlength: 5 });
    const url = textIn('https://api.yeeloc.com/', { maxlength: 200 });
    const pingIp = textIn('', { placeholder: st.gw || 'the router', inputmode: 'decimal' });
    const tile = (ic, title, sub, inputs, kind, body) => {
      const b = h('button.small', { type: 'button' }, icon('play'), 'Run');
      b.addEventListener('click', () => runTest(kind, body(), b));
      const state = h('span.test-state');
      const c = h('div.card.test', h('div.test-head', h('span.test-ic', icon(ic)), h('div', h('div.t', title), h('div.s', sub))), inputs, h('div.card-foot', state, b));
      tiles[kind] = { card: c, state };
      return c;
    };
    add(page, [section('Network tests'), h('div.tests',
      tile('search', 'DNS', 'resolve a name', fld('Host', dnsHost), 'dns', () => ({ host: dnsHost.value.trim() })),
      tile('link', 'TCP', 'connect to host:port', h('div.inline.port', fld('Host', tcpHost), fld('Port', tcpPort)), 'tcp', () => ({ host: tcpHost.value.trim(), port: tcpPort.value.trim() })),
      tile('shield', 'HTTPS', 'GET, certificate checked', fld('URL', url), 'https', () => ({ url: url.value.trim() })),
      tile('wifi', 'Ping', 'ICMP echo, 4 times', fld('IPv4 address', pingIp), 'ping', () => ({ host: pingIp.value.trim() })),
      tile('clock', 'NTP', 'synchronise the clock now', h('div.help', { style: 'margin:0' }, 'Asks ' + ((ts.ntp || [])[0] || 'the NTP server') + ' and waits up to 10 s.'), 'ntp', () => ({}))),
    result]);
    S.testTiles = tiles;
    drawResult(result, n.test || {});
    S.resultEl = result;
    S.resultToken = token;
    if (n.test && n.test.running) pollTest(token);
  }

  // (Ethernet) The wired network: its state, the network priority, its own address and DNS. A change is
  // tried as Wi-Fi's are: kept once the gateway has an address again (on either network), else undone.
  const PRIO = [['eth_first', 'Ethernet first', 'Wi-Fi joins only while Ethernet has no address.'],
    ['eth_only', 'Ethernet only', 'The Wi-Fi radio is off: more air time for BLE, less power.'],
    ['wifi', 'Wi-Fi only', 'Ethernet is not used.']];
  function ethSection(e, token) {
    const s = e.settings || {}, st = e.status || {};
    const out = [section('Ethernet')];
    const stats = (pairs) => h('div.stats', pairs.filter(([, v]) => v !== undefined && v !== null && v !== '').map(([k, v]) => h('div.stat', h('span', k), h('b', v))));
    const on = s.priority !== 'wifi';
    const state = !on ? badge('Off', 'plain') : st.connected ? badge('Connected', 'ok') : st.link ? badge('No address', 'warn') : st.started ? badge('No cable', 'warn') : badge('Not running', 'crit');
    const nowCard = h('div.card', h('h2', icon('eth'), 'Ethernet now', h('span.right', state)),
      on && !st.started && st.error ? banner('warn', 'alert', st.error) : null,
      !e.board && !e.pins_set ? h('div.help', { style: 'margin:0 0 10px' }, 'No W5500 on this board profile: wire one and set its pins on the ', h('a', { href: '#/system' }, 'System'), ' page (Board).') : null,
      stats([['IP address', st.ip && h('span.mono', st.ip)], ['Mask', st.mask && h('span.mono', st.mask)], ['Router', st.gw && h('span.mono', st.gw)],
        ['DNS', st.dns1 && h('span.mono', st.dns1 + (st.dns2 ? ', ' + st.dns2 : ''))], ['Link', st.link ? (st.speed ? st.speed + ' Mbit/s' : 'up') + (st.full_duplex === false ? ', half duplex' : '') : on ? 'down' : ''],
        ['MAC', st.mac && h('span.mono', st.mac)]]));
    // the priority: three choices, each with a line of why
    const prioHelp = h('div.help', { style: 'margin:0 0 14px' });
    const prio = segmented(PRIO.map(([v, l]) => [v, l]), s.priority || 'wifi', (v) => { drawPrio(v); });
    const ip = textIn(s.ip, { placeholder: '192.168.1.60', inputmode: 'decimal' });
    const mask = textIn(s.mask || '255.255.255.0', { inputmode: 'decimal' });
    const gw = textIn(s.gw, { placeholder: '192.168.1.1', inputmode: 'decimal' });
    const staticBox = h('div', h('div.inline', fld('IP address', ip), fld('Mask', mask)), fld('Router (gateway)', gw));
    const mode = segmented([['dhcp', 'DHCP (automatic)'], ['static', 'Static IP']], s.mode || 'dhcp', (v) => { staticBox.hidden = v !== 'static'; });
    staticBox.hidden = s.mode !== 'static';
    const dns1 = textIn(s.dns1, { placeholder: '1.1.1.1', inputmode: 'decimal' });
    const dns2 = textIn(s.dns2, { placeholder: 'optional, e.g. 8.8.8.8', inputmode: 'decimal' });
    const dnsBox = h('div.inline', fld('DNS 1', dns1), fld('DNS 2', dns2));
    const dnsMode = segmented([['auto', 'Automatic'], ['manual', 'Manual']], s.dns_mode || 'auto', (v) => { dnsBox.hidden = v !== 'manual'; });
    dnsBox.hidden = s.dns_mode !== 'manual';
    const addr = h('div', h('div.field', h('span.lbl', 'Ethernet address'), mode.el), staticBox,
      h('div.field', { style: 'margin-bottom:8px' }, h('span.lbl', 'DNS servers'), dnsMode.el), dnsBox);
    function drawPrio(v) {
      const p = PRIO.find((x) => x[0] === v) || PRIO[2];
      prioHelp.textContent = p[2];
      addr.hidden = v === 'wifi';
    }
    drawPrio(prio.value);
    const save = h('button.primary', { type: 'button' }, 'Save Ethernet settings');
    save.addEventListener('click', () => withBusy(save, async () => {
      const body = { priority: prio.value, mode: mode.value, dns_mode: dnsMode.value };
      if (mode.value === 'static') Object.assign(body, { ip: ip.value.trim(), mask: mask.value.trim(), gw: gw.value.trim() });
      if (dnsMode.value === 'manual') Object.assign(body, { dns1: dns1.value.trim(), dns2: dns2.value.trim() });
      if (!await confirmSheet('Try the new Ethernet settings?',
        'The gateway applies them. If it has no address on either network within 60 seconds, it goes back to the current settings by itself.', 'Try them')) return;
      const r = await api('/net', { eth: body });
      if (r.pending && r.pending.active) {
        const newUrl = body.mode === 'static' && body.ip !== st.ip ? 'https://' + body.ip + '/' : null;
        watchPending(r.pending, newUrl);
      } else { toast('Saved', 'ok'); render(); }
    }));
    const form = h('div.card',
      h('div.split',
        h('div', h('h2', icon('globe'), 'Network priority'), h('div.field', { style: 'margin-bottom:8px' }, prio.el), prioHelp),
        h('div', h('h2', icon('link'), 'Ethernet address and DNS'), addr)),
      h('div.card-foot.between', h('div.help', 'Tried first: kept only if the gateway has an address again within 60 s.'), save));
    // (1.3.0) a hint only: the cable has held for an hour, so Wi-Fi could be switched off (eth_only)
    const hint = e.eth_only_hint ? h('div.card.hint-card', h('div.row', { style: 'gap:12px;align-items:flex-start' }, icon('info'),
      h('div', { style: 'flex:1;min-width:0' }, h('b', 'Ethernet has held for ' + dur(e.up_for || 3600) + ' without a drop.'),
        h('div.help', 'With Ethernet only, the Wi-Fi radio is off: BLE scanning gets the radio to itself (switch on "Full radio time on Ethernet" in BLE sensors or BLE presence) and the gateway draws less. If the cable is pulled, Wi-Fi does not step in.')),
      h('button', { type: 'button', onclick: (ev) => { const b = Array.from(prio.el.children).find((x) => x.textContent === 'Ethernet only'); if (b) b.click(); ev.currentTarget.closest('.hint-card').scrollIntoView({ block: 'nearest' }); toast('Ethernet only chosen below: save to try it', 'ok'); } }, 'Choose Ethernet only'))) : null;
    out.push(nowCard, hint, h('div', { style: 'height:16px' }), form, section('Wi-Fi'));
    return out;
  }

  const TEST_NAMES = { dns: 'DNS', tcp: 'TCP', https: 'HTTPS', ntp: 'NTP', ping: 'Ping' };
  // The last test's result: one full-width panel under the tests; its test's card is marked.
  function drawResult(el, r) {
    clear(el);
    for (const k in S.testTiles || {}) {
      const tl = S.testTiles[k];
      tl.card.classList.toggle('ran', k === r.kind);
      clear(tl.state);
      if (k === r.kind) add(tl.state, r.running ? badge('Running', 'info') : badge(r.ok ? 'OK' : 'Failed', r.ok ? 'ok' : 'crit'));
    }
    if (!r.kind) { add(el, [h('h2', icon('gauge'), 'Last result'), h('div.dim', 'Run a test above: its result appears here.')]); return; }
    if (r.running) {
      add(el, [h('h2', icon('gauge'), 'Last result: ' + TEST_NAMES[r.kind], h('span.right', badge('Running', 'info'))),
        h('div.row', h('span.spin'), h('div', h('div.t', r.target), h('div.dim.small', Math.round((r.elapsed || 0) / 100) / 10 + ' s')))]);
      return;
    }
    add(el, [h('h2', icon('gauge'), 'Last result: ' + TEST_NAMES[r.kind], h('span.right', badge(r.ok ? 'OK' : 'Failed', r.ok ? 'ok' : 'crit'))),
      h('div.result-body',
        h('div.res-sum.' + (r.ok ? 'ok' : 'bad'), icon(r.ok ? 'check' : 'alert'), h('div', h('div.t', r.summary), h('div.dim.small', r.target + ' · ' + r.ms + ' ms' + (r.age !== undefined ? ' · ' + ago(Date.now() / 1000 - r.age) : '')))),
        (r.details || []).length ? kv((r.details || []).map(([k, v]) => [k || ' ', h('span.mono', v)])) : null)]);
  }
  async function runTest(kind, body, btn) {
    await withBusy(btn, async () => {
      const r = await api('/net/test', Object.assign({ kind }, body));
      if (S.resultEl) { drawResult(S.resultEl, r); S.resultEl.scrollIntoView({ behavior: 'smooth', block: 'nearest' }); }
      await pollTest(S.pageToken);
      if (kind === 'ntp' && route().path === '/net') render();
    });
  }
  async function pollTest(token) {
    for (let i = 0; i < 80; i++) {
      await new Promise((res) => setTimeout(res, 600));
      if (token !== S.pageToken) return;
      let r;
      try { r = await api('/net/test'); } catch (e) { continue; }
      if (S.resultEl) drawResult(S.resultEl, r);
      if (!r.running) return;
    }
  }

  // ---- ZIGMon -------------------------------------------------------------------------------------------------
  async function zigmonPage(page, token) {
    const z = await api('/zigmon');
    setTitle('ZIGMon', badge(z.paired ? 'Paired' : 'Not paired', z.paired ? 'ok' : 'warn'));
    const p = z.pairing || {};
    const fp = h('div.fp', fpLines(z.fingerprint_pretty));
    if (p.active) {
      const ring = h('i', { style: 'width:' + Math.round(p.expires_in / 6) + '%' });
      const left = h('span', '');
      let s = p.expires_in;
      const tick = () => {
        left.textContent = Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0');
        ring.style.width = Math.max(0, s / 6) + '%';
        if (s-- > 0 && token === S.pageToken) setTimeout(tick, 1000);
        else if (token === S.pageToken) render();
      };
      tick();
      // (1.15.5) once ZIGMon took the code (or it was cancelled elsewhere) the page shows it by itself: no F5
      const watch = async () => {
        if (token !== S.pageToken) return;
        let z2 = null;
        try { z2 = await api('/zigmon'); } catch (e) { z2 = null; }
        if (token !== S.pageToken) return;
        if (z2 && !(z2.pairing || {}).active) {
          if (z2.paired) toast('Paired with ' + (z2.zigmon || 'ZIGMon'), 'ok');
          render(); return;
        }
        setTimeout(watch, 2000);
      };
      setTimeout(watch, 2000);
      add(page, h('div.grid.g2',
        h('div.card', h('h2', icon('key'), 'Pairing code', h('span.right.dim.small', 'valid ', left)),
          h('button.code.code-copy', { type: 'button', title: 'Click to copy the code', onclick: () => copyText(String(p.code), 'The code') },
            h('span', p.code), h('span.code-hint', icon('copy'), 'click to copy')),
          h('div.ring', ring), h('div.gap'),
          h('ol.steps',
            h('li', 'In ZIGMon: Settings > Devices > ESP32 gateways > Add.'),
            h('li', 'Enter the address ', h('b', z.ip || (z.hostname + '.local')), ' and this code.'),
            h('li', 'Check that ZIGMon shows the same fingerprint, then confirm.')),
          foot(h('button', { onclick: (e) => withBusy(e.currentTarget, async () => { await api('/zigmon/cancel', {}); render(); }) }, 'Cancel pairing'))),
        h('div.card', h('h2', icon('shield'), 'Certificate fingerprint (SHA-256)'), fp,
          h('div.help', { style: 'margin-top:12px' }, 'ZIGMon must show the same fingerprint. The code is used once; a wrong one spends it. Five wrong codes lock pairing for 15 minutes.'))));
      return;
    }
    const pairBtn = h('button.primary', { onclick: () => withBusy(pairBtn, async () => { await api('/zigmon/pair', {}); render(); }) }, icon('link'), z.paired ? 'Pair again' : 'Pair with ZIGMon');
    const unpairBtn = h('button.danger', { onclick: async () => {
      if (!await confirmSheet('Forget ZIGMon?', 'ZIGMon loses control of this gateway until you pair again.', 'Forget', 'danger')) return;
      withBusy(unpairBtn, async () => { await api('/zigmon/unpair', {}); toast('ZIGMon forgotten', 'ok'); render(); });
    } }, 'Unpair');
    add(page, h('div.grid.g2',
      h('div.card', h('h2', icon('link'), 'Pairing', h('span.right', badge(z.paired ? 'Paired' : 'Not paired', z.paired ? 'ok' : 'warn'))),
        z.paired ? h('div', h('div.big', z.zigmon || 'ZIGMon'), h('div.dim', { style: 'margin-top:4px' }, 'is paired and controls this gateway. Requests are signed with a key only the two of you know.'))
          : h('div.dim', 'ZIGMon finds the modules of this gateway and controls them. Pairing takes a 6-digit code from here.'),
        p.locked_for ? h('div', { style: 'margin-top:14px' }, banner('warn', 'alert', 'Pairing is locked for ' + Math.ceil(p.locked_for / 60) + ' more minutes after 5 wrong codes.')) : null,
        h('div.gap'), kv([['Address', h('span.mono', z.ip || '')], ['Name', h('span.mono', z.hostname + '.local')], ['Gateway ID', h('span.mono', z.id || '')]]),
        foot(z.paired ? h('div.left', unpairBtn) : null, pairBtn)),
      h('div.card', h('h2', icon('shield'), 'Certificate fingerprint (SHA-256)'), fp,
        h('div.help', { style: 'margin-top:12px' }, 'This gateway made its own certificate. When your browser or ZIGMon asks, compare this fingerprint; the CLI command ', h('code', 'fingerprint'), ' shows it too.'))));
    if (z.announce) add(page, announceCard(z));
  }

  // (PROTOCOL.md 15) opt-in: tell ZIGMon when this gateway's address changes. Off by default - the gateway then
  // never connects to ZIGMon (ZIGMon always asks it); ZIGMon finds it again by itself or is told by hand.
  function announceCard(z) {
    const a = z.announce, st = a.state || {};
    const sw = h('input', { type: 'checkbox', checked: !!a.on, name: 'announce_on', disabled: !z.paired });
    const url = h('input', { value: a.url || a.suggest || '', name: 'announce_url', maxlength: 120, placeholder: 'https://192.168.1.10', autocapitalize: 'off', spellcheck: 'false' });
    const save = h('button.primary', { type: 'submit', disabled: !z.paired }, 'Save');
    const now = h('button', { type: 'button', disabled: !a.on || !z.paired, onclick: () => withBusy(now, async () => { await api('/zigmon/announce/now', {}); toast('Telling ZIGMon in a moment', 'ok'); render(); }) }, icon('refresh'), 'Send now');
    const live = h('div.announce-state.dim.small');
    const said = [];
    if (a.on && st.ip) said.push('This gateway is at ' + st.ip + (st.told === st.ip ? ' - ZIGMon has been told.' : st.sending ? ' - telling ZIGMon…' : st.gave_up ? ' - ZIGMon could not be told (gave up after ' + st.tries + ' tries).' : st.next_in ? ' - next try in ' + st.next_in + ' s.' : '.'));
    if (st.last_msg) said.push('Last: ' + st.last_msg + (st.last_ago !== undefined ? ' (' + dur(st.last_ago) + ' ago)' : '') + '.');
    patch(live, said.join(' '));
    const form = h('form.card.announce', h('h2', icon('globe'), 'Address changes', h('span.right', badge(a.on ? 'On' : 'Off', a.on ? 'ok' : 'plain'))),
      switchFld(sw, 'Tell ZIGMon when my address changes', 'On boot and whenever its address changes (Wi-Fi, Ethernet, a new DHCP address) this gateway sends ZIGMon a notice signed with the pairing key. ZIGMon takes the new address only after it has checked the certificate and the key there.'),
      h('label.field', h('span', 'ZIGMon\'s address'), url, h('div.help', a.suggest ? 'ZIGMon last asked from ' + a.suggest.replace('https://', '') + '. ' : '', 'Its dashboard, e.g. https://192.168.1.10 or https://zigmon.lan:8443 - the notice goes to /index.php?api=esp-announce there.')),
      banner('info', 'alert', h('b', 'It needs this gateway to reach ZIGMon'), ' (HTTPS, 443 unless the address says otherwise): in a separate VLAN that is an extra firewall rule. Without it ZIGMon finds the gateway by itself (its name over mDNS, within one network segment) or is told the new address by hand (Change address… on its card).'),
      live, foot(now, save));
    form.addEventListener('submit', (e) => { e.preventDefault(); withBusy(save, async () => { await api('/zigmon/announce', { on: sw.checked, url: url.value.trim() }); toast(sw.checked ? 'ZIGMon is told when the address changes' : 'Off: ZIGMon is not told', 'ok'); render(); }); });
    if (a.on && (st.sending || st.next_in)) startPoll(() => render(), 4000);
    return form;
  }

  // ---- (PROTOCOL.md 11.12) Console: the serial CLI over the web, one line per request ----------------------------
  // Costs the gateway nothing while it is not used: no poll, no stream; a request only on Enter or a chip; the history
  // and the completion are the page's (the command names fetched once, on the first Tab). The scrollback stays while
  // the page is open (in memory), the history for the browser session (sessionStorage).
  const CON = { lines: [], cmds: null, busy: false, ui: null };
  const CON_HIST = 'gw.console.history', CON_KEEP = 200000;
  const CON_CHIPS = ['help', 'status', 'efr32radio status', 'mem'];
  function conHist() {
    try { const v = JSON.parse(sessionStorage.getItem(CON_HIST) || '[]'); return Array.isArray(v) ? v.filter((x) => typeof x === 'string') : []; } catch (e) { return []; }
  }
  function conHistSave(list) {
    try { sessionStorage.setItem(CON_HIST, JSON.stringify(list.slice(-100))); } catch (e) { /* private mode: in memory only */ }
  }
  // the line as shown: a secret argument (wifi set ... <password>, yeelock add ... <key>) masked
  const conMask = (line, from) => (from >= 0 ? line.slice(0, from) + '•'.repeat(Math.min(12, Math.max(4, line.length - from))) : line);
  function conPrint(kind, text) {
    CON.lines.push([kind, text]);
    let size = CON.lines.reduce((n, l) => n + l[1].length, 0);
    while (size > CON_KEEP && CON.lines.length > 1) size -= CON.lines.shift()[1].length;
    if (CON.ui && CON.ui.out.isConnected) conDraw(true);
  }
  function conLineEl(l) {
    if (l[0] === 'cmd') return h('div.cl-cmd', h('span.con-ps', 'zgw>'), ' ' + l[1]);
    return h('div.cl-' + l[0], l[1]);
  }
  function conDraw(appendOnly) {
    const o = CON.ui.out;
    const atEnd = o.scrollTop + o.clientHeight >= o.scrollHeight - 24;
    if (appendOnly && o.childElementCount === CON.lines.length - 1) o.appendChild(conLineEl(CON.lines[CON.lines.length - 1]));
    else { o.textContent = ''; add(o, CON.lines.map(conLineEl)); }
    CON.ui.empty.hidden = CON.lines.length > 0;
    if (atEnd || !appendOnly) o.scrollTop = o.scrollHeight;   // auto-scroll, unless the user scrolled up to read
  }
  function conCopyText() { return CON.lines.map((l) => (l[0] === 'cmd' ? 'zgw> ' : '') + l[1].replace(/\n$/, '')).join('\n'); }

  // The typed confirmation of a restart or an erasure (the gateway answers 428 until it is given).
  function conConfirm(line, word, password) {
    return new Promise((resolve) => {
      openSheet((p, close) => {
        const conf = textIn('', { placeholder: word, 'aria-label': 'Type ' + word });
        const pw = password ? h('input', { type: 'password', autocomplete: 'current-password', 'aria-label': 'Admin password' }) : null;
        const fresh = /factory/.test(line);
        const go = h('button.' + (fresh ? 'danger' : 'primary'), { type: 'submit' }, icon(fresh ? 'trash' : 'power'), 'Run it');
        const form = h('form', h('h2', 'Run “' + line + '”?'),
          h('p.lead', fresh ? 'This erases everything on the gateway - Wi-Fi, the admin password, the ZIGMon pairing, every module\'s settings and keys - and restarts it.'
            : /^reboot\b/.test(line) ? 'The gateway answers, then restarts; this page reloads once it is back.' : 'This changes the gateway right away and may restart it or cut the connection.'),
          fld('Type ' + word + ' to confirm', conf), pw ? fld('Admin password', pw) : null,
          h('div.actions', h('button', { type: 'button', onclick: () => { close(); resolve(null); } }, 'Cancel'), go));
        form.addEventListener('submit', (e) => {
          e.preventDefault();
          if (conf.value.trim() !== word) { toast('Type ' + word + ' to confirm', 'warn'); conf.focus(); return; }
          if (pw && !pw.value) { toast('The admin password, please', 'warn'); pw.focus(); return; }
          const v = { confirm: conf.value.trim(), password: pw ? pw.value : undefined };
          if (pw) pw.value = '';
          close();
          resolve(v);
        });
        add(p, form);
      });
    });
  }

  async function conRun(line, extra) {
    line = String(line || '').trim();
    const ui = CON.ui;
    if (!line || CON.busy) return;
    if (line === 'clear' || line === 'cls') { CON.lines = []; conDraw(); return; }
    CON.busy = true;
    if (ui) { ui.run.classList.add('busy'); ui.run.disabled = true; ui.state.hidden = false; }
    let res = null, err = null;
    try { res = await api('/console', Object.assign({ line }, extra || {})); } catch (e) { err = e; }
    CON.busy = false;
    if (ui) { ui.run.classList.remove('busy'); ui.run.disabled = false; ui.state.hidden = true; }
    const b = (err ? err.body : res) || {};
    const from = typeof b.secret_from === 'number' ? b.secret_from : -1;
    if (!extra) {   // the history: what was typed, never a line with a secret in it
      const hs = conHist();
      if (from < 0 && hs[hs.length - 1] !== line) { hs.push(line); conHistSave(hs); }
      if (ui) ui.hist = null;
    }
    if (err && err.status === 428 && b.confirm) {
      conPrint('cmd', conMask(line, from));
      conPrint('note', 'needs a confirmation: ' + (b.password ? 'type ' + b.confirm + ' and the admin password' : 'type ' + b.confirm));
      const v = await conConfirm(conMask(line, from), b.confirm, !!b.password);
      if (!v) { conPrint('note', 'cancelled'); return; }
      return conRun(line, v);
    }
    if (!extra) conPrint('cmd', conMask(line, from));
    if (err) { conPrint('err', err.status ? err.message : 'the gateway does not answer: ' + err.message); return; }
    if (res.out) conPrint('out', res.out);
    else if (!res.restart) conPrint('note', '(no output)');
    if (res.timed_out) conPrint('note', 'still running after ' + (CON.limit || 10) + ' s: this is its output so far (the rest is not shown)');
    if (res.restart) awaitReboot(res.restart === 'factory-reset' ? 'The gateway erases everything and restarts.' : 'The console\'s reboot.', 'Console', '#/console');
  }

  async function conComplete(input) {
    if (!CON.cmds) {
      try { const r = await api('/console'); CON.cmds = r.commands || []; CON.limit = r.limit_s || 10; } catch (e) { fail(e); return; }
    }
    const v = input.value, at = input.selectionStart == null ? v.length : input.selectionStart;
    const head = v.slice(0, at), m = head.match(/^(\s*)(help\s+)?(\S*)$/);
    if (!m) return;   // completes the command's name (and help's argument)
    const word = m[3], hits = CON.cmds.filter((c) => c.startsWith(word));
    if (!hits.length) return;
    let pre = hits[0];
    for (const c of hits) while (!c.startsWith(pre)) pre = pre.slice(0, -1);
    const fill = hits.length === 1 ? hits[0] + ' ' : pre;
    if (fill.length > word.length) {
      input.value = m[1] + (m[2] || '') + fill + v.slice(at);
      const c = (m[1] + (m[2] || '') + fill).length;
      input.setSelectionRange(c, c);
    } else if (hits.length > 1) {
      conPrint('note', hits.join('   '));
    }
  }

  // (PROTOCOL.md 11.12) the web console's state, from GET /api/system (no request of its own): ready, a serial
  // prompt waiting for typed input, and why the last command did not run
  function conStatus(c) {
    if (!c || !c.state) return null;
    const st = c.state === 'running' ? 'a command runs' : c.state === 'serial_prompt' ? 'ready (the serial console waits for typed input)' : 'ready';
    return h('span', st, c.last_error ? h('div.dim.small', 'Last failure, ' + dur(c.last_error_ago_s) + ' ago: ' + c.last_error) : null);
  }

  function consolePage(page) {
    setTitle('Console', badge('Admin only', 'plain'));
    page.classList.add('con-page');
    const out = h('div.con-out', { role: 'log', 'aria-live': 'polite', 'aria-label': 'Console output', tabindex: '0' });
    const empty = h('div.con-empty', icon('terminal'), h('div.t', 'The gateway\'s serial console, here'),
      h('div', 'Type a command below or pick one - ', h('code', 'help'), ' lists them all.'));
    const input = h('input.con-in', { type: 'text', autocomplete: 'off', autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false',
      enterkeyhint: 'send', placeholder: 'help', 'aria-label': 'Command', maxlength: 256 });
    const run = h('button.primary.con-run', { type: 'submit', title: 'Run (Enter)' }, icon('play'), h('span', 'Run'));
    const state = h('span.con-state', { hidden: true }, h('span.spin'), 'running…');
    const ui = { out, empty, input, run, state, hist: null, at: 0, draft: '' };
    CON.ui = ui;
    const form = h('form.con-line', h('span.con-ps', 'zgw>'), input, run);
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      const v = input.value;
      if (!v.trim() || CON.busy) return;
      input.value = '';
      conRun(v).then(() => { if (window.innerWidth > 820 && ui.input.isConnected) ui.input.focus(); });
    });
    input.addEventListener('keydown', (e) => {
      if (e.key === 'ArrowUp' || e.key === 'ArrowDown') {
        if (!ui.hist) { ui.hist = conHist(); ui.at = ui.hist.length; ui.draft = input.value; }
        const n = ui.at + (e.key === 'ArrowUp' ? -1 : 1);
        if (n < 0 || n > ui.hist.length) return;
        e.preventDefault();
        ui.at = n;
        input.value = n === ui.hist.length ? ui.draft : ui.hist[n];
        const c = input.value.length;
        requestAnimationFrame(() => input.setSelectionRange(c, c));
      } else if (e.key === 'Tab' && !e.shiftKey && !e.altKey && !e.ctrlKey) {
        e.preventDefault();
        conComplete(input);
      } else if ((e.key === 'l' || e.key === 'L') && e.ctrlKey && !e.altKey && !e.metaKey) {
        e.preventDefault();
        CON.lines = [];
        conDraw();
      } else if (e.key === 'Escape' && input.value) {
        input.value = '';
        ui.hist = null;
      }
    });
    input.addEventListener('input', () => { ui.hist = null; });
    page.addEventListener('keydown', (e) => {
      if ((e.key === 'l' || e.key === 'L') && e.ctrlKey && !e.altKey && !e.metaKey && e.target !== input) { e.preventDefault(); CON.lines = []; conDraw(); }
    });
    const chips = h('div.con-chips', { role: 'group', 'aria-label': 'Quick commands' },
      CON_CHIPS.filter((c) => !/^efr32radio/.test(c) || S.modules.some((m) => m.id === 'efr32radio')).map((c) =>
        h('button.con-chip', { type: 'button', onclick: () => conRun(c) }, h('span.con-chip-ps', '›'), c)));
    const copy = h('button.small.ghost', { type: 'button', title: 'Copy the output', onclick: () => {
      if (!CON.lines.length) return toast('Nothing to copy yet', 'warn');
      copyText(conCopyText(), 'The output');
    } }, icon('copy'), h('span.hide-phone', 'Copy'));
    const clr = h('button.small.ghost', { type: 'button', title: 'Clear (Ctrl+L)', onclick: () => { CON.lines = []; conDraw(); input.focus(); } }, icon('trash'), h('span.hide-phone', 'Clear'));
    out.addEventListener('click', () => { if (!selIn(out) && window.innerWidth > 820) input.focus(); });
    add(page, h('div.card.con',
      h('div.con-head', h('div.con-dots', h('i'), h('i'), h('i')), h('div.con-title', 'zgw', h('span', ' · serial console')), state, h('div.grow'), copy, clr),
      h('div.con-screen', out, empty), chips, form,
      h('div.help.con-help', h('kbd', '↑'), h('kbd', '↓'), ' history · ', h('kbd', 'Tab'), ' completes · ', h('kbd', 'Ctrl'), '+', h('kbd', 'L'), ' clears. ',
        'One line at a time, as on the serial port; a command answers within 10 s (a longer one: its output so far). ',
        'Restarts and erasures ask for a typed confirmation; webinit and password stay on the serial console' + (S.session && S.session.board === 'rpi-zero2w' ? ' (on the Pi: its USB serial port ttyGS0, or SSH: journalctl -u zigmon-gw)' : '') + '. Commands are not logged.')));
    conDraw();
    if (window.innerWidth > 820) setTimeout(() => { if (input.isConnected) input.focus(); }, 60);
  }

  // ---- System ---------------------------------------------------------------------------------------------------
  // (Pico) the modules this board cannot run (compiled out of its image), each with why: GET /system "unavailable"
  function unavailableCard(list) {
    if (!list || !list.length) return null;
    return [section('Not on this board'), h('div.card', h('h2', icon('box'), 'Modules this board cannot run'),
      h('div.help', 'They are not in this board\'s firmware: the hardware has no part for them, or it is not ported.'),
      kv(list.map((m) => [m.name, m.why])))];
  }
  async function systemPage(page, token) {
    const s = await api('/system');
    setTitle('System');
    const name = h('input', { value: s.name, maxlength: 40 });
    const host = h('input', { value: s.hostname, maxlength: 32, autocapitalize: 'off', spellcheck: 'false' });
    const saveNames = h('button.primary', { type: 'submit' }, 'Save names');
    const names = h('form.card', h('h2', icon('chip'), 'Names'), h('label.field', h('span', 'Name shown in ZIGMon'), name),
      h('label.field', h('span', 'Hostname (mDNS)'), host, h('div.help', host.value + '.local - a-z, 0-9 and -')), foot(saveNames));
    names.addEventListener('submit', (e) => { e.preventDefault(); withBusy(saveNames, async () => { await api('/system/names', { name: name.value.trim(), hostname: host.value.trim().toLowerCase() }); toast('Saved', 'ok'); }); });

    const cur = h('input', { type: 'password', autocomplete: 'current-password' });
    const nw = h('input', { type: 'password', autocomplete: 'new-password', placeholder: '8+ characters' });
    const nw2 = h('input', { type: 'password', autocomplete: 'new-password' });
    const savePw = h('button.primary', { type: 'submit' }, 'Change password');
    const nwPair = pwPair({ a: nw, b: nw2, label: 'New password', label2: 'Repeat' });   // (1.15.3) the shared pair
    nwPair.bind(savePw);
    const pwForm = h('form.card', h('h2', icon('key'), 'Admin password'), h('label.field', h('span', 'Current password'), cur),
      nwPair.el, foot(savePw));
    pwForm.addEventListener('submit', (e) => {
      e.preventDefault();
      if (nw.value !== nw2.value) return toast('The new passwords differ', 'crit');
      withBusy(savePw, async () => { const r = await api('/system/password', { current: cur.value, new: nw.value }); S.csrf = r.csrf; cur.value = ''; nwPair.clear(); toast('Password changed; other sessions were logged out', 'ok'); });
    });

    const lvl = h('select', ['error', 'warn', 'info', 'debug'].map((l) => { const o = h('option', { value: l }, l); if (l === s.log_level) o.selected = true; return o; }));
    lvl.addEventListener('change', () => api('/system/log', { level: lvl.value }).then(() => toast('Log level: ' + lvl.value, 'ok'), fail));
    const log = h('div.log');
    // (1.5.1) the log as this browser has kept it: the gateway holds only its last lines; every new one is fetched
    // (GET /log?since=N) and kept here, in this browser only (memory and localStorage), up to LOG_KEEP lines
    const lh = logHistory(s.id);
    const logInfo = h('span.small.dim');
    const drawLine = (line) => {
      const m = line.match(/^\s*[\d.:]+[ap]? ([EWID]) /);
      return h('div' + (line.startsWith('\u2014 ') ? '.mark' : m ? '.' + m[1] : ''), line);
    };
    for (const line of lh.lines) log.appendChild(drawLine(line));
    const pullLog = async () => {
      let r;
      try { r = await api('/log?since=' + lh.next); } catch (e) { return; }
      if (token !== S.pageToken || !r || !Array.isArray(r.lines)) return;
      const add = [];
      if (lh.next && (r.next < lh.next)) add.push('\u2014 the gateway restarted \u2014');
      else if (lh.next && r.first > lh.next) add.push('\u2014 ' + (r.first - lh.next) + ' line' + (r.first - lh.next === 1 ? '' : 's') + ' gone from the gateway before this browser fetched them \u2014');
      if (lh.next && r.next < lh.next && r.first > 0) add.push('\u2014 ' + r.first + ' earlier lines gone \u2014');
      for (const l of r.lines) add.push(String(l));
      lh.next = r.next;
      if (!add.length) { logHistorySave(lh); return; }
      const atEnd = log.scrollHeight - log.scrollTop - log.clientHeight < 40;
      for (const l of add) { lh.lines.push(l); log.appendChild(drawLine(l)); }
      const drop = lh.lines.length - LOG_KEEP;
      if (drop > 0) { lh.lines.splice(0, drop); for (let i = 0; i < drop && log.firstChild; i++) log.removeChild(log.firstChild); }
      logHistorySave(lh);
      patch(logInfo, lh.lines.length + ' lines kept in this browser');
      if (atEnd) log.scrollTop = log.scrollHeight;
    };
    const logSave = h('button.small', { type: 'button', title: 'The lines this browser has kept, as a text file', onclick: () => {
      const a = h('a', { href: URL.createObjectURL(new Blob([lh.lines.join('\n') + '\n'], { type: 'text/plain' })), download: (s.hostname || 'gateway') + '-log.txt' });
      document.body.appendChild(a); a.click(); a.remove();
    } }, icon('download'), 'Save log');
    const logClear = h('button.small', { type: 'button', title: 'Forget the lines kept in this browser (the gateway keeps its own)', onclick: () => {
      lh.lines = []; logHistorySave(lh); clear(log); patch(logInfo, '0 lines kept in this browser');
    } }, 'Forget');
    patch(logInfo, lh.lines.length + ' lines kept in this browser');
    pullLog();
    const sd = s.sd_slot ? sdSection(token) : null;
    startPoll(() => { if (token === S.pageToken) { pullLog(); if (sd) sd.tick(); } }, 3000);
    const pi = !!s.host;
    const reboot = h('button', { onclick: async () => {
      if (!await confirmSheet(pi ? 'Reboot the Raspberry Pi?' : 'Reboot the gateway?', pi ? 'The whole Pi restarts: back in about 40-60 seconds.' : 'It is back in about 10 seconds. Running BLE jobs are dropped.', 'Reboot')) return;
      // (1.16.1) waits for the gateway and reloads by itself (it tried once after a fixed 12 s / 50 s: too early, and the
      // page stayed as it was until F5)
      withBusy(reboot, async () => { await api('/system/reboot', {}); awaitReboot(pi ? 'The whole Pi restarts.' : 'The gateway restarts.', 'System', location.hash || '#/system'); });
    } }, icon('power'), 'Reboot');
    // (Pi) only the gateway's service, or a safe power-off (pulling the power can harm the SD card)
    const svc = pi ? h('button', { onclick: () => withBusy(svc, async () => { await api('/system/restart-service', {}); toast('Restarting the service...', 'ok'); setTimeout(boot, 4000); }) }, icon('refresh'), 'Restart the gateway service') : null;
    const off = pi && s.host.can_reboot ? h('button.danger', { onclick: async () => {
      if (!await confirmSheet('Shut the Raspberry Pi down?', 'It powers off safely; unplug it once the green LED stays dark. It starts again only when the power comes back.', 'Shut down')) return;
      withBusy(off, async () => { await api('/system/shutdown', {}); toast('Shutting down: unplug it once the green LED stays dark', 'ok'); });
    } }, icon('power'), 'Shut down') : null;
    const reset = h('button.danger', { onclick: () => factoryReset() }, icon('trash'), 'Factory reset');
    const ident = s.identify ? identToggle(s.identify_left || 0) : null;   // (1.7.3) on until pressed again

    const sysBat = s.board && (s.board.id || s.board.key) === 'm5stack-core2' ? h('div.card.c2-batcard', { 'data-card': 'battery' }) : null;
    if (sysBat) {
      const bctx = { c2Bat: sysBat };
      core2Battery(bctx);
      const tick = setInterval(() => { if (token !== S.pageToken) { clearInterval(tick); return; } if (!document.hidden) core2Battery(bctx); }, 10000);
    }
    add(page, [h('div.grid.g3',
      h('div.card', h('h2', icon('chip'), 'Gateway', h('span.right', badge('v' + s.fw, 'plain'))), kv(s.host
        ? piRows(s.host).concat([['Kernel', s.host.kernel], ['Up', dur(s.uptime) + (s.host.uptime ? ' (the Pi ' + dur(s.host.uptime) + ')' : '')],
          ['Last reset', s.last_reset || ''], ['Clock', s.time_set ? fmtDT(s.now) : 'not set'], ['ID', h('span.mono', s.id)], ['Console', conStatus(s.console)]])
        : [['Model', s.model.toUpperCase() + ' rev ' + s.revision + ', ' + s.cores + ' core' + (s.cores > 1 ? 's' : '')],
        ['Flash', bytes(s.flash)], ['PSRAM', s.psram ? bytes(s.psram) : 'none'], ['Free heap', bytes(s.heap) + ' (min ' + bytes(s.heap_min) + ')'],
        ['Up', dur(s.uptime)], ['Last reset', s.last_reset || ''], ['Clock', s.time_set ? fmtDT(s.now) : 'not set'], [s.model === 'rp2350' ? 'SDK' : 'ESP-IDF', s.sdk], ['ID', h('span.mono', s.id)],
        ['Console', conStatus(s.console)]]),
        h('div.card-foot', h('a', { href: '#/firmware' }, 'Firmware and updates \u203a'))),
      s.host ? piMemCard(s.host) : memCard(s.mem || {}),
      radioMemSlot(),   // (1.10.4) the second radio, next to the gateway's own memory
      h('div.card', h('h2', icon('shield'), 'Certificate'), h('div.fp', fpLines(s.fingerprint_pretty)),
        h('div.help', { style: 'margin-top:12px' }, 'SHA-256 of the HTTPS certificate this gateway made for itself. Browsers and ZIGMon show the same when they ask; the CLI command ', h('code', 'fingerprint'), ' too.'),
        h('div.gap'), kv([['Address', h('span.mono', 'https://' + s.hostname + '.local/')]]))),
      // (1.16.3) the Core2's battery and power chip, here with the gateway's own state (was on the Screen page)
      sysBat ? h('div', { style: 'margin-top:16px' }, sysBat) : null,
      s.host ? piStorageCard(s.host, s.storage) : s.storage ? storageCard(s.storage, s) : null,
      sd ? sd.el : null,   // (sdcard 1.1.0) the Core2's microSD card: the card, Format, the file manager
      s.host ? null : coredumpCard(s.coredump),
      bootCard(s.boot),
      s.board ? [section('Board'), s.host ? piBoardCard(s.host) : boardCard(s.board)] : null,
      unavailableCard(s.unavailable),
      section('Settings'), h('div.grid.g2', names, pwForm),
      h('div#recovery13'),
      section('Log', h('span.row', logInfo, logSave, logClear, lvl)), log,
      section('Power and reset'), h('div.card.danger-zone',
        h('div.zone', h('div', h('div.t', pi ? 'Power' : 'Restart'), h('div.help', pi
          ? 'Reboot restarts the whole Raspberry Pi (back in 40-60 s); Restart the gateway service only this program (back in a few seconds); Shut down powers it off safely, then it can be unplugged.' + (ident ? ' Identify blinks the green ACT LED.' : '')
          : 'Reboot: back in about 10 seconds; running BLE jobs are dropped.' + (ident ? ' Identify blinks the status LED for 10 s, to find this board.' : ''))),
          h('div.row', ident, svc, reboot, off)),
        h('div.zone', h('div', h('div.t', { style: 'color:#ff8a83' }, 'Factory reset'), h('div.help', s.host ? 'Erases the gateway\'s password, its ZIGMon pairing, every module\'s settings (locks and keys) and its certificate. Raspberry Pi OS, its users and its Wi-Fi stay (the Wi-Fi can go too: asked on the next step). Cannot be undone.'
          : 'Erases Wi-Fi, the password, the ZIGMon pairing, every module\'s settings (locks and keys) and the certificate. Cannot be undone.')),
          h('div.row', reset)))]);
    setTimeout(() => { if (!log.scrollTop) log.scrollTop = log.scrollHeight; }, 0);   // (a redraw keeps where the user scrolled to: clear)
    const rec = page.querySelector('#recovery13');   // (1.3) the backup, restarts and recovery
    if (rec) await systemExtras13(rec, s);
  }
  // (1.6.4) Silent mode: the board's LEDs dark - always or between two times of the day - and what stays lit.
  function silentCard(s0) {
    let s = Object.assign({ mode: 'off', from: '22:00', to: '07:00', leds: {} }, s0 || {});
    const leds = s.leds || {};
    const state = h('div.sl-state');
    const from = h('input', { type: 'time', value: s.from, 'aria-label': 'Silent from' });
    const to = h('input', { type: 'time', value: s.to, 'aria-label': 'Silent until' });
    const times = h('div.sl-times', fld('From', from), h('span.sl-arrow', '\u2192'), fld('Until', to));
    const keeps = [['keep_status', 'Status LEDs', 'The status LED and the second LED (on the SLZB: LED1), as set below.', true, 'status LEDs'],
      ['keep_link', 'Link LED', 'The LED that shows the Ethernet link (on the SLZB: LED2).', leds.link, 'link LED'],
      ['keep_rj45', 'Ethernet jack LEDs', 'The RJ45 jack\'s link and activity LEDs.', leds.rj45, 'Ethernet jack LEDs'],
      ['keep_brief', 'LED tests', 'They show for their few seconds when you start them. Identify and the button\'s countdown always show.', true, '']]
      .filter((k) => k[3]).map(([k, l, help, , say]) => ({ k, box: h('input', { type: 'checkbox', checked: !!s[k] }), l, help, say }));
    const keepBox = h('div.sl-keep', h('div.sub-h', 'Stays lit while silent'), keeps.map((k) => switchFld(k.box, k.l, k.help)));
    const draw = () => {
      const mode = seg.value;
      times.hidden = mode !== 'window';
      keepBox.classList.toggle('sl-dim', mode === 'off');
      clear(state);
      const lit = keeps.filter((k) => k.box.checked && k.say).map((k) => k.say);
      const what = lit.length ? 'dark except the ' + lit.join(' and ') : 'every LED dark';
      let dot = 'plain', line;
      if (mode === 'off') line = 'Off: the LEDs as their own settings say';
      else if (mode === 'always') { dot = 'info'; line = 'Silent all the time: ' + what; }
      else if (!s.clock_set) { dot = 'warn'; line = 'Waiting for the clock: until it is set the LEDs stay as set'; }
      else { dot = s.active ? 'info' : 'plain'; line = (s.active ? 'Silent now, until ' + to.value : 'Lit now; silent from ' + from.value + ' to ' + to.value) + ': ' + what; }
      if (mode !== s.mode || (mode === 'window' && (from.value !== s.from || to.value !== s.to))) line += ' (not saved)';
      add(state, [h('span.dot.' + dot), h('span', line)]);
    };
    const seg = segmented([['off', 'Off'], ['always', 'Always'], ['window', 'Scheduled']], s.mode, draw);
    for (const el of [from, to]) el.addEventListener('input', draw);
    for (const k of keeps) k.box.addEventListener('change', draw);
    const save = h('button.primary', { type: 'button' }, 'Save');
    save.addEventListener('click', () => withBusy(save, async () => {
      const body = { mode: seg.value };
      if (seg.value === 'window') {
        if (!/^\d\d:\d\d$/.test(from.value) || !/^\d\d:\d\d$/.test(to.value)) throw new Error('Set both times');
        body.from = from.value; body.to = to.value;
      }
      for (const k of keeps) body[k.k] = k.box.checked;
      const r = await api('/system/silent', body);
      s = Object.assign(s, r);
      draw();
      toast(r.mode === 'off' ? 'Silent mode off' : r.active ? 'Silent: the LEDs are dark now' : 'Saved: silent from ' + r.from, 'ok');
      if (s0 && s0.onSaved) s0.onSaved(r);
    }));
    // (1.7.2) Each of the board's LEDs: lit while its pin is LOW or HIGH. SMLIGHT's own sources disagree for the
    // SLZB-06Mg26U, and a wrong one is exactly "lit while silent": one click turns it, at once, no restart.
    function polBox() {
      const pol = leds.polarity || [];
      if (!pol.length) return null;
      const rows = pol.map((p) => {
        const sub = h('span.mono', '');
        const say = () => { sub.textContent = 'GPIO ' + p.pin + (p.lit_at === p.guess ? ' · as the board is known' : ' · set here'); };
        say();
        const sg = segmented([['low', 'LOW'], ['high', 'HIGH']], p.lit_at, async (v) => {
          try {
            const r = await api('/system/silent', { led: p.key, lit_at: v });
            const now = ((r.leds || {}).polarity || []).find((x) => x.key === p.key);
            p.lit_at = now ? now.lit_at : v;
            say();
            toast(p.name + ': lit at ' + p.lit_at.toUpperCase(), 'ok');
          } catch (e) {
            for (const x of sg.el.children) x.classList.toggle('on', x.textContent.toLowerCase() === p.lit_at);
            toast(e.message, 'crit');
          }
        });
        sg.el.classList.add('sl-pol-seg');
        sg.el.dataset.led = p.key;
        return h('div.sl-pol-row', h('div.sl-pol-n', h('b', p.name), sub),
          h('div.sl-pol-l', h('span', 'Lit at'), sg.el));
      });
      return h('div.sl-pol', h('div.sub-h', 'Still lit while silent?'),
        h('div.help', 'Switch that LED to the other level - it goes dark at once. (SMLIGHT\'s own sources disagree which level lights them.)'),
        rows);
    }
    draw();
    return h('div.card.sl-card', h('h2', icon('moon'), 'Silent mode', h('span.right', s.active ? badge('silent now', 'info') : null)),
      h('div.help', { style: 'margin-bottom:12px' }, 'Darkens the gateway\'s LEDs, whatever their own settings below say - for a bedroom or a dark cabinet.'),
      seg.el, state, times, keepBox,
      // (1.7.0) LEDs wired to the supply or a charger (the Waveshare ESP32-C5-WIFI6-KIT's red ones): said, not hidden
      leds.fixed ? h('div.sl-fixed', icon('info'), h('span', 'Also on this board: ' + leds.fixed + ' - wired to the power, no setting can darken them.')) : null,
      polBox(),
      h('div.card-foot', save));
  }
  // (1.6.4) The Ethernet jack's LEDs (a board that can switch them: the SLZB-06Mg26U): on or off; silent mode above
  // may darken them for a while too.
  function rj45Card(sl) {
    const tog = h('input.toggle', { type: 'checkbox', checked: sl.rj45_on !== false, 'aria-label': 'Ethernet jack LEDs on or off' });
    const dot = h('span.led-dot', { style: 'width:18px;height:18px' });
    const sub = h('div.ent-sub');
    const draw = () => {
      const lit = tog.checked && !(sl.active && !sl.keep_rj45);
      dot.classList.toggle('lit', lit);
      dot.style.background = lit ? '#ffb340' : '';
      dot.style.setProperty('--glow', lit ? '#ffb340aa' : '');
      patch(sub, !tog.checked ? 'Off' : sl.active && !sl.keep_rj45 ? 'On, dark now: silent mode' : 'On: link and activity');
    };
    tog.addEventListener('change', () => withBusy(tog, async () => {
      try { await api('/system/board', { rj45_leds: tog.checked }); sl.rj45_on = tog.checked; toast('Ethernet jack LEDs ' + (tog.checked ? 'on' : 'off'), 'ok'); }
      catch (e) { tog.checked = !tog.checked; throw e; }
      draw();
    }));
    draw();
    const el = h('div.card.ent.jack-led', { style: 'align-self:start' },
      h('div.ent-head', h('div.ent-icon', dot), h('div', { style: 'min-width:0' }, h('div.ent-name', 'Ethernet jack LEDs'), sub), h('div.spacer'), tog),
      h('div.help', { style: 'margin:0' }, 'The RJ45 jack\'s green and amber LEDs: the cable\'s link and its traffic. The W5500 drives them; the gateway can only switch them on or off together.'));
    el._draw = draw;
    return el;
  }
  // (Ethernet) The board profile: what it has, its pins (and where they come from), its hardware settings.
  function boardCard(b) {
    const st = b.settings || {};
    const radio = h('select', [['reset', 'Held in reset (quiet)'], ['run', 'Released (runs its own image)']].map(([v, l]) => { const o = h('option', { value: v }, l); if (v === st.radio) o.selected = true; return o; }));
    const pinIn = (v) => h('input', { type: 'number', min: -1, max: 48, value: v === undefined ? -1 : v, inputmode: 'numeric', style: 'min-width:0' });
    const link = pinIn(st.link_led);
    const keys = [['eth_sck', 'SCK'], ['eth_miso', 'MISO'], ['eth_mosi', 'MOSI'], ['eth_cs', 'CS'], ['eth_int', 'INT'], ['eth_rst', 'RST']];
    const pins = {};
    for (const [k] of keys) pins[k] = pinIn(st[k]);
    const save = h('button.primary', { type: 'button' }, 'Save board settings');
    save.addEventListener('click', () => withBusy(save, async () => {
      const body = { radio: radio.value, link_led: Number(link.value) };
      for (const [k] of keys) body[k] = Number(pins[k].value);
      const r = await api('/system/board', body);
      toast(r.board && r.board.restart_needed ? 'Saved: the W5500 pins take effect after a reboot' : 'Saved', 'ok');
      render();
    }));
    const hasRadio = (b.pins || []).some((p) => p[0] === 'radio RESET');
    const list = h('div.bp-list', (b.pins || []).map(([role, pin, note]) => h('div.bp-row', h('span.mono.bp-no', pin < 0 ? '-' : 'GPIO ' + pin), h('span', role, note ? h('span.dim.small.bp-note', note) : null))));
    const c = h('div.card.board-card', h('h2', icon('chip'), b.name, h('span.right', badge(b.id, b.id === 'generic' ? 'plain' : 'info'))),
      b.restart_needed ? banner('info', 'info', 'The W5500 pins saved take effect after a reboot.') : null,
      h('div.board-split', h('div', kv([['Profile', h('span.mono', b.id)], ['Ethernet', b.ethernet ? 'W5500 on the board' : 'none on the board (one can be wired)'],
        ['GPIO header', b.gpio_header ? 'yes' : 'none: IR, 433 MHz and nRF24 need wires soldered to pads'],
        ['PSRAM', b.psram_expected ? Math.round(b.psram_expected / 1048576) + ' MB ' + b.psram_mode : 'as the module has'],
        ['Console', b.console === 'usb' ? 'USB-C (native USB, 115200)' : 'the UART USB port (115200)']]),
      (b.pins || []).length ? [h('div.sub', 'Pins'), list] : null,
      b.source ? h('div.help', { style: 'margin-top:8px' }, 'Pin map: ' + b.source + '. Unsure of one? Fix it on the right without a rebuild.') : null),
      h('div', h('div.sub.first', 'Settings'),
      hasRadio ? (b.id === 'slzb-06u'
        // (1.9.0) the SLZB-06U's CC2652P belongs to the Zigbee radio module while that is on: this only says what it does while the module is off
        ? fld('Radio chip (CC2652P), while Zigbee radio is off', radio, 'While the Zigbee radio module is on, it runs the chip and this is not used. While it is off: held in reset the chip stays quiet; released, it runs whatever image it has (a router keeps routing, with nothing bridged).')
        : fld('Radio chip (EFR32), while ZIGMon radio is off', radio, 'While the ZIGMon radio module is on, it runs the chip and this is not used. While it is off: held in reset the chip stays quiet and draws least; released, it runs whatever image it has.')) : null,
      h('div.inline.stack-narrow', fld('Link LED (GPIO)', link, 'Its pin; -1 = none. What it shows, the Ethernet jack\'s LEDs and silent mode: the LEDs page.')),
      h('div.field', h('span.lbl', 'W5500 pins (from the next start; -1 = none)'), h('div.bp-grid', keys.map(([k, l]) => fld(l, pins[k])))))),
      h('div.card-foot', save));
    return c;
  }
  // (1.10.4) The second radio (EFR32MG26 or CC2652P) on the System page: its chip, what runs on it and, from ZIGMon radio
  // 1.1.5, its memory (the program in the flash, the RAM it keeps, its stack's high-water mark). Filled once the radio's
  // status is in; nothing on a board without the radio module.
  const RADIO_CHIPS = {efr32mg26: {name: 'EFR32MG26', flashKb: 3200, ramKb: 512}, cc2652p: {name: 'CC2652P', flashKb: 352, ramKb: 80}};
  function radioMemSlot() {
    const slot = h('div');
    slot.hidden = true;   // (a board without the radio: no empty cell in the grid)
    // (1.10.5) asked only where the radio module is (a board without one answered 404 to each, errors in the page)
    if (!(S.modules || []).some((m) => m && m.id === 'efr32radio')) return slot;
    (async () => {
      const [st, md] = await Promise.all([api('/m/efr32radio/x/status').catch(() => null), api('/m/efr32radio/x/mode').catch(() => null)]);
      if (!st) return;   // (the page may still be built off-screen: the slot is filled wherever it is)
      const rt = md && md.mode === 'zigbee_router' ? await api('/m/efr32radio/x/router').catch(() => null) : null;
      add(slot, radioMemCard(st, md || {}, rt || {}));
      slot.hidden = false;
    })();
    return slot;
  }
  function radioMemCard(st, md, rt) {
    const KB = (n) => (n >= 10240 ? Math.round(n / 1024) : Math.round(n / 102.4) / 10) + ' KB';
    const chipId = String((typeof st.chip === 'string' && st.chip) || (typeof md.chip === 'string' && md.chip) || '').toLowerCase();
    const chip = RADIO_CHIPS[chipId] || {name: chipId ? chipId.toUpperCase() : 'Second', flashKb: 0, ramKb: 0};
    const info = st.info || {};
    const zm = info.memory || null;        // ZIGMon radio 1.1.5: the whole RAM it keeps, its stack
    const rm = rt.memory || null;          // (1.10.4) ZIGMon's Z-Stack router build: TI-RTOS's heap and its task's stack
    const flashKb = info.flash_kb || (rm && rm.flash_kb) || chip.flashKb;
    const ramKb = (zm && zm.ram_kb) || (rm && rm.ram_kb) || chip.ramKb;
    const image = (zm && zm.image_bytes) || md.image_bytes || 0;
    const runs = md.firmware_label || st.firmware_label || '';
    const zigmon = st.firmware === 'zigmon' || !!info.version;
    const meter = (used, total, warnAt) => {
      const pct = total ? Math.max(2, Math.min(100, Math.round(used / total * 100))) : 0;
      return h('div.mem-bar' + (total && used / total > warnAt ? '.low' : ''), h('i', { style: 'width:' + pct + '%' }));
    };
    const row = (label, used, total, warnAt) => [h('div.mem-row', h('span', label), h('b', KB(used) + ' of ' + KB(total))), meter(used, total, warnAt)];
    let low = false;
    const c = h('div.card');
    const parts = [];
    if (image) parts.push(row('Flash: the program', image, flashKb * 1024, 0.95));
    if (zm) {
      const stackUsed = Math.max(0, zm.stack_size - zm.stack_free);
      low = zm.stack_size && stackUsed / zm.stack_size > 0.75;
      parts.push(row('RAM kept by the program', zm.ram_used, ramKb * 1024, 0.9), row('Stack, deepest use', stackUsed, zm.stack_size, 0.75));
    } else if (rm) {
      const heapUsed = Math.max(0, rm.heap_total - rm.heap_free);
      low = (rm.heap_total && rm.heap_free / rm.heap_total < 0.1) || (rm.stack_size && rm.stack_used / rm.stack_size > 0.75);
      parts.push(row('Heap in use', heapUsed, rm.heap_total, 0.9), row('Stack, deepest use', rm.stack_used, rm.stack_size, 0.75));
    }
    add(c, h('h2', icon('radio'), chip.name + ' radio', h('span.right', badge(!runs ? 'Not running' : low ? 'Low' : 'OK', !runs ? 'plain' : low ? 'warn' : 'ok'))));
    add(c, parts);
    add(c, h('div', { style: 'height:4px' }));
    const kvs = [['Runs', runs || 'nothing answers'], ['Chip', chip.name + (flashKb ? ' \u00b7 ' + flashKb + ' KB flash' : '') + (ramKb ? ' \u00b7 ' + ramKb + ' KB RAM' : '')]];
    if (zm) kvs.push(['Free RAM', KB(Math.max(0, ramKb * 1024 - zm.ram_used))], ['Stack never touched', KB(zm.stack_free)]);
    if (rm) kvs.push(['Heap free', KB(rm.heap_free) + (rm.heap_largest ? ' (largest block ' + KB(rm.heap_largest) + ')' : '')]);
    if (zigmon && info.uptime != null) kvs.push(['Up', dur(info.uptime)]);
    add(c, kv(kvs));
    if (!zm && !rm) add(c, h('div.help', { style: 'margin-top:10px' }, zigmon ? 'This ZIGMon radio is older than 1.1.5: it does not report its memory yet (an update on the radio page brings it).'
      : 'The image running on it does not report its memory: ZIGMon radio (1.1.5) and ZIGMon\'s Z-Stack router builds do.'));
    add(c, h('div.card-foot', h('a', { href: '#/m/efr32radio' }, 'The radio page \u203a')));
    return c;
  }
  // (1.0.2) Where the RAM goes: TLS sessions need internal RAM unless mbedTLS uses PSRAM.
  // (Pi) the Raspberry Pi build: what the Pi is and has (s.host), instead of the ESP's chip, flash, heap and PSRAM
  const MB = (n) => Math.round((n || 0) / 1048576) + ' MB';
  function piRows(x) {
    return [['Model', x.model + (x.arch ? ' (' + x.arch + ')' : '')], ['OS', x.os || ''],
      ['RAM', MB(x.ram_avail) + ' free of ' + MB(x.ram_total)], ['CPU', x.temp_c !== undefined ? x.temp_c + ' °C' : ''],
      ['SD card', x.disk_total ? MB(x.disk_total - x.disk_free) + ' used of ' + MB(x.disk_total) : '']];
  }
  // (Pi) the Pi's memory in the ESP card's look: rows with a value, a bar under each
  function piMemCard(x) {
    const row = (label, value, pct, low) => [h('div.mem-row', h('span', label), h('b', value)),
      h('div.mem-bar' + (low ? '.low' : ''), h('i', { style: 'width:' + Math.max(2, Math.min(100, Math.round(pct))) + '%' }))];
    const used = (x.ram_total || 0) - (x.ram_avail || 0);
    const lowRam = x.ram_total && x.ram_avail < 48 * 1048576;
    const t = x.temp_c;
    const c = h('div.card', h('h2', icon('gauge'), 'Memory', h('span.right', badge(lowRam ? 'Low' : 'OK', lowRam ? 'warn' : 'ok'))));
    if (lowRam) add(c, banner('warn', 'alert', 'Under 48 MB of RAM available.'));
    add(c, [
      row('RAM available', MB(x.ram_avail) + ' of ' + MB(x.ram_total) + ' (' + MB(used) + ' used)', x.ram_total ? x.ram_avail / x.ram_total * 100 : 0, lowRam),
      x.swap_total ? row('Swap used', MB(x.swap_total - x.swap_free) + ' of ' + MB(x.swap_total), (x.swap_total - x.swap_free) / x.swap_total * 100, x.swap_free < x.swap_total / 5) : null,
      row('The gateway', MB(x.rss) + ' (at most ' + MB(x.rss_peak) + ')', x.ram_total ? x.rss / x.ram_total * 100 : 0, false),
      x.disk_total ? row('SD card free', MB(x.disk_free) + ' of ' + MB(x.disk_total), x.disk_free / x.disk_total * 100, x.disk_free < 256 * 1048576) : null,
      t !== undefined ? row('CPU temperature', t + ' \u00b0C', t / 85 * 100, t >= 70) : null,
      h('div', { style: 'height:4px' }),
      kv([['Threads', String(x.threads || 0)], ['Load (1, 5, 15 min)', x.load ? x.load.map((v) => v.toFixed(2)).join(' \u00b7 ') : ''],
        ['The Pi up', x.uptime ? dur(x.uptime) : ''], ['Time zone', x.timezone || '']])]);
    return c;
  }
  // (Pi) the SD card in the ESP Storage card's look: the map (bootfs, rootfs used and free), its legend, then boxes:
  // the partitions, the gateway's app slots (as the ESP's APP SLOTS), its data
  function piStorageCard(x, st) {
    const sz = (n) => n >= 1073741824 ? +(n / 1073741824).toFixed(1) + ' GB' : n >= 1048576 ? +(n / 1048576).toFixed(n % 1048576 ? 1 : 0) + ' MB' : +(n / 1024).toFixed(0) + ' KB';
    const bootUsed = (x.boot_total || 0) - (x.boot_free || 0), rootUsed = (x.disk_total || 0) - (x.disk_free || 0);
    const total = (x.boot_total || 0) + (x.disk_total || 0);
    const segs = [
      { label: 'bootfs', size: x.boot_total || 0, cls: 'k-boot', title: 'The boot partition (FAT): config.txt, the kernel' },
      { label: 'rootfs', size: rootUsed, cls: 'k-app', title: 'Raspberry Pi OS and the gateway: used' },
      { label: 'free', size: x.disk_free || 0, cls: 'k-gap', title: 'Free on the rootfs partition' }].filter((g) => g.size > 0);
    const map = h('div.st-map', { role: 'img', 'aria-label': 'SD card map' }, segs.map((g) =>
      h('i.' + g.cls, { style: 'flex-grow:' + g.size, title: g.title + ': ' + sz(g.size) }, total && g.size / total > 0.07 ? h('span', g.label) : null)));
    const legend = h('div.st-legend', segs.map((g) => h('span', h('i.' + g.cls), h('b', g.label), ' ' + sz(g.size))));
    const bar = (used, tot) => h('div.mem-bar.st-bar' + (tot && used / tot > 0.9 ? '.low' : ''), h('i', { style: 'width:' + (tot ? Math.max(2, Math.round(used / tot * 100)) : 0) + '%' }));
    const sdBox = h('div.st-box', h('div.sub-h', icon('disk'), 'SD card'),
      x.boot_total ? [h('div.mem-row', h('span', 'bootfs (' + (x.boot_dir || '/boot/firmware') + ')'), h('b', sz(bootUsed) + ' of ' + sz(x.boot_total))), bar(bootUsed, x.boot_total)] : null,
      x.disk_total ? [h('div.mem-row', h('span', 'rootfs (/)'), h('b', sz(rootUsed) + ' of ' + sz(x.disk_total))), bar(rootUsed, x.disk_total)] : null);
    const STATE = { valid: ['Valid', 'ok'], pending_verify: ['On trial', 'warn'], invalid: ['Invalid', 'crit'], new: ['New', 'info'], empty: ['Empty', 'plain'] };
    const apps = ((st && st.partitions) || []).filter((p) => p.kind === 'app');
    const appRow = (p) => {
      const stt = STATE[p.state] || [p.state || '?', 'plain'];
      return h('div.st-app' + (p.running ? '.run' : ''),
        h('div.st-app-h', h('b', p.label), h('span.dim.mono', p.label === 'app1' ? 'fw/app1' : 'installed or fw/app0'),
          h('span.st-tags', p.running ? badge('Running', 'info') : null, p.boot && !p.running ? badge('Boots next', 'warn') : null,
            p.next ? badge('Next update', 'plain') : null, badge(stt[0], stt[1]))),
        h('div.mem-row', h('span', p.image ? (p.version ? 'v' + p.version : 'Unknown version') : 'No program yet'), h('b', p.image ? sz(p.image) : '')));
    };
    const appsBox = h('div.st-box', h('div.sub-h', icon('upload'), 'App slots'), apps.length ? apps.map(appRow) : h('div.help', 'No slots.'),
      h('div.help', 'An update goes into the other slot and starts on trial; the previous version stays for a rollback (Firmware page).'));
    const n = st && st.nvs;
    const dataBox2 = h('div.st-box', h('div.sub-h', icon('key'), 'Gateway data'),
      kv([['Folder', h('span.mono', x.data_dir || '/var/lib/zigmon-gw')], ['Size', sz(x.data_size || 0)],
        n ? ['Settings', n.used + ' entries in ' + n.namespaces + ' namespaces'] : null].filter(Boolean)),
      h('div.help', { style: 'margin-top:10px' }, 'A copy of the settings: Settings backup under Recovery below (the TLS key is never in it).'));
    return h('div.card.st-card', h('h2', icon('disk'), 'Storage', h('span.right', badge(sz(total) + ' SD card', 'plain'))),
      map, legend, h('div.grid.g3.st-grid', sdBox, appsBox, dataBox2));
  }
  // (Pi) the 40-pin header: which GPIO is where, and which a module (or the Pirate Audio HAT) holds
  const PI_HEADER = ['3V3', '5V', 2, '5V', 3, 'GND', 4, 14, 'GND', 15, 17, 18, 27, 'GND', 22, 23, '3V3', 24, 10, 'GND', 9, 25, 11, 8, 'GND', 7, 0, 1, 5, 'GND', 6, 12, 13, 'GND', 19, 16, 26, 20, 'GND', 21];
  function piBoardCard(x) {
    const held = {};
    for (const c of x.pins || []) held[c.gpio] = c;
    const cell = (i) => {
      const v = PI_HEADER[i], gp = typeof v === 'number';
      const c = gp ? held[v] : null;
      return h('div.ph-pin' + (gp ? '' : '.pw') + (c ? '.held' : ''), { title: c ? (c.owner + ': ' + c.role) : gp ? 'free' : v },
        h('span.ph-no', String(i + 1)), h('b', gp ? 'GPIO ' + v : v), c ? h('span.ph-use', c.role || c.owner) : null);
    };
    const rows = [];
    for (let i = 0; i < 40; i += 2) rows.push(h('div.ph-row', cell(i), cell(i + 1)));
    return h('div.card.board-card', h('h2', icon('chip'), x.model || 'Raspberry Pi', h('span.right', badge('rpi-zero2w', 'info'))),
      h('div.board-split',
        h('div', kv([['RAM', MB(x.ram_total)], ['Console', 'USB serial ttyGS0 (the Pi\'s USB data port) or SSH'],
          ['Wi-Fi', 'Raspberry Pi OS (NetworkManager)'], ['OS', x.os || ''], ['Kernel', x.kernel || '']]),
          h('div.help', { style: 'margin-top:8px' }, 'Pins held by a module are marked; the Pirate Audio HAT holds its display, buttons and DAC pins while it is on.')),
        h('div', h('div.sub.first', '40-pin header'), h('div.ph-grid', rows))));
  }
  function memCard(m) {
    const KB = (n) => Math.round((n || 0) / 1024) + ' KB';
    const meter = (free, total, warnAt) => {
      const pct = total ? Math.max(2, Math.min(100, Math.round(free / total * 100))) : 0;
      return h('div.mem-bar' + (free < warnAt ? '.low' : ''), h('i', { style: 'width:' + pct + '%' }));
    };
    const low = !!m.warning;
    const c = h('div.card', h('h2', icon('gauge'), 'Memory', h('span.right', badge(low ? 'Low' : 'OK', low ? 'warn' : 'ok'))));
    if (low) add(c, banner('warn', 'alert', m.warning));
    add(c, [
      h('div.mem-row', h('span', 'Internal RAM free'), h('b', KB(m.int_free) + (m.int_total ? ' of ' + KB(m.int_total) : ''))),
      meter(m.int_free, m.int_total, 40960),
      m.psram_total ? [h('div.mem-row', h('span', 'PSRAM free'), h('b', KB(m.psram_free) + ' of ' + KB(m.psram_total))), meter(m.psram_free, m.psram_total, Math.min(262144, m.psram_total / 8))] : null,
      // (Ethernet) the board says how much it has: missing PSRAM is a build setting (Tools > PSRAM)
      m.psram_expected && m.psram_total + 524288 < m.psram_expected ? banner('warn', 'alert', 'The board has ' + Math.round(m.psram_expected / 1048576) + ' MB of PSRAM, but ' + (m.psram_total ? KB(m.psram_total) : 'none') + ' is in use: build with Tools \u203a PSRAM \u203a QSPI PSRAM.') : null,
      h('div', { style: 'height:4px' }),
      kv([['Largest internal block', KB(m.int_largest)], ['Internal, lowest since boot', KB(m.int_min)], ['All heaps, lowest since boot', KB(m.heap_min)],
        // (1.3.0, RAM) the lowest sample (every 5 s) and when, failed allocations, a slow decline, what malloc() puts in PSRAM
        m.lowest ? ['Lowest sampled', KB(m.lowest.free) + ' free (' + dur(m.lowest.free_at) + ' after boot), largest block ' + KB(m.lowest.largest)] : null,
        m.declining ? ['Trend', h('b', 'falling ~' + KB(m.decline_per_hour) + ' an hour for 6 hours')] : null,
        m.failed && m.failed.count ? ['Failed allocations', m.failed.count + ' (the last: ' + m.failed.size + ' B in ' + m.failed.task + ')'] : null,
        ['TLS (mbedTLS) memory', m.tls_alloc], m.malloc_psram_above ? ['Other allocations', 'above ' + m.malloc_psram_above + ' B in PSRAM'] : null,
        ['Network worker', m.worker]].filter(Boolean)),
      (m.tasks || []).length ? h('div.help', { style: 'margin-top:12px' }, 'Stack never used so far: ' + m.tasks.map((t) => t.name + ' ' + KB(t.free)).join(', ')) : null]);
    return c;
  }
  // (1.1.1) The flash and its partitions: a map of the whole chip, the app slots, NVS, the rest.
  // ---- (sdcard 1.1.0) the microSD card on the System page: the card, its partitions and how full it is, Format with its
  // progress (the gateway counts f_mkfs's writes), and the file manager - any folder: breadcrumbs, the shared filter,
  // sort, upload in 16 KB pieces (dropped files too; a broken upload goes on from where the card has it), download
  // streamed (core_download.h), rename / move, delete (a folder with everything in it when asked), new folder. The
  // Audio page's microSD card opens it here (S.sdGo: the folder to open).
  const SD_PIECE = 16384;
  const SD_QS = (rows) => ({ rows,
    text: (f) => f.name,
    fields: [
      { k: 'name', label: 'Name', ex: 'doorbell.wav, rec-2026', get: (f) => f.name },
      { k: 'kind', label: 'Kind', also: ['type'], ex: 'folder, wav, mp3, bin', get: (f) => sdKind(f) },
      { k: 'size', label: 'Size', ex: '86 KB, 3.0 MB', get: (f) => f.dir ? '' : bytes(f.size), suggest: false },
      { k: 'date', label: 'Date', ex: '2026-12-30', get: (f) => sdDate(f.mtime), suggest: false }] });
  function sdKind(f) { if (f.dir) return 'folder'; const m = /\.([A-Za-z0-9]{1,8})$/.exec(f.name); return m ? m[1].toLowerCase() : 'file'; }
  function sdDate(t) { return t && t > 315532800 ? fmtDT(t) : ''; }
  const sdJoin = (dir, name) => (dir === '/' ? '' : dir) + '/' + name;
  const sdParent = (p) => p.lastIndexOf('/') > 0 ? p.slice(0, p.lastIndexOf('/')) : '/';
  // a name the card takes (as the gateway checks it: sdlogic::fmName)
  function sdNameOk(n) {
    if (!n || n === '.' || n === '..' || /[\\/:*?"<>|\x00-\x1f\x7f]/.test(n) || /[ .]$/.test(n)) return false;
    return new TextEncoder().encode(n).length < 100;
  }
  const SD_NAME_HELP = 'Up to 99 bytes; not \\ / : * ? " < > |, not ending with a space or a dot.';
  function sdSize(n) { return n >= 1073741824 ? (n / 1073741824).toFixed(n >= 10737418240 ? 1 : 2) + ' GB' : bytes(n); }
  function sdIcon(f) {
    if (f.dir) return 'folder';
    const k = sdKind(f);
    return /^(wav|wave|mp3|ogg|flac|m4a)$/.test(k) ? 'speaker' : /^(bin|pic)$/.test(k) ? 'chip' : /^(json|txt|log|csv|cfg|ini)$/.test(k) ? 'edit' : 'file';
  }
  function sdSection(token) {
    const st = { path: S.sdGo || '/', entries: [], sort: 'name', desc: false, info: null, more: false, loading: false, fmtWas: false, uploading: false };
    const jump = !!S.sdGo;
    S.sdGo = '';
    const ui = {};
    ui.badge = h('span.badge.plain', '…');
    ui.use = h('div.sd-use');
    ui.map = h('div.sd-mapw');
    ui.kv = liveKv([['type', 'Card'], ['size', 'Card size'], ['fs', 'File system'], ['label', 'Volume label'], ['serial', 'Serial number'],
      ['cluster', 'Cluster size'], ['table', 'Partition table'], ['bus', 'Bus'], ['why', 'Why not']]);
    ui.fmtBox = h('div.sd-fmt', { hidden: true });
    ui.formatB = h('button.danger', { type: 'button', 'data-act': 'sd-format', onclick: () => sdFormatSheet() }, icon('trash'), 'Format…');
    const cardEl = h('div.card.sd-card', { 'data-card': 'sd-overview' }, h('h2', icon('sdcard'), 'microSD card', h('span.right', ui.badge)),
      ui.use, ui.map, ui.kv.el, ui.fmtBox,
      h('div.help', 'This gateway reads FAT32 only (exFAT is not supported: an SDXC card over 32 GB comes exFAT - Format it here). The card holds the Audio page\'s sounds (/sounds) and recordings (/rec) and the cache of the deck and the screens (/zigmon).'),
      foot(h('div.left', ui.formatB)));
    // the file manager
    ui.crumbs = h('nav.sd-crumbs', { 'aria-label': 'Folder' });
    const box = h('input', { type: 'search', placeholder: 'Filter: name, kind, size, date', 'aria-label': 'Filter the files on the card', autocomplete: 'off', spellcheck: 'false' });
    ui.q = box;
    ui.qs = SD_QS(() => st.entries);
    ui.match = () => qsCompile(box.value, ui.qs);   // the rows the box asks for (null: all)
    box.addEventListener('input', () => draw());
    ui.sortSel = h('select.sd-sort', { 'aria-label': 'Sort by' }, [['name', 'Name'], ['mtime', 'Date'], ['size', 'Size'], ['kind', 'Kind']].map(([v, t]) => h('option', { value: v }, t)));
    ui.sortSel.addEventListener('change', () => { st.sort = ui.sortSel.value; draw(); });
    ui.dirB = h('button.icon.sd-dir', { type: 'button', title: 'Ascending', 'aria-label': 'Sort order', onclick: () => { st.desc = !st.desc; ui.dirB.classList.toggle('desc', st.desc); ui.dirB.title = st.desc ? 'Descending' : 'Ascending'; draw(); } }, icon('up'));
    ui.newB = h('button', { type: 'button', 'data-act': 'sd-mkdir', onclick: () => mkdirSheet() }, icon('plus'), 'New folder');
    ui.upInp = h('input', { type: 'file', multiple: true, hidden: true });
    ui.upInp.addEventListener('change', () => { const fs = [...ui.upInp.files]; ui.upInp.value = ''; upload(fs); });
    ui.upB = h('button.primary', { type: 'button', 'data-act': 'sd-upload', onclick: () => ui.upInp.click() }, icon('upload'), 'Upload');
    ui.list = h('div.list.sd-files');
    ui.prog = h('div.au-prog.sd-prog', { hidden: true }, h('i'));
    ui.progT = h('div.dim.small.sd-progt', { hidden: true });
    ui.sum = h('span.dim.small.sd-sum');
    const fm = h('div.card.sd-fm', { 'data-card': 'sd-files' }, h('h2', icon('folder'), 'Files on the card', h('span.right', ui.sum)),
      ui.crumbs, h('div.ws-bar.sd-bar', h('label.ws-search', icon('search'), qsAttach(box, ui.qs)), h('span.sd-sortw', ui.sortSel, ui.dirB), ui.newB, ui.upB, ui.upInp),
      ui.prog, ui.progT, ui.list, h('div.help.sd-drop-help', 'Drop files on this list to upload them into the folder shown.'));
    fm.addEventListener('dragover', (e) => { if (e.dataTransfer && [...e.dataTransfer.types].includes('Files')) { e.preventDefault(); fm.classList.add('drop'); } });
    fm.addEventListener('dragleave', (e) => { if (!fm.contains(e.relatedTarget)) fm.classList.remove('drop'); });
    fm.addEventListener('drop', (e) => { e.preventDefault(); fm.classList.remove('drop'); const fs = [...(e.dataTransfer.files || [])]; if (fs.length) upload(fs); });
    const live = () => token === S.pageToken;

    async function info() {
      const d = await api('/sdcard').catch(() => null);
      if (!d || !live()) return;
      const was = st.info, c = d.card || {}, l = d.layout || {}, f = l.format;
      st.info = d;
      const fmt = c.busy === 'formatting' || !!(f && !/^(done|failed|idle)$/.test(f.phase));
      ui.badge.className = 'badge ' + (fmt ? 'warn' : c.mounted ? 'ok' : c.present ? 'warn' : 'plain');
      setText(ui.badge, fmt ? 'formatting…' : c.mounted ? 'mounted' : c.present ? 'not usable' : 'no card');
      // how full: the volume's used and free
      clear(ui.use);
      if (c.mounted && c.total) {
        const used = Math.max(0, c.total - c.free), pct = used / c.total * 100;
        add(ui.use, [h('div.sd-use-h', h('b.sd-use-v', sdSize(used)), h('span.dim', ' used of ' + sdSize(c.total)), h('span.right.sd-use-p', (pct < 1 && used ? '< 1' : Math.round(pct)) + ' %')),
          h('div.sd-use-bar' + (pct > 90 ? '.low' : ''), { role: 'meter', 'aria-valuemin': 0, 'aria-valuemax': 100, 'aria-valuenow': Math.round(pct), 'aria-label': 'Used' },
            h('i', { style: 'width:' + Math.max(used ? 0.6 : 0, pct).toFixed(2) + '%' })),
          h('div.st-legend.sd-legend', h('span', h('i.sd-k-used'), h('b', 'Used'), ' ' + sdSize(used)), h('span', h('i.sd-k-free'), h('b', 'Free'), ' ' + sdSize(c.free)),
            c.files_note ? null : null)]);
      }
      // the partitions over the card's sectors
      clear(ui.map);
      const total = l.sectors || 0, parts = (l.parts || []).slice().sort((a, b) => a.start - b.start);
      if (total && parts.length) {
        const segs = [];
        let at = 0;
        for (const p of parts) {
          if (p.start > at) segs.push({ cls: 'k-gap', label: at === 0 ? 'reserved' : 'unallocated', n: p.start - at });
          segs.push({ cls: /FAT/.test(p.name) ? 'k-fat' : p.name === 'GPT' ? 'k-gpt' : 'k-other', label: p.name, n: p.sectors, p });
          at = Math.max(at, p.start + p.sectors);
        }
        if (total > at) segs.push({ cls: 'k-gap', label: 'unallocated', n: total - at });
        const sum = segs.reduce((m, g) => m + g.n, 0) || 1;
        add(ui.map, [h('div.sub-h', icon('disk'), 'Partitions'),
          h('div.st-map.sd-map', { role: 'img', 'aria-label': 'The card\'s partitions' }, segs.map((g) =>
            h('i.' + g.cls, { style: 'flex-grow:' + g.n, title: g.label + ': ' + sdSize(g.n * 512) }, g.n / sum > 0.08 ? h('span', g.label) : null))),
          h('div.sd-parts', parts.map((p, i) => h('div.sd-part', h('i.st-dot.' + (/FAT/.test(p.name) ? 'k-fat' : 'k-other')),
            h('b', (l.table === 'superfloppy' ? 'Volume' : 'Partition ' + (i + 1)) + ' · ' + p.name), h('span.dim.mono', ' type 0x' + p.type.toString(16).padStart(2, '0')),
            p.boot ? badge('boot', 'plain') : null, h('span.right', sdSize(p.sectors * 512), h('span.dim.small', ' from sector ' + p.start)))))]);
      }
      ui.kv.set('type', c.mounted ? c.type || '' : '');
      ui.kv.set('size', c.size ? sdSize(c.size) : total ? sdSize(total * 512) : '');
      ui.kv.set('fs', c.mounted ? c.fs || '' : '');
      ui.kv.set('label', c.mounted ? (l.label || '(none)') : '');
      ui.kv.set('serial', c.mounted && l.serial ? l.serial : '');
      ui.kv.set('cluster', c.mounted && l.cluster ? (l.cluster >= 1024 ? l.cluster / 1024 + ' KB' : l.cluster + ' bytes') : '');
      ui.kv.set('table', total ? ({ mbr: 'MBR', superfloppy: 'None (the whole card is one volume)', gpt: 'GPT (not read by this gateway)', none: 'None found' })[l.table] || '' : '');
      ui.kv.set('bus', c.present || c.mounted ? 'SPI, 25 MHz (shared with the display)' : '');
      ui.kv.set('why', !c.mounted && !fmt ? c.why || '' : '');
      ui.formatB.disabled = fmt || !(c.present || c.mounted);
      ui.upB.disabled = ui.newB.disabled = !c.mounted || st.uploading;
      // the format's progress
      if (fmt) st.fmtSeen = true;   // its result stays shown on this page once it ran here
      showEl(ui.fmtBox, !!(f && (fmt || st.fmtSeen)));
      if (f && (fmt || st.fmtSeen)) {
        clear(ui.fmtBox);
        add(ui.fmtBox, [h('div.sd-fmt-h', h('b', fmt ? 'Formatting: ' + (f.words || '') : f.phase === 'failed' ? 'The format failed' : 'Formatted (FAT32)'),
          h('span.right.mono', (f.pct || 0) + ' % · ' + (Math.round((f.elapsed_ms || 0) / 100) / 10).toFixed(1) + ' s')),
        h('div.sd-fmt-bar' + (f.phase === 'failed' ? '.bad' : ''), { role: 'progressbar', 'aria-valuenow': f.pct || 0, 'aria-valuemin': 0, 'aria-valuemax': 100 }, h('i', { style: 'width:' + (f.pct || 0) + '%' })),
        h('ol.sd-steps', [['unmount', 'Unmount'], ['start', 'Start the card'], ['fat', 'File allocation table'], ['root', 'Root folder'], ['remount', 'Mount']].map(([k, t], i, all) => {
          const at = all.findIndex((x) => x[0] === f.phase), done = f.phase === 'done' || (at >= 0 && i < at);
          return h('li' + (done ? '.done' : k === f.phase ? '.now' : ''), done ? icon('check') : k === f.phase ? h('i.spin') : h('i.dot'), t);
        })), f.error ? banner('crit', 'alert', f.error) : null]);
      }
      if (fmt) setTimeout(() => { if (live()) info(); }, 600);   // the format moves fast: a quicker look while it runs
      if (st.fmtWas && !fmt) {
        toast(f && f.phase === 'failed' ? 'The format failed: ' + (f.error || '') : 'The card is formatted (FAT32)', f && f.phase === 'failed' ? 'crit' : 'ok');
        st.path = '/';
        list();
      }
      st.fmtWas = fmt;
      if (c.mounted && (!was || !(was.card || {}).mounted || (was.card || {}).rev !== c.rev) && !st.loading && !st.uploading) list();
      if (!c.mounted && !fmt) { st.entries = []; draw(); }
    }
    async function list() {
      st.loading = true;
      try {
        const d = await api('/sdcard/list', { path: st.path });
        if (!live()) return;
        st.entries = d.entries || [];
        st.more = !!d.more;
        st.listed = d;
      } catch (e) {
        if (e.status === 404 && st.path !== '/') { st.path = sdParent(st.path); st.loading = false; return list(); }
        if (live()) { st.entries = []; st.err = e.message || String(e); }
      } finally { st.loading = false; }
      draw();
    }
    function go(p) { st.path = p; ui.q.value = ''; list(); }
    function draw() {
      if (!live()) return;
      // the breadcrumbs: the card, then each folder
      clear(ui.crumbs);
      const parts = st.path.split('/').filter(Boolean);
      ui.crumbs.appendChild(h('button.sd-crumb' + (parts.length ? '' : '.on'), { type: 'button', 'data-path': '/', onclick: () => go('/') }, icon('sdcard'), 'microSD'));
      parts.forEach((p, i) => {
        const to = '/' + parts.slice(0, i + 1).join('/');
        ui.crumbs.appendChild(h('span.sd-sep', '/'));
        ui.crumbs.appendChild(h('button.sd-crumb' + (i === parts.length - 1 ? '.on' : ''), { type: 'button', 'data-path': to, onclick: () => go(to) }, p));
      });
      const m = ui.match();
      const rows = (m ? st.entries.filter(m) : st.entries.slice());
      const key = { name: (f) => f.name.toLowerCase(), mtime: (f) => f.mtime || 0, size: (f) => f.dir ? -1 : f.size || 0, kind: (f) => sdKind(f) };
      const k = key[st.sort];
      rows.sort((a, b) => (b.dir - a.dir) || ((k(a) < k(b) ? -1 : k(a) > k(b) ? 1 : 0) * (st.desc ? -1 : 1)) || a.name.localeCompare(b.name));
      const files = st.entries.filter((f) => !f.dir), dirs = st.entries.length - files.length;
      setText(ui.sum, (dirs ? dirs + ' folder' + (dirs === 1 ? '' : 's') + ', ' : '') + files.length + ' file' + (files.length === 1 ? '' : 's') + ' · ' + sdSize(files.reduce((s2, f) => s2 + (f.size || 0), 0)) +
        (rows.length !== st.entries.length ? ' · ' + rows.length + ' shown' : '') + (st.more ? ' · the first 1000' : ''));
      clear(ui.list);
      if (st.path !== '/') {
        ui.list.appendChild(h('div.item.sd-row.sd-upr', { 'data-name': '..' }, h('button.sd-open', { type: 'button', onclick: () => go(sdParent(st.path)) },
          h('div.ent-icon', icon('up')), h('div.sd-n', h('b', 'Up'), h('div.s', sdParent(st.path))))));
      }
      const c = st.info && st.info.card || {};
      if (!rows.length) {
        ui.list.appendChild(h('div.empty.au-empty', icon(c.mounted ? 'folder' : 'sdcard'), h('div', h('b', !c.mounted ? 'No card mounted' : st.entries.length ? 'Nothing matches the filter' : 'This folder is empty'),
          h('div.dim.small', !c.mounted ? (c.why || 'Put a FAT32 microSD card in the slot.') : st.entries.length ? 'Change the filter.' : 'Upload files or make a folder.'))));
        return;
      }
      for (const f of rows) {
        const p = sdJoin(st.path, f.name);
        const dl = f.dir ? null : h('button.small', { type: 'button', 'data-act': 'sd-download', title: 'Download', 'aria-label': 'Download ' + f.name,
          onclick: (e) => withBusy(e.currentTarget, async () => { await api('/sdcard/pick', { path: p }); await download({ what: 'sdcard' }); }) }, icon('download'));
        const ren = h('button.small', { type: 'button', 'data-act': 'sd-rename', title: 'Rename or move', 'aria-label': 'Rename ' + f.name, disabled: !!f.odd, onclick: () => renameSheet(f, p) }, icon('edit'));
        const del = h('button.small.danger', { type: 'button', 'data-act': 'sd-delete', title: 'Delete', 'aria-label': 'Delete ' + f.name, onclick: (e) => del1(f, p, e.currentTarget) }, icon('trash'));
        const main = h('div.sd-n', h('b', f.name), h('div.s', [f.dir ? 'folder' : sdKind(f).toUpperCase(), f.dir ? '' : bytes(f.size || 0), sdDate(f.mtime)].filter(Boolean).map((x) => h('span', x))));
        ui.list.appendChild(h('div.item.sd-row' + (f.dir ? '.dir' : ''), { 'data-name': f.name },
          f.dir ? h('button.sd-open', { type: 'button', title: 'Open ' + f.name, onclick: () => go(p) }, h('div.ent-icon.on', icon('folder')), main)
            : h('div.sd-open', h('div.ent-icon', icon(sdIcon(f))), main),
          h('div.au-pc-act.sd-act', dl, ren, del)));
      }
    }
    function nameSheet(title, value, okText, help, act) {
      openSheet((p, close) => {
        const inp = h('input', { type: 'text', value: value || '', 'data-key': 'sd_name', autocomplete: 'off', spellcheck: 'false' });
        const msg = h('div.help', help);
        const goB = h('button.primary', { type: 'submit' }, okText);
        const f = h('form', h('label.field', h('span', 'Name'), inp, msg), h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), goB));
        inp.addEventListener('input', () => { goB.disabled = !sdNameOk(inp.value.trim()); });
        f.addEventListener('submit', (e) => { e.preventDefault(); withBusy(goB, async () => { await act(inp.value.trim()); close(); }); });
        add(p, [h('h2', title), f]);
        setTimeout(() => { inp.focus(); inp.select(); }, 0);
      });
    }
    function mkdirSheet() {
      nameSheet('New folder in ' + st.path, '', 'Make the folder', SD_NAME_HELP, async (n) => {
        await api('/sdcard/mkdir', { path: sdJoin(st.path, n) });
        toast('Folder ' + n + ' made', 'ok');
        await list();
      });
    }
    function renameSheet(f, p) {
      openSheet((pp, close) => {
        const inp = h('input', { type: 'text', value: f.name, 'data-key': 'sd_name', autocomplete: 'off', spellcheck: 'false' });
        const dir = h('input', { type: 'text', value: st.path, 'data-key': 'sd_folder', autocomplete: 'off', spellcheck: 'false' });
        const goB = h('button.primary', { type: 'submit' }, 'Save');
        const fo = h('form', h('label.field', h('span', 'Name'), inp, h('div.help', SD_NAME_HELP)),
          h('label.field', h('span', 'In the folder'), dir, h('div.help', 'Change it to move ' + (f.dir ? 'the folder' : 'the file') + ' (the folder must be on the card).')),
          h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), goB));
        const check = () => { goB.disabled = !sdNameOk(inp.value.trim()) || !/^\//.test(dir.value.trim()); };
        inp.addEventListener('input', check);
        dir.addEventListener('input', check);
        fo.addEventListener('submit', (e) => {
          e.preventDefault();
          withBusy(goB, async () => {
            const to = sdJoin(dir.value.trim().replace(/\/+$/, '') || '/', inp.value.trim());
            if (to !== p) {
              await api('/sdcard/rename', { path: p, to });
              toast(to.startsWith(st.path + '/') || sdParent(to) === st.path ? 'Renamed to ' + inp.value.trim() : 'Moved to ' + to, 'ok');
            }
            close();
            await list();
          });
        });
        add(pp, [h('h2', (f.dir ? 'Rename the folder ' : 'Rename ') + f.name), fo]);
        setTimeout(() => { inp.focus(); inp.select(); }, 0);
      });
    }
    async function del1(f, p, btn) {
      if (!await confirmSheet('Delete ' + f.name + '?', f.dir ? 'The folder and everything in it are removed from the card for good.' : 'It is removed from the card for good.', 'Delete', 'danger')) return;
      await withBusy(btn, async () => {
        let r, n = 0;
        do { r = await api('/sdcard/delete', { path: p, recursive: !!f.dir }); n += (r.files || 0); } while (r.partial && live());
        toast(f.name + ' deleted' + (f.dir && n ? ' (' + n + ' file' + (n === 1 ? '' : 's') + ')' : ''), 'ok');
      });
      await list();
    }
    async function upload(files) {
      const c = st.info && st.info.card || {};
      if (!c.mounted) { toast('No card mounted', 'crit'); return; }
      const total = files.reduce((m, f) => m + f.size, 0);
      let sent = 0, okN = 0, okName = '';
      const t0 = Date.now();
      st.uploading = true;
      ui.upB.disabled = ui.newB.disabled = true;
      showEl(ui.prog, true);
      showEl(ui.progT, true);
      try {
        for (const file of files) {
          if (!sdNameOk(file.name)) { toast(file.name + ': a name the card does not take (' + SD_NAME_HELP + ')', 'crit'); sent += file.size; continue; }
          const p = sdJoin(st.path, file.name);
          let replace = false;
          const there = st.entries.find((e) => e.name.toLowerCase() === file.name.toLowerCase());
          if (there) {
            if (there.dir) { toast(file.name + ': a folder of that name is there', 'crit'); sent += file.size; continue; }
            if (!await confirmSheet('Replace ' + file.name + '?', 'A file of that name is in this folder already.', 'Replace', 'danger')) { sent += file.size; continue; }
            replace = true;
          }
          let o = 0, tries = 0;
          for (;;) {
            const part = new Uint8Array(await file.slice(o, Math.min(file.size, o + SD_PIECE)).arrayBuffer());
            const r = await rawPost('/sdcard/upload?path=' + encodeURIComponent(p) + '&offset=' + o + '&total=' + file.size + (replace ? '&replace=1' : ''), part);
            if (r.status === 409 && typeof r.body.have === 'number' && r.body.have <= o && tries++ < 3) { sent -= o - r.body.have; o = r.body.have; continue; }   // from where the card has it
            if (r.status !== 200) throw new ApiError(r.status, r.body);
            o += part.length;
            sent += part.length;
            const secs = (Date.now() - t0) / 1000;
            ui.prog.firstChild.style.width = (total ? Math.min(100, sent / total * 100) : 100).toFixed(1) + '%';
            setText(ui.progT, 'Uploading ' + file.name + (files.length > 1 ? ' (' + (okN + 1) + ' of ' + files.length + ')' : '') + ': ' + bytes(sent) + ' of ' + bytes(total) +
              (secs > 1 ? ' · ' + bytes(sent / secs) + '/s' : ''));
            if (r.body.done || o >= file.size) break;
            if (!live()) return;
          }
          okN++;
          okName = file.name;
        }
        if (okN) toast(okN === 1 ? okName + ' is on the card' : okN + ' files are on the card', 'ok');
      } catch (e) { fail(e); } finally {
        st.uploading = false;
        if (live()) { showEl(ui.prog, false); showEl(ui.progT, false); ui.upB.disabled = ui.newB.disabled = false; await list(); }
      }
    }
    function sdFormatSheet() {
      openSheet((p, close) => {
        const inp = h('input', { type: 'text', placeholder: 'FORMAT', 'data-key': 'sd_confirm', autocomplete: 'off', spellcheck: 'false', autocapitalize: 'characters' });
        const goB = h('button.danger', { type: 'button', disabled: true, 'data-act': 'sd-format-go', onclick: () => withBusy(goB, async () => {
          await api('/sdcard/format', { confirm: inp.value });
          toast('Formatting the card (FAT32)…', 'warn');
          close();
          st.fmtWas = true;
          await info();
        }) }, icon('trash'), 'Format the card');
        inp.addEventListener('input', () => { goB.disabled = inp.value !== 'FORMAT'; });
        add(p, [h('h2', 'Format the microSD card?'),
          h('p.lead', 'Every file on the card is erased: the sounds, the recordings, the cache of the deck and the screens and anything else on it. The whole card becomes one FAT32 volume (the one this gateway reads; exFAT is not supported). A sound that plays or a recording that runs must stop first.'),
          h('label.field', h('span', 'Type FORMAT to go on'), inp),
          h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), goB)]);
      });
    }
    info();
    draw();
    const el = [section('microSD card'), cardEl, fm];
    if (jump) setTimeout(() => fm.scrollIntoView({ block: 'start', behavior: 'smooth' }), 400);
    return { el, tick: () => { if (!st.uploading && !st.loading) info(); } };
  }
  function storageCard(st, sys) {
    const parts = (st.partitions || []).slice().sort((a, b) => a.offset - b.offset);
    const fl = st.flash || {};
    const flash = fl.size || parts.reduce((m, p) => Math.max(m, p.offset + p.size), 0);
    const hex = (n) => '0x' + (n >>> 0).toString(16);
    const sz = (n) => n >= 1048576 ? +(n / 1048576).toFixed(n % 1048576 ? 1 : 0) + ' MB' : +(n / 1024).toFixed(n % 1024 ? 1 : 0) + ' KB';
    const kindOf = (p) => 'k-' + (p.kind === 'fs' ? 'fs' + (p.mounted ? '' : '.k-off') : p.kind);
    // the map: the bootloader and partition table before the first partition, gaps as free
    const segs = [];
    let at = 0;
    for (const p of parts) {
      if (p.offset > at) segs.push({ label: at === 0 ? 'boot' : 'free', size: p.offset - at, cls: at === 0 ? 'k-boot' : 'k-gap',
        title: at === 0 ? 'Bootloader and partition table' : 'Not in any partition' });
      segs.push({ label: p.label, size: p.size, cls: kindOf(p), title: p.label + ' (' + p.type + '/' + p.subtype + ')' });
      at = Math.max(at, p.offset + p.size);
    }
    if (flash > at) segs.push({ label: 'free', size: flash - at, cls: 'k-gap', title: 'Not in any partition' });
    const map = h('div.st-map', { role: 'img', 'aria-label': 'Flash map' }, segs.map((g) =>
      h('i.' + g.cls, { style: 'flex-grow:' + g.size, title: g.title + ': ' + sz(g.size) }, g.size / flash > 0.07 ? h('span', g.label) : null)));
    const legend = h('div.st-legend', segs.filter((g) => g.cls !== 'k-gap' || g.size >= 65536).map((g) =>
      h('span', h('i.' + g.cls), h('b', g.label), ' ' + sz(g.size))));

    const STATE = { valid: ['Valid', 'ok'], pending_verify: ['On trial', 'warn'], invalid: ['Invalid', 'crit'], new: ['New', 'info'], empty: ['Empty', 'plain'] };
    const apps = parts.filter((p) => p.kind === 'app');
    const appRow = (p) => {
      const stt = STATE[p.state] || [p.state || '?', 'plain'];
      const pct = p.size ? Math.min(100, Math.round((p.image || 0) / p.size * 100)) : 0;
      return h('div.st-app' + (p.running ? '.run' : ''),
        h('div.st-app-h', h('b', p.label), h('span.dim.mono', p.subtype),
          h('span.st-tags', p.running ? badge('Running', 'info') : null, p.boot && !p.running ? badge('Boots next', 'warn') : null,
            p.next ? badge('Next update', 'plain') : null, badge(stt[0], stt[1]))),
        h('div.mem-row', h('span', p.image ? (p.version ? (/^v/.test(p.version) ? '' : 'v') + p.version : 'Unknown version') : 'No firmware'),
          h('b', p.image ? sz(p.image) + ' of ' + sz(p.size) + ' (' + pct + '%)' : sz(p.size))),
        h('div.mem-bar.st-bar' + (pct > 90 ? '.low' : ''), h('i', { style: 'width:' + (p.image ? Math.max(2, pct) : 0) + '%' })));
    };
    const appsBox = h('div.st-box', h('div.sub-h', icon('upload'), 'App slots'),
      apps.length ? apps.map(appRow) : h('div.help', 'No app partition found.'),
      apps.length === 1 ? h('div.help', 'One app partition: updates over the network need two (ota_0 and ota_1).') : null);

    const n = st.nvs;
    const np = parts.find((p) => p.kind === 'nvs' && (!n || p.label === n.label));
    const nvsBox = h('div.st-box', h('div.sub-h', icon('key'), 'NVS (settings)'),
      n ? [h('div.mem-row', h('span', 'Entries used'), h('b', n.used + ' of ' + n.total + ' (' + (n.used_pct != null ? n.used_pct : Math.round(n.used / n.total * 100)) + '%)')),
        h('div.mem-bar.st-bar' + (n.available < 32 ? '.low' : ''), h('i', { style: 'width:' + Math.max(2, Math.round(n.used / Math.max(1, n.total) * 100)) + '%' })),
        kv([['Free entries', n.free + (n.available != null ? ' (' + n.available + ' usable)' : '')], ['Namespaces', String(n.namespaces)],
          ['Partition', np ? np.label + ', ' + sz(np.size) : n.label]]),
        h('div.help', { style: 'margin-top:10px' }, 'An entry is 32 bytes; a long text or blob takes several.')]
        : h('div.help', 'NVS statistics are not available.'));

    const others = parts.filter((p) => p.kind !== 'app' && p.kind !== 'nvs');
    const what = (p) => p.kind === 'fs' ? (p.fs || p.subtype.toUpperCase()) + ' file system' : p.kind === 'otadata' ? 'Which app slot boots'
      : p.kind === 'coredump' ? 'Crash dump' : p.kind === 'phy' ? 'Radio calibration' : p.kind === 'nvs_keys' ? 'NVS encryption keys' : p.type + '/' + p.subtype;
    const otherBox = h('div.st-box', h('div.sub-h', icon('box'), 'Other partitions'),
      others.length ? h('div.st-list', others.map((p) => h('div.st-item', h('i.st-dot.' + kindOf(p)),
        h('div.st-item-m', h('b', p.label), h('div.help', what(p))),
        h('div.st-item-r', h('b', sz(p.size)), p.kind === 'fs' ? (p.mounted && p.used != null
          ? h('div.help', sz(p.used) + ' used, ' + sz(p.free) + ' free') : h('div.help', p.mounted ? 'used' : 'not used')) : null))))
        : h('div.help', 'None.'), st.data ? dataBox(st.data, flash) : null);

    const table = h('details.st-table', h('summary', 'Partition table (' + parts.length + ')'),
      h('div.st-tw', h('table', h('thead', h('tr', h('th', 'Label'), h('th.st-ty', 'Type'), h('th', 'Offset'), h('th.r', 'Size'))),
        h('tbody', parts.map((p) => h('tr', h('td', h('i.st-dot.' + kindOf(p)), p.label, h('div.st-ty2.mono', p.type + '/' + p.subtype)),
          h('td.mono.st-ty', p.type + '/' + p.subtype),
          h('td.mono', hex(p.offset)), h('td.r', h('span.mono.st-hex', hex(p.size) + ' '), h('span.dim', sz(p.size)),
            // (1.3.0) the partition as a file; NVS and the core dump need the password (secrets)
            h('button.icon.st-dl', { type: 'button', title: 'Download ' + p.label, 'aria-label': 'Download ' + p.label,
              onclick: (e) => withBusy(e.currentTarget, () => download({ what: 'part', label: p.label }, p.kind === 'nvs' || p.kind === 'nvs_keys' || p.kind === 'coredump',
                'Download ' + p.label, SECRET_WARN)) }, icon('download')))))))));
    // (1.3.0) the whole flash, restorable with esptool write-flash 0 <file>
    const full = h('div.st-backup', h('div', h('b', 'Full flash backup'), h('div.help', 'Every byte of the ' + sz(flash) + ' flash, restorable with esptool write-flash 0 <file>. A minute or two over the network; one download at a time.')),
      h('div.row', { style: 'gap:6px;flex-wrap:wrap' }, dlButton('Download full flash backup (' + sz(flash) + ')', { what: 'flash', nvs: true }, true, ''),
        dlButton('Without NVS', { what: 'flash', nvs: false }, true, '')));

    const chip = [fl.mode, fl.speed ? Math.round(fl.speed / 1e6) + ' MHz' : ''].filter(Boolean).join(' ');
    const head = h('span.right', { title: fl.source === 'bootloader' ? 'As the bootloader set the flash up (its own image header)' : '' }, badge(sz(flash) + ' flash' + (chip ? ' \u00b7 ' + chip : ''), 'plain'));
    return h('div.card.st-card', h('h2', icon('disk'), 'Storage', head),
      map, legend, h('div.grid.g3.st-grid', appsBox, nvsBox, otherBox), table, full);
  }
  // (1.3.0) A download: POST /api/dl gives a one-time link (60 s, this session); what holds the gateway's
  // secrets (the whole flash, NVS, the core dump) needs the admin password again.
  function passwordSheet(title, text) {
    return new Promise((resolve) => {
      openSheet((p, close) => {
        const pw = h('input', { type: 'password', autocomplete: 'current-password' });
        const go = h('button.primary', { type: 'submit' }, icon('download'), 'Download');
        const f = h('form', h('label.field', h('span', 'Admin password'), pw),
          h('div.actions', h('button', { type: 'button', onclick: () => { close(); resolve(null); } }, 'Cancel'), go));
        f.addEventListener('submit', (e) => { e.preventDefault(); close(); resolve(pw.value); });
        add(p, [h('h2', title), banner('warn', 'alert', text), f]);
        setTimeout(() => pw.focus(), 0);
      });
    });
  }
  async function download(body, secret, title, warn) {
    if (secret) {
      const pw = await passwordSheet(title, warn);
      if (pw === null) return;
      body = Object.assign({}, body, { password: pw });
    }
    const r = await api('/dl', body);
    const a = h('a', { href: r.url, download: r.name, style: 'display:none' });
    document.body.appendChild(a);
    a.click();
    setTimeout(() => a.remove(), 2000);
    toast('Downloading ' + r.name + ' (' + bytes(r.size) + ')', 'ok');
    return r;
  }
  const SECRET_WARN = 'It holds the gateway\'s secrets: the Wi-Fi password, the ZIGMon pairing key, the lock and sensor keys - and maybe the other firmware\'s settings. Keep the file private.';
  function dlButton(label, body, secret, cls) {
    const b = h('button' + (cls || '.small'), { type: 'button', title: label }, icon('download'), label);
    b.addEventListener('click', () => withBusy(b, () => download(body, secret, label, SECRET_WARN)));
    return b;
  }
  // (1.3.0) The data partition: off (and how to switch it on), or what it holds.
  function dataBox(d, flash) {
    const sz = (n) => n >= 1048576 ? +(n / 1048576).toFixed(1) + ' MB' : Math.round((n || 0) / 1024) + ' KB';
    const box = h('div.st-box.st-data', h('div.sub-h', icon('disk'), 'Data partition'));
    if (!d || !d.label) { add(box, h('div.help', 'This partition table has no data partition.')); return box; }
    if (d.state === 'formatting') { add(box, [h('div.mem-row', h('span', d.label), h('b', 'formatting\u2026')), h('div.help', 'A few seconds; then the log and the event queue go there.')]); return box; }
    if (d.state !== 'mounted') {
      const on = h('button', { type: 'button' }, icon('disk'), 'Use the data partition');
      on.addEventListener('click', () => openSheet((p, close) => {
        const typed = h('input', { placeholder: 'erase', autocapitalize: 'off', spellcheck: 'false' });
        const go = h('button.danger', { disabled: true }, 'Erase and use it');
        typed.addEventListener('input', () => { go.disabled = typed.value !== 'erase'; });
        go.addEventListener('click', () => withBusy(go, async () => {
          await api('/system/datafs', { enabled: true, confirm: typed.value });
          close();
          toast('Formatting ' + d.label + '\u2026', 'ok');
          setTimeout(render, 4000);
        }));
        add(p, [h('h2', 'Use the data partition?'),
          h('p.lead', 'The ' + sz(d.size) + ' partition "' + d.label + '" gets a ' + (d.fs === 'FAT' ? 'FAT' : 'LittleFS') + ' file system for a log that survives restarts, the events ZIGMon missed while it was away, and long learned IR codes.'),
          banner('warn', 'alert', h('b', 'Its current contents are erased. '), d.label === 'spiffs' ? 'On an SLZB-06Mg26U that is SLZB OS\'s data (its settings): SLZB OS starts afresh if you go back to it.' : 'Nothing of this firmware is in it.'),
          h('label.field', h('span', 'Type erase'), typed), h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
      }));
      add(box, [h('div.mem-row', h('span', d.label + (d.fs ? ' (' + d.fs + ')' : '')), h('b', sz(d.size))),
        h('div.help', d.state === 'failed' ? (d.error || 'It did not mount.') : 'Not used: nothing touches it until you switch it on.'), h('div.row', { style: 'margin-top:8px' }, on)]);
      return box;
    }
    const pct = d.total ? Math.round(d.used / d.total * 100) : 0;
    const q = d.queue || {};
    const off = h('button.small', { type: 'button' }, 'Stop using it');
    off.addEventListener('click', async () => {
      if (!await confirmSheet('Stop using the data partition?', 'It is unmounted; its contents stay until it is switched on again (which erases them). The log goes back to RAM only, events are not kept for ZIGMon.', 'Stop', 'danger')) return;
      withBusy(off, async () => { await api('/system/datafs', { enabled: false }); render(); });
    });
    add(box, [h('div.mem-row', h('span', d.label + ' \u00b7 ' + d.fs), h('b', sz(d.used) + ' of ' + sz(d.total) + ' (' + pct + '%)')),
      h('div.mem-bar.st-bar' + (pct > 90 ? '.low' : ''), h('i', { style: 'width:' + Math.max(2, pct) + '%' })),
      kv([['Log', sz(d.log_bytes)], ['Events for ZIGMon', (q.count || 0) + (q.count ? ' waiting' : '') + (q.dropped ? ', ' + q.dropped + ' dropped (full)' : '')],
        ['ZIGMon', q.away ? 'away: events are kept' : 'here']]),
      h('div.row', { style: 'margin-top:8px;flex-wrap:wrap;gap:6px' }, dlButton('Log', { what: 'log' }, false), off)]);
    return box;
  }
  // (Pico) Where the last start stopped (a hang or a crash the watchdog reset), and rescue mode: what it skips.
  function bootCard(b) {
    if (!b || !(b.stopped_at || b.rescue)) return null;
    return h('div.card', h('h2', icon('bug'), 'Last start', h('span.right', badge(b.rescue ? 'Rescue mode' : 'Stopped', b.rescue ? 'crit' : 'warn'))),
      kv([['Ended by', b.last_reset || ''], ['Stopped at', b.stopped_at_name || b.stopped_at || ''], ['In a row', String(b.repeat || 0)],
        ['Skipped now', (b.skipped || []).join(', ') || 'nothing']]),
      h('div.help', b.rescue
        ? 'Two starts in a row stopped at the same step, so this one skips it and what needs it. Fix the cause (a setting, a module), then type boot normal on the USB console - or power the gateway off and on - to start normally.'
        : 'The watchdog reset the gateway after it stopped there. Once more at the same step and the next start skips it (rescue mode). The USB console command boot shows the same.'));
  }
  // (1.3.0) What the last crash left in the coredump partition.
  function coredumpCard(c) {
    if (!c || !c.present) return null;
    const clear = h('button.small', { type: 'button' }, icon('trash'), 'Clear');
    clear.addEventListener('click', () => withBusy(clear, async () => { await api('/system/coredump/clear', {}); toast('Core dump cleared', 'ok'); render(); }));
    return h('div.card.cd-card', h('h2', icon('bug'), 'Last crash', h('span.right', badge(c.ours === false ? 'Another firmware' : 'Core dump', c.ours === false ? 'plain' : 'warn'))),
      c.ours === false ? h('div.help', 'Its app SHA-256 is not this firmware\'s: it was left by the firmware before (SLZB OS, or another build).') : null,
      kv([['Task', c.task ? h('span.mono', c.task) : ''], ['Exception', c.cause_name ? c.cause_name + ' (' + c.cause + ')' : c.cause !== undefined ? String(c.cause) : ''],
        ['At', c.pc ? h('span.mono', c.pc) : ''], ['Address', c.vaddr ? h('span.mono', c.vaddr) : ''], ['Reason', c.reason || ''], ['Size', bytes(c.size || 0)]]),
      c.backtrace ? [h('div.sub', 'Backtrace'), h('div.mono.cd-bt', c.backtrace),
        h('div.help', 'Decode it with the ELF of the same build: xtensa-esp32s3-elf-addr2line -pfiaC -e ZigmonGateway.ino.elf <addresses>.')] : null,
      h('div.card-foot', h('div.left', dlButton('Download', { what: 'coredump' }, true)), clear));
  }
  function factoryReset() {
    openSheet((p, close) => {
      const typed = h('input', { placeholder: 'FACTORY RESET', autocapitalize: 'characters', spellcheck: 'false' });
      const pw = h('input', { type: 'password', autocomplete: 'current-password' });
      const go = h('button.danger', { disabled: true }, 'Erase everything');
      typed.addEventListener('input', () => { go.disabled = typed.value !== 'FACTORY RESET'; });
      const pi = S.session && S.session.board === 'rpi-zero2w';
      const forget = pi ? h('input', { type: 'checkbox' }) : null;
      go.addEventListener('click', () => withBusy(go, async () => {
        await api('/system/factory-reset', Object.assign({ confirm: typed.value, password: pw.value }, forget ? { forget_wifi: forget.checked } : {}));
        close();
        toast('Erasing and rebooting...', 'ok');
      }));
      add(p, [h('h2', 'Factory reset'), h('p.lead', pi
        ? 'The gateway\'s settings, its pairing with ZIGMon, its certificate and every module\'s settings (locks and their keys too) are erased, and it starts as new. Raspberry Pi OS, its SSH users and keys and the Wi-Fi network it is on stay. This cannot be undone.'
        : 'Everything on this gateway is erased and it restarts as new. This cannot be undone.'),
        h('label.field', h('span', 'Type FACTORY RESET'), typed), h('label.field', h('span', 'Admin password'), pw),
        forget ? switchFld(forget, 'Also forget the Wi-Fi network', 'Raspberry Pi OS forgets its Wi-Fi too: afterwards the Pi is reachable only by cable, its USB console, or a new zigmon-gw.txt on the SD card.') : null,
        h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
    });
  }

  // ---- Firmware (1.0.3, PROTOCOL.md 10): the partitions, ZIGMon's offer, an upload, the trial --------------------
  // The marker every image carries (10.1), found by scanning the file in the browser too.
  // (Ethernet) a board's own image carries its board as a sixth field; none = the generic board
  const FW_MARK = /ZGWFW1\|([0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5})\|([a-z0-9]{3,11})\|([0-9]{1,3})\|([0-9]{1,10})\|(?:([a-z][a-z0-9-]{2,15})\|)?/;
  function sameBoard(a, b) { return (a || 'generic') === (b || 'generic'); }
  const CHIP_ID = { esp32: 0, esp32s2: 2, esp32c3: 5, esp32s3: 9, esp32c2: 12, esp32c6: 13, esp32c5: 23 };
  const CHIP_NAME = { esp32: 'ESP32', esp32s2: 'ESP32-S2', esp32c3: 'ESP32-C3', esp32s3: 'ESP32-S3', esp32c2: 'ESP32-C2', esp32c6: 'ESP32-C6', esp32c5: 'ESP32-C5', linux: 'Raspberry Pi' };
  function vcmp(a, b) {
    const x = String(a).split('.').map(Number), y = String(b).split('.').map(Number);
    for (let i = 0; i < 3; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) < (y[i] || 0) ? -1 : 1;
    return 0;
  }
  // (1.7.0) the chip this gateway runs on (the session says it): chip-specific help, pins
  function isC5() { return !!(S.session && S.session.chip === 'esp32c5'); }
  function chipName(c) { return CHIP_NAME[c] || String(c || '').toUpperCase(); }
  function built(ts) { return ts ? fmtDate(ts) + ' ' + fmtTime(ts, false) : 'unknown'; }
  // What a .bin is: its marker and whether the gateway would take it (the same checks as the gateway's).
  function inspectImage(buf, chip, board) {
    const out = { problems: [] };
    if (chip === 'linux') {   // (Pi) the Raspberry Pi build: the zigmon-gw program, a 64-bit arm64 ELF
      if (buf.length < 64 || buf[0] !== 0x7F || buf[1] !== 0x45 || buf[2] !== 0x4C || buf[3] !== 0x46) out.problems.push('Not a Raspberry Pi package: use ZigmonGateway-<version>-linux-rpi-zero2w.bin of a release.');
      else if (buf[4] !== 2) out.problems.push('Not a 64-bit program: the Raspberry Pi build is 64-bit (arm64).');
    } else if (buf.length < 36 || buf[0] !== 0xE9) out.problems.push('Not an ESP32 app image (it does not start with 0xE9). Use ZigmonGateway.ino.bin from Sketch › Export Compiled Binary.');
    else {
      const id = buf[12] | (buf[13] << 8);
      const isChip = Object.keys(CHIP_ID).find((k) => CHIP_ID[k] === id);
      if (id !== CHIP_ID[chip]) out.problems.push('The image is for the ' + (isChip ? chipName(isChip) : 'chip id ' + id) + '; this gateway is an ' + chipName(chip) + '.');
      else if (!(buf[32] === 0x32 && buf[33] === 0x54 && buf[34] === 0xCD && buf[35] === 0xAB))
        out.problems.push('This is a bootloader or a merged .bin, not the app. Use ZigmonGateway.ino.bin (not .merged.bin, .bootloader.bin or .partitions.bin).');
    }
    // latin1 keeps one character per byte, so the regular expression finds the marker anywhere
    let text = '';
    for (let i = 0; i < buf.length; i += 32768) text += String.fromCharCode.apply(null, buf.subarray(i, i + 32768));
    const m = FW_MARK.exec(text);
    if (!m) out.problems.push('No ZIGMon Gateway marker in it: this is not a ZIGMon Gateway firmware (or one older than 1.0.3).');
    else {
      out.version = m[1]; out.chip = m[2]; out.protocol = +m[3]; out.build = +m[4]; out.board = m[5] || 'generic';
      if (m[2] !== chip && !out.problems.length) out.problems.push('Built for the ' + chipName(m[2]) + '; this gateway is an ' + chipName(chip) + '.');
      else if (!sameBoard(out.board, board) && !out.problems.length) out.problems.push('Built for the board ' + out.board + '; this gateway is ' + (board || 'generic') + ': the gateway refuses another board\'s image.');
    }
    return out;
  }
  async function sha256Hex(buf) {
    if (!(window.crypto && crypto.subtle)) throw new Error('this browser cannot compute SHA-256 here (it needs HTTPS)');
    const d = new Uint8Array(await crypto.subtle.digest('SHA-256', buf));
    return Array.from(d, (b) => b.toString(16).padStart(2, '0')).join('');
  }
  async function rawPost(path, bytes) {
    let r;
    try {
      r = await fetch('/api' + path, { method: 'POST', credentials: 'same-origin', cache: 'no-store', body: bytes,
        headers: { 'Content-Type': 'application/octet-stream', 'X-Gw-Csrf': S.csrf || '1' } });
    } catch (e) { throw new ApiError(0, { error: 'the gateway does not answer' }); }
    let j = null;
    try { j = await r.json(); } catch (e) { j = null; }
    return { status: r.status, body: j || {} };
  }
  const sleep = (ms) => new Promise((res) => setTimeout(res, ms));

  // The update as the browser sends it: begin, 16 KB chunks in order, finish (the gateway reboots).
  async function sendImage(file, buf, info, sha, onProgress) {
    const b = await api('/fw/begin', { size: buf.length, sha256: sha, version: info.version, chip: info.chip, downgrade: info.downgrade });
    const chunk = b.chunk || 16384;
    let off = 0, tries = 0;
    S.fwSending = { size: buf.length, received: 0, version: info.version, cancel: false };
    try {
      while (off < buf.length) {
        if (S.fwSending.cancel) { await api('/fw/abort', {}).catch(() => {}); throw new Error('upload cancelled'); }
        const r = await rawPost('/fw/chunk?offset=' + off, buf.subarray(off, off + chunk));
        if (r.status === 200) { off = r.body.received; tries = 0; }
        else if (r.status === 409 && typeof r.body.expect === 'number') off = r.body.expect;        // an answer was lost
        else if (r.status === 429) await sleep(1000 * (r.body.retry_in || 1));                        // BLE busy: wait
        else if (r.status === 0 || r.status >= 500) { if (++tries > 4) throw new Error(r.body.error || 'the gateway stopped answering'); await sleep(1500); }
        else throw new ApiError(r.status, r.body);
        S.fwSending.received = off;
        onProgress(off, buf.length);
      }
      onProgress(buf.length, buf.length, true);
      await api('/fw/finish', {});
    } finally {
      S.fwSending = null;
    }
  }

  // After a reboot: wait for the gateway to answer again, then reload the page (a new login: sessions
  // live in RAM). The page says what is going on meanwhile.
  function awaitReboot(what, title, back, into) {
    stopPoll();
    const started = Date.now();
    let wentAway = false;
    const card = h('div.card.fw-reboot', h('div.spin'), h('div', h('div.t', 'Restarting…'),
      h('div.help', what + (S.session && S.session.board === 'rpi-zero2w' ? ' The page reloads by itself once the gateway is back (a few seconds: only its service restarts).'
        : ' The page reloads by itself once the gateway is back (usually 10-20 s); log in again then.'))));
    // (1.15.5) drawn into the page being built when the firmware page finds it restarting (the view was replaced by
    // that page right after, so the card was never seen: an empty page until F5)
    if (into) add(into, card);
    else { const view = $('#view'); view.textContent = ''; view.appendChild(h('div', card)); }
    setTitle(title || 'Firmware', badge('Restarting', 'info'));
    const tick = async () => {
      let up = false;
      // (1.15.5) any answer means it is back: the session lived in RAM, so /api/session answers 401 after a restart
      // (r.ok never came); and a request on the dead keep-alive socket can hang for minutes, so each try times out
      const ac = typeof AbortController === 'function' ? new AbortController() : null;
      const to = ac ? setTimeout(() => ac.abort(), 4000) : 0;
      try { const r = await fetch('/api/session?t=' + Date.now(), { cache: 'no-store', credentials: 'same-origin', signal: ac ? ac.signal : undefined }); up = r.status > 0; } catch (e) { up = false; }
      clearTimeout(to);
      if (!up) wentAway = true;
      if (up && (wentAway || Date.now() - started > 20000)) {
        const sso = ssoBack();
        if (sso) { location.replace(sso + '&to=' + encodeURIComponent(String(back || '#/firmware').replace(/^#/, ''))); return; }
        location.hash = back || '#/firmware'; location.reload(); return;
      }
      if (Date.now() - started > 180000) { add(card, banner('warn', 'alert', 'The gateway has not come back in 3 minutes. Check its power and the serial console (fw).')); return; }
      setTimeout(tick, 2000);
    };
    setTimeout(tick, 3000);
  }

  function fwStateBadge(f, newer) {
    if (f.state === 'pending_verify') return badge('On trial', 'warn');
    if (f.state === 'receiving' || f.state === 'verifying') return badge('Updating', 'info');
    if (f.state === 'rebooting') return badge('Restarting', 'info');
    if (newer) return badge('Update available', 'info');
    return badge('Up to date', 'ok');
  }

  async function firmwarePage(page, token) {
    const f = await api('/fw');
    if (token !== S.pageToken) return;
    page.classList.add('fw-page');
    if (f.state === 'rebooting' && !S.fwSending) { awaitReboot('The gateway is restarting into another firmware.', undefined, undefined, page); return; }
    const run = f.running || {}, oth = f.other;
    const mine = (f.offer || []).filter((o) => o.chip === run.chip && sameBoard(o.board, run.board)).sort((a, b) => vcmp(b.version, a.version));
    const newest = mine.find((o) => vcmp(o.version, run.version) > 0);
    setTitle('Firmware', fwStateBadge(f, newest));
    const busy = f.state !== 'idle';
    // (Pico) one program in its 4 MB: no slot to go back to - what is checked, and the way back over BOOTSEL
    if (run.board === 'rpi-pico2w') page.appendChild(h('div.card', h('h2', icon('shield'), 'Updates on the Pico 2 W'),
      h('div.help', 'An update is checked whole before anything is written: its chip and board, its SHA-256, the compressed program end to end ' +
        '(size, CRC-32, the program\'s start). Then the OTA bootloader writes it at the restart. Its 4 MB hold one program, so there is no ' +
        'automatic way back: should a firmware not start, recover over BOOTSEL - hold the BOOTSEL button, plug it in and copy the UF2 onto the ' +
        'RP2350 drive (ZIGMon: Flash a new ESP → A Raspberry Pi Pico 2 W). Its settings stay.')));

    // ---- the trial, the last outcome, an update in progress ----
    if (f.state === 'pending_verify') {
      const left = h('b', dur(f.pending_left || 0));
      const keep = h('button.primary', { onclick: () => withBusy(keep, async () => { await api('/fw/mark-valid', {}); toast('Firmware ' + run.version + ' kept', 'ok'); render(); }) }, icon('check'), 'Keep this version');
      const back = h('button', { onclick: async () => {
        if (!await confirmSheet('Roll back now?', 'The gateway restarts into ' + (oth && oth.version ? oth.version : 'the previous firmware') + ' and marks ' + run.version + ' as failed.', 'Roll back', 'danger')) return;
        withBusy(back, async () => { await api('/fw/rollback', {}); awaitReboot('Going back to ' + (oth && oth.version ? oth.version : 'the previous firmware') + '.'); });
      } }, icon('refresh'), 'Roll back now');
      page.appendChild(h('div.card.fw-trial', h('div.fw-trial-head', h('div.fw-trial-ic', icon('shield')), h('div',
        h('div.t', 'Firmware ' + run.version + ' is on trial'),
        h('div.help', 'It confirms itself once Wi-Fi and HTTPS have run for 10 s, or when ZIGMon calls. If it is not confirmed, the gateway goes back to ' + (oth && oth.version ? oth.version : 'the previous firmware') + ' in ', left, '.'))),
        foot(back, keep)));
      const t0 = Date.now(), base = f.pending_left || 0;
      const tick = () => { if (token !== S.pageToken) return; const l = Math.max(0, base - Math.round((Date.now() - t0) / 1000)); left.textContent = dur(l); if (l) setTimeout(tick, 1000); };
      setTimeout(tick, 1000);
    } else if (f.last && f.last.msg && !busy) {
      page.appendChild(banner(f.last.ok ? 'ok' : 'crit', f.last.ok ? 'check' : 'alert', h('b', f.last.ok ? 'Last update: ' : 'Last update failed: '), f.last.msg,
        f.last.at ? h('span.dim', ' · ' + ago(f.last.at)) : null));
    }
    if (f.update && (f.state === 'receiving' || f.state === 'verifying')) page.appendChild(progressCard(f, token));

    // ---- the two partitions ----
    // (1.3.0) one footer for both cards: Download at the left (full size, as the actions to its right)
    const fwDl = (label) => h('div.left', dlButton('Download', { what: 'image', label }, false, '.fw-dl'));
    // (Pi) the Raspberry Pi: two slots of a program (app0: the installed one in /opt/zigmon-gw, or a file; app1: a file)
    const piFw = run.chip === 'linux';
    const slotWhere = (p) => p === 'app1' ? '/var/lib/zigmon-gw/fw/app1' : 'the installed program (/opt/zigmon-gw) or /var/lib/zigmon-gw/fw/app0';
    const runCard = h('div.card', h('h2', icon('chip'), 'Running', h('span.right', badge(f.state === 'pending_verify' ? 'On trial' : 'Confirmed', f.state === 'pending_verify' ? 'warn' : 'ok'))),
      h('div.fw-ver', run.version), h('div.dim.small', piFw ? 'Raspberry Pi Zero 2 W · protocol ' + (run.protocol || 1)
        : chipName(run.chip) + (run.board && run.board !== 'generic' ? ' · ' + run.board : '') + ' · protocol ' + (run.protocol || 1)),
      h('div.gap'),
      kv(piFw ? [['Built', built(run.build)], ['Slot', h('span', h('span.mono', run.partition || '?'), h('span.dim.small', ' · ' + slotWhere(run.partition)))],
        ['Rollback', 'an update starts on trial: confirmed once it runs, else the previous version starts again (also after 3 failed starts)']]
        : [['Built', built(run.build)], ['Partition', h('span.mono', run.partition || '?')],
        ['Rollback', f.rollback === 'bootloader' ? 'by the bootloader' : 'by an NVS flag (fallback)'], ['Largest image', f.max_size ? bytes(f.max_size) : 'no OTA partition']]),
      run.partition ? foot(fwDl(run.partition)) : null);
    let othCard;
    if (!oth) {
      othCard = h('div.card', h('h2', icon('box'), 'Other partition'), h('div.empty', icon('alert'), 'This partition scheme has no second app partition, so the gateway cannot update itself. Build with a scheme that has OTA (Tools › Partition Scheme), the same one every time.'));
    } else if (oth.foreign) {
      // (1.3.0) another firmware (SLZB OS, left there by its own web flasher): our next update overwrites it
      const mb = oth.image ? (oth.image / 1048576).toFixed(1) + ' MB' : '';
      const ver = oth.foreign_version || oth.version || 'another firmware';
      const boot = h('button', { disabled: busy, onclick: async () => {
        if (!await confirmSheet('Boot the other firmware?', 'The gateway restarts into ' + ver + ' in ' + oth.partition + '. This firmware stays in ' + (run.partition || 'its slot') +
          ': to come back, flash it from the other firmware (its web page, "custom firmware") or over USB. ZIGMon loses this gateway until then.', 'Boot it', 'danger')) return;
        withBusy(boot, async () => { await api('/fw/boot-other', { confirm: true }); awaitReboot('Starting ' + ver + '.'); });
      } }, icon('power'), 'Boot the other firmware');
      othCard = h('div.card.fw-foreign', h('h2', icon('box'), 'Other partition', h('span.right', badge('Another firmware', 'warn'))),
        h('div.fw-ver', ver), h('div.dim.small', 'not ZIGMon\'s gateway firmware (no ZGWFW1 marker)'),
        banner('warn', 'alert', h('b', 'The other slot holds another firmware' + (mb ? ' (' + mb + ')' : '') + '. '), 'The next update overwrites it. Download it first to keep a copy, or boot it to go back to it without USB while it is still there.'),
        kv([['Partition', h('span.mono', oth.partition || '?')], ['Image', oth.image ? bytes(oth.image) : '']]),
        foot(fwDl(oth.partition), boot));
    } else {
      const valid = oth.valid && oth.version;
      const rb = valid && f.state !== 'pending_verify' ? h('button', { disabled: busy, onclick: async () => {
        const older = vcmp(oth.version, run.version) < 0;
        if (!await confirmSheet('Roll back to ' + oth.version + '?', 'The gateway restarts into the firmware in ' + oth.partition + (older ? ' (older than the running ' + run.version + ')' : '') + '. It goes through the same trial: confirmed once it runs, else back to ' + run.version + '. Settings stay.', 'Roll back', 'primary')) return;
        withBusy(rb, async () => { await api('/fw/rollback', {}); awaitReboot('Rolling back to ' + oth.version + '.'); });
      } }, icon('refresh'), 'Roll back to ' + oth.version) : null;
      othCard = h('div.card', h('h2', icon('box'), piFw ? 'Previous version' : 'Other partition', h('span.right', badge(valid ? 'Valid' : oth.version ? 'Not bootable' : 'Empty', valid ? 'ok' : oth.version ? 'crit' : 'plain'))),
        h('div.fw-ver' + (valid ? '' : '.dim'), oth.version || '—'), h('div.dim.small', valid ? (piFw ? 'kept for a rollback' : 'the previous firmware, kept for a rollback') : oth.version ? 'it failed its trial, or does not verify' : piFw ? 'none yet: the first update goes here' : 'nothing installed there yet'),
        h('div.gap'),
        kv([['Built', oth.build ? built(oth.build) : ''], [piFw ? 'Slot' : 'Partition', h('span.mono', oth.partition || '?')]]),
        valid || rb ? foot(valid ? fwDl(oth.partition) : null, rb) : null);
    }
    add(page, h('div.grid.g2', runCard, othCard));

    // ---- what ZIGMon offers ----
    const check = h('button.small', { onclick: () => withBusy(check, async () => { await render(); toast(mine.length ? mine.length + ' version' + (mine.length === 1 ? '' : 's') + ' offered by ZIGMon' : 'ZIGMon offers nothing yet', 'ok'); }) }, icon('refresh'), 'Check for updates');
    page.appendChild(section('Updates from ZIGMon', check));
    if (f.request) {
      page.appendChild(reqBanner(f.request, 'Install of ' + f.request.version, {
        help: 'ZIGMon installs it if it allows install requests from gateways (Settings › Devices › ESP32 gateways); you can follow it here.',
        again: (b) => withBusy(b, async () => { await api('/fw/request/again', {}); toast('Asked ZIGMon again', 'ok'); render(); }),
        cancel: (b) => withBusy(b, async () => { await api('/fw/request/cancel', {}); render(); }) }));
    }
    if (!mine.length) {
      page.appendChild(h('div.empty', icon('cloud'), h('div', 'ZIGMon has not offered any version yet.'),
        h('div.help', { style: 'margin-top:6px' }, 'ZIGMon sends the versions in its firmware repository after it connects, and whenever the repository changes. Or upload a file below.')));
    } else {
      const list = h('div.list.fw-offer');
      for (const o of mine) {
        const c = vcmp(o.version, run.version);
        const rel = c > 0 ? badge('Newer', 'info') : c < 0 ? badge('Older', 'warn') : badge('Installed', 'ok');
        const asked = f.request && f.request.version === o.version;
        const btn = c === 0 ? null : h('button' + (c > 0 ? '.primary' : ''), { disabled: busy || asked, onclick: async () => {
          if (c < 0 && !await confirmSheet('Downgrade to ' + o.version + '?', o.version + ' is older than the running ' + run.version + '. Settings stay, but a setting the older version does not know is ignored by it.', 'Ask ZIGMon to downgrade', 'danger')) return;
          withBusy(btn, async () => { await api('/fw/request', { version: o.version }); toast('Asked ZIGMon to install ' + o.version, 'ok'); render(); });
        } }, icon(asked ? 'check' : c > 0 ? 'play' : 'refresh'), asked ? 'Asked' : c > 0 ? 'Install' : 'Downgrade');
        list.appendChild(h('div.item.fw-item', h('div.fw-item-main',
          h('div.row', h('span.t', o.version), rel, h('span.s', built(o.build) + ' · ' + bytes(o.size))),
          o.notes ? h('div.fw-notes', o.notes) : null,
          h('div.s.mono', 'SHA-256 ' + o.sha256.slice(0, 16) + '…')), btn));
      }
      page.appendChild(list);
    }

    // ---- (1.1.0) straight from GitHub ----
    let gh = null;
    try { gh = await api('/fw/github'); } catch (e) { gh = null; }
    if (token !== S.pageToken) return;
    if (gh) ghSection(page, gh, run, busy, token);

    // ---- upload a file ----
    page.appendChild(section('Upload a firmware file'));
    page.appendChild(uploadCard(f, run, busy));
    if (busy) startPoll(() => { if (!S.fwSending) render(); }, 1500);
    else if (f.state === 'pending_verify') startPoll(() => render(), 5000);
    else if (f.request) startPoll(() => render(), 3000);   // ZIGMon picks it up: follow it
  }

  // (1.1.0) Updates from GitHub (PROTOCOL.md 12): off by default; the gateway fetches firmware.json, checks the
  // release key's signature over it, and streams the image for its chip into the other partition itself.
  function ghSection(page, g, run, busy, token) {
    const working = g.state !== 'idle';
    const check = h('button.small', { disabled: !g.enabled || working || busy, onclick: () => withBusy(check, async () => {
      await api('/fw/github/check', {});
      render();
    }) }, icon('refresh'), 'Check GitHub');
    page.appendChild(section('Updates from GitHub', check));
    const sw = h('input', { type: 'checkbox', checked: !!g.enabled, disabled: working });
    sw.addEventListener('change', () => withBusy(null, async () => {
      try { await api('/fw/github/settings', { github: sw.checked }); toast('Updates from GitHub ' + (sw.checked ? 'on' : 'off'), 'ok'); } catch (e) { sw.checked = !sw.checked; throw e; }
      render();
    }));
    const card = h('div.card.fw-gh', switchFld(sw, 'Updates from GitHub', 'The gateway checks and installs new firmware from GitHub by itself. firmware.json must carry the ZIGMon release key’s signature, which this firmware checks before it installs anything; the image must then be exactly the one it describes.'));
    if (!g.available) add(card, banner('warn', 'alert', 'This firmware was built on a core without the certificate bundle: updates from GitHub cannot work.'));
    if (g.enabled) {
      if (g.state === 'checking') add(card, h('div.fw-gh-state', h('div.spin'), h('span', 'Checking GitHub…')));
      if (g.state === 'downloading') {
        const p = g.progress || {}, pct = p.size ? Math.min(100, Math.round(p.received * 100 / p.size)) : 0;
        add(card, h('div.fw-sending', h('div.mem-row', h('span', 'Downloading from GitHub'), h('b', bytes(p.received || 0) + ' of ' + bytes(p.size || 0) + ' · ' + pct + '%')),
          h('div.fw-bar', h('i', { style: 'width:' + Math.max(2, pct) + '%' }))));
      }
      const l = g.latest;
      if (l && l.for_this_chip) {
        const c = vcmp(l.version, run.version);
        const rel = c > 0 ? badge('Newer', 'info') : c < 0 ? badge('Older', 'warn') : badge('Installed', 'ok');
        const btn = c === 0 ? null : h('button' + (c > 0 ? '.primary' : ''), { disabled: busy || working, onclick: async () => {
          const down = c < 0;
          if (!await confirmSheet((down ? 'Downgrade to ' : 'Install ') + l.version + ' from GitHub?',
            (down ? l.version + ' is older than the running ' + run.version + '. A setting the older version does not know is ignored by it. ' : '') +
            'The gateway downloads ' + bytes(l.size) + ', checks it against the signed firmware.json and restarts into it on trial (back to ' + run.version + ' if it does not come up).',
            down ? 'Downgrade' : 'Install', down ? 'danger' : 'primary')) return;
          withBusy(btn, async () => { await api('/fw/github/install', { downgrade: down }); toast('Downloading ' + l.version + ' from GitHub', 'ok'); render(); });
        } }, icon(c > 0 ? 'play' : 'refresh'), c > 0 ? 'Install' : 'Downgrade');
        add(card, h('div.list.fw-offer', h('div.item.fw-item', h('div.fw-item-main',
          h('div.row', h('span.t', l.version), rel, badge('Signed', 'ok'), h('span.s', built(l.build) + ' · ' + bytes(l.size))),
          h('div.s', 'on GitHub' + (l.checked_ago !== undefined ? ', checked ' + (l.checked_at ? ago(l.checked_at) : dur(l.checked_ago) + ' ago') : '')),
          h('div.s.mono', 'SHA-256 ' + String(l.sha256 || '').slice(0, 16) + '…')), btn)));
      } else if (l) {
        add(card, banner('warn', 'alert', run.chip === 'linux' ? 'GitHub has ' + l.version + ': this release has no Raspberry Pi package yet.'
          : 'GitHub has ' + l.version + ', but no build of it for ' + chipName(run.chip) + '.'));
      } else if (!working && !g.error) {
        add(card, h('div.empty', icon('cloud'), h('div', 'Not checked yet.'), h('div.help', { style: 'margin-top:6px' }, 'Check GitHub shows the newest version there and whether it is newer than ' + run.version + '.')));
      }
      // the same words once: "no build for this chip" is the yellow line above already
      if (g.error && !working && !(l && !l.for_this_chip)) add(card, banner('crit', 'alert', h('b', 'GitHub: '), g.error, g.error_at ? h('span.dim', ' · ' + ago(g.error_at)) : null));
      // the source: the ZIGMon repository unless changed
      const url = textIn(g.url, { type: 'url', maxlength: 160, placeholder: g.default_url });
      const save = h('button.small', { onclick: () => withBusy(save, async () => { await api('/fw/github/settings', { github_url: url.value.trim() || 'default' }); toast('Source saved', 'ok'); render(); }) }, 'Save');
      const dflt = g.url === g.default_url ? null : h('button.small', { onclick: () => withBusy(dflt, async () => { await api('/fw/github/settings', { github_url: 'default' }); render(); }) }, 'Default');
      add(card, h('details.fw-gh-src', h('summary', 'Source: ', g.url === g.default_url ? 'the ZIGMon repository (esp32/dist on main)' : h('span.mono.small', g.url)),
        fld('Folder with firmware.json', url, 'https://, ending in /. Default: ' + g.default_url), foot(dflt, save)));
    }
    page.appendChild(card);
    if (working) startPoll(() => render(), 1500);
  }

  function progressCard(f, token) {
    const u = f.update, pct = u.size ? Math.min(100, Math.round(u.received * 100 / u.size)) : 0;
    const bar = h('i', { style: 'width:' + Math.max(2, pct) + '%' });
    const card = h('div.card.fw-progress', h('h2', icon('cloud'), 'Installing ' + u.version + (u.downgrade ? ' (a downgrade)' : ''),
      h('span.right', badge(f.state === 'verifying' ? 'Verifying' : 'Receiving', 'info'))),
      h('div.mem-row', h('span', 'from ' + (u.by === 'web' ? 'this web UI' : u.by === 'github' ? 'GitHub' : 'ZIGMon')), h('b', bytes(u.received) + ' of ' + bytes(u.size) + ' · ' + pct + '%')),
      h('div.fw-bar', bar),
      h('div.help', f.state === 'verifying' ? 'Checking the SHA-256 and the image, then the gateway restarts into it.' : 'Keep the gateway powered. Its locks still work meanwhile; an update stalls while a BLE job runs.'));
    if (u.by !== 'web' || !S.fwSending) {
      const ab = h('button.small', { onclick: async () => {
        if (!await confirmSheet('Abort the update?', 'The gateway keeps running ' + f.running.version + '; the partial image is discarded.', 'Abort', 'danger')) return;
        withBusy(ab, async () => { await api('/fw/abort', {}); render(); });
      } }, icon('x'), 'Abort');
      add(card, foot(ab));
    }
    return card;
  }

  function uploadCard(f, run, busy) {
    const pi = run && run.chip === 'linux';
    const inp = h('input', { type: 'file', accept: '.bin,application/octet-stream', hidden: true });
    const zone = h('label.fw-drop', icon('upload'), h('div.t', pi ? 'Drop the Raspberry Pi package here' : 'Drop ZigmonGateway.ino.bin here'), h('div.s', 'or click to choose the file'), inp);
    const detail = h('div.fw-detail');
    const card = h('div.card', h('h2', icon('upload'), 'Install from a file'), zone, detail,
      pi ? h('div.help', { style: 'margin-top:14px' }, 'The file ', h('code', 'ZigmonGateway-<version>-linux-rpi-zero2w.bin'), ' of a release (on GitHub, or ', h('code', 'linux/pi/zigmon-gw'),
        ' from an install bundle). It goes into the other slot and starts on trial; if it does not come up, the previous version starts again.')
        : h('div.help', { style: 'margin-top:14px' }, 'In Arduino IDE: Sketch › Export Compiled Binary, then take ', h('code', 'build/esp32.esp32.esp32s3/ZigmonGateway.ino.bin'),
        ' - not the .merged, .bootloader or .partitions file. Keep the same partition scheme as the one the gateway was flashed with.'));
    if (busy) { zone.classList.add('off'); inp.disabled = true; }
    const pick = async (file) => {
      clear(detail);
      if (!file) return;
      const buf = new Uint8Array(await file.arrayBuffer());
      const info = inspectImage(buf, run.chip, run.board);
      if (f.max_size && buf.length > f.max_size) info.problems.push('It is ' + bytes(buf.length) + '; the app partition holds ' + bytes(f.max_size) + '.');
      const rows = [['File', file.name], ['Size', bytes(buf.length)]];
      if (info.version) rows.push(['Version', h('b', info.version)], ['Chip', chipName(info.chip)], ['Board', info.board], ['Built', built(info.build)]);
      const shaCell = h('span.mono.small', 'computing…');
      rows.push(['SHA-256', shaCell]);
      add(detail, [h('div.gap'), kv(rows)]);
      let sha = '';
      try { sha = await sha256Hex(buf); shaCell.textContent = sha; } catch (e) { shaCell.textContent = e.message; info.problems.push(e.message); }
      if (info.problems.length) { add(detail, banner('crit', 'alert', info.problems[0])); return; }
      const c = vcmp(info.version, run.version);
      info.downgrade = c < 0;
      if (c < 0) add(detail, banner('warn', 'alert', info.version + ' is older than the running ' + run.version + ': a downgrade. Settings stay.'));
      if (c === 0) add(detail, banner('info', 'info', run.version + ' is the version running now: it is installed again.'));
      const bar = h('i', { style: 'width:0%' }), pctEl = h('b', '');
      const prog = h('div.fw-sending', { hidden: true }, h('div.mem-row', h('span', 'Sending to the gateway'), pctEl), h('div.fw-bar', bar));
      const go = h('button.primary', { onclick: async () => {
        if (c < 0 && !await confirmSheet('Downgrade to ' + info.version + '?', 'The gateway goes from ' + run.version + ' back to ' + info.version + '. A setting the older firmware does not know is ignored by it.', 'Downgrade', 'danger')) return;
        go.disabled = true; zone.classList.add('off'); prog.hidden = false; cancel.hidden = false;
        // nothing else on the page while it is sent (Install / Roll back would only be refused)
        const others = [...document.querySelectorAll('#view button')].filter((b) => !detail.contains(b) && !b.disabled);
        others.forEach((b) => { b.disabled = true; });
        prog.scrollIntoView({ block: 'center', behavior: 'smooth' });
        window.onbeforeunload = () => 'The firmware is still being sent.';
        try {
          await sendImage(file, buf, info, sha, (n, total, done) => {
            const p = Math.round(n * 100 / total);
            bar.style.width = p + '%';
            pctEl.textContent = done ? 'checking the image…' : bytes(n) + ' of ' + bytes(total) + ' · ' + p + '%';
          });
          window.onbeforeunload = null;
          awaitReboot('Firmware ' + info.version + ' is installed; the gateway restarts into it and tries it for up to 2 minutes.');
        } catch (e) {
          window.onbeforeunload = null;
          go.disabled = false; zone.classList.remove('off'); prog.hidden = true; cancel.hidden = true;
          others.forEach((b) => { b.disabled = false; });
          fail(e);
          if (e.body && e.body.downgrade_required) toast('Choose Downgrade to install an older version', 'crit');
        }
      } }, icon('play'), c < 0 ? 'Downgrade to ' + info.version : 'Install ' + info.version);
      const cancel = h('button', { hidden: true, onclick: () => { if (S.fwSending) S.fwSending.cancel = true; } }, 'Cancel');
      add(detail, [prog, foot(cancel, go)]);
    };
    inp.addEventListener('change', () => pick(inp.files[0]));
    zone.addEventListener('dragover', (e) => { e.preventDefault(); if (!inp.disabled) zone.classList.add('over'); });
    zone.addEventListener('dragleave', () => zone.classList.remove('over'));
    zone.addEventListener('drop', (e) => { e.preventDefault(); zone.classList.remove('over'); if (!inp.disabled && e.dataTransfer.files[0]) pick(e.dataTransfer.files[0]); });
    return card;
  }

  // ---- Module pages (generic) ---------------------------------------------------------------------------------------
  const ACT = {
    open: { icon: 'open', label: 'Open', verb: 'Opening' },
    unlock: { icon: 'unlock', label: 'Unlock', verb: 'Unlocking' },
    lock: { icon: 'lock', label: 'Lock', verb: 'Locking' },
    refresh: { icon: 'refresh', label: 'Refresh', verb: 'Refreshing' },
    on: { icon: 'power', label: 'On', verb: 'Switching on' },
    off: { icon: 'power', label: 'Off', verb: 'Switching off' },
    toggle: { icon: 'switch', label: 'Toggle', verb: 'Toggling' },
    press: { icon: 'bolt', label: 'Press', verb: 'Pressing' },
  };
  const PROBLEM = {
    wrong_key: 'Wrong sign key: the lock rejected it (TX_SIGN_INVALID). Edit the lock and paste its ble_sign_key again, or import it from your account.',
    not_found: 'Not found nearby: is the lock in range (5-10 m) and is the serial number right?',
    connect: 'Could not connect: out of range, or the Yeelock app on a phone holds the connection.',
    protocol: 'The lock answered unexpectedly. See the log on the System page.',
  };

  // ---- the Status LED page (1.0.2): a control card per LED instead of a card per entity --------------------
  const LED_RGB = { white: '#eef2f8', red: '#ff3b30', green: '#30d158', blue: '#2f6bff', yellow: '#ffd60a', cyan: '#32d7f0', magenta: '#e040fb', orange: '#ff8a1f' };
  const LED2_HELP = {
    off: 'Dark, always (even for Identify).',
    on: 'Lit.',
    status: 'Slow blink: Wi-Fi connecting · a flash: a BLE job · fast blink: an error · steady: all well.',
    identify: 'Dark; it blinks along when Identify runs.',
  };
  const MODULE_VIEWS = {
    // the settings these cards control themselves (a Settings form below would have any others)
    led: { keys: ['pin', 'mode', 'brightness', 'color', 'test', 'pin2', 'pin2_active_low', 'mode2', 'link_mode'], draw: ledView },
    // (1.1.0) pages of their own: the list, its learn scan, the scanner's state; the settings form below
    blesense: { keys: [], page: sensorsPage, draw: sensorsDraw, refresh: viewRefresh, poll: 3000 },
    blepresence: { keys: [], page: presencePage, draw: presenceDraw, refresh: viewRefresh, poll: 2000 },
    // (1.1.0) these draw every setting themselves (the lists are ZIGMon's remote configuration's)
    ir: { all: true, draw: (ctx) => irView(ctx) },
    rf433: { all: true, draw: (ctx) => rfView(ctx) },
    // (1.2.0) the remotes, their lights and keys, Detect / Sniff (lrView)
    lightremote: { all: true, draw: (ctx) => lrView(ctx), refresh: lrRefresh, poll: 2500 },
    // (1.3) the generic modules: their settings and lists drawn here, the state polled every 2 s
    // (a poll patches the live cards only - live13Refresh; the forms stay as the user left them)
    gpio: { all: true, draw: (ctx) => gpioView(ctx), refresh: live13Refresh },
    i2c: { all: true, draw: (ctx) => i2cView(ctx), refresh: live13Refresh, poll: 5000 },
    onewire: { all: true, draw: (ctx) => owView(ctx), refresh: live13Refresh, poll: 5000 },
    localrules: { all: true, draw: (ctx) => rulesView(ctx), refresh: live13Refresh, poll: 5000 },
    // (EFR32) its state, the firmware (install, restore Zigbee), the spectrum; the settings form below
    // (1.8.0) the SLZB-06U's CC2652P: what runs, the two modes and their images, the coordinator's bridge; settings below
    tiradio: { keys: [], page: tiPage, draw: tiDraw, refresh: tiRefresh, poll: 1500 },
    efr32radio: { keys: [], page: efrPage, draw: efrDraw, refresh: efrRefresh, poll: 1500, settings: (page, ctx, fields) => efrSettings(page, ctx, fields) },
    // (1.3.0) the Wi-Fi sniffer: tabs of live tables patched in place by a timer of its own (wsPage); drawn off too
    // (its Settings tab, the tracked devices), but switched as most modules are: /m/wifisniff/enabled (enabled: true)
    wifisniff: { all: true, enabled: true, page: wsPage, draw: () => {}, refresh: () => {}, poll: 60000 },
    // (1.11.0) the Bluetooth sniffer: the same kind of page (bzPage), drawn off too (its Settings tab)
    blesniff: { all: true, enabled: true, page: bzPage, draw: () => {}, refresh: () => {}, poll: 60000 },
    // (Pi) the Pirate Audio HAT: a reboot banner while config.txt waits for one, what works, the live buttons; settings below
    // (1.15.3) the deck: the layout ZIGMon pushed, drawn as its pages of live tiles (what the screens show)
    deck: { keys: [], page: deckWebPage, draw: () => {}, refresh: (ctx) => deckWebRefresh(ctx), poll: 2000 },
    // (PROTOCOL.md 26) the Core2's screen: ZIGMon's screens on it (status), its pages chosen as the HAT's; settings below
    screen: { keys: [], page: core2Page, draw: () => {}, refresh: (ctx) => core2Refresh(ctx), poll: 3000, settings: (page, ctx, fields) => core2Settings(page, ctx, fields) },
    pirateaudio: { keys: [], page: piratePage, draw: () => {}, refresh: (ctx) => pirateRefresh(ctx), poll: 1500, settings: (page, ctx, fields) => pirateSettings(page, ctx, fields) },
    // (PROTOCOL.md 19) the Bluetooth remote: its state, pairing, the hosts, a pad to try it; the settings form below
    // (1.5.0) the EFR32 radio's submodules
    zbmon: { keys: [], page: zbmonPage, draw: () => {}, refresh: zbmonRefresh, poll: 3000 },
    rfguard: { keys: [], page: rfguardPage, draw: () => {}, refresh: rfguardRefresh, poll: 2000 },
    gpower: { keys: [], page: gpowerPage, draw: () => {}, refresh: gpowerRefresh, poll: 1000 },
    blelr: { keys: [], page: blelrPage, draw: () => {}, refresh: blelrRefresh, poll: 3000 },
    radiohist: { keys: [], page: radiohistPage, draw: () => {}, refresh: radiohistRefresh, poll: 30000 },
    rangetest: { keys: [], page: rangetestPage, draw: () => {}, refresh: rangetestRefresh, poll: 700 },
    blehid: { keys: [], page: hidPage, draw: (ctx) => hidDraw(ctx, true), refresh: hidRefresh, poll: 2000 },
    // (1.12.0) audio: the output, what plays, Bluetooth (scan, pair, forget) or the I2S wiring, the input's level; the settings below
    audio: { keys: ['role', 'volume', 'bt_target'], page: audioPage, draw: () => {}, refresh: audioRefresh, poll: 1000 },
  };
  // (1.3.0) A board without a WS2812 (the SLZB-06Mg26U): its own LEDs, by name, at their fixed pins.
  const LINK_HELP = {
    link: 'Lit while the Ethernet cable has a link (the default).',
    off: 'Dark, always.', on: 'Lit.', status: LED2_HELP.status, identify: LED2_HELP.identify,
  };
  function ledBoardView(ctx) {
    const d = ctx.d, ss = d.states, sc = d.schema || {};
    const ent = (id) => d.entities.find((x) => x.id === id) || { id, name: id, actions: [] };
    const set = (eid, action, v) => sendCommand(ctx, ent(eid), action, v);
    clear(ctx.cards);
    const cards = [];
    for (const L of sc.board_leds || []) {
      const isLink = L.role === 'link';
      const mode = isLink ? ((ss['led.link'] || {}).value || d.settings.link_mode || 'link') : ((ss['led.red_mode'] || {}).value || d.settings.mode2 || 'off');
      const lit = isLink ? mode !== 'off' : mode !== 'off';
      const dot = h('span.led-dot' + (lit ? '.lit' : ''), { style: 'width:18px;height:18px' });
      if (lit) { const c = isLink ? '#30d158' : '#ff3b30'; dot.style.background = c; dot.style.setProperty('--glow', c + 'aa'); }
      const opts = isLink ? [['link', 'Link'], ['off', 'Off'], ['on', 'On'], ['status', 'Status'], ['identify', 'Identify']]
        : [['off', 'Off'], ['on', 'On'], ['status', 'Status'], ['identify', 'Identify']];
      const seg = segmented(opts, mode, (v) => isLink ? set('led.link', 'set', v) : set('led.red_mode', 'set', v));
      let foot = null;
      if (!isLink) {
        const identBtn = h('button', { type: 'button', onclick: () => withBusy(identBtn, async () => { await api('/system/identify', { seconds: 10 }); toast('Blinking for 10 s', 'ok'); ctx.refresh(true); }) }, icon('bolt'), 'Identify');
        const testBtn = h('button', { type: 'button' }, icon('play'), 'Test (3 s)');
        testBtn.addEventListener('click', () => withBusy(testBtn, async () => { await api('/m/led/x/test2', {}); toast('Blinking ' + L.name + ' for 3 s', 'ok'); }));
        foot = h('div.card-foot', h('div.left', identBtn), testBtn);
      }
      cards.push(h('div.card.ent.board-led',
        h('div.ent-head', h('div.ent-icon', dot),
          h('div', { style: 'min-width:0' }, h('div.ent-name', L.name), h('div.ent-sub', 'GPIO ' + L.pin + (L.active_low ? ' \u00b7 active low' : '') + ' \u00b7 single colour')),
          h('div.spacer'), badge(cap(mode), mode === 'off' ? 'plain' : 'ok')),
        h('div.field', { style: 'margin:0' }, h('span.lbl', 'Mode'), seg.el, h('div.help', (isLink ? LINK_HELP : LED2_HELP)[mode] || '')),
        foot));
    }
    if (!cards.length) cards.push(h('div.empty', icon('bolt'), 'This board has no LED of its own.'));
    add(ctx.cards, cards);
    add(ctx.cards, h('div.help', { style: 'grid-column:1/-1' }, 'No RGB LED on this board: LED1 shows the status, LED2 the Ethernet link. Holding the board button counts down on both (Board button module).'));
  }
  function ledView(ctx) {
    if ((ctx.d.schema || {}).rgb === false) return ledBoardView(ctx);
    const d = ctx.d, ss = d.states;
    const ent = (id) => d.entities.find((x) => x.id === id) || { id, name: id, actions: [] };
    const st = ss['led.status'] || {}, a = st.attrs || {};
    const mode = (ss['led.mode'] || {}).value || a.mode || 'off';
    const colour = a.color || 'white';
    const bright = Number((ss['led.brightness'] || {}).value || a.brightness || 32);
    const avail = st.available !== false && a.pin !== -1;
    const idLeft = a.identify || 0;
    const set = (eid, action, v) => sendCommand(ctx, ent(eid), action, v);
    clear(ctx.cards);

    // -- the RGB LED
    const dot = h('span.led-dot' + (mode !== 'off' ? '.lit' : ''));
    const glow = mode === 'manual' ? LED_RGB[colour] : mode === 'status' ? '#30d158' : '';
    if (glow) { dot.style.background = glow; dot.style.setProperty('--glow', glow + 'aa'); }
    const modeSeg = segmented([['off', 'Off'], ['status', 'Status'], ['manual', 'Manual']], mode, (v) => set('led.mode', 'set', v));
    const sw = h('div.swatches', Object.keys(LED_RGB).map((c) => h('button' + (mode === 'manual' && c === colour ? '.on' : ''),
      { type: 'button', title: cap(c), 'aria-label': cap(c), style: '--c:' + LED_RGB[c], onclick: () => set('led.color', 'set', c) })));
    const identBtn = h('button', { type: 'button', onclick: () => withBusy(identBtn, async () => {
      await api('/system/identify', { seconds: 10 });
      toast('Blinking for 10 s', 'ok');
      ctx.refresh(true);
    }) }, icon('bolt'), idLeft ? 'Identify · ' + idLeft + ' s' : 'Identify');
    const pinIn1 = h('input', { type: 'number', min: -1, max: 48, value: a.pin !== undefined ? a.pin : d.settings.pin, inputmode: 'numeric', 'aria-label': 'GPIO' });
    pinIn1.addEventListener('input', () => { ctx.dirty = true; });
    const savePin1 = h('button', { type: 'button' }, 'Save pin');
    savePin1.addEventListener('click', () => withBusy(savePin1, async () => {
      const n = pinIn1.value === '' ? -1 : Number(pinIn1.value);
      await api('/m/led/settings', { pin: n, test: n >= 0 ? 'white' : '' });
      ctx.dirty = false;
      toast(n < 0 ? 'Status LED: no pin' : 'Status LED on GPIO ' + n + ': white for 3 s', 'ok');
      await ctx.refresh(true);
    }));
    const test1 = h('button', { type: 'button' }, icon('play'), 'Test (3 s)');
    test1.addEventListener('click', () => withBusy(test1, async () => {
      const c = mode === 'manual' ? colour : 'white';
      await api('/m/led/settings', { test: c });
      toast('Showing ' + c + ' for 3 s on GPIO ' + a.pin, 'ok');
    }));
    const modeBadge = !avail ? badge('No pin', 'warn') : mode === 'off' ? badge('Off', 'plain') : mode === 'status' ? badge('Status', 'ok') : badge(cap(colour), 'info');
    const rgb = h('div.card.ent',
      h('div.ent-head', h('div.ent-icon', dot),
        h('div', { style: 'min-width:0' }, h('div.ent-name', 'Status LED'), h('div.ent-sub', avail ? 'RGB (WS2812) on GPIO ' + a.pin : 'RGB (WS2812): no pin set')),
        h('div.spacer'), modeBadge),
      avail ? null : banner('warn', 'alert', 'No LED pin is set: enter its GPIO below (48 on most S3 boards, 38 on some).'),
      disableAll(h('div', h('div.field', h('span.lbl', 'Mode'), modeSeg.el, h('div.help', mode === 'status' ? 'Green: all well · blue blink: Wi-Fi connecting · white pulse: pairing · amber: a job failed · red: HTTPS down.' : mode === 'manual' ? 'The colour below, or one set from ZIGMon.' : 'Dark, except while Identify runs.')),
        h('div.field', h('span.lbl', 'Colour'), sw, h('div.help', 'Picking a colour switches to Manual.')),
        h('div.field', { style: 'margin:0' }, h('span.lbl', 'Brightness'), slider(1, 255, 1, bright, (v) => set('led.brightness', 'set', v), ctx),
          h('div.help', 'Scales every colour and signal; 32 is plenty indoors.'))), !avail),
      h('div.pin-row', h('label.field', h('span', 'GPIO'), pinIn1), h('div.help', { style: 'margin:0;align-self:center' }, '48 on most S3 boards, 38 on some; -1 = none.'), savePin1),
      h('div.card-foot', h('div.left', disableAll(identBtn, !avail)), disableAll(test1, !avail)));

    // -- the second LED: a plain GPIO
    const rs = ss['led.red'] || {}, ra = rs.attrs || {};
    const pin2 = ra.pin !== undefined ? ra.pin : d.settings.pin2 !== undefined ? d.settings.pin2 : -1;
    const low2 = ra.active_low !== undefined ? !!ra.active_low : !!d.settings.pin2_active_low;
    const mode2 = (ss['led.red_mode'] || {}).value || ra.mode || d.settings.mode2 || 'off';
    const has2 = pin2 >= 0;
    const finding = !!(ctx.find && ctx.find.running);
    const dot2 = h('span.led-dot' + (has2 && mode2 === 'on' ? '.lit' : ''), { style: 'width:18px;height:18px' });
    if (has2 && mode2 === 'on') { dot2.style.background = '#ff3b30'; dot2.style.setProperty('--glow', '#ff3b30aa'); }
    const tog = h('input.toggle', { type: 'checkbox', checked: has2 && mode2 !== 'off', disabled: !has2 || finding, title: 'On / off', 'aria-label': 'Second LED on or off' });
    tog.addEventListener('change', () => set('led.red', tog.checked ? 'on' : 'off'));
    const seg2 = segmented([['off', 'Off'], ['on', 'On'], ['status', 'Status'], ['identify', 'Identify']], has2 ? mode2 : '', (v) => set('led.red_mode', 'set', v));
    const pinIn = h('input', { type: 'number', min: -1, max: 48, value: pin2, inputmode: 'numeric', 'aria-label': 'GPIO' });
    const lowIn = h('input', { type: 'checkbox', checked: low2 });
    const markDirty = () => { ctx.dirty = Number(pinIn.value) !== pin2 || lowIn.checked !== low2; };
    pinIn.addEventListener('input', markDirty);
    lowIn.addEventListener('change', markDirty);
    const savePin = h('button', { type: 'button' }, 'Save pin');
    savePin.addEventListener('click', () => withBusy(savePin, async () => {
      const n = pinIn.value === '' ? -1 : Number(pinIn.value);
      await api('/m/led/settings', { pin2: n, pin2_active_low: lowIn.checked });
      ctx.dirty = false;
      toast(n < 0 ? 'Second LED: no pin' : 'Second LED on GPIO ' + n + (lowIn.checked ? ', active low' : ''), 'ok');
      await ctx.refresh(true);
    }));
    const testBtn = h('button', { type: 'button', disabled: !has2 || finding }, icon('play'), 'Test (3 s)');
    testBtn.addEventListener('click', () => withBusy(testBtn, async () => { await api('/m/led/x/test2', {}); toast('Blinking GPIO ' + pin2 + ' for 3 s', 'ok'); }));
    const findBtn = finding ? h('button.danger', { type: 'button' }, icon('x'), 'Stop finding') : h('button', { type: 'button' }, icon('search'), 'Find the pin');
    findBtn.addEventListener('click', () => withBusy(findBtn, () => ledFind(ctx, finding)));
    ctx.finderEl = h('div');
    const red = h('div.card.ent',
      h('div.ent-head', h('div.ent-icon', dot2),
        h('div', { style: 'min-width:0' }, h('div.ent-name', 'Second LED (GPIO)'),
          h('div.ent-sub', has2 ? 'GPIO ' + pin2 + ' · active ' + (low2 ? 'low' : 'high') : 'A plain LED on a GPIO: none set')),
        h('div.spacer'), tog),
      has2 ? null : banner('info', 'info', h('div', h('b', 'Often it cannot be switched. '),
        isC5() ? 'On the ESP32-C5 boards (the Waveshare ESP32-C5-WIFI6-KIT, the DevKitC-1) the red LEDs are the power LED and the charge LED: wired to the supply and the charger, and no GPIO reaches them. '
          : 'On most ESP32-S3 N16R8 boards the red LED is the power LED: wired to 3V3, lit whenever the board has power, and no GPIO reaches it. ',
        isC5() ? '' : 'Some clones have a user LED on GPIO 2 or 21. ', h('b', 'Find the pin'), ' blinks every free GPIO in turn so you can see.')),
      ctx.finderEl,
      h('div.field', { style: 'margin:0' }, h('span.lbl', 'Mode'), disableAll(seg2.el, !has2 || finding), h('div.help', has2 ? LED2_HELP[mode2] || '' : 'Set its GPIO first.')),
      h('div.pin-row', h('label.field', h('span', 'GPIO'), pinIn), h('label.field.switch', { style: 'margin:0' }, lowIn, h('span', 'Active low')), disableAll(savePin, finding)),
      h('div.help', { style: 'margin:0' }, isC5() ? '-1 = none. Strapping (2, 3, 25-28), flash/PSRAM (15-22), USB (13/14) and console (11/12) pins are refused, and so is the RGB LED\'s pin.'
        : '-1 = none. Strapping, flash/PSRAM (33-37), USB (19/20) and console pins are refused, and so is the RGB LED\'s pin.'),
      h('div.card-foot', h('div.left', findBtn), testBtn));
    disableAll(pinIn.parentNode, finding);
    disableAll(lowIn.parentNode, finding);
    add(ctx.cards, [rgb, red]);
    drawFinder(ctx);
  }
  async function ledFind(ctx, stop) {
    const r = await api('/m/led/x/find', stop ? { stop: true } : {});
    ctx.find = r;
    ctx.findSeen = !stop;
    ledView(ctx);
    if (!stop && r.running) pollFind(ctx);
  }
  async function pollFind(ctx) {
    if (ctx.findPolling) return;
    ctx.findPolling = true;
    try {
      while (ctx.token === S.pageToken) {
        await new Promise((res) => setTimeout(res, 400));
        const r = await api('/m/led/x/find').catch(() => null);
        if (!r) continue;
        const was = ctx.find && ctx.find.running;
        ctx.find = r;
        if (!r.running) break;
        if (!was) ledView(ctx); else drawFinder(ctx);
      }
    } finally {
      ctx.findPolling = false;
      if (ctx.token === S.pageToken) ledView(ctx);
    }
  }
  // The pin finder, live: the GPIO being blinked, how far it got, and what to do after.
  function drawFinder(ctx) {
    const el = ctx.finderEl, f = ctx.find;
    if (!el) return;
    clear(el);
    el.className = '';
    if (f && f.running) {
      el.className = 'finder';
      const pct = Math.round((f.index + 1) / f.count * 100);
      const pins = [];
      (f.pins || []).forEach((p, i) => { if (i) pins.push(' '); pins.push(i === f.index ? h('b', String(p)) : String(p)); });
      add(el, [h('div.now', h('span.blink'), h('div.gpio', String(f.pin), h('small', 'GPIO')),
        h('div', { style: 'min-width:0' }, h('div', { style: 'font-weight:600' }, 'Blinking GPIO ' + f.pin + ': is it the red LED?'),
          h('div.dim.small', (f.index + 1) + ' of ' + f.count + ' · 2 s each · about ' + Math.ceil((f.left_ms || 0) / 1000) + ' s left'))),
        h('div.ring', h('i', { style: 'width:' + pct + '%' })), h('div.pins', pins)]);
    } else if (ctx.findSeen) {
      el.className = 'finder done';
      add(el, [h('div', { style: 'font-weight:600' }, 'Every free GPIO has blinked.'),
        h('div.help', 'If the red LED blinked, note the GPIO shown at that moment, enter it below and save (tick Active low if it is lit while the pin is LOW). ',
          h('b', 'If none lit it, the red LED is the power LED and cannot be switched.'))]);
    }
  }

  // ---- (1.1.0) the BLE modules: sensors (blesense) and presence (blepresence) ---------------------------
  // Their pages poll their own module (items carry the signal and age) and draw cards of their own.
  async function viewRefresh(ctx, force) {
    const d = await api('/m/' + ctx.id).catch(() => null);
    if (!d || ctx.token !== S.pageToken) return;
    ctx.d = d;
    if (ctx.scanEl) drawScanLine(ctx);
    if (force || !interacting(ctx)) ctx.view.draw(ctx);
  }
  function drawScanLine(ctx) {
    const sc = (ctx.d.discover || {}).scan || {};
    clear(ctx.scanEl);
    const cont = sc.window >= sc.period;
    add(ctx.scanEl, [h('span.dot.' + (sc.scanning ? 'ok' : 'plain')), sc.scanning ? 'Listening' : 'Idle',
      ' · ', cont ? 'all the time' : sc.window + ' s every ' + sc.period + ' s',
      sc.packets !== undefined ? ' · ' + Number(sc.packets).toLocaleString() + ' packets' : '',
      // (1.3.0) how much of the radio the scan has: 40 % beside Wi-Fi, 100 % on Ethernet with Wi-Fi idle
      sc.duty_pct !== undefined ? h('span', { title: sc.duty_why === 'ethernet' ? 'Ethernet carries the gateway and Wi-Fi is idle: the scan has the radio to itself'
        : sc.duty_why === 'setting off' ? 'On Ethernet the scan could have the whole radio: switch on "Full radio time on Ethernet" in the settings below'
          : 'Wi-Fi shares the radio: the scan listens 40 ms of every 100' }, ' · radio ' + sc.duty_pct + ' %' + (sc.duty_why === 'ethernet' ? ' (Ethernet)' : '')) : null]);
  }
  function span(s) { return s < 60 ? s + ' s' : s % 60 === 0 && s < 3600 ? s / 60 + ' min' : dur(s); }
  function dbm(v) { return String(v).replace(/^-/, '\u2212') + ' dBm'; }
  function ageText(s) { return s === undefined || s === null ? 'not heard yet' : s < 5 ? 'just now' : s < 60 ? s + ' s ago' : dur(s) + ' ago'; }
  function fmtNum(v, d) { return v === null || v === undefined ? '-' : Number(v).toFixed(d).replace(/^-/, '\u2212'); }
  const QTY = [
    ['humidity', 'Humidity', '%', 0], ['battery', 'Battery', '%', 0], ['voltage', 'Voltage', 'V', 2], ['moisture', 'Moisture', '%', 0],
    ['conductivity', 'Fertility', 'µS/cm', 0], ['illuminance', 'Light', 'lx', 0]];
  const FORMAT_HINT = 'LYWSD03MMC with ATC1441 or PVVX firmware, MiJia (MiBeacon, also encrypted with its bindkey), SwitchBot Meter / Plus / Outdoor, Govee H5074 / H5075 / H5101 / H5102 / H5177 / H5179, Mi Flora, BTHome v2 (Shelly BLU: H&T, Door/Window, Motion, Button, Wall Switch; also encrypted with its key).';

  const HALF = ['major', 'minor', 'threshold', 'away'];   // side by side in the BLE forms
  // A sheet with a form drawn from FIELDs; onSave(data) saves (throws to keep it open).
  function formSheet(title, lead, fields, values, editing, onSave, tweak) {
    openSheet((p, close) => {
      const form = h('form.pair-grid');
      for (const f of fields) {
        if (editing && f.create_only) continue;
        const el = fieldEl(f, values[f.key], editing ? 'edit' : 'new');
        if (!HALF.includes(f.key)) el.classList.add('wide');
        form.appendChild(el);
      }
      const save = h('button.primary', { type: 'submit' }, editing ? 'Save' : 'Add');
      add(form, h('div.actions.wide', h('button', { type: 'button', onclick: close }, 'Cancel'), save));
      add(p, [h('h2', title), lead ? h('p.lead', lead) : null, form]);
      if (tweak) tweak(form);
      form.addEventListener('submit', (e) => {
        e.preventDefault();
        let data;
        const shown = fields.filter((f) => !(editing && f.create_only) && !(form.querySelector('[data-key="' + f.key + '"]') || {}).closest?.('.field[hidden]'));
        try { data = readForm(form, shown, editing ? 'edit' : 'new'); } catch (err) { return toast(err.message, 'crit'); }
        withBusy(save, async () => { await onSave(data); close(); });
      });
    });
  }
  async function deleteBleItem(ctx, it, what) {
    if (!await confirmSheet('Delete ' + it.name + '?', 'The ' + what + ' is forgotten by the gateway; ZIGMon loses its entity.', 'Delete', 'danger')) return;
    try { await api('/m/' + ctx.id + '/items/' + encodeURIComponent(it.id) + '/delete', {}); toast('Deleted', 'ok'); viewRefresh(ctx, true); } catch (e) { fail(e); }
  }
  // The learn scan: started, then read every 1.5 s while it runs (and once after).
  // (1.1.1) opts.filter: [label, keep(x)] - a switch above the list that hides what keep() refuses.
  function learnSheet(ctx, title, lead, row, emptyText, opts) {
    openSheet((p, close) => {
      const bar = h('div.learn-bar', h('i'));
      const status = h('div.help', 'Starting...');
      const list = h('div.list.learn-list');
      const again = h('button', { type: 'button', hidden: true }, icon('refresh'), 'Listen again');
      const flt = opts && opts.filter ? h('input.toggle', { type: 'checkbox', checked: !!S.learnFilter, 'aria-label': opts.filter[0] }) : null;
      add(p, [h('h2', title), h('p.lead', lead), bar, status,
        flt ? h('label.learn-filter', flt, h('span', opts.filter[0])) : null, h('div', { style: 'height:12px' }), list,
        h('div.actions', again, h('button.primary', { type: 'button', onclick: close }, 'Done'))]);
      let total = 0, stopped = false, last = null;
      const closeBtn = p.querySelector('.actions button.primary');
      closeBtn.addEventListener('click', () => { stopped = true; viewRefresh(ctx, true); });
      const draw = (r) => {
        last = r;
        const all = (r.results || []).slice().sort((a, b) => (b.rssi || -127) - (a.rssi || -127));
        const res = flt && flt.checked ? all.filter(opts.filter[1]) : all;
        clear(list);
        if (!res.length) list.appendChild(h('div.item', h('span.dim', r.running ? 'Listening...' : all.length ? 'All ' + all.length + ' hidden by the filter.' : emptyText)));
        for (const x of res) list.appendChild(row(x, () => api('/m/' + ctx.id + '/discover').then(draw).catch(() => {})));
        const left = r.left || 0;
        if (r.running && left > total) total = left;
        bar.firstChild.style.width = (r.running && total ? Math.max(4, 100 - left * 100 / total) : 100) + '%';
        bar.classList.toggle('done', !r.running);
        const hidden = all.length - res.length;
        status.textContent = (r.running ? 'Listening... ' + left + ' s left · ' : '') + all.length + ' found' + (hidden ? ' (' + hidden + ' hidden)' : '')
          + (r.running ? '' : '.') + (!r.running && res.length ? ' Tap Add on the ones you want.' : '');
        again.hidden = !!r.running;
      };
      if (flt) flt.addEventListener('change', () => { S.learnFilter = flt.checked; if (last) draw(last); });
      const run = async () => {
        let r;
        try { r = await api('/m/' + ctx.id + '/discover', {}); } catch (e) { status.textContent = e.message; return; }
        draw(r);
        while (r.running && !stopped && !$('#sheet').hidden && list.isConnected) {
          await new Promise((res) => setTimeout(res, 1500));
          try { r = await api('/m/' + ctx.id + '/discover'); } catch (e) { break; }
          if (!stopped && (!r.running || !isBusy(list))) draw(r);   // not while the user reads / selects in the list
        }
      };
      again.addEventListener('click', () => { total = 0; run(); });
      run();
    });
  }

  // -- blesense
  function sensorsPage(page, ctx) {
    const col = ctx.col;
    ctx.scanEl = h('div.scan-line.dim.small');
    add(page, [section('Sensors', h('button', { onclick: () => sensorSheet(ctx, null), title: 'Add by hand' }, icon('plus'), h('span.hide-phone', 'Add by hand')),
      h('button.primary', { onclick: () => learnSensors(ctx) }, icon('search'), col.discover.label || 'Find sensors')), ctx.scanEl]);
    drawScanLine(ctx);
    page.appendChild(ctx.cards);
    sensorsDraw(ctx);
  }
  function sensorsDraw(ctx) {
    const d = ctx.d;
    clear(ctx.cards);
    if (!d.items.length) {
      ctx.cards.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('thermo'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No sensors yet'),
        h('div', 'Find sensors listens for half a minute and lists what it can read: ' + FORMAT_HINT),
        h('div', { style: 'height:16px' }),
        h('div.row', { style: 'justify-content:center' }, h('button.primary', { onclick: () => learnSensors(ctx) }, icon('search'), 'Find sensors'),
          h('button', { onclick: () => sensorSheet(ctx, null) }, icon('plus'), 'Add by hand'))));
      return;
    }
    for (const it of d.items) ctx.cards.appendChild(sensorCard(ctx, it));
  }
  function sensorCard(ctx, it) {
    const st = ctx.d.states[it.entity] || {}, a = st.attrs || {};
    const heard = it.age !== undefined;
    const avail = st.available !== false && heard;
    const stale = heard && st.available === false;
    const temp = a.temperature;
    const chips = h('div.chips');
    for (const [k, label, unit, dec] of QTY) {
      if (a[k] === undefined) continue;
      const v = a[k];
      let val = fmtNum(v, dec) + (unit === '%' ? ' %' : ' ' + unit);
      if (k === 'illuminance' && v >= 10000) val = (v / 1000).toFixed(1) + ' klx';
      const chip = h('div.chip' + (k === 'battery' && v !== null && v < 15 ? '.low' : ''), h('span', label), h('b', v === null ? '-' : val));
      if (k === 'battery' && v !== null) chip.prepend(h('span.batt' + (v < 15 ? '.low' : v < 35 ? '.mid' : ''), h('i', { style: 'width:' + Math.max(2, Math.min(100, v)) * 0.2 + 'px' })));
      chips.appendChild(chip);
    }
    // (1.3.0) the other numbers a BTHome device sends (pressure, CO2, power, ...), its binary sensors, its last press
    const known = new Set(QTY.map((q) => q[0]).concat(['temperature', 'rssi']));
    for (const [k, v] of Object.entries(a)) {
      if (known.has(k) || v === null || typeof v !== 'number') continue;
      chips.appendChild(h('div.chip', h('span', cap(k.replace(/_/g, ' '))), h('b', fmtNum(v, Math.abs(v) < 10 ? 2 : 0))));
    }
    for (const [k, on] of Object.entries(it.binary || {}))
      chips.appendChild(h('div.chip' + (on ? '.on' : ''), h('span', cap(k.replace(/_/g, ' '))), h('b', on ? 'on' : 'off')));
    if (it.last_press && it.last_press.press)
      chips.appendChild(h('div.chip.on', h('span', it.last_press.button ? 'Button ' + it.last_press.button : 'Button'), h('b', it.last_press.press.replace(/_/g, ' '))));
    // (1.3.0) without a temperature: what the device is for - its motion or window, its last press, its light
    const bin = it.binary || {}, bk = Object.keys(bin)[0];
    const BIN_WORDS = { motion: ['Motion', 'Clear'], occupancy: ['Occupied', 'Clear'], window: ['Open', 'Closed'], door: ['Open', 'Closed'],
      opening: ['Open', 'Closed'], garage_door: ['Open', 'Closed'], smoke: ['Smoke!', 'No smoke'], wet: ['Wet!', 'Dry'], presence: ['Present', 'Away'] };
    const lp = it.last_press;
    const reading = temp !== undefined && temp !== null ? h('div.reading', h('span.num', fmtNum(temp, 1)), h('span.unit', '°C'))
      : a.moisture !== undefined && a.moisture !== null ? h('div.reading', h('span.num', fmtNum(a.moisture, 0)), h('span.unit', '% moisture'))
        : bk ? h('div.reading', h('span.num.word', (BIN_WORDS[bk] || [cap(bk) + ' on', cap(bk) + ' off'])[bin[bk] ? 0 : 1]),
          h('span.unit', bk.replace(/_/g, ' ')))
          : lp && lp.press ? h('div.reading', h('span.num.word', lp.press.replace(/_/g, ' ')), h('span.unit', (lp.button ? 'button ' + lp.button + ' · ' : '') + ageText(lp.age)))
            : a.illuminance !== undefined && a.illuminance !== null ? h('div.reading', h('span.num', fmtNum(a.illuminance, 0)), h('span.unit', 'lx'))
              : h('div.reading.none', h('span.num', '--'), h('span.unit', heard ? 'no reading yet' : 'waiting for a packet'));
    const kindIcon = bk === 'motion' || bk === 'occupancy' || bk === 'presence' ? 'presence' : bk ? 'open' : lp || (it.entities || []).some((e) => /_button\d?$|_dimmer$/.test(e)) ? 'switch' : 'thermo';
    return h('div.card.ent.sensor-card' + (stale ? '.stale' : ''),
      h('div.ent-head', h('div.ent-icon.' + (avail ? 'on' : stale ? 'off' : 'none'), icon(kindIcon)),
        h('div', { style: 'min-width:0' }, h('div.ent-name', it.name), h('div.ent-sub', it.model || FORMAT_NAMES[it.format] || 'BLE sensor'), h('div.ent-sub.mono', it.mac)),
        h('div.spacer'), avail ? badge('Live', 'ok') : stale ? badge('Unavailable', 'crit') : badge('Waiting', 'plain')),
      reading,
      chips.childNodes.length ? chips : null,
      zkInfo(it.zigmon, 'blesense', true) ? zkBlock(it.zigmon, zkInfo(it.zigmon, 'blesense', true)) : null,   // (PROTOCOL.md 11.11)
      h('div.ent-meta', heard ? h('span', bars(it.rssi), dbm(it.rssi)) : null, h('span', icon('clock'), ageText(it.age)),
        stale ? h('span', 'no packet for 15 min') : null, it.key_set ? h('span', { title: 'Its packets are decrypted with the key set' }, icon('key'), 'key ' + (it.key || '')) : null,
        it.key_failed ? h('span.crit', 'the key does not fit') : null, (it.entities || []).length ? h('span', (it.entities.length) + ' more entit' + (it.entities.length === 1 ? 'y' : 'ies')) : null),
      h('div.ent-foot',
        h('button.small.ghost', { onclick: () => sensorSheet(ctx, it) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { onclick: () => deleteBleItem(ctx, it, 'sensor') }, icon('trash'), 'Delete')));
  }
  const FORMAT_NAMES = { auto: 'BLE sensor', atc1441: 'ATC1441 firmware', pvvx: 'PVVX firmware', mibeacon: 'Xiaomi MiBeacon', switchbot: 'SwitchBot', govee: 'Govee', bthome: 'BTHome' };
  function sensorSheet(ctx, it, pre) {
    const editing = !!it;
    formSheet(editing ? 'Edit ' + it.name : 'Add a sensor', editing ? null : 'Its MAC address is on the box or in the learn list. Format "Any" reads whichever of the formats it sends.',
      ctx.col.fields, editing ? it : Object.assign({ format: 'auto' }, pre || {}), editing, async (data) => {
        await api('/m/' + ctx.id + '/items' + (editing ? '/' + encodeURIComponent(it.id) : ''), data);
        toast(editing ? 'Saved' : 'Added', 'ok');
        viewRefresh(ctx, true);
      });
  }
  function learnSensors(ctx) {
    learnSheet(ctx, 'Find sensors', 'Listening for 30 s. Readable devices appear with their signal and what they report; Add takes one in with the name shown (rename it later).',
      (x, redraw) => {
        // (1.3.0) an encrypted BTHome / Xiaomi device: added with its key
        const zi = zkInfo(x.zigmon, 'blesense');   // (PROTOCOL.md 11.11) ZIGMon has it by another route
        const right = x.known ? badge('added: ' + x.known_as, 'ok') : zi && zi.add === 'none' ? badge('gateway', 'info')
          : zi && (x.readable || x.needs_key) ? zkAdd(zi, x.ble_name || x.label, () => sensorSheet(ctx, null, { name: x.name, mac: x.mac, format: x.format }))
          : !x.readable && !x.needs_key ? badge('encrypted', 'warn')
          : !x.readable ? h('button.small', { type: 'button', onclick: () => sensorSheet(ctx, null, { name: x.name, mac: x.mac, format: x.format }) }, icon('key'), 'Add with key')
          : h('button.small.primary', { type: 'button', onclick: (e) => withBusy(e.currentTarget, async () => {
            await api('/m/' + ctx.id + '/items', { name: x.name, mac: x.mac, format: x.format });
            toast(x.name + ' added', 'ok');
            redraw();
          }) }, icon('plus'), 'Add');
        return h('div.item.bt-row' + (x.readable ? '' : '.dimmed') + (zi && !x.known ? '.zk-row' : ''), btIcon(x.category || 'sensor'),
          h('div.bt-main', h('div.t', x.ble_name || x.label, h('span.dim.small', '  ' + (x.ble_name && x.label !== x.ble_name ? x.label + ' · ' : '') + (x.format_label || ''))),
            h('div.s', h('span.mono', x.mac), ' · ', x.rssi + ' dBm'),
            btChips(x, [x.what, x.format_label, x.model, x.label]),
            h('div.s.vals', x.readable ? x.detail : x.needs_key ? 'Encrypted: add it with its key (BTHome: the Shelly app shows it; Xiaomi: the bindkey).'
              : 'Stock firmware encrypts its packets: flash ATC/PVVX (see the README) or use another sensor.'),
            zi && !x.known ? zkBlock(x.zigmon, zi) : null),
          h('div.bt-side', bars(x.rssi), right));
      }, 'Nothing readable heard. Sensors send every few seconds to a minute: move closer, or wake a SwitchBot/Govee with its button.');
  }

  // -- blepresence
  function presencePage(page, ctx) {
    ctx.scanEl = h('div.scan-line.dim.small');
    add(page, [section('Tags', h('button', { onclick: () => tagSheet(ctx, null), title: 'Add tag' }, icon('plus'), h('span.hide-phone', 'Add tag')),
      h('button', { onclick: () => phoneSheet(ctx), title: 'Add a phone' }, icon('phone'), h('span.hide-phone', 'Add a phone')),
      h('button.primary', { onclick: () => learnTags(ctx) }, icon('search'), 'Find nearby')), ctx.scanEl]);
    drawScanLine(ctx);
    page.appendChild(ctx.cards);
    presenceDraw(ctx);
  }
  function presenceDraw(ctx) {
    const d = ctx.d;
    clear(ctx.cards);
    if (!d.items.length) {
      ctx.cards.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('presence'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No tags yet'),
        h('div', 'A tag is a phone (paired once with the gateway), an iBeacon, or a device with a fixed address: a key finder, a band. Find nearby lists them with their signal.'),
        h('div', { style: 'height:16px' }),
        h('div.row', { style: 'justify-content:center;flex-wrap:wrap' }, h('button.primary', { onclick: () => learnTags(ctx) }, icon('search'), 'Find nearby'),
          h('button', { onclick: () => phoneSheet(ctx) }, icon('phone'), 'Add a phone'),
          h('button', { onclick: () => tagSheet(ctx, null) }, icon('plus'), 'Add tag'))));
      return;
    }
    for (const it of d.items) ctx.cards.appendChild(tagCard(ctx, it));
  }
  // The signal against the threshold: -110 .. -30 dBm.
  function signalMeter(rssi, thr) {
    const pos = (v) => Math.max(0, Math.min(100, (v + 110) * 100 / 80));
    const m = h('div.sig-meter', h('i.fill' + (rssi !== undefined && rssi >= thr ? '.in' : ''), { style: 'width:' + (rssi === undefined ? 0 : pos(rssi)) + '%' }),
      h('i.mark', { style: 'left:' + pos(thr) + '%', title: 'here from ' + thr + ' dBm' }));
    return h('div.sig-meter-wrap', m, h('div.sig-meter-legend', h('span', rssi === undefined ? 'no signal' : dbm(rssi)), h('span', 'here from ' + dbm(thr))));
  }
  function tagCard(ctx, it) {
    const st = ctx.d.states[it.entity] || {}, a = st.attrs || {};
    const here = st.value === true || it.here === true;
    const phone = it.kind === 'irk';
    const who = it.kind === 'mac' ? h('span.mono', it.mac)
      : phone ? h('span', { title: 'Recognised by its identity key behind every new address. The key is never shown again.' }, 'Phone · key ', h('span.mono', it.irk || '••'))
        : h('span', 'iBeacon ', h('span.mono', String(it.uuid || '').slice(0, 8) + '…'),
          ' · ' + (it.major < 0 ? 'any' : it.major) + ' / ' + (it.minor < 0 ? 'any' : it.minor));
    return h('div.card.ent.tag-card' + (here ? '.here' : ''),
      h('div.ent-head', h('div.ent-icon.' + (here ? 'on' : 'none'), icon(phone ? 'phone' : 'presence')),
        h('div', { style: 'min-width:0' }, h('div.ent-name', it.name), h('div.ent-sub', who)),
        h('div.spacer'), here ? badge('Here', 'ok') : badge('Away', 'plain')),
      signalMeter(it.rssi, it.threshold),
      zkInfo(it.zigmon, 'blepresence', true) ? zkBlock(it.zigmon, zkInfo(it.zigmon, 'blepresence', true)) : null,   // (PROTOCOL.md 11.11)
      h('div.ent-meta', h('span', icon('clock'), it.age !== undefined ? 'seen ' + ageText(it.age) : a.last_seen ? 'seen ' + ago(a.last_seen) : 'not seen since start'),
        h('span', 'away after ' + span(it.away))),
      h('div.ent-foot',
        h('button.small.ghost', { onclick: () => tagSheet(ctx, it) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { onclick: () => deleteBleItem(ctx, it, 'tag') }, icon('trash'), 'Delete')));
  }
  function tagSheet(ctx, it, pre) {
    const editing = !!it;
    const v = editing ? Object.assign({}, it) : Object.assign({ kind: 'ibeacon', threshold: -85, away: 120, major: -1, minor: -1 }, pre || {});
    formSheet(editing ? 'Edit ' + it.name : v.kind === 'irk' ? 'Add a phone by its key' : 'Add a tag', editing ? null : v.kind === 'irk'
      ? 'The phone\'s identity key (IRK) recognises it behind every new address. Easier: Add a phone pairs it once and takes the key itself.'
      : 'A tag or band by its fixed MAC address, a beacon by its iBeacon UUID. For a phone, use Add a phone.',
    ctx.col.fields, v, editing, async (data) => {
        await api('/m/' + ctx.id + '/items' + (editing ? '/' + encodeURIComponent(it.id) : ''), data);
        toast(editing ? 'Saved' : 'Added', 'ok');
        viewRefresh(ctx, true);
      }, (form) => {
        const kind = form.querySelector('[data-key="kind"]');
        const show = () => {
          const k = kind.value;   // (phones) "irk": only the key
          const vis = { uuid: k === 'ibeacon', major: k === 'ibeacon', minor: k === 'ibeacon', mac: k === 'mac', irk: k === 'irk' };
          for (const f of Object.keys(vis)) { const el = form.querySelector('[data-key="' + f + '"]'); if (el) el.closest('.field').hidden = !vis[f]; }
          const nm = form.querySelector('[data-key="name"]');
          if (nm) nm.placeholder = k === 'irk' ? 'Anna\'s phone' : 'Anna\'s keys';
        };
        kind.addEventListener('change', show);
        show();
      });
  }
  // (phones, PROTOCOL.md 11.13) "Add a phone": a phone's address changes every few minutes; paired once with the
  // gateway (through the Bluetooth remote module) it hands over its identity key, and BLE presence recognises it
  // behind every new address. Three steps, each with its state: the remote on, the pairing window, the paired phones.
  function phoneSheet(ctx) {
    openSheet((p, close) => {
      let alive = true, busy = false, r = null;
      const forget = h('input.toggle', { type: 'checkbox', checked: true, 'aria-label': 'Forget it as a remote afterwards' });
      const steps = h('ol.ph-steps');
      const fine = h('label.ph-forget', forget, h('div', h('div', 'Then forget it as a remote'),
        h('div.help', 'Recommended: the phone then never connects to the gateway as a keyboard. The key stays with the tag.')));
      const byHand = h('button.ghost', { type: 'button', onclick: () => { stop(); tagSheet(ctx, null, { kind: 'irk' }); } }, icon('key'), 'Enter a key by hand');
      add(p, [h('h2', 'Add a phone'),
        h('p.lead', 'Phones change their Bluetooth address every few minutes. Paired once with the gateway, a phone hands over its identity key, '
          + 'and the gateway recognises it behind every new address. No app needed on the phone.'),
        steps,
        h('div.actions.ph-actions', byHand, h('div.grow'), h('button.primary', { type: 'button', onclick: () => stop() }, 'Done'))]);
      const stop = () => { alive = false; close(); viewRefresh(ctx, true); };
      const step = (n, state, title, ...body) => h('li.ph-step.' + state,
        h('span.ph-n', state === 'done' ? icon('check') : String(n)), h('div.ph-body', h('div.ph-t', title), body));
      const draw = () => {
        if (!r) return;
        const rm = r.remote || {}, phones = r.phones || [];
        const usable = phones.filter((x) => x.has_key && !x.tag);
        clear(steps);
        if (!rm.available) {
          add(steps, step(1, 'warn', 'Not in this firmware',
            h('div.help', 'This firmware was built without the Bluetooth remote, so a phone cannot pair with the gateway. '
              + 'Enter the phone\'s identity key by hand instead.')));
          fine.hidden = true;
          return;
        }
        add(steps, step(1, rm.on ? 'done' : 'now', rm.on ? 'Bluetooth remote is on' : 'Switch on the Bluetooth remote',
          rm.on ? h('div.help', 'The phone pairs with the gateway through it.')
            : [h('div.help', 'The phone pairs with the gateway through the Bluetooth remote module. Switch it on, then come back here.'),
              h('div.ph-do', h('a.btn', { href: '#/m/blehid', onclick: () => { alive = false; close(); } }, icon('remote'), 'Open Bluetooth remote'))]));
        const pairing = rm.pairing > 0;
        const paired = phones.some((x) => x.has_key);
        add(steps, step(2, !rm.on ? 'later' : paired && !pairing ? 'done' : 'now', 'Pair the phone',
          h('div.help', 'Open pairing, then on the phone: ', h('b', 'Settings → Bluetooth'), ', tap ', h('b', '“' + (rm.name || 'ZIGMon Remote') + '”'),
            ' and confirm. The phone may call it a keyboard: that is how the gateway pairs.'),
          rm.on ? h('div.ph-do', pairing
            ? h('span.ph-live', h('span.dot.ok'), 'Pairing is open · ' + span(rm.pairing) + ' left')
            : h('button' + (paired ? '' : '.primary'), { type: 'button', disabled: !rm.ready, onclick: (e) => withBusy(e.currentTarget, async () => {
              r = await api('/m/' + ctx.id + '/x/phone_pair', {});
              draw();
            }) }, icon('bt'), rm.ready ? 'Open pairing (2 min)' : 'Starting…')) : null));
        const list = h('div.list.ph-list');
        if (!phones.length) list.appendChild(h('div.item.ph-empty', h('span.dim', rm.on ? 'No phone paired yet. It appears here a moment after pairing.' : 'Nothing paired yet.')));
        for (const x of phones) {
          const right = x.tag ? badge('added: ' + x.tag_name, 'ok') : !x.has_key ? badge('no key', 'plain')
            : h('button.small.primary', { type: 'button', onclick: (e) => withBusy(e.currentTarget, async () => {
              const got = await api('/m/' + ctx.id + '/x/phone_add', { host: x.host, forget: forget.checked });
              toast('Added: ' + (x.name || 'phone') + (got.forgot ? ' · forgotten as a remote' : ''), 'ok');
              r = got;
              draw();
              viewRefresh(ctx, true);
            }) }, icon('plus'), 'Use for presence');
          list.appendChild(h('div.item.ph-row' + (x.has_key ? '' : '.dimmed'), btIcon(x.has_key ? 'phone' : 'unknown'),
            h('div.bt-main', h('div.t', x.name || 'Unnamed device'),
              h('div.s', x.tag ? 'Recognised as ' + x.tag_name : x.has_key ? (x.connected ? 'Connected now · ' : '') + 'Its identity key came with the pairing'
                : 'Paired without an identity key: a TV or a streamer, not a phone')),
            h('div.bt-side', right)));
        }
        add(steps, step(3, !usable.length && phones.some((x) => x.tag) ? 'done' : paired ? 'now' : 'later', 'Use it for presence',
          h('div.help', 'Each phone becomes a tag: here or away, like any other.'), list, usable.length ? fine : null));
      };
      const poll = async () => {
        while (alive && !$('#sheet').hidden && steps.isConnected) {
          if (!busy && !isBusy(steps)) {
            busy = true;
            try { r = await api('/m/' + ctx.id + '/x/phones'); draw(); } catch (e) { if (!r) { clear(steps); steps.appendChild(h('li.ph-err', e.message)); } }
            busy = false;
          }
          await new Promise((res) => setTimeout(res, 2000));
        }
      };
      steps.appendChild(h('li.ph-err.dim', 'Asking the gateway…'));
      poll();
    });
  }

  // (1.1.1) What a BLE device is (ble_ident.h): an icon per category, a chips line, the address explained.
  const BT_ICON = { phone: 'phone', computer: 'laptop', watch: 'watch', audio: 'headphones', keyboard: 'keyboard', mouse: 'mouse',
    input: 'remote', tag: 'tag', sensor: 'thermo', beacon: 'radio', tv: 'tv', light: 'bulb', health: 'heart', appliance: 'box' };
  function btIcon(cat) { return h('span.bt-ic.c-' + (BT_ICON[cat] ? cat : 'unknown'), { title: cat && cat !== 'unknown' ? cat : 'unknown kind' }, icon(BT_ICON[cat] || 'bt')); }
  const ADDR = {
    public: ['public address', 'The maker\'s fixed address: it stays.'],
    static: ['static address', 'A random address that stays (until the device is reset).'],
    rpa: ['rotating address', 'A private address that changes about every 15 minutes (phones, watches, earbuds). A phone is recognised by its key once paired: Add a phone.'],
    nrpa: ['non-resolvable', 'A throw-away random address: it changes all the time.'],
  };
  // skip: texts already shown in the title or elsewhere in the row
  function btChips(x, skip) {
    const seen = new Set((skip || []).filter(Boolean).map((t) => String(t).toLowerCase()));
    const chips = [];
    const chip = (t, cls, title) => {
      if (!t || seen.has(String(t).toLowerCase())) return;
      seen.add(String(t).toLowerCase());
      chips.push(h('span.chip' + (cls ? '.' + cls : ''), title ? { title } : null, t));
    };
    chip(x.what);
    chip(x.maker || (x.company_id ? 'maker ' + x.company_id : ''));
    chip(x.appearance);
    for (const sv of x.services || []) chip(sv);
    if (x.tx !== undefined && x.tx !== null) chip('TX ' + x.tx + ' dBm');
    const a = ADDR[x.addr];
    if (a && x.kind !== 'ibeacon') chip(a[0], x.addr === 'rpa' || x.addr === 'nrpa' ? 'warn' : x.addr === 'public' ? 'ok' : '', a[1]);
    return chips.length ? h('div.chips', chips) : null;
  }
  // (PROTOCOL.md 11.11) A device ZIGMon already has by another route (x.zigmon, from the list ZIGMon sends the
  // gateway): a Shelly BLU ZB sensor that is a Zigbee device with its Bluetooth still on, a Shelly Wi-Fi device,
  // one added on another gateway, a ZIGMon gateway. "likely" matches say "probably".
  const ZK_VIA = { zigbee: 'Zigbee', shelly: 'Shelly Wi-Fi', ble: 'Bluetooth', gateway: 'gateway' };
  // card: an item added here (the sensors / tags lists) rather than a row of a scan
  function zkInfo(z, mod, card) {
    if (!z || !z.name) return null;
    const likely = z.match === 'likely', gw = z.gw || 'another gateway';
    const pre = likely ? 'Probably ' : card ? 'Also ' : 'Already ';
    if (z.via === 'gateway') {
      return { chip: likely ? 'probably a ZIGMon gateway' : 'ZIGMon gateway', cls: 'info', add: 'none',
        line: (likely ? 'Probably the gateway ' : 'This is the gateway ') + z.name, hint: 'One of ZIGMon\'s own gateways: nothing to add.' };
    }
    if (z.via === 'ble') {
      const tag = mod === 'blepresence';
      return { chip: 'on ' + gw, cls: 'info', add: tag ? 'too' : 'anyway',
        line: pre + 'added on ' + gw + ' as ' + z.name,
        hint: tag ? (card ? 'ZIGMon can follow it from room to room (switched on in ZIGMon\'s Settings).' : 'Add it here too and ZIGMon follows it from room to room.')
          : card ? 'ZIGMon gets its readings twice: delete it here or there.' : 'It reports to ZIGMon through that gateway already: here it would be a second copy of the same sensor.' };
    }
    return { chip: likely ? 'probably in ZIGMon' : 'in ZIGMon', cls: 'warn', add: 'anyway',
      line: pre + 'in ZIGMon as ' + z.name + ' (' + (ZK_VIA[z.via] || z.via) + ') \u2014 its Bluetooth is ' + (likely ? 'probably ' : '') + 'still on',
      hint: z.via === 'zigbee' ? 'Switch Bluetooth off on the device (Shelly app / device settings) to save its battery and clear the air.'
        : 'Switch its Bluetooth off (Shelly app, or its own page: Settings \u2192 Bluetooth) unless it works as a Bluetooth gateway for you.' };
  }
  function zkBlock(z, info) {
    return h('div.zk.' + info.cls, h('div.zk-t', h('span.chip.' + info.cls, info.chip), h('span', info.line)),
      h('div.zk-h', info.hint + (z.model ? ' (' + z.model + ')' : '')));
  }
  // The Add of a row ZIGMon already has: "Add anyway" asks first, "Add here too" (a tag on another gateway) does not.
  function zkAdd(info, title, go) {
    if (info.add === 'too') return h('button.small.primary', { type: 'button', onclick: go }, icon('plus'), 'Add here too');
    return h('button.small', { type: 'button', onclick: async () => {
      if (!await confirmSheet(title, info.line + '. ' + info.hint + ' Add it here anyway?', 'Add anyway')) return;
      go();
    } }, icon('plus'), 'Add anyway');
  }
  // a name worth offering as the tag's name: the device's own, else what it was recognised as
  function btDefaultName(x) {
    if (x.ble_name) return x.ble_name;
    const t = x.title || '';
    return t && t !== 'iBeacon' && !/ device$/.test(t) && !/^Apple device/.test(t) ? t : '';
  }
  function learnTags(ctx) {
    learnSheet(ctx, 'Find nearby', 'Listening for 20 s, strongest first, asking each device for its name. Hold the tag next to the gateway to see which one it is. A phone is added with Add a phone.',
      (x) => {
        const rot = x.kind !== 'ibeacon' && (x.rotating || x.addr === 'nrpa');
        const pre = x.kind === 'mac' ? { kind: 'mac', mac: x.mac, name: btDefaultName(x) } : { kind: 'ibeacon', uuid: x.uuid, major: x.major, minor: x.minor, name: btDefaultName(x) };
        const zi = x.kind === 'ibeacon' ? null : zkInfo(x.zigmon, 'blepresence');   // (PROTOCOL.md 11.11)
        // (phones) a phone on a rotating address: recognised once paired (Add a phone), not by this address
        const phoneRow = rot && x.addr === 'rpa' && (x.category === 'phone' || x.category === 'watch');
        const right = x.known ? badge('added: ' + x.known_as, 'ok') : zi && zi.add === 'none' ? badge('gateway', 'info')
          : zi ? zkAdd(zi, x.title || x.mac, () => tagSheet(ctx, null, pre))
            : phoneRow ? h('button.small', { type: 'button', title: 'Its address changes every few minutes: pair it once and it is recognised behind every new one',
              onclick: () => phoneSheet(ctx) }, icon('phone'), 'Add a phone')
              : h('button.small' + (rot ? '' : '.primary'), { type: 'button', onclick: async () => {
                if (rot && !await confirmSheet('Its address rotates', 'This device changes its address about every 15 minutes, so as a tag it would soon be "away" for good. '
                  + 'For a phone, use Add a phone (paired once, it is recognised behind every new address). Add it anyway?', 'Add anyway')) return;
                tagSheet(ctx, null, pre);
              } }, icon('plus'), 'Add');
        const title = x.kind === 'ibeacon' ? (x.ble_name || 'iBeacon') : (x.title || 'Unknown device');
        const seen = x.rssi + ' dBm · ' + x.packets + ' packet' + (x.packets === 1 ? '' : 's');
        const sub = x.kind === 'ibeacon' ? [h('div.s', h('span.mono', x.uuid)), h('div.s', 'major ' + x.major + ' · minor ' + x.minor + ' · ' + seen)]
          : h('div.s', h('span.mono', x.mac), ' · ' + seen);
        return h('div.item.bt-row' + (rot ? '.rot' : '') + (x.title || x.kind === 'ibeacon' || zi ? '' : '.anon') + (zi && !x.known ? '.zk-row' : ''),
          btIcon(x.kind === 'ibeacon' ? 'beacon' : x.category),
          h('div.bt-main', h('div.t', title), sub,
            // an iBeacon's Apple company id says nothing of the phone or beacon sending it
            btChips(x.kind === 'ibeacon' ? Object.assign({}, x, { maker: '' }) : x, [title, x.kind === 'ibeacon' ? 'iBeacon' : '']),
            x.info && x.kind !== 'ibeacon' ? h('div.s.vals', x.info) : null,
            zi && !x.known ? zkBlock(x.zigmon, zi) : null),
          h('div.bt-side', bars(x.rssi), right));
      }, 'Nothing heard. Many tags only send while they move; a phone is added with Add a phone.',
      { filter: ['Hide unnamed and rotating', (x) => x.known || !!x.zigmon || x.kind === 'ibeacon' || (!x.rotating && x.addr !== 'nrpa' && !!(x.ble_name || x.what))] });
  }

  // (1.1.0) A module's on/off switch (PROTOCOL.md 11.1): live, or by a restart the answer announces.
  function moduleToggle(m, onDone) {
    const want = m.pending ? m.pending === 'on' : m.enabled !== false;
    const t = h('input.toggle', { type: 'checkbox', checked: want, title: m.name + ': ' + (want ? 'on' : 'off'), 'aria-label': m.name + ' on/off' });
    t.addEventListener('click', (e) => e.stopPropagation());
    t.addEventListener('change', async () => {
      const on = t.checked;
      t.disabled = true;
      try {
        const r = await api('/m/' + m.id + '/enabled', { enabled: on });
        if (r.reboot) { awaitReboot(m.name + ' is switched ' + (on ? 'on' : 'off') + '; the gateway restarts to apply it.', m.name, '#/m/' + m.id); return; }
        toast(m.name + ' ' + (on ? 'on' : 'off'), 'ok');
        S.modules = (await api('/modules')).modules || S.modules;
        drawNav();
        if (onDone) onDone(on); else render();
      } catch (e) { fail(e); t.checked = !on; t.disabled = false; }
    });
    return t;
  }

  // ---- (1.1.0) the Infrared and 433 MHz pages ---------------------------------------------------------------
  // Both: a settings card with the module's on/off switch and its pins, a wiring card (a small text
  // diagram, and the GPIOs other modules hold), then their entities, and a Learn panel that polls
  // x/learn while it runs and shows the codes caught, each with Test and Save as ... buttons.
  function numIn(value, min, max, attrs) {
    return h('input', Object.assign({ type: 'number', inputmode: 'numeric', min, max, value: value === undefined || value === null ? '' : value }, attrs || {}));
  }
  function pinIn(value) { return numIn(value, -1, 48, { 'aria-label': 'GPIO' }); }
  function readPin(el, label) {
    const n = el.value === '' ? -1 : Number(el.value);
    if (!Number.isInteger(n) || n < -1 || n > 48) { el.classList.add('bad'); el.focus(); throw new Error(label + ': -1 to 48'); }
    return n;
  }
  function dirtyOn(ctx, root) { for (const el of root.querySelectorAll('input,select')) el.addEventListener(el.type === 'checkbox' ? 'change' : 'input', () => { ctx.dirty = true; }); return root; }
  function wiringCard(title, diagram, notes, pins, self) {
    const others = (pins || []).filter((p) => p.module !== self);
    return h('div.card',
      h('h2', icon('chip'), title),
      h('pre.wiring', diagram),
      notes ? h('div.help', notes) : null,
      others.length ? h('div.help', { style: 'margin-top:10px' }, 'In use elsewhere: ', others.map((p, i) => [i ? ', ' : '', h('b', 'GPIO ' + p.pin), ' ' + p.module + ' (' + p.role + ')'])) : null);
  }
  async function saveModule(ctx, values, btn, okText) {
    await withBusy(btn, async () => {
      await api('/m/' + ctx.id + '/settings', values);
      ctx.dirty = false;
      toast(okText || 'Saved', 'ok');
      render();
    });
  }
  // (ownsSwitch) the bar's switch: the settings with "enabled", as Save sends them; a refusal reaches the bar
  async function ownSwitch(ctx, values, okText) {
    await api('/m/' + ctx.id + '/settings', values);
    ctx.dirty = false;
    toast(okText, 'ok');
    S.modules = (await api('/modules').catch(() => ({}))).modules || S.modules;
    drawNav();
    render();
  }
  // why it cannot be switched on yet: no pins (a board without a free GPIO header says so: board::gpioProblem)
  function pinsFirst(st) { return st.gpio_problem ? cap(st.gpio_problem) + '.' : 'Set the pins below first, then switch it on.'; }
  function learnTimer(l) { const s = l.left_s | 0; return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0'); }
  async function learnToggle(ctx, on) {
    const r = await api('/m/' + ctx.id + '/x/learn', on ? { on: true, clear: !(ctx.learn && ctx.learn.captures && ctx.learn.captures.length) } : { on: false });
    ctx.learn = r;
    ctx.view.draw(ctx);
    if (on) pollLearn(ctx);
  }
  async function pollLearn(ctx) {
    if (ctx.learnPolling) return;
    ctx.learnPolling = true;
    try {
      while (ctx.token === S.pageToken && ctx.learn && ctx.learn.learning) {
        await new Promise((res) => setTimeout(res, 1000));
        if (!$('#sheet').hidden || isBusy()) continue;
        const r = await api('/m/' + ctx.id + '/x/learn').catch(() => null);
        if (!r || ctx.token !== S.pageToken) continue;
        const was = JSON.stringify((ctx.learn || {}).captures || []);
        ctx.learn = r;
        if (JSON.stringify(r.captures || []) !== was || !r.learning) ctx.drawLearn();
        else if (ctx.learnLeft) ctx.learnLeft.textContent = learnTimer(r);
      }
    } finally { ctx.learnPolling = false; }
  }
  function learnCard(ctx, intro, row, prompt) {
    const l = ctx.learn || { learning: false, captures: [] };
    const card = h('div.card.learn');
    ctx.drawLearn = () => {
      const l2 = ctx.learn || { learning: false, captures: [] };
      clear(card);
      ctx.learnLeft = h('span.mono', learnTimer(l2));
      const btn = l2.learning ? h('button.danger', { type: 'button' }, icon('x'), 'Stop') : h('button.primary', { type: 'button' }, icon('play'), 'Start learning');
      btn.addEventListener('click', () => withBusy(btn, () => learnToggle(ctx, !l2.learning)));
      add(card, [h('h2', icon('search'), 'Learn', h('span.right', l2.learning ? badge('Listening', 'info') : null)),
        h('div.learn-head', h('div', { style: 'min-width:0' }, l2.learning ? h('div', h('span.blink'), ' ' + (prompt || 'Point the remote at the receiver and press a button.') + ' ', h('span.dim', 'Stops in '), ctx.learnLeft) : h('div.dim', intro)), btn)]);
      const caps = l2.captures || [];
      if (!caps.length) add(card, h('div.empty', { style: 'margin-top:14px;padding:22px 16px' }, l2.learning ? 'Waiting for a code...' : 'The codes caught show here, newest first.'));
      else add(card, h('div.list.captures', caps.map((c) => row(c, caps))));
    };
    ctx.drawLearn();
    if (l.learning) pollLearn(ctx);
    return card;
  }
  async function testSend(ctx, body, btn, what) {
    await withBusy(btn, async () => {
      const r = await api('/m/' + ctx.id + '/x/test', body);
      if (r.job) S.jobs[r.job] = { label: 'Send ' + what };
      toast('Sending ' + what + '...');
    });
  }

  // ---- Infrared ------------------------------------------------------------------------------------------------
  const AC_MODES = [['cool', 'Cool'], ['heat', 'Heat'], ['dry', 'Dry'], ['fan', 'Fan'], ['auto', 'Auto']];
  const AC_FANS = [['auto', 'Auto'], ['low', 'Low'], ['medium', 'Medium'], ['high', 'High']];
  const AC_ICON = { cool: 'snow', heat: 'flame', dry: 'drop', fan: 'fan', auto: 'thermo' };
  const IR_WIRING = [
    'Send: an IR LED (940 nm) through an NPN',
    '      (2N2222, BC337, S8050)',
    '  5V ─[47 Ω]─ LED+ ▷| LED- ──── collector',
    '  GPIO 4 ─[1 kΩ]─┬───────────── base',
    '                 └─[10 kΩ]─ GND',
    '  GND ─────────────────────────── emitter',
    '',
    'Receive: a TSOP38238 / VS1838B (38 kHz)',
    '  OUT ── GPIO 5',
    '  GND ── GND',
    '  VS  ── 3V3   (pin order differs: check yours)',
  ].join('\n');
  function irView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    const units = (d.items || []).filter((x) => x.kind === 'ac');
    const buttons = (d.items || []).filter((x) => x.kind === 'button');
    ctx.cards.className = 'irrf';
    clear(ctx.cards);
    // -- settings
    const tx = pinIn(st.send_pin), rx = pinIn(st.recv_pin);
    const khz = numIn(st.carrier || 38, 30, 56, { 'aria-label': 'kHz' });
    const rep = h('input', { type: 'checkbox', checked: !!st.report });
    const save = h('button.primary', { type: 'button' }, 'Save');
    const values = (en) => ({ enabled: en, send_pin: readPin(tx, 'Send GPIO'), recv_pin: readPin(rx, 'Receive GPIO'), carrier: Number(khz.value) || 38, report: rep.checked });
    save.addEventListener('click', () => saveModule(ctx, values(on), save, 'Infrared: saved'));
    // the switch is the bar at the top (modBar): on once a send or a receive GPIO is set
    ctx.own = {
      set: (en) => ownSwitch(ctx, values(en), en ? 'Infrared is on' : 'Infrared is off'),
      why: () => st.library === false ? 'This firmware was built without IRremoteESP8266: it cannot be switched on.'
        : Number(tx.value === '' ? -1 : tx.value) < 0 && Number(rx.value === '' ? -1 : rx.value) < 0 ? pinsFirst(st) : null,
    };
    const setCard = dirtyOn(ctx, h('div.card',
      h('h2', icon('remote'), 'Infrared'),
      st.library === false ? banner('warn', 'alert', 'This firmware was built without IRremoteESP8266 (GW_WITH_IR 0).') : null,
      h('div.form-grid',
        fld('Send GPIO', tx, 'The IR LED\'s transistor. -1 = none.'),
        fld('Receive GPIO', rx, 'The TSOP receiver\'s OUT. -1 = none.'),
        fld('Carrier (kHz)', khz, 'For learned raw codes: 38 for most remotes, 36 RC5/RC6, 40 Sony.'),
        switchFld(rep, 'Report received codes', 'Each code received: an ir_received event for ZIGMon\'s rules.')),
      h('div.card-foot', h('div.help', on ? units.length + ' AC unit' + (units.length === 1 ? '' : 's') + ' · ' + buttons.length + ' button' + (buttons.length === 1 ? '' : 's') : 'Off: no pins are touched.'), save)));
    const top = h('div.grid.g2', setCard, wiringCard('Wiring', IR_WIRING,
      'A 10 kΩ from the base to GND keeps the LED dark while the GPIO floats (at boot). The receiver runs on 3.3 V. Free S3 pins: 1, 2, 4-18, 21, 38-42, 47.', ctx.pins, 'ir'));
    setCard.addEventListener('input', () => barSync(ctx));
    add(ctx.cards, top);
    queueMicrotask(() => barSync(ctx));   // after clear() has put back what was typed
    if (!on) return;

    // -- AC units
    add(ctx.cards, section('AC units', h('button.primary', { type: 'button', onclick: () => acSheet(ctx, null) }, icon('plus'), 'Add AC unit')));
    const g = h('div.grid.g2');
    if (!units.length) g.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('snow'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No AC units yet'),
      'Add one: pick its brand (protocol) from IRremoteESP8266\'s list. ZIGMon shows each as a thermostat.'));
    for (const u of units) g.appendChild(acCard(ctx, u));
    ctx.cards.appendChild(g);

    // -- learn
    add(ctx.cards, section('Learn a remote'));
    ctx.cards.appendChild(learnCard(ctx, st.recv_pin < 0 ? 'Set a receive GPIO to learn codes.' : 'Catch the codes a remote sends, then keep them as buttons.', (c) => irCaptureRow(ctx, c, buttons)));

    // -- remotes (buttons grouped)
    const groups = {};
    for (const b of buttons) (groups[b.remote || ''] = groups[b.remote || ''] || []).push(b);
    add(ctx.cards, section('Remotes', buttons.length ? badge(buttons.length + ' button' + (buttons.length === 1 ? '' : 's'), 'plain') : null));
    const rg = h('div.grid.g2');
    if (!buttons.length) rg.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('remote'), 'No buttons yet: learn some above.'));
    for (const name of Object.keys(groups).sort((a, b) => (a === '') - (b === '') || a.localeCompare(b))) {
      rg.appendChild(h('div.card',
        h('h2', icon('remote'), name || 'Other buttons', h('span.right', badge(String(groups[name].length), 'plain'))),
        h('div.keys', groups[name].map((b) => irKey(ctx, b)))));
    }
    ctx.cards.appendChild(rg);
  }
  function irKey(ctx, b) {
    const e = { id: b.entity, name: b.name };
    const st = ctx.d.states[b.entity] || {};
    const press = h('button.key', { type: 'button', title: b.code, disabled: st.available === false }, h('span', b.name), h('small', b.code_kind === 'protocol' ? b.code.split(':')[0] : b.code_kind));
    press.addEventListener('click', () => runAction(ctx, e, 'press', press));
    return h('div.key-wrap', press,
      h('div.key-tools', h('button.icon.ghost', { type: 'button', title: 'Edit', 'aria-label': 'Edit ' + b.name, onclick: () => buttonSheet(ctx, b) }, icon('edit'))));
  }
  function acCard(ctx, u) {
    const e = (ctx.d.entities || []).find((x) => x.id === u.entity) || { id: u.entity, name: u.name };
    const st = ctx.d.states[u.entity] || {}, a = st.attrs || {};
    const power = !!a.power, mode = a.last_mode || 'cool';
    const busy = !!st.busy, off = st.available === false;
    const set = (attr, value) => climateSet(ctx, u.entity, { attr, value });
    const tog = h('input.toggle', { type: 'checkbox', checked: power, disabled: off, 'aria-label': u.name + ' on or off' });
    tog.addEventListener('change', () => climateCmd(ctx, u.entity, tog.checked ? 'on' : 'off'));
    let target = Number(a.target || 24), tm = null;
    const tv = h('div.ac-temp', h('b', String(target)), h('span', '°C'));
    const bump = (k) => {
      target = Math.max(u.min || 16, Math.min(u.max || 30, target + k));
      tv.firstChild.textContent = String(target);
      ctx.hold = Date.now() + 2500;
      clearTimeout(tm);
      tm = setTimeout(() => set('target', target), 600);
    };
    const minus = h('button.icon.round', { type: 'button', 'aria-label': 'Colder', onclick: () => bump(-1) }, icon('minus'));
    const plus = h('button.icon.round', { type: 'button', 'aria-label': 'Warmer', onclick: () => bump(1) }, icon('plus'));
    const modeSeg = segmented(AC_MODES, mode, (v) => set('mode', v));
    if (!power) modeSeg.el.classList.add('dimmed');
    const fanSeg = segmented(AC_FANS, a.fan || 'auto', (v) => set('fan', v));
    const swingSeg = segmented([['off', 'Fixed'], ['on', 'Swing']], a.swing || 'off', (v) => set('swing', v));
    const resend = h('button', { type: 'button', title: 'Send the whole state again, e.g. after the unit was changed with its own remote' }, icon('refresh'), 'Send again');
    resend.addEventListener('click', () => withBusy(resend, () => climateCmd(ctx, u.entity, 'resend')));
    const last = st.last;
    return h('div.card.ent.ac',
      h('div.ent-head', h('div.ent-icon.' + (busy ? 'busy' : power ? 'on' : 'none'), icon(power ? AC_ICON[mode] || 'thermo' : 'power')),
        h('div', { style: 'min-width:0' }, h('div.ent-name', u.name), h('div.ent-sub', u.protocol + (u.model >= 0 ? ' · model ' + u.model : '') + ' · ' + u.entity)),
        h('div.spacer'), off ? badge('No send pin', 'warn') : tog),
      disableAll(h('div.ac-body',
        h('div.ac-dial', minus, tv, plus, h('div.ac-now', power ? badge(cap(mode), 'ok') : badge('Off', 'plain'), h('div.dim.small', power ? 'as last sent' : 'sent on power on'))),
        h('div.field', { style: 'margin:0' }, h('span.lbl', 'Mode'), modeSeg.el),
        h('div.ac-row', h('div.field', { style: 'margin:0' }, h('span.lbl', 'Fan'), fanSeg.el), h('div.field', { style: 'margin:0' }, h('span.lbl', 'Swing'), swingSeg.el))), off),
      last ? h('div.last.' + (last.ok ? 'ok' : 'bad'), h('span', { style: 'color:' + (last.ok ? 'var(--ok)' : 'var(--crit)') }, last.ok ? '✓' : '✕'),
        h('div', h('b', cap(last.action)), ' - ' + (last.msg || ''), h('span.dim', last.at ? '  · ' + ago(last.at) : ''))) : h('div.last.none', h('span', '·'), h('div', 'Nothing sent yet: IR is one-way, so the gateway keeps what it sent.')),
      h('div.ent-foot', disableAll(resend, off), h('div.spacer'),
        h('button.small.ghost', { type: 'button', onclick: () => acSheet(ctx, u) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { type: 'button', onclick: () => deleteThing(ctx, 'unit_delete', u, 'The AC unit and its kept state are removed; ZIGMon loses this thermostat.') }, icon('trash'), 'Delete')));
  }
  async function climateSet(ctx, eid, args) {
    if (!ctx.hold || ctx.hold < Date.now() + 1200) ctx.hold = Date.now() + 1200;
    try {
      await api('/command', { entity: eid, action: 'set', args });
    } catch (e) { fail(e); ctx.hold = 0; }
    setTimeout(() => ctx.refresh && ctx.refresh(true), 700);
  }
  async function climateCmd(ctx, eid, action) {
    try {
      await api('/command', { entity: eid, action });
      if (action === 'resend') toast('Sending the whole state again...');
    } catch (e) { fail(e); }
    setTimeout(() => ctx.refresh && ctx.refresh(true), 700);
  }
  async function deleteThing(ctx, call, item, text) {
    if (!await confirmSheet('Delete ' + item.name + '?', text, 'Delete', 'danger')) return;
    try { await api('/m/' + ctx.id + '/x/' + call, { id: item.id }); toast('Deleted', 'ok'); render(); } catch (e) { fail(e); }
  }
  function acSheet(ctx, u) {
    openSheet(async (p, close) => {
      add(p, [h('h2', u ? 'Edit ' + u.name : 'Add an AC unit'), h('p.lead', 'The gateway sends IR as the unit\'s own remote would. Pick the brand (the protocol) the unit\'s remote uses; IRremoteESP8266 knows these.')]);
      const name = textIn(u ? u.name : '', { maxlength: 32, placeholder: 'Living room' });
      const proto = h('select', { 'aria-label': 'Brand / protocol' }, h('option', { value: '' }, 'Loading...'));
      const filter = textIn('', { placeholder: 'Filter: gree, daikin, mitsu...', 'aria-label': 'Filter the brands' });
      // the brands searched as they always were (letters and digits only, GREE_YAA = "gree yaa" = "greeyaa"), by the one search box
      const fqs = { phrase: true, rows: () => all, norm: (x) => String(x).toLowerCase().replace(/[^a-z0-9*\n]/g, ''), text: (x) => x,
        fields: [{ k: 'brand', label: 'Brand / protocol', also: ['protocol'], ex: 'GREE, DAIKIN, MIDEA', get: (x) => x.replace(/_/g, ' ') }] };
      const model = numIn(u ? u.model : -1, -1, 99);
      const tmin = numIn(u ? u.min : 16, 10, 30), tmax = numIn(u ? u.max : 30, 16, 35);
      const form = h('div.form-grid',
        h('div.wide', fld('Name', name)),
        h('label.field.wide', h('span', 'Brand / protocol'), h('div.inline', qsAttach(filter, fqs), proto), h('div.help', 'Not sure? Learn a button of its remote below: the capture shows the protocol (e.g. GREE, DAIKIN, MIDEA).')),
        fld('Model', model, '-1 = the protocol\'s default. Some protocols have models (Panasonic, Fujitsu, Gree, LG, Whirlpool...): the number of the library\'s model list.'),
        h('div.inline', fld('Min °C', tmin), fld('Max °C', tmax)));
      const ok = h('button.primary', { type: 'button' }, u ? 'Save' : 'Add');
      add(p, [form, h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      let all = [];
      const fill = () => {
        const q = qsCompile(filter.value, fqs);
        const cur = proto.value || (u ? u.protocol : '');
        clear(proto);
        const list = q ? all.filter(q) : all;
        for (const x of list) proto.appendChild(h('option', { value: x }, x.replace(/_/g, ' ')));
        if (!list.length) proto.appendChild(h('option', { value: '' }, 'No match'));
        if (list.includes(cur)) proto.value = cur;
      };
      filter.addEventListener('input', fill);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        if (!name.value.trim()) { name.classList.add('bad'); name.focus(); throw new Error('Name: required'); }
        if (!proto.value) throw new Error('Choose the brand / protocol');
        const body = { name: name.value.trim(), protocol: proto.value, model: Number(model.value === '' ? -1 : model.value), min: Number(tmin.value), max: Number(tmax.value) };
        if (u) body.id = u.id;
        await api('/m/ir/x/unit', body);
        close();
        toast(u ? 'Saved' : 'AC unit added: ZIGMon sees it as a thermostat', 'ok');
        render();
      }));
      try { all = ((await api('/m/ir/x/protocols')).protocols || []).slice().sort(); } catch (e) { fail(e); }
      fill();
    });
  }
  function irCaptureRow(ctx, c, buttons) {
    const what = c.kind === 'raw' ? 'raw, ' + c.timings + ' timings (' + c.bytes + ' bytes)' : c.kind === 'state' ? (c.bits / 8) + '-byte AC state' : c.bits + ' bits';
    const test = h('button.small', { type: 'button', disabled: c.kind === 'none' }, icon('play'), 'Test');
    test.addEventListener('click', () => testSend(ctx, { capture: c.n }, test, c.protocol));
    const keep = h('button.small.primary', { type: 'button', disabled: c.kind === 'none', onclick: () => saveButtonSheet(ctx, c, buttons) }, icon('plus'), 'Save as button');
    return h('div.item.cap',
      h('div.cap-n', '#' + c.n),
      h('div', { style: 'min-width:0;flex:1' },
        h('div.t', c.protocol === 'UNKNOWN' ? 'Unknown protocol' : c.protocol, ' ', h('span.dim.small', what)),
        h('div.s.mono.val', c.value || ''),
        c.error ? h('div.s', { style: 'color:var(--crit)' }, c.error) : null),
      c.match ? badge('= ' + c.match, 'info') : null,
      h('div.cap-acts', test, keep));
  }
  function remoteNames(buttons) { return [...new Set(buttons.map((b) => b.remote).filter(Boolean))].sort(); }
  function saveButtonSheet(ctx, c, buttons) {
    openSheet((p, close) => {
      const name = textIn('', { maxlength: 32, placeholder: 'Power' });
      const remote = textIn(remoteNames(buttons)[0] || '', { maxlength: 24, placeholder: 'Living room TV', list: 'remotes' });
      const ok = h('button.primary', { type: 'button' }, 'Save button');
      add(p, [h('h2', 'Save as a button'), h('p.lead', h('span.mono', c.code || ''), h('br'), 'It becomes a button entity ZIGMon can press.'),
        h('div.form-grid', fld('Name', name), fld('Remote', remote, 'Buttons of one remote are grouped (a remote = a name).')),
        h('datalist#remotes', remoteNames(buttons).map((r) => h('option', { value: r }))),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        if (!name.value.trim()) { name.classList.add('bad'); name.focus(); throw new Error('Name: required'); }
        const r = await api('/m/ir/x/save', { capture: c.n, name: name.value.trim(), remote: remote.value.trim() });
        close();
        toast('Saved as ' + r.entity, 'ok');
        render();
      }));
    });
  }
  function buttonSheet(ctx, b) {
    openSheet((p, close) => {
      const buttons = (ctx.d.items || []).filter((x) => x.kind === 'button');
      const name = textIn(b.name, { maxlength: 32 });
      const remote = textIn(b.remote, { maxlength: 24, list: 'remotes2' });
      const ok = h('button.primary', { type: 'button' }, 'Save');
      const test = h('button', { type: 'button' }, icon('play'), 'Test');
      test.addEventListener('click', () => testSend(ctx, { button: b.id }, test, b.name));
      const del = h('button.danger', { type: 'button', onclick: () => { close(); deleteThing(ctx, 'button_delete', b, 'The learned code is erased; ZIGMon loses this button.'); } }, icon('trash'), 'Delete');
      add(p, [h('h2', b.name), h('p.lead', h('span.mono', b.code), ' · ', b.entity),
        h('div.form-grid', fld('Name', name), fld('Remote', remote)),
        h('datalist#remotes2', remoteNames(buttons).map((r) => h('option', { value: r }))),
        h('div.actions', del, test, h('div.spacer'), h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        await api('/m/ir/x/button', { id: b.id, name: name.value.trim(), remote: remote.value.trim() });
        close();
        toast('Saved', 'ok');
        render();
      }));
    });
  }

  // ---- 433 MHz -------------------------------------------------------------------------------------------------
  const RF_WIRING = {
    cc1101: [
      'CC1101 (3.3 V only)    ESP32-S3',
      '  VCC ──────────────── 3V3',
      '  GND ──────────────── GND',
      '  SCK ──────────────── GPIO 12',
      '  MISO (SO) ────────── GPIO 13',
      '  MOSI (SI) ────────── GPIO 11',
      '  CSN ──────────────── GPIO 10',
      '  GDO0 ─────────────── GPIO 6  data',
      '  GDO2 ─────────────── GPIO 7  optional',
      '  ANT: a 17.3 cm wire (λ/4 at 433.92 MHz)',
    ].join('\n'),
    ook: [
      'Transmitter (FS1000A)',
      '  DATA ── GPIO 6',
      '  VCC ─── 5V     GND ── GND',
      '',
      'Receiver (RXB6, SRX882)',
      '  DATA ─[10 kΩ]─┬── GPIO 7',
      '                └[20 kΩ]─ GND',
      '  VCC ─── 5V     GND ── GND',
      '  (the divider: 5 V DATA → 3.3 V)',
      'Antennas: 17.3 cm wires',
    ].join('\n'),
  };
  function rfView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    const items = d.items || [];
    ctx.cards.className = 'irrf';
    clear(ctx.cards);
    ctx.rfRadio = ctx.rfRadio || st.radio || 'cc1101';
    const P = {};
    for (const k of ['sck', 'miso', 'mosi', 'csn', 'gdo0', 'gdo2', 'tx_pin', 'rx_pin']) P[k] = pinIn(st[k]);
    const mhz = h('input', { type: 'number', step: '0.01', min: 300, max: 928, inputmode: 'decimal', value: ((st.freq_khz || 433920) / 1000).toFixed(2), 'aria-label': 'MHz' });
    const reps = numIn(st.repeat || 10, 1, 30);
    const rep = h('input', { type: 'checkbox', checked: st.report !== false });
    const radioSeg = segmented([['cc1101', 'CC1101 (SPI)'], ['ook', 'Plain OOK pair']], ctx.rfRadio, (v) => { ctx.rfRadio = v; ctx.dirty = true; rfView(ctx); });
    const values = (en) => {
      const v = { enabled: en, radio: ctx.rfRadio, freq_khz: Math.round(Number(mhz.value) * 1000), repeat: Number(reps.value) || 10, report: rep.checked };
      const keys = ctx.rfRadio === 'cc1101' ? ['sck', 'miso', 'mosi', 'csn', 'gdo0', 'gdo2'] : ['tx_pin', 'rx_pin'];
      for (const k of keys) v[k] = readPin(P[k], k.toUpperCase().replace('_PIN', ''));
      return v;
    };
    const save = h('button.primary', { type: 'button' }, 'Save');
    save.addEventListener('click', () => saveModule(ctx, values(on), save, '433 MHz: saved'));
    const cc = ctx.rfRadio === 'cc1101';
    // the switch is the bar at the top (modBar): on once the radio's pins are set (as checkRf wants them)
    const pin = (k) => Number(P[k].value === '' ? -1 : P[k].value);
    ctx.own = {
      set: (en) => ownSwitch(ctx, values(en), en ? '433 MHz is on' : '433 MHz is off'),
      why: () => st.library === false ? 'This firmware was built without rc-switch: it cannot be switched on.'
        : (cc ? ['sck', 'miso', 'mosi', 'csn', 'gdo0'].some((k) => pin(k) < 0) : pin('tx_pin') < 0 && pin('rx_pin') < 0) ? pinsFirst(st) : null,
    };
    const pinsGrid = cc
      ? h('div.pin-grid', fld('SCK', P.sck), fld('MISO', P.miso), fld('MOSI', P.mosi), fld('CSN', P.csn), fld('GDO0', P.gdo0), fld('GDO2', P.gdo2))
      : h('div.pin-grid', fld('Transmitter DATA', P.tx_pin), fld('Receiver DATA', P.rx_pin));
    const setCard = dirtyOn(ctx, h('div.card',
      h('h2', icon('radio'), '433 MHz'),
      st.library === false ? banner('warn', 'alert', 'This firmware was built without rc-switch (GW_WITH_RF433 0).') : null,
      h('div.field', h('span.lbl', 'Radio'), radioSeg.el),
      pinsGrid,
      h('div.help', { style: 'margin:-4px 0 12px' }, cc ? 'GDO0 carries the data both ways; GDO2 (optional) a separate receive line. -1 = none.' : 'Either one may be -1 (send only, or receive only).'),
      h('div.form-grid',
        fld('Frequency (MHz)', mhz, cc ? 'The CC1101 tunes 300-348, 387-464 and 779-928 MHz.' : 'Fixed by the modules (433.92); a note only.'),
        fld('Repeats per send', reps, 'Most sockets want 5-10.'),
        switchFld(rep, 'Report received codes', 'Each new code: an rf_received event.')),
      h('div.card-foot', h('div.help', on ? (st.radio_ok ? 'Radio up' : st.radio_problem || 'Starting the radio...') : 'Off: no pins are touched, no radio.'), save)));
    setCard.addEventListener('input', () => barSync(ctx));
    add(ctx.cards, [on && st.radio_problem ? banner('crit', 'alert', st.radio_problem) : null,
      h('div.grid.g2', setCard, wiringCard('Wiring', RF_WIRING[ctx.rfRadio],
        cc ? 'Safe S3 SPI pins: the FSPI defaults 10-13. Keep the CC1101 on 3.3 V: its pins are not 5 V tolerant.' : 'A superheterodyne receiver (RXB6, SRX882) hears far better than the cheap regenerative ones.', ctx.pins, 'rf433'))]);
    queueMicrotask(() => barSync(ctx));
    if (!on) return;

    add(ctx.cards, section('Learned codes', items.length ? badge(items.length + ' code' + (items.length === 1 ? '' : 's'), 'plain') : null));
    const g = h('div.grid.g3');
    if (!items.length) g.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('radio'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'Nothing learned yet'),
      'Start learning below and press the remote\'s buttons, ring the doorbell, or walk past the PIR.'));
    for (const it of items) g.appendChild(rfCard(ctx, it));
    ctx.cards.appendChild(g);
    add(ctx.cards, section('Learn'));
    ctx.cards.appendChild(learnCard(ctx, 'Catch the codes of remotes and sensors, then keep them as a button, a switch (an on/off pair) or a sensor.', (c, caps) => rfCaptureRow(ctx, c, caps), 'Press the remote\'s buttons, or trigger the sensor.'));
  }
  function rfCard(ctx, it) {
    const e = (ctx.d.entities || []).find((x) => x.id === it.entity) || { id: it.entity, name: it.name, type: 'button', actions: [] };
    const st = ctx.d.states[it.entity] || {}, a = st.attrs || {};
    const off = st.available === false;
    let head, body = null;
    if (it.kind === 'switch') {
      const t = h('input.toggle', { type: 'checkbox', checked: st.value === 'on', disabled: off, 'aria-label': it.name });
      t.addEventListener('change', () => sendCommand(ctx, e, t.checked ? 'on' : 'off'));
      head = t;
      body = h('div.ent-meta', h('span', 'ON ', h('span.mono', it.code)), h('span', 'OFF ', h('span.mono', it.off_code)), h('span', badge('assumed', 'plain')));
    } else if (it.kind === 'sensor') {
      head = st.value === true ? badge('Triggered', 'warn') : badge('Quiet', 'plain');
      body = h('div.ent-meta', h('span.mono', it.code), h('span', 'true for ' + it.hold + ' s'), a.last_seen ? h('span', 'seen ' + ago(a.last_seen)) : h('span', 'not seen yet'));
    } else {
      const press = h('button', { type: 'button', disabled: off }, icon('bolt'), 'Press');
      press.addEventListener('click', () => runAction(ctx, e, 'press', press));
      head = press;
      body = h('div.ent-meta', h('span.mono', it.code));
    }
    const icn = it.kind === 'switch' ? 'switch' : it.kind === 'sensor' ? 'bell' : 'radio';
    const cls = it.kind === 'switch' && st.value === 'on' ? 'on' : it.kind === 'sensor' && st.value === true ? 'unlocked' : 'none';
    return h('div.card.ent',
      h('div.ent-head', h('div.ent-icon.' + cls, icon(icn)), h('div', { style: 'min-width:0' }, h('div.ent-name', it.name), h('div.ent-sub', cap(it.kind === 'sensor' ? 'binary sensor' : it.kind) + ' · ' + it.entity)), h('div.spacer'), off ? badge('Radio down', 'crit') : head),
      body,
      h('div.ent-foot', it.kind !== 'sensor' ? h('button.small.ghost', { type: 'button', title: 'Send it once', onclick: (ev) => testSend(ctx, { entity: it.entity, off: false }, ev.currentTarget, it.name) }, icon('play'), 'Test') : null,
        h('div.spacer'),
        h('button.small.ghost', { type: 'button', onclick: () => rfEditSheet(ctx, it) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { type: 'button', onclick: () => deleteThing(ctx, 'entry_delete', it, 'The learned code is erased; ZIGMon loses this entity.') }, icon('trash'), 'Delete')));
  }
  function rfCaptureRow(ctx, c, caps) {
    const test = h('button.small', { type: 'button' }, icon('play'), 'Test');
    test.addEventListener('click', () => testSend(ctx, { capture: c.n }, test, c.code));
    return h('div.item.cap',
      h('div.cap-n', '#' + c.n),
      h('div', { style: 'min-width:0;flex:1' },
        h('div.t.mono', c.code),
        h('div.s', 'protocol ' + c.protocol + ' · ' + c.bits + ' bits · ' + c.pulse + ' µs' + (c.count > 1 ? ' · ×' + c.count : '') + (c.at ? ' · ' + ago(c.at) : ''))),
      c.match ? badge('= ' + c.match, 'info') : c.pair_with ? badge('pair with #' + c.pair_with + '?', 'plain') : null,
      h('div.cap-acts', test,
        h('button.small', { type: 'button', onclick: () => rfSaveSheet(ctx, c, caps, 'button') }, 'Button'),
        h('button.small', { type: 'button', onclick: () => rfSaveSheet(ctx, c, caps, 'switch') }, 'Switch'),
        h('button.small', { type: 'button', onclick: () => rfSaveSheet(ctx, c, caps, 'sensor') }, 'Sensor')));
  }
  function rfSaveSheet(ctx, c, caps, kind) {
    openSheet((p, close) => {
      const name = textIn('', { maxlength: 32, placeholder: kind === 'switch' ? 'Lamp socket' : kind === 'sensor' ? 'Front door' : 'Doorbell' });
      const others = caps.filter((x) => x.n !== c.n);
      const offSel = h('select', { 'aria-label': 'The OFF code' }, others.map((x) => h('option', { value: x.n }, '#' + x.n + '  ' + x.code)));
      const pre = others.find((x) => x.pair_with === c.n) || others.find((x) => c.pair_with === x.n);
      if (pre) offSel.value = String(pre.n);
      const hold = numIn(5, 1, 3600);
      const ok = h('button.primary', { type: 'button' }, 'Save ' + kind);
      const lead = { button: 'A button entity: ZIGMon presses it to send this code.', switch: 'A switch entity (a remote socket): this is the ON code, choose the OFF code. Its state is assumed from the last code sent or heard.', sensor: 'A binary_sensor entity: true for the hold time after this code is received (a PIR, a door contact, a doorbell button).' }[kind];
      add(p, [h('h2', 'Save as a ' + (kind === 'sensor' ? 'sensor' : kind)), h('p.lead', h('span.mono', c.code), h('br'), lead),
        h('div.form-grid', fld('Name', name),
          kind === 'switch' ? (others.length ? fld('OFF code', offSel, 'Press the remote\'s OFF button while learning to catch it.') : h('div.banner.warn', 'Catch the OFF code too: press the remote\'s OFF button while learning.')) : null,
          kind === 'sensor' ? fld('Hold (s)', hold, 'How long it stays true after the code (5 s by default).') : null),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        if (!name.value.trim()) { name.classList.add('bad'); name.focus(); throw new Error('Name: required'); }
        const body = { capture: c.n, kind, name: name.value.trim() };
        if (kind === 'switch') { if (!others.length) throw new Error('Catch the OFF code first'); body.off = Number(offSel.value); }
        if (kind === 'sensor') body.hold = Number(hold.value) || 5;
        const r = await api('/m/rf433/x/save', body);
        close();
        toast('Saved as ' + r.entity, 'ok');
        render();
      }));
    });
  }
  function rfEditSheet(ctx, it) {
    openSheet((p, close) => {
      const name = textIn(it.name, { maxlength: 32 });
      const hold = numIn(it.hold || 5, 1, 3600);
      const ok = h('button.primary', { type: 'button' }, 'Save');
      add(p, [h('h2', it.name), h('p.lead', h('span.mono', it.code + (it.off_code ? ' / ' + it.off_code : '')), ' · ', it.entity),
        h('div.form-grid', fld('Name', name), it.kind === 'sensor' ? fld('Hold (s)', hold) : null),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        const body = { id: it.id, name: name.value.trim() };
        if (it.kind === 'sensor') body.hold = Number(hold.value);
        await api('/m/rf433/x/entry', body);
        close();
        toast('Saved', 'ok');
        render();
      }));
    });
  }

  // ---- (1.2.0) Light remotes ------------------------------------------------------------------------------------
  // The settings (the backends, the nRF24's pins and its wiring), which lamps need what, the remotes as
  // cards with a control row per light (on/off, brightness, colour temperature, colour, the remote's
  // own keys), Pair / Unpair for an id of our own, and the Detect panel: what it heard (Clone), what
  // the sniffer heard (Listen), and the raw captures (Save as key).
  const LR_WIRING = [
    'nRF24L01+ (3.3 V only)   ESP32-S3-DevKitC-1',
    '  seen from the top, antenna up:',
    '  1 GND ──────────────── GND',
    '  2 VCC ──┬───────────── 3V3',
    '          └─ 10 µF ─ GND (at the module)',
    '  3 CE ───────────────── GPIO 16',
    '  4 CSN ──────────────── GPIO 17',
    '  5 SCK ──────────────── GPIO 12  ┐ shared with',
    '  6 MOSI ─────────────── GPIO 11  │ a CC1101',
    '  7 MISO ─────────────── GPIO 13  ┘ (433 MHz)',
    '  8 IRQ    not connected (optional)',
    '  header: 1|2 top row, 3|4, 5|6, 7|8 down',
    '  (GPIO 10 stays the CC1101\'s CSN)',
  ].join('\n');
  const LR_FUNCS = [['none', 'Nothing (a button)'], ['on', 'On'], ['off', 'Off'], ['toggle', 'On/off (toggle)'], ['bright_up', 'Brighter'],
    ['bright_down', 'Dimmer'], ['warmer', 'Warmer'], ['cooler', 'Cooler'], ['night', 'Night'], ['white', 'White'], ['full', 'Full'],
    ['half', 'Half'], ['mode', 'Mode / effect'], ['speed_up', 'Faster'], ['speed_down', 'Slower']];
  function lrView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    ctx.cards.className = 'irrf lr';
    clear(ctx.cards);
    if (ctx.lrNrf === undefined) ctx.lrNrf = !!st.nrf24;
    if (ctx.lrBle === undefined) ctx.lrBle = !!st.ble;
    // (EFR32) the 2.4 GHz radio: the board's EFR32 or an nRF24L01+
    const efrOk = !!st.efr32_available;
    if (ctx.lrR24 === undefined) ctx.lrR24 = st.radio24 || 'nrf24';
    const viaEfr = efrOk && ctx.lrR24 === 'efr32';
    const r24 = efrOk ? segmented([['efr32', 'EFR32 (ZIGMon radio)'], ['nrf24', 'nRF24L01+']], ctx.lrR24, (v) => { ctx.lrR24 = v; ctx.dirty = true; lrView(ctx); }) : null;
    const nrf = h('input', { type: 'checkbox', checked: ctx.lrNrf }), ble = h('input', { type: 'checkbox', checked: ctx.lrBle });
    nrf.addEventListener('change', () => { ctx.lrNrf = nrf.checked; ctx.dirty = true; lrView(ctx); });
    ble.addEventListener('change', () => { ctx.lrBle = ble.checked; ctx.dirty = true; });
    const P = {};
    for (const k of ['sck', 'miso', 'mosi', 'csn', 'ce', 'irq']) P[k] = pinIn(st[k]);
    ctx.lrPa = ctx.lrPa || String(st.pa === undefined ? 2 : st.pa);
    const pa = segmented([['0', 'Min'], ['1', 'Low'], ['2', 'High'], ['3', 'Max']], ctx.lrPa, (v) => { ctx.lrPa = v; ctx.dirty = true; });
    const reps = numIn(st.repeats || 20, 1, 100);
    const rep = h('input', { type: 'checkbox', checked: st.report !== false });
    const values = (en) => {
      const v = { enabled: en, nrf24: ctx.lrNrf, ble: ctx.lrBle, pa: Number(ctx.lrPa), repeats: Number(reps.value) || 20, report: rep.checked };
      if (efrOk) v.radio24 = ctx.lrR24;
      if (ctx.lrNrf && !viaEfr) for (const k of Object.keys(P)) v[k] = readPin(P[k], k.toUpperCase());
      return v;
    };
    const save = h('button.primary', { type: 'button' }, 'Save');
    save.addEventListener('click', () => saveModule(ctx, values(on), save, 'Light remotes: saved'));
    // the switch is the bar at the top (modBar); BLE needs no pins, so it can always be switched on
    ctx.own = { set: (en) => ownSwitch(ctx, values(en), en ? 'Light remotes are on' : 'Light remotes are off'), why: () => null };
    const status = [];
    if (on && st.nrf24) status.push(st.radio_ok ? (st.chip || 'nRF24L01+') + ' up' : st.radio_problem || (viaEfr ? 'Waiting for the EFR32...' : 'Starting the nRF24...'));
    if (on && st.ble) status.push(st.ble_ok ? (st.ble_via_efr32 ? 'BLE ready (sent by the EFR32)' : 'BLE ready') : 'BLE starting...');
    const setCard = dirtyOn(ctx, h('div.card',
      h('h2', icon('bulb'), 'Light remotes'),
      st.library === false ? banner('info', 'info', 'Built without RF24 (GW_WITH_RF24 0): BLE lamps only.') : null,
      h('div.form-grid',
        switchFld(ble, 'BLE: the ESP32\'s own radio', 'BLE lamps paired and driven directly. No extra hardware.'),
        st.library === false && !efrOk ? null : switchFld(nrf, efrOk ? '2.4 GHz remotes' : 'nRF24L01+ on SPI', 'Mi-Light and other proprietary 2.4 GHz remotes. Optional.')),
      ctx.lrNrf && efrOk ? h('div.field', h('span.lbl', '2.4 GHz radio'), r24.el, h('div.help', viaEfr
        ? 'The board\'s EFR32 running ZIGMon radio (the EFR32 radio module, its "2.4 GHz remotes" on). Nothing to wire.'
        : 'An nRF24L01+ on pads you soldered wires to.')) : null,
      ctx.lrNrf && !viaEfr && st.library !== false ? [
        h('div.pin-grid', fld('SCK', P.sck), fld('MISO', P.miso), fld('MOSI', P.mosi), fld('CSN', P.csn), fld('CE', P.ce), fld('IRQ', P.irq)),
        h('div.help', { style: 'margin:-4px 0 12px' }, 'SCK, MISO and MOSI may be the CC1101\'s (433 MHz) too; CSN and CE are its own. IRQ -1 = not connected.'),
        on && st.nrf24 ? lrTestRow(ctx) : null,
        h('div.field', h('span.lbl', 'Transmit power'), pa.el, h('div.help', 'High by default. Max can brown out a plain module on a weak 3.3 V.'))] : null,
      h('div.form-grid',
        fld('Repeats per command', reps, 'Packets per command (20 by default).'),
        switchFld(rep, 'Report heard keys', 'Each key heard: an lr_received event.')),
      h('div.card-foot', h('div.help', on ? status.join(' · ') || 'Switch a radio on.' : 'Off: no radio, no pins, no entities.'), save)));
    const needs = h('div.card.lr-needs',
      h('h2', icon('info'), 'Which lamps need what'),
      h('div.lr-need', h('b', icon('bulb'), 'The ESP32 alone (BLE)'), h('div.help', 'Lamps of the LampSmart Pro, FanLamp Pro and ZhiJia apps and their remotes (BLE advertisements): pair the gateway directly, or clone the lamp\'s BLE remote. Nothing to wire.')),
      h('div.lr-need', h('b', icon('radio'), efrOk ? 'Needs the EFR32 (or an nRF24L01+)' : 'Needs an nRF24L01+'), h('div.help', 'Mi-Light / MiBoxer remotes (FUT0xx; RGB+CCT, CCT, RGBW, 8-zone), and other proprietary 2.4 GHz remotes (PL1167 / XN297 style chips): clone them by protocol, or sniff and learn their keys raw.')),
      h('div.help', 'Not sure? Switch BLE on, press Detect and press your remote\'s keys: what it hears tells.'));
    add(ctx.cards, [on && st.nrf24 && st.radio_problem ? banner('crit', 'alert', st.radio_problem) : null,
      h('div.grid.g2', setCard, ctx.lrNrf && !viaEfr && st.library !== false ? wiringCard('Wiring the nRF24L01+', LR_WIRING,
        'Only 3.3 V: the module is not 5 V tolerant. Solder a 10 µF (or more) capacitor across VCC and GND right at the module: clones need it even more, and a PA+LNA module wants its own 3.3 V regulator. A PCB-antenna module reaches a room or two; the PA+LNA one much further.', ctx.pins, 'lightremote') : needs)]);
    if (ctx.lrNrf && !viaEfr && st.library !== false) ctx.cards.appendChild(needs);
    if (!on) return;
    const items = (d.items || []).filter((x) => x.kind === 'remote');
    const addBtn = h('button.primary', { type: 'button', onclick: () => lrAddSheet(ctx) }, icon('plus'), 'Add a light');
    add(ctx.cards, section('Lights', items.length ? h('span.badge.plain.hide-phone', items.length + ' remote' + (items.length === 1 ? '' : 's')) : null, addBtn));
    const g = h('div.grid.g2');
    if (!items.length) g.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('bulb'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No lamp yet'),
      'Detect below and press your remote\'s keys to clone it, or Add a light to pair the gateway\'s own ID with a lamp.'));
    for (const it of items) g.appendChild(lrRemoteCard(ctx, it));
    ctx.cards.appendChild(g);
    if (st.nrf24 && st.library !== false) ctx.cards.appendChild(lrRf002Find(ctx));
    add(ctx.cards, section('Detect'));
    ctx.cards.appendChild(lrDetectCard(ctx));
    if (st.nrf24 && st.library !== false) {
      add(ctx.cards, section('Radio diagnostics'));
      ctx.cards.appendChild(lrDiagCard(ctx));
    }
  }
  // "Test radio", end to end: SPI (a register read back), CE and the transmitter (a packet sent with a CE
  // pulse), the receiver (the gateway's own Wi-Fi heard), and what that says about the supply
  const LR_STEP_IC = { ok: 'check', warn: 'alert', fail: 'x', skip: 'minus' };
  function lrTestSteps(t) {
    if (!t) return h('div.help', 'Checks the module end to end in about 2 s: SPI, the CE line and the transmitter (one test packet), the receiver (the gateway\'s own Wi-Fi) - and says which wire or part to look at.');
    const steps = t.steps || [];
    const fails = steps.filter((x) => x.level === 'fail').length, warns = steps.filter((x) => x.level === 'warn').length;
    const cls = !t.ok ? 'bad' : warns ? 'warn' : 'ok';
    return [h('div.res-sum.lr-test-sum.' + cls, icon(!t.ok ? 'alert' : warns ? 'alert' : 'check'),
      h('div', h('div.t', !t.ok ? (steps.length ? 'Failed: ' + steps.find((x) => x.level === 'fail').label : 'Test radio failed') : warns ? 'It works, with a warning: ' + steps.find((x) => x.level === 'warn').label : 'The radio works end to end'),
        h('div.dim.small', steps.length ? steps.length + ' steps · ' + ([fails ? fails + ' failed' : '', warns ? warns + ' warning' + (warns > 1 ? 's' : '') : ''].filter(Boolean).join(', ') || 'all passed') : t.text))),
    steps.length ? h('ol.lr-tsteps', steps.map((x) => h('li.lr-tstep.' + x.level, h('span.lr-tic', icon(LR_STEP_IC[x.level] || 'minus')),
      h('div', h('b', x.label, x.level === 'skip' ? h('span.dim', ' · skipped') : null), h('div.lr-ttext', x.text))))) : null];
  }
  async function lrRunTest(ctx, btn, res) {
    await withBusy(btn, async () => {
      clear(res);
      add(res, h('div.help.lr-test-run', 'Testing: SPI, then one packet with a CE pulse, then about a second of listening to the gateway\'s own Wi-Fi...'));
      await api('/m/lightremote/x/radio_test', {});
      let r = null;
      for (let i = 0; i < 25; i++) {
        await new Promise((ok) => setTimeout(ok, 400));
        r = await api('/m/lightremote/x/radio_test').catch(() => null);
        if (r && !r.running) break;
      }
      ctx.lrTest = r && !r.running ? r : { ok: false, text: 'No answer from the gateway in time' };
      ctx.dirty = false;
      clear(res);
      add(res, lrTestSteps(ctx.lrTest));
      if (ctx.drawDiag) { ctx.diag = await api('/m/lightremote/x/diag').catch(() => ctx.diag); ctx.drawDiag(); }
    });
  }
  function lrTestRow(ctx) {
    const res = h('div.lr-test-res', lrTestSteps(ctx.lrTest && ctx.lrTest.done !== false ? ctx.lrTest : null));
    const b = h('button.small', { type: 'button' }, icon('radio'), 'Test radio');
    b.addEventListener('click', () => lrRunTest(ctx, b, res));
    ctx.lrTestBtn = b;
    if (!ctx.lrTestLoaded) {
      ctx.lrTestLoaded = true;
      api('/m/lightremote/x/radio_test').then((r) => {
        if (!r || r.running || !r.done || ctx.lrTest) return;
        ctx.lrTest = r;
        clear(res);
        add(res, lrTestSteps(r));
      }).catch(() => null);
    }
    return h('div.lr-test', h('div.lr-test-head', b, h('span.help', 'SPI, CE, transmitter, receiver')), res);
  }
  function lrSt(ctx, eid) { return ctx.d.states[eid] || {}; }
  function lrEnt(ctx, eid) { return (ctx.d.entities || []).find((x) => x.id === eid) || { id: eid, actions: [], attrs: [], features: [] }; }
  function lrSet(ctx, eid, attr, value) {
    api('/command', { entity: eid, action: 'set', args: { attr, value } }).then((r) => { if (r.job) S.jobs[r.job] = { label: attr + ' ' + value }; }).catch(fail);
    const st = ctx.d.states[eid] = ctx.d.states[eid] || {};
    st.attrs = Object.assign({}, st.attrs, { [attr]: value });
    setTimeout(() => ctx.refresh && ctx.refresh(), 900);
  }
  function lrDo(ctx, eid, action, btn) {
    return withBusy(btn, async () => {
      const r = await api('/command', { entity: eid, action });
      if (r.job) S.jobs[r.job] = { label: action };
      setTimeout(() => ctx.refresh && ctx.refresh(), 700);
    });
  }
  function lrMired(k) { return Math.round(1e6 / k); }
  function lrLightRow(ctx, it, l) {
    const e = lrEnt(ctx, l.entity), st = lrSt(ctx, l.entity), a = st.attrs || {}, f = e.features || [];
    const acts = e.actions || [];
    const off = st.available === false;
    const t = h('input.toggle', { type: 'checkbox', checked: st.value === 'on', disabled: off, 'aria-label': l.name });
    t.addEventListener('change', () => sendCommand(ctx, e, t.checked ? 'on' : 'off'));
    const rows = [];
    if (f.includes('brightness')) rows.push(h('div.lr-ctl', h('span.lbl', icon('sun'), 'Brightness'), slider(1, 100, 1, a.brightness || 100, (v) => lrSet(ctx, l.entity, 'brightness', v), ctx, off)));
    else if (f.includes('brightness_step')) rows.push(h('div.lr-ctl', h('span.lbl', icon('sun'), 'Brightness'), h('div.lr-steps', lrStepBtn(ctx, l.entity, 'brightness', -10, '−'), h('b', (a.brightness || 0) + ' %'), lrStepBtn(ctx, l.entity, 'brightness', 10, '+'))));
    if (f.includes('color_temp')) {
      const k = a.kelvin || 4000;
      const r = slider(2700, 6500, 100, Math.round(k / 100) * 100, (v) => lrSet(ctx, l.entity, 'color_temp', lrMired(v)), ctx, off);
      r.classList.add('lr-ct');
      r.querySelector('output').textContent = k + ' K';
      r.querySelector('input').addEventListener('input', (ev) => { r.querySelector('output').textContent = ev.target.value + ' K'; });
      rows.push(h('div.lr-ctl', h('span.lbl', icon('thermo'), 'Colour temperature'), r));
    } else if (f.includes('color_temp_step')) {
      rows.push(h('div.lr-ctl', h('span.lbl', icon('thermo'), 'Colour temperature'), h('div.lr-steps', lrStepBtn(ctx, l.entity, 'color_temp', 22, 'Warmer'), h('b', (a.kelvin || '–') + ' K'), lrStepBtn(ctx, l.entity, 'color_temp', -22, 'Cooler'))));
    }
    if (f.includes('color')) {
      const c = h('input.lr-color', { type: 'color', value: a.color || '#ffffff', disabled: off, 'aria-label': 'Colour' });
      c.addEventListener('change', () => lrSet(ctx, l.entity, 'color', c.value));
      rows.push(h('div.lr-ctl', h('span.lbl', icon('drop'), 'Colour'), h('div.lr-colorrow', c, f.includes('saturation') ? slider(0, 100, 1, a.saturation === undefined ? 100 : a.saturation, (v) => lrSet(ctx, l.entity, 'saturation', v), ctx, off) : null)));
    }
    const keys = [['night', 'moon', 'Night'], ['white', 'sun', 'White'], ['full', 'sun', 'Full'], ['half', 'sun', 'Half'], ['mode', 'wave', 'Mode']]
      .filter((x) => acts.includes(x[0])).map((x) => h('button.small', { type: 'button', disabled: off, onclick: (ev) => lrDo(ctx, l.entity, x[0], ev.currentTarget) }, icon(x[1]), x[2]));
    const mode = a.mode === 'night' && st.value === 'on' ? badge('night', 'info') : a.mode === 'color' && st.value === 'on' ? badge('colour', 'info') : null;
    return h('div.lr-light' + (st.value === 'on' ? '.on' : ''),
      h('div.lr-light-head', h('div.ent-icon.' + (st.value === 'on' ? 'on' : 'none'), icon('bulb')),
        h('div', { style: 'min-width:0;flex:1' }, h('div.ent-name', l.name, mode, h('span.badge.plain.lr-assumed', { title: 'These lamps do not report: the state is what was sent or heard' }, 'assumed')),
          h('div.ent-sub', a.heard ? 'remote heard ' + ago(a.heard) : a.source === 'sent' ? 'last set from here' : l.entity)),
        off ? badge('Radio down', 'crit') : t),
      rows, keys.length ? h('div.lr-keys', keys) : null,
      acts.includes('pair') && !it.cloned ? h('div.lr-pair', h('button.small.ghost', { type: 'button', onclick: () => lrPairSheet(ctx, it, l, false) }, icon('link'), 'Pair'),
        h('button.small.ghost', { type: 'button', onclick: () => lrPairSheet(ctx, it, l, true) }, icon('x'), 'Unpair')) : null);
  }
  function lrStepBtn(ctx, eid, attr, delta, label) {
    return h('button.small', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => {
      await api('/command', { entity: eid, action: 'step', args: { attr, delta } });
      setTimeout(() => ctx.refresh && ctx.refresh(), 700);
    }) }, label);
  }
  // ---- (1.3.0) SN-RF002 remotes: receive only (PROTOCOL.md 11.9.6) -----------------------------------------
  const LR_RF002_WHY = 'Receive only: this remote uses a rolling code with anti-replay - the gateway can follow it but cannot send.';
  const LR_KEY_LABEL = { on: 'On', off: 'Off', full: 'Full', half: 'Half', sun: 'Sun (white)', night: 'Night', up: 'Brighter', down: 'Dimmer',
    left: 'Warmer', right: 'Cooler', a_on: 'A on', a_off: 'A off', b_on: 'B on', b_off: 'B off', c_on: 'C on', c_off: 'C off', d_on: 'D on', d_off: 'D off' };
  function lrKeyLabel(n) { return LR_KEY_LABEL[n] || n; }
  // a light of a receive-only remote: what the lamp likely is, no controls
  function lrRoLightRow(ctx, l) {
    const st = lrSt(ctx, l.entity), a = st.attrs || {}, on = st.value === 'on';
    const vals = [];
    if (a.brightness !== undefined) vals.push(h('span.lr-ro-v', icon('sun'), a.brightness + ' %'));
    if (a.kelvin) vals.push(h('span.lr-ro-v', icon('thermo'), a.kelvin + ' K'));
    const mode = a.mode === 'night' && on ? badge('night', 'info') : null;
    return h('div.lr-light' + (on ? '.on' : ''),
      h('div.lr-light-head', h('div.ent-icon.' + (on ? 'on' : 'none'), icon('bulb')),
        h('div', { style: 'min-width:0;flex:1' }, h('div.ent-name', l.name, mode, h('span.badge.plain.lr-assumed', { title: 'Followed from the remote\'s presses: the lamp itself does not report' }, 'assumed')),
          h('div.ent-sub', a.heard ? 'remote heard ' + ago(a.heard) : 'not heard yet')),
        badge(on ? 'on' : 'off', on ? 'ok' : 'plain')),
      vals.length ? h('div.lr-ro-vals', vals) : null);
  }
  function lrRf002Card(ctx, it) {
    const keys = it.keys || [];
    const ent = lrEnt(ctx, it.entity), st = lrSt(ctx, it.entity), a = st.attrs || {};
    const last = a.press || it.last_press;
    return h('div.card.ent.lr-remote.lr-rf002',
      h('div.ent-head', h('div.ent-icon.none', icon('remote')),
        h('div.lr-rhead', h('div.ent-name', it.name), h('div.ent-sub', [it.protocol_label, 'ID ' + it.remote_id].join(' · ')),
          h('div.lr-badges', badge('receive only', 'warn'), h('span.badge.plain', 'nRF24')))),
      h('div.banner.info.lr-ro', icon('info'), h('div', LR_RF002_WHY)),
      h('div.lr-rf-last', h('span.lbl', 'Last press'), last ? h('b', lrKeyLabel(last)) : h('span.dim', 'none yet'),
        h('span.dim.small', ' · ' + (a.presses || it.presses || 0) + ' presses' + (a.at ? ' · ' + ago(a.at) : ''))),
      h('div.lr-lights', (it.lights || []).map((l) => lrRoLightRow(ctx, l))),
      !(it.lights || []).length ? h('div.help', 'Name the keys (on, off, brighter...) and the lamp\'s likely state shows here.') : null,
      keys.length ? h('div.lr-rawkeys', h('div.lbl', 'Its keys (presses for ZIGMon\'s rules: ' + (ent.presses || []).length + ')'), h('div.list', keys.map((k) => h('div.item',
        h('div', { style: 'min-width:0;flex:1' }, h('div.t', lrKeyLabel(k.name), h('span.mono.dim', ' ' + k.name)), h('div.s.mono', k.code + (k.func !== 'none' ? ' · ' + k.func + (k.zone ? ' zone ' + k.zone : '') : ''))),
        h('div.cap-acts', h('button.small.ghost', { type: 'button', 'aria-label': 'Delete ' + k.name, onclick: () => deleteThing(ctx, 'key_delete', k, 'The key\'s name is forgotten: its presses come as key_<code> again.') }, icon('trash'))))))) : null,
      h('div.ent-foot', h('button.small', { type: 'button', onclick: () => lrNameKeysSheet(ctx, it) }, icon('edit'), 'Name the keys'), h('div.spacer'),
        h('button.small.ghost', { type: 'button', onclick: () => lrAddSheet(ctx, it) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { type: 'button', onclick: () => deleteThing(ctx, 'remote_delete', it, 'Its lights and presses go from ZIGMon. The remote keeps working the lamp.') }, icon('trash'), 'Delete')));
  }
  // Find: listen for any SN-RF002 remote; each one heard can be added
  function lrRf002Find(ctx) {
    const card = h('div.card.lr-find');
    const draw = () => {
      const r = ctx.rf || {};
      if (isBusy(card)) return;
      clear(card);
      const heard = r.heard || [];
      const go = h('button' + (r.finding ? '' : '.primary'), { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => {
        ctx.rf = await api('/m/lightremote/x/rf002', r.finding ? { op: 'stop' } : { op: 'find' });
        draw();
        if (ctx.rf.finding) lrRfPoll(ctx, draw);
      }) }, icon(r.finding ? 'x' : 'search'), r.finding ? 'Stop' : 'Find the remote');
      add(card, [h('h2', icon('remote'), 'IKK / EYLM SN-RF002 remotes', h('span.right', badge('receive only', 'warn'))),
        h('p.help', 'The "2.4G Smart Light Remote" (GFSK 1 Mbps, sync word ' + (r.sync || '41442954') + ', channels ' + (r.channels || [12, 28, 44, 60, 76, 92, 108, 124]).join(', ') + '). Press ',
          h('b', 'Find the remote'), ', then any key of it: add it, then name its keys by pressing each once. Its presses become a button in ZIGMon (rules, bindings, scenes, the Stream Deck) and its lamp\'s likely state a light.'),
        h('div.banner.info', icon('info'), h('div', LR_RF002_WHY + ' Cloning, an ID of its own and replaying keys are therefore off for it.')),
        r.problem ? banner('warn', 'alert', r.problem) : null,
        r.finding ? h('div.lr-finding', h('span.blink'), ' Listening on ch ' + (r.channel === undefined ? '…' : r.channel) + ' - press a key of the remote… (' + (r.find_left_s || 0) + ' s left)') : null,
        heard.length ? h('div.list.lr-rf-heard', heard.map((x) => h('div.item',
          h('div', { style: 'min-width:0;flex:1' }, h('div.t', x.name || 'An SN-RF002 remote'), h('div.s.mono', 'ID ' + x.id + ' · key ' + x.key + ' · ch ' + x.ch + ' · ' + x.presses + ' press' + (x.presses === 1 ? '' : 'es') + ' · ' + ago(x.at))),
          x.remote ? badge('added', 'ok') : h('button.small.primary', { type: 'button', onclick: () => lrRfAddSheet(ctx, x) }, icon('plus'), 'Add')))) : null,
        h('div.card-foot', h('div.help', (r.frames || 0) + ' frames, ' + (r.presses || 0) + ' presses heard'), go)]);
    };
    ctx.drawRf = draw;
    draw();
    if (!ctx.rf) api('/m/lightremote/x/rf002').then((r) => { ctx.rf = r; draw(); if (r.finding) lrRfPoll(ctx, draw); }).catch(() => null);
    return card;
  }
  async function lrRfPoll(ctx, draw) {
    if (ctx.rfPolling) return;
    ctx.rfPolling = true;
    try {
      while (ctx.token === S.pageToken) {
        await sleep(1000);
        const r = await api('/m/lightremote/x/rf002').catch(() => null);
        if (!r || ctx.token !== S.pageToken) break;
        ctx.rf = r;
        draw();
        if (!r.finding && !(r.learn || {}).active) break;
      }
    } finally { ctx.rfPolling = false; }
  }
  function lrRfAddSheet(ctx, x) {
    openSheet((p, close) => {
      const nm = h('input', { type: 'text', maxlength: 32, value: 'Light remote', 'aria-label': 'Name' });
      const zones = segmented([['1', '1 lamp'], ['2', '2'], ['3', '3'], ['4', '4 (A-D)']], '1', () => {});
      const go = h('button.primary', { type: 'button' }, icon('plus'), 'Add');
      go.addEventListener('click', () => withBusy(go, async () => {
        const r = await api('/m/lightremote/x/rf002', { op: 'add', heard: x.n, name: nm.value.trim(), zones: Number(zones.value) });
        close();
        toast('Added ' + nm.value.trim() + ': now name its keys', 'ok');
        await lrRefresh(ctx, true);
        const it = ((ctx.d.items || []).find((y) => y.id === r.id));
        if (it) lrNameKeysSheet(ctx, it);
      }));
      add(p, [h('h2', 'Add the remote'), h('p.lead', 'ID ' + x.id),
        fld('Name', nm, 'Its button in ZIGMon is called so.'), h('div.field', h('span.lbl', 'Lamps (groups)'), zones.el, h('div.help', 'A-D on the remote are four groups; one lamp for most.')),
        h('p.help', LR_RF002_WHY),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go)]);
    });
  }
  // "Name the keys": the gateway asks for one name at a time; press that key on the remote
  function lrNameKeysSheet(ctx, it) {
    openSheet((p, close) => {
      const box = h('div.lr-learn');
      let started = false, open = true;
      const draw = () => {
        const r = ctx.rf || {}, l = r.learn || {};
        clear(box);
        const mine = l.remote === it.id;
        const names = mine ? l.names || [] : [];
        add(box, [
          mine && l.active ? h('div.lr-ask', h('div.dim.small', 'Press on the remote'), h('div.lr-ask-key', lrKeyLabel(l.asking)), h('div.mono.dim', l.asking)) :
            mine && started ? h('div.lr-ask.done', icon('check'), ' Done') : h('div.help', 'The gateway asks for each key in turn; press it once on the remote. Keys this remote does not have: Skip.'),
          mine && l.message ? h('div.help.lr-learn-msg', l.message) : null,
          names.length ? h('div.lr-learn-list', names.map((x) => h('div.lr-learn-row.' + x.state,
            icon(x.state === 'named' ? 'check' : x.state === 'asking' ? 'play' : x.state === 'skipped' ? 'minus' : 'clock'),
            h('span', lrKeyLabel(x.name)), h('span.mono.dim', x.key || ''))) ) : null]);
        skip.hidden = !(mine && l.active);
        go.hidden = mine && l.active;
        go.textContent = started ? 'Start again' : 'Start';
      };
      const skip = h('button', { type: 'button', hidden: true, onclick: (ev) => withBusy(ev.currentTarget, async () => { ctx.rf = await api('/m/lightremote/x/rf002', { op: 'skip' }); draw(); }) }, 'Skip');
      const go = h('button.primary', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => {
        ctx.rf = await api('/m/lightremote/x/rf002', { op: 'learn', remote: it.id });
        started = true;
        draw();
        poll();
      }) }, 'Start');
      const stop = async () => {
        open = false;
        if (((ctx.rf || {}).learn || {}).active) await api('/m/lightremote/x/rf002', { op: 'stop' }).catch(() => null);
        close();
        lrRefresh(ctx, true);
      };
      const poll = async () => {
        while (open && $('#sheet') && !$('#sheet').hidden) {
          await sleep(700);
          const r = await api('/m/lightremote/x/rf002').catch(() => null);
          if (!r || !open) break;
          ctx.rf = r;
          draw();
          if (!(r.learn || {}).active) break;
        }
      };
      add(p, [h('h2', 'Name the keys of ' + it.name), box, h('p.help', LR_RF002_WHY),
        h('div.actions', h('button', { type: 'button', onclick: stop }, 'Close'), skip, go)]);
      draw();
    });
  }
  function lrRemoteCard(ctx, it) {
    if (it.receive_only) return lrRf002Card(ctx, it);
    const sub = [it.protocol_label];
    if (it.remote_id) sub.push('ID ' + it.remote_id);
    if (it.variant_label) sub.push(it.variant_label);
    const keys = it.keys || [];
    return h('div.card.ent.lr-remote',
      h('div.ent-head', h('div.ent-icon.none', icon(it.protocol === 'ble_lamp' ? 'bulb' : it.protocol === 'raw' ? 'remote' : 'radio')),
        h('div.lr-rhead', h('div.ent-name', it.name), h('div.ent-sub', sub.join(' · ')),
          h('div.lr-badges', it.cloned ? badge('cloned', 'info') : it.protocol === 'raw' ? badge('learned', 'plain') : badge('own ID', 'plain'),
            h('span.badge.plain', it.backend === 'ble' ? 'BLE' : it.backend === 'nrf24' ? 'nRF24' : it.backend)))),
      it.cloned ? h('div.help', { style: 'margin-top:8px' }, 'The original remote keeps working: what it sends updates the lights here.') : null,
      h('div.lr-lights', (it.lights || []).map((l) => lrLightRow(ctx, it, l))),
      !(it.lights || []).length ? h('div.help', 'No light yet: give the learned keys a function (on, off, brighter...).') : null,
      keys.length ? h('div.lr-rawkeys', h('div.lbl', 'Learned keys'), h('div.list', keys.map((k) => h('div.item',
        h('div', { style: 'min-width:0;flex:1' }, h('div.t', k.name), h('div.s.mono', k.code + ' · zone ' + k.zone + ' · ' + k.func)),
        h('div.cap-acts', h('button.small', { type: 'button', onclick: (ev) => runAction(ctx, lrEnt(ctx, k.entity), 'press', ev.currentTarget) }, icon('play'), 'Press'),
          h('button.small.ghost', { type: 'button', onclick: () => lrKeySheet(ctx, it, k) }, icon('edit')),
          h('button.small.ghost', { type: 'button', onclick: () => deleteThing(ctx, 'key_delete', k, 'The learned key is erased.') }, icon('trash'))))))) : null,
      h('div.ent-foot', it.protocol === 'raw' && keys.length >= 2 ? h('button.small.ghost', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, () => lrLayoutSheet(ctx, it)) }, icon('chip'), 'Layout / new ID') : null, h('div.spacer'),
        h('button.small.ghost', { type: 'button', onclick: () => lrAddSheet(ctx, it) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { type: 'button', onclick: () => deleteThing(ctx, 'remote_delete', it, 'Its lights go from ZIGMon' + (keys.length ? ', and its learned keys are erased.' : '.') + (it.cloned ? ' The original remote keeps working.' : ' The lamp stays paired with this id until you unpair it.')) }, icon('trash'), 'Delete')));
  }
  async function lrAddSheet(ctx, it) {
    const meta = await api('/m/lightremote/x/variants').catch(() => ({ protocols: [], variants: [] }));
    const st = ctx.d.settings || {};
    openSheet((p, close) => {
      const name = textIn(it ? it.name : '', { maxlength: 32, placeholder: 'Ceiling light' });
      const protos = (meta.protocols || []).filter((x) => x.name !== 'raw' || it);
      const proto = h('select', { 'aria-label': 'Protocol', disabled: !!(it && it.cloned) }, protos.map((x) => h('option', { value: x.name, disabled: x.backend === 'nrf24' && !st.nrf24 }, x.label + (x.backend === 'nrf24' && !st.nrf24 ? ' (needs the nRF24L01+)' : ''))));
      proto.value = it ? it.protocol : st.ble ? 'ble_lamp' : (protos.find((x) => x.backend === 'nrf24') || {}).name || 'ble_lamp';
      const variant = h('select', { 'aria-label': 'Variant' }, (meta.variants || []).map((v) => h('option', { value: v.name }, v.label)));
      if (it && it.variant) variant.value = it.variant;
      const rid = textIn(it ? it.remote_id || '' : '', { maxlength: 10, placeholder: 'empty: a new ID of our own', disabled: !!(it && it.cloned) });
      const zones = numIn(it ? it.zones : 1, 1, 8);
      const all = h('input', { type: 'checkbox', checked: !!(it && it.all) });
      const ok = h('button.primary', { type: 'button' }, it ? 'Save' : 'Add and pair');
      const varFld = fld('BLE variant', variant, 'Unknown? Leave it: pairing tries the next one when the lamp does not answer.');
      const showVar = () => { varFld.hidden = proto.value !== 'ble_lamp'; };
      proto.addEventListener('change', showVar);
      add(p, [h('h2', it ? 'Edit ' + it.name : 'Add a light'),
        h('p.lead', it ? (it.cloned ? 'A cloned remote keeps the original\'s ID and protocol.' : 'Its ID is the one the lamp was paired with.') : 'The gateway gets an ID of its own and is paired with the lamp as one more remote. Your remote keeps working.'),
        h('div.form-grid', h('div.wide', fld('Name', name)), fld('Protocol', proto, 'BLE lamp: the ESP32 alone. Mi-Light: needs the nRF24L01+.'), varFld,
          fld('Remote ID', rid, 'Hex. Empty: generated.'), fld('Zones', zones, 'The remote\'s groups (A-D, 1-4...).'), switchFld(all, 'An "all zones" light too', 'The remote\'s master on/off.')),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      showVar();
      ok.addEventListener('click', () => withBusy(ok, async () => {
        if (!name.value.trim()) { name.classList.add('bad'); name.focus(); throw new Error('Name: required'); }
        const body = { name: name.value.trim(), protocol: proto.value, zones: Number(zones.value) || 1, all: all.checked };
        if (it) body.id = it.id;
        if (proto.value === 'ble_lamp') body.variant = variant.value;
        if (!(it && it.cloned)) body.remote_id = rid.value.trim();
        const r = await api('/m/lightremote/x/remote', body);
        close();
        toast(it ? 'Saved' : 'Added ' + body.name, 'ok');
        await render();
        if (!it && r.entities && r.entities.length) {
          const fresh = await api('/m/lightremote').catch(() => null);
          const rem = fresh && (fresh.items || []).find((x) => x.id === r.id);
          const l = rem && (rem.lights || []).find((x) => x.zone === 1);
          if (rem && l) lrPairSheet(ctx, rem, l, false);
        }
      }));
    });
  }
  function lrPairSheet(ctx, it, l, unpair) {
    openSheet((p, close) => {
      const state = { variant: it.variant_label || '', tries: 0 };
      const result = h('div.lr-pair-res');
      const go = h('button.primary', { type: 'button' }, icon('link'), unpair ? 'Unpair now' : 'Pair now');
      const next = it.protocol === 'ble_lamp' ? h('button', { type: 'button', hidden: true }, icon('refresh'), 'Try the next variant') : null;
      const send = async (btn, nextVariant) => withBusy(btn, async () => {
        const r = await api('/m/lightremote/x/pair', { entity: l.entity, unpair, next: !!nextVariant });
        state.tries++;
        if (r.variant_label) state.variant = r.variant_label;
        clear(result);
        add(result, [h('div', h('span.blink'), ' Sent' + (state.variant ? ' (' + state.variant + ')' : '') + '. Did the lamp blink or switch?'),
          h('div.actions', { style: 'margin-top:10px' }, h('button.primary', { type: 'button', onclick: () => { close(); toast(unpair ? 'Unpaired' : 'Paired ' + l.name, 'ok'); render(); } }, icon('check'), 'Yes, it answered'))]);
        if (next) next.hidden = false;
      });
      go.addEventListener('click', () => send(go, false));
      if (next) next.addEventListener('click', () => send(next, true));
      add(p, [h('h2', (unpair ? 'Unpair ' : 'Pair ') + l.name),
        h('ol.lr-steps-list',
          h('li', 'Switch the lamp off at the wall switch (or its fuse), wait 5 s, and switch it on again.'),
          h('li', 'Within 3 seconds press ', h('b', unpair ? 'Unpair now' : 'Pair now'), '. The lamp blinks when it takes the ID.'),
          it.protocol === 'ble_lamp' ? h('li', 'No blink? Power it off and on again, then ', h('b', 'Try the next variant'), ': the gateway knows ' + 6 + ' BLE encodings.') : h('li', 'No blink? Power it off and on again and press it once more.')),
        h('p.help', unpair ? 'The lamp forgets this ID; your own remote stays paired.' : 'Your own remote stays paired: both work.'),
        result,
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Close'), next, go)]);
    });
  }
  function lrKeySheet(ctx, it, k) {
    openSheet((p, close) => {
      const name = textIn(k.name, { maxlength: 32 });
      const func = h('select', { 'aria-label': 'Does' }, LR_FUNCS.map((x) => h('option', { value: x[0] }, x[1])));
      func.value = k.func;
      const zone = numIn(k.zone, 0, 8);
      const ctr = numIn(k.counter, -1, 31);
      const ok = h('button.primary', { type: 'button' }, 'Save');
      add(p, [h('h2', k.name), h('p.lead', h('span.mono', k.code)),
        h('div.form-grid', fld('Name', name), fld('Does', func, 'What it does to the light: on, off, brighter...'), fld('Zone', zone, '0 = all zones'),
          fld('Counter byte', ctr, 'A byte that counts up per press (-1 = none); the gateway advances it when it sends.')),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        await api('/m/lightremote/x/key', { id: k.id, name: name.value.trim(), func: func.value, zone: Number(zone.value), counter: Number(ctr.value) });
        close();
        toast('Saved', 'ok');
        render();
      }));
    });
  }
  function lrSaveSheet(ctx, c) {
    const raws = (ctx.d.items || []).filter((x) => x.kind === 'remote' && x.protocol === 'raw');
    openSheet((p, close) => {
      const name = textIn('', { maxlength: 32, placeholder: 'Ceiling on' });
      const rem = h('select', { 'aria-label': 'Remote' }, raws.map((x) => h('option', { value: x.id }, x.name)), h('option', { value: '' }, 'A new remote...'));
      const rname = textIn('', { maxlength: 32, placeholder: 'My remote' });
      const func = h('select', { 'aria-label': 'Does' }, LR_FUNCS.map((x) => h('option', { value: x[0] }, x[1])));
      const zone = numIn(1, 0, 8);
      const ctr = numIn(c.counter, -1, 31);
      const rn = fld('New remote\'s name', rname);
      const showR = () => { rn.hidden = rem.value !== ''; };
      rem.addEventListener('change', showR);
      const ok = h('button.primary', { type: 'button' }, 'Save key');
      add(p, [h('h2', 'Save as a key'), h('p.lead', h('span.mono', c.code)),
        h('div.form-grid', h('div.wide', fld('Name', name)), fld('Remote', rem), rn, fld('Does', func, 'On, off, brighter...: the key then drives a light; Nothing: a button.'),
          fld('Zone', zone, '0 = all zones'), fld('Counter byte', ctr, c.counter >= 0 ? 'Found: byte ' + c.counter + ' counts up per press.' : 'Press the same key three times: a counting byte shows.')),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      showR();
      ok.addEventListener('click', () => withBusy(ok, async () => {
        if (!name.value.trim()) { name.classList.add('bad'); name.focus(); throw new Error('Name: required'); }
        const body = { capture: c.n, name: name.value.trim(), func: func.value, zone: Number(zone.value), counter: Number(ctr.value) };
        if (rem.value) body.remote = rem.value; else body.remote_name = rname.value.trim() || 'My remote';
        const r = await api('/m/lightremote/x/save_key', body);
        close();
        toast('Saved as ' + r.entity, 'ok');
        render();
      }));
    });
  }
  const LR_DETECTING = ['detect', 'sniff', 'listen'];
  function lrDetectCard(ctx) {
    const card = h('div.card.learn.lr-detect');
    ctx.drawLearn = () => {
      const l = ctx.learn || { mode: 'off', heard: [], sniff: [], captures: [] };
      const st = ctx.d.settings || {};
      clear(card);
      const running = l.mode === 'detect' || l.mode === 'sniff' || l.mode === 'listen';
      ctx.learnLeft = h('span.mono', learnTimer(l));
      const mk = (mode, label, ic, cls) => {
        const b = h('button' + (cls || ''), { type: 'button' }, icon(ic), label);
        b.addEventListener('click', () => withBusy(b, async () => { ctx.learn = await api('/m/lightremote/x/detect', { mode, clear: mode !== 'off' && !running }); ctx.drawLearn(); if (mode !== 'off') lrPoll(ctx); }));
        return b;
      };
      const btns = running ? [mk('off', 'Stop', 'x', '.danger')] : [mk('detect', 'Detect', 'search', '.primary'), st.nrf24 || st.ble ? mk('sniff', 'Sniff unknown', 'wave') : null];
      const base = running && l.mode !== 'listen' && l.phase === 'base' && l.base_left_s > 0;
      add(card, [h('h2', icon('search'), 'Detect', h('span.right', running ? badge(l.mode === 'sniff' ? 'Sniffing' : l.mode === 'listen' ? 'Listening' : 'Detecting', 'info') : null)),
        h('div.learn-head', h('div', { style: 'min-width:0' }, running
          ? (base ? h('div', h('span.blink.lr-wait'), ' Do not touch the remote: the baseline (what is on the air anyway) takes ', h('b', l.base_left_s + ' s'), ' more.')
            : h('div', h('span.blink'), ' Press the keys of your remote now, a few times each. ', l.mode !== 'listen' ? [h('span.dim', 'Stops in '), ctx.learnLeft] : null))
          : h('div.dim', 'Detect listens for known remotes on ' + [st.nrf24 ? 'the nRF24L01+ (Mi-Light)' : null, st.ble ? 'BLE (lamp remotes, and any device that bursts while you press)' : null].filter(Boolean).join(' and ') +
            '; Sniff also catches unknown 2.4 GHz remotes (channel, rate, address, bytes) to learn their keys raw. Nothing at all? Radio diagnostics below.')), h('div.cap-acts', btns))]);
      if (running && (l.listening || []).length) add(card, [h('div.lbl', { style: 'margin-top:12px' }, 'Listening on'), h('ul.lr-listen', (l.listening || []).map((t) => h('li', t)))]);
      if (running && l.counters) add(card, lrCounters(l));
      const heard = l.heard || [];
      if (heard.length) add(card, [h('div.lbl', { style: 'margin-top:14px' }, 'Remotes heard'), h('div.list', heard.map((x) => h('div.item.cap',
        h('div', { style: 'min-width:0;flex:1' }, h('div.t', x.protocol_label + ' · ID ' + x.remote),
          h('div.s', 'keys ' + (x.keys || []).join(', ') + ' · zones ' + (x.zones || []).join(', ') + ' · ×' + x.count + (x.at ? ' · ' + ago(x.at) : '') + ' · ' + x.backend)),
        x.known ? badge('= ' + x.known, 'info') : h('div.cap-acts', h('button.small.primary', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => {
          const r = await api('/m/lightremote/x/clone', { heard: x.n });
          toast('Cloned: ' + (r.entities || []).length + ' light' + ((r.entities || []).length === 1 ? '' : 's'), 'ok');
          render();
        }) }, icon('plus'), 'Clone this remote')))))]);
      const sniff = l.sniff || [];
      if (sniff.length) add(card, [h('div.lbl', { style: 'margin-top:14px' }, 'Heard on 2.4 GHz'), h('div.list', sniff.map((x) => h('div.item.cap',
        h('div.cap-n', 'ch ' + x.ch),
        h('div', { style: 'min-width:0;flex:1' }, h('div.t', (x.protocol ? x.protocol : x.kind.toUpperCase()) + ' · ' + x.mhz + ' MHz · ' + x.rate + ' · addr ' + x.addr + (x.crc_ok ? ' · CRC ok' : '')),
          h('div.s.mono.lr-pl', (x.payloads || []).map((pl, i) => h('div', lrDiff(pl, (x.payloads || [])[i + 1])))),
          h('div.s', '×' + x.count + (x.counter !== undefined ? ' · byte ' + x.counter + ' counts up' : '') + (x.at ? ' · ' + ago(x.at) : ''))),
        st.nrf24 ? h('div.cap-acts', h('button.small', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => { ctx.learn = await api('/m/lightremote/x/detect', { mode: 'listen', sniff: x.n }); ctx.drawLearn(); lrPoll(ctx); }) }, icon('search'), 'Listen here')) : null)))]);
      const groups = ((l.raw || {}).groups || []).filter((g) => g.real);
      if (groups.length) add(card, [h('div.lbl', { style: 'margin-top:14px' }, 'Repeated raw packets (not decoded)'), lrGroupList(ctx, groups, (l.raw || {}).changes || [])]);
      const bursts = l.bursts || [];
      if (bursts.length) add(card, [h('div.lbl', { style: 'margin-top:14px' }, 'BLE devices that burst while you press'), lrBurstList(ctx, bursts)]);
      const caps = l.captures || [];
      if (caps.length) add(card, [h('div.lbl', { style: 'margin-top:14px' }, 'Keys caught'), h('div.list.captures', caps.map((c) => h('div.item.cap',
        h('div.cap-n', '#' + c.n),
        h('div', { style: 'min-width:0;flex:1' }, h('div.t.mono', c.code), h('div.s.mono', c.data), h('div.s', (c.family ? c.family + ' · ' : '') + '×' + c.count + (c.counter >= 0 ? ' · byte ' + c.counter + ' counts' : '') + (c.at ? ' · ' + ago(c.at) : ''))),
        c.match ? badge('= ' + c.match, 'info') : null,
        h('div.cap-acts', h('button.small', { type: 'button', onclick: (ev) => testSend(ctx, { capture: c.n }, ev.currentTarget, '#' + c.n) }, icon('play'), 'Test'),
          h('button.small.primary', { type: 'button', onclick: () => lrSaveSheet(ctx, c) }, 'Save as key')))))]);
      if (running && !base && !heard.length && !sniff.length && !caps.length && !groups.length && !bursts.length) add(card, h('div.empty.lr-nothing', lrNothing(l)));
    };
    ctx.drawLearn();
    if (ctx.learn && LR_DETECTING.includes(ctx.learn.mode)) lrPoll(ctx);
    return card;
  }
  // What each radio heard, decoded or not: "nothing on the air" is not "heard it, could not read it"
  function lrCounters(l) {
    const c = l.counters || {}, out = [];
    if (l.nrf24) {
      if (l.mode === 'sniff') out.push(h('span', h('b', 'nRF24'), ' ' + (c.sniff_rx || 0) + ' captures, ' + (c.sniff_known || 0) + ' recognised'));
      else out.push(h('span', h('b', 'nRF24'), ' ' + (c.nrf24_rx || 0) + ' packets at the Mi-Light sync words, ' + (c.nrf24_decoded || 0) + ' decoded'));
    }
    if (l.ble) out.push(h('span', h('b', 'BLE'), ' ' + (c.ble_adverts || 0) + ' adverts from ' + (c.ble_devices || 0) + ' devices, ' + (c.ble_lamp || 0) + ' of lamp remotes, ' + (c.ble_bursts || 0) + ' bursting'));
    return h('div.lr-counters', out);
  }
  function lrNothing(l) {
    const c = l.counters || {};
    const nrfHeard = l.mode === 'sniff' ? c.sniff_rx : c.nrf24_rx;
    if (l.mode === 'sniff' && nrfHeard) return [h('b', 'The nRF24 hears packets, but none repeats or decodes yet.'), ' Keep pressing; or find the remote\'s channel with Channel activity below and sniff only there.'];
    if (nrfHeard) return [h('b', 'The nRF24 heard ' + nrfHeard + ' packets at a Mi-Light sync word, none decoded.'), ' Not a Mi-Light remote, or another variant: try Sniff unknown.'];
    return [h('b', 'Waiting for a remote...'), ' Nothing recognised yet. ' + (l.mode === 'detect' ? 'Detect only knows Mi-Light and the BLE lamp families: for any other remote use Sniff unknown, or Channel activity below.' : 'Channel activity below shows whether the remote transmits at all, and where.')];
  }
  // The bytes of a hex string in fours: changed ones (indexes) marked, those past `stable` dimmed
  function lrHex(hex, changed, stable) {
    const out = [];
    for (let i = 0; i < hex.length; i += 2) {
      const k = i / 2, byte = hex.slice(i, i + 2);
      out.push((changed || []).includes(k) ? h('b.lr-chg', byte) : stable !== undefined && k >= stable ? h('span.lr-tail', byte) : byte, k % 4 === 3 ? ' ' : '');
    }
    return out;
  }
  function lrGroupList(ctx, groups, changes) {
    return h('div.list', groups.map((g) => {
      const ch = changes.find((c) => c.variant === g.variant && c.rate === g.rate);
      return h('div.item.cap',
        h('div.cap-n', '×' + g.count),
        h('div', { style: 'min-width:0;flex:1' },
          h('div.t', (LR_VARS[g.variant] || g.variant) + ' · ' + g.rate + ' · ch ' + (g.chs || []).join('/') + (g.kind ? ' · ' + g.kind.toUpperCase() + (g.crc_ok ? ' CRC ok' : '') : '')),
          h('div.s.mono.lr-pl', lrHex(g.data, g.real && ch ? ch.bytes : [], g.count > 1 ? g.stable : undefined)),
          g.xn297 ? h('div.s.mono.lr-pl', h('span.dim', 'descrambled '), lrHex(g.xn297, [], g.count > 1 ? g.stable : undefined)) : null,
          h('div.s', g.press + ' while pressing, ' + g.base + ' in the baseline' + (g.count > 1 ? ' · the same for ' + g.stable + ' bytes' : ''))),
        h('div.cap-acts', h('button.small.primary', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => {
          const r = await api('/m/lightremote/x/diag_capture', { group: g.n });
          lrSaveSheet(ctx, r.capture);
        }) }, 'Save as key')));
    }));
  }
  function lrBurstList(ctx, bursts) {
    return h('div.list', bursts.map((b) => h('div.item.cap',
      h('div', { style: 'min-width:0;flex:1' },
        h('div.t', h('span.mono', b.mac), b.name ? ' · ' + b.name : '', b.company ? ' · company 0x' + b.company : '', b.uuid ? ' · UUID 0x' + b.uuid : '', ' · ' + b.rssi + ' dBm'),
        h('div.s.mono.lr-pl', (b.payloads || [b.data]).map((p) => h('div', lrHex(p, b.changes)))),
        h('div.s', (b.new ? 'appeared while pressing' : (b.base_10s / 10).toFixed(1) + '/s before') + ' · ' + (b.press_10s / 10).toFixed(1) + '/s while pressing' + ((b.changes || []).length ? ' · ' + ((b.changes || []).length === 1 ? 'byte ' + b.changes[0] + ' changes' : 'bytes ' + b.changes.join(', ') + ' change') : ''))),
      h('div.cap-acts', h('button.small.primary', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => {
        const r = await api('/m/lightremote/x/diag_capture', { burst: b.n });
        lrSaveSheet(ctx, r.capture);
      }) }, 'Save as key (raw BLE)')))));
  }

  // ---- (diagnostics) what the nRF24 really hears: channel activity (RPD), the targeted sniff, the dump
  const LR_VARS = { promisc_aa: 'Promiscuous 00 AA', promisc_55: 'Promiscuous 00 55', xn297: 'XN297 preamble', pl_milight_rgb_cct: 'Mi-Light V2 sync',
    pl_milight_rgbw: 'Mi-Light RGBW sync', pl_milight_cct: 'Mi-Light CCT sync', pl_milight_rgb: 'Mi-Light RGB sync' };
  function lrVarShort(v) { return { promisc_aa: '00 AA', promisc_55: '00 55', xn297: 'XN297' }[v] || LR_VARS[v] || v; }
  function lrDiagCard(ctx) {
    const card = h('div.card.lr-diag');
    ctx.diagSel = ctx.diagSel || [];
    ctx.drawDiag = () => {
      const g = ctx.diag || { mode: 'off' };
      const st = ctx.d.settings || {};
      const up = !!(st.radio_ok || g.nrf24);
      const running = g.mode === 'activity' || g.mode === 'target';
      const act = g.activity || {}, tg = g.target || {};
      const sweeps = (act.sweeps || [0, 0]);
      clear(card);
      const start = (body, label, ic, cls) => h('button' + (cls || ''), { type: 'button', disabled: !up, onclick: (ev) => withBusy(ev.currentTarget, async () => {
        ctx.diag = await api('/m/lightremote/x/diag', body);
        ctx.drawDiag();
        if (body.mode !== 'off') lrDiagPoll(ctx);
      }) }, icon(ic), label);
      const sel = ctx.diagSel;
      const btns = running ? [start({ mode: 'off' }, 'Stop', 'x', '.danger')]
        : [start({ mode: 'activity' }, 'Channel activity', 'gauge', '.primary'),
          start({ mode: 'target', channels: sel }, sel.length ? 'Sniff ch ' + sel.join(', ') : 'Targeted sniff', 'wave'),
          h('button', { type: 'button', onclick: (ev) => lrDump(ev.currentTarget) }, icon('download'), 'Download diagnostics')];
      if (!running && !sel.length) btns[1].disabled = true;
      add(card, [h('h2', icon('gauge'), 'Radio diagnostics', h('span.right', running ? badge(g.mode === 'activity' ? 'Channel activity' : 'Sniffing ch ' + (tg.channels || []).join(', '), 'info') : null)),
        h('div.learn-head', h('div', { style: 'min-width:0' }, running ? lrPhase(ctx, g)
          : h('div.dim', up ? 'For a remote nothing recognises. 1. Channel activity: where does it transmit? (the nRF24\'s power detector; nothing needs to decode). 2. Pick its channels and sniff only there, at every rate and address trick: the raw packets. 3. Download diagnostics and send the file.'
            : 'Needs the nRF24L01+ up: Test radio above.')), h('div.cap-acts', btns))]);
      if (g.radio && g.radio.read && !g.radio.ok) add(card, banner('crit', 'alert', h('b', 'The nRF24 did not take the sniffer\'s settings: '), g.radio.why + '. ',
        /SETUP_AW/.test(g.radio.why || '') ? 'This chip (a clone?) does not accept the 2-byte address of the promiscuous trick: the XN297 and Mi-Light variants still work.' : 'Check the wiring (MISO) and the 3.3 V supply.'));
      if (up && (st.radio24 || 'nrf24') !== 'efr32') {   // the nRF24's measures (the EFR32 has its own spectrum page)
        const m = segmented([['auto', 'Auto'], ['rpd', 'RPD'], ['noise', 'Noise']], g.measure || 'auto', async (v) => {
          ctx.diag = await api('/m/lightremote/x/diag', { measure: v }).catch(fail) || ctx.diag;
          ctx.drawDiag();
        });
        const eff = (g.activity || {}).measure || 'rpd';
        add(card, h('div.lr-measure', h('span.lbl', 'Channel activity measures'), m.el,
          h('div.help', (g.measure || 'auto') === 'auto' ? (eff === 'noise' ? 'Auto: noise captures - Test radio found a chip without a working power detector (RPD).' : 'Auto: the power detector (RPD); noise captures when Test radio finds an RPD-less clone.')
            : eff === 'noise' ? 'Noise captures of the promiscuous trick per channel: for a clone whose power detector (RPD) does not work.' : 'The power detector (RPD, above -64 dBm) per channel.')));
      }
      if (sweeps[0] + sweeps[1] > 0) add(card, lrActivity(ctx, g));
      if ((tg.counts || []).length || (tg.groups || []).length) add(card, lrTarget(ctx, g));
      if (g.radio && g.radio.read && g.radio.ok) add(card, h('div.help.lr-regs', 'Registers read back after the set-up: as written (SETUP_AW ' + g.radio.regs.SETUP_AW + ', EN_AA ' + g.radio.regs.EN_AA + ', CONFIG ' + g.radio.regs.CONFIG + ', RF_SETUP ' + g.radio.regs.RF_SETUP + ').'));
    };
    if (!ctx.diagLoaded) {
      ctx.diagLoaded = true;
      api('/m/lightremote/x/diag').then((r) => {
        ctx.diag = r;
        if (!ctx.diagSel.length) ctx.diagSel = ((r.activity || {}).channels || []).slice(0, 3).map((x) => x.ch);
        ctx.drawDiag();
        if (r.mode === 'activity' || r.mode === 'target') lrDiagPoll(ctx);
      }).catch(() => null);
    }
    ctx.drawDiag();
    return card;
  }
  function lrPhase(ctx, g) {
    const phaseBtn = (phase, label) => h('button.small.ghost', { type: 'button', onclick: (ev) => withBusy(ev.currentTarget, async () => { ctx.diag = await api('/m/lightremote/x/diag', { phase }); ctx.drawDiag(); }) }, label);
    if (g.phase === 'base') return h('div', h('div', h('span.blink.lr-wait'), ' ', h('b', 'Baseline: do not touch the remote'), g.base_left_s ? ' (' + g.base_left_s + ' s)' : '', ' - what is on the air anyway (Wi-Fi, BLE, a microwave).'),
      h('div.lr-phase-acts', phaseBtn('press', 'I am pressing now')));
    return h('div', h('div', h('span.blink'), ' ', h('b', g.mode === 'activity' ? 'Now press and HOLD a key' : 'Now press the keys'), ', the remote 10-50 cm from the nRF24\'s antenna; then other keys. ', h('span.dim', 'Stops in '), h('span.mono', learnTimer(g))),
      h('div.lr-phase-acts', phaseBtn('base', 'Baseline again')));
  }
  function lrActivity(ctx, g) {
    const a = g.activity, sel = ctx.diagSel;
    if (a.silent) {
      // every channel 0 after the baseline, the own Wi-Fi's too: the receiver is deaf, not the band quiet
      const own = (a.wifi || []).find((w) => w.own);
      const go = h('button.small', { type: 'button', onclick: () => { const b = ctx.lrTestBtn; if (b) { b.scrollIntoView({ behavior: 'smooth', block: 'center' }); b.click(); } } }, icon('radio'), 'Test radio');
      return [h('div.lbl', { style: 'margin-top:14px' }, 'Channel activity'),
        banner('crit', 'alert', h('b', 'The receiver hears nothing at all — run Test radio'),
          h('div', a.sweeps[0] + ' baseline and ' + a.sweeps[1] + ' pressing sweeps, every one of the 126 channels 0' + (own ? ', the gateway\'s own Wi-Fi (channel ' + own.wifi + ', nRF24 ch ' + own.from + '-' + own.to + ') too' : '') +
            '. A working nRF24 sees Wi-Fi a few cm away constantly: this is a deaf receiver, not a quiet band - usually CE (module pin 3) not reaching the chip, or the 3.3 V supply (the 10 µF capacitor at the module).'),
          h('div.lr-banner-acts', go))];
    }
    const press = a.phase === 'press' && a.sweeps[1] > 0;
    const vals = press ? a.press : a.base;
    const cols = [];
    for (let c = 0; c < 126; c++) {
      const f = (a.flags || '')[c] || 'q';
      const col = h('div.lr-col.f-' + f + (sel.includes(c) ? '.sel' : ''), { title: 'ch ' + c + ' · ' + (2400 + c) + ' MHz · ' + (a.base[c] / 10).toFixed(0) + ' % of sweeps before, ' + (a.press[c] / 10).toFixed(0) + ' % while pressing' },
        h('i.lr-base', { style: 'height:' + (a.base[c] / 10) + '%' }),
        h('i.lr-val', { style: 'height:' + (vals[c] / 10) + '%' }),
        h('i.lr-live', { style: 'opacity:' + ((a.level || [])[c] / 255).toFixed(2) }));
      col.addEventListener('click', () => {
        const i = sel.indexOf(c);
        if (i >= 0) sel.splice(i, 1); else if (sel.length < 4) sel.push(c); else { sel.shift(); sel.push(c); }
        ctx.drawDiag();
      });
      cols.push(col);
    }
    const bands = (a.wifi || []).map((w) => h('div.lr-band' + (w.own ? '.own' : ''), { style: 'left:' + (w.from / 126 * 100) + '%;width:' + ((w.to - w.from + 1) / 126 * 100) + '%' },
      h('span', 'Wi-Fi ' + w.wifi)));
    const ble = (a.ble_adv || []).map((c) => h('div.lr-bleadv', { style: 'left:' + ((c + 0.5) / 126 * 100) + '%' }, h('span', 'BLE')));
    const found = a.channels || [];
    const legend = h('div.lr-legend', h('span', h('i.f-p'), 'only while pressing'), h('span', h('i.f-m'), 'more while pressing'), h('span', h('i.f-b'), 'busy either way'),
      h('span', h('i.lr-lg-base'), 'baseline'), h('span', h('i.lr-lg-live'), 'now'));
    const out = [h('div.lbl', { style: 'margin-top:14px' }, 'Channel activity'),
      h('div.help.lr-sub', a.sweeps[0] + ' baseline sweeps, ' + a.sweeps[1] + ' while pressing · ' + (a.measure === 'noise' ? 'noise captures of the promiscuous trick (no working RPD), ' + Math.max(1, a.dwell_us / 1000).toFixed(1) : 'the power detector (RPD, above ' + a.threshold_dbm + ' dBm), ' + (a.dwell_us / 1000).toFixed(1)) + ' ms per channel · bars: % of sweeps' + (g.wifi_channel ? ' · your Wi-Fi: channel ' + g.wifi_channel : '')),
      h('div.lr-chart', h('div.lr-bars', cols), bands, ble),
      h('div.lr-axis', [0, 25, 50, 75, 100, 125].map((c) => h('span', { style: 'left:' + ((c + 0.5) / 126 * 100) + '%' }, String(c)))), legend];
    if (found.length && g.mode === 'target') {
      out.push(h('div.help', 'The remote: ' + found.map((x) => 'ch ' + x.ch + ' (' + (x.press / 10).toFixed(0) + ' %)').join(', ') + '.'));
    } else if (found.length) {
      out.push(h('div.list.lr-found', found.map((x) => h('div.item.cap.' + (sel.includes(x.ch) ? 'sel' : 'unsel'),
        h('div.cap-n', 'ch ' + x.ch),
        h('div', { style: 'min-width:0;flex:1' }, h('div.t', x.mhz + ' MHz · ' + (x.flag === 'press' ? 'only while pressing' : 'more while pressing')),
          h('div.s', (x.press / 10).toFixed(0) + ' % of sweeps while pressing, ' + (x.base / 10).toFixed(0) + ' % before' + (x.wifi ? ' · inside Wi-Fi channel ' + x.wifi + ': make sure it is not the Wi-Fi' : '') + (x.ble_adv ? ' · BLE advertising channel ' + x.ble_adv : ''))),
        h('div.cap-acts', h('button.small' + (sel.includes(x.ch) ? '.primary' : ''), { type: 'button', onclick: () => { const i = sel.indexOf(x.ch); if (i >= 0) sel.splice(i, 1); else if (sel.length < 4) sel.push(x.ch); ctx.drawDiag(); } }, sel.includes(x.ch) ? 'Selected' : 'Select'))))));
      out.push(h('div.help', 'The remote transmits on ' + (found.length === 1 ? 'this channel' : 'these channels') + '. Stop, then sniff them: the bars and the list select (four at most).'));
    } else if (press && a.sweeps[1] >= 5) {
      out.push(h('div.help.lr-hint', h('b', 'Nothing lights up only while pressing. '), 'Hold the remote closer (the power detector needs more than -64 dBm: within a metre or two for a weak remote), hold the key longer (some remotes send one short burst per press), check its battery. A remote inside a busy Wi-Fi channel shows as "more while pressing".'));
    }
    return out;
  }
  function lrTarget(ctx, g) {
    const t = g.target, act = (g.activity || {}).channels || [];
    const rows = (t.counts || []).map((c) => h('tr', h('td', lrVarShort(c.variant)), h('td', c.rate), h('td.num', (c.base_10s / 10).toFixed(1)), h('td.num' + (c.press_10s > 2 * c.base_10s + 5 ? '.hot' : ''), (c.press_10s / 10).toFixed(1))));
    const real = (t.groups || []).filter((x) => x.real);
    const out = [h('div.lbl', { style: 'margin-top:14px' }, 'Targeted sniff · ch ' + (t.channels || []).join(', ') + ' · ' + t.rx + ' captures, ' + t.known + ' recognised · ' + t.dwell_ms + ' ms per channel, rate and variant')];
    if (rows.length) out.push(h('div.help.lr-sub', 'Captures per second, before pressing and while pressing: more while pressing is the remote, even when nothing decodes.'), h('div.lr-tablewrap', h('table.lr-counts', h('thead', h('tr', h('th', 'Address'), h('th', 'Rate'), h('th.num', 'Before'), h('th.num', 'Pressing'))), h('tbody', rows))));
    if (real.length) {
      out.push(h('div.lbl', { style: 'margin-top:14px' }, 'Packets that repeat while pressing'), lrGroupList(ctx, real, t.changes || []));
      out.push(h('div.help', 'Highlighted: the bytes that differ between keys. The bytes after "the same for n bytes" are noise. Save a key per button: a remote of learned keys, and its layout makes a new ID.'));
    } else if (t.rx || act.length) {
      out.push(h('div.help.lr-hint', h('b', 'The power detector sees the remote, but no packet repeats. '),
        'Then its chip is probably not nRF24-compatible at these settings: a different modulation or deviation, a longer preamble or sync word (Telink TLSR, Panchip, some LT8910 / BK set-ups), or an address the promiscuous trick does not catch. ' +
        'Keep pressing for a minute (every rate and variant takes its turn), then Download diagnostics and send the file: it holds the raw captures.'));
    }
    const raw = t.raw || [];
    if (raw.length) {
      const det = h('details.lr-raw', { open: !!ctx.diagRawOpen }, h('summary', 'The newest ' + raw.length + ' raw captures (noise included)'),
        h('div.lr-tablewrap', h('table.lr-rawt', h('tbody', raw.map((r) => h('tr' + (r.phase === 'press' ? '.press' : ''), h('td.num', 'ch ' + r.ch), h('td', r.rate), h('td', lrVarShort(r.variant)),
          h('td', r.rpd ? 'RPD' : ''), h('td.mono', lrHex(r.data))))))));
      det.addEventListener('toggle', () => { ctx.diagRawOpen = det.open; });
      out.push(det);
    }
    return out;
  }
  async function lrDiagPoll(ctx) {
    if (ctx.diagPolling) return;
    ctx.diagPolling = true;
    try {
      while (ctx.token === S.pageToken && ctx.diag && (ctx.diag.mode === 'activity' || ctx.diag.mode === 'target')) {
        await new Promise((res) => setTimeout(res, 1000));
        if (!$('#sheet').hidden || isBusy()) continue;
        const r = await api('/m/lightremote/x/diag').catch(() => null);
        if (!r || ctx.token !== S.pageToken) continue;
        const was = ctx.diag.mode;
        ctx.diag = r;
        if (was === 'activity' && r.mode !== 'activity' && !ctx.diagSel.length) ctx.diagSel = ((r.activity || {}).channels || []).slice(0, 3).map((x) => x.ch);
        ctx.drawDiag();
      }
    } finally { ctx.diagPolling = false; }
  }
  // Everything the module knows about the radios, as a file to send (no secrets: pins, radio settings, what was heard)
  async function lrDump(btn) {
    await withBusy(btn, async () => {
      const d = await api('/m/lightremote/x/diag_dump');
      const blob = new Blob([JSON.stringify(d, null, 1)], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const a = h('a', { href: url, download: 'zigmon-lightremote-diag-' + new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-') + '.json' });
      document.body.appendChild(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(url), 10000);
      toast('Saved the diagnostics file', 'ok');
    });
  }
  // A remote of learned keys: which bytes are its id, the command, a counter, a checksum; a remote of the same
  // layout with a new id, to pair as one more remote
  async function lrLayoutSheet(ctx, it) {
    const r = await api('/m/lightremote/x/layout', { remote: it.id });
    const L = r.layout;
    openSheet((p, close) => {
      const from = numIn(L.id_from, 0, L.len - 1), len = numIn(L.id_len || 2, 1, 6);
      const ck = h('select', { 'aria-label': 'Checksum' }, ['none', 'sum8', 'xor8', 'negsum8', 'crc8', 'crc16', 'crc16le'].map((x) => h('option', { value: x }, x)));
      ck.value = L.check;
      const ckFrom = numIn(L.check_from || 0, 0, L.len - 1), ckAt = numIn(L.check_at || L.len - 1, 1, L.len - 1);
      const name = textIn(it.name.slice(0, 28) + ' new', { maxlength: 32 });
      const view = h('div.lr-layout');
      const draw = () => {
        view.textContent = '';
        const f = Number(from.value), n = Number(len.value), c = ck.value, cf = Number(ckFrom.value), ca = Number(ckAt.value);
        const cb = c === 'none' ? 0 : c.startsWith('crc16') ? 2 : 1;
        const role = (k) => k >= f && k < f + n ? 'id' : cb && k >= ca && k < ca + cb ? 'ck' : k === L.counter ? 'ctr' : (L.cmd || []).includes(k) ? 'cmd' : 'same';
        add(view, (r.keys || []).map((k) => h('div.lr-lrow', h('span.lr-lname', k.name), h('span.mono', Array.from({ length: k.data.length / 2 }, (_, i) => h('span.lr-b.' + role(i), k.data.slice(2 * i, 2 * i + 2)))))));
        add(view, h('div.lr-legend', h('span', h('i.b-id'), 'id'), h('span', h('i.b-cmd'), 'command'), h('span', h('i.b-ctr'), 'counter'), h('span', h('i.b-ck'), 'checksum'), h('span', h('i.b-same'), 'the same in every key')));
      };
      for (const x of [from, len, ck, ckFrom, ckAt]) x.addEventListener('input', draw);
      ck.addEventListener('change', draw);
      draw();
      const sug = 'Suggested from ' + (r.keys || []).length + ' keys: bytes ' + L.id_from + (L.id_len > 1 ? '-' + (L.id_from + L.id_len - 1) : '') + ' the ID (the same in every key)' +
        ((L.cmd || []).length ? ', ' + ((L.cmd || []).length === 1 ? 'byte ' : 'bytes ') + L.cmd.join(', ') + ' the command' : '') + (L.counter >= 0 ? ', byte ' + L.counter + ' counts up' : '') +
        (L.check !== 'none' ? ', a ' + L.check + ' over bytes ' + L.check_from + '-' + (L.check_at - 1) + ' at byte ' + L.check_at : ', no checksum of the common kinds fits') + '.';
      const ok = h('button.primary', { type: 'button' }, 'Make a new remote from this layout');
      add(p, [h('h2', 'Layout of ' + it.name), h('p.lead', sug), view,
        h('div.lr-lgrid', fld('ID from byte', from), fld('ID bytes', len), fld('Checksum', ck), fld('Over bytes from', ckFrom), fld('Checksum at byte', ckAt)),
        h('div.help', { style: 'margin:-4px 0 12px' }, 'The checksum is recomputed in every key, and again whenever the counter moves.'),
        fld('New remote\'s name', name),
        h('div.help', 'The new remote gets a random ID in those bytes and a copy of every key. Pair it as one more remote: switch the lamp off and on at the wall, then within 5 s press the new remote\'s On key (or a zone key for that zone). The lamp flashes when it takes the ID. Not verified on a real lamp yet.'),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
      ok.addEventListener('click', () => withBusy(ok, async () => {
        const body = { remote: it.id, name: name.value.trim(), id_from: Number(from.value), id_len: Number(len.value), check: ck.value };
        if (ck.value !== 'none') { body.check_from = Number(ckFrom.value); body.check_at = Number(ckAt.value); }
        const res = await api('/m/lightremote/x/layout_clone', body);
        close();
        toast('New remote ' + res.id + ' with ID ' + res.remote_id + ': ' + (res.keys || []).length + ' keys. Pair it now.', 'ok');
        render();
      }));
    });
  }
  // The bytes of a payload, those that changed since the one before it bold.
  function lrDiff(a, b) {
    const out = [];
    for (let i = 0; i < a.length; i += 2) {
      const byte = a.slice(i, i + 2);
      out.push(b && b.slice(i, i + 2) !== byte ? h('b.lr-chg', byte) : byte, (i / 2) % 4 === 3 ? ' ' : '');
    }
    return out;
  }
  async function lrPoll(ctx) {
    if (ctx.learnPolling) return;
    ctx.learnPolling = true;
    try {
      while (ctx.token === S.pageToken && ctx.learn && LR_DETECTING.includes(ctx.learn.mode)) {
        await new Promise((res) => setTimeout(res, 1000));
        if (!$('#sheet').hidden || isBusy()) continue;
        const r = await api('/m/lightremote/x/detect').catch(() => null);
        if (!r || ctx.token !== S.pageToken) continue;
        const pick = (x) => JSON.stringify([x.heard, x.sniff, x.captures, x.mode, x.counters, x.bursts, x.raw, x.phase, x.base_left_s]);
        const was = pick(ctx.learn);
        ctx.learn = r;
        if (pick(r) !== was) ctx.drawLearn();
        else if (ctx.learnLeft) ctx.learnLeft.textContent = learnTimer(r);
      }
    } finally { ctx.learnPolling = false; }
  }
  // ---- (EFR32) the EFR32 radio page (PROTOCOL.md 14): its state, the firmware, the 2.4 GHz spectrum -------------
  const EFR_STATE = {
    off: ['plain', 'Off'], starting: ['info', 'Starting'], ready: ['ok', 'ZIGMon radio'], foreign: ['warn', 'Another firmware'],
    bootloader: ['warn', 'Bootloader only'], flashing: ['info', 'Installing'], no_answer: ['crit', 'No answer'],
    bridge: ['ok', 'Bridged'], router: ['ok', 'Router'],
  };
  const EFR_KIND = { zigmon: 'ZIGMon radio', zigbee: 'Zigbee (EmberZNet)', thread: 'Thread / OpenThread', bluetooth: 'Bluetooth', other: 'an application',
    ti_hex: 'Intel hex for the CC2652P', ti_bin: 'a whole-flash binary for the CC2652P' };   // (1.9.0) the SLZB-06U's
  // ---- (1.5.0) the EFR32 radio's submodules: a kit they share, then each one's page ---------------------------------
  // rsWhy: what keeps the submodule from working (its parent off, another radio mode, an older ZIGMon radio), as a banner
  function rsWhy(why) {
    if (!why) return null;
    // (1.5.5) its own room below it: the card under it does not touch it
    const b = banner('warn', 'alert', h('b', 'Waiting: '), why + '. ', h('a', { href: '#/m/efr32radio' }, EC() + ' radio page'));
    b.classList.add('rs-why');
    return b;
  }
  // a metric tile: a big value, its label, a line under it
  function rsTile(label, cls) {
    const v = h('div.rs-v'), sub = h('div.rs-s');
    const el = h('div.rs-tile' + (cls ? '.' + cls : ''), h('div.rs-l', label), v, sub);
    return { el, set(val, under, tone) { patch(v, val); patch(sub, under || ''); el.dataset.tone = tone || ''; } };
  }
  // a horizontal meter 0..100 with its tone
  function rsMeter(pct, tone) {
    const p = Math.max(0, Math.min(100, pct | 0));
    return h('span.rs-meter' + (tone ? '.' + tone : ''), h('i', { style: 'width:' + p + '%' }));
  }
  function rsSig(rssi) { return rssi > -65 ? 'ok' : rssi > -80 ? 'warn' : 'crit'; }
  // (1.5.6) "… ago" said once: "just now" under 5 s (not "now ago")
  function rsAgoT(s) { return s < 5 ? 'just now' : rsAgo(s) + ' ago'; }
  function rsAgo(s) { return s < 5 ? 'now' : s < 90 ? s + ' s' : s < 5400 ? Math.round(s / 60) + ' min' : s < 172800 ? Math.round(s / 3600) + ' h' : Math.round(s / 86400) + ' d'; }
  // a download handed out in base64 pieces by x/<call> {offset}
  async function rsDownload(id, call, name, type, btn) {
    await withBusy(btn, async () => {
      const parts = [];
      let off = 0, total = 1;
      while (off < total) {
        const r = await api('/m/' + id + '/x/' + call, { offset: off });
        total = r.total;
        const bin = atob(r.data || ''), u = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
        parts.push(u);
        off += u.length;
        if (!u.length) break;
      }
      const a = h('a', { href: URL.createObjectURL(new Blob(parts, { type })), download: name });
      document.body.appendChild(a);
      a.click();
      setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 2000);
      toast('Saved ' + name, 'ok');
    });
  }
  const ALERT_ICON = { new_device: 'alert', join: 'plus', rejoin: 'refresh', storm: 'bolt', permit_join: 'unlock', pan_conflict: 'alert',
    silent: 'clock', scan: 'search', foreign_network: 'globe' };

  // -- the Zigbee monitor --------------------------------------------------------------------------------------------
  function zbmonPage(page, ctx) {
    ctx.zb = { st: null, sig: {}, sort: 'signal', filter: 'mine', net: null };
    const ui = ctx.zbUi = {};
    ui.why = h('div');
    ui.tDev = rsTile('Devices');
    ui.tRate = rsTile('Traffic');
    ui.tAir = rsTile('Airtime');
    ui.tLink = rsTile('Delivered');
    ui.badge = h('span.badge.plain');
    ui.head = h('div.rs-head-t');
    ui.sub = h('div.rs-head-s');
    ui.learn = h('div.rs-learn', { hidden: true });
    const post = (call, body, btn, words) => withBusy(btn, async () => { await api('/m/zbmon/x/' + call, body || {}); if (words) toast(words, 'ok'); await zbmonRefresh(ctx, true); });
    ui.acts = h('div.row.rs-acts',
      h('button', { onclick: (e) => rsDownload('zbmon', 'pcap', 'zigbee-' + new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-') + '.pcap', 'application/vnd.tcpdump.pcap', e.currentTarget) }, icon('download'), 'Capture (pcap)'),
      h('button', { onclick: (e) => post('learn', {}, e.currentTarget, 'Every device heard is known now') }, icon('check'), 'Mark all known'),
      h('button', { onclick: async (e) => { if (await confirmSheet('Look for the channel again?', 'The monitor listens on each Zigbee channel in turn and keeps the one with your coordinator.', 'Search')) post('search', {}, e.currentTarget, 'Searching'); } }, icon('search'), 'Find channel'),
      h('button.ghost', { onclick: async (e) => { if (await confirmSheet('Start the tables again?', 'Devices, networks, counters and the capture are cleared. The known list and the names you gave stay.', 'Clear', 'danger')) post('forget', {}, e.currentTarget, 'Cleared'); } }, icon('trash'), 'Clear'));
    const hero = h('div.card.rs-hero',
      h('div.rs-head', h('div.ent-icon.on', icon('mesh')), h('div', { style: 'min-width:0' }, ui.head, ui.sub), h('div.spacer'), ui.badge),
      ui.learn,
      h('div.rs-tiles', ui.tDev.el, ui.tRate.el, ui.tAir.el, ui.tLink.el), ui.acts);
    ui.alerts = h('div.rs-list');
    ui.nets = h('div.rs-list');
    // (1.5.6) the networks around: a survey of the other channels now and then (Settings), or now; a network picked
    // filters the devices to its own
    ui.survey = h('div.zb-survey');
    ui.surveyBtn = h('button.small.ghost', { type: 'button', title: 'Each other Zigbee channel for 2 s now (about 30 s away from yours)',
      onclick: (e) => post('survey', {}, e.currentTarget, 'Surveying the other channels: about 30 s') }, icon('search'), 'Survey now');
    ui.netChip = h('div.zb-netchip', { hidden: true });
    ui.devs = h('div.rs-devs');
    ui.count = h('span.small.dim');
    const seg = (key, opts) => h('div.seg', opts.map(([v, l]) => {
      const b = h('button', { type: 'button', onclick: () => { ctx.zb[key] = v; zbmonDraw(ctx, true); } }, l);
      b.dataset.key = key; b.dataset.v = v;
      return b;
    }));
    ui.sortSeg = seg('sort', [['signal', 'Signal'], ['seen', 'Last heard'], ['frames', 'Busiest'], ['name', 'Name']]);
    ui.filtSeg = seg('filter', [['mine', 'My network'], ['unknown', 'Not known'], ['all', 'All']]);
    for (const b of ui.filtSeg.children) b.addEventListener('click', () => { ctx.zb.net = null; zbmonDraw(ctx, true); });
    add(page, [ui.why, hero,
      h('div.grid.g2.rs-two',
        h('div.card', h('h2', icon('alert'), 'Alerts', h('span.right', h('button.small.ghost', { onclick: (e) => post('clear_alerts', {}, e.currentTarget) }, 'Clear'))), ui.alerts),
        h('div.card', h('h2', icon('globe'), 'Networks around', h('span.right', ui.surveyBtn)), ui.survey, ui.nets)),
      section('Devices', ui.count, ui.filtSeg, ui.sortSeg), ui.netChip, ui.devs]);
    zbmonRefresh(ctx, true);
  }
  async function zbmonRefresh(ctx, force) {
    const st = await api('/m/zbmon/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.zb.st = st;
    zbmonDraw(ctx, force);
  }
  function zbmonDraw(ctx, force) {
    const st = ctx.zb.st, ui = ctx.zbUi;
    if (!st || !ui) return;
    if (ctx.zb.sig.why !== st.why) { ctx.zb.sig.why = st.why; clear(ui.why); add(ui.why, rsWhy(st.why)); }
    const c = st.counters || {};
    const mine = (st.devices || []).filter((d) => d.mine && d.addr !== 'joining' && d.addr !== 'long' && d.ago < 3600);
    // (1.7.0) the devices of the other networks around, heard in the last hour (the filter All shows them too)
    const others = (st.devices || []).filter((d) => !d.mine && d.addr !== 'joining' && d.ago < 3600).length;
    // (1.5.6) known: on the gateway's own list or on ZIGMon's (by its IEEE or its short address)
    const zbKnown = (d) => !!(d.known || d.zigmon);
    const unknown = mine.filter((d) => d.ieee && !zbKnown(d)).length;
    if (st.why) { ui.badge.className = 'badge warn'; patch(ui.badge, 'Waiting'); }
    else if (st.searching) { ui.badge.className = 'badge info'; patch(ui.badge, 'Searching'); }
    else { ui.badge.className = 'badge ok'; patch(ui.badge, 'Listening'); }
    patch(ui.head, st.searching ? 'Looking for your Zigbee network' : st.channel ? 'Channel ' + st.channel + ' · ' + (2405 + 5 * (st.channel - 11)) + ' MHz' + (st.pan ? ' · PAN ' + st.pan : '') : 'Zigbee monitor');
    patch(ui.sub, st.searching ? 'Listening on channel ' + st.search_ch + ' now; each channel for 1.5 s, the one with a coordinator is kept.'
      : st.channel ? (st.channel_set ? 'The channel set in Settings.' : 'Found by itself.') + ' Passive: it never sends or acknowledges anything.' : '');
    ui.learn.hidden = !st.learning;
    if (st.learning) { clear(ui.learn); add(ui.learn, [icon('clock'), h('span', 'Learning: for the first 10 minutes every device heard joins the known list. After that a device not on it raises an alert.')]); }
    // (1.5.5) known: on the gateway's own list, or on ZIGMon's (by its IEEE address or its short address) - not the
    // length of the gateway's own list
    const knownN = mine.filter(zbKnown).length;
    ui.tDev.set(String(mine.length), (unknown ? unknown + ' not known' : knownN + ' known' + (mine.length > knownN ? ' · ' + (mine.length - knownN) + ' not named yet' : ''))
      + (others ? ' · +' + others + ' in other networks' : ''), unknown ? 'warn' : '');
    ui.tRate.set(String(c.per_min || 0), 'frames / min · ' + (c.frames || 0) + ' in all');
    ui.tAir.set((c.airtime || 0) + ' %', 'of the time, from frames heard', (c.airtime || 0) > 30 ? 'warn' : '');
    const req = mine.reduce((a, d) => a + d.ack_req, 0), ack = mine.reduce((a, d) => a + d.acked, 0);
    const pctD = req ? Math.round(ack * 100 / req) : null;
    ui.tLink.set(pctD === null ? '—' : pctD + ' %', 'of frames acknowledged' + (c.fcs_bad ? ' · ' + c.fcs_bad + ' damaged' : ''), pctD !== null && pctD < 90 ? 'warn' : '');
    for (const b of ui.sortSeg.children) b.classList.toggle('on', b.dataset.v === ctx.zb.sort);
    for (const b of ui.filtSeg.children) b.classList.toggle('on', b.dataset.v === ctx.zb.filter);
    // the alerts
    const aSig = JSON.stringify(st.alerts);
    if (force || aSig !== ctx.zb.sig.a) {
      ctx.zb.sig.a = aSig;
      clear(ui.alerts);
      if (!(st.alerts || []).length) add(ui.alerts, h('div.rs-empty', icon('check'), 'No alerts. New devices, join attempts and an open network show here.'));
      for (const a of (st.alerts || []).slice(0, 25)) {
        add(ui.alerts, h('div.rs-row.rs-alert' + (a.warn ? '.warn' : ''), h('span.rs-ic', icon(ALERT_ICON[a.kind] || 'info')),
          h('div.rs-main', h('div.rs-t', a.text), h('div.rs-m', fmtDT(a.at) + ' · ' + a.kind.replace(/_/g, ' '))),
          a.ieee && a.kind === 'new_device' ? h('button.small', { onclick: (e) => withBusy(e.currentTarget, async () => { await api('/m/zbmon/x/known', { ieee: a.ieee, known: true }); toast('Known now', 'ok'); zbmonRefresh(ctx, true); }) }, 'It is mine') : null));
      }
    }
    // the networks around (1.5.6): ours first, then by signal; a click filters the devices to that network
    const nets = (st.networks || []).slice().sort((x, y) => (y.mine - x.mine) || ((y.rssi ?? -200) - (x.rssi ?? -200)) || (y.frames - x.frames));
    const sv = st.survey || {};
    patch(ui.survey, sv.now ? 'Surveying: channel ' + sv.now + ' now…'
      : sv.on ? 'One other channel at a time, ' + (sv.dwell_s || 16) + ' s each: a round every ' + sv.every_min + ' min' + (sv.ago != null ? ' · last round ' + rsAgoT(sv.ago) : '') + (sv.next_in != null ? ' · next channel in ' + rsAgo(sv.next_in) : '')
      : (sv.ago != null ? 'Surveyed ' + rsAgoT(sv.ago) + ' · ' : '') + 'Only your channel is listened to. Survey now, or every few minutes in Settings.');
    ui.survey.classList.toggle('on', !!sv.now);
    ui.surveyBtn.disabled = !!sv.sweep || !st.channel || !!st.why;
    const nSig = JSON.stringify(nets.map((n) => [n.pan, n.channel, n.frames, n.permit_join, n.ext_pan, n.devices, n.rssi, Math.round(n.ago / 30)])) + ctx.zb.net;
    if (force || nSig !== ctx.zb.sig.n) {
      ctx.zb.sig.n = nSig;
      clear(ui.nets);
      if (!nets.length) add(ui.nets, h('div.rs-empty', icon('globe'), st.searching ? 'Searching the channels…' : 'Nothing heard yet.'));
      for (const n of nets) {
        const sel = ctx.zb.net === n.pan + '/' + n.channel;
        const row = h('div.rs-row.zb-net' + (sel ? '.sel' : '') + (n.mine ? '.mine' : ''), { tabindex: 0, role: 'button', 'aria-pressed': String(sel),
          title: sel ? 'Show every network\'s devices again' : 'Show only this network\'s devices' },
          h('span.rs-ic' + (n.mine ? '.on' : ''), icon(n.mine ? 'home' : 'globe')),
          h('div.rs-main', h('div.rs-t', 'PAN ' + n.pan, n.mine ? h('span.zb-yours', 'yours') : null,
              // (1.7.0) what it is: a Zigbee network, or Thread (Matter: Apple, Google, IKEA border routers)
              n.kind === 'thread' ? h('span.zb-kind.thread', { title: 'Thread (6LoWPAN, IPv6): Matter devices and their border routers - Apple TV / HomePod, Google Nest, IKEA Dirigera. Encrypted: only its devices and their signal are seen.' }, 'Thread')
                : !n.mine && n.kind === 'zigbee' ? h('span.zb-kind', 'Zigbee') : null),
            h('div.rs-m', 'Channel ' + n.channel + ' · ' + (n.devices || 0) + ' device' + (n.devices === 1 ? '' : 's') + (n.rssi != null ? ' · strongest ' + n.rssi + ' dBm' : '') +
              ' · ' + n.frames + ' frames · ' + rsAgoT(n.ago) + (n.ext_pan ? ' · ext ' + n.ext_pan : ''))),
          n.permit_join ? badge('Open for joining', 'warn') : n.coordinator ? badge('Coordinator heard', 'ok') : null);
        const pick = () => { ctx.zb.net = sel ? null : n.pan + '/' + n.channel; if (ctx.zb.net) ctx.zb.filter = 'all'; zbmonDraw(ctx, true); };
        row.addEventListener('click', pick);
        row.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); pick(); } });
        add(ui.nets, row);
      }
    }
    // the devices
    let list = (st.devices || []).slice();
    if (ctx.zb.filter === 'mine') list = list.filter((d) => d.mine);
    if (ctx.zb.filter === 'unknown') list = list.filter((d) => !(d.known || d.zigmon));   // (1.5.6) ZIGMon's devices are known
    // (1.5.6) one network picked in Networks around: its devices only
    const picked = ctx.zb.net ? nets.find((n) => n.pan + '/' + n.channel === ctx.zb.net) : null;
    if (ctx.zb.net && !picked) ctx.zb.net = null;
    if (picked) list = list.filter((d) => d.pan === picked.pan);
    ui.netChip.hidden = !picked;
    if (picked && ui.netChip.dataset.v !== ctx.zb.net) {
      ui.netChip.dataset.v = ctx.zb.net;
      clear(ui.netChip);
      add(ui.netChip, [icon(picked.mine ? 'home' : 'globe'), h('span', 'Network PAN ' + picked.pan + ' · channel ' + picked.channel + (picked.mine ? ' · yours' : '')),
        h('button.icon-btn', { type: 'button', title: 'Every network again', 'aria-label': 'Every network again', onclick: () => { ctx.zb.net = null; zbmonDraw(ctx, true); } }, icon('x'))]);
    }
    if (!picked) delete ui.netChip.dataset.v;
    const chOf = {};
    for (const n of nets) if (!(n.pan in chOf) || n.mine) chOf[n.pan] = n.channel;
    const nm = (d) => (d.name || d.ieee || d.addr || '').toLowerCase();
    const sorts = { signal: (a, b) => b.rssi - a.rssi, seen: (a, b) => a.ago - b.ago, frames: (a, b) => b.frames - a.frames, name: (a, b) => nm(a) < nm(b) ? -1 : 1 };
    list.sort(sorts[ctx.zb.sort] || sorts.signal);
    patch(ui.count, list.length + ' shown');
    const dSig = JSON.stringify(list.map((d) => [d.addr, d.ieee, d.name, d.known, d.rssi, d.lqi, d.frames, d.acked, d.retries, d.role, Math.round(d.ago / 10)])) + ctx.zb.sort + ctx.zb.filter + ctx.zb.net;
    if (!force && dSig === ctx.zb.sig.d) return;
    if (isBusy(ui.devs)) return;
    ctx.zb.sig.d = dSig;
    clear(ui.devs);
    if (!list.length) { add(ui.devs, h('div.empty', icon('mesh'), st.why ? 'Nothing to show while the radio waits.' : 'No device heard yet. Zigbee devices talk every few seconds to minutes.')); return; }
    for (const d of list) {
      const dl = d.ack_req ? Math.round(d.acked * 100 / d.ack_req) : null;
      const lq = Math.round((d.lqi || 0) * 100 / 255);
      const rename = h('button.icon-btn', { title: 'Name it', onclick: (e) => { e.stopPropagation(); zbmonName(ctx, d); } }, icon('edit'));
      // (1.5.4) a device on ZIGMon's Zigbee list is known while it is there: its switch says so and does not move
      // (1.6.5) also one ZIGMon knows by its short address before its own IEEE address was heard on the air
      const kn = d.ieee || d.zigmon ? h('input.toggle', { type: 'checkbox', checked: !!d.known || !!d.zigmon, disabled: !!d.zigmon,
        title: d.zigmon ? "On ZIGMon's Zigbee list: known while it is there" : d.known ? 'In the known list' : 'Not in the known list', 'aria-label': 'Known' }) : null;
      if (kn) {
        kn.addEventListener('click', (e) => e.stopPropagation());
        kn.addEventListener('change', () => withBusy(null, async () => { await api('/m/zbmon/x/known', { ieee: d.ieee, known: kn.checked }); zbmonRefresh(ctx, true); }));
      }
      const idLine = d.ieee || (d.zigmon_ieee ? d.zigmon_ieee + ' (ZIGMon)' : 'IEEE not heard yet');
      const card = h('div.card.rs-dev.zd-open' + (d.ieee && !d.known && !d.zigmon ? '.unknown' : ''), { tabindex: 0, role: 'button', title: 'Everything heard of it',
        onclick: () => zbmonDetail(ctx, d), onkeydown: (e) => { if (e.key === 'Enter') zbmonDetail(ctx, d); } },
        h('div.rs-dev-top', h('span.rs-role.' + d.role.replace(/ /g, '-'), icon(d.role === 'coordinator' ? 'home' : d.role === 'router' ? 'mesh' : d.role === 'end device' ? 'leaf' : 'box')),
          h('div', { style: 'min-width:0;flex:1' }, h('div.rs-t', d.name || (d.addr === 'joining' ? 'Joining device' : d.addr === 'long' ? 'Device ' + (d.ieee || '') : 'Device ' + d.addr),
              d.name_from === 'zigmon' ? h('span.zd-src', { title: "The name ZIGMon gave it" }, 'ZIGMon') : null),
            h('div.rs-m.mono', idLine + ' · ' + d.addr)), d.ieee ? rename : null),
        h('div.rs-dev-mid',
          h('div.rs-cell', h('span.rs-l', 'Signal'), h('span.rs-x', bars(d.rssi), h('b', d.rssi + ' dBm')), h('span.rs-l2', d.rssi_min + ' … ' + d.rssi_max)),
          h('div.rs-cell', h('span.rs-l', 'Link quality'), h('span.rs-x', rsMeter(lq, lq > 70 ? 'ok' : lq > 40 ? 'warn' : 'crit'), h('b', String(d.lqi)))),
          h('div.rs-cell', h('span.rs-l', 'Delivered'), h('span.rs-x', dl === null ? h('b.dim', '—') : [rsMeter(dl, dl > 95 ? 'ok' : dl > 80 ? 'warn' : 'crit'), h('b', dl + ' %')]), h('span.rs-l2', d.retries + ' retries'))),
        h('div.rs-dev-foot', badge(d.role, d.role === 'unknown' ? 'plain' : 'info'), d.mine ? null : badge('PAN ' + d.pan + (chOf[d.pan] ? ' · ch ' + chOf[d.pan] : ''), 'plain'), d.joins ? badge(d.joins + ' joins', d.joins > 2 ? 'warn' : 'plain') : null,
          h('span.dim.small', d.frames + ' frames · ' + rsAgoT(d.ago)), h('div.spacer'),
          kn ? h('label.rs-known', { onclick: (e) => e.stopPropagation() }, kn, h('span', d.zigmon ? 'In ZIGMon' : 'Known')) : null));
      add(ui.devs, card);
    }
  }

  // (1.5.4) one device: everything this gateway heard of it on the air - nothing taken from ZIGMon but its name and
  // whether it is on ZIGMon's list. Refreshed while open.
  function zbmonDetail(ctx, d0) {
    const key = { pan: parseInt(d0.pan, 16), addr: d0.addr === 'joining' ? 0xFFFE : d0.addr === 'long' ? 0xFFFD : parseInt(d0.addr, 16) };
    if (d0.addr === 'long') key.ieee = d0.ieee;   // (1.7.0) heard by its long address only: found by it
    openSheet((p, close) => {
      p.classList.add('zd');
      const head = h('div.zd-head'), tiles = h('div.rs-tiles.zd-tiles'), body = h('div.zd-body');
      const tS = rsTile('Signal'), tL = rsTile('Link quality'), tD = rsTile('Delivered'), tG = rsTile('Talks every');
      add(tiles, [tS.el, tL.el, tD.el, tG.el]);
      const note = h('p.zd-note', icon('radio'), h('span', 'All of this is what the gateway heard on the air on its own: frames, addresses, signal. ' +
        'Nothing is decrypted and nothing comes from ZIGMon, but the name.'));
      add(p, [head, note, tiles, body, h('div.actions', h('button', { type: 'button', onclick: close }, 'Close'))]);
      let alive = true, sig = '';
      const stop = () => { alive = false; };
      const mo = new MutationObserver(() => { if (!p.isConnected) { stop(); mo.disconnect(); } });
      mo.observe(document.body, { childList: true, subtree: true });
      const kvBox = (title, ic, rows) => {
        const shown = rows.filter((r) => r && r[1] !== undefined && r[1] !== null && r[1] !== '');
        if (!shown.length) return null;
        return h('div.zd-box', h('h3', icon(ic), title), h('dl.kv', shown.flatMap(([k, v, hint]) => [h('dt', k), h('dd', v, hint ? h('span.dim.small', ' ' + hint) : null)])));
      };
      const who = (x) => x ? (x.name ? x.name + ' · ' : '') + x.addr + (x.role && x.role !== 'unknown' ? ' (' + x.role + ')' : '') : '';
      const typeBars = (t, all) => {
        const rows = [['Data', t.data, 'e'], ['MAC commands', t.command, 'a'], ['… of them polls', t.poll, 'b'], ['Beacons', t.beacon, 'f'], ['Broadcasts', t.broadcast, 'd']];
        return h('div.zd-bars', rows.filter((r) => r[1]).map(([k, n, c]) => h('div.zd-bar',
          h('span.zd-bl', k), h('span.zd-bt', h('i.' + c, { style: 'width:' + Math.max(2, Math.round(n * 100 / Math.max(1, all))) + '%' })), h('b', String(n)))));
      };
      const minutes = (fr, rs) => {
        const W = 600, H = 104, B = 2, n = fr.length, bw = W / n, top = Math.max(1, ...fr);
        const ns = 'http://www.w3.org/2000/svg';
        const el = (tag, at) => { const e = document.createElementNS(ns, tag); for (const k in at) e.setAttribute(k, at[k]); return e; };
        const svg = el('svg', { viewBox: '0 0 ' + W + ' ' + H, class: 'zd-min', preserveAspectRatio: 'none', role: 'img' });
        fr.forEach((v, i) => { if (v) svg.appendChild(el('rect', { x: (i * bw + 1).toFixed(1), y: (H - B - (H - B - 8) * v / top).toFixed(1), width: (bw - 2).toFixed(1), height: ((H - B - 8) * v / top).toFixed(1), rx: 2, class: 'zd-mb' })); });
        let path = '', pen = false;
        rs.forEach((v, i) => {
          if (v === null) { pen = false; return; }
          const y = 6 + (H - B - 12) * (1 - (Math.max(-100, Math.min(-20, v)) + 100) / 80);
          path += (pen ? 'L' : 'M') + (i * bw + bw / 2).toFixed(1) + ' ' + y.toFixed(1);
          pen = true;
        });
        if (path) svg.appendChild(el('path', { d: path, class: 'zd-ml' }));
        return h('div.zd-box.zd-wide', h('h3', icon('wave'), 'The last 30 minutes', h('span.right.zd-leg', h('i.zd-k1'), 'frames a minute', h('i.zd-k2'), 'signal')), svg,
          h('div.zd-axis', h('span', '30 min ago'), h('span', '15 min'), h('span', 'now')));   // in HTML: the SVG stretches, its text would too
      };
      const draw = (x) => {
        const s1 = JSON.stringify(x);
        if (s1 === sig) return;
        sig = s1;
        const role = x.role || 'unknown';
        clear(head);
        add(head, [h('span.rs-role.' + role.replace(/ /g, '-'), icon(role === 'coordinator' ? 'home' : role === 'router' ? 'mesh' : role === 'end device' ? 'leaf' : 'box')),
          h('div.zd-hm', h('h2', x.name || (x.addr === 'joining' ? 'Joining device' : x.addr === 'long' ? 'Device ' + (x.ieee || '') : 'Device ' + x.addr),
              x.name_from === 'zigmon' ? h('span.zd-src', 'ZIGMon') : x.name_from === 'gateway' ? h('span.zd-src', 'named here') : null),
            h('div.mono.dim', (x.ieee || 'IEEE not heard yet') + ' · ' + x.addr + ' · PAN ' + x.pan + (x.channel ? ' · channel ' + x.channel : '')),
            h('div.zd-badges', badge(role, role === 'unknown' ? 'plain' : 'info'), x.mine ? badge('your network', 'ok') : badge('another network', 'warn'),
              x.zigmon ? badge("on ZIGMon's list", 'ok') : x.known ? badge('known', 'ok') : x.ieee ? badge('not known', 'warn') : null,
              x.joins ? badge(x.joins + ' joins', x.joins > 2 ? 'warn' : 'plain') : null))]);
        const dl = x.ack_req ? Math.round(x.acked * 100 / x.ack_req) : null;
        tS.set(x.rssi + ' dBm', x.rssi_min + ' … ' + x.rssi_max + ' dBm', rsSig(x.rssi));
        tL.set(String(x.lqi), Math.round(x.lqi * 100 / 255) + ' % of the best', x.lqi > 180 ? 'ok' : x.lqi > 100 ? 'warn' : 'crit');
        tD.set(dl === null ? '—' : dl + ' %', x.ack_req ? x.acked + ' of ' + x.ack_req + ' acknowledged · ' + x.retries + ' retries' : 'nothing asked for an ack yet', dl === null ? '' : dl > 95 ? 'ok' : dl > 80 ? 'warn' : 'crit');
        tG.set(x.gap_s ? rsAgo(x.gap_s).replace('now', '< 5 s') : '—', x.frames + ' frames · heard ' + rsAgo(x.ago) + (x.ago < 5 ? '' : ' ago'));
        const t = x.types || {}, n = x.nwk || {}, all = x.frames || 1;
        const secPct = n.secured + n.plain ? Math.round(n.secured * 100 / (n.secured + n.plain)) : null;
        const ja = x.joined_as, bc = x.beacon;
        clear(body);
        add(body, [minutes(x.minutes_frames || [], x.minutes_rssi || []),
          h('div.zd-box', h('h3', icon('gauge'), 'Frames'), typeBars(t, all),
            h('div.dim.small.zd-foot', x.frames + ' in all · ' + x.bytes + ' bytes · ' + x.avg_bytes + ' bytes each on average')),
          kvBox('Network layer', 'lock', [
            ['Secured', secPct === null ? '—' : secPct + ' %', secPct === null ? '' : n.secured + ' secured, ' + n.plain + ' in the clear'],
            ['Passed on for others', n.relayed ? String(n.relayed) : '0', n.relayed ? 'it routes' : ''],
            ['Frame counter', n.counter !== undefined ? n.counter.toLocaleString() : '', 'only grows; it starts over when the device is reset'],
            ['Network key', n.key_seq !== undefined ? 'sequence ' + n.key_seq : '']]),
          kvBox('Its links', 'mesh', [
            ['Parent', x.parent ? who(x.parent) : '', x.parent ? 'the device it polls for its messages' : ''],
            ...(x.hops || []).map((hp, i) => [i ? '' : 'Sends to', who(hp), hp.frames + ' frames'])]),
          kvBox('What it said of itself', 'info', ja || bc ? [
            ja ? ['Joined as', ja.router ? 'a router (full-function)' : 'an end device'] : null,
            ja ? ['Power', ja.mains ? 'mains' : 'a battery'] : null,
            ja ? ['Receiver', ja.rx_idle ? 'on while idle' : 'asleep between polls'] : null,
            bc ? ['Room to join it', (bc.router_room ? 'routers' : '') + (bc.router_room && bc.end_room ? ' and ' : '') + (bc.end_room ? 'end devices' : '') || 'none'] : null,
            bc ? ['Depth in the tree', String(bc.depth)] : null] : [['', 'Nothing yet: a device says this when it joins, a router in its beacons.']]),
          kvBox('Heard', 'clock', [
            ['First', fmtDT(x.first)], ['For', rsAgo(x.age).replace('now', 'a moment')], ['Last', rsAgo(x.ago) + (x.ago < 5 ? '' : ' ago')]]),
          (x.alerts || []).length ? h('div.zd-box.zd-wide', h('h3', icon('alert'), 'Alerts about it'),
            (x.alerts || []).slice(0, 10).map((a) => h('div.rs-row.rs-alert' + (a.warn ? '.warn' : ''), h('span.rs-ic', icon(ALERT_ICON[a.kind] || 'info')),
              h('div.rs-main', h('div.rs-t', a.text), h('div.rs-m', fmtDT(a.at) + ' · ' + a.kind.replace(/_/g, ' ')))))) : null]);
      };
      const load = async () => {
        if (!alive) return;
        try {
          draw(await api('/m/zbmon/x/device', key));
        } catch (e) {
          if (!sig) { clear(body); add(body, h('div.empty', icon('radio'), e.message || 'Not heard any more.')); }
        }
        if (alive) setTimeout(load, 3000);
      };
      load();
    });
  }
  function zbmonName(ctx, d) {
    openSheet((p, close) => {
      const inp = h('input', { type: 'text', maxlength: 23, value: d.name || '', placeholder: 'Kitchen sensor' });
      const go = h('button.primary', { type: 'submit' }, 'Save');
      const f = h('form', h('label.field', h('span', 'Name'), inp), h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go));
      f.addEventListener('submit', (e) => { e.preventDefault(); withBusy(go, async () => { await api('/m/zbmon/x/name', { ieee: d.ieee, name: inp.value.trim() }); close(); zbmonRefresh(ctx, true); }); });
      add(p, [h('h2', 'Name this device'), h('p.lead', h('span.mono', d.ieee), ' · ' + d.addr + '. The name stays on this gateway, by IEEE address.'), f]);
    });
  }

  // A line chart in SVG: series over time (x: unix s), a y range with grid lines, optional bands where state is set.
  // series: [{ vals: [..], cls: 'a'|'b'|..., dash, area }], marks: [[x0, x1, cls]]
  function rsChart(xs, series, opt) {
    const W = Math.max(300, Math.round(opt.w || 720)), H = opt.h || 180, L = 38, R = 8, T = 10, B = 22;   // W: the box's own width, so nothing stretches
    const ns = 'http://www.w3.org/2000/svg';
    const el = (tag, at) => { const e = document.createElementNS(ns, tag); for (const k in at) e.setAttribute(k, at[k]); return e; };
    const svg = el('svg', { viewBox: '0 0 ' + W + ' ' + H, class: 'rs-chart', preserveAspectRatio: 'none', role: 'img' });
    if (!xs.length) { const t = el('text', { x: W / 2, y: H / 2, 'text-anchor': 'middle', class: 'rs-ch-empty' }); t.textContent = opt.empty || 'No data yet'; svg.appendChild(t); return svg; }
    const x0 = xs[0], x1 = Math.max(xs[xs.length - 1], x0 + 60);
    let lo = opt.min, hi = opt.max;
    if (lo === undefined || hi === undefined) {
      const all = series.flatMap((s) => s.vals).filter((v) => v !== null && v !== undefined);
      lo = lo === undefined ? Math.min(...all) - 3 : lo;
      hi = hi === undefined ? Math.max(...all) + 3 : hi;
    }
    if (hi - lo < 6) hi = lo + 6;
    const X = (x) => L + (W - L - R) * (x - x0) / (x1 - x0), Y = (v) => T + (H - T - B) * (1 - (v - lo) / (hi - lo));
    for (const [a, b, cls] of opt.marks || []) svg.appendChild(el('rect', { x: X(a), y: T, width: Math.max(2, X(b) - X(a)), height: H - T - B, class: 'rs-ch-mark ' + cls }));
    const step = Math.max(1, Math.round((hi - lo) / 4));
    for (let v = Math.ceil(lo / step) * step; v <= hi; v += step) {
      svg.appendChild(el('line', { x1: L, x2: W - R, y1: Y(v), y2: Y(v), class: 'rs-ch-grid' }));
      const t = el('text', { x: L - 6, y: Y(v) + 4, 'text-anchor': 'end', class: 'rs-ch-lab' }); t.textContent = v; svg.appendChild(t);
    }
    for (let i = 0; i < 4; i++) {
      const x = x0 + (x1 - x0) * i / 3;
      const t = el('text', { x: X(x), y: H - 6, 'text-anchor': i === 0 ? 'start' : i === 3 ? 'end' : 'middle', class: 'rs-ch-lab' });
      t.textContent = fmtTime(Math.round(x), x1 - x0 < 600 ? true : false);   // (1.5.4) a short span: with seconds, not 4x the same minute
      svg.appendChild(t);
    }
    for (const s of series) {
      let d = '', pen = false, first = null, last = null;
      s.vals.forEach((v, i) => {
        if (v === null || v === undefined) { pen = false; return; }
        d += (pen ? 'L' : 'M') + X(xs[i]).toFixed(1) + ' ' + Y(v).toFixed(1);
        if (first === null) first = i;
        last = i;
        pen = true;
      });
      if (!d) continue;
      if (first === last) {   // (1.5.4) one point so far: a dot, not an invisible line
        svg.appendChild(el('circle', { cx: X(xs[first]).toFixed(1), cy: Y(s.vals[first]).toFixed(1), r: 3, class: 'rs-ch-dot ' + s.cls }));
        continue;
      }
      if (s.area && first !== null) svg.appendChild(el('path', { d: d + 'L' + X(xs[last]).toFixed(1) + ' ' + (H - B) + 'L' + X(xs[first]).toFixed(1) + ' ' + (H - B) + 'Z', class: 'rs-ch-area ' + s.cls }));
      svg.appendChild(el('path', { d, class: 'rs-ch-line ' + s.cls + (s.dash ? ' dash' : '') }));
    }
    return svg;
  }
  function rsLegend(items) { return h('div.rs-legend', items.map(([cls, text]) => h('span', h('i.' + cls), text))); }

  // -- the Interference guard ------------------------------------------------------------------------------------------
  function rfguardPage(page, ctx) {
    ctx.rg = { st: null, sig: '' };
    const ui = ctx.rgUi = {};
    ui.why = h('div');
    ui.big = h('div.rg-big');
    ui.bigT = h('div.rg-big-t');
    ui.bigS = h('div.rg-big-s');
    ui.tNoise = rsTile('Noise');
    ui.tBusy = rsTile('Busy');
    ui.tFloor = rsTile('Band floor');
    ui.tBest = rsTile('Quietest channel');
    ui.chart = h('div.rs-chart-wrap');
    ui.chans = h('div.rg-chans');
    ui.log = h('div.rs-list');
    const hero = h('div.card.rs-hero.rg-hero', h('div.rg-top', ui.big, h('div', { style: 'min-width:0' }, ui.bigT, ui.bigS)),
      h('div.rs-tiles', ui.tNoise.el, ui.tBusy.el, ui.tFloor.el, ui.tBest.el));
    add(page, [ui.why, hero,
      h('div.card', h('h2', icon('wave'), 'The last two hours', h('span.right', rsLegend([['a', 'Noise'], ['c', 'Peak'], ['d', 'Baseline'], ['b', 'Busy %']]))), ui.chart),
      h('div.grid.g2.rs-two',
        h('div.card', h('h2', icon('radio'), 'Every Zigbee channel', h('span.right.small.dim', 'the last hour')), ui.chans),
        h('div.card', h('h2', icon('history'), 'Alarms', h('span.right', h('button.small.ghost', { onclick: async (e) => {
          if (await confirmSheet('Learn the baselines again?', 'After moving your network to another channel: the guard forgets what it learned and starts again.', 'Learn again'))
            withBusy(e.currentTarget, async () => { await api('/m/rfguard/x/reset', {}); toast('Learning again', 'ok'); rfguardRefresh(ctx, true); });
        } }, 'Learn again'))), ui.log))]);
    rfguardRefresh(ctx, true);
  }
  async function rfguardRefresh(ctx, force) {
    const st = await api('/m/rfguard/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.rg.st = st;
    rfguardDraw(ctx, force);
  }
  function rfguardDraw(ctx, force) {
    const st = ctx.rg.st, ui = ctx.rgUi;
    if (!st || !ui) return;
    clear(ui.why);
    add(ui.why, rsWhy(st.why));
    const tone = st.jamming ? 'crit' : st.interference ? 'warn' : st.sweeps ? 'ok' : 'plain';
    ui.big.className = 'rg-big ' + tone;
    clear(ui.big);
    add(ui.big, icon(st.jamming ? 'alert' : st.interference ? 'wave' : 'shield'));
    patch(ui.bigT, st.why ? 'Waiting for the radio' : !st.sweeps ? 'Waiting for the first sweep' : st.jamming ? 'Jamming' : st.interference ? 'Interference on channel ' + st.channel : 'Channel ' + st.channel + ' is quiet');
    const from = { set: 'set here', zbmon: 'your network\'s, from the Zigbee monitor', default: 'the default: switch the Zigbee monitor on or pick one in Settings' }[st.channel_from];
    patch(ui.bigS, st.jamming ? 'The whole band\'s quiet floor is up ' + (st.floor - st.floor_baseline) + ' dB since ' + fmtTime(st.since) + '. Nothing ordinary does that: something transmits across all of 2.4 GHz.'
      : st.interference ? 'Since ' + fmtTime(st.since) + ': ' + (st.noise - st.baseline >= st.rise_db ? (st.noise - st.baseline) + ' dB above its baseline' : 'busy ' + st.busy + ' % of the time') + '. Zigbee devices on it may miss messages.'
      : 'Channel ' + st.channel + ' (' + from + '). Interference: ' + st.rise_db + ' dB above its baseline or busy ' + st.busy_pct + ' %' + (st.jam_db ? '; jamming: the band ' + st.jam_db + ' dB up.' : '.'));
    const nb = st.noise !== null && st.baseline !== null ? st.noise - st.baseline : null;
    ui.tNoise.set(st.noise === null ? '—' : st.noise + ' dBm', st.baseline === null ? 'learning its baseline' : 'baseline ' + st.baseline + ' dBm' + (nb !== null && nb > 0 ? ' · +' + nb + ' dB' : ''), nb !== null && nb >= st.rise_db ? 'warn' : '');
    ui.tBusy.set(st.busy === null ? '—' : st.busy + ' %', 'of the time, on its channel', st.busy !== null && st.busy >= st.busy_pct ? 'warn' : '');
    ui.tFloor.set(st.floor === null ? '—' : st.floor + ' dBm', st.floor_baseline === null ? '' : 'baseline ' + st.floor_baseline + ' dBm', st.jamming ? 'crit' : '');
    ui.tBest.set(st.best ? String(st.best) : '—', st.best && st.best !== st.channel && st.gain >= 3 ? st.gain + ' dB quieter than ' + st.channel : st.best ? 'yours is as good' : 'not measured yet', st.best && st.best !== st.channel && st.gain >= 6 ? 'ok' : '');
    const sig = JSON.stringify([st.points, st.channels, st.log]);
    if (!force && sig === ctx.rg.sig) return;
    ctx.rg.sig = sig;
    const P = st.points || [], xs = P.map((p) => p[0]);
    const marks = [];
    P.forEach((p, i) => { if (p[6]) marks.push([p[0], P[i + 1] ? P[i + 1][0] : p[0] + 60, p[6] & 2 ? 'crit' : 'warn']); });
    clear(ui.chart);
    add(ui.chart, rsChart(xs, [{ vals: P.map((p) => p[3] === null ? null : -110 + p[3] * 0.5), cls: 'b', area: true },
      { vals: P.map((p) => p[2]), cls: 'c' }, { vals: P.map((p) => p[5]), cls: 'd', dash: true }, { vals: P.map((p) => p[1]), cls: 'a' }],
      { w: ui.chart.clientWidth, min: -110, max: -50, h: 200, marks, empty: 'A point a minute: the first one comes after a minute.' }));
    clear(ui.chans);
    const vals = (st.channels || []).map((c) => c.noise).filter((v) => v !== null);
    const lo = Math.min(-105, ...vals), hi = Math.max(-60, ...vals);
    for (const c of st.channels || []) {
      const pct = c.noise === null ? 0 : Math.round((c.noise - lo) * 100 / (hi - lo));
      add(ui.chans, h('div.rg-ch' + (c.ch === st.channel ? '.mine' : '') + (c.ch === st.best ? '.best' : ''), { title: 'Channel ' + c.ch + ': ' + (c.noise === null ? 'not measured' : c.noise + ' dBm, busy ' + (c.busy === null ? '?' : c.busy) + ' %') },
        h('div.rg-bar', h('i', { style: 'height:' + Math.max(3, pct) + '%' }), c.busy ? h('b', { style: 'height:' + Math.min(100, c.busy) + '%' }) : null),
        h('div.rg-n', String(c.ch)), h('div.rg-v', c.noise === null ? '—' : String(c.noise))));
    }
    clear(ui.log);
    if (!(st.log || []).length) add(ui.log, h('div.rs-empty', icon('check'), 'No alarm since the guard started.'));
    for (const r of st.log || []) {
      add(ui.log, h('div.rs-row.rs-alert' + (r.on ? '.warn' : ''), h('span.rs-ic', icon(r.kind === 'jamming' ? 'alert' : 'wave')),
        h('div.rs-main', h('div.rs-t', (r.kind === 'jamming' ? 'Jamming ' : 'Interference ') + (r.on ? 'began' : 'ended') + ' on channel ' + r.channel),
          h('div.rs-m', fmtDT(r.at) + ' · ' + r.noise + ' dBm, baseline ' + r.baseline + ' dBm'))));
    }
  }

  // -- Green Power switches ------------------------------------------------------------------------------------------
  function gpowerPage(page, ctx) {
    ctx.gp = { st: null, sig: '', presses: {} };
    const ui = ctx.gpUi = {};
    ui.why = h('div');
    ui.ring = h('div.gp-ring');
    ui.title = h('div.rs-head-t');
    ui.sub = h('div.rs-head-s');
    ui.pair = h('button.primary', { onclick: (e) => gpowerPost(ctx, 'pair', { on: !(ctx.gp.st && ctx.gp.st.pairing) }, e.currentTarget) }, icon('plus'), 'Pair a switch');
    ui.add = h('button', { onclick: () => gpowerAddSheet(ctx, '') }, icon('key'), 'Add by SrcID');
    ui.help = h('div.gp-help', { hidden: true },
      h('div', h('b', 'Philips Hue Tap: '), 'hold a button (or 1 and 2 together) about 10 s; or just press it - a Tap sends no key.'),
      h('div', h('b', 'EnOcean PTM 215Z / Friends of Hue: '), 'hold one contact for 7 s or more, or press A0 A1 B0 B1 in its pairing pattern; its key comes with it.'),
      h('div', h('b', 'Other ZGP switches: '), 'as their manual says for pairing with a Zigbee hub.'));
    const hero = h('div.card.rs-hero', h('div.rs-head', ui.ring, h('div', { style: 'min-width:0;flex:1' }, ui.title, ui.sub), h('div.row', { style: 'gap:8px' }, ui.add, ui.pair)), ui.help);
    ui.cards = h('div.rs-devs');
    ui.heard = h('div.rs-list');
    ui.heardCard = h('div.card', { hidden: true }, h('h2', icon('search'), 'Heard, not added', h('span.right.small.dim', 'switches pressed near the gateway')), ui.heard);
    add(page, [ui.why, hero, section('Switches'), ui.cards, h('div', { style: 'height:var(--gap)' }), ui.heardCard]);
    gpowerRefresh(ctx, true);
  }
  async function gpowerRefresh(ctx, force) {
    const st = await api('/m/gpower/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    gpowerDraw(ctx, st, force);
  }
  async function gpowerPost(ctx, call, body, btn, words) {
    await withBusy(btn, async () => { const st = await api('/m/gpower/x/' + call, body); if (words) toast(words, 'ok'); gpowerDraw(ctx, st, true); });
  }
  function gpowerDraw(ctx, st, force) {
    const ui = ctx.gpUi, prev = ctx.gp.st;
    ctx.gp.st = st;
    clear(ui.why);
    add(ui.why, rsWhy(st.why));
    const pairing = st.pairing > 0;
    ui.ring.className = 'gp-ring' + (pairing ? ' on' : '');
    clear(ui.ring);
    add(ui.ring, [icon('leaf'), pairing ? h('b', String(st.pairing)) : null]);
    patch(ui.title, pairing ? 'Pairing: press or hold the switch now' : st.switches.length ? st.switches.length + ' switch' + (st.switches.length === 1 ? '' : 'es') : 'No switch yet');
    const from = { set: 'set here', zbmon: 'your Zigbee network\'s', default: 'channel 11, where EnOcean switches start' }[st.channel_from];
    patch(ui.sub, pairing ? 'Listening on channel ' + st.channel + ' for ' + st.pairing + ' s more: the first switch that sends its commissioning (or, a Hue Tap, any press) is added.'
      : 'Listening on channel ' + st.channel + ' (' + from + '). Nothing is sent: the gateway hears the switches as a Zigbee hub would.');
    ui.pair.className = pairing ? '' : 'primary';
    clear(ui.pair);
    add(ui.pair, pairing ? [icon('x'), 'Stop pairing'] : [icon('plus'), 'Pair a switch']);
    ui.help.hidden = !pairing;
    if (prev && prev.pairing && !pairing && st.switches.length > prev.switches.length) toast('Switch added: ' + st.switches[st.switches.length - 1].name, 'ok');
    // a press since the last look: that card flashes
    const flash = new Set();
    for (const d of st.switches) { const was = ctx.gp.presses[d.srcid]; if (was !== undefined && d.presses > was) flash.add(d.srcid); ctx.gp.presses[d.srcid] = d.presses; }
    const sig = JSON.stringify(st.switches) + JSON.stringify(st.heard);
    if (!force && sig === ctx.gp.sig && !flash.size) return;
    if (isBusy(ui.cards)) return;
    ctx.gp.sig = sig;
    clear(ui.cards);
    if (!st.switches.length) add(ui.cards, h('div.empty', { style: 'grid-column:1/-1' }, icon('leaf'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No switch yet'),
      h('div', 'Pair a Hue Tap, an EnOcean PTM 215Z or another Green Power switch: each press becomes an event for ZIGMon.')));
    for (const d of st.switches) {
      const keyB = d.key === 'ok' ? badge('Key works', 'ok') : d.key === 'unconfirmed' ? badge('Key to confirm', 'info') : d.security === 'none' ? null : badge('No key', 'warn');
      const card = h('div.card.rs-dev.gp-card' + (flash.has(d.srcid) ? '.flash' : ''),
        h('div.rs-dev-top', h('span.rs-role.router', icon('leaf')), h('div', { style: 'min-width:0;flex:1' }, h('div.rs-t', d.name), h('div.rs-m.mono', d.srcid + ' · ' + d.kind)),
          h('button.icon-btn', { title: 'Rename, key', onclick: () => gpowerEditSheet(ctx, d) }, icon('edit'))),
        h('div.gp-last', h('div.gp-press', d.presses ? d.last.replace(/_/g, ' ') : '—'), h('div.rs-m', d.presses ? d.presses + ' presses · ' + rsAgoT(d.ago) : 'not pressed yet')),
        d.mic_fail ? banner('warn', 'key', d.key === 'none' ? 'It sends encrypted: add its key (on its label or QR code).' : 'Its frames do not open with this key: check the key.') : null,
        h('div.rs-dev-foot', badge(d.security === 'encrypted' ? 'Encrypted' : d.security === 'signed' ? 'Signed' : 'Unsecured', d.security === 'none' ? 'plain' : 'info'), keyB,
          d.presses ? h('span.small.dim', h('span', bars(d.rssi)), ' ' + d.rssi + ' dBm') : null, h('div.spacer'), h('span.small.dim.mono', d.entity)));
      add(ui.cards, card);
    }
    ui.heardCard.hidden = !(st.heard || []).length;
    clear(ui.heard);
    for (const x of st.heard || []) {
      add(ui.heard, h('div.rs-row', h('span.rs-ic', icon('leaf')), h('div.rs-main', h('div.rs-t.mono', x.srcid), h('div.rs-m', x.frames + ' frames · ' + (x.last === 'encrypted' ? '' : x.last.replace(/_/g, ' ') + ' · ') + x.security + ' · ' + rsAgoT(x.ago) + (x.commissioning ? ' · sent its commissioning' : ''))),
        h('button.small', { onclick: () => gpowerAddSheet(ctx, x.srcid) }, icon('plus'), 'Add')));
    }
  }
  function gpowerAddSheet(ctx, src) {
    openSheet((p, close) => {
      const sid = h('input.mono', { type: 'text', value: src, placeholder: '0151a2b3', maxlength: 8, autocomplete: 'off', spellcheck: 'false' });
      const nm = h('input', { type: 'text', maxlength: 23, placeholder: 'Hall switch' });
      const key = h('input.mono', { type: 'password', placeholder: 'only for a switch that encrypts', autocomplete: 'off' });
      const go = h('button.primary', { type: 'submit' }, 'Add');
      const f = h('form', h('label.field', h('span', 'SrcID (8 hex digits)'), sid), h('label.field', h('span', 'Name'), nm),
        h('label.field', h('span', 'Key (32 hex digits)'), key), h('div.help', 'An EnOcean switch has both on its label or in its QR code (SrcID and key). A Hue Tap has no key.'),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go));
      f.addEventListener('submit', (e) => {
        e.preventDefault();
        withBusy(go, async () => {
          try { const st = await api('/m/gpower/x/add', { srcid: sid.value.trim().toLowerCase(), name: nm.value.trim(), key: key.value.trim() }); close(); toast('Added', 'ok'); gpowerDraw(ctx, st, true); }
          finally { key.value = ''; }
        });
      });
      add(p, [h('h2', 'Add a Green Power switch'), h('p.lead', 'By the SrcID it sends with. Pairing (the button on the page) finds it by itself.'), f]);
    });
  }
  function gpowerEditSheet(ctx, d) {
    openSheet((p, close) => {
      const nm = h('input', { type: 'text', maxlength: 23, value: d.name });
      const key = h('input.mono', { type: 'password', placeholder: d.key === 'none' ? 'none' : 'set (ends …' + d.key_end + '): type a new one to replace it', autocomplete: 'off' });
      const save = h('button.primary', { type: 'submit' }, 'Save');
      const del = h('button.danger', { type: 'button', onclick: async () => {
        if (!await confirmSheet('Remove ' + d.name + '?', 'Its entity goes from ZIGMon. Pair it again to bring it back.', 'Remove', 'danger')) return;
        const st = await api('/m/gpower/x/remove', { srcid: d.srcid }).catch(fail);
        if (st) gpowerDraw(ctx, st, true);
      } }, icon('trash'), 'Remove');
      const f = h('form', h('label.field', h('span', 'Name'), nm), h('label.field', h('span', 'Key'), key),
        h('div.actions', del, h('div.spacer'), h('button', { type: 'button', onclick: close }, 'Cancel'), save));
      f.addEventListener('submit', (e) => {
        e.preventDefault();
        withBusy(save, async () => {
          try {
            let st = null;
            if (nm.value.trim() && nm.value.trim() !== d.name) st = await api('/m/gpower/x/rename', { srcid: d.srcid, name: nm.value.trim() });
            if (key.value.trim()) st = await api('/m/gpower/x/key', { srcid: d.srcid, key: key.value.trim() });
            close();
            if (st) gpowerDraw(ctx, st, true);
          } finally { key.value = ''; }
        });
      });
      add(p, [h('h2', d.name), h('p.lead', h('span.mono', d.srcid), ' · ' + d.kind), f]);
    });
  }

  // -- Bluetooth long range ------------------------------------------------------------------------------------------
  function blelrPage(page, ctx) {
    ctx.lr5 = { sig: '', filter: 'all' };
    const ui = ctx.lr5Ui = {};
    ui.why = h('div');
    ui.tAdv = rsTile('Advertisers');
    ui.tCoded = rsTile('Long range');
    ui.tRate = rsTile('Advertisements');
    ui.tAux = rsTile('Chains followed');
    ui.sub = h('div.rs-head-s');
    ui.list = h('div.rs-devs');
    ui.count = h('span.small.dim');
    ui.seg = h('div.seg', [['all', 'All'], ['coded', 'Long range'], ['named', 'Named']].map(([v, l]) => {
      const b = h('button', { type: 'button', onclick: () => { ctx.lr5.filter = v; blelrRefresh(ctx, true); } }, l);
      b.dataset.v = v;
      return b;
    }));
    add(page, [ui.why, h('div.card.rs-hero', h('div.rs-head', h('div.ent-icon.on', icon('longrange')), h('div', { style: 'min-width:0' }, h('div.rs-head-t', 'Bluetooth 5 around the gateway'), ui.sub)),
      h('div.rs-tiles', ui.tAdv.el, ui.tCoded.el, ui.tRate.el, ui.tAux.el)), section('Extended advertisers', ui.count, ui.seg), ui.list]);
    blelrRefresh(ctx, true);
  }
  async function blelrRefresh(ctx, force) {
    const st = await api('/m/blelr/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    const ui = ctx.lr5Ui;
    clear(ui.why);
    add(ui.why, rsWhy(st.why));
    patch(ui.sub, (st.coded_on ? 'Listening on 1M and on the coded PHY (long range) by turns, ' : st.coded_can ? 'Listening on 1M (long range is off in Settings), ' : 'Listening on 1M, ')
      + 'following each extended advertisement to its data. All of it reaches BLE sensors and BLE presence too.');
    const adv = st.advertisers || [], recent = adv.filter((a) => a.ago < 600);
    const coded = recent.filter((a) => a.primary === 'coded' || a.secondary === 'coded').length;
    ui.tAdv.set(String(recent.length), 'in the last 10 minutes');
    ui.tCoded.set(String(coded), st.coded_on ? 'on the coded PHY' : 'coded PHY off', coded ? 'ok' : '');
    ui.tRate.set(String(st.per_min || 0), 'a minute · ' + (st.total || 0) + ' in all');
    const fol = st.aux_followed || 0, mis = st.aux_missed || 0;
    ui.tAux.set(fol ? Math.round((fol - mis) * 100 / fol) + ' %' : '—', fol ? (fol - mis) + ' of ' + fol + ' AuxPtrs caught' : 'none to follow yet', fol && mis * 5 > fol ? 'warn' : '');
    for (const b of ui.seg.children) b.classList.toggle('on', b.dataset.v === ctx.lr5.filter);
    let list = adv.slice().sort((a, b) => a.ago - b.ago || b.rssi - a.rssi);
    if (ctx.lr5.filter === 'coded') list = list.filter((a) => a.primary === 'coded' || a.secondary === 'coded');
    if (ctx.lr5.filter === 'named') list = list.filter((a) => a.name);
    patch(ui.count, list.length + ' shown');
    const sig = JSON.stringify(list.map((a) => [a.mac, a.rssi, a.count, a.name, Math.round(a.ago / 15)])) + ctx.lr5.filter;
    if (!force && sig === ctx.lr5.sig) return;
    ctx.lr5.sig = sig;
    clear(ui.list);
    if (!list.length) {
      // (1.5.5) whether the receiver hears Bluetooth at all: an empty list then means nobody near uses extended advertising
      const cl = st.heard_classic, ex = st.heard_ext;
      const fmt = (n) => Number(n || 0).toLocaleString();
      const said = st.why ? 'Nothing while the radio waits.'
        : cl == null ? 'No extended advertiser heard yet: most phones and sensors still advertise the classic way (those go to BLE sensors and presence as before).'
        : !cl && !ex ? 'The radio has heard no Bluetooth at all since it started - nothing advertises near the gateway, or its receiver does not listen (the EFR32 radio page says which).'
        : 'The receiver works: ' + fmt(cl) + ' classic advertisements heard since the radio started' + (ex ? ', ' + fmt(ex) + ' extended' : ', none extended')
          + '. No device near the gateway uses extended advertising yet - most phones and sensors still advertise the classic way (those go to BLE sensors and presence as before).';
      add(ui.list, h('div.empty', { style: 'grid-column:1/-1' }, icon('longrange'), said));
      return;
    }
    for (const a of list) {
      const phy = (p) => h('span.lr5-phy.' + p, p === 'coded' ? 'Coded · LR' : p);
      add(ui.list, h('div.card.rs-dev',
        h('div.rs-dev-top', h('span.rs-role' + (a.primary === 'coded' ? '.coordinator' : '.router'), icon(a.primary === 'coded' ? 'longrange' : 'bt')),
          h('div', { style: 'min-width:0;flex:1' }, h('div.rs-t', a.name || 'Unnamed'), h('div.rs-m.mono', a.mac + (a.random ? ' · random' : '')))),
        h('div.rs-dev-mid',
          h('div.rs-cell', h('span.rs-l', 'Signal'), h('span.rs-x', bars(a.rssi), h('b', a.rssi + ' dBm')), h('span.rs-l2', 'best ' + a.rssi_max)),
          h('div.rs-cell', h('span.rs-l', 'PHY'), h('span.rs-x', phy(a.primary), a.secondary !== a.primary ? phy(a.secondary) : null)),
          h('div.rs-cell', h('span.rs-l', 'Data'), h('span.rs-x', h('b', a.bytes + ' B')), h('span.rs-l2', a.tx_power !== undefined ? 'TX ' + a.tx_power + ' dBm' : 'TX power not sent'))),
        h('div.lr5-hex.mono', a.data ? a.data.replace(/(..)/g, '$1 ').trim() + (a.bytes > 32 ? ' …' : '') : ''),
        h('div.rs-dev-foot', a.connectable ? badge('Connectable', 'info') : badge('Broadcast', 'plain'), a.cut ? badge('Cut to fit', 'warn') : null,
          a.sid !== undefined ? h('span.small.dim', 'set ' + a.sid) : null, h('span.small.dim', a.count + ' heard · ' + rsAgoT(a.ago)))));
    }
  }

  // -- the radio's history -------------------------------------------------------------------------------------------
  function radiohistPage(page, ctx) {
    ctx.rh = { range: '6h', sig: '', st: null };
    const ui = ctx.rhUi = {};
    ui.why = h('div');
    ui.seg = h('div.seg', ['1h', '6h', '24h', '7d', '30d'].map((v) => {
      const b = h('button', { type: 'button', onclick: () => { ctx.rh.range = v; radiohistRefresh(ctx, true); } }, v);
      b.dataset.v = v;
      return b;
    }));
    ui.csv = h('button', { onclick: () => radiohistCsv(ctx) }, icon('download'), 'CSV');
    ui.noiseMap = h('div.rh-map');
    ui.busyMap = h('div.rh-map');
    ui.temp = h('div.rs-chart-wrap');
    ui.rates = h('div.rs-chart-wrap');
    ui.span = h('span.small.dim');
    add(page, [ui.why, section('History', ui.span, ui.seg, ui.csv),
      h('div.card', h('h2', icon('radio'), 'Noise of every Zigbee channel', h('span.right', h('span.rh-scale', h('span', '-105'), h('i'), h('span', '-60 dBm')))), ui.noiseMap),
      h('div.card', { style: 'margin-top:var(--gap)' }, h('h2', icon('gauge'), 'How busy each channel was', h('span.right', h('span.rh-scale.busy', h('span', '0'), h('i'), h('span', '100 %')))), ui.busyMap),
      h('div.grid.g2', { style: 'margin-top:var(--gap)' },
        h('div.card', h('h2', icon('thermo'), 'EFR32 temperature'), ui.temp),
        h('div.card', h('h2', icon('wave'), 'Traffic a minute', h('span.right', rsLegend([['a', 'BLE'], ['e', 'Zigbee'], ['f', 'BT5 extended']]))), ui.rates))]);
    radiohistRefresh(ctx, true);
  }
  async function radiohistRefresh(ctx, force) {
    const st = await api('/m/radiohist/x/series', { range: ctx.rh.range }).catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.rh.st = st;
    const ui = ctx.rhUi;
    for (const b of ui.seg.children) b.classList.toggle('on', b.dataset.v === ctx.rh.range);
    clear(ui.why);
    add(ui.why, rsWhy(st.why));
    patch(ui.span, st.oldest ? 'recording since ' + fmtDT(st.oldest) : 'nothing recorded yet');
    const sig = JSON.stringify(st.points) + ctx.rh.range;
    if (!force && sig === ctx.rh.sig) return;
    ctx.rh.sig = sig;
    const P = st.points || [];
    const xs = P.map((p) => p[0]);
    const map = (el, col, kind) => {
      clear(el);
      if (!P.length) { add(el, h('div.rs-empty', icon('clock'), 'The first minute comes soon.')); return; }
      const cv = h('canvas', { width: P.length, height: 16 });
      const g = cv.getContext('2d');
      const img = g.createImageData(P.length, 16);
      P.forEach((p, x) => {
        for (let k = 0; k < 16; k++) {
          const v = parseInt(p[col].substr(2 * k, 2), 16);
          const i = ((15 - k) * P.length + x) * 4;
          if (v === 255) { img.data[i + 3] = 0; continue; }
          const t = kind === 'noise' ? Math.max(0, Math.min(1, ((v - 128) + 105) / 45)) : Math.min(1, v / 100);
          const c = rhColor(t, kind);
          img.data[i] = c[0]; img.data[i + 1] = c[1]; img.data[i + 2] = c[2]; img.data[i + 3] = 255;
        }
      });
      g.putImageData(img, 0, 0);
      const axis = h('div.rh-axis', [25, 20, 15, 11].map((ch) => h('span', { style: 'top:' + ((26 - ch + 0.5) * 100 / 16) + '%' }, String(ch))));
      const times = h('div.rh-times', [0, 1, 2, 3].map((i) => h('span', fmtTime(xs[0] + (xs[xs.length - 1] - xs[0]) * i / 3, xs[xs.length - 1] - xs[0] < 600 ? true : false))));
      add(el, [h('div.rh-plot', axis, cv), times]);
    };
    map(ui.noiseMap, 6, 'noise');
    map(ui.busyMap, 7, 'busy');
    clear(ui.temp);
    add(ui.temp, rsChart(xs, [{ vals: P.map((p) => p[1] === null ? null : p[1] / 10), cls: 'f', area: true }], { w: ui.temp.clientWidth, h: 160, empty: 'No temperature yet' }));
    clear(ui.rates);
    add(ui.rates, rsChart(xs, [{ vals: P.map((p) => p[3]), cls: 'a' }, { vals: P.map((p) => p[4]), cls: 'e' }, { vals: P.map((p) => p[5]), cls: 'f' }], { w: ui.rates.clientWidth, min: 0, h: 160 }));
  }
  function rhColor(t, kind) {
    // noise: navy - blue - teal - yellow - red; busy: dark - violet - pink
    const stops = kind === 'noise' ? [[14, 26, 46], [36, 86, 160], [40, 170, 170], [230, 200, 60], [240, 80, 60]] : [[18, 22, 34], [90, 60, 170], [200, 90, 200], [255, 160, 200]];
    const f = t * (stops.length - 1), i = Math.min(stops.length - 2, Math.floor(f)), r = f - i;
    return stops[i].map((v, k) => Math.round(v + (stops[i + 1][k] - v) * r));
  }
  function radiohistCsv(ctx) {
    const P = (ctx.rh.st || {}).points || [];
    const head = ['time', 'temp_c', 'floor_dbm', 'ble_per_min', 'zigbee_per_min', 'ext_per_min'].concat([...Array(16)].map((_, k) => 'noise_' + (11 + k)), [...Array(16)].map((_, k) => 'busy_' + (11 + k)));
    const rows = P.map((p) => [new Date(p[0] * 1000).toISOString(), p[1] === null ? '' : p[1] / 10, p[2] === null ? '' : p[2], p[3], p[4], p[5]]
      .concat([...Array(16)].map((_, k) => { const v = parseInt(p[6].substr(2 * k, 2), 16); return v === 255 ? '' : v - 128; }),
        [...Array(16)].map((_, k) => { const v = parseInt(p[7].substr(2 * k, 2), 16); return v === 255 ? '' : v; })));
    const a = h('a', { href: URL.createObjectURL(new Blob([[head].concat(rows).map((r) => r.join(',')).join('\n')], { type: 'text/csv' })), download: 'radio-history-' + ctx.rh.range + '.csv' });
    document.body.appendChild(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 2000);
  }

  // -- the range test ----------------------------------------------------------------------------------------------------
  function rangetestPage(page, ctx) {
    ctx.rt = { rows: [], sig: '', st: null };
    const ui = ctx.rtUi = {};
    ui.why = h('div');
    ui.me = h('div.rt-me');
    ui.peer = h('input.mono', { type: 'text', maxlength: 8, placeholder: 'any', autocomplete: 'off', spellcheck: 'false' });
    ui.count = numIn(100, 1, 65000);
    ui.iv = numIn(200, 20, 10000);
    ui.go = h('button.primary', { onclick: (e) => rangetestStart(ctx, 'send', e.currentTarget) }, icon('play'), 'Run the test');
    ui.walk = h('button', { onclick: (e) => rangetestStart(ctx, 'walk', e.currentTarget) }, icon('target'), 'Walk test');
    ui.ans = h('button', { onclick: (e) => rangetestStart(ctx, 'answer', e.currentTarget) }, icon('radio'), 'Answer');
    ui.stop = h('button.danger', { hidden: true, onclick: (e) => withBusy(e.currentTarget, async () => { ctx.rt.st = await api('/m/rangetest/x/stop', {}); rangetestDraw(ctx, true); }) }, icon('x'), 'Stop');
    ui.state = h('div.rs-head-s');
    ui.gHere = h('div.rt-gauge');
    ui.gThere = h('div.rt-gauge');
    ui.tLoss = rsTile('Answered');
    ui.tHere = rsTile('Heard here');
    ui.tThere = rsTile('Heard there');
    ui.chart = h('div.rs-chart-wrap');
    ui.heard = h('div.rs-list');
    add(page, [ui.why,
      h('div.card.rs-hero', h('div.rs-head', h('div.ent-icon.on', icon('target')), h('div', { style: 'min-width:0;flex:1' }, h('div.rs-head-t', 'Range test'), ui.state), ui.me),
        h('div.rt-form', h('label.field', h('span', 'The other gateway'), ui.peer), h('label.field', h('span', 'Probes'), ui.count), h('label.field', h('span', 'Every (ms)'), ui.iv),
          h('div.row.rt-btns', ui.go, ui.walk, ui.ans, ui.stop)),
        h('div.rt-gauges', h('div', h('div.rs-l', 'They hear us'), ui.gThere), h('div', h('div.rs-l', 'We hear them'), ui.gHere)),
        h('div.rs-tiles.rt-tiles', ui.tLoss.el, ui.tThere.el, ui.tHere.el)),
      h('div.card', h('h2', icon('wave'), 'Probe by probe', h('span.right', rsLegend([['a', 'Heard there'], ['e', 'Heard here']]))), ui.chart),
      h('div.card', { style: 'margin-top:var(--gap)' }, h('h2', icon('radio'), 'Probes heard here', h('span.right.small.dim', 'while answering or listening')), ui.heard)]);
    rangetestRefresh(ctx, true);
  }
  async function rangetestStart(ctx, mode, btn) {
    const ui = ctx.rtUi;
    await withBusy(btn, async () => {
      ctx.rt.rows = [];
      ctx.rt.st = await api('/m/rangetest/x/start', { mode, peer: ui.peer.value.trim().toLowerCase(), count: Number(ui.count.value) || 100, interval_ms: mode === 'walk' ? 300 : Number(ui.iv.value) || 200 });
      rangetestDraw(ctx, true);
    });
  }
  async function rangetestRefresh(ctx, force) {
    const st = await api('/m/rangetest/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.rt.st = st;
    rangetestDraw(ctx, force);
  }
  function rtGauge(el, rssi, lqi) {
    clear(el);
    const p = rssi === undefined ? 0 : Math.max(0, Math.min(1, (rssi + 100) / 60));
    const tone = rssi === undefined ? 'plain' : rssi > -70 ? 'ok' : rssi > -85 ? 'warn' : 'crit';
    const r = 46, c = 2 * Math.PI * r * 0.75;
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('viewBox', '0 0 120 110');
    svg.setAttribute('class', 'rt-svg ' + tone);
    svg.innerHTML = '<circle cx="60" cy="60" r="' + r + '" class="tr" stroke-dasharray="' + c + ' 999" transform="rotate(135 60 60)"/>' +
      '<circle cx="60" cy="60" r="' + r + '" class="fg" stroke-dasharray="' + (c * p) + ' 999" transform="rotate(135 60 60)"/>';
    add(el, [svg, h('div.rt-val', rssi === undefined ? '—' : String(rssi), h('small', ' dBm')), h('div.rt-sub', lqi === undefined ? 'no answer yet' : 'LQI ' + lqi)]);
  }
  function rangetestDraw(ctx, force) {
    const st = ctx.rt.st, ui = ctx.rtUi;
    if (!st || !ui) return;
    clear(ui.why);
    add(ui.why, rsWhy(st.why));
    clear(ui.me);
    add(ui.me, [h('div.rs-l', 'This gateway'), h('div.mono.rt-id', st.me), h('div.rs-l', 'channel ' + st.channel)]);
    const busy = st.mode === 'send' || st.mode === 'walk';
    ui.stop.hidden = st.mode === 'idle' || (st.mode === 'answer' && st.answer_always);
    ui.go.disabled = ui.walk.disabled = busy || !!st.why;
    ui.ans.disabled = st.mode !== 'idle' || !!st.why;
    patch(ui.state, st.mode === 'walk' ? 'Walk test: carry this gateway around; the gauges follow the link live.' : st.mode === 'send' ? 'Sending ' + st.count + ' probes every ' + st.interval_ms + ' ms to ' + (st.peer || 'any gateway that answers') + '…'
      : st.mode === 'answer' ? 'Answering probes as ' + st.me + (st.answer_always ? ' (always: set in Settings)' : '') + '. Run the test on the other gateway with this id.'
      : 'One gateway answers, the other sends: type the answering one\'s id (on its page) and run the test.');
    for (const r of (st.rows || [])) if (!ctx.rt.rows.length || r[0] > ctx.rt.rows[ctx.rt.rows.length - 1][0]) ctx.rt.rows.push(r);
    if (ctx.rt.rows.length > 400) ctx.rt.rows = ctx.rt.rows.slice(-400);
    const ok = ctx.rt.rows.filter((r) => r.length > 1);
    const last = ok[ok.length - 1];
    rtGauge(ui.gThere, last ? last[1] : undefined, last ? last[2] : undefined);
    rtGauge(ui.gHere, last ? last[3] : undefined, last ? last[4] : undefined);
    const n = st.sent || 0, a = st.answered || 0;
    ui.tLoss.set(n ? Math.round(a * 100 / n) + ' %' : '—', n ? a + ' of ' + n + ' probes' : 'no run yet', n && a * 100 / n < 90 ? 'warn' : n ? 'ok' : '');
    ui.tThere.set(st.rssi_there !== undefined ? st.rssi_there + ' dBm' : '—', st.lqi_there !== undefined ? 'mean · LQI ' + st.lqi_there : 'what they heard');
    ui.tHere.set(st.rssi_here !== undefined ? st.rssi_here + ' dBm' : '—', st.lqi_here !== undefined ? 'mean · LQI ' + st.lqi_here : 'what we heard');
    const sig = JSON.stringify([ctx.rt.rows.length, last, st.heard]);
    if (!force && sig === ctx.rt.sig) return;
    ctx.rt.sig = sig;
    clear(ui.chart);
    const R = ctx.rt.rows;
    add(ui.chart, rsChart(R.map((r) => r[0] * 60), [{ vals: R.map((r) => r.length > 1 ? r[1] : null), cls: 'a' }, { vals: R.map((r) => r.length > 1 ? r[3] : null), cls: 'e' }],
      { w: ui.chart.clientWidth, min: -105, max: -20, h: 180, marks: R.filter((r) => r.length === 1).map((r) => [r[0] * 60 - 20, r[0] * 60 + 20, 'crit']), empty: 'Run the test: each probe and its answer show here, lost ones in red.' }));
    ui.chart.querySelectorAll('.rs-ch-lab').forEach((t) => { if (!/^-?\d+$/.test(t.textContent)) t.textContent = ''; });
    clear(ui.heard);
    if (!(st.heard || []).length) add(ui.heard, h('div.rs-empty', icon('radio'), 'No probe heard here yet.'));
    for (const p of st.heard || []) add(ui.heard, h('div.rs-row', h('span.rs-ic.on', icon('target')), h('div.rs-main', h('div.rs-t.mono', p.id), h('div.rs-m', p.probes + ' probes · ' + p.rssi_min + ' … ' + p.rssi_max + ' dBm · ' + rsAgoT(p.ago))),
      h('span.rs-x', bars(p.rssi), h('b', p.rssi + ' dBm'))));
  }

  // ---- (PROTOCOL.md 19) the Bluetooth remote: its state, pairing, the hosts, a pad to try it, the radio it shares ----
  // Built once (hidPage), patched in place by every poll (hidRefresh -> hidDraw): typing in the text field, a
  // selection, a held pad key go on. The host cards are built again only when the hosts themselves change.
  const HID_PAD = [['up', 'Up', '\u25b2'], ['left', 'Left', '\u25c0'], ['ok', 'OK', 'OK'], ['right', 'Right', '\u25b6'], ['down', 'Down', '\u25bc']];
  const HID_KEYS = [['back', 'Back'], ['home', 'Home'], ['menu', 'Menu'], ['volup', 'Vol +'], ['voldown', 'Vol −'], ['mute', 'Mute'],
    ['prev', 'Prev'], ['playpause', 'Play ‖'], ['next', 'Next'], ['chup', 'CH +'], ['chdown', 'CH −'], ['power', 'Power']];
  const HID_REPEAT = { up: 1, down: 1, left: 1, right: 1, volup: 1, voldown: 1, chup: 1, chdown: 1 };
  // ---- (1.12.0) the audio module: what plays and how loud, Bluetooth (scan, pair, forget) or the I2S wiring, the level --------
  // One status call (x/status) every second (every 300 ms while the input is measured): the cards are built once and
  // patched in place, the scan's list through the shared search box (qsAttach), as every list here.
  const AU_STATE = {
    idle: ['plain', 'Idle'], connecting: ['info', 'Connecting'], connected: ['ok', 'Connected'], playing: ['ok', 'Playing'],
    capturing: ['info', 'Capturing'], error: ['crit', 'Error'],
  };
  const AU_PRIO = ['Music', 'Notification', 'Alert', 'Siren'];
  const AU_PRIO_KIND = ['plain', 'info', 'warn', 'crit'];
  const auMs = (ms) => { const s = Math.max(0, Math.round((ms || 0) / 1000)); return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0'); };
  const auDb = (v) => (v === null || v === undefined ? '-' : fmtNum(v, 1) + ' dBFS');
  // a scan result's kind from its Class of Device (Bluetooth Assigned Numbers: major class 4 = audio/video)
  function auKind(f) {
    if (f.icon && AU_ICON_KIND[f.icon]) return AU_ICON_KIND[f.icon][1];   // (1.15.1) BlueZ's icon: the plainest word
    const major = (f.cod >> 8) & 0x1f, minor = (f.cod >> 2) & 0x3f;
    if (major === 4) return { 1: 'Headset', 2: 'Hands-free', 4: 'Microphone', 5: 'Loudspeaker', 6: 'Headphones', 7: 'Portable audio', 8: 'Car audio', 10: 'Hi-Fi audio', 12: 'Video camera', 15: 'TV / display' }[minor] || 'Audio device';
    if (f.kind_known === false) return f.random ? 'LE device, changing address' : 'Kind not known yet';
    if (!f.cod && f.audio) return 'Audio device';
    return { 1: 'Computer', 2: 'Phone', 3: 'Network', 5: 'Keyboard / mouse', 6: 'Imaging', 7: 'Wearable', 8: 'Toy', 9: 'Health' }[major] || 'Other';
  }
  // (audio 1.4.0) the Core2's choices (the firmware's "mode"): [mode, icon, name, what it does]
  const AU_MODES = [['builtin', 'speaker', 'Built-in speaker', 'plays here, records from its microphone'],
    ['bluetooth', 'bt', 'Bluetooth speaker', 'a paired speaker plays'],
    ['tv', 'headphones', 'Headphones (TV)', 'a TV sends its sound here'],
    ['off', 'power', 'Off', 'nothing plays or records']];
  const AU_QS = (rows) => ({ rows,
    text: (f) => [f.name, f.mac, auKind(f)].filter(Boolean).join(' '),
    fields: [
      { k: 'name', label: 'Name', ex: 'JBL Flip, Soundbar', get: (f) => f.name },
      { k: 'mac', label: 'Address', also: ['address'], ex: '00:00:5E:00:53:01', get: (f) => f.mac, suggest: false },
      { k: 'kind', label: 'Kind', also: ['type'], ex: 'Loudspeaker, Headphones', get: (f) => auKind(f) },
      { k: 'audio', label: 'Audio', ex: 'yes, no', get: (f) => (f.audio ? 'yes' : 'no') },
      { k: 'paired', label: 'Paired', ex: 'yes, no', get: (f) => (f.paired ? 'yes' : 'no') }] });
  function auBars(rssi) {
    const n = rssi >= -60 ? 4 : rssi >= -70 ? 3 : rssi >= -80 ? 2 : rssi > -127 ? 1 : 0;
    const el = h('span.au-bars.b' + n, { title: rssi > -127 ? rssi + ' dBm' : 'no signal reading', 'aria-label': rssi > -127 ? rssi + ' dBm' : 'no signal reading' });
    for (let i = 1; i <= 4; i++) el.appendChild(h('i' + (i <= n ? '.on' : '')));
    return el;
  }
  function audioPage(page, ctx) {
    ctx.au = { st: null, ui: null, found: [], foundKey: '', pairedKey: '', paired: [], volBusy: 0, fast: 0 };
    ctx.auTop = h('div.au-wrap');
    add(page, ctx.auTop);
    audioRefresh(ctx, true);
  }
  async function audioRefresh(ctx, force) {
    const st = await api('/m/audio/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.au.st = st;
    auDraw(ctx, force);
    // the paired devices: every 5 s on a Bluetooth board (a TV that paired by itself shows up)
    if ((st.caps.bt_classic || st.caps.bluez) && (force || !ctx.au.pairedAt || Date.now() - ctx.au.pairedAt > 5000)) {
      ctx.au.pairedAt = Date.now();
      api('/m/audio/x/bt_paired').then((d) => { ctx.au.paired = d.paired || []; auDrawPaired(ctx); auDrawFound(ctx); }).catch(() => {});
    }
    // the level and the scan move fast: a quicker look while they run
    const fast = !!(st.capturing || st.scanning || st.bt_busy || st.pairing);
    if (fast && !ctx.au.fast) {
      ctx.au.fast = setInterval(() => { if (ctx.token !== S.pageToken) { clearInterval(ctx.au.fast); ctx.au.fast = 0; return; } auQuick(ctx); }, 350);
    } else if (!fast && ctx.au.fast) { clearInterval(ctx.au.fast); ctx.au.fast = 0; }
  }
  async function auQuick(ctx) {
    const st = await api('/m/audio/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.au.st = st;
    auDraw(ctx, false);
    if (st.scanning || (ctx.au.ui && ctx.au.ui.scanWas)) auScanLoad(ctx);
  }
  async function auPost(ctx, call, body, btn, words) {
    await withBusy(btn, async () => {
      const r = await api('/m/audio/x/' + call, body || {});
      if (words) toast(words, 'ok');
      await audioRefresh(ctx, true);
      return r;
    });
  }
  async function auScanLoad(ctx) {
    const d = await api('/m/audio/x/bt_scan').catch(() => null);
    if (!d || ctx.token !== S.pageToken) return;
    ctx.au.found = d.found || [];
    ctx.au.scan = { phase: d.phase, elapsed_ms: d.elapsed_ms, inquiry_ms: d.inquiry_ms, names_left: d.names_left };
    const ui = ctx.au.ui;
    if (ui) {
      if (ui.scanWas && !d.running) { ui.scanWas = false; toast(ctx.au.found.length + ' device' + (ctx.au.found.length === 1 ? '' : 's') + ' found', 'ok'); }
      ui.scanRunning = !!d.running;
      auDrawFound(ctx);
    }
  }
  // the hero: the state, the role, the peer
  function auHeroCard(ctx, ui) {
    const st = ctx.au.st, bt = !!st.caps.bt_classic;
    ui.ring = h('div.au-ring');
    ui.title = h('div.au-hero-t');
    ui.sub = h('div.au-hero-s');
    ui.badge = h('span.badge.plain');
    ui.roles = h('div.tabs.seg.au-roles' + (st.mode ? '.au-modes' : ''), { role: 'group', 'aria-label': st.mode ? 'Where the sound goes' : 'Role' });
    const roles = bt ? [['speaker', 'speaker', 'Speaker', 'plays to a Bluetooth speaker'], ['headphones', 'headphones', 'Headphones', 'a TV sends its sound here'], ['off', 'power', 'Off', 'Bluetooth idle']]
      : st.caps.bluez   // (Pi) a Bluetooth speaker and/or the Pirate Audio HAT, a Bluetooth headset's microphone
        ? [['speaker', 'speaker', 'Speaker', 'Bluetooth or the HAT'], ['headphones', 'mic', 'Microphone', 'a headset\'s, records'], ['both', 'wave2', 'Both', 'speaker and microphone'], ['off', 'power', 'Off', 'nothing runs']]
        : [['speaker', 'speaker', 'Speaker', 'the amplifier'], ['headphones', 'mic', 'Microphone', 'records, measures'], ['both', 'wave2', 'Both', 'amplifier and microphone'], ['off', 'power', 'Off', 'nothing runs']];
    ui.roleBtns = {};
    // (audio 1.4.0) the M5Stack Core2: one choice for where the sound goes and where recordings come from (mode: the
    // role, output and record_from settings together) - the only way Bluetooth gets wanted there
    if (st.mode) {
      ui.modeRow = true;
      for (const [k, ic, name, sub] of AU_MODES) {
        const b = h('button', { type: 'button', 'data-mode': k, onclick: async () => {
          if (b.classList.contains('on')) return;
          const cur = ctx.au.st;
          if ((cur.playing || cur.capturing) && !await confirmSheet('Switch to ' + name + '?', 'What plays or records now stops.', 'Switch', 'primary')) return;
          await withBusy(b, async () => {
            await api('/m/audio/settings', { mode: k });
            toast(name, 'ok');
            await audioRefresh(ctx, true);
          });
        } }, h('span.seg-main', icon(ic), ' ', name), h('span.seg-sub', sub));
        ui.roleBtns[k] = b;
        ui.roles.appendChild(b);
      }
    }
    for (const [k, ic, name, sub] of st.mode ? [] : roles) {
      const b = h('button', { type: 'button', 'data-role': k, onclick: async () => {
        if (b.classList.contains('on')) return;
        if (bt && ctx.au.st.state === 'playing' && !await confirmSheet('Change the role?', 'What plays now stops: the gateway leaves its speaker or its TV and starts again as ' + name.toLowerCase() + '.', 'Change', 'primary')) return;
        await withBusy(b, async () => { await api('/m/audio/settings', { role: k }); toast('Role: ' + name, 'ok'); await audioRefresh(ctx, true); });
      } }, h('span.seg-main', icon(ic), ' ', name), h('span.seg-sub', sub));
      ui.roleBtns[k] = b;
      ui.roles.appendChild(b);
    }
    ui.err = h('div', { hidden: true });
    ui.btRestart = h('div', { hidden: true });   // (audio 1.4.0) Bluetooth wanted, its memory given back at the start
    ui.kv = liveKv([['peer', bt ? 'Connected to' : 'Output'], ['target', 'Paired speaker'], ['visible', 'Visible to TVs as'], ['input', 'Input'], ['heap', 'Free internal RAM']]);
    return h('div.card.au-hero', h('div.au-hero-head', ui.ring, h('div', { style: 'min-width:0;flex:1' }, ui.title, ui.sub), ui.badge), ui.roles, ui.btRestart, ui.err, ui.kv.el);
  }
  // the volume, Stop, the test sound
  function auVolumeCard(ctx, ui) {
    ui.vol = h('input', { type: 'range', min: 0, max: 100, step: 1, 'aria-label': 'Volume' });
    ui.volV = h('b.au-vol-v');
    ui.volNote = h('div.help');
    let timer = 0;
    const send = () => {
      clearTimeout(timer);
      timer = setTimeout(async () => {
        ctx.au.volBusy = Date.now();
        try { await api('/m/audio/x/volume', { volume: Number(ui.vol.value) }); } catch (e) { fail(e); }
        ctx.au.volBusy = Date.now();
      }, 180);
    };
    ui.vol.addEventListener('input', () => { setText(ui.volV, ui.vol.value + ' %'); ctx.au.volBusy = Date.now(); send(); });
    ui.test = h('button', { type: 'button', onclick: (e) => auPost(ctx, 'test', {}, e.currentTarget, 'Test sound') }, icon('play'), 'Test sound');
    ui.stop = h('button.danger', { type: 'button', onclick: (e) => auPost(ctx, 'stop', {}, e.currentTarget, 'Stopped') }, icon('stop'), 'Stop all');
    return h('div.card.au-volume', h('h2', icon('speaker'), 'Volume', h('span.right', ui.volV)),
      h('div.slider.au-slider', icon('minus'), ui.vol, icon('plus')), ui.volNote,
      foot(h('div.left', ui.stop), ui.test));
  }
  // what plays, what waits, what was paused for an alert
  function auNowCard(ctx, ui) {
    ui.nowT = h('div.au-now-t');
    ui.nowS = h('div.au-now-s');
    ui.prog = h('div.au-prog', h('i'));
    ui.progT = h('div.au-prog-t', h('span'), h('span'));
    ui.queue = h('div.list.au-queue');
    ui.ducked = h('div.help', { hidden: true });
    ui.stopOne = h('button', { type: 'button', hidden: true, onclick: (e) => { const p = ctx.au.st.playing; if (p) auPost(ctx, 'stop', { id: p.id }, e.currentTarget, 'Skipped'); } }, icon('x'), 'Skip');
    return h('div.card.au-now', h('h2', icon('play'), 'Now playing', h('span.right', ui.stopOne)), ui.nowT, ui.nowS, ui.prog, ui.progT,
      ui.ducked, h('div.sub-h.au-q-h', 'Waiting'), ui.queue);
  }
  // the input: its level, a test without ZIGMon
  function auInputCard(ctx, ui, bt) {
    ui.meter = h('div.au-meter', h('i.au-meter-fill'), h('i.au-meter-peak'), h('div.au-meter-scale', ['-60', '-40', '-20', '-10', '0'].map((t) => h('span', t))));
    ui.levelV = h('b.au-level-v', '-');
    ui.inNote = h('div.help');
    ui.mon = h('button.primary', { type: 'button', onclick: (e) => auPost(ctx, 'monitor', { seconds: 15 }, e.currentTarget, 'Listening for 15 s') }, icon(bt ? 'headphones' : 'mic'), 'Test the input');
    ui.monStop = h('button', { type: 'button', hidden: true, onclick: (e) => auPost(ctx, 'capture_stop', {}, e.currentTarget, 'Stopped') }, icon('stop'), 'Stop');
    // (audio 1.4.0) the Core2: 5 s from the built-in microphone, then played back to the output
    ui.loop = ctx.au.st.caps.mic_test ? h('button', { type: 'button', 'data-act': 'mic-test', onclick: (e) => auPost(ctx, 'mic_test', { seconds: 5 }, e.currentTarget, 'Recording 5 s: speak now') }, icon('mic'), 'Record 5 s and play it back') : null;
    ui.capKv = liveKv([['rec', 'Recording for ZIGMon'], ['left', 'Time left'], ['sent', 'Sent'], ['lost', 'Lost (the network was slow)']]);
    ui.inH = h('span', bt ? 'Sound from the TV' : 'Microphone');
    ui.inIc = h('span.au-in-ic', icon(bt ? 'headphones' : 'mic'));
    return h('div.card.au-input', h('h2', ui.inIc, ui.inH, h('span.right', ui.levelV)),
      ui.meter, ui.inNote, ui.capKv.el, foot(h('div.left', ui.monStop), ui.loop, ui.mon));
  }
  // ---- (audio 1.3.0) the M5Stack Core2's microSD card: its state, the sounds and recordings on it (the shared search
  // box), play / rename / download / delete, an upload from here, a recording onto it, where ZIGMon's recordings go,
  // and Format (FAT32 - the word FORMAT typed). The list is asked again only when the card's "rev" changed.
  const AU_SD_QS = (rows) => ({ rows,
    text: (f) => [f.name, f.dir, f.kind].join(' '),
    fields: [
      { k: 'name', label: 'Name', ex: 'doorbell.wav, rec-2026', get: (f) => f.name },
      { k: 'folder', label: 'Folder', also: ['dir'], ex: 'sounds, rec', get: (f) => f.dir },
      { k: 'kind', label: 'Kind', also: ['type'], ex: 'wav, mp3', get: (f) => f.kind },
      { k: 'length', label: 'Length', also: ['len'], ex: '0:05, 1:30', get: (f) => auSdLen(f.ms), suggest: false },
      { k: 'date', label: 'Date', ex: '2026-12-30', get: (f) => auSdDate(f.mtime), suggest: false }] });
  function auSdLen(ms) { if (!ms) return ''; const t = Math.round(ms / 1000); return Math.floor(t / 60) + ':' + String(t % 60).padStart(2, '0'); }
  function auSdDate(t) {
    if (!t || t < 1600000000) return '';
    const d = new Date(t * 1000), p = (n) => String(n).padStart(2, '0');
    return d.getFullYear() + '-' + p(d.getMonth() + 1) + '-' + p(d.getDate()) + ' ' + p(d.getHours()) + ':' + p(d.getMinutes());
  }
  function auSdCard(ctx, ui) {
    ctx.au.sd = { files: [], rev: -1, card: null, recTo: 'zigmon' };
    ui.sdBadge = h('span.badge.plain', '...');
    ui.sdKv = liveKv([['type', 'Card'], ['fs', 'File system'], ['size', 'Size'], ['free', 'Free'], ['why', 'Why not']]);
    ui.sdNote = h('div.help', 'This gateway reads FAT32 only (exFAT is not supported: an SDXC card over 32 GB comes exFAT - Format it on the System page). The card is used while the audio module runs; it also keeps the deck and the screens from ZIGMon, so they show at once after a restart.');
    ui.sdRecTo = h('div.tabs.seg.au-roles.au-sd-to', { role: 'group', 'aria-label': 'Recordings to' });
    ui.sdRecBtns = {};
    for (const [k, name, sub] of [['zigmon', 'ZIGMon', 'uploaded, as before'], ['sd', 'microSD', 'WAV in /rec'], ['both', 'Both', 'ZIGMon and the card']]) {
      const b = h('button', { type: 'button', 'data-recto': k, onclick: async () => {
        if (b.classList.contains('on')) return;
        await withBusy(b, async () => { await api('/m/audio/settings', { record_to: k }); toast('Recordings to: ' + name, 'ok'); ctx.au.sd.rev = -1; await audioRefresh(ctx, true); });
      } }, h('span.seg-main', name), h('span.seg-sub', sub));
      ui.sdRecBtns[k] = b;
      ui.sdRecTo.appendChild(b);
    }
    ui.sdSecs = h('input', { type: 'number', min: 1, max: 3600, value: 30, 'aria-label': 'Seconds to record', style: 'width:6em' });
    ui.sdRec = h('button', { type: 'button', 'data-act': 'sd-record', onclick: (e) => auPost(ctx, 'sd_record', { seconds: Number(ui.sdSecs.value) || 30 }, e.currentTarget, 'Recording onto the card') }, icon('mic'), 'Record to the card');
    ui.sdUpInp = h('input', { type: 'file', accept: '.wav,.wave,.mp3,audio/wav,audio/mpeg', hidden: true, multiple: true });
    ui.sdUpInp.addEventListener('change', () => { const fs = [...ui.sdUpInp.files]; ui.sdUpInp.value = ''; auSdUpload(ctx, fs); });
    ui.sdUp = h('button', { type: 'button', 'data-act': 'sd-upload', onclick: () => ui.sdUpInp.click() }, icon('upload'), 'Upload sounds');
    ui.sdProg = h('div.au-prog.au-sd-prog', { hidden: true }, h('i'));
    ui.sdProgT = h('div.dim.small', { hidden: true });
    // (sdcard 1.1.0) every file, the partitions and Format are on the System page now: this card keeps the sounds
    ui.sdFiles = h('button', { type: 'button', 'data-act': 'sd-system', title: 'Every folder on the card, its partitions and Format (System)', onclick: () => { S.sdGo = '/rec'; location.hash = '#/system'; } }, icon('folder'), 'All files and Format…');
    const box = h('input', { type: 'search', placeholder: 'Filter: name, folder, kind', 'aria-label': 'Filter the files on the card', autocomplete: 'off', spellcheck: 'false' });
    ui.sdQ = box;
    ui.sdQs = AU_SD_QS(() => ctx.au.sd.files);
    ui.sdMatch = () => qsCompile(box.value, ui.sdQs);   // the rows the box asks for (null: all)
    box.addEventListener('input', () => auSdDrawList(ctx));
    ui.sdCount = h('span.au-sec-n');
    ui.sdList = h('div.list.au-sd-files');
    return h('div.card.au-sd', { 'data-card': 'microsd' }, h('h2', icon('disk'), 'microSD card', h('span.right', ui.sdBadge)),
      ui.sdKv.el, ui.sdNote,
      h('div.au-sec', icon('mic'), h('span', 'ZIGMon\'s recordings to')), ui.sdRecTo,
      h('div.au-sec', icon('disk'), h('span', 'Sounds and recordings'), ui.sdCount),
      h('div.ws-bar.au-bar', h('label.ws-search', icon('search'), qsAttach(box, ui.sdQs))), ui.sdList, ui.sdProg, ui.sdProgT,
      foot(h('div.left', ui.sdFiles), h('span.au-sd-rec', ui.sdSecs, h('span.dim.small', ' s '), ui.sdRec), ui.sdUp, ui.sdUpInp));
  }
  // the status' "sd": the badge, the facts, the switch; the file list fetched again when the card's rev moved
  function auSdState(ctx, force) {
    const ui = ctx.au.ui, st = ctx.au.st, c = st.sd || {};
    if (!ui || !ui.sdBadge) return;
    const fmt = c.busy === 'formatting';
    ui.sdBadge.className = 'badge ' + (fmt ? 'warn' : c.mounted ? 'ok' : c.present ? 'warn' : 'plain');
    setText(ui.sdBadge, fmt ? 'formatting…' : c.mounted ? 'mounted' : c.present ? 'not usable' : 'no card');
    ui.sdKv.set('type', c.mounted ? c.type || '' : '');
    ui.sdKv.set('fs', c.mounted ? c.fs || '' : '');
    ui.sdKv.set('size', c.mounted && c.total ? bytes(c.total) : '');
    ui.sdKv.set('free', c.mounted && c.total ? bytes(c.free) + ' (' + Math.round(100 * c.free / c.total) + ' %)' : '');
    ui.sdKv.set('why', !c.mounted ? (fmt ? 'formatting the card (FAT32): wait' : c.why || '') : '');
    const to = c.record_to || 'zigmon';
    for (const k in ui.sdRecBtns) ui.sdRecBtns[k].classList.toggle('on', k === to);
    ui.sdRec.disabled = !c.mounted || !!st.capturing;
    ui.sdUp.disabled = !c.mounted || !!ctx.au.sdUploading;
    if (fmt && !ctx.au.sdFmtWait) {   // the format runs on the card's task: asked again until it ended
      ctx.au.sdFmtWait = setInterval(() => { if (ctx.token !== S.pageToken) { clearInterval(ctx.au.sdFmtWait); return; } audioRefresh(ctx, false); }, 1500);
    } else if (!fmt && ctx.au.sdFmtWait) {
      clearInterval(ctx.au.sdFmtWait);
      ctx.au.sdFmtWait = 0;
      toast(c.format_error ? 'Format failed: ' + c.format_error : 'The card is formatted (FAT32)', c.format_error ? 'crit' : 'ok');
    }
    const rev = c.mounted ? c.rev : 0;
    if (force || rev !== ctx.au.sd.rev) {
      ctx.au.sd.rev = rev;
      if (!c.mounted) { ctx.au.sd.files = []; auSdDrawList(ctx); return; }
      api('/m/audio/x/sd').then((d) => { if (ctx.token !== S.pageToken) return; ctx.au.sd.files = d.files || []; auSdDrawList(ctx); }).catch(() => {});
    }
  }
  function auSdDrawList(ctx) {
    const ui = ctx.au.ui, files = ctx.au.sd.files;
    if (!ui || !ui.sdList) return;
    const m = ui.sdMatch();
    const shown = (m ? files.filter(m) : files.slice()).sort((a, b) => (a.dir === b.dir ? 0 : a.dir === 'sounds' ? -1 : 1) || (b.mtime || 0) - (a.mtime || 0) || a.name.localeCompare(b.name));
    setText(ui.sdCount, files.length ? (shown.length === files.length ? String(files.length) : shown.length + ' / ' + files.length) : '');
    clear(ui.sdList);
    if (!shown.length) {
      add(ui.sdList, h('div.empty.au-empty', h('div.dim', files.length ? 'Nothing matches the filter.' : (ctx.au.st.sd || {}).mounted ? 'No sounds on the card yet: upload WAV or MP3 files, or record one.' : 'No card mounted.')));
      return;
    }
    const playing = (ctx.au.st.playing || {}).id || '';
    for (const f of shown) {
      const play = h('button.small' + (f.dir === 'sounds' ? '.primary' : ''), { type: 'button', 'data-act': 'sd-play', title: 'Play it on this gateway (its output: ' + ((ctx.au.st.output === 'bluetooth') ? 'the Bluetooth speaker' : 'the built-in speaker') + ')',
        onclick: (e) => auPost(ctx, 'sd_play', { path: f.path }, e.currentTarget, 'Playing ' + f.name) }, icon('play'), 'Play');
      const ren = h('button.small', { type: 'button', 'data-act': 'sd-rename', title: 'Rename', onclick: () => auSdRename(ctx, f) }, icon('edit'));
      const dl = h('button.small', { type: 'button', 'data-act': 'sd-download', title: 'Download', onclick: (e) => withBusy(e.currentTarget, async () => { await api('/m/audio/x/sd_pick', { path: f.path }); await download({ what: 'sdfile' }); }) }, icon('download'));
      const del = h('button.small.danger', { type: 'button', 'data-act': 'sd-delete', title: 'Delete', onclick: async (e) => {
        const b = e.currentTarget;
        if (!await confirmSheet('Delete ' + f.name + '?', 'It is removed from the card for good.', 'Delete', 'danger')) return;
        await auPost(ctx, 'sd_delete', { path: f.path }, b, f.name + ' deleted');
        ctx.au.sd.rev = -1;
      } }, icon('trash'));
      ui.sdList.appendChild(h('div.item.au-dev.au-sd-file' + (playing.startsWith('sd-') && (ctx.au.st.playing || {}).title === f.name ? '.on' : ''), { 'data-path': f.path },
        h('div.ent-icon' + (f.dir === 'rec' ? '' : '.on'), icon(f.dir === 'rec' ? 'mic' : 'speaker')),
        h('div.au-dev-txt', h('div.au-dev-n', f.name), h('div.s', [f.dir === 'rec' ? 'recording' : 'sound', f.kind.toUpperCase(), auSdLen(f.ms), bytes(f.size), auSdDate(f.mtime)].filter(Boolean).map((x) => h('span', x)))),
        h('div.au-pc-act.au-sd-act', play, ren, dl, del)));
    }
  }
  async function auSdRename(ctx, f) {
    openSheet((p, close) => {
      const inp = h('input', { type: 'text', value: f.name, maxlength: 63, 'data-key': 'sd_name', autocomplete: 'off', spellcheck: 'false' });
      const go = h('button.primary', { type: 'button', onclick: () => withBusy(go, async () => {
        const v = inp.value.trim();
        if (!v || v === f.name) { close(); return; }
        await api('/m/audio/x/sd_rename', { path: f.path, name: v });
        toast('Renamed to ' + v, 'ok');
        close();
        ctx.au.sd.rev = -1;
        await audioRefresh(ctx, true);
      }) }, 'Rename');
      add(p, [h('h2', 'Rename ' + f.name), h('label.field', h('span', 'New name'), inp,
        h('div.help', 'Letters, digits, space and - _ . ( ) +, up to 63 characters; it keeps its ending (.' + f.kind + ').')),
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go)]);
    });
  }
  // Sounds from this computer onto the card: in pieces of 4 KB (each a call within the 8 KB body), one file at a time
  async function auSdUpload(ctx, files) {
    const ui = ctx.au.ui;
    for (const file of files) {
      if (!/\.(wav|wave|mp3)$/i.test(file.name)) { toast(file.name + ': WAV or MP3 only', 'crit'); continue; }
      const name = file.name.replace(/[^A-Za-z0-9 ._()+-]/g, '_').replace(/\.\.+/g, '.').replace(/^[ .]+/, '').slice(-63);
      const buf = new Uint8Array(await file.arrayBuffer());
      let replace = false;
      if (ctx.au.sd.files.some((f) => f.dir === 'sounds' && f.name === name)) {
        if (!await confirmSheet('Replace ' + name + '?', 'A sound of that name is on the card already.', 'Replace', 'danger')) continue;
        replace = true;
      }
      ctx.au.sdUploading = true;
      showEl(ui.sdProg, true);
      showEl(ui.sdProgT, true);
      try {
        const piece = 4096;
        for (let o = 0; o < buf.length || o === 0; o += piece) {
          const part = buf.subarray(o, Math.min(buf.length, o + piece));
          let bin = '';
          for (let i = 0; i < part.length; i++) bin += String.fromCharCode(part[i]);
          const body = { name, offset: o, total: buf.length, data: btoa(bin) };
          if (o === 0 && replace) body.replace = true;
          const r = await api('/m/audio/x/sd_upload', body);
          ui.sdProg.firstChild.style.width = Math.round(100 * Math.min(buf.length, o + piece) / buf.length) + '%';
          setText(ui.sdProgT, 'Uploading ' + name + ': ' + bytes(Math.min(buf.length, o + piece)) + ' of ' + bytes(buf.length));
          if (r.done) { toast(name + ' is on the card' + (r.warning ? ' (it will not play: ' + r.warning + ')' : ''), r.warning ? 'warn' : 'ok'); break; }
          if (ctx.token !== S.pageToken) { api('/m/audio/x/sd_upload_abort', {}).catch(() => {}); return; }
        }
      } catch (e) {
        api('/m/audio/x/sd_upload_abort', {}).catch(() => {});
        fail(e);
      } finally {
        ctx.au.sdUploading = false;
        showEl(ui.sdProg, false);
        showEl(ui.sdProgT, false);
      }
    }
    ctx.au.sd.rev = -1;
    await audioRefresh(ctx, true);
  }
  // Bluetooth (1.15.1): the paired devices on top - every one, on or off, as cards with their state and Connect now /
  // Disconnect / Use / Forget - then what a scan hears nearby (the shared search box, audio devices first, a changing
  // LE address hidden under "audio only"), a bar while the scan runs
  const AU_ICON_KIND = { 'audio-card': ['speaker', 'Speaker'], 'audio-headphones': ['headphones', 'Headphones'], 'audio-headset': ['headphones', 'Headset'],
    phone: ['phone', 'Phone'], computer: ['laptop', 'Computer'], 'video-display': ['tv', 'TV / display'], 'input-keyboard': ['keyboard', 'Keyboard'],
    'input-mouse': ['mouse', 'Mouse'], 'input-gaming': ['remote', 'Game controller'], 'multimedia-player': ['play', 'Media player'], 'camera-video': ['monitor', 'Camera'] };
  function auKindIcon(f) {
    if (f.icon && AU_ICON_KIND[f.icon]) return AU_ICON_KIND[f.icon][0];
    const major = (f.cod >> 8) & 0x1f, minor = (f.cod >> 2) & 0x3f;
    if (major === 4) return minor === 15 ? 'tv' : minor === 1 || minor === 2 || minor === 6 ? 'headphones' : minor === 4 ? 'mic' : 'speaker';
    if (f.audio) return 'speaker';
    return { 1: 'laptop', 2: 'phone', 5: 'keyboard', 7: 'watch' }[major] || 'bt';
  }
  const auName = (f) => f.name || (f.vendor ? f.vendor + ' device' : f.random ? 'Unnamed LE device' : 'Unnamed device');   // (1.15.2) its maker when it gives no name
  const auSame = (a, b) => !!a && !!b && String(a).toUpperCase() === String(b).toUpperCase();   // aa:.. and AA:.. alike
  function auBtCard(ctx, ui) {
    ui.scan = h('button.primary.small', { type: 'button', onclick: async (e) => {
      const b = e.currentTarget;
      await withBusy(b, async () => { await api('/m/audio/x/bt_scan', {}); ui.scanWas = true; ui.scanRunning = true; ui.scanStart = Date.now(); ctx.au.found = []; auDrawFound(ctx); await audioRefresh(ctx, true); });
    } }, icon('search'), 'Scan');
    const piBt = S.session && S.session.board === 'rpi-zero2w';
    ui.scanSecs = piBt ? 12 : 10.24;
    ui.scanNote = h('div.help.au-scan-note', 'Put the speaker in pairing mode (usually: hold its Bluetooth button until it blinks), then Scan. The scan takes ' + (piBt ? 'about 12 s' : '10 s') + '.' +
      (piBt ? ' On the Raspberry Pi Zero its Wi-Fi pauses for a few seconds while it looks for classic speakers (one chip does both): the page catches up by itself.' : ''));
    ui.scanBar = h('div.au-scanbar', { hidden: true, role: 'progressbar', 'aria-label': 'Scanning' }, h('i'));
    // (Pi) pairing by the speaker's address (on its box or in a phone's Bluetooth list): no scan needed
    const macIn = piBt ? h('input.au-mac', { placeholder: 'AA:BB:CC:DD:EE:FF', maxlength: 17, autocapitalize: 'characters', spellcheck: 'false', 'aria-label': 'Speaker address' }) : null;
    const macGo = piBt ? h('button.small', { type: 'button', onclick: (e) => {
      const m = macIn.value.trim().toUpperCase().replace(/-/g, ':');
      if (!/^([0-9A-F]{2}:){5}[0-9A-F]{2}$/.test(m)) { toast('An address like AA:BB:CC:DD:EE:FF', 'crit'); return; }
      auPost(ctx, 'bt_pair', { mac: m }, e.currentTarget, 'Pairing with ' + m + ': keep the speaker in pairing mode');
    } }, icon('link'), 'Pair by address') : null;
    const box = h('input', { type: 'search', placeholder: 'Filter: name, address, kind', 'aria-label': 'Filter the devices found', autocomplete: 'off', spellcheck: 'false' });
    ui.q = box;
    ui.qs = AU_QS(() => ctx.au.found);
    box.addEventListener('input', () => auDrawFound(ctx, true));
    ui.audioOnly = h('input.toggle', { type: 'checkbox', checked: true, 'aria-label': 'Audio devices only' });
    ui.audioOnly.addEventListener('change', () => auDrawFound(ctx, true));
    ui.foundCount = h('span.au-sec-n');
    ui.pairedCount = h('span.au-sec-n');
    ui.list = h('div.list.au-found');
    ui.paired = h('div.au-pgrid');
    ui.foundHidden = h('div.dim.small.au-hidden-n', { hidden: true });
    // (audio 1.4.0) Bluetooth not running (not wanted, or waiting for a restart): said here instead of a failing Scan
    ui.btOff = h('div.au-empty.au-bt-off', { hidden: true });
    ui.btOn = h('div', h('div.au-sec', icon('link'), h('span', 'Paired'), ui.pairedCount), ui.paired,
      h('div.au-sec', icon('search'), h('span', 'Nearby'), ui.foundCount), ui.scanNote, ui.scanBar, ui.scanPhase = h('div.dim.small.au-scan-phase', { hidden: true }),
      h('div.ws-bar.au-bar', h('label.ws-search', icon('search'), qsAttach(box, ui.qs)), h('label.learn-filter', ui.audioOnly, h('span', 'Audio devices only'))),
      ui.list, ui.foundHidden, macIn ? h('div.au-bymac', h('span.dim.small', 'Know its address?'), macIn, macGo) : null);
    return h('div.card.au-bt', h('h2', icon('bt'), 'Bluetooth devices', h('span.right', ui.scan)), ui.btOff, ui.btOn);
  }
  // (audio 1.4.0) the bar follows the gateway's scan (phase, elapsed_ms, inquiry_ms; an older one: the page's clock):
  // the inquiry fills it to 90 %, the names read afterwards run it as a moving stripe, "done" ends it
  function auScanBar(ctx) {
    const ui = ctx.au.ui, sc = ctx.au.scan || {};
    if (!ui || !ui.scanBar) return;
    const on = !!ui.scanRunning;
    showEl(ui.scanBar, on);
    if (!on) { ui.scanStart = 0; if (ui.scanPhase) showEl(ui.scanPhase, false); ui.scanBar.classList.remove('names'); return; }
    if (!ui.scanStart) ui.scanStart = Date.now();
    const names = sc.phase === 'names';
    ui.scanBar.classList.toggle('names', names);
    const el = typeof sc.elapsed_ms === 'number' && sc.phase ? sc.elapsed_ms : Date.now() - ui.scanStart;
    const len = sc.inquiry_ms || ui.scanSecs * 1000;
    const pct = names ? 100 : Math.min(90, el / len * 90);
    ui.scanBar.firstChild.style.width = pct.toFixed(1) + '%';
    if (ui.scanPhase) {
      showEl(ui.scanPhase, true);
      setText(ui.scanPhase, names ? 'Reading names...' + (sc.names_left ? ' (' + sc.names_left + ' left)' : '')
        : 'Looking for devices... ' + Math.max(0, Math.ceil((len - el) / 1000)) + ' s');
    }
  }
  function auDrawFound(ctx, force) {
    const ui = ctx.au.ui, st = ctx.au.st;
    if (!ui || !ui.list) return;
    auScanBar(ctx);
    const box = ui.q, m = qsCompile(box.value, ui.qs);
    const pairedMacs = new Set((ctx.au.paired || []).map((d) => String(d.mac).toUpperCase()));
    // the paired ones are in their cards above; under "audio only": audio devices and the not-yet-known kinds of a
    // fixed address (a classic speaker whose class has not come yet) - never a changing LE address
    const near = ctx.au.found.filter((f) => !pairedMacs.has(String(f.mac).toUpperCase()));
    let shown = near.filter((f) => !ui.audioOnly.checked || f.audio || (f.kind_known === false && !f.random));
    if (m) shown = shown.filter(m);
    shown.sort((a, b) => (b.audio - a.audio) || ((b.name ? 1 : 0) - (a.name ? 1 : 0)) || (b.rssi - a.rssi) || a.mac.localeCompare(b.mac));
    const key = JSON.stringify([shown, st && st.bt_target, ui.scanRunning, st && st.bt_error, st && st.pairing, [...pairedMacs]]);
    patch(ui.foundCount, near.length ? (shown.length === near.length ? String(near.length) : shown.length + ' of ' + near.length) : '');
    // (audio 1.4.0) what "Audio devices only" hides: counted, not lost
    const hid = ui.audioOnly.checked ? near.filter((f) => !(f.audio || (f.kind_known === false && !f.random))).length : 0;
    if (ui.foundHidden) {
      showEl(ui.foundHidden, hid > 0 && shown.length > 0);
      setText(ui.foundHidden, hid + ' other device' + (hid === 1 ? '' : 's') + ' hidden (phones, computers, "other"): switch "Audio devices only" off to see ' + (hid === 1 ? 'it' : 'them') + '.');
    }
    if (!force && key === ctx.au.foundKey) return;
    if (!force && isBusy(ui.list)) return;
    ctx.au.foundKey = key;
    clear(ui.list);
    if (!shown.length) {
      // (Pi) why a scan finds nothing (the radio blocked, BlueZ refusing the gateway's user, the adapter off): said, not hidden
      if (st && st.bt_error && !ui.scanRunning) ui.list.appendChild(banner('crit', 'alert', h('b', 'Bluetooth: '), st.bt_error));
      else ui.list.appendChild(h('div.au-empty', icon(ui.scanRunning ? 'refresh' : 'search'),
        h('div', h('b', ui.scanRunning ? 'Listening...' : near.length ? 'Nothing matches' : 'Nothing found yet'),
          h('div.dim.small', ui.scanRunning ? 'Devices show up here as they answer.' : near.length ? (ui.audioOnly.checked ? 'Only audio devices are shown: switch "Audio devices only" off to see all ' + near.length + '.' : 'Change the filter.') : 'Put the speaker in pairing mode, then Scan.'))));
      return;
    }
    for (const f of shown) {
      const pairing = st && st.pairing && auSame(st.bt_target, f.mac);
      const pair = h('button.small' + (f.audio ? '.primary' : ''), { type: 'button', disabled: !!(st && st.pairing), onclick: (e) => auPost(ctx, 'bt_pair', { mac: f.mac }, e.currentTarget, 'Pairing with ' + auName(f) + ': confirm on the speaker if it asks') },
        icon(pairing ? 'refresh' : 'link'), pairing ? 'Pairing...' : 'Pair');
      ui.list.appendChild(h('div.item.au-dev' + (f.audio ? '.audio' : '') + (f.name ? '' : '.noname'), h('div.ent-icon' + (f.audio ? '.on' : ''), icon(auKindIcon(f))),
        h('div.au-dev-txt', h('div.au-dev-n', auName(f)), h('div.s', h('span', auKind(f)), h('span.au-mac-t', f.mac))),
        auBars(f.rssi), pair));
    }
  }
  function auDrawPaired(ctx) {
    const ui = ctx.au.ui, st = ctx.au.st;
    if (!ui || !ui.paired) return;
    const list = (ctx.au.paired || []).slice().sort((a, b) => (b.target - a.target) || (b.connected - a.connected) || auName(a).localeCompare(auName(b)));
    const busy = st && st.bt_busy, berr = st && st.bt_busy_error;
    const key = JSON.stringify([list, st && st.bt_target, st && st.peer, busy, berr, st && st.role, st && st.pairing]);
    patch(ui.pairedCount, list.length ? String(list.length) : '');
    if (key === ctx.au.pairedKey || isBusy(ui.paired)) return;
    ctx.au.pairedKey = key;
    clear(ui.paired);
    if (!list.length) {
      ui.paired.appendChild(h('div.au-empty', icon('speaker'), h('div', h('b', 'No device paired yet'),
        h('div.dim.small', 'Scan below with the speaker in pairing mode, then Pair. It stays here afterwards, also while it is off.'))));
      return;
    }
    const canUse = st && (st.role === 'speaker' || st.role === 'both');
    for (const d of list) {
      const conn = !!d.connected;
      const mine = busy && auSame(busy.mac, d.mac);
      const pairingIt = st && st.pairing && auSame(st.bt_target, d.mac);
      const state = mine ? (busy.what === 'disconnect' ? ['info', 'Disconnecting...'] : ['info', 'Connecting...']) : pairingIt ? ['info', 'Pairing...']
        : d.state === 'connecting' ? ['info', 'Connecting...'] : conn ? ['ok', 'Connected'] : d.state === 'lost' ? ['warn', 'Pairing lost'] : ['plain', 'Not connected'];
      const name = auName(d);
      const anyBusy = !!busy || !!(st && st.pairing);
      const connectB = conn ? h('button.small', { type: 'button', disabled: anyBusy, onclick: (e) => auBtAct(ctx, 'bt_disconnect', d, e.currentTarget, 'Disconnecting ' + name) }, icon('x'), 'Disconnect')
        : h('button.small.primary', { type: 'button', disabled: anyBusy, onclick: (e) => auBtAct(ctx, 'bt_connect', d, e.currentTarget, d.state === 'lost' ? 'Pairing ' + name + ' again: put it in pairing mode' : 'Connecting to ' + name) },
          icon(mine ? 'refresh' : 'link'), d.state === 'lost' ? 'Pair again' : 'Connect now');
      const useB = d.target || !canUse ? null : h('button.small', { type: 'button', disabled: anyBusy, title: 'Play the gateway\'s sounds on it', onclick: (e) => auPost(ctx, 'bt_pair', { mac: d.mac }, e.currentTarget, 'Playing to ' + name) }, icon('speaker'), 'Use');
      const forget = h('button.small.danger.au-forget', { type: 'button', title: 'Forget', 'aria-label': 'Forget ' + name, disabled: anyBusy, onclick: async (e) => {
        const b = e.currentTarget;
        if (!await confirmSheet('Forget ' + name + '?', 'The gateway deletes its pairing. To use it again, put it in pairing mode and pair it again' + (st && st.caps && st.caps.bt_classic ? ' (on a TV: remove "' + (st.bt_name || 'the gateway') + '" from its Bluetooth list too)' : '') + '.', 'Forget', 'danger')) return;
        await auPost(ctx, 'bt_forget', { mac: d.mac }, b, 'Forgotten');
        const p = await api('/m/audio/x/bt_paired').catch(() => null);
        if (p) { ctx.au.paired = p.paired || []; auDrawPaired(ctx); auDrawFound(ctx, true); }
      } }, icon('trash'));
      const meta = [d.target ? badge('Plays here', 'info') : null,
        typeof d.battery === 'number' ? h('span.au-batt', { title: 'Battery ' + d.battery + ' %' }, h('i', h('b', { style: 'width:' + Math.max(4, d.battery) + '%' })), d.battery + ' %') : null,
        d.in_range ? auBars(d.rssi) : null,
        d.state === 'lost' ? h('span.dim.small', 'Bluetooth no longer holds its pairing: put it in pairing mode and Pair again, or Forget it.') : null].filter(Boolean);
      const err = berr && auSame(berr.mac, d.mac) && !mine ? h('div.au-pc-err', icon('alert'), berr.error) : null;
      ui.paired.appendChild(h('div.au-pc' + (conn ? '.conn' : '') + (d.target ? '.target' : '') + (d.state === 'lost' ? '.lost' : '') + (mine || pairingIt ? '.busy' : ''),
        h('div.au-pc-top', h('div.au-pc-ic', icon(auKindIcon(d))),
          h('div.au-pc-txt', h('div.au-pc-n', name), h('div.s', auKind(d)), h('div.s.au-mac-t', d.mac)),
          h('span.au-pill.' + state[0], mine || pairingIt ? h('i.spin') : h('i.dot'), state[1])),
        meta.length ? h('div.au-pc-meta', meta) : null, err,
        h('div.au-pc-act', connectB, useB, h('span.grow'), forget)));
    }
  }
  // Connect now / Disconnect: runs on the gateway in the background, the status says when it ends
  async function auBtAct(ctx, call, d, btn, words) {
    await withBusy(btn, async () => {
      await api('/m/audio/x/' + call, { mac: d.mac });
      toast(words, 'info');
      ctx.au.btWatch = Date.now();
      await audioRefresh(ctx, true);
    });
  }
  // I2S: the wiring, from the settings
  function auWiringCard(ctx, ui) {
    ui.wire = h('div.au-wire');
    return h('div.card.au-wiring', h('h2', icon('chip'), 'Wiring', h('span.right.dim.small', 'pins in the settings below')), ui.wire,
      h('div.help', 'MAX98357A: VIN to 5 V (louder) or 3.3 V, GND, a 4-8 ohm speaker on its + and -. INMP441: VDD to 3.3 V, GND, its L/R pin to GND (the left channel). Keep the I2S wires short (under 20 cm).'));
  }
  function auDrawWiring(ctx) {
    const ui = ctx.au.ui, s = ctx.au.st.pins || {};
    const rows = [['Amplifier (MAX98357A)', [['BCLK', s.i2s_bclk], ['LRC', s.i2s_lrclk], ['DIN', s.i2s_dout], ['SD', s.amp_sd]]],
      ['Microphone (INMP441)', [['SCK', s.mic_sck], ['WS', s.mic_ws], ['SD', s.mic_sd], ['L/R', 'GND']]]];
    const key = JSON.stringify(rows);
    if (key === ui.wireKey) return;
    ui.wireKey = key;
    clear(ui.wire);
    for (const [title, pins] of rows) {
      ui.wire.appendChild(h('div.au-wire-g', h('div.au-wire-t', title),
        h('div.au-wire-pins', pins.map(([n, v]) => h('div.au-pin' + (v === -1 || v === undefined ? '.none' : ''), h('span', n), h('b', v === -1 || v === undefined ? 'none' : typeof v === 'number' ? 'GPIO ' + v : v))))));
    }
  }
  function auDraw(ctx, force) {
    const st = ctx.au.st;
    if (!st || !ctx.auTop) return;
    const bt = !!st.caps.bt_classic;
    // (Pi) the Linux build: the roles of an I2S board, a Bluetooth speaker paired through BlueZ, the DAC, or both
    const lx = !!st.caps.bluez, toBt = lx && st.output !== 'dac';
    if (!ctx.au.ui) {
      const ui = ctx.au.ui = {};
      clear(ctx.auTop);
      add(ctx.auTop, [h('div.grid.g2.au-top', auHeroCard(ctx, ui), auVolumeCard(ctx, ui)),
        h('div.grid.g2.au-mid', auNowCard(ctx, ui), auInputCard(ctx, ui, bt)),
        st.caps.sd ? auSdCard(ctx, ui) : null,
        bt || lx ? auBtCard(ctx, ui) : auWiringCard(ctx, ui)]);
      if (bt || lx) auScanLoad(ctx);
    }
    const ui = ctx.au.ui;
    if (st.caps.sd) auSdState(ctx, force);   // (audio 1.3.0) the microSD card: its files again when they changed
    const [kind, word] = AU_STATE[st.state] || ['plain', st.state];
    ui.badge.className = 'badge ' + kind;
    setText(ui.badge, word);
    ui.ring.className = 'au-ring ' + st.state;
    clear(ui.ring);
    ui.ring.appendChild(icon(st.role === 'headphones' ? (bt ? 'headphones' : 'mic') : st.role === 'off' ? 'power' : 'speaker'));
    for (const k in ui.roleBtns) ui.roleBtns[k].classList.toggle('on', k === (ui.modeRow ? st.mode : st.role));
    // (audio 1.4.0) Bluetooth chosen, but its memory went to the gateway at the start: a restart brings it
    clear(ui.btRestart);
    if (st.bt_restart) {
      const rb = h('button.primary', { type: 'button', 'data-act': 'bt-restart', onclick: async () => {
        if (!await confirmSheet('Restart the gateway?', 'Bluetooth starts with it (about 15 seconds). What plays now stops.', 'Restart', 'primary')) return;
        await withBusy(rb, async () => { await api('/system/reboot', {}); awaitReboot('The gateway restarts: Bluetooth starts with it.', 'Audio', location.hash || '#/m/audio'); });
      } }, icon('power'), 'Restart');
      add(ui.btRestart, banner('warn', 'power', h('b', 'Bluetooth needs a restart. '),
        'Its memory was given to the gateway when it started, because nothing wanted Bluetooth then. Restart the gateway to use Bluetooth.', h('div', rb)));
    }
    showEl(ui.btRestart, !!st.bt_restart);
    const peer = st.peer;
    let title, sub;
    if (st.bt_restart) { title = 'Bluetooth needs a restart'; sub = 'Restart the gateway (below) to start Bluetooth.'; }
    else if (st.state === 'error') { title = 'Something is wrong'; sub = st.last_error || 'See the log on the System page.'; }
    else if (st.mode === 'bluetooth' && st.bt_running === false) { title = 'Bluetooth is starting'; sub = 'The Bluetooth speaker plays once Bluetooth runs.'; }
    // (1.16.0) a Core2 playing to its built-in speaker: not "No speaker paired"
    else if (st.output === 'builtin' && st.role !== 'off' && st.role !== 'headphones') {
      title = 'The built-in speaker';
      sub = st.playing ? 'Playing' : 'Ready: Test sound plays here' + (st.record_from === 'builtin' ? '; recordings from the built-in microphone' : '');
    }
    else if (bt && st.role === 'speaker') {
      title = peer && peer.connected ? (peer.name || peer.mac) : st.bt_target ? (st.bt_target_name || st.bt_target) : 'No speaker paired';
      sub = peer && peer.connected ? (st.playing ? 'Playing' : 'Connected, ready') + (st.abs_volume ? ' · the speaker\'s own volume' : ' · volume by the gateway') :
        st.bt_target ? (st.state === 'connecting' ? 'Connecting...' : 'Not connected: is it on and in range? The gateway tries again by itself.') : 'Scan below, then Pair.';
    } else if (bt && st.role === 'headphones') {
      title = peer && peer.connected ? (peer.name || peer.mac) + ' sends its sound' : 'Waiting for a TV';
      sub = peer && peer.connected ? 'Its sound can be recorded and listened to live from ZIGMon.' : 'On the TV or the phone, open the Bluetooth settings and pick "' + (st.bt_name || ctx.d.settings.bt_name || 'the gateway\'s name + Audio') + '".';
    } else if (st.role === 'off') { title = 'Audio is idle'; sub = 'Pick a role above.'; }
    else if (lx) {
      const to = st.output === 'dac' ? 'The headphone DAC' : st.output === 'both' ? 'The DAC and ' : '';
      title = toBt ? to + (peer && peer.connected ? (peer.name || peer.mac) : st.bt_target ? (st.bt_target_name || st.bt_target) : 'no speaker paired') : to;
      sub = st.pairing ? 'Pairing... confirm on the speaker if it asks.' : st.playing ? 'Playing' : st.capturing ? 'Recording' :
        toBt && !st.bt_target ? 'Scan below, then Pair.' : toBt && !(peer && peer.connected) ? 'Not connected now: it connects when a sound plays.' : 'Ready';
    } else {
      title = st.caps.i2s_out && st.caps.i2s_in ? 'Amplifier and microphone' : st.caps.i2s_out ? 'Amplifier' : st.caps.i2s_in ? 'Microphone' : 'Nothing wired yet';
      sub = st.caps.i2s_out || st.caps.i2s_in ? (st.playing ? 'Playing' : st.capturing ? 'Recording' : 'Ready') : 'Set the I2S pins in the settings below (the wiring card shows them).';
    }
    patch(ui.title, title);
    patch(ui.sub, sub);
    clear(ui.err);
    // (audio 1.4.0) the restart banner says it already; the whole reason, wrapped (au-err-t)
    const showErr = !!st.last_error && st.state !== 'error' && !st.bt_restart;
    if (showErr) add(ui.err, banner('warn', 'alert', h('div.au-err-t', h('b', 'Last problem: '), st.last_error, st.last_error_at ? ' (' + ago(st.last_error_at) + ')' : '')));
    showEl(ui.err, showErr);
    ui.kv.set('peer', bt || lx ? (peer && peer.connected ? (peer.name ? peer.name + ' · ' : '') + peer.mac : st.caps.bluez && st.output !== 'bluetooth' ? 'the HAT\'s headphone output (DAC)' : '') : st.caps.i2s_out ? 'I2S amplifier' : '');
    ui.kv.set('target', bt && st.role === 'speaker' && st.bt_target ? (st.bt_target_name ? st.bt_target_name + ' · ' : '') + st.bt_target : '');
    ui.kv.set('visible', bt && st.role === 'headphones' ? (st.bt_name || ctx.d.settings.bt_name || '') : '');
    ui.kv.set('input', st.caps.bluez ? (st.record_from === 'device' ? 'the sound card\'s input (if it has one; the Pirate Audio HAT has none)' : 'a Bluetooth headset\'s microphone (HFP/HSP), when one is connected')
      : !bt ? (st.caps.i2s_in ? 'I2S microphone, 16 kHz' : '') : st.role === 'headphones' ? 'A2DP, 16 kHz mono to ZIGMon' : '');
    ui.kv.set('heap', st.heap_internal ? Math.round(st.heap_internal / 1024) + ' KB' : '');
    // the volume (not while the slider is being moved)
    if (Date.now() - (ctx.au.volBusy || 0) > 1500 && document.activeElement !== ui.vol) ui.vol.value = st.volume;
    setText(ui.volV, (document.activeElement === ui.vol ? ui.vol.value : st.volume) + ' %');
    setText(ui.volNote, (st.max_volume < 100 ? 'At most ' + st.max_volume + ' % (Highest volume, below). ' : '') +
      (bt ? (st.abs_volume ? 'The speaker takes the volume itself (AVRCP): its buttons move this slider too.' : 'The gateway scales the sound: set the speaker itself loud enough.') : 'The gateway scales the sound before the amplifier.') +
      (st.ducking ? ' Music pauses while an alert plays.' : ''));
    const canPlay = st.role === 'speaker' || st.role === 'both';
    // (audio 1.4.0) the Core2's built-in speaker needs no paired speaker (the button was dim there)
    const c2 = !!st.mode, toBuiltin = c2 && st.output === 'builtin';
    ui.test.disabled = !canPlay || (toBuiltin ? false : c2 ? (!st.bt_target || !st.bt_running) : bt ? !st.bt_target : lx ? (st.output === 'bluetooth' && !st.bt_target) : !st.caps.i2s_out);
    ui.test.title = ui.test.disabled ? (c2 ? (!canPlay ? 'Choose Built-in speaker or Bluetooth speaker above' : !st.bt_running ? 'Bluetooth is not running yet' : 'Pair a speaker first (below)') : lx ? 'Pair a speaker, or choose the HAT\'s output (Sounds to)' : bt ? 'Pair a speaker first (role Speaker)' : 'Set the amplifier\'s pins first') : 'Three short beeps' + (toBuiltin ? ' on the built-in speaker' : '');
    ui.stop.disabled = !st.playing && !(st.queue || []).length && !st.capturing;
    // what plays
    const p = st.playing;
    patch(ui.nowT, p ? (p.title || p.id) : 'Nothing plays');
    clear(ui.nowS);
    if (p) add(ui.nowS, [badge(AU_PRIO[p.priority] || 'Priority ' + p.priority, AU_PRIO_KIND[p.priority] || 'plain'),
      p.loop === -1 ? badge('Loops until stopped', 'plain') : p.loop > 1 ? badge('Play ' + (p.played + 1) + ' of ' + p.loop, 'plain') : null]);
    else add(ui.nowS, h('span.dim', canPlay ? 'ZIGMon plays its sounds here; Test sound tries it.' : 'This role does not play.'));
    showEl(ui.stopOne, !!p);
    const pct = p && p.len_ms ? Math.min(100, (p.pos_ms % Math.max(1, p.len_ms)) / p.len_ms * 100) : 0;
    ui.prog.firstChild.style.width = (p ? (p.len_ms ? pct : 100) : 0) + '%';
    ui.prog.classList.toggle('live', !!(p && !p.len_ms));
    patch(ui.progT.firstChild, p ? auMs(p.len_ms ? p.pos_ms % Math.max(1, p.len_ms) : p.pos_ms) : '');
    patch(ui.progT.lastChild, p && p.len_ms ? auMs(p.len_ms) : '');
    const d = st.ducked;
    showEl(ui.ducked, !!d);
    if (d) setText(ui.ducked, 'Paused for this: ' + (d.title || d.id) + ' (goes on afterwards)');
    const q = st.queue || [];
    const qk = JSON.stringify(q);
    if (qk !== ui.qKey) {
      ui.qKey = qk;
      clear(ui.queue);
      if (!q.length) ui.queue.appendChild(h('div.item', h('span.dim', 'Nothing waits.')));
      q.forEach((x, i) => ui.queue.appendChild(h('div.item.au-q', h('b.au-q-n', String(i + 1)), h('div.au-dev-txt', h('div.au-dev-n', x.title || x.id), h('div.s.mono', x.id)),
        badge(AU_PRIO[x.priority] || String(x.priority), AU_PRIO_KIND[x.priority] || 'plain'),
        h('button', { type: 'button', title: 'Remove', 'aria-label': 'Remove ' + (x.title || x.id), onclick: (e) => auPost(ctx, 'stop', { id: x.id }, e.currentTarget, 'Removed') }, icon('x')))));
    }
    // the input's level: a bar from -60 to 0 dBFS
    const lv = st.level_db, c = st.capturing;
    const lvPct = lv === null || lv === undefined ? 0 : Math.max(0, Math.min(100, (lv + 60) / 60 * 100));
    ui.meter.firstChild.style.width = lvPct + '%';
    ui.meter.classList.toggle('hot', lv !== null && lv !== undefined && lv > -6);
    if (lv !== null && lv !== undefined) { ui.peak = Math.max(ui.peak === undefined ? -96 : ui.peak - 1.5, lv); } else ui.peak = undefined;
    ui.meter.children[1].style.left = (ui.peak === undefined ? 0 : Math.max(0, Math.min(100, (ui.peak + 60) / 60 * 100))) + '%';
    ui.meter.children[1].hidden = ui.peak === undefined;
    setText(ui.levelV, auDb(lv));
    // (audio 1.4.0) the Core2's built-in microphone records in any mode but off (and the TV's sound in Headphones)
    const micIn = c2 && st.record_from === 'builtin' && st.mode !== 'off';
    const canIn = c2 ? st.mode !== 'off' : st.role === 'headphones' || st.role === 'both';
    ui.mon.disabled = !canIn || (c2 ? (!micIn && !st.bt_running) : bt ? false : !st.caps.i2s_in) || !!(c && c.upload);
    ui.mon.title = !canIn ? (c2 ? 'Choose a mode above first' : bt ? 'Set the role to Headphones first' : 'Set the role to Microphone or Both first') : '';
    if (c2) {   // (audio 1.4.0) the Core2: its built-in microphone, or the TV's sound in Headphones (TV)
      const k = micIn ? 'mic' : 'tv';
      if (ui.inKey !== k) {
        ui.inKey = k;
        clear(ui.mon); add(ui.mon, [icon(micIn ? 'mic' : 'headphones'), micIn ? 'Test the microphone' : 'Test the input']);
        setText(ui.inH, micIn ? 'Built-in microphone' : 'Sound from the TV');
        clear(ui.inIc); add(ui.inIc, icon(micIn ? 'mic' : 'headphones'));
      }
    }
    showEl(ui.monStop, !!c);
    showEl(ui.mon, !c);
    if (ui.loop) {
      showEl(ui.loop, !c && !st.mic_test);
      ui.loop.disabled = !micIn || !canPlay || (st.output !== 'builtin' && !st.bt_running);
      ui.loop.title = ui.loop.disabled ? 'With the built-in microphone and a speaker to play to (Built-in speaker or Bluetooth speaker above)' : 'Records 5 s, then plays it back';
    }
    const mt = st.mic_test;
    setText(ui.inNote, mt === 'recording' || (c && c.id === 'mictest') ? 'Recording 5 s from the built-in microphone: speak now. It plays back right after.'
      : mt === 'playback' || (st.playing && st.playing.id === 'mictest') ? 'Playing the recording back' + (st.output === 'builtin' ? ' on the built-in speaker.' : '.')
      : !canIn ? (c2 ? 'Choose a mode above: the built-in microphone records in all of them but Off.' : bt ? 'In the Headphones role a TV sends its sound here: ZIGMon records it or plays it live.' : 'In the Microphone or Both role the microphone records for ZIGMon and measures the noise (audio.level).')
      : c ? (c.upload ? (c.live ? 'Live listening on ZIGMon.' : 'Recording for ZIGMon.') : 'Testing: make a sound.') + ' Stops by itself after ' + c.seconds + ' s.'
        : micIn ? 'Test the microphone shows its level live (the built-in speaker is quiet while it records); Record 5 s plays it back.'
          : bt ? (peer && peer.connected ? 'The bar follows the TV\'s sound.' : 'Pair a TV first: the level shows once it sends sound.') : 'The bar shows the noise around the microphone (every 5 s also as audio.level for ZIGMon).');
    ui.capKv.set('rec', c && c.upload ? c.id + (c.live ? ' (live)' : '') : '');
    ui.capKv.set('left', c ? auMs(Math.max(0, c.seconds * 1000 - c.elapsed_ms)) : '');
    ui.capKv.set('sent', c && c.upload ? Math.round(c.sent / 1024) + ' KB in ' + c.chunks + ' pieces' : '');
    ui.capKv.set('lost', c && c.dropped ? Math.round(c.dropped / 16) + ' ms' : '');
    if (bt || lx) {
      // (audio 1.4.0) Bluetooth not running: a clear empty state, no Scan that fails with "Bluetooth is not running"
      const btDown = bt && st.bt_running === false;
      showEl(ui.btOn, !btDown);
      showEl(ui.btOff, btDown);
      if (btDown) {
        const why = st.bt_restart ? ['Bluetooth needs a restart', 'Restart the gateway with the button above: Bluetooth starts with it.']
          : st.bt_wanted ? ['Bluetooth is starting', 'It starts once the network runs (or see Last problem above).']
            : c2 ? ['Bluetooth is off', 'Choose Bluetooth speaker or Headphones (TV) above to use it.'] : ['Bluetooth is off', 'Choose a role above to use it.'];
        const k = why.join('|');
        if (ui.btOffKey !== k) { ui.btOffKey = k; clear(ui.btOff); add(ui.btOff, [icon('bt'), h('div', h('b', why[0]), h('div.dim.small', why[1]))]); }
      }
      ui.scan.hidden = btDown;
      ui.scan.disabled = !!st.scanning || (bt && st.role === 'headphones');
      ui.scan.title = st.role === 'headphones' ? 'In the Headphones role the TV pairs with the gateway: no scan needed' : '';
      const sk = st.scanning ? 1 : 0;
      if (ui.scanKey !== sk) {
        ui.scanKey = sk;
        clear(ui.scan);
        add(ui.scan, st.scanning ? [h('i.spin'), 'Scanning...'] : [icon('search'), 'Scan']);
      }
      if (st.scanning) { ui.scanWas = true; ui.scanRunning = true; }
      // a Connect now / Disconnect just ended: the paired list read again
      if (ctx.au.btWas && !st.bt_busy && !st.pairing) {
        api('/m/audio/x/bt_paired').then((d) => { ctx.au.paired = d.paired || []; auDrawPaired(ctx); auDrawFound(ctx, true); }).catch(() => {});
      }
      ctx.au.btWas = !!(st.bt_busy || st.pairing);
      auDrawFound(ctx, force);
      auDrawPaired(ctx);
    } else {
      auDrawWiring(ctx);
    }
  }
  function hidPage(page, ctx) {
    ctx.hid = { st: null, ui: null, hostsKey: '' };
    ctx.hidTop = h('div');
    ctx.cards = h('div.grid.g3');
    add(page, [ctx.hidTop, section('Paired hosts', h('span.dim.small', { id: 'hid-count' })), ctx.cards]);
    hidRefresh(ctx, true);
  }
  async function hidRefresh(ctx, force) {
    const st = await api('/m/blehid/x/status').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.hid.st = st;
    hidDraw(ctx, force);
  }
  async function hidPost(ctx, call, body, btn, words) {
    await withBusy(btn, async () => {
      const st = await api('/m/blehid/x/' + call, body || {});
      if (words) toast(words, 'ok');
      if (st && st.hosts) { ctx.hid.st = st; hidDraw(ctx, true); } else await hidRefresh(ctx, true);
    });
  }
  function hidStatusWords(st) {
    const host = (st.hosts || []).find((x) => x.connected);
    if (!st.on) return ['plain', 'Off', 'Switch it on above.'];
    if (st.server_error) return ['crit', 'Failed', 'The GATT server did not start: ' + st.server_error + '.'];
    if (!st.server) return ['info', 'Starting', 'The GATT server starts with the next free moment of the BLE task.'];
    if (st.pairing_left) return ['info', 'Pairing · ' + st.pairing_left + ' s', 'Visible as “' + st.name + '”: pick it in the TV’s or computer’s Bluetooth settings now.'];
    if (host) return ['ok', 'Connected', host.name + ' holds the link' + (host.last_key ? ' · last key: ' + host.last_key : '') + '.'];
    if ((st.hosts || []).length) return ['warn', 'Waiting', 'Advertising for the paired hosts: one reconnects when it is on and in range.'];
    return ['plain', 'Not paired', 'Pair it with a TV, a streamer or a computer: Pair a new device, then pick “' + st.name + '” on it.'];
  }
  function hidStatusCard(ctx, ui) {
    ui.badge = h('span.badge.plain');
    ui.note = h('div.efr-note');
    ui.pairHelp = h('div', { hidden: true });
    add(ui.pairHelp, banner('info', 'bt', h('b', 'On the TV: '), 'Samsung: Settings → Connection → External Device Manager → Input Device Manager → ',
      'Bluetooth Device List. Android TV / Google TV: Settings → Remotes & Accessories → Pair. Fire TV: Settings → Controllers & Bluetooth ',
      'Devices → Other Bluetooth Devices. Apple TV: Settings → Remotes and Devices → Bluetooth (as a keyboard). Windows / macOS: Bluetooth → Add device.'));
    ui.kv = liveKv([['name', 'Advertised as'], ['adv', 'Advertising'], ['hosts', 'Hosts'], ['link', 'Link timing asked'], ['scan', 'BLE scan beside it']]);
    ui.pair = h('button.primary', { onclick: (e) => hidPost(ctx, 'pair', {}, e.currentTarget, 'Pairing: pick it on the TV now') }, icon('bt'), 'Pair a new device');
    ui.stop = h('button', { hidden: true, onclick: (e) => hidPost(ctx, 'pair_stop', {}, e.currentTarget, 'Not pairing') }, icon('x'), 'Stop pairing');
    ui.disc = h('button', { onclick: (e) => hidPost(ctx, 'disconnect', {}, e.currentTarget, 'Disconnected') }, icon('power'), 'Disconnect');
    return h('div.card.hid-status', h('h2', icon('remote'), 'Bluetooth remote', h('span.right', ui.badge)), ui.note, ui.pairHelp, ui.kv.el,
      foot(h('div.left', ui.disc), h('div.row', ui.stop, ui.pair)));
  }
  function hidTryCard(ctx, ui) {
    const send = (key, btn, mode) => api('/m/blehid/x/key', mode ? { key, mode } : { key }).catch((e) => { if (btn) fail(e); });
    const keyBtn = (k, label, text, cls) => {
      const b = h('button.hid-k' + (cls ? '.' + cls : ''), { type: 'button', title: label, 'aria-label': label, 'data-k': k }, text);
      let rep = null;
      const stopRep = () => { if (rep) { clearInterval(rep); rep = null; } };
      b.addEventListener('pointerdown', (e) => {
        if (b.disabled) return;
        e.preventDefault();
        send(k, b);
        stopRep();
        if (HID_REPEAT[k]) rep = setInterval(() => send(k, null), 180);   // held: again and again, as a remote does
      });
      b.addEventListener('pointerup', stopRep);
      b.addEventListener('pointerleave', stopRep);
      b.addEventListener('pointercancel', stopRep);
      ui.keys.push(b);
      return b;
    };
    ui.keys = [];
    const pad = h('div.hid-pad', HID_PAD.map(([k, label, text]) => keyBtn(k, label, text, 'p-' + k)));
    const row = h('div.hid-keys', HID_KEYS.map(([k, label]) => keyBtn(k, label, label, k === 'power' ? 'warn' : '')));
    ui.text = h('input', { type: 'text', maxlength: 200, placeholder: 'Text to type (a search field on the TV)', autocomplete: 'off', spellcheck: 'false', 'aria-label': 'Text to type' });
    ui.type = h('button', { type: 'button' }, icon('keyboard'), 'Type');
    ui.type.addEventListener('click', () => withBusy(ui.type, async () => {
      if (!ui.text.value) throw new Error('Type something first');
      await api('/m/blehid/x/text', { text: ui.text.value });
      toast('Typing ' + ui.text.value.length + ' characters', 'ok');
      ui.text.value = '';
    }));
    ui.tryNote = h('div.help');
    return h('div.card.hid-try', h('h2', icon('keyboard'), 'Try it', h('span.right.dim.small', 'on the connected host')), ui.tryNote,
      h('div.hid-remote', pad, row), h('div.row.hid-text', ui.text, ui.type),
      h('div.help', 'Held, the arrows, the volume and the channels repeat. Text is typed on a US keyboard layout: ASCII letters, digits and punctuation.'));
  }
  function hidHostCard(ctx, x) {
    const ui = { id: x.id };
    ui.badge = h('span.badge.plain');
    ui.kv = liveKv([['addr', 'Address'], ['paired', 'Paired'], ['seen', 'Last connected'], ['key', 'Last key']]);
    ui.conn = h('button.primary', { onclick: (e) => hidPost(ctx, 'select', { host: x.id }, e.currentTarget, 'Switching to ' + x.name + ': waiting for it') }, icon('link'), 'Connect');
    const ren = h('button', { title: 'Rename', 'aria-label': 'Rename', onclick: () => hidRename(ctx, x) }, icon('edit'));
    const del = h('button.danger', { title: 'Forget', 'aria-label': 'Forget', onclick: async (e) => {
      const b = e.currentTarget;
      if (!await confirmSheet('Forget ' + x.name + '?', 'The gateway deletes its bond: it cannot connect any more. Remove "' + (ctx.hid.st.name || 'ZIGMon Remote') +
        '" from its Bluetooth list too, then it can be paired again.', 'Forget', 'danger')) return;
      hidPost(ctx, 'forget', { host: x.id }, b, x.name + ' forgotten');
    } }, icon('trash'));
    ui.name = h('div.ent-name', x.name);
    ui.icon = h('div.ent-icon', icon(/tv|samsung|lg|bravia|android|fire|shield|apple/i.test(x.name) ? 'tv' : /pc|mac|laptop|book|windows|desktop/i.test(x.name) ? 'laptop' : 'remote'));
    ui.el = h('div.card.ent.hid-host', h('div.ent-head', ui.icon, h('div', { style: 'min-width:0' }, ui.name, h('div.ent-sub', 'blehid.' + x.id)), h('div.spacer'), ui.badge),
      ui.kv.el, foot(h('div.left', ren, del), ui.conn));
    return ui;
  }
  function hidRename(ctx, x) {
    openSheet((p, close) => {
      const inp = h('input', { value: x.name, maxlength: 31, autocomplete: 'off' });
      const ok = h('button.primary', { onclick: () => withBusy(ok, async () => {
        const st = await api('/m/blehid/x/rename', { host: x.id, name: inp.value });
        close();
        toast('Renamed', 'ok');
        ctx.hid.st = st;
        hidDraw(ctx, true);
      }) }, 'Rename');
      add(p, [h('h2', 'Rename ' + x.name), h('p.lead', 'The name ZIGMon and this page show (the host calls the remote by its own name).'),
        h('div.field', h('span.lbl', 'Name'), inp), h('div.actions', h('button', { onclick: close }, 'Cancel'), ok)]);
    });
  }
  function hidDraw(ctx, force) {
    const st = ctx.hid.st;
    if (!st || !ctx.hidTop) return;
    if (!ctx.hid.ui) {
      const ui = ctx.hid.ui = { hosts: {} };
      clear(ctx.hidTop);
      add(ctx.hidTop, h('div.grid.g2', hidStatusCard(ctx, ui), hidTryCard(ctx, ui)));
    }
    const ui = ctx.hid.ui, hosts = st.hosts || [], conn = hosts.find((x) => x.connected);
    const [kind, word, note] = hidStatusWords(st);
    ui.badge.className = 'badge ' + kind;
    setText(ui.badge, word);
    setText(ui.note, note);
    showEl(ui.pairHelp, !!st.pairing_left);
    showEl(ui.stop, !!st.pairing_left);
    showEl(ui.pair, !st.pairing_left);
    ui.pair.disabled = !st.server || hosts.length >= (st.most || 3);
    ui.pair.title = hosts.length >= (st.most || 3) ? (st.most || 3) + ' hosts are paired: forget one first' : '';
    ui.disc.disabled = !conn;
    const l = st.link || {}, sc = st.scan || {};
    ui.kv.set('name', st.name);
    ui.kv.set('adv', ({ pairing: 'pairing (discoverable)', reconnecting: 'for the paired hosts (not discoverable)', connected: 'no - a host is connected', off: 'no' })[st.advertising] || st.advertising);
    ui.kv.set('hosts', hosts.length + ' of ' + (st.most || 3) + (st.switching ? ' · switching (' + st.switching + ' s)' : ''));
    ui.kv.set('link', l.profile ? cap(l.profile) + ': ' + fmtNum(l.min_ms, 1) + '–' + fmtNum(l.max_ms, 1) + ' ms, latency ' + l.latency : '');
    ui.kv.set('scan', sc.listening ? sc.window_ms + ' of ' + sc.interval_ms + ' ms (' + sc.pct + ' %' + (sc.why === 'hid link' ? ', less while a host is connected' : '') + ')' : 'not scanning');
    for (const b of ui.keys) b.disabled = !conn;
    ui.type.disabled = !conn || st.typing;
    setText(ui.tryNote, conn ? 'Keys go to ' + conn.name + '.' : 'Nothing is connected: the keys wait for a host.');
    // the hosts: built again when they change, patched otherwise
    const key = hosts.map((x) => x.id + '\u0000' + x.name).join('\u0001');
    const cnt = $('#hid-count');
    if (cnt) patch(cnt, hosts.length + ' of ' + (st.most || 3));
    if (force || key !== ctx.hid.hostsKey) {
      ctx.hid.hostsKey = key;
      ui.hosts = {};
      clear(ctx.cards);
      if (!hosts.length) {
        ctx.cards.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('bt'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No host paired yet'),
          h('div', 'Up to ' + (st.most || 3) + ' TVs, streamers or computers; one holds the link at a time.')));
      }
      for (const x of hosts) { const c = hidHostCard(ctx, x); ui.hosts[x.id] = c; ctx.cards.appendChild(c.el); }
    }
    for (const x of hosts) {
      const c = ui.hosts[x.id];
      if (!c) continue;
      c.badge.className = 'badge ' + (x.connected ? 'ok' : conn ? 'plain' : st.advertising === 'reconnecting' ? 'warn' : 'plain');
      setText(c.badge, x.connected ? 'Connected' : conn ? 'Idle' : st.advertising === 'reconnecting' ? 'Waiting' : 'Idle');
      c.icon.className = 'ent-icon' + (x.connected ? ' on' : '');
      c.kv.set('addr', x.address + (x.random ? ' (random)' : ''));
      c.kv.set('seen', x.connected ? 'now' : x.last_seen ? ago(x.last_seen) : 'not yet');
      c.kv.set('key', x.last_key || '');
      c.kv.set('paired', x.paired_at ? fmtDate(x.paired_at) : '');
      c.conn.hidden = x.connected;
    }
  }
  // (radio modes) The page follows the chosen mode: a header (the mode, its state, the chip, the bootloader, the image) and the
  // switch; then only what belongs to the mode - ZIGMon radio: its status, the link test and self-test, the spectrum; the Zigbee
  // router: its network, children and neighbours, Join / Leave / Identify / Restart and the console; a coordinator or an RCP:
  // its TCP bridge. The settings below are grouped by mode (the others' are kept, folded away).
  // ---- (1.8.0) the SLZB-06U's TI CC2652P: Z-Stack coordinator (bridged to TCP) or router, its images ---------------------
  const TI_STATE = {
    off: ['plain', 'off'], looking: ['info', 'looking'], running: ['ok', 'running'], needs_image: ['warn', 'needs its image'],
    empty: ['warn', 'empty'], flashing: ['info', 'installing'], no_answer: ['crit', 'no answer'],
  };
  const TI_MODE = {
    coordinator: { name: 'Coordinator', icon: 'radio', lead: 'Z-Stack ZNP, bridged to TCP for Zigbee2MQTT (adapter zstack) or ZHA (ZNP).' },
    router: { name: 'Router', icon: 'wave', lead: 'A Z-Stack router: it joins your Zigbee network by itself and extends the mesh. Nothing is bridged.' },
    thread_rcp: { name: 'Thread RCP', icon: 'link', lead: 'An OpenThread radio co-processor (SMLIGHT\'s), bridged to TCP for an OpenThread border router on another host.' },
    zigmon: { name: 'ZIGMon radio', icon: 'wave', lead: 'ZIGMon\'s own radio firmware: BLE receive and send, the 2.4 GHz remotes, the spectrum, Zigbee monitor and the other radio submodules (the ZIGMon radio page).' },
  };
  // (Pi) the Pirate Audio HAT's page
  // ---- (1.15.3) the Deck module's page: the layout from ZIGMon, live ----------------------------------------------------
  function deckWebPage(page, ctx) {
    ctx.dk = h('div.dk');
    add(page, [section('Deck from ZIGMon'), ctx.dk]);
    deckWebRefresh(ctx);
  }
  async function deckWebRefresh(ctx) {
    const L = await api('/m/deck/x/layout').catch(() => null);
    if (!L || !ctx.dk) return;
    const sig = JSON.stringify(L);
    if (ctx.dkSig === sig) return;
    ctx.dkSig = sig;
    clear(ctx.dk);
    const pi = S.modules.some((m) => m.id === 'pirateaudio'), core2 = S.modules.some((m) => m.id === 'screen');
    const where = pi ? 'On the Pirate Audio HAT: its "deck" screen (A / B to reach it): X next tile, X held the one before, Y runs it (held for a tile that asks to be held). Readings only show.'
      : core2 ? 'On the Core2\'s screen: its deck pages - tap a tile to run it (hold one that asks to be held). Readings only show.'
        : 'Shown on the gateway\'s screen, when it has one.';
    if (!L.have || !(L.pages || []).length) {
      add(ctx.dk, h('div.card.dk-empty', icon('grid'), h('div', h('b', 'No layout from ZIGMon yet'),
        h('div.dim', 'Lay it out in ZIGMon \u2192 the gateway \u2192 Deck; it arrives here by itself. ' + (L.on ? '' : 'This module is off: switch it on above.')))));
      return;
    }
    const runs = (L.pages || []).reduce((n, p) => n + (p.tiles || []).filter((t) => !t.ro && !t.gap).length, 0);
    add(ctx.dk, h('div.dk-head',
      h('div.dk-stat', h('span.dim', 'Revision'), h('b', String(L.rev))),
      h('div.dk-stat', h('span.dim', 'Pages'), h('b', String(L.pages.length))),
      h('div.dk-stat', h('span.dim', 'Tiles that run'), h('b', String(runs))),
      h('div.dk-stat', h('span.dim', 'Presses'), h('b', String(L.presses || 0)))));
    add(ctx.dk, h('p.dim.dk-where', where));
    (L.pages || []).forEach((p, pi2) => {
      const g = h('div.dk-grid', { style: 'grid-template-columns: repeat(' + Math.max(1, p.cols || 2) + ', minmax(0, 1fr))' });
      (p.tiles || []).forEach((t) => {
        // (1.15.4) an empty slot keeps its place; a tile in its look (a class per look) and accent (its border and dot)
        if (t.gap || t.id === '-') { add(g, h('div.dk-tile.dk-gap', { 'aria-hidden': 'true' })); return; }
        const look = /^[a-z]+$/.test(t.style || '') ? '.lk-' + t.style : '';
        const acc = /^#[0-9a-fA-F]{6}$/.test(t.accent || '') ? { '--dk-acc': t.accent } : null;
        add(g, h('div.dk-tile.' + (t.state || 'unknown') + (t.ro ? '.ro' : '') + look, { title: t.id + (t.style ? ' \u00b7 ' + t.style : ''),
            style: acc ? '--dk-acc:' + t.accent : '' },
          h('div.dk-top', h('i.dk-dot'), t.ro ? h('span.dk-tag', 'shows only') : t.hold ? h('span.dk-tag.hold', 'hold to run') : null),
          h('div.dk-label', t.label || t.id), t.value ? h('div.dk-val', t.value) : null));
      });
      if (!(p.tiles || []).filter((t) => !(t.gap || t.id === '-')).length) add(g, h('div.dim.dk-none', 'No tiles on this page'));
      add(ctx.dk, h('div.card.dk-page', h('div.dk-ph', h('b', p.name || ('Page ' + (pi2 + 1))), h('span.dim', (p.cols || 0) + ' \u00d7 ' + (p.rows || 0))), g));
    });
  }
  function piratePage(page, ctx) {
    ctx.pa = h('div');
    add(page, [section('Pirate Audio HAT'), ctx.pa]);
    pirateRefresh(ctx);
  }
  // the button pressed (its letter on the HAT) and what it did (the place on screen it stands for, with the rotation)
  function pressText(st) {
    if (!st.press) return 'none yet';
    return 'button ' + String(st.physical || '?').toUpperCase() + (st.action ? ' \u2192 ' + st.action.replace(/_/g, ' ') : '');
  }
  async function pirateRefresh(ctx) {
    const st = await api('/m/pirateaudio/x/status').catch(() => null);
    if (!st || !ctx.pa) return;
    paModeBadge(ctx, st);
    const sig = JSON.stringify([st.reboot_needed, st.display, st.problem, st.detected, st.configured, st.font, st.lit]);
    if (ctx.paSig === sig && ctx.paPress) {   // only the live parts
      ctx.paPress.textContent = pressText(st);
      ctx.paCount.textContent = String(st.presses || 0);
      ctx.paPage.textContent = st.page || '';
      ctx.paFrames.textContent = String(st.frames || 0);
      return;
    }
    ctx.paSig = sig;
    clear(ctx.pa);
    const ok = (b, yes, no) => h('span', badge(b ? yes : no, b ? 'ok' : 'warn'));
    if (st.reboot_needed) {
      const rb = st.can_reboot ? h('button.primary', { onclick: async () => {
        if (!await confirmSheet('Reboot the Raspberry Pi?', 'The HAT\'s settings in config.txt take effect: back in about 40-60 seconds.', 'Reboot now')) return;
        withBusy(rb, async () => { await api('/system/reboot', {}); awaitReboot('The whole Pi restarts.', 'Pirate Audio', location.hash || '#/'); });
      } }, icon('power'), 'Reboot now') : null;
      // (1.15.3) a HAT that runs already only has new lines waiting (the backlight's hardware PWM): said so, calmly
      if (st.reboot_apply) add(ctx.pa, banner('info', 'power', h('b', 'The HAT runs. '), 'New settings for it are in config.txt (hardware PWM for the backlight); a reboot applies them, whenever it suits you. ', rb));
      else add(ctx.pa, banner('warn', 'alert', h('b', 'Reboot needed to switch the HAT on. '), 'Its settings are in config.txt (SPI for the display, the DAC, the amplifier); the kernel takes them at the next start. ', rb));
    } else if (st.problem) {
      add(ctx.pa, banner('crit', 'alert', h('b', 'The display does not start: '), st.problem));
    }
    if (st.font === false) add(ctx.pa, banner('warn', 'alert', st.font_problem || 'No font: the display shows no text (sudo apt install fonts-dejavu-core).'));
    ctx.paPress = h('b', pressText(st));
    ctx.paCount = h('span', String(st.presses || 0));
    ctx.paPage = h('span', st.page || '');
    ctx.paFrames = h('span', String(st.frames || 0));
    const bl = h('button', { disabled: !st.display, onclick: () => withBusy(bl, async () => { await api('/m/pirateaudio/x/backlight', {}); toast('The screen is lit and drawn again', 'ok'); }) }, icon('sun'), 'Wake the screen');
    add(ctx.pa, h('div.grid.g2',
      h('div.card', h('h2', icon('monitor'), 'The HAT', h('span.right', badge(st.display ? 'Running' : st.reboot_needed ? 'Reboot needed' : 'Not running', st.display ? 'ok' : 'warn'))),
        kv([['DAC (sound card)', ok(st.detected, 'found', 'not found')], ['config.txt', ok(st.configured, 'set', 'not set yet')],
          ['SPI (display)', ok(st.spi, '/dev/spidev0.1', 'not there')], ['Display', ok(st.display, 'open', 'not open')], ['Frames drawn', ctx.paFrames],
          ['Backlight', st.lit ? 'on' : 'off (dark after a while, or silent mode)']]),
        h('div.card-foot', bl)),
      h('div.card', h('h2', icon('keyboard'), 'Button test'),
        h('div.help', 'Press A, B, X or Y on the HAT: the last press shows here (A/B pages, X/Y volume or the deck, Y held stops sounds, A+Y held identifies).'),
        h('div.gap'), kv([['Last press', ctx.paPress], ['Presses', ctx.paCount], ['Page on the display', ctx.paPage]]),
        h('details', { style: 'margin-top:10px' }, h('summary', 'Pins the HAT uses'),
          kv((st.pins || []).map((p) => ['GPIO ' + p.gpio, p.role]))))));
  }
  // ---- (1.15.1) the Pirate Audio settings, drawn as controls of their own ----------------------------------------
  // Sliders try their value on the display at once (POST x/preview, at most every 80 ms while dragged) and save on
  // release; every other control saves as soon as it changes (one request, 450 ms after the last change). The keys
  // and values are the module's settings (GET/POST /api/m/pirateaudio/settings), as the plain form had them.
  const PA_SCREENS = [
    ['home', 'Home', 'Name, time, Wi-Fi and ZIGMon at a glance'],
    ['now', 'Now playing', 'What the audio module plays, the volume'],
    ['deck', 'Deck', 'The deck\'s pages: tiles you run with Y'],
    ['zigmon', 'ZIGMon screens', 'The screens laid out in ZIGMon'],
    ['clock', 'Clock', 'A big clock and the date'],
    ['network', 'Network', 'Wi-Fi, address, signal'],
    ['system', 'System', 'CPU, memory, disk, temperature'],
    ['gateway', 'Gateway', 'Modules, problems, the firmware'],
  ];
  const PA_DIM = [0, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600];
  const PA_ADV = [0, 5, 10, 15, 20, 30, 45, 60];
  const paSecs = (s) => !s ? 'never' : s < 60 ? s + ' s' : s < 3600 ? (s / 60) + ' min' : (s / 3600) + ' h';
  const paHH = (x) => String(x).padStart(2, '0') + ':00';
  const paNear = (list, v) => list.reduce((b, x, i) => Math.abs(x - v) < Math.abs(list[b] - v) ? i : b, 0);
  // a screen as the display draws it, small (a canvas, 240 x 240 drawn, shown at its box's size)
  function paShot(kind, scale) {
    const c = h('canvas.pa-shot', { width: 240 * (scale || 1), height: 240 * (scale || 1), 'data-kind': kind });
    const g = c.getContext('2d');
    g.scale(scale || 1, scale || 1);
    const bg = g.createLinearGradient(0, 0, 0, 240);
    bg.addColorStop(0, '#111826'); bg.addColorStop(1, '#070a10');
    g.fillStyle = bg; g.fillRect(0, 0, 240, 240);
    const txt = (t, x, y, sz, col, al, wt) => { g.fillStyle = col || '#e6e9ef'; g.font = (wt || 600) + ' ' + sz + 'px system-ui, sans-serif'; g.textAlign = al || 'left'; g.fillText(t, x, y); };
    const bar = (x, y, w, f, col) => { g.fillStyle = '#1e2633'; g.fillRect(x, y, w, 10); g.fillStyle = col; g.fillRect(x, y, w * f, 10); };
    const rr = (x, y, w, hh, r, col) => { g.fillStyle = col; g.beginPath(); g.roundRect ? g.roundRect(x, y, w, hh, r) : g.rect(x, y, w, hh); g.fill(); };
    const title = (PA_SCREENS.find((x) => x[0] === kind) || [kind, kind])[1];
    if (kind !== 'clock') { rr(0, 0, 240, 34, 0, '#161d2a'); txt(title, 12, 23, 16, '#9fb0c8', 'left', 700); txt('12:30', 228, 23, 15, '#e6e9ef', 'right'); }
    if (kind === 'home') {
      txt('ZigmonGW', 120, 92, 28, '#ffffff', 'center', 800);
      txt('192.168.1.20', 120, 120, 16, '#8b94a3', 'center', 500);
      [['Wi-Fi', '#3fb950'], ['ZIGMon', '#3fb950'], ['Audio', '#58a6ff']].forEach((p, i) => { rr(18 + i * 70, 150, 64, 30, 15, '#1b2533'); g.fillStyle = p[1]; g.beginPath(); g.arc(32 + i * 70, 165, 5, 0, 7); g.fill(); txt(p[0], 41 + i * 70, 170, 12, '#cfd6e2', 'left', 600); });
      txt('A/B pages \u00b7 X/Y volume', 120, 220, 12, '#5d6878', 'center', 500);
    } else if (kind === 'now') {
      rr(20, 50, 80, 80, 12, '#7c4dff'); txt('\u266b', 60, 105, 42, '#ffffff', 'center');
      txt('Doorbell', 112, 78, 18, '#ffffff', 'left', 700); txt('Speaker', 112, 100, 13, '#8b94a3', 'left', 500);
      bar(20, 150, 200, 0.55, '#58a6ff'); txt('Volume 55 %', 20, 185, 14, '#cfd6e2', 'left', 600);
      txt('\u25c0\u25c0   \u25a0   \u25b6\u25b6', 120, 222, 18, '#9fb0c8', 'center');
    } else if (kind === 'deck' || kind === 'zigmon') {
      const cols = ['#3fb950', '#d29922', '#58a6ff', '#f85149', '#a371f7', '#39c5cf'];
      for (let i = 0; i < 6; i++) { const x = 12 + (i % 3) * 74, y = 46 + Math.floor(i / 3) * 92; rr(x, y, 68, 84, 10, '#1b2533'); rr(x, y, 68, 5, 3, cols[i]); txt(kind === 'deck' ? ['Light', 'Plug', 'Heat', 'Door', 'Fan', 'TV'][i] : ['21.4\u00b0', '48 %', 'on', 'off', '7 W', '1012'][i], x + 34, y + 52, kind === 'deck' ? 13 : 16, '#e6e9ef', 'center', 700); }
    } else if (kind === 'clock') {
      txt('12:30', 120, 132, 68, '#ffffff', 'center', 800);
      txt('Sunday 27 December', 120, 170, 15, '#8b94a3', 'center', 500);
      g.strokeStyle = '#58a6ff'; g.lineWidth = 4; g.beginPath(); g.arc(120, 120, 108, -1.57, -1.57 + 6.28 * 0.5); g.stroke();
    } else if (kind === 'network') {
      for (let i = 0; i < 4; i++) rr(24 + i * 18, 110 - i * 16, 12, 18 + i * 16, 3, i < 3 ? '#3fb950' : '#2a3342');
      txt('-58 dBm', 110, 90, 22, '#ffffff', 'left', 800); txt('MyNetwork', 110, 112, 14, '#8b94a3', 'left', 500);
      txt('IP 192.168.1.20', 24, 160, 15, '#cfd6e2', 'left', 600); txt('zigmon-gw.local', 24, 186, 13, '#8b94a3', 'left', 500);
    } else if (kind === 'system') {
      [['CPU', 0.22, '#58a6ff'], ['RAM', 0.48, '#a371f7'], ['Disk', 0.31, '#3fb950'], ['Temp 48\u00b0', 0.48, '#d29922']].forEach((r, i) => { txt(r[0], 18, 66 + i * 44, 13, '#9fb0c8', 'left', 600); bar(18, 72 + i * 44, 204, r[1], r[2]); });
    } else if (kind === 'gateway') {
      txt('Firmware 1.15', 18, 66, 15, '#cfd6e2', 'left', 600);
      [['14 modules on', '#3fb950'], ['0 problems', '#3fb950'], ['Up 3 d 4 h', '#58a6ff']].forEach((r, i) => { rr(18, 82 + i * 42, 204, 34, 8, '#1b2533'); g.fillStyle = r[1]; g.beginPath(); g.arc(34, 99 + i * 42, 5, 0, 7); g.fill(); txt(r[0], 48, 104 + i * 42, 14, '#e6e9ef', 'left', 600); });
    }
    return c;
  }
  // the HAT seen from the front, the picture turned as `rot` turns it (270: upright, the labels next to A, B, X, Y)
  function paHat(rot, fixed) {
    const ns = 'http://www.w3.org/2000/svg';
    const el = (t, a, kids) => { const e = document.createElementNS(ns, t); for (const k in a) e.setAttribute(k, a[k]); (kids || []).forEach((x) => e.appendChild(x)); return e; };
    const tx = (s, a) => { const e = el('text', a); e.textContent = s; return e; };
    const turn = (rot - 270 + 360) % 360;
    // the labels on screen: their places turn with the picture; with "turn", each button does what its label says
    const labels = ['\u25c0', '\u25b6', '\u2212', '+'];   // what the slots beside A, B, X, Y mean upright
    const slot = (i) => { const k = turn / 90; const order = [0, 1, 3, 2]; return order[(order.indexOf(i) + k) % 4]; };
    const svg = el('svg', { viewBox: '0 0 160 120', class: 'pa-hat' }, [
      el('rect', { x: 4, y: 6, width: 152, height: 108, rx: 10, fill: '#0f3d2a', stroke: '#1d6b48', 'stroke-width': 2 }),
      el('rect', { x: 46, y: 18, width: 68, height: 84, rx: 6, fill: '#05070a', stroke: '#2b3442' }),
      el('g', { transform: 'rotate(' + turn + ' 80 60)' }, [
        el('rect', { x: 52, y: 32, width: 56, height: 56, rx: 3, fill: '#111826' }),
        el('rect', { x: 52, y: 32, width: 56, height: 9, fill: '#1c2636' }),
        tx('12:30', { x: 80, y: 70, 'text-anchor': 'middle', 'font-size': 15, 'font-weight': 800, fill: '#fff', 'font-family': 'system-ui,sans-serif' }),
        el('path', { d: 'M80 44 l5 6 h-10 z', fill: '#58a6ff' }),
      ]),
    ]);
    [['A', 22, 38], ['B', 22, 82], ['X', 138, 38], ['Y', 138, 82]].forEach((b, i) => {
      svg.appendChild(el('circle', { cx: b[1], cy: b[2], r: 9, fill: '#1b2533', stroke: '#8b94a3', 'stroke-width': 1.5 }));
      svg.appendChild(tx(b[0], { x: b[1], y: b[2] + 4, 'text-anchor': 'middle', 'font-size': 10, 'font-weight': 700, fill: '#e6e9ef', 'font-family': 'system-ui,sans-serif' }));
      const what = fixed ? labels[i] : labels[slot(i)];
      svg.appendChild(tx(what, { x: i < 2 ? b[1] + 16 : b[1] - 16, y: b[2] + 4, 'text-anchor': 'middle', 'font-size': 9, fill: '#58a6ff', 'font-family': 'system-ui,sans-serif' }));
    });
    return svg;
  }
  // (PROTOCOL.md 26) a display's list of screens (the Pirate Audio HAT's, the Core2's): a thumbnail each, shown or not by
  // its switch, the order by dragging (or the arrows); defs [[key, name, what], ...], list() the keys shown in order,
  // setList(keys) saves them, shot(key) its picture
  function scrPicker(defs, list, setList, shot) {
    const grid = h('div.pa-screens');
    let dragFrom = null;
    const set = (l) => { setList(l); drawGrid(); };
    const drawGrid = () => {
      clear(grid);
      const on = list();
      const all = on.concat(defs.map((s) => s[0]).filter((k) => !on.includes(k)));
      all.forEach((k) => {
        const s = defs.find((x) => x[0] === k);
        const i = on.indexOf(k), isOn = i >= 0;
        const tile = h('div.pa-scr' + (isOn ? '.on' : ''), { 'data-kind': k, draggable: isOn ? 'true' : 'false' },
          h('div.pa-scr-img', shot(k), isOn ? h('span.pa-scr-n', String(i + 1)) : null),
          h('div.pa-scr-t', h('b', s[1]), h('span', s[2])),
          h('div.pa-scr-a',
            isOn ? h('button.pa-mv', { type: 'button', title: 'Earlier', disabled: i === 0, onclick: (e) => { e.stopPropagation(); const l = list(); [l[i - 1], l[i]] = [l[i], l[i - 1]]; set(l); } }, '\u2039') : null,
            h('label.pa-tg', h('input', { type: 'checkbox', checked: isOn, 'aria-label': 'Show ' + s[1],
              onchange: (e) => { const l = list(); if (e.target.checked) l.push(k); else { if (l.length <= 1) { e.target.checked = true; toast('At least one screen stays', 'warn'); return; } l.splice(l.indexOf(k), 1); } set(l); } }), h('span')),
            isOn ? h('button.pa-mv.pa-mv-r', { type: 'button', title: 'Later', disabled: i === on.length - 1, onclick: (e) => { e.stopPropagation(); const l = list(); [l[i + 1], l[i]] = [l[i], l[i + 1]]; set(l); } }, '\u203a') : null));
        tile.addEventListener('dragstart', (e) => { dragFrom = k; tile.classList.add('drag'); e.dataTransfer.effectAllowed = 'move'; e.dataTransfer.setData('text/plain', k); });
        tile.addEventListener('dragend', () => { tile.classList.remove('drag'); dragFrom = null; });
        tile.addEventListener('dragover', (e) => { if (dragFrom && isOn && dragFrom !== k) { e.preventDefault(); tile.classList.add('over'); } });
        tile.addEventListener('dragleave', () => tile.classList.remove('over'));
        tile.addEventListener('drop', (e) => { e.preventDefault(); tile.classList.remove('over'); const from = dragFrom || e.dataTransfer.getData('text/plain'); const l = list(); const a = l.indexOf(from), b = l.indexOf(k); if (a < 0 || b < 0 || a === b) return; l.splice(a, 1); l.splice(b, 0, from); set(l); });
        add(grid, tile);
      });
    };
    drawGrid();
    return grid;
  }
  // (PROTOCOL.md 26) a display's settings page, the same for the Pi's Pirate Audio HAT and (screen 1.4.0) the M5Stack
  // Core2: Brightness (a picture, In use / Dimmed / At night, tried live while dragging), Orientation, Dimming and night
  // (Dim after, the night's two handles, Off in silent mode), Screens (thumbnails, Next screen by itself, Deck pages as);
  // D: {mod, slot, defs, shot(kind, scale), orient(P, keys) -> card or null, screensTop(P, keys) -> elements,
  // cards(P, keys) -> more cards, known: more keys it draws, saved(), poke: 'press' | 'touch'}
  function displaySettings(page, ctx, fields, D) {
    const P = ctx[D.slot] = { el: h('div.pa-set'), v: Object.assign({}, ctx.d.settings || {}), pend: {}, t: 0, prevAt: 0, prevT: 0 };
    const poke = D.poke || 'press';
    add(page, P.el);
    const keys = new Set(fields.map((f) => f.key));
    const state = h('span.pa-saved', '');
    const setState = (t, k) => { state.textContent = t; state.className = 'pa-saved ' + (k || ''); };
    const save = (patch) => {
      Object.assign(P.v, patch); Object.assign(P.pend, patch);
      setState('Saving\u2026', 'busy');
      clearTimeout(P.t);
      P.t = setTimeout(async () => {
        const body = P.pend; P.pend = {};
        try { await api('/m/' + D.mod + '/settings', body); setState('Saved', 'ok'); if (D.saved) D.saved(); }
        catch (e) { setState('Not saved: ' + (e.message || e), 'bad'); toast(String(e.message || e), 'crit'); }
      }, 450);
    };
    P.save = save;
    // the value tried on the display while a slider moves: leading and trailing, at most one request every 80 ms
    const preview = (body) => {
      P.prevBody = body;
      const go = () => { P.prevAt = Date.now(); P.prevT = 0; const b = P.prevBody; api('/m/' + D.mod + '/x/preview', b).catch(() => {}); };
      const wait = 80 - (Date.now() - P.prevAt);
      if (wait <= 0) go(); else if (!P.prevT) P.prevT = setTimeout(go, wait);
    };
    P.preview = preview;
    P.setState = setState;
    // a big slider: its bubble, its track filled to the value; input = try it, change = save it
    const slider = (key, label, ic, min, max, unit, prevKey, hint) => {
      const val = h('b.pa-val');
      const r = h('input.pa-range', { type: 'range', min, max, step: 1, value: P.v[key] != null ? P.v[key] : min, 'data-key': key, 'aria-label': label });
      const paint = () => { const p = (r.value - min) / (max - min) * 100; r.style.setProperty('--p', p + '%'); val.textContent = r.value + (unit || ''); if (key === 'brightness' && P.glow) P.glow.style.filter = 'brightness(' + Math.max(0.15, r.value / 100) + ')'; };
      r.addEventListener('input', () => { paint(); preview({ [prevKey]: +r.value }); });
      r.addEventListener('change', () => { const o = {}; o[key] = +r.value; save(o); });
      paint();
      return h('div.pa-slider', h('div.pa-sl-top', icon(ic), h('span', label), val), r, hint ? h('div.help', hint) : null);
    };
    // a slider over a list of steps (seconds)
    const steps = (key, label, ic, list, hint) => {
      const val = h('b.pa-val');
      const r = h('input.pa-range', { type: 'range', min: 0, max: list.length - 1, step: 1, value: paNear(list, +P.v[key] || 0), 'data-key': key, 'aria-label': label });
      const paint = () => { r.style.setProperty('--p', (r.value / (list.length - 1) * 100) + '%'); val.textContent = paSecs(list[r.value]); };
      r.addEventListener('input', paint);
      r.addEventListener('change', () => { const o = {}; o[key] = list[r.value]; save(o); });
      paint();
      return h('div.pa-slider', h('div.pa-sl-top', icon(ic), h('span', label), val), r, hint ? h('div.help', hint) : null);
    };
    P.steps = steps;
    P.slider = slider;
    const seg = (key, opts) => {
      const box = h('div.seg.pa-seg', { 'data-key': key });
      const draw = () => { clear(box); for (const o of opts) add(box, h('button' + (String(P.v[key]) === o[0] ? '.on' : ''), { type: 'button', 'data-v': o[0], onclick: () => { const x = {}; x[key] = o[0]; save(x); draw(); } }, o[1])); };
      draw();
      return box;
    };
    P.seg = seg;
    // the brightness card: what the display looks like at that level, the three levels
    P.glow = h('div.pa-glow', D.shot(((P.v.screens || 'home').split(',')[0] || 'home'), 1));
    const modeBadge = h('span.pa-mode');
    P.modeBadge = modeBadge;
    const bright = h('div.card.pa-card',
      h('h2', icon('sun'), 'Brightness', h('span.right', modeBadge)),
      h('div.pa-bright', P.glow, h('div.pa-bright-sl',
        keys.has('brightness') ? slider('brightness', 'In use', 'sun', 1, 100, ' %', 'brightness', 'Drag: the display follows as you move it; saved when you let go. 1 % is barely lit, 100 % the backlight\'s full light; the steps follow the eye (gateway firmware 1.15.3).') : null,
        keys.has('dim_level') ? slider('dim_level', 'Dimmed', 'moon', 0, 50, ' %', 'level', '0 = dark (the first ' + poke + ' only wakes it)') : null,
        keys.has('night_level') ? slider('night_level', 'At night', 'moon', 0, 50, ' %', 'level', '0 = dark at night (a ' + poke + ' shows it for a while)') : null)));
    const orient = D.orient(P, keys);
    // the screens: thumbnails, on/off by a click, the order by dragging (or the arrows)
    const list = () => String(P.v.screens || '').split(',').filter((x) => D.defs.some((s) => s[0] === x));
    P.list = list;
    const setList = (l) => { save({ screens: l.join(',') }); if (P.glow) { clear(P.glow); add(P.glow, D.shot(l[0] || 'home', 1)); } if (P.onList) P.onList(l); };
    const mkGrid = () => scrPicker(D.defs, list, setList, (k) => D.shot(k, 0.5));
    const grid = h('div', mkGrid());
    P.redrawGrid = () => { clear(grid); add(grid, mkGrid()); if (P.glow) { clear(P.glow); add(P.glow, D.shot(list()[0] || 'home', 1)); } };
    const screens = h('div.card.pa-card.pa-wide',
      h('h2', icon('tv'), 'Screens', h('span.right.dim.small', 'click to show or hide \u00b7 drag to reorder')),
      D.screensTop ? D.screensTop(P, keys) : null,
      keys.has('screens') ? grid : null,
      h('div.pa-row',
        keys.has('rotate_s') ? steps('rotate_s', 'Next screen by itself', 'refresh', PA_ADV, 'Untouched this long, the next screen shows.') : null,
        keys.has('deck_style') ? h('div', h('div.pa-lbl', 'Deck pages as'), seg('deck_style', [['tiles', 'Tiles'], ['list', 'A list'], ['big', 'One big value']]), h('div.help', D.deckHelp || 'X moves, Y runs as always.')) : null));
    // when it dims, the night
    const ring = h('div.pa-night');
    const drawNight = () => {
      clear(ring);
      const f = +P.v.night_from, t = +P.v.night_to;
      const night = (x) => f === t ? false : f < t ? x >= f && x < t : x >= f || x < t;
      const cells = h('div.pa-hours');
      for (let x = 0; x < 24; x++) add(cells, h('div.pa-hr' + (night(x) ? '.n' : ''), { title: paHH(x), 'data-h': x }, x % 6 === 0 ? h('span', String(x)) : null));
      const mk = (key, v) => h('input.pa-hr-r', { type: 'range', min: 0, max: 23, step: 1, value: v, 'data-key': key, 'aria-label': key === 'night_from' ? 'Night from' : 'Night until',
        oninput: (e) => { P.v[key] = +e.target.value; drawNightLabel(); paintCells(); }, onchange: (e) => { const o = {}; o[key] = +e.target.value; save(o); drawNight(); } });
      const lab = h('div.pa-night-l');
      const drawNightLabel = () => { const a = +P.v.night_from, b = +P.v.night_to; lab.textContent = a === b ? 'No night' : paHH(a) + ' \u2192 ' + paHH(b) + '  (' + ((b - a + 24) % 24) + ' h)'; };
      const paintCells = () => { const a = +P.v.night_from, b = +P.v.night_to; cells.querySelectorAll('.pa-hr').forEach((c) => { const x = +c.dataset.h; c.classList.toggle('n', a !== b && (a < b ? x >= a && x < b : x >= a || x < b)); }); };
      drawNightLabel();
      add(ring, [h('div.pa-night-top', icon('moon'), lab), h('div.pa-hwrap', cells, mk('night_from', f), mk('night_to', t))]);
    };
    if (keys.has('night_from')) drawNight();
    const silent = h('label.switch', h('input', { type: 'checkbox', checked: !!P.v.off_in_silent, 'data-key': 'off_in_silent', onchange: (e) => save({ off_in_silent: e.target.checked }) }));
    const timing = h('div.card.pa-card.pa-wide',
      h('h2', icon('clock'), 'Dimming and night'),
      h('div.pa-timing',
        h('div', keys.has('dark_after_s') ? steps('dark_after_s', 'Dim after', 'moon', PA_DIM, 'Untouched this long, the backlight goes to the Dimmed level; a ' + poke + ' wakes it.' + (D.dimHelp || '')) : null,
          keys.has('off_in_silent') ? h('div.pa-row.pa-sil', silent, h('div', h('b', 'Off in silent mode'), h('div.help', 'The backlight off while silent mode is on (a ' + poke + ' shows it for 15 s).'))) : null,
          D.timingMore ? D.timingMore(P, keys) : null),
        keys.has('night_from') ? h('div', ring, h('div.help', 'Drag the two handles: between them the backlight is at the At night level. Both on the same hour = no night.')) : null));
    add(P.el, [section('Display', state), h('div.pa-grid', bright, orient, timing, screens, D.cards ? D.cards(P, keys) : null)]);
    // the rest, if the module gains settings this page does not know: the plain fields
    const known = new Set(['brightness', 'dim_level', 'night_level', 'rotation', 'button_map', 'y_pin', 'screens', 'rotate_s', 'deck_style', 'night_from', 'night_to', 'dark_after_s', 'off_in_silent'].concat(D.known || []));
    const rest = fields.filter((f) => !known.has(f.key));
    if (rest.length) {
      const form = h('form.card', h('div.form-grid', rest.map((f) => fieldEl(f, P.v[f.key], 'edit'))), h('div.card-foot', h('button.primary', { type: 'submit' }, 'Save')));
      form.addEventListener('submit', (e) => { e.preventDefault(); save(readForm(form, rest, 'edit')); });
      add(P.el, form);
    }
  }
  function pirateSettings(page, ctx, fields) {
    displaySettings(page, ctx, fields, { mod: 'pirateaudio', slot: 'paSet', defs: PA_SCREENS, shot: paShot, orient: paOrient });
  }
  // the Pi's orientation: four HATs, the buttons
  function paOrient(P, keys) {
    const rots = h('div.pa-rots');
    const drawRots = () => {
      clear(rots);
      for (const r of ['270', '0', '90', '180']) {
        add(rots, h('button.pa-rot' + (String(P.v.rotation) === r ? '.on' : ''), { type: 'button', 'data-rot': r,
          onclick: () => { P.preview({ rotation: +r }); P.save({ rotation: r }); drawRots(); } },
        paHat(+r, P.v.button_map === 'fixed'), h('span', r === '270' ? 'Upright (270\u00b0)' : r + '\u00b0')));
      }
    };
    drawRots();
    const bmap = P.seg('button_map', [['turn', 'Turn with the picture'], ['fixed', 'As printed']]);
    bmap.addEventListener('click', () => setTimeout(drawRots, 0));
    return h('div.card.pa-card',
      h('h2', icon('monitor'), 'Orientation'),
      keys.has('rotation') ? rots : null,
      h('div.pa-row', h('div', h('div.pa-lbl', 'Buttons'), keys.has('button_map') ? bmap : null,
        h('div.help', 'Turn with the picture: each button does what the label beside it says. As printed: A, B, X and Y keep their own job.')),
      keys.has('y_pin') ? h('div', h('div.pa-lbl', 'Y button pin'), P.seg('y_pin', [['auto', 'Auto'], ['24', 'GPIO 24'], ['20', 'GPIO 20 (pre-2020)']])) : null));
  }
  // ---- (PROTOCOL.md 26) the M5Stack Core2's screen: ZIGMon's screens on it and its pages, in the HAT's style ----------
  const C2_SCREENS = [
    ['home', 'Home', 'Clock, name, Wi-Fi and ZIGMon at a glance'],
    ['deck', 'Deck', 'The deck\'s pages: tap a tile to run it'],
    ['zigmon', 'ZIGMon screens', 'Laid out in ZIGMon: tap a widget to run it'],
    ['audio', 'Audio', 'What plays, the volume, the siren'],
    ['gateway', 'Gateway', 'Firmware, memory, the battery'],
    ['battery', 'Battery', 'Level, charging, current, USB, the last 10 minutes'],
  ];
  // a page as the Core2 draws it, small (a canvas 320 x 240 drawn at `scale`)
  function c2Shot(kind, scale) {
    const k = scale || 1, c = h('canvas.pa-shot.c2-shot', { width: 320 * k, height: 240 * k, 'data-kind': kind });
    const g = c.getContext('2d');
    g.scale(k, k);
    g.fillStyle = '#0d1117'; g.fillRect(0, 0, 320, 240);
    const txt = (t, x, y, sz, col, al, wt) => { g.fillStyle = col || '#e6e9ef'; g.font = (wt || 600) + ' ' + sz + 'px system-ui, sans-serif'; g.textAlign = al || 'left'; g.fillText(t, x, y); };
    const rr = (x, y, w, hh, r, col) => { g.fillStyle = col; g.beginPath(); g.roundRect ? g.roundRect(x, y, w, hh, r) : g.rect(x, y, w, hh); g.fill(); };
    const title = (C2_SCREENS.find((x) => x[0] === kind) || [kind, kind])[1];
    if (kind === 'zigmon') {
      txt('\u2039', 10, 22, 20, '#8b94a3'); txt('\u203a', 302, 22, 20, '#8b94a3'); txt('Living room', 160, 21, 14, '#e6e9ef', 'center', 700);
      rr(6, 30, 152, 95, 8, '#161b22'); txt('Outside', 14, 46, 11, '#8b94a3'); txt('21.5\u00b0', 82, 100, 40, '#3fb950', 'center', 800);
      rr(162, 30, 152, 95, 8, '#161b22'); g.fillStyle = '#3fb950'; g.beginPath(); g.arc(238, 70, 18, 0, 7); g.fill(); txt('Lamp', 238, 112, 13, '#e6e9ef', 'center', 700);
      rr(6, 129, 308, 95, 8, '#1b212b'); g.strokeStyle = '#ffb020'; g.lineWidth = 3; g.beginPath(); [0, 20, 12, 34, 28, 50, 44].forEach((v, i) => { const x = 20 + i * 46, y = 205 - v * 1.2; if (i) g.lineTo(x, y); else g.moveTo(x, y); }); g.stroke();
      txt('412 W', 16, 152, 18, '#e6e9ef', 'left', 800);
      return c;
    }
    rr(0, 0, 320, 24, 0, '#161b22'); txt(title, 8, 17, 12, '#e6e9ef');
    if (kind === 'home') { txt('12:30', 160, 92, 44, '#ffffff', 'center', 800); txt('Sun 27.12.2026', 160, 122, 14, '#8b94a3', 'center', 500);
      [['ZIGMon online', '#3fb950'], ['192.168.1.20', '#58a6ff'], ['all good', '#3fb950']].forEach((p, i) => { rr(90, 140 + i * 26, 140, 18, 9, '#1b212b'); g.fillStyle = p[1]; g.beginPath(); g.arc(100, 149 + i * 26, 3, 0, 7); g.fill(); txt(p[0], 108, 153 + i * 26, 11, '#e6e9ef'); }); }
    else if (kind === 'deck') { const cols = ['#3fb950', '#d29922', '#58a6ff', '#f85149', '#a371f7', '#39c5cf'];
      for (let i = 0; i < 6; i++) { const x = 6 + (i % 3) * 104, y = 30 + Math.floor(i / 3) * 104; rr(x, y, 98, 98, 10, '#161b22'); rr(x + 8, y + 6, 82, 3, 1, cols[i]); txt(['Light', 'Plug', 'Heat', 'Door', 'Fan', 'TV'][i], x + 49, y + 84, 13, '#e6e9ef', 'center', 700); } }
    else if (kind === 'audio') { rr(8, 32, 304, 72, 12, '#161b22'); txt('Doorbell', 18, 60, 15, '#e6e9ef', 'left', 700); rr(220, 40, 84, 30, 15, '#f85149'); txt('Stop', 262, 60, 13, '#fff', 'center', 700);
      rr(20, 130, 280, 14, 7, '#262c37'); rr(20, 130, 160, 14, 7, '#58a6ff'); rr(20, 198, 280, 34, 17, '#161b22'); txt('Hold for the siren', 160, 220, 13, '#e6e9ef', 'center', 700); }
    else if (kind === 'gateway') { rr(8, 32, 304, 64, 12, '#161b22'); txt('Firmware 1.15', 18, 58, 14, '#e6e9ef', 'left', 700);
      [['Internal RAM', 0.4, '#3fb950'], ['PSRAM', 0.8, '#3fb950'], ['Battery', 0.65, '#3fb950']].forEach((r, i) => { txt(r[0], 14, 118 + i * 32, 11, '#8b94a3'); rr(14, 124 + i * 32, 292, 8, 4, '#262c37'); rr(14, 124 + i * 32, 292 * r[1], 8, 4, r[2]); }); }
    else if (kind === 'battery') { g.strokeStyle = '#334055'; g.lineWidth = 2; rr(12, 34, 126, 60, 11, '#1b212b'); g.beginPath(); g.roundRect ? g.roundRect(12, 34, 126, 60, 11) : g.rect(12, 34, 126, 60); g.stroke();
      rr(140, 53, 7, 22, 3, '#334055'); rr(18, 40, 82, 48, 7, '#58a6ff'); txt('72%', 75, 72, 18, '#e6e9ef', 'center', 800);
      rr(12, 104, 76, 18, 9, '#1b212b'); txt('Charging', 28, 117, 11, '#e6e9ef');
      [['Battery', '4.09 V'], ['Charge current', '+182 mA'], ['Into battery', '744 mW'], ['USB', '5.02 V  310 mA'], ['Power chip', '41.3\u00b0C']].forEach((r, i) => { txt(r[0], 160, 46 + i * 18, 11, '#8b94a3'); txt(r[1], 312, 46 + i * 18, 11, '#e6e9ef', 'right'); });
      rr(8, 152, 304, 74, 10, '#161b22'); g.strokeStyle = '#3fb950'; g.lineWidth = 2; g.beginPath(); [40, 38, 36, 35, 33, 30, 28, 27, 25, 22].forEach((v, i) => { const x = 16 + i * 32, y = 174 + v; if (i) g.lineTo(x, y); else g.moveTo(x, y); }); g.stroke(); }
    return c;
  }
  function core2Page(page, ctx) {
    ctx.c2 = h('div');
    // (1.16.3) the battery is the gateway's, not the screen's: on the System page (the display keeps its Battery page)
    add(page, [section('ZIGMon screens'), ctx.c2]);
    core2Refresh(ctx);
  }
  // (screen 1.4.0) the Core2's power chip in full: the gauge, what it reads (only what it can), the estimate, the chart
  async function core2Battery(ctx) {
    const box = ctx.c2Bat;
    if (!box) return;
    const pw = await api('/m/screen/x/power').catch(() => null);
    if (!pw || !ctx.c2Bat) return;
    clear(box);
    const bat = !!pw.battery, pct = bat ? pw.pct : null;
    const state = !bat ? 'No battery' : pw.charging ? 'Charging' : pw.usb ? 'Full, on USB' : 'On battery';
    const kind = !bat ? 'plain' : pw.charging ? 'info' : pct < 20 ? 'crit' : pct < 40 ? 'warn' : 'ok';
    const v = (mv) => (mv / 1000).toFixed(2) + ' V';
    const mins = (m) => m < 60 ? m + ' min' : m < 2880 ? Math.floor(m / 60) + ' h ' + (m % 60) + ' min' : Math.floor(m / 60) + ' h';
    const rows = [];
    if (bat) rows.push(['Battery', v(pw.mv) + (pw.pct_from === 'gauge' ? ' \u00b7 level from the fuel gauge' : ' \u00b7 level from the voltage')]);
    if (pw.batt_ma != null) rows.push([pw.batt_ma >= 0 ? 'Charge current' : 'Draw from the battery', (pw.batt_ma > 0 ? '+' : '') + pw.batt_ma + ' mA']);
    if (pw.batt_mw != null) rows.push([pw.batt_mw >= 0 ? 'Into the battery' : 'Power used', Math.abs(pw.batt_mw) + ' mW']);
    rows.push(['Power from', pw.source || '-']);
    if (pw.usb_mv != null) rows.push(['USB', v(pw.usb_mv) + (pw.usb_ma != null ? '  ' + pw.usb_ma + ' mA' : '') + (pw.usb_mw != null ? '  (' + pw.usb_mw + ' mW)' : '')]);
    if (pw.sys_mv != null) rows.push(['System rail', v(pw.sys_mv)]);
    if (pw.chip_c != null) rows.push(['Power chip', pw.chip_c.toFixed(1) + ' \u00b0C']);
    // (screen 1.5.0) the CPU's clock: 80 MHz while the display is dark and saving (the draw above shows the effect)
    if (pw.cpu_mhz) rows.push(['CPU', pw.cpu_mhz + ' MHz' + (pw.cpu_mhz <= 80 ? ' \u00b7 saving power (the display is dark)' : pw.save_power ? ' \u00b7 80 MHz while the display is dark' : '')]);
    if (pw.counted_mah != null) rows.push(['Counted since start', (pw.counted_mah > 0 ? '+' : '') + pw.counted_mah + ' mAh (the coulomb counter)']);
    if (pw.eta_min != null) rows.push([pw.eta_is === 'to_full' ? 'Full in' : 'Time left', h('span.c2-eta', '~' + mins(pw.eta_min) + ' ', h('span.dim.small', '(estimate from the ' + (pw.eta_from === 'current' ? 'current' : 'trend') + ', ' + pw.capacity_mah + ' mAh)'))]);
    const fill = h('i' + (pw.charging ? '.chg' : pct < 20 ? '.low' : pct < 40 ? '.mid' : ''), { style: 'width:' + (bat ? Math.max(4, Math.min(100, pct)) : 0) + '%' });
    const chart = h('canvas.c2-chart', { width: 640, height: 240, 'data-points': String((pw.h_mv || []).length) });
    add(box, [h('h2', icon('battery'), 'Battery', h('span.right', badge(state, kind), ' ', badge(pw.pmic || 'none', 'plain'))),
      h('div.c2-bat', h('div.c2-gauge', fill, h('b', bat ? pct + ' %' : '--')), kv(rows)),
      chart,
      h('div.help', 'The last 10 minutes, a point every ' + (pw.every_s || 10) + ' s: the battery\'s voltage (green)' + ((pw.h_ma || []).some((x) => x != null) ? ' and its current (blue, + charging)' : '') + '. Values the power chip cannot read are not shown. On the display: the Battery page.')]);
    const g = chart.getContext('2d'), W = 640, H = 240, n = 60;
    g.fillStyle = '#161b22'; g.fillRect(0, 0, W, H);
    g.strokeStyle = '#262c37'; g.lineWidth = 1;
    for (let k = 1; k < 4; k++) { g.beginPath(); g.moveTo(10, H * k / 4); g.lineTo(W - 10, H * k / 4); g.stroke(); }
    const line = (arr, col, lo, hi) => {
      g.strokeStyle = col; g.lineWidth = 3; g.beginPath();
      let first = true;
      arr.forEach((y, i) => { if (y == null || (col === '#3fb950' && !y)) return; const x = 10 + (n - arr.length + i) * (W - 20) / (n - 1), yy = H - 14 - (y - lo) * (H - 28) / (hi - lo || 1); if (first) g.moveTo(x, yy); else g.lineTo(x, yy); first = false; });
      g.stroke();
    };
    const span = (arr, min) => { const a = arr.filter((x) => x != null && x !== 0); if (!a.length) return null; let lo = Math.min(...a), hi = Math.max(...a); if (hi - lo < min) { const m = (hi + lo) / 2; lo = m - min / 2; hi = m + min / 2; } return [lo, hi]; };
    const sv = span(pw.h_mv || [], 40), sa = span(pw.h_ma || [], 20);
    if (sv) line(pw.h_mv, '#3fb950', sv[0], sv[1]);
    if (sa) line(pw.h_ma, '#58a6ff', sa[0], sa[1]);
    if (!sv) { g.fillStyle = '#8b94a3'; g.font = '600 22px system-ui, sans-serif'; g.textAlign = 'center'; g.fillText('Gathering: a point every 10 s', W / 2, H / 2); }
  }
  async function core2Refresh(ctx) {
    core2Battery(ctx);
    const st = await api('/m/screen/x/screens_status').catch(() => null);
    if (!st || !ctx.c2) return;
    const sig = JSON.stringify(st);
    if (ctx.c2Sig === sig) return;
    ctx.c2Sig = sig;
    clear(ctx.c2);
    const list = (st.list || []).map((s) => h('div.c2-scr', h('b', s.name || s.id), h('span.dim', s.widgets + ' widget' + (s.widgets === 1 ? '' : 's'))));
    add(ctx.c2, h('div.grid.g2',
      h('div.card', h('h2', icon('tv'), 'From ZIGMon', h('span.right', badge(st.have ? 'rev ' + st.rev : 'none yet', st.have ? 'ok' : 'plain'))),
        st.have ? kv([['Screens', String(st.screens)], ['Showing now', String(st.showing)], ['Taps that ran an item', String(st.presses || 0)],
          ['On the display', st.shown ? h('span', badge('shown', 'ok')) : h('span', badge('hidden: "zigmon" is not in its pages', 'warn'))]])
          : h('div.help', 'Lay them out in ZIGMon \u2192 the gateway \u2192 Display; they arrive here by themselves (' + (st.w || 320) + ' \u00d7 ' + (st.h || 240) + ', touch).')),
      h('div.card', h('h2', icon('grid'), 'Screens', h('span.right.dim.small', 'as ZIGMon sent them')),
        list.length ? h('div.c2-scrs', list) : h('div.dim', 'No screens yet'),
        h('div.help', 'On the display: tap a widget that shows an item to run it (hold one that asks to be held); X and Y sit in the top row; swipe or tap the arrows for the next screen.'))));
  }
  // (screen 1.4.0) the Core2's settings: the Pi's page (displaySettings) with its own pictures, 0 or 180 degrees, the
  // "ZIGMon screens" switch over the pages, the power button, the screen lock
  function core2Settings(page, ctx, fields) {
    displaySettings(page, ctx, fields, {
      mod: 'screen', slot: 'c2Set', defs: C2_SCREENS, shot: c2Shot, poke: 'touch',
      known: ['pin_lock', 'power_key', 'buzz', 'vib_strength', 'imu_wake', 'save_power'],
      saved: () => { ctx.c2Sig = ''; core2Refresh(ctx); },
      dimHelp: ' Dimmed or dark, a screen lock (below) engages.',
      orient: (P, keys) => {
        if (!keys.has('rotation')) return null;
        const rots = h('div.pa-rots.c2-rots');
        const drawRots = () => {
          clear(rots);
          for (const r of ['0', '180']) {
            const pic = c2Shot('home', 0.4);
            if (r === '180') pic.style.transform = 'rotate(180deg)';
            add(rots, h('button.pa-rot' + (String(P.v.rotation || '0') === r ? '.on' : ''), { type: 'button', 'data-rot': r,
              onclick: () => { P.preview({ rotation: +r }); P.save({ rotation: r }); drawRots(); } },
            pic, h('span', r === '0' ? 'Landscape (0\u00b0)' : 'Upside down (180\u00b0)')));
          }
        };
        drawRots();
        return h('div.card.pa-card', h('h2', icon('monitor'), 'Orientation'), rots,
          h('div.help', 'Upside down: the USB socket on top. The touch and the three buttons under the display follow the picture (the one on your left stays "previous").'));
      },
      screensTop: (P) => {
        const zSw = h('input', { type: 'checkbox', checked: P.list().includes('zigmon'), 'data-key': 'zigmon_on' });
        P.onList = (l) => { zSw.checked = l.includes('zigmon'); };
        zSw.addEventListener('change', () => {
          const l = P.list();
          if (zSw.checked && !l.includes('zigmon')) { const d = l.indexOf('deck'); l.splice(d >= 0 ? d + 1 : l.length, 0, 'zigmon'); }
          else if (!zSw.checked) { if (l.length <= 1) { zSw.checked = true; toast('At least one screen stays', 'warn'); return; } l.splice(l.indexOf('zigmon'), 1); }
          P.save({ screens: l.join(',') });
          P.redrawGrid();
        });
        return h('div.pa-row.pa-sil', h('label.switch', zSw), h('div', h('b', 'ZIGMon screens'),
          h('div.help', 'The screens laid out in ZIGMon (the gateway \u2192 Display) among these pages; a tap on a widget runs its item.')));
      },
      timingMore: (P, keys) => {
        const sw = (key, title, help) => h('div.pa-row.pa-sil', h('label.switch', h('input', { type: 'checkbox', checked: !!P.v[key], 'data-key': key,
          onchange: (e) => { const o = {}; o[key] = e.target.checked; P.save(o); } })), h('div', h('b', title), h('div.help', help)));
        return [keys.has('power_key') ? sw('power_key', 'Power button sleeps the display', 'A short press of the power button (left side) puts the display to sleep (dark: a screen lock engages), another wakes it. Held 6 s it still powers off.') : null,
          // (screen 1.5.0) only when the Core2's IMU answered (the module leaves the setting out otherwise)
          keys.has('save_power') ? sw('save_power', 'Save power while the display is dark', 'The CPU runs at 80 MHz instead of 240 while the display is dark; Wi-Fi, HTTPS, ZIGMon and the touch keep working, and it is at full speed again at once when the display lights up, a sound plays or a recording runs. The Battery card below shows the draw.') : null,
          keys.has('imu_wake') ? sw('imu_wake', 'Pick up / shake wakes the display', 'While the display is dark, picking the Core2 up or shaking it wakes it, as a touch does (a screen lock stays locked). The ' + (P.v.imu || 'IMU') + ' is read 10 times a second only while the display is dark.') : null,
          keys.has('buzz') ? sw('buzz', 'Touch vibration', 'A short pulse of the vibration motor when a button or a tile is pressed; two when a hold fires.') : null,
          keys.has('vib_strength') ? P.slider('vib_strength', 'Vibration strength', 'bell', 1, 100, ' %', 'vibrate', 'Felt on the Core2 while you drag; saved when you let go. 1 % = 2.5 V on the motor (gentle), 100 % = 3.3 V.') : null];
      },
      cards: (P, keys) => keys.has('pin_lock') ? c2LockCard(P) : null,
    });
    const b = ctx.c2Set.modeBadge;
    if (b) api('/m/screen/x/power').then((pw) => { clear(b); add(b, badge(pw.pmic && pw.pmic !== 'none' ? 'Power chip ' + pw.pmic : 'No power chip', pw.pmic && pw.pmic !== 'none' ? 'ok' : 'warn')); }).catch(() => {});
  }
  // (screen 1.4.0) the Core2's screen lock with a PIN: on or off, whether a PIN is set, the wrong tries; the switch (off
  // needs no PIN here: the administrator's) and the removal of a forgotten PIN. The PIN itself is set on the display,
  // never seen here.
  function c2LockCard(P) {
    const box = h('div.card.pa-card.pa-wide.c2-lock');
    const draw = async () => {
      const st = await api('/m/screen/x/pin_status').catch(() => null);
      clear(box);
      add(box, h('h2', icon('lock'), 'Screen lock', h('span.right', st ? badge(st.engaged ? (st.locked ? 'locked now' : 'on') : 'off', st.engaged ? (st.locked ? 'warn' : 'ok') : 'plain') : null)));
      if (!st) { add(box, h('div.dim', 'Its state is not known')); return; }
      // (1.16.1) the PIN set here too (typed twice): with none set, the switch asks for one instead of doing nothing
      const setPin = (thenOn) => new Promise((resolve) => {
        openSheet((p, close) => {
          const a = h('input.c2-pin', { type: 'password', inputmode: 'numeric', autocomplete: 'new-password', maxlength: 8, placeholder: '4-8 digits', 'data-key': 'pin1' });
          const b = h('input.c2-pin', { type: 'password', inputmode: 'numeric', autocomplete: 'new-password', maxlength: 8, placeholder: 'the same again', 'data-key': 'pin2' });
          const msg = h('div.help');
          const ok = h('button.primary', { 'data-act': 'pin_save' }, 'Set PIN');
          const done = (v) => { a.value = ''; b.value = ''; close(); resolve(v); };
          ok.addEventListener('click', () => withBusy(ok, async () => {
            if (!/^[0-9]{4,8}$/.test(a.value)) { msg.textContent = 'The PIN is 4 to 8 digits.'; return; }
            if (a.value !== b.value) { msg.textContent = 'The two do not match.'; b.value = ''; b.focus(); return; }
            await api('/m/screen/x/pin_set', { pin: a.value });
            P.v.pin_lock = true;
            toast(thenOn ? 'The screen lock is on: it locks when the display sleeps' : 'The screen PIN is set', 'ok');
            done(true);
          }));
          add(p, [h('h2', st.pin_set ? 'Change the screen PIN' : 'Set a screen PIN'),
            h('p.lead', 'Typed on the display to unlock it once it has slept. Only a salted hash of it is kept on the gateway; this page does not keep it.'),
            h('label.field', h('span', 'PIN'), a), h('label.field', h('span', 'Again'), b), msg,
            h('div.actions', h('button', { onclick: () => done(false) }, 'Cancel'), ok)]);
          setTimeout(() => a.focus(), 50);
        });
      });
      const sw = h('input', { type: 'checkbox', checked: !!st.pin_lock, 'data-key': 'pin_lock' });
      sw.addEventListener('change', async () => {
        const want = sw.checked;
        if (want && !st.pin_set) { await setPin(true); draw(); return; }
        try {
          await api('/m/screen/settings', { pin_lock: want });
          P.v.pin_lock = want;
          toast(want ? 'The screen lock is on: it locks when the display sleeps' : 'The screen lock is off (its PIN is kept)', 'ok');
        } catch (e) { toast(String(e.message || e), 'crit'); }
        draw();
      });
      const rm = h('button.danger', { disabled: !st.pin_set, 'data-act': 'pin_remove', onclick: async () => {
        if (!await confirmSheet('Remove the screen PIN?', 'The display unlocks and its lock switches off. A new PIN is set on the display itself.', 'Remove PIN', 'danger')) return;
        withBusy(rm, async () => { await api('/m/screen/x/pin_remove', {}); P.v.pin_lock = false; toast('The screen PIN is removed', 'ok'); draw(); });
      } }, icon('trash'), 'Remove PIN');
      const rows = [['PIN', st.pin_set ? h('span', badge('set', 'ok'), ' only its salted hash is kept') : badge('not set', 'plain')],
        ['Wrong tries in a row', String(st.wrong_tries || 0)]];
      if (st.wait_s) rows.push(['Keypad waits', st.wait_s + ' s more']);
      const setBtn = h('button', { 'data-act': 'pin_set', onclick: async () => { await setPin(false); draw(); } }, icon('lock'), st.pin_set ? 'Change PIN' : 'Set PIN');
      add(box, [
        h('div.pa-row.pa-sil', h('label.switch', sw), h('div', h('b', 'Lock with a PIN'),
          h('div.help', st.pin_set ? 'Once the display dims or goes dark, it locks: a tap wakes it, the next asks the PIN. Off keeps the PIN for later.'
            : 'Switch it on to set a PIN (here, or on the display: its Gateway page \u2192 Screen lock).'))),
        kv(rows),
        h('div.help', 'Set or change the PIN here or on the display; only its salted hash is kept, never shown. A forgotten PIN: remove it here.'),
        h('div.card-foot', setBtn, rm)]);
    };
    draw();
    return box;
  }
  // the badge on the Brightness card: how the brightness is made
  function paModeBadge(ctx, st) {
    const b = ctx.paSet && ctx.paSet.modeBadge;
    if (!b || !st) return;
    const m = st.backlight_mode || (st.pwm ? 'pwm' : 'onoff');
    clear(b);
    add(b, m === 'pwm' ? badge('Hardware PWM', 'ok') : m === 'soft' ? badge('Software PWM', 'info') : m === 'onoff' ? badge('On / off only', 'warn') : badge('Display off', 'plain'));
    b.title = st.pwm_problem || '';
  }
  function tiPage(page, ctx) {
    ctx.ti = ctx.ti || {};
    ctx.tiUi = null;
    ctx.tiTop = h('div.ti-top-w');
    add(page, ctx.tiTop);
    tiRefresh(ctx, true);
  }
  async function tiRefresh(ctx) {
    const md = await api('/m/tiradio/x/status').catch(() => null);
    if (!md || ctx.token !== S.pageToken) return;
    ctx.ti.md = md;
    tiDraw(ctx);
  }
  async function tiPost(ctx, call, body, btn, what) {
    ctx.ti.busy = true;
    try {
      await withBusy(btn, async () => { ctx.ti.md = await api('/m/tiradio/x/' + call, body); toast(what, 'ok'); });
    } catch (e) { /* withBusy showed it */ }
    ctx.ti.busy = false;
    setTimeout(() => tiRefresh(ctx), 500);
  }
  const tiPins = (md, mode) => (((md || {}).github || {}).images || []).filter((x) => x.mode === mode)
    .sort((a, b) => (a.variant ? 1 : 0) - (b.variant ? 1 : 0));
  function tiDraw(ctx) {
    const md = ctx.ti.md;
    if (!md || !ctx.tiTop) return;
    if (!ctx.tiUi) {
      const ui = ctx.tiUi = {};
      clear(ctx.tiTop);
      // the hero: what runs
      ui.badge = h('span.badge.plain');
      ui.note = h('div.efr-note');
      ui.kv = liveKv([['chip', 'Chip'], ['ieee', 'IEEE address'], ['runs', 'Runs'], ['image', 'Image'], ['fp', 'Fingerprint'], ['looked', 'Looked at']]);
      ui.check = h('button', { onclick: (e) => tiPost(ctx, 'check', {}, e.currentTarget, 'Looking at the radio again') }, icon('refresh'), 'Check again');
      ui.reset = h('button.hide-phone', { onclick: (e) => tiPost(ctx, 'reset', {}, e.currentTarget, 'The radio was reset') }, icon('power'), 'Reset radio');
      const hero = h('div.card.ti-hero', h('h2', icon('radio'), 'TI CC2652P', h('span.right', ui.badge)), ui.note, ui.kv.el,
        foot(h('div.help', 'While this module is off, the radio is held in reset, quiet. Its bootloader is in ROM: a failed install can always be done again.'),
          h('div.row', ui.reset, ui.check)));
      // the install going on
      ui.prog = h('div.card.ti-prog', { hidden: true });
      ui.progT = h('div.ti-prog-t');
      ui.progBar = h('i');
      ui.progS = h('div.dim.small');
      add(ui.prog, [ui.progT, h('div.ti-meter', ui.progBar), ui.progS]);
      // the two modes, side by side
      ui.modes = {};
      const tiles = ['coordinator', 'router', 'thread_rcp', 'zigmon'].map((id) => {
        const t = TI_MODE[id];
        const pill = h('span.badge.ok', { hidden: true }, 'this mode');
        const sub = h('div.ti-mode-sub');
        const btn = h('button.primary', { onclick: () => tiModeSheet(ctx, id) }, icon('radio'), h('span', 'Switch'));
        const tile = h('div.card.ti-mode', h('div.ti-mode-h', h('span.ti-mode-ic', icon(t.icon)), h('div', h('h2', t.name), h('div.dim.small', t.lead)), pill),
          sub, foot(h('div.grow'), btn));
        ui.modes[id] = { tile, pill, sub, btn };
        return tile;
      });
      // the coordinator's bridge
      ui.br = h('div.card.ti-bridge', { hidden: true });
      ui.brKv = liveKv([['url', 'Address'], ['client', 'Client'], ['allow', 'Allowed'], ['frames', 'Frames'], ['bytes', 'Bytes']]);
      ui.brUrl = h('code.ti-url');
      const copy = h('button.small', { onclick: () => copyText(ui.brCfg.textContent, 'The Zigbee2MQTT settings') }, icon('copy'), 'Copy');
      ui.brCfg = h('pre.ti-cfg');
      ui.brH = h('h2', icon('link'), h('span', 'The coordinator on the network'));
      ui.brSub = h('div.sub-h', 'Zigbee2MQTT (configuration.yaml)');
      add(ui.br, [ui.brH, ui.brKv.el, ui.brSub, ui.brCfg,
        foot(h('div.help', 'One client at a time, from the addresses in Settings (Who may connect). Zigbee2MQTT keeps a backup of the network: '
          + 'after a new coordinator image it puts the network back.'), copy)]);
      add(ctx.tiTop, [h('div.grid.g2', hero, ui.prog), section('Mode'), h('div.grid.g2', tiles), ui.br]);
    }
    const ui = ctx.tiUi;
    const [kind, word] = TI_STATE[md.state] || ['plain', md.state];
    ui.badge.className = 'badge ' + kind;
    setText(ui.badge, word);
    setText(ui.note, md.note || '');
    const c = md.chip || {};
    ui.kv.set('chip', c.name ? c.name + ' · ' + c.flash_kb + ' KB flash' : '');
    ui.kv.set('ieee', c.ieee || '');
    ui.kv.set('runs', md.znp ? md.znp + ' (answers as a coordinator)' : md.rcp ? 'OpenThread RCP ' + md.rcp : md.found === 'silent' ? 'an image that says nothing over the UART (a router)'
      : md.found === 'empty' ? 'nothing: the flash is empty' : md.found === 'nothing' && md.state !== 'looking' ? 'nothing answers' : '');
    const inst = md.installed || {};
    ui.kv.set('image', md.image || (inst.product ? inst.product + (inst.version ? ' ' + inst.version : '') + (inst.variant_label ? ' (' + inst.variant_label + ')' : '') : ''));
    ui.kv.set('fp', md.fingerprint ? md.fingerprint + ' (the first 64 KB\'s CRC-32)' : '');
    ui.kv.set('looked', md.looked_at ? ago(md.looked_at) : '');
    const flashing = md.state === 'flashing';
    ui.check.disabled = ui.reset.disabled = flashing || md.state === 'looking';
    // the install
    const f = md.install || {};
    showEl(ui.prog, flashing || !!f.at);
    if (flashing) {
      const pct = f.total ? Math.round(f.sent * 100 / f.total) : 0;
      setText(ui.progT, 'Installing ' + (f.label || 'an image') + ' · ' + (f.phase || '') + (f.phase === 'writing' ? ' ' + pct + '%' : ''));
      ui.progBar.style.width = (f.phase === 'writing' ? pct : f.phase === 'erasing' ? 3 : 100) + '%';
      ui.progBar.className = '';
      setText(ui.progS, 'From ' + (f.source || '?') + '. The bootloader erases the flash, writes the image and checks its CRC-32; then the radio is looked at again.');
    } else if (f.at) {
      setText(ui.progT, (f.ok ? 'Installed: ' : 'The install failed: ') + (f.label || ''));
      ui.progBar.style.width = '100%';
      ui.progBar.className = f.ok ? 'ok' : 'crit';
      setText(ui.progS, (f.result || '') + ' · ' + ago(f.at));
    }
    // the modes
    for (const id of ['coordinator', 'router', 'thread_rcp', 'zigmon']) {
      const m = ui.modes[id], cur = md.mode === id;
      m.tile.classList.toggle('cur', cur);
      showEl(m.pill, cur);
      const pins = tiPins(md, id);
      setText(m.sub, (cur ? (md.state === 'running' ? 'Runs now.' : md.state === 'needs_image' ? 'Wanted, but another image runs: install it.' : '') + ' ' : '') +
        (pins.length ? 'Pinned on GitHub: ' + pins.map((x) => x.version + (x.variant ? ' (' + (x.variant_label || x.variant) + ')' : '')).join(', ') + '.'
          : 'Its image: from GitHub (Check GitHub in the switch) or uploaded (.bin or .hex).'));
      m.btn.lastChild.textContent = cur ? 'Install' : 'Switch';
      if (id === 'zigmon' && cur && md.state === 'running') setText(m.sub, 'Runs now: its features on the ZIGMon radio page (#/m/efr32radio).');
      m.btn.disabled = flashing;
    }
    // the bridge
    const br = md.bridge || {};
    const bridged = md.mode === 'coordinator' || md.mode === 'thread_rcp', thread = md.mode === 'thread_rcp';
    showEl(ui.br, bridged);
    if (bridged) {
      const url = 'tcp://' + location.hostname + ':' + (br.port || (thread ? br.port_thread || 6639 : br.port_zigbee || 6638));
      setText(ui.brH.lastChild, thread ? 'The Thread RCP on the network' : 'The coordinator on the network');
      setText(ui.brSub, thread ? 'OpenThread border router (on the host)' : 'Zigbee2MQTT (configuration.yaml)');
      ui.brKv.set('url', url + (br.listening ? '' : ' (not listening)'));
      ui.brKv.set('client', br.client ? br.client.ip + ' · since ' + ago(br.client.since) : 'none');
      ui.brKv.set('allow', br.allow || 'nobody yet - set Who may connect below');
      const fr = br.frames || {}, a = fr.from_radio || {}, b = fr.to_radio || {};
      ui.brKv.set('frames', fr.kind === 'hdlc' ? 'from the radio ' + (a.frames || 0) + ' · to it ' + (b.frames || 0) : fr.kind === 'znp' ? 'from the radio ' + (a.frames || 0) + ' (' + (a.srsp || 0) + ' answers, ' + (a.areq || 0) + ' events' + (a.bad ? ', ' + a.bad + ' bad' : '') +
        ') · to it ' + (b.frames || 0) : '');
      const s = br.stats || {};
      ui.brKv.set('bytes', s.to_client !== undefined ? bytes(s.to_client || 0) + ' to the client · ' + bytes(s.to_radio || 0) + ' to the radio' : '');
      setText(ui.brCfg, thread ? 'socat -d pty,raw,echo=0,link=/tmp/ttyTI ' + url.replace('tcp://', 'tcp:') + '\notbr-agent -I wpan0 -B eth0 \'spinel+hdlc+uart:///tmp/ttyTI?uart-baudrate=460800\''
        : 'serial:\n  port: ' + url + '\n  adapter: zstack\n  baudrate: 115200\n  rtscts: false');
    }
  }
  // the switch / install: where the image comes from, the typed confirm
  function tiModeSheet(ctx, id) {
    const md = ctx.ti.md || {}, t = TI_MODE[id];
    openSheet((p, close) => {
      const pins = tiPins(md, id);
      const srcs = [['github', 'From GitHub (pinned)'], ['upload', 'Upload a .bin or .hex'], ['none', 'Already installed']];
      let src = 'github', variant = (pins[0] && pins[0].variant) || '', buf = null, fname = '';
      const varBox = h('div.efr-variants');
      const showVariants = () => {
        clear(varBox);
        if (src !== 'github' || pins.length < 2) return;
        const vseg = segmented(pins.map((x) => [x.variant || '', [h('span.seg-main', x.variant ? (x.variant_label || x.variant) : 'Standard'),
          h('span.seg-sub', x.product + ' ' + x.version)]]), variant, (v) => { variant = v; });
        add(varBox, [h('div.sub-h', 'Build'), vseg.el]);
      };
      const ghNote = h('div.help');
      const ghCheck = h('button.small', { onclick: (e) => withBusy(e.currentTarget, async () => {
        ctx.ti.md = await api('/m/tiradio/x/github_check', {});
        toast('Looking at the signed release', 'ok');
        setTimeout(async () => { await tiRefresh(ctx); close(); tiModeSheet(ctx, id); }, 6000);
      }) }, icon('refresh'), 'Check GitHub');
      const gh = md.github || {};
      setText(ghNote, !gh.enabled ? 'Updates from GitHub are off (Firmware page): switch them on, or upload the image.'
        : gh.error ? 'GitHub: ' + gh.error : !gh.known ? 'Not looked at yet: Check GitHub.' : pins.length ? '' : 'The signed release pins no ' + t.name.toLowerCase() + ' image for this board.');
      const conf = textIn('', { autocomplete: 'off', placeholder: md.confirm || 'REPLACE', 'aria-label': 'Type REPLACE' });
      const inp = h('input', { type: 'file', accept: '.bin,.hex', hidden: true });
      const fileInfo = h('div.fw-detail');
      const zone = h('label.fw-drop', icon('upload'), h('div.t', 'Choose the image'), h('div.s', 'A whole-flash .bin (352 KB) or Koenkk\'s .hex for the CC2652P (CC1352P2_CC2652P_launchpad)'), inp);
      const upBox = h('div', zone, fileInfo);
      const help = h('div.help');
      const ghBox = h('div', varBox, h('div.row', ghNote, h('div.grow'), ghCheck));
      const showSrc = () => {
        showEl(upBox, src === 'upload');
        showEl(ghBox, src === 'github');
        setText(help, src === 'github' ? 'The gateway fetches the image pinned in the signed release, checks its size and SHA-256, then installs it.'
          : src === 'upload' ? 'Checked before anything is erased: it must be a CC26xx program whose CCFG keeps the bootloader and its backdoor on.'
          : 'Nothing is written: the gateway only looks at the radio again in this mode.');
      };
      const seg = segmented(srcs, src, (v) => { src = v; showVariants(); showSrc(); });
      inp.addEventListener('change', async () => {
        const f = inp.files[0];
        if (!f) return;
        buf = new Uint8Array(await f.arrayBuffer());
        fname = f.name;
        clear(fileInfo);
        const isHex = buf[0] === 0x3A, ok = isHex || (buf.length >= 64 && (buf[3] & 0xF0) === 0x20);
        if (!ok || buf.length > 600 * 1024) { buf = null; add(fileInfo, banner('crit', 'alert', h('b', f.name + ': not an image for the CC2652P'), h('div', 'A .bin starting with its vector table, or an Intel .hex.'))); return; }
        add(fileInfo, kv([['File', f.name], ['Size', bytes(buf.length)], ['Kind', isHex ? 'Intel hex (converted on the gateway)' : 'binary']]));
      });
      const go = h('button.primary', { onclick: async () => {
        if (src !== 'none' && conf.value.trim() !== (md.confirm || 'REPLACE')) { toast('Type ' + (md.confirm || 'REPLACE') + ' to confirm', 'warn'); conf.focus(); return; }
        if (src === 'upload' && !buf) { toast('Choose the image first', 'warn'); return; }
        if (src === 'github' && !pins.length) { toast('No pinned image: Check GitHub, or upload one', 'warn'); return; }
        await withBusy(go, async () => {
          if (src === 'upload') {
            try {
              const b = await api('/m/tiradio/x/upload_begin', { size: buf.length, name: fname });
              const chunk = b.chunk || 4096;
              for (let o = 0; o < buf.length; o += chunk) {
                const part = buf.subarray(o, Math.min(buf.length, o + chunk));
                let s = '';
                for (let i = 0; i < part.length; i++) s += String.fromCharCode(part[i]);
                await api('/m/tiradio/x/upload_chunk', { offset: o, data: btoa(s) });
                go.lastChild.textContent = 'Uploading ' + Math.round((o + part.length) * 100 / buf.length) + '%';
              }
            } catch (e) { api('/m/tiradio/x/upload_cancel', {}).catch(() => {}); throw e; }
          }
          ctx.ti.md = await api('/m/tiradio/x/mode_set', Object.assign({ mode: id, source: src, confirm: conf.value.trim() }, src === 'github' && variant ? { variant } : {}));
          toast(src === 'none' ? 'The mode is ' + t.name.toLowerCase() : 'Installing the ' + t.name.toLowerCase() + ' image', 'ok');
          close();
        });
        tiRefresh(ctx);
      } }, icon('radio'), h('span', md.mode === id ? 'Install' : 'Switch'));
      const warn = md.mode === 'coordinator' && md.state === 'running'
        ? banner('warn', 'alert', h('b', 'Before you install: '), 'the coordinator\'s network lives in its flash and is erased. Zigbee2MQTT restores it from its coordinator backup when it connects again; stop Zigbee2MQTT first.')
        : null;
      add(p, [h('h2', (md.mode === id ? 'Install the ' : 'Switch to the ') + t.name.toLowerCase()), h('p.lead', t.lead),
        h('div.sub-h', 'The image'), seg.el, ghBox, help, upBox, warn, fld('Type ' + (md.confirm || 'REPLACE') + ' to confirm', conf),
        h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
      showVariants();
      showSrc();
    });
  }
  function efrPage(page, ctx) {
    ctx.efr = ctx.efr || {};
    ctx.efrUi = null;
    ctx.efrTop = h('div.efr-top-w');
    ctx.efrSpec = h('div.card.efr-spec');
    ctx.efrSpecSec = h('div.efr-spec-sec', { hidden: true }, section('2.4 GHz spectrum', h('span.dim.small.hide-phone', '2400 - 2483 MHz')), ctx.efrSpec);
    add(page, [ctx.efrTop, ctx.efrSpecSec]);
    efrRefresh(ctx, true);
  }
  const efrModeOf = (ctx) => (ctx.efr.md && ctx.efr.md.mode) || (ctx.efr.st && ctx.efr.st.mode) || 'zigmon';
  // (1.9.0) the SLZB-06U: its CC2652P on this same page - the same cards, the chip's own words (the EFR32's unchanged)
  let efrTI = false;
  const EC = () => (efrTI ? 'CC2652P' : 'EFR32');
  const EBL = () => (efrTI ? 'the TI ROM bootloader (in the chip: never written)' : 'the Gecko bootloader (never written)');
  const EIMG = () => (efrTI ? '.hex' : '.gbl');
  const EBOARD = () => (efrTI ? 'the CC2652P of the SLZB-06U' : 'the EFR32MG26 of the SLZB-06Mg26');
  async function efrRefresh(ctx, force) {
    const [st, fw, md] = await Promise.all([api('/m/efr32radio/x/status').catch(() => null), api('/m/efr32radio/x/fw').catch(() => null),
      api('/m/efr32radio/x/mode').catch(() => null)]);
    if (!st || ctx.token !== S.pageToken) return;
    ctx.efr.st = st;
    efrTI = st.chip === 'cc2652p';
    if (fw) ctx.efr.fw = fw;
    if (md) ctx.efr.md = md;
    const mode = efrModeOf(ctx);
    const on = !!(ctx.d.settings || {}).spectrum;
    if (mode === 'zigmon' && on && st.state === 'ready') ctx.efr.sp = await api('/m/efr32radio/x/spectrum').catch(() => ctx.efr.sp);
    // the router: what its console said (read from memory: cheap); a fresh read of the router asked every 45 s while the page is open
    // (1.10.0) ZIGMon's map: the coordinator's neighbourhood; (1.10.1) the CC2652P router's too (its console silent: the cards from it)
    if (mode === 'zigbee_ncp' || (mode === 'zigbee_router' && efrTI)) ctx.efr.ar = await api('/m/efr32radio/x/around').catch(() => ctx.efr.ar);
    if (mode === 'zigbee_router') {
      const now = Date.now();
      if (st.state === 'router' && (!ctx.efr.rtAsk || now - ctx.efr.rtAsk > 45000)) {
        ctx.efr.rtAsk = now;
        api('/m/efr32radio/x/router_refresh', {}).catch(() => null);
      }
      ctx.efr.rt = await api('/m/efr32radio/x/router').catch(() => ctx.efr.rt);
    }
    if (ctx.token !== S.pageToken) return;
    // (1.3.0) the cards are built once; each poll patches their values in place (typing, selecting and copying go on)
    efrDraw(ctx);
    if (mode === 'zigmon' && (force || (!interacting(ctx) && $('#sheet').hidden && !ctx.efr.busy))) efrDrawSpec(ctx);
  }
  // ---- live values: set only what changed, so a selection or a focused field is never replaced ----
  const setText = (el, t) => patch(el, t === undefined || t === null ? '' : String(t));
  function showEl(el, on) { if (el.hidden === !!on) el.hidden = !on; }
  // a kv list whose rows stay: rows[key] = [dt, dd]; empty values hide the row
  function liveKv(keys) {
    const dl = h('dl.kv'), rows = {};
    for (const [k, label] of keys) { const dt = h('dt', label), dd = h('dd'); rows[k] = [dt, dd]; add(dl, [dt, dd]); }
    return { el: dl, set(k, v) { const r = rows[k]; if (!r) return; const empty = v === undefined || v === null || v === ''; r[0].hidden = r[1].hidden = empty; if (!empty) setText(r[1], v); } };
  }
  function efrDraw(ctx) {
    const st = ctx.efr.st;
    if (!st || !ctx.efrTop) return;
    const mode = efrModeOf(ctx);
    if (!ctx.efrUi) {
      const ui = ctx.efrUi = {};
      clear(ctx.efrTop);
      ui.pZig = h('div.grid.g2.efr-top', efrStatusCard(ctx, ui), efrDiagCard(ctx, ui));
      ui.pRouter = h('div.efr-panel', { hidden: true }, efrRouterCards(ctx, ui));
      ui.pBridge = h('div.efr-panel', { hidden: true }, efrBridgeCard(ctx, ui), efrBridgeLookCard(ui));
      ui.pAround = h('div.efr-panel', { hidden: true }, efrAroundCards(ctx, ui));   // (1.10.0) the coordinator's neighbourhood
      // (1.10.1) the SLZB-06U's router: always the EFR32's cards - its console silent, what ZIGMon's map knows fills them
      add(ctx.efrTop, [efrModeCard(ctx, ui), ui.pZig, ui.pRouter, ui.pBridge, ui.pAround, efrFwCard(ctx, ui)]);
    }
    const ui = ctx.efrUi;
    // only what belongs to the mode
    showEl(ui.pZig, mode === 'zigmon');
    showEl(ui.pRouter, mode === 'zigbee_router');
    showEl(ui.pBridge, mode === 'zigbee_ncp' || mode === 'thread_rcp');
    showEl(ui.pAround, mode === 'zigbee_ncp');
    showEl(ctx.efrSpecSec, mode === 'zigmon');
    efrPatchMode(ctx, ctx.efr.md);
    if (mode === 'zigmon') {
      efrPatchStatus(ctx, st);
      efrPatchDiag(ctx, st);
    } else if (mode === 'zigbee_router') {
      efrPatchRouter(ctx, st, ctx.efr.md, efrTI ? efrRouterFromMap(ctx.efr.rt, ctx.efr.ar, ctx.efr.md) : ctx.efr.rt);
    } else {
      efrPatchBridge(ctx, ctx.efr.md);
      if (mode === 'zigbee_ncp') efrPatchAround(ctx, ctx.efr.ar);
    }
    efrPatchFw(ctx, st, ctx.efr.fw);
    efrDrawSettings(ctx);
  }
  function efrStatusCard(ctx, ui) {
    ui.badge = h('span.badge.plain');
    ui.note = h('div.efr-note');
    ui.kv = liveKv([['runs', 'Runs'], ['bl', 'Bootloader'], ['temp', 'Temperature'], ['tx', 'TX power'], ['up', 'Up'], ['pins', 'UART pins'],
      ['can', 'Can'], ['radio', 'Radio'], ['crash', 'Last crash'], ['ble', 'BLE'], ['rx', 'Received'], ['link', 'Link']]);
    ui.check = h('button', { onclick: (e) => efrPost(ctx, 'check', {}, e.currentTarget, 'Checking the ' + EC() + ' again') }, icon('refresh'), 'Check again');
    ui.blb = h('button.hide-phone', { hidden: efrTI, onclick: (e) => efrPost(ctx, 'bootloader', {}, e.currentTarget, 'Reading the bootloader') }, icon('chip'), 'Bootloader version');
    const chipName = (ctx.efr.st && ctx.efr.st.chip === 'cc2652p') ? 'CC2652P' : 'EFR32MG26';
    return h('div.card.efr-status', h('h2', icon('radio'), chipName, h('span.right', ui.badge)), ui.note, ui.kv.el,
      foot(h('div.help', 'While this module is off, the ' + EC() + ' is held in reset, quiet.'), h('div.row', ui.blb, ui.check)));
  }
  function efrPatchStatus(ctx, st) {
    const ui = ctx.efrUi, i = st.info || {}, have = !!st.have_info && !!st.info, sc = st.scanner || {}, c = st.counters || {};
    const [kind, word] = EFR_STATE[st.state] || ['plain', st.state];
    ui.badge.className = 'badge ' + kind;
    setText(ui.badge, word);
    setText(ui.note, st.note || '');
    const caps = (i.caps || []).map((x) => ({ ble_rx: 'BLE receive', ble_tx: 'BLE send', gfsk: 'GFSK', energy: 'energy scan', '250k': '250 kbps', '2m': '2 Mbps', flow: 'RTS/CTS', temp: 'temperature' })[x] || x);
    const r = i.radio, rx = i.rx;
    ui.kv.set('runs', st.firmware_label + (i.version ? ' ' + i.version : ''));
    ui.kv.set('bl', efrTI ? 'TI ROM bootloader (in the chip: never written)' : st.bootloader ? 'Gecko bootloader ' + st.bootloader : '');
    // nothing as if valid before the first status: TX power, uptime and the BLE numbers only from an INFO answer
    ui.kv.set('temp', have && i.temperature !== undefined ? fmtNum(i.temperature, 1) + ' °C' : '');
    ui.kv.set('tx', have ? (i.tx_power !== undefined ? fmtNum(i.tx_power, 1) + ' dBm' : 'not set') : '');
    ui.kv.set('up', have && i.uptime !== undefined ? dur(i.uptime) : '');
    ui.kv.set('pins', have && i.pins ? ['RX ' + i.pins.rx, 'TX ' + i.pins.tx, 'RTS ' + i.pins.rts, 'CTS ' + i.pins.cts].join(' · ') : '');
    ui.kv.set('can', caps.length ? caps.join(', ') : '');
    ui.kv.set('radio', have && r ? (r.rail_init ? 'set-up stopped at step ' + r.rail_init + (r.rail_init_step ? ' (' + r.rail_init_step + ')' : '') : 'RAIL up') + ' · ' + r.state + ' · RF path ' + r.rf_path +
      (r.pa_status ? ' · PA not configured (' + r.pa_status + ')' : '') + (r.hfxo_ready ? '' : ' · HFXO not ready') +
      (r.last_error_step ? ' · last error: ' + r.last_error_step + ' ' + efrStatus(r.last_error, r.last_error_name) : '') : '');
    ui.kv.set('crash', have && r && r.last_crash ? r.last_crash : '');   // (1.5.1) what ended the radio's run before this one
    ui.kv.set('ble', have ? Number(i.rx_adv || 0).toLocaleString() + ' adverts to the scanner · the ESP32\'s own scan ' + (sc.esp_scan ? 'on' : 'off') : '');
    ui.kv.set('rx', have && rx ? rx.packets + ' packets (' + rx.crc_failed + ' CRC failed, ' + rx.queue_lost + ' lost) · ' + rx.filtered + ' filtered, ' +
      rx.duplicates + ' repeats, ' + rx.not_adverts + ' not adverts · ' + rx.starts + ' RX starts, ' + rx.rail_events + ' radio events' : '');
    ui.kv.set('link', have ? (c.requests || 0) + ' requests, ' + (c.timeouts || 0) + ' unanswered' + (c.lost ? ', ' + c.lost + ' events lost' : '') +
      (c.boot_requests ? ' · at the start ' + c.boot_requests + ' (' + (c.boot_timeouts || 0) + ' while it booted)' : '') + (i.bad_frames ? ', ' + i.bad_frames + ' bad frames' : '') : '');
    ui.check.disabled = ui.blb.disabled = st.state === 'flashing';
  }
  // ---- (radio modes, PROTOCOL.md 14.8) ZIGMon radio, a Zigbee coordinator / router, a Thread RCP; the TCP bridge -----
  const MODE_IMG = { builtin: 'built in', pinned: 'pinned image (GitHub, SHA-256 checked)', upload: 'upload its .gbl' };
  const MODE_SHORT = { zigmon: 'ZIGMon radio', zigbee_ncp: 'Coordinator', zigbee_router: 'Router', thread_rcp: 'Thread RCP' };
  const MODE_NAME = { zigmon: 'ZIGMon radio', zigbee_ncp: 'the Zigbee coordinator', zigbee_router: 'the Zigbee router', thread_rcp: 'the Thread RCP' };
  function copyText(t, what) {
    const ok = () => toast(what + ' copied', 'ok');
    // (1.15.5) the old way too: the gateway's own certificate can leave the page without the clipboard API
    const old = () => {
      const ta = h('textarea', { style: 'position:fixed;left:-9999px;top:0', readonly: true });
      ta.value = t; document.body.appendChild(ta); ta.select();
      let done = false;
      try { done = document.execCommand('copy'); } catch (e) { done = false; }
      ta.remove();
      if (done) ok(); else toast('Select it and copy it by hand', 'warn');
    };
    if (navigator.clipboard && navigator.clipboard.writeText && window.isSecureContext !== false) navigator.clipboard.writeText(t).then(ok, old);
    else old();
  }
  function efrBridgeUrl(md) {
    const b = (md && md.bridge) || {};
    const port = b.port || ((md.modes || []).find((m) => m.id === md.mode) || {}).port || 6638;
    return 'tcp://' + location.hostname + ':' + port;
  }
  // (1.3.2) the radio modes' images ZIGMon offers (GET fw "offer_images"), kept from the last read: a build is told by them too
  let efrZigImgs = [];
  // (1.3.2) which build of its mode runs: what the last switch recorded (md.image), its variant also when the record lost it -
  // matched against the known images (GitHub's pins, ZIGMon's) by the SHA-256 when recorded, else by the file's name, else the
  // builder's name of a variant in the file ("..._zigbee_router_64children_8.0.3.0_115200.gbl"). known false: not recorded
  // (nothing installed through the gateway, or a record that names nothing) - no build is marked Installed then.
  function efrRunning(md) {
    const im = md && md.image;
    if (!im) return { known: false, variant: '', label: '', version: '', sha: '', product: '' };
    const all = efrPins(md, md.mode).concat(efrZigImgs.filter((x) => x.mode === md.mode));
    let variant = im.variant || '', label = im.variant ? im.variant_label || im.variant : '', version = im.version || '';
    const sha = (im.sha256 || '').toLowerCase(), f = im.file || '';
    let hit = sha ? all.find((x) => (x.sha256 || '').toLowerCase() === sha) : null;
    if (!hit && !sha && !variant && f) hit = all.find((x) => x.file && x.file === f) || all.find((x) => x.variant && new RegExp('[_-]' + x.variant + '([_.-]|$)').test(f));
    if (hit) { variant = hit.variant || ''; label = hit.variant ? hit.variant_label || hit.variant : ''; version = version || hit.version || ''; }
    if (!hit && !variant && f) {   // no image to match: the builder's name of a variant
      const fv = f.match(/_(?:zigbee_router|zigbee_ncp|openthread_rcp)_([a-z0-9_-]*[a-z][a-z0-9-]*)_\d/);
      if (fv && !/^\d+(\.\d+)*$/.test(fv[1])) { variant = label = fv[1]; }
    }
    if (!version) {
      const m = f.match(/_(\d+\.\d+\.\d+(?:\.\d+)?)(?:_[A-Za-z0-9-]+)*?_\d{5,7}\.gbl$/);
      if (m) version = m[1];
    }
    const known = !!(hit || variant || (im.build_known !== undefined ? im.build_known : (im.version || f || sha)));
    return { known, variant, label, version, sha, product: im.product || '' };
  }
  // The running mode's image in words: what the last switch installed (its pin, or the uploaded file's name), its build
  // ("EmberZNet router 8.0.3.0 (64 children)"), else the mode's product - and "build not recorded" when the mode has several
  // builds and which one runs is not known.
  function efrImageLabel(md) {
    const cur = ((md && md.modes) || []).find((m) => m.id === md.mode) || {};
    const run = efrRunning(md);
    const product = run.product || cur.product || cur.label || '';
    let version = run.version;
    if (!version && md && md.mode === 'zigbee_router' && md.detail && /EmberZNet ([\d.]+)/.test(md.detail)) version = RegExp.$1;
    const builds = efrPins(md, md.mode).length > 1 || efrZigImgs.some((x) => x.mode === md.mode && x.variant);
    return product + (version ? ' ' + version : '') + (run.label ? ' (' + run.label + ')' : !run.known && builds ? ' (build not recorded)' : '');
  }
  // (variants) the pins of a mode in the signed release, one per variant ("" the standard build first), and their words
  function efrPins(md, id) {
    const g = (md && md.github) || {};
    return (g.images || []).filter((x) => x.mode === id).sort((a, b) => (a.variant ? 1 : 0) - (b.variant ? 1 : 0));
  }
  function efrVariantWords(id, pin) {
    if (!pin.variant) return id === 'zigbee_router' ? 'Standard (' + (efrTI ? '50 children' : '6 end-device children') + ')' : 'Standard';
    return (pin.variant_label || pin.variant) + ' (ZIGMon build)';
  }
  // (1.3.2) the same in two lines for a segment: [the build, its detail]
  function efrVariantParts(id, pin) {
    if (!pin.variant) return ['Standard', id === 'zigbee_router' ? (efrTI ? '50 children' : '6 end-device children') : ''];
    return [pin.variant_label || pin.variant, 'ZIGMon build'];
  }
  // the variant installed for this mode ("" the standard build), null when its build is not known
  function efrCurVariant(md, id) {
    if (!md || md.mode !== id) return null;
    const run = efrRunning(md);
    return run.known ? run.variant : null;
  }
  // (1.3.2) one image of a mode (a GitHub pin, or ZIGMon's): its row's state against what runs - Installed only for exactly the
  // running build (the same variant; the same SHA-256 when both are known, else the same version)
  function efrImgState(md, modeId, x) {
    const here = md.mode === modeId, run = here ? efrRunning(md) : null, v = x.variant || '';
    const mine = !!run && run.known && v === run.variant;
    const installed = mine && (run.sha && x.sha256 ? run.sha === String(x.sha256).toLowerCase() : !run.version || run.version === x.version);
    return { here, mine, installed, newer: mine && !installed, unknown: here && !!run && !run.known };
  }
  // (1.3.2) a mode's image as a row of Images from ZIGMon or Images from GitHub: its name, its badge and its action - the same
  // for both (src: the sheet's source, "github" or "zigmon")
  function efrModeImgRow(ctx, md, m, x, src, busy) {
    const v = x.variant || '', s = efrImgState(md, m.id, x);
    const name = x.product + ' ' + x.version + (v ? ' (' + (x.variant_label || v) + ')' : '');
    const btn = h('button' + (s.newer ? '.primary' : ''), { disabled: !md.module_on || busy, onclick: () => efrModeSheet(ctx, m.id, { src, variant: v }) },
      icon(s.here ? (s.installed ? 'refresh' : 'play') : 'radio'), s.installed ? 'Install again…' : s.here ? 'Install…' : 'Switch…');
    const rel = s.installed ? badge('Installed', 'ok') : s.newer ? badge('Update', 'info') : s.unknown ? badge('This mode', 'plain')
      : s.here ? badge('Other build', 'plain') : badge(MODE_SHORT[m.id] || m.label, 'plain');
    return { name, btn, rel };
  }
  // what the mode's state means, in words
  function efrModeWords(md) {
    const ms = md.mode_state, mode = md.mode;
    if (mode === 'zigbee_router' && efrTI && !md.router_cli) {   // (1.9.0) a Z-Stack router says nothing over the UART: told by its image
      if (ms === 'running') return 'runs · ' + (md.detail ? 'told by its image' : 'its image is known');
      if (ms === 'assumed') return 'is assumed to run: a router says nothing over the UART, and its image is not one the gateway knows';
    }
    if (mode === 'zigbee_router') {
      if (ms === 'running') return 'runs · its console answers';
      if (ms === 'assumed') return 'is assumed to run: its console did not answer (Check again restarts it and asks again)';
    }
    return ({ running: 'runs', assumed: 'is assumed to run', needs_image: 'is chosen, but ' + (md.firmware_label || 'another firmware') + ' runs: switch to install its image',
      bootloader: 'is chosen; only the bootloader runs', no_answer: 'is chosen; the ' + EC() + ' does not answer', starting: 'is starting', off: 'is chosen; the ' + EC() + ' radio module is off' })[ms] || ms || '';
  }
  function efrModeCard(ctx, ui) {
    ui.mBadge = h('span.badge.plain');
    ui.mTitle = h('div.efr-mode-name');
    ui.mState = h('div.efr-note');
    ui.mKv = liveKv([['runs', 'Firmware'], ['image', 'Image'], ['chip', 'Chip'], ['bl', 'Bootloader'], ['uart', 'UART'], ['zpins', 'UART (ZIGMon radio)'], ['ipins', 'UART (the image)']]);
    ui.mPins = h('div', { hidden: true });   // (1.3.2) the image's UART pins do not fit the board's wiring
    ui.mOff = h('div', { hidden: true });
    add(ui.mOff, banner('info', 'info', h('b', 'ZIGMon radio\'s features are off in this mode: '),
      'BLE through the ' + EC() + ', the 2.4 GHz remotes and the spectrum. The ESP32\'s own BLE scan takes over for BLE sensors and presence; ',
      h('i', 'Switch…'), ' to ZIGMon radio brings them back.'));
    ui.mLast = h('div');
    ui.mProg = h('div.fw-sending', { hidden: true });
    ui.mProgT = h('span');
    ui.mProgB = h('b');
    ui.mProgI = h('i', { style: 'width:2%' });
    add(ui.mProg, [h('div.mem-row', ui.mProgT, ui.mProgB), h('div.fw-bar', ui.mProgI)]);
    ui.tiles = h('div.efr-modes');
    ui.tileEls = {};
    // (1.3.1) asks the EFR32 again what runs (its console, its bridge): nothing is fetched - the images are checked under Images from GitHub
    ui.mAgain = h('button', { title: 'Restart the radio and ask it again what runs (nothing is downloaded)', onclick: (e) => efrPost(ctx, 'check', {}, e.currentTarget, 'Checking the ' + EC() + ' again') }, icon('radio'), 'Check again');
    return h('div.card.efr-mode', h('h2', icon('radio'), 'Radio mode', h('span.right', ui.mBadge)), ui.mTitle, ui.mState, ui.mKv.el, ui.mPins, ui.mOff, ui.mProg, ui.mLast,
      h('div.sub-h', 'Switch'), ui.tiles,
      foot(h('div.help', 'A switch installs the mode\'s image over ' + EBL() + '. A coordinator or RCP that does not answer as one afterwards is replaced by ZIGMon radio again. ',
        'Check again asks the radio what runs; the images themselves are below, under Images from GitHub.'),
        h('div.row', ui.mAgain)));
  }
  function efrPatchMode(ctx, md) {
    const ui = ctx.efrUi;
    if (!ui || !ui.mBadge) return;
    if (!md) { setText(ui.mState, 'Not available on this gateway firmware.'); return; }
    const ms = md.mode_state;
    const short = MODE_SHORT[md.mode] || md.mode;
    const [k, w] = md.switch ? ['info', 'Switching'] : ms === 'running' ? ['ok', short + ' · running'] : ms === 'assumed' ? ['warn', short + ' · assumed']
      : ms === 'off' ? ['plain', 'Module off'] : ms === 'starting' ? ['info', 'Starting'] : ['warn', short + ': not running'];
    ui.mBadge.className = 'badge ' + k;
    setText(ui.mBadge, w);
    setText(ui.mTitle, md.label || '');
    const words = efrModeWords(md);
    setText(ui.mState, words.charAt(0).toUpperCase() + words.slice(1) + (md.detail && md.mode !== 'zigbee_router' ? ' · ' + md.detail : ''));
    const third = md.mode !== 'zigmon';
    const st = ctx.efr.st || {};
    ui.mKv.set('runs', !third ? (st.firmware_label || '') + (st.info && st.info.version ? ' ' + st.info.version : '')
      : md.mode === 'zigbee_router' && ms === 'assumed' ? md.label + (efrTI ? ', assumed (a router says nothing of its own over the UART)' : ', assumed (its console did not answer; a router says nothing of its own over the UART)')
      : ms === 'running' ? md.label + (md.detail ? ' · ' + md.detail : '') : md.firmware_label || '');
    ui.mKv.set('image', third ? efrImageLabel(md) : '');
    ui.mKv.set('chip', md.chip ? md.chip + (md.chip_detail ? ' · ' + md.chip_detail : '') : 'EFR32MG26');
    ui.mKv.set('bl', md.bootloader_kind === 'ti_rom' ? 'TI ROM bootloader (in the chip: never written)'
      : md.bootloader || st.bootloader ? 'Gecko bootloader ' + (md.bootloader || st.bootloader) : '');
    // (1.3.2) the UART pins ZIGMon radio found (kept while another mode runs) and the image's, from its manifest
    const zp = md.zigmon_pins, ip = md.image_pins, ul = md.uart;
    // (1.3.2) the layout the gateway opens the UART with for the image: "image TX PA05 -> ESP GPIO 17 (swapped for this board)"
    ui.mKv.set('uart', third && ul && ul.layout ? ul.layout.replace(/->/g, '→').replace(/<-/g, '←') + (ul.image_swapped && !ul.swapped ? ' · in place once the image is started' : '') : '');
    ui.mKv.set('zpins', zp ? (zp.fixed ? 'ZIGMon radio\'s UART: RX ' + zp.rx + ' · TX ' + zp.tx + (zp.rts ? ' · RTS ' + zp.rts + ' · CTS ' + zp.cts : '') + ' (its build\'s own pins)'
      : 'ZIGMon radio found its UART on: RX ' + zp.rx + ' · TX ' + zp.tx + ' · RTS ' + zp.rts + ' · CTS ' + zp.cts) + (zp.at ? ' (' + ago(zp.at) + ')' : '') : '');
    ui.mKv.set('ipins', third && ip ? 'TX ' + ip.tx + ' · RX ' + ip.rx + (ip.source ? ' · ' + ip.source : '') : '');
    const psig = third ? md.pins_hint || '' : '';
    if (ui.mPinsSig !== psig) {
      ui.mPinsSig = psig;
      clear(ui.mPins);
      showEl(ui.mPins, !!psig);
      const fixed = md.uart && md.uart.image_swapped;   // (1.3.2) the gateway opens its UART the image's way
      if (psig) add(ui.mPins, banner(fixed ? 'info' : 'warn', fixed ? 'info' : 'alert', h('b', fixed ? 'The image\'s UART pins: ' : 'The image does not fit this board\'s wiring: '), psig));
    }
    showEl(ui.mOff, md.zigmon_features === false);
    showEl(ui.mAgain, third);
    ui.mAgain.disabled = !md.module_on || !!md.switch;
    // a switch going on
    const sw = md.switch;
    showEl(ui.mProg, !!sw);
    if (sw) {
      setText(ui.mProgT, 'Switching to ' + ((md.modes || []).find((m) => m.id === sw.to) || {}).label + ' · ' + efrPhaseWord(sw.phase));
      setText(ui.mProgB, sw.progress + ' %');
      ui.mProgI.style.width = Math.max(2, sw.progress) + '%';
    }
    const gh = md.github || {};
    const lastSig = JSON.stringify([md.last, gh.error, gh.state, sw ? 1 : 0]);
    if (ui.mLastSig !== lastSig) {
      ui.mLastSig = lastSig;
      clear(ui.mLast);
      // (1.3.1) a pinned image's download for a switch; its errors are said once, under Images from GitHub
      if (sw && gh.state && gh.state !== 'idle') add(ui.mLast, banner('info', 'download', h('b', 'GitHub: '), gh.state + (gh.progress ? ' ' + Math.round(gh.progress.received * 100 / (gh.progress.size || 1)) + ' %' : '')));
    }
    // the tiles: one per mode, the current one marked, its image's source
    for (const m of md.modes || []) {
      let t = ui.tileEls[m.id];
      if (!t) {
        t = ui.tileEls[m.id] = { b: h('b', m.label), s: h('div.dim.small'), btn: h('button', { onclick: () => efrModeSheet(ctx, m.id) }, 'Switch…') };
        t.el = h('div.efr-tile', h('div', t.b, t.s), t.btn);
        add(ui.tiles, t.el);
      }
      const here = m.id === md.mode;
      t.el.classList.toggle('on', here);
      // (1.3.2) the chosen mode names the image it runs, its build too ("EmberZNet router 8.0.3.0 (64 children)")
      setText(t.s, (here ? 'Chosen' + (m.id !== 'zigmon' && md.image !== undefined ? ': ' + efrImageLabel(md) : '') + ' · ' : '') + (m.bridge ? 'TCP ' + m.port + ' · ' : '') + (m.image === 'upload' ? 'upload its ' + EIMG() : MODE_IMG[m.image] || m.image) + (m.third_party ? ' · not ours' : ''));
      setText(t.btn, here ? 'Install again…' : 'Switch…');
      t.btn.disabled = !md.module_on || !!sw;
    }
  }
  // ---- (radio modes) the coordinator's and the RCP's TCP bridge ----
  function efrBridgeCard(ctx, ui) {
    ui.bTitle = h('span');
    ui.bBadge = h('span.badge.plain');
    ui.bAddr = h('code.efr-addr');
    ui.bCopy = h('button', { onclick: () => copyText(ui.bAddr.textContent, 'The address') }, icon('copy'), 'Copy');
    ui.bKv = liveKv([['client', 'Client'], ['active', 'Last activity'], ['allow', 'Allowed'], ['moved', 'Passed'], ['loss', 'Not passed'],
      ['conn', 'Connections'], ['flow', 'UART'], ['radio', 'The radio']]);
    ui.bNobody = h('div', { hidden: true });
    ui.bNobodyT = h('div');
    add(ui.bNobody, banner('warn', 'alert', h('b', 'Nobody can connect yet: the allow-list is empty. '), ui.bNobodyT));
    ui.bSnip = h('pre.efr-snip');
    ui.bSnipCopy = h('button', { onclick: () => copyText(ui.bSnip.textContent, 'The settings') }, icon('copy'), 'Copy');
    ui.bSnipT = h('div.sub-h');
    ui.bHint = h('div.help');
    ui.bReset = h('button', { onclick: async (e) => {
      const btn = e.currentTarget;
      if (!await confirmSheet('Restart the radio?', 'The ' + EC() + '\'s RESET line is pulsed: the radio restarts in a second or two. The bridge stays; its client sees the radio reset and reconnects (Zigbee2MQTT and ZHA do that by themselves).', 'Restart radio', 'primary')) return;
      efrModePost(ctx, 'bridge_reset', {}, btn, 'Restarting the radio');
    } }, icon('power'), 'Restart radio');
    return h('div.card.efr-bridge', h('h2', icon('link'), ui.bTitle, h('span.right', ui.bBadge)),
      h('div.efr-addr-row', ui.bAddr, ui.bCopy), ui.bNobody, ui.bKv.el, ui.bSnipT, h('div.efr-snip-row', ui.bSnip, ui.bSnipCopy), ui.bHint,
      foot(h('div.help', 'No console in this mode: the radio belongs to the bridge\'s client (Zigbee2MQTT, ZHA, otbr-agent), and a second talker would break its session. The gateway only passes the bytes and counts what goes by (below); the radio\'s own log is in its client. Its address and the allowed clients are in the settings below.'),
        h('div.row', ui.bReset)));
  }
  function efrPatchBridge(ctx, md) {
    const ui = ctx.efrUi;
    if (!md) return;
    const cur = (md.modes || []).find((m) => m.id === md.mode) || {};
    const b = md.bridge || {}, st = b.stats || {}, rcp = md.mode === 'thread_rcp';
    setText(ui.bTitle, rcp ? 'Thread RCP bridge' : 'Zigbee coordinator bridge');
    const [bk, bw] = !b.running ? ['warn', 'Not running'] : !b.allow_count ? ['warn', 'Nobody allowed'] : b.client ? ['ok', 'Client connected'] : ['info', 'Listening'];
    ui.bBadge.className = 'badge ' + bk;
    setText(ui.bBadge, bw);
    const url = efrBridgeUrl(md);
    setText(ui.bAddr, url);
    showEl(ui.bNobody, !b.allow_count);
    setText(ui.bNobodyT, 'The bridge refuses every connection until you put your ' + (rcp ? 'border router (otbr-agent) host' : 'Zigbee2MQTT / Home Assistant host') +
      '\'s IP address into "Bridge: allowed clients" (Settings › TCP bridge below), e.g. 192.168.1.20 or a network 192.168.1.0/24.');
    const agoMs = (ms) => ms === undefined ? '' : ms < 1500 ? 'now' : dur(Math.round(ms / 1000)) + ' ago';
    ui.bKv.set('client', !b.running ? 'the bridge does not run (the mode\'s firmware does not answer)' : b.client ? b.client.ip + (b.client.port ? ':' + b.client.port : '') + ' since ' + (b.client.since ? fmtDT(b.client.since) : '?') : 'none connected' + (b.listening ? ' · listening on TCP ' + (b.port || cur.port) : ''));
    ui.bKv.set('active', b.client && (st.to_client_ago_ms !== undefined || st.to_radio_ago_ms !== undefined) ? 'to the client ' + (agoMs(st.to_client_ago_ms) || 'never') + ' · to the radio ' + (agoMs(st.to_radio_ago_ms) || 'never') : '');
    ui.bKv.set('allow', b.allow_count ? b.allow + (b.eth_only ? ' · over Ethernet only' : '') : 'nobody (the allow-list is empty)');
    ui.bKv.set('moved', bytes(st.to_client || 0) + ' to the client · ' + bytes(st.to_radio || 0) + ' to the radio');
    ui.bKv.set('loss', (st.overflow ? st.overflow + ' bytes dropped (the client did not read)' : 'nothing dropped') + (st.flushed ? ' · ' + st.flushed + ' left for a client before' : '') + ' · buffer peak ' + bytes((b.ring || {}).peak || 0));
    ui.bKv.set('conn', (st.accepted || 0) + ' accepted, ' + (st.handovers || 0) + ' reconnects (taken over), ' + (st.disconnects || 0) + ' closed, ' + (st.refused || 0) + ' refused' + (b.last_refused ? ' (last: ' + b.last_refused.ip + ', ' + b.last_refused.why.replace('refused: ', '') + ')' : '') + (md.radio_resets ? ' · ' + md.radio_resets + ' radio restarts' : ''));
    ui.bKv.set('flow', cur.flow === 'software' ? cur.baud + ' baud, XON/XOFF from the NCP (' + (st.xoffs || 0) + ' XOFF' + (st.xoff_timeouts ? ', ' + st.xoff_timeouts + ' timed out' : '') + ')' : (cur.baud || '') + ' baud, no flow control');
    // (1.3.5) the RCP's line said "Spinel: Spinel": its detail is the protocol itself
    ui.bKv.set('radio', md.detail ? (rcp ? 'OpenThread RCP: ' + (/^spinel$/i.test(md.detail) ? 'answers over Spinel' : md.detail)
      : (efrTI ? 'Z-Stack: ' : 'EmberZNet NCP: ') + md.detail) : '');
    if (rcp) {
      setText(ui.bSnipT, 'An OpenThread border router on a host (a pseudo-terminal for otbr-agent)');
      setText(ui.bSnip, 'socat -d pty,raw,echo=0,link=/tmp/tty' + EC() + ' ' + url.replace('tcp://', 'tcp:') + '\notbr-agent -I wpan0 -B eth0 \'spinel+hdlc+uart:///tmp/tty' + EC() + '?uart-baudrate=' + (cur.baud || 460800) + '\'');
      setText(ui.bHint, 'Home Assistant\'s OpenThread Border Router add-on wants a serial device: run the socat line on the HA host (or a socat add-on) and give the add-on /tmp/tty' + EC() + ' at ' + (cur.baud || 460800) + ' baud, no flow control.');
    } else {
      setText(ui.bSnipT, 'Zigbee2MQTT (configuration.yaml)');
      setText(ui.bSnip, 'serial:\n  port: ' + url + '\n  adapter: ' + (efrTI ? 'zstack' : 'ember'));
      setText(ui.bHint, efrTI ? 'Home Assistant ZHA: Add integration › Zigbee Home Automation › Enter manually, radio type ZNP (Texas Instruments), serial path ' + url.replace('tcp://', 'socket://') + ' (115200 baud, no flow control).'
        : 'Home Assistant ZHA: Add integration › Zigbee Home Automation › Enter manually, radio type EZSP, serial path ' + url.replace('tcp://', 'socket://') + ' (115200 baud, software flow control).');
    }
    ui.bReset.disabled = !md.module_on || !!md.switch;
    efrPatchBridgeLook(ui, b, rcp);
  }
  // ---- (1.3.6) what went over the bridge: bytes per minute for the last hour, the frames each way, its log ----
  function efrBridgeLookCard(ui) {
    ui.lkSum = h('span.dim');
    ui.lkChart = h('div.efr-traffic');
    ui.lkLegend = h('div.efr-traffic-legend');
    ui.lkFrames = h('div.efr-frames');
    ui.lkHealth = h('div');
    ui.lkLog = h('div.efr-blog');
    ui.lkLogT = h('div.sub-h');
    ui.lkPeak = h('span.efr-traffic-peak');
    ui.lkTicks = h('div.efr-traffic-ticks', h('span', '60 min'), h('span', '30 min'), h('span', 'now'));
    return h('div.card.efr-bridge.efr-look', h('h2', icon('wave'), 'What went over the bridge'), h('div.efr-look-sum', ui.lkSum, ui.lkPeak),
      ui.lkChart, ui.lkTicks, ui.lkLegend, h('div.sub-h', 'Frames'), ui.lkHealth, ui.lkFrames, ui.lkLogT, ui.lkLog, ui.lkMapHint = h('div.help.efr-look-hint'));
  }
  function efrBytesSmall(n) { return n < 1024 ? n + ' B' : n < 1048576 ? (n / 1024).toFixed(n < 10240 ? 1 : 0) + ' KB' : (n / 1048576).toFixed(1) + ' MB'; }
  function efrTrafficChart(toClient, toRadio) {
    const W = 760, H = 184, L = 6, R = 6, mid = 92, room = 80, n = toClient.length || 60;
    const peak = Math.max(1, ...toClient, ...toRadio);
    const svg = efrSvg('svg', { viewBox: '0 0 ' + W + ' ' + H, class: 'efr-traffic-svg', role: 'img', 'aria-label': 'Bytes over the bridge per minute, the last hour', preserveAspectRatio: 'none' });
    // a quiet grid: the busiest minute and half of it, each way
    for (const f of [1, 0.5]) for (const sgn of [-1, 1]) {
      svg.appendChild(efrSvg('line', { x1: L, x2: W - R, y1: (mid + sgn * f * room).toFixed(1), y2: (mid + sgn * f * room).toFixed(1), class: 'grid' }));
    }
    svg.appendChild(efrSvg('line', { x1: L, x2: W - R, y1: mid, y2: mid, class: 'axis' }));
    const slot = (W - L - R) / n, bw = Math.max(2, slot - 3);
    const hgt = (v) => v ? Math.max(2, Math.sqrt(v / peak) * room) : 0;    // square root: a quiet minute still shows
    for (let i = 0; i < n; i++) {
      const a = toClient[i] || 0, b = toRadio[i] || 0, x = L + i * slot + (slot - bw) / 2, ago = n - 1 - i;
      const g = efrSvg('g', { class: 'min' });
      g.appendChild(efrSvg('title', {}, [(ago ? ago + ' min ago' : 'this minute') + '\nto the client ' + efrBytesSmall(a) + ' · to the radio ' + efrBytesSmall(b)]));
      g.appendChild(efrSvg('rect', { x: x.toFixed(1), y: 0, width: bw.toFixed(1), height: H, class: 'hit' }));
      if (a) g.appendChild(efrSvg('rect', { x: x.toFixed(1), y: (mid - 1 - hgt(a)).toFixed(1), width: bw.toFixed(1), height: hgt(a).toFixed(1), rx: 1.5, class: 'up' }));
      if (b) g.appendChild(efrSvg('rect', { x: x.toFixed(1), y: (mid + 1).toFixed(1), width: bw.toFixed(1), height: hgt(b).toFixed(1), rx: 1.5, class: 'down' }));
      svg.appendChild(g);
    }
    return svg;
  }
  const EFR_EV = {
    connect: ['ok', (e) => (e.ip || 'A client') + ' connected'],
    handover: ['info', (e) => (e.ip || 'A client') + ' took over (the client before was closed)'],
    leave: ['plain', (e) => (e.ip || 'The client') + ' left · ' + efrBytesSmall(e.to_client || 0) + ' to it, ' + efrBytesSmall(e.to_radio || 0) + ' to the radio'],
    refused: ['warn', (e) => (e.ip || 'Someone') + ' refused: ' + String(e.why || '').replace(/^refused: /, '')],
    reset: ['info', () => 'The radio restarted (what waited for the client was dropped)'],
    xoff_timeout: ['warn', () => 'The NCP\'s XOFF did not end within a second: sending went on'],
    overflow: ['crit', (e) => 'The client did not read in time' + (e.bytes ? ': ' + efrBytesSmall(e.bytes) + ' dropped' : ': bytes dropped')],
  };
  function efrPatchBridgeLook(ui, b, rcp) {
    const pm = b.per_min || {}, fr = b.frames || {}, log = b.log || [];
    const sig = JSON.stringify([pm, fr, log, rcp, Math.floor((b.now || 0) / 30)]);
    if (ui.lkSig === sig) return;
    ui.lkSig = sig;
    const tc = pm.to_client || [], tr = pm.to_radio || [];
    const sc = tc.reduce((x, y) => x + y, 0), sr = tr.reduce((x, y) => x + y, 0);
    setText(ui.lkSum, b.per_min ? 'The last hour: ' + efrBytesSmall(sc) + ' to the client, ' + efrBytesSmall(sr) + ' to the radio' : '');
    const peak = Math.max(0, ...tc, ...tr);
    setText(ui.lkPeak, peak ? 'busiest minute ' + efrBytesSmall(peak) : '');
    showEl(ui.lkTicks, !!b.per_min);
    clear(ui.lkChart);
    clear(ui.lkLegend);
    if (!b.per_min) {
      add(ui.lkChart, h('div.help', 'This firmware does not count the bridge\'s traffic yet (1.3.6 does).'));
    } else {
      ui.lkChart.appendChild(efrTrafficChart(tc, tr));
      if (!(sc + sr)) add(ui.lkChart, h('div.efr-traffic-empty', h('span', icon('wave'), b.client ? 'Connected, but quiet so far' : 'Quiet: nothing went over the bridge in the last hour')));
      add(ui.lkLegend, [h('span', h('i.up'), 'from the radio to the client'), h('span', h('i.down'), 'from the client to the radio'),
        sc + sr ? h('span.dim', 'per minute, bars on a square-root scale') : null]);
    }
    // the frames: for the coordinator (ASH) by kind, so the link's health reads at a glance; for the RCP (Spinel/HDLC) the count
    clear(ui.lkFrames);
    clear(ui.lkHealth);
    const fromR = fr.from_radio || {}, toR = fr.to_radio || {}, ash = fr.kind === 'ash';
    const tile = (label, v, tone, sub) => h('div.efr-ftile' + (tone ? '.' + tone : ''), h('div.v', String(v || 0)), h('div.l', label), sub ? h('div.s', sub) : null);
    if (!b.frames) {
      add(ui.lkFrames, h('div.help', 'Not counted by this firmware.'));
    } else if (ash) {
      const naks = (fromR.nak || 0) + (toR.nak || 0), errs = (fromR.error || 0) + (toR.error || 0);
      const data = (fromR.data || 0) + (toR.data || 0), rst = (toR.rst || 0), cancelled = (fromR.cancelled || 0) + (toR.cancelled || 0);
      const share = data ? (100 * naks / data) : 0;
      add(ui.lkHealth, errs ? banner('warn', 'alert', h('b', 'The NCP reported ' + errs + ' ASH error' + (errs === 1 ? '' : 's') + '. '), 'It resets the link after one; its client (Zigbee2MQTT, ZHA) starts again by itself. Many in a row point to the UART: the baud rate or the cable.')
        : share > 2 ? banner('warn', 'alert', h('b', share.toFixed(1) + ' % of the data frames were refused (NAK). '), 'Some loss on the UART: frames are sent again, but a busy network feels slower.')
        : data ? banner('ok', 'check', h('b', 'The link is clean. '), naks ? naks + ' NAK in ' + data + ' data frames.' : 'No NAK or error in ' + data + ' data frames.') : null);
      add(ui.lkFrames, [
        tile('Data from the radio', fromR.data, '', (fromR.frames || 0) + ' frames in all'),
        tile('Data to the radio', toR.data, '', (toR.frames || 0) + ' frames in all'),
        tile('ACK', (fromR.ack || 0) + (toR.ack || 0), '', (fromR.ack || 0) + ' from · ' + (toR.ack || 0) + ' to'),
        tile('NAK', naks, naks ? 'warn' : '', (fromR.nak || 0) + ' from · ' + (toR.nak || 0) + ' to'),
        tile('Resets', rst, rst > 3 ? 'warn' : '', 'RST ' + rst + ' · RSTACK ' + (fromR.rstack || 0)),
        tile('Errors', errs, errs ? 'crit' : '', cancelled ? cancelled + (cancelled === 1 ? ' frame' : ' frames') + ' cancelled' : 'none cancelled'),
      ]);
    } else {
      add(ui.lkFrames, [
        tile('Frames from the radio', fromR.frames, '', 'Spinel over HDLC'),
        tile('Frames to the radio', toR.frames, '', 'from otbr-agent'),
        tile('Cancelled', (fromR.cancelled || 0) + (toR.cancelled || 0), (fromR.cancelled || 0) + (toR.cancelled || 0) ? 'warn' : '', 'cut off mid-frame'),
      ]);
    }
    setText(ui.lkMapHint, rcp ? 'The Thread network itself (its routers, children, the border router) is shown by the border router: otbr-agent\'s web page or Home Assistant\'s Thread integration.'
      : 'The network\'s map is drawn by the client, which talks to the coordinator: Zigbee2MQTT\'s Network map, ZHA\'s Visualization, or ZIGMon\'s Zigbee map. The gateway only sees the bytes go by.');
    // the log, the newest first
    setText(ui.lkLogT, 'Log' + (log.length ? ' · the last ' + log.length : ''));
    clear(ui.lkLog);
    if (!b.log) add(ui.lkLog, h('div.help', 'Not kept by this firmware.'));
    else if (!log.length) add(ui.lkLog, h('div.help', 'Nothing happened at the bridge since the radio mode started.'));
    const now = b.now || 0;
    for (const e of log.slice().reverse()) {
      const [tone, text] = EFR_EV[e.what] || ['plain', () => e.what];
      const age = now && e.at <= now ? now - e.at : null;
      const when = e.at > 1600000000 ? fmtTime(e.at, true) : age !== null ? (age < 5 ? 'now' : dur(age) + ' ago') : '';
      add(ui.lkLog, h('div.efr-blog-r.' + tone, h('i.dotc'), h('span.t', text(e)), h('span.w', when, age !== null && e.at > 1600000000 ? h('span.dim', ' · ' + (age < 5 ? 'now' : dur(age) + ' ago')) : null)));
    }
  }
  // ---- (radio modes) the Zigbee router: its network, children and neighbours read from its console; Join / Leave / Identify ----
  function efrRouterCards(ctx, ui) {
    ui.rBadge = h('span.badge.plain');
    ui.rNote = h('div.efr-note');
    ui.rSilentT = h('span', 'The router probably runs and routes (it says nothing of its own over the UART), but the gateway cannot read its network. Check again restarts it and asks again; if it stays silent, install its image again (Radio firmware below).');
    ui.rSilent = h('div', { hidden: true }, banner('warn', 'alert', h('b', 'Its console does not answer. '), ui.rSilentT));
    ui.rKv = liveKv([['state', 'Network'], ['node', 'Node ID'], ['eui', 'EUI64'], ['pan', 'PAN ID'], ['xpan', 'Extended PAN ID'], ['chan', 'Channel'],
      ['tx', 'TX power'], ['parent', 'Parent'], ['children', 'Children'], ['neigh', 'Neighbors'], ['stack', 'Stack'], ['upd', 'Read']]);
    ui.rLast = h('div');
    const act = (call, what) => (e) => efrRouterPost(ctx, call, {}, e.currentTarget, what);
    ui.rJoin = h('button.primary', { onclick: act('router_join', 'The router looks for an open network (permit joining in Zigbee2MQTT / ZHA)') }, icon('link'), 'Join a network');
    ui.rIdent = h('button', { onclick: act('router_identify', 'The router\'s LED blinks for 10 s') }, icon('bulb'), 'Identify');
    ui.rRefresh = h('button', { onclick: act('router_refresh', 'Reading the router') }, icon('refresh'), 'Refresh');
    ui.rRestart = h('button', { onclick: async (e) => {
      const btn = e.currentTarget;
      if (!await confirmSheet('Restart the router?', 'The ' + EC() + '\'s RESET line is pulsed (the gateway keeps running). The router rejoins its network by itself within a few seconds; its children wait for it.', 'Restart router', 'primary')) return;
      efrModePost(ctx, 'bridge_reset', {}, btn, 'Restarting the router');
    } }, icon('power'), 'Restart router');
    ui.rLeave = h('button.danger', { onclick: () => efrRouterLeave(ctx) }, icon('alert'), 'Leave network…');
    const net = h('div.card.efr-router', h('h2', icon('radio'), 'Zigbee router', h('span.right', ui.rBadge)), ui.rNote, ui.rSilent, ui.rKv.el, ui.rLast,
      foot(h('div.help', 'Read from the router\'s console every 45 s while this page is open, and after every action.'),
        h('div.row.efr-actions', ui.rRefresh, ui.rIdent, ui.rRestart, ui.rLeave, ui.rJoin)));
    ui.rChildT = h('span');
    ui.rChild = h('div.efr-rt-list');
    ui.rNeighT = h('span');
    ui.rNeigh = h('div.efr-rt-list');
    ui.rCnt = h('dl.kv.efr-rt-cnt');
    ui.rEv = h('pre.efr-snip.efr-rt-ev', { hidden: true });
    const tables = h('div.card.efr-rt-tables', h('h2', icon('box'), 'Children and neighbors'), h('div.sub-h', ui.rChildT), ui.rChild,
      h('div.sub-h', ui.rNeighT), ui.rNeigh, h('div.sub-h', 'Counters'), ui.rCnt, h('div.sub-h', 'What it printed'), ui.rEv);
    // the console: one line at a time (administrators only: this page is); the answer is shown here, never logged
    ui.rLine = textIn('', { placeholder: 'info', 'aria-label': 'Console command', maxlength: 120 });
    ui.rSend = h('button', { onclick: (e) => efrRouterConsole(ctx, e.currentTarget) }, icon('play'), 'Send');
    ui.rLine.addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); ui.rSend.click(); } });
    ui.rAns = h('pre.efr-snip.efr-rt-ans', { hidden: true });
    ui.rAnsT = h('div.dim.small');
    // (diagnostics) the raw UART listen: what the EFR32 sends for 5 s (after a RESET: its boot output), hex and text
    ui.rRawReset = h('input', { type: 'checkbox', checked: true, 'aria-label': 'Reset the ' + EC() + ' first' });
    ui.rListen = h('button', { onclick: (e) => efrRouterPost(ctx, 'router_listen', { reset: ui.rRawReset.checked }, e.currentTarget, 'Listening to the UART for 5 s') }, icon('search'), 'Raw UART listen (5 s)');
    ui.rRawT = h('div.dim.small');
    ui.rRaw = h('pre.efr-snip.efr-rt-raw', { hidden: true });
    const cons = h('div.card.efr-rt-console', h('h2', icon('keyboard'), 'Router console'),
      h('div.help', 'One line to the router image\'s CLI (' + (efrTI ? 'ZIGMon\'s Z-Stack router: info, plugin stack-diagnostics child-table, help' : 'EmberZNet: info, plugin stack-diagnostics child-table, plugin network-steering status') + ', …). Administrators only; the answer is shown here and never written to the log (it may hold keys). Works with the console silent too, to see whether it answers at all.'),
      h('div.efr-addr-row', ui.rLine, ui.rSend), ui.rAnsT, ui.rAns,
      h('div.sub-h', 'Diagnostics'),
      h('div.help', 'Everything the ' + EC() + ' sends over the UART (115200 8N1) for 5 s, as bytes: after a reset the router image prints its prompt "> ". Nothing heard: the image does not talk on these pins or at this speed.'),
      h('div.row.efr-actions', h('label.efr-chk', ui.rRawReset, ' Reset the ' + EC() + ' first'), ui.rListen), ui.rRawT, ui.rRaw);
    // (1.3.5) the network around it, drawn: its parent above, its neighbours on the inner ring (the link coloured by LQI),
    // its children on the outer ring; named when ZIGMon sent the house's Zigbee names (PROTOCOL.md 21)
    ui.rMap = h('div.efr-map');
    ui.rMapT = h('span.right.dim.small');
    const mapCard = h('div.card.efr-mapcard', h('h2', icon('globe'), 'Around it', ui.rMapT), ui.rMap,
      h('div.efr-map-legend', h('span', h('i.lg.ok'), 'good link (LQI 150+)'), h('span', h('i.lg.warn'), 'fair (80-149)'),
        h('span', h('i.lg.crit'), 'weak (under 80)'), h('span', h('i.lg.child'), 'a child (end device)')));
    return [h('div.grid.g2.efr-top', net, tables), mapCard, cons];
  }
  // (1.10.0) the coordinator's neighbourhood: the chip belongs to Zigbee2MQTT / ZHA through the bridge, so it is ZIGMon's
  // network map (Zigbee2MQTT's) that tells what is attached - drawn and listed as the router's are
  function efrAroundCards(ctx, ui) {
    ui.cMap = h('div.efr-map');
    ui.cMapT = h('span.right.dim.small');
    ui.cNote = h('div.help');
    const mapCard = h('div.card.efr-mapcard', h('h2', icon('globe'), 'Around it', ui.cMapT), ui.cMap,
      h('div.efr-map-legend', h('span', h('i.lg.ok'), 'good link (LQI 150+)'), h('span', h('i.lg.warn'), 'fair (80-149)'),
        h('span', h('i.lg.crit'), 'weak (under 80)'), h('span', h('i.lg.child'), 'a child (end device)')), ui.cNote);
    ui.cChildT = h('span');
    ui.cChild = h('div.efr-rt-list');
    ui.cNeighT = h('span');
    ui.cNeigh = h('div.efr-rt-list');
    const tables = h('div.card.efr-rt-tables', h('h2', icon('box'), 'Children and neighbors'), h('div.sub-h', ui.cChildT), ui.cChild,
      h('div.sub-h', ui.cNeighT), ui.cNeigh);
    return [mapCard, tables];
  }
  function efrPatchAround(ctx, ar) {
    const ui = ctx.efrUi;
    if (!ui || !ui.cMap) return;
    ar = ar || {};
    const known = !!ar.known, ce = ar.center || {};
    const c = ar.children || { used: 0, list: [] }, nb = ar.neighbors || { used: 0, list: [] };
    const sig = JSON.stringify([known, ce, c, nb, ar.names]);
    if (ui.cMapSig === sig) return;
    ui.cMapSig = sig;
    clear(ui.cMap);
    ui.cMap.appendChild(efrRouterMap({ node_id: '0x0000', eui64: ce.eui64 }, c, nb, known, 'coordinator'));
    const all = c.list.length + nb.list.length;
    setText(ui.cMapT, all ? all + ' of ' + all + ' named by ZIGMon' : '');
    setText(ui.cNote, !ar.names ? 'From ZIGMon\'s network map (Zigbee2MQTT\'s): ZIGMon has sent no names to this gateway yet.'
      : !known ? 'From ZIGMon\'s network map (Zigbee2MQTT\'s): its coordinator is not this ' + EC() + ', or ZIGMon has more than one.'
      : 'From ZIGMon\'s network map (Zigbee2MQTT\'s), sent with the names: Zigbee2MQTT owns the ' + EC() + ' through the bridge, so the gateway does not ask it.');
    setText(ui.cChildT, 'Children · ' + c.used);
    clear(ui.cChild);
    if (!c.list.length) add(ui.cChild, h('div.help', known ? 'No end devices have the coordinator as their parent in the last map.' : 'Not known yet.'));
    else for (const x of c.list) add(ui.cChild, h('div.efr-rt-row', h('span.mono', x.node_id), h('span.mono.efr-rt-eui', x.eui64), badge(x.name || 'End device', 'plain')));
    setText(ui.cNeighT, 'Neighbors · ' + nb.used);
    clear(ui.cNeigh);
    if (!nb.list.length) add(ui.cNeigh, h('div.help', known ? 'No routers reach it best in the last map.' : 'Not known yet.'));
    else for (const x of nb.list) add(ui.cNeigh, h('div.efr-rt-row', h('span.mono', x.node_id + (x.name ? ' · ' + x.name : '')), h('span.mono.efr-rt-eui', x.eui64),
      h('span.efr-rt-lqi', h('i', { style: 'width:' + Math.round(100 * (x.lqi || 0) / 255) + '%' })), h('span.dim.small', 'LQI ' + (x.lqi || 0))));
  }
  // (1.3.5) the map of what is around the router: SVG, drawn from its tables (no address but the IEEE ones it lists)
  function efrSvg(tag, attrs, kids) {
    const e = document.createElementNS('http://www.w3.org/2000/svg', tag);
    for (const k in attrs || {}) e.setAttribute(k, attrs[k]);
    for (const c of kids || []) if (c) e.appendChild(typeof c === 'string' ? document.createTextNode(c) : c);
    return e;
  }
  function efrLqiTone(q) { return q >= 150 ? 'ok' : q >= 80 ? 'warn' : 'crit'; }
  function efrShortName(x) {
    const n = x.name || x.node_id || '?';
    return n.length > 18 ? n.slice(0, 17) + '\u2026' : n;
  }
  function efrRouterMap(n, c, nb, joined, role) {
    const coordMe = role === 'coordinator';   // (1.10.0) the coordinator in the middle (ZIGMon's map), no parent
    const W = 760, H = 460, cx = W / 2, cy = H / 2 + 26;
    const svg = efrSvg('svg', { viewBox: '0 0 ' + W + ' ' + H, class: 'efr-map-svg', role: 'img', 'aria-label': 'The router and what is around it' });
    const links = efrSvg('g', { class: 'links' }), nodes = efrSvg('g', { class: 'nodes' });
    svg.appendChild(links);
    svg.appendChild(nodes);
    const node = (x, y, r, cls, label, sub, tip) => {
      const g = efrSvg('g', { class: 'node ' + cls, transform: 'translate(' + x.toFixed(1) + ',' + y.toFixed(1) + ')' });
      g.appendChild(efrSvg('title', {}, [tip]));
      g.appendChild(efrSvg('circle', { r: r + 5, class: 'halo' }));
      g.appendChild(efrSvg('circle', { r: r }));
      const below = y >= cy - 4;
      g.appendChild(efrSvg('text', { y: below ? r + 15 : -r - 9, 'text-anchor': 'middle', class: 'lbl' }, [label]));
      if (sub) g.appendChild(efrSvg('text', { y: below ? r + 28 : -r - 22, 'text-anchor': 'middle', class: 'sub' }, [sub]));
      nodes.appendChild(g);
    };
    const link = (x1, y1, x2, y2, cls, w) => links.appendChild(efrSvg('line', { x1: x1.toFixed(1), y1: y1.toFixed(1), x2: x2.toFixed(1), y2: y2.toFixed(1), class: cls, 'stroke-width': w || 2 }));
    // the parent: the coordinator (0x0000) or a router, above - its line in the tone of its LQI when it is a neighbour too
    const all = ((nb && nb.list) || []).slice(0, 26);
    const par = joined && n && n.parent_id ? all.find((x) => x.node_id === n.parent_id) : null;
    if (joined && n && n.parent_id) {
      const px = cx, py = 50, coord = n.parent_id === '0x0000';
      link(cx, cy, px, py, 'parent' + (par ? ' nb ' + efrLqiTone(par.lqi || 0) : ''), 3);
      const prs = n.parent_rssi !== undefined ? 'RSSI ' + n.parent_rssi + ' dBm' : '';
      node(px, py, 16, coord ? 'coord' : 'router', coord ? 'Coordinator' : (par && par.name) || 'Parent ' + n.parent_id,
        [prs, par ? 'LQI ' + par.lqi : ''].filter((x) => x).join(' · '),
        (coord ? 'The coordinator' : 'Its parent ' + n.parent_id) + (prs ? ' - ' + prs : '') + (par ? ', LQI ' + par.lqi : ''));
    }
    // the neighbours (routers it hears) on the inner ring, the children on the outer one - all round it but the top,
    // where its parent is
    const ns = all.filter((x) => x !== par);
    const R1 = 128, R2 = 176;
    // (one alone sits aslant below, its line clear of the router's own label)
    const around = (i, k, off) => -Math.PI / 2 + 0.55 + (2 * Math.PI - 1.1) * (k === 1 ? (off ? 0.62 : 0.38) : (i + (off || 0)) / Math.max(1, k - (off ? 0 : 1)));
    ns.forEach((x, i) => {
      const ang = around(i, ns.length);
      const x2 = cx + R1 * 1.35 * Math.cos(ang), y2 = cy + R1 * Math.sin(ang) * 0.9;
      const tone = efrLqiTone(x.lqi || 0);
      link(cx, cy, x2, y2, 'nb ' + tone, 1 + Math.min(3, (x.lqi || 0) / 80));
      node(x2, y2, 10, 'router ' + tone, efrShortName(x), 'LQI ' + x.lqi, (x.name ? x.name + ' · ' : '') + x.node_id + ' · ' + x.eui64 + ' · LQI ' + x.lqi
        + (x.in_cost !== undefined ? ' · cost in ' + x.in_cost + ' / out ' + x.out_cost : '') + (x.age !== undefined ? ' · age ' + x.age : ''));
    });
    // the children (end devices whose parent it is) on the outer ring, dashed
    const cs = ((c && c.list) || []).slice(0, 64);
    cs.forEach((x, i) => {
      const ang = around(i, cs.length, 0.5);
      const x2 = cx + R2 * Math.cos(ang) * 1.75, y2 = cy + R2 * Math.sin(ang) * 0.92;
      link(cx, cy, x2, y2, 'child', 1.4);
      node(x2, y2, 7, 'child' + (x.type === 'Sleepy' ? ' sleepy' : ''), cs.length > 14 ? '' : efrShortName(x), '',
        (x.name ? x.name + ' · ' : '') + x.node_id + ' · ' + x.eui64 + ' · ' + (x.type === 'Sleepy' ? 'sleepy end device' : 'end device'));
    });
    node(cx, cy, 22, 'me' + (joined ? '' : ' alone'), coordMe ? 'This coordinator' : 'This router', n && n.node_id ? n.node_id : joined ? '' : 'not joined',
      'This gateway\'s ' + EC() + ' as a Zigbee ' + (coordMe ? 'coordinator' : 'router') + (n && n.eui64 ? ' · ' + n.eui64 : ''));
    if (!joined) svg.appendChild(efrSvg('text', { x: cx, y: cy - 52, 'text-anchor': 'middle', class: 'empty' },
      [coordMe ? 'ZIGMon has sent no network map for this coordinator yet' : 'In no network yet - Join a network, then permit joining in Zigbee2MQTT / ZHA']));
    else if (!ns.length && !cs.length) svg.appendChild(efrSvg('text', { x: cx, y: cy + 74, 'text-anchor': 'middle', class: 'empty' },
      ['No neighbours or children heard yet - it fills in as the network talks through it']));
    return svg;
  }
  // (1.10.1) the CC2652P router with its console silent: its network, children and neighbours as ZIGMon's map has them
  // (Zigbee2MQTT's), in the console's shape - the same cards; marked as from ZIGMon
  // (1.10.2) an install's steps in words: the bar fills while it writes, then it is checked and started
  function efrPhaseWord(p) {
    return {erasing: 'erasing the flash', writing: 'writing', checking: 'checking it', restoring: 'it did not answer: putting back the one before',
      starting: 'starting it and asking what runs', looking: 'starting it and asking what runs'}[p] || p || 'writing';
  }

  function efrRouterFromMap(rt, ar, md) {
    rt = rt || {};
    if (rt.console || !ar || !ar.known) return rt;
    const ce = ar.center || {}, p = ce.parent || null;
    const c = ar.children || { used: 0, list: [] }, nb = ar.neighbors || { used: 0, list: [] };
    const out = Object.assign({}, rt);
    out.from_map = true;
    out.network = { state: ce.node_id ? 'joined' : 'unknown', node_id: ce.node_id, eui64: ce.eui64 || (md && md.ieee ? md.ieee.replace(/:/g, '') : undefined), parent_id: p ? p.node_id : undefined,
      stack: (md && md.firmware_label) || undefined };
    out.children = { used: c.used, list: c.list.map((x) => ({ node_id: x.node_id, eui64: x.eui64, type: 'End device', name: x.name })) };
    const nbl = nb.list.map((x) => ({ node_id: x.node_id, eui64: x.eui64, lqi: x.lqi || 0, in_cost: '-', out_cost: '-', name: x.name }));
    if (p && !nbl.some((x) => x.eui64 === p.eui64)) nbl.unshift({ node_id: p.node_id || '?', eui64: p.eui64, lqi: p.lqi || 0, in_cost: '-', out_cost: '-', name: p.name });
    out.neighbors = { used: nbl.length, list: nbl };
    return out;
  }
  const RT_STATE = { joined: ['ok', 'Joined'], joined_no_parent: ['warn', 'Joined, no parent'], joining: ['info', 'Joining'], no_network: ['warn', 'Not joined'],
    leaving: ['info', 'Leaving'], unknown: ['plain', 'Unknown'] };
  function efrPatchRouter(ctx, st, md, rt) {
    const ui = ctx.efrUi;
    rt = rt || {};
    const n = rt.network || null, cons = !!rt.console, up = st.state === 'router';
    const [k, w] = !up ? ['plain', st.state === 'flashing' ? 'Installing' : 'Not running'] : !cons ? ['warn', 'Console silent'] : n ? (RT_STATE[n.state] || RT_STATE.unknown) : ['info', 'Reading…'];
    ui.rBadge.className = 'badge ' + k;
    setText(ui.rBadge, w);
    setText(ui.rNote, !up ? (st.note || '') : !cons ? '' : n ? (n.state === 'joined' ? 'Routing in its Zigbee network.' : n.state === 'no_network' ? 'In no network: Join a network, then permit joining in Zigbee2MQTT / ZHA (it also looks by itself every 15 s).' : '') : 'Asking its console…');
    showEl(ui.rSilent, up && !cons);
    // (1.10.1) the CC2652P: Refresh asks its console again (every minute by itself); meanwhile ZIGMon's map fills the cards
    if (efrTI) setText(ui.rSilentT, rt.from_map
      ? 'What is below comes from ZIGMon\'s network map (Zigbee2MQTT\'s). Refresh asks its console again (it is asked every minute too); Raw UART listen below shows what the CC2652P sends.'
      : 'Refresh asks it again (it is asked every minute too); Raw UART listen below shows what the CC2652P sends. ZIGMon\'s network map fills these cards once it knows this router.');
    const joined = n && (n.state === 'joined' || n.state === 'joined_no_parent');
    ui.rKv.set('state', n ? (RT_STATE[n.state] || RT_STATE.unknown)[1] : '');
    ui.rKv.set('node', joined ? n.node_id : '');
    ui.rKv.set('eui', n ? n.eui64 : '');
    ui.rKv.set('pan', joined ? n.pan_id : '');
    ui.rKv.set('xpan', joined ? n.ext_pan_id : '');
    ui.rKv.set('chan', joined && n.channel !== undefined ? n.channel + ' (' + (2405 + 5 * (n.channel - 11)) + ' MHz)' : '');
    ui.rKv.set('tx', n && n.tx_power !== undefined ? n.tx_power + ' dBm (set by the router image)' : '');
    const pnb = joined && n.parent_id && rt.neighbors ? (rt.neighbors.list || []).find((x) => x.node_id === n.parent_id) : null;   // (1.10.0) a stack without its RSSI: its LQI
    ui.rKv.set('parent', joined && n.parent_id ? n.parent_id + (n.parent_id === '0x0000' ? ' (the coordinator)' : '') + (n.parent_rssi !== undefined ? ' · RSSI ' + n.parent_rssi + ' dBm' : pnb ? ' · LQI ' + pnb.lqi : '') : '');
    const c = rt.children, nb = rt.neighbors;
    ui.rKv.set('children', c ? c.used + (c.size !== undefined ? ' of ' + c.size : '') : '');
    ui.rKv.set('neigh', nb ? nb.used + (nb.size !== undefined ? ' of ' + nb.size : '') : '');
    ui.rKv.set('stack', n && n.stack ? (/^Z-Stack/.test(n.stack) ? '' : 'EmberZNet ') + n.stack : '');
    ui.rKv.set('upd', rt.from_map ? 'from ZIGMon\'s network map' + (rt.busy ? ' · asking its console…' : '') : rt.refreshed_ago !== undefined ? (rt.refreshed_at ? ago(rt.refreshed_at) : dur(rt.refreshed_ago) + ' ago') + (rt.busy ? ' · reading…' : '') : rt.busy ? 'reading…' : '');
    const la = rt.last_action, lsig = la ? [la.action, la.ok, la.msg, la.at].join('|') : '';
    if (ui.rLastSig !== lsig) {
      ui.rLastSig = lsig;
      clear(ui.rLast);
      const names = { join: 'Join a network', leave: 'Leave network', identify: 'Identify', refresh: 'Refresh' };
      if (la) add(ui.rLast, banner(la.ok ? 'ok' : 'warn', la.ok ? 'check' : 'alert', h('b', (names[la.action] || la.action) + ': '), la.msg || (la.ok ? 'done' : 'no answer'), la.at ? h('span.dim', ' · ' + ago(la.at)) : null));
    }
    const can = up && cons && !rt.busy && md && md.module_on;
    ui.rJoin.disabled = ui.rIdent.disabled = ui.rLeave.disabled = !can;
    ui.rRefresh.disabled = !(can || (efrTI && up && !rt.busy && md && md.module_on));   // (1.10.1) silent: asks its console again
    // the console line and the raw listen also with the console silent: the admin's diagnostics
    ui.rSend.disabled = ui.rListen.disabled = !(up && !rt.busy && md && md.module_on);
    ui.rRestart.disabled = !md || !md.module_on || !!md.switch;
    ui.rJoin.className = joined ? '' : 'primary';
    showEl(ui.rLeave, !!joined);
    // (1.3.5) the map: drawn again when what it shows changed
    const msig = JSON.stringify([joined, n && n.parent_id, n && n.parent_rssi, n && n.node_id, c, nb]);
    if (ui.rMapSig !== msig) {
      ui.rMapSig = msig;
      clear(ui.rMap);
      ui.rMap.appendChild(efrRouterMap(n, c, nb, joined));
      const named = [...((c && c.list) || []), ...((nb && nb.list) || [])].filter((x) => x.name).length;
      const all = ((c && c.list) || []).length + ((nb && nb.list) || []).length;
      setText(ui.rMapT, all ? named + ' of ' + all + ' named by ZIGMon' : '');
    }
    // the tables: rebuilt when they change
    const tsig = JSON.stringify([c, nb, rt.counters, rt.events]);
    if (ui.rTabSig !== tsig) {
      ui.rTabSig = tsig;
      setText(ui.rChildT, 'Children' + (c ? ' · ' + c.used + (c.size !== undefined ? ' of ' + c.size : '') : ''));
      clear(ui.rChild);
      if (!c) add(ui.rChild, h('div.help', cons ? 'Not read yet.' : 'Its console does not answer.'));
      else if (!c.list.length) add(ui.rChild, h('div.help', 'No end devices have this router as their parent.'));
      else for (const x of c.list) add(ui.rChild, h('div.efr-rt-row', h('span.mono', x.node_id), h('span.mono.efr-rt-eui', x.eui64), badge(x.type === 'Sleepy' ? 'Sleepy end device' : x.type === 'RxOn' ? 'End device (RX on)' : x.type, 'plain')));
      setText(ui.rNeighT, 'Neighbors' + (nb ? ' · ' + nb.used + (nb.size !== undefined ? ' of ' + nb.size : '') : ''));
      clear(ui.rNeigh);
      if (!nb) add(ui.rNeigh, h('div.help', cons ? 'Not read yet.' : 'Its console does not answer.'));
      else if (!nb.list.length) add(ui.rNeigh, h('div.help', 'No neighbors heard yet.'));
      else for (const x of nb.list) add(ui.rNeigh, h('div.efr-rt-row', h('span.mono', x.node_id + (x.node_id === '0x0000' ? ' · coordinator' : '')), h('span.mono.efr-rt-eui', x.eui64),
        h('span.efr-rt-lqi', h('i', { style: 'width:' + Math.round(100 * x.lqi / 255) + '%' })), h('span.dim.small', 'LQI ' + x.lqi + ' · cost ' + x.in_cost + '/' + x.out_cost + (x.age !== undefined ? ' · age ' + x.age : ''))));
      clear(ui.rCnt);
      for (const x of (rt.counters || []).slice(0, 12)) add(ui.rCnt, [h('dt', x.name), h('dd', Number(x.value).toLocaleString())]);
      if (!(rt.counters || []).length) add(ui.rCnt, [h('dt', ''), h('dd.dim', 'Not read yet.')]);
      const ev = rt.events || [];
      showEl(ui.rEv, !!ev.length);
      setText(ui.rEv, ev.join('\n'));
    }
    const cl = rt.console_last, csig = cl ? cl.line + '@' + cl.at + cl.answer.length : '';
    if (ui.rAnsSig !== csig) {
      ui.rAnsSig = csig;
      showEl(ui.rAns, !!cl);
      setText(ui.rAns, cl ? cl.answer.replace(/\n?> $/, '') || '(no answer)' : '');
      setText(ui.rAnsT, cl ? '> ' + cl.line + (cl.at ? ' · ' + ago(cl.at) : '') : '');
    }
    const rw = rt.raw_last, rsig = rw ? [rw.at, rw.bytes, rw.reset, rw.hex, JSON.stringify(rw.lines || {}), JSON.stringify(rw.watch || {}), rw.watch_hint].join('|') : '';
    if (ui.rRawSig !== rsig) {
      ui.rRawSig = rsig;
      showEl(ui.rRaw, !!rw);
      setText(ui.rRawT, rw ? (rw.bytes ? rw.bytes + ' bytes heard' + (rw.bytes > rw.shown ? ' (the first ' + rw.shown + ' shown)' : '') : 'Nothing heard')
        + ' in ' + Math.round(rw.ms / 1000) + ' s' + (rw.reset ? ' after a reset' : '') + (rw.at ? ' · ' + ago(rw.at) : '') : '');
      // (1.3.1) the lines' levels, and what a silent UART means
      const ln = rw && rw.lines, lines = ln ? '\n\nLines: the ' + EC() + '\'s TX ' + ln.efr_tx_before + (rw.reset ? ' before the reset, ' + ln.efr_tx_after + ' after' : '')
        + ' · RESET ' + ln.reset_before + (rw.reset ? ' / ' + ln.reset_after : '') + ' · BOOT ' + ln.boot_after : '';
      // (1.3.2) the ESP32's other lines, let go of during the same listen: level, changes, bytes decoded there
      const wa = rw && rw.watch, watch = wa ? Object.keys(wa).map((k) => {
        const x = wa[k];
        return '\nGPIO ' + x.gpio + ' (' + x.name + '): ' + x.before + (rw.reset ? ' before, ' + x.after + ' after' : '') + ' · ' + x.edges + ' changes' +
          (x.decoded ? ' · ' + x.bytes + ' bytes decoded at ' + (rw.baud || 115200) + ' baud' : '');
      }).join('') : '';
      setText(ui.rRaw, rw ? (rw.bytes ? rw.hex + '\n\n' + rw.text : '(nothing heard in ' + Math.round(rw.ms / 1000) + ' s)') + lines + watch +
        (rw.hint ? '\n\n' + rw.hint : '') + (rw.watch_hint ? '\n\n' + rw.watch_hint : '') : '');
    }
  }
  async function efrRouterPost(ctx, call, body, btn, what) {
    ctx.efr.busy = true;
    try {
      await withBusy(btn, async () => { ctx.efr.rt = await api('/m/efr32radio/x/' + call, body); toast(what, 'ok'); });
    } catch (e) { /* withBusy showed it */ }
    ctx.efr.busy = false;
    setTimeout(() => efrRefresh(ctx, true), 600);
  }
  function efrRouterLeave(ctx) {
    const word = (ctx.efr.rt && ctx.efr.rt.confirm_leave) || 'LEAVE';
    openSheet((p, close) => {
      const conf = textIn('', { autocomplete: 'off', placeholder: word, 'aria-label': 'Type ' + word });
      const go = h('button.danger', { onclick: async () => {
        if (conf.value.trim() !== word) { toast('Type ' + word + ' to confirm', 'warn'); conf.focus(); return; }
        await withBusy(go, async () => { ctx.efr.rt = await api('/m/efr32radio/x/router_leave', { confirm: word }); toast('The router leaves its network', 'ok'); close(); });
        efrRefresh(ctx, true);
      } }, icon('alert'), h('span', 'Leave network'));
      add(p, [h('h2', 'Leave the Zigbee network?'), h('p.lead', 'The router leaves its network: devices routed through it look for another way, and its children have to find a new parent. To come back it must join again (Join a network, with permit joining on in Zigbee2MQTT / ZHA).'),
        fld('Type ' + word + ' to confirm', conf), h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
    });
  }
  async function efrRouterConsole(ctx, btn) {
    const ui = ctx.efrUi, line = ui.rLine.value.trim();
    if (!line) { ui.rLine.focus(); return; }
    await efrRouterPost(ctx, 'router_console', { line }, btn, 'Sent to the router');
  }
  // ---- (radio modes) the settings, grouped, only those of the mode (the others' stay saved, folded away) ----
  const EFR_SET_GROUPS = [
    { title: 'BLE receiver', modes: ['zigmon'], keys: ['ble_rx', 'esp_scan', 'rssi_min', 'dedup_ms', 'filters'] },
    { title: 'BLE transmitter and 2.4 GHz remotes', modes: ['zigmon'], keys: ['ble_tx', 'gfsk'] },
    { title: 'Spectrum', modes: ['zigmon'], keys: ['spectrum', 'sweep_ms', 'sweep_step'] },
    { title: 'Radio', modes: ['zigmon'], keys: ['tx_power', 'rf_path'] },
    { title: 'Beacon', modes: ['zigmon'], keys: ['beacon', 'beacon_ms', 'ibeacon_uuid', 'ibeacon_major', 'ibeacon_minor'] },
    { title: 'TCP bridge', modes: ['zigbee_ncp'], keys: ['bridge_allow', 'bridge_eth_only', 'bridge_port'] },
    { title: 'TCP bridge', modes: ['thread_rcp'], keys: ['bridge_allow', 'bridge_eth_only', 'thread_port'] },
  ];
  // ---- (1.9.0) the SLZB-06U's CC2652P: what the EFR32's cards do not cover ----
  // An image for the CC2652P from disk: Intel hex (its records) or a whole-flash binary (352 KB). The gateway checks it again
  // (ti::imageCheck: its size, its vector table, a bootloader left on) before anything is erased.
  function efrTiImage(buf, name) {
    const r = { ok: false, kind: 'ti_image', why: '' };
    if (!buf.length) { r.why = 'an empty file'; return r; }
    const head = String.fromCharCode.apply(null, buf.subarray(0, Math.min(buf.length, 64)));
    if (head.charAt(0) === ':') {
      if (buf.length > 600 * 1024) { r.why = 'more than 600 KB of Intel hex'; return r; }
      if (!/^:[0-9A-Fa-f]{10}/.test(head)) { r.why = 'not Intel hex (its first record)'; return r; }
      r.ok = true; r.kind = 'ti_hex';
      return r;
    }
    if (/\.hex$/i.test(name || '')) { r.why = 'a .hex that is not Intel hex'; return r; }
    if (buf.length > 352 * 1024) { r.why = 'more than the CC2652P\'s 352 KB of flash'; return r; }
    if (buf.length < 1024) { r.why = 'too small for an image'; return r; }
    r.ok = true; r.kind = 'ti_bin';
    return r;
  }
  // a file dropped on Upload a .hex: what it is installed as (the mode), then the mode's switch with that upload
  async function efrTiUploadSheet(ctx, f) {
    const md = ctx.efr.md || {}, buf = new Uint8Array(await f.arrayBuffer()), g = efrTiImage(buf, f.name);
    const word = md.confirm_word || 'REPLACE';
    openSheet((p, close) => {
      add(p, [h('h2', 'Install ' + f.name), h('p.lead', 'On the CC2652P of this SLZB-06U, over its TI ROM bootloader (in the chip: never written).')]);
      if (!g.ok) { add(p, [banner('crit', 'alert', h('b', f.name + ': not installable'), h('div', g.why)), h('div.actions', h('button', { onclick: close }, 'Close'))]); return; }
      add(p, kv([['File', f.name], ['Size', bytes(buf.length)], ['Kind', EFR_KIND[g.kind] || g.kind]]));
      const modes = md.modes || [];
      let target = md.mode || 'zigbee_ncp';
      const warnBox = h('div');
      const showWarn = () => {
        clear(warnBox);
        const m = modes.find((x) => x.id === target);
        if (m && m.warning && target !== md.mode) add(warnBox, banner('warn', 'alert', h('b', 'Before you switch: '), m.warning));
      };
      add(p, [h('div.sub-h', 'Install as'), segmented(modes.map((m) => [m.id, m.label + (m.id === md.mode ? ' · this mode' : '')]), target, (v) => { target = v; showWarn(); }).el, warnBox,
        h('div.help', 'The file does not say what it is: choose the mode it is the image of. Afterwards the gateway looks at what runs.')]);
      showWarn();
      const conf = textIn('', { placeholder: word, autocomplete: 'off', 'aria-label': 'Type REPLACE' });
      const go = h('button.primary', { onclick: async () => {
        if (conf.value.trim() !== word) { toast('Type ' + word + ' to confirm', 'warn'); conf.focus(); return; }
        await withBusy(go, async () => {
          try {
            const b = await api('/m/efr32radio/x/upload_begin', { size: buf.length, name: f.name });
            const chunk = b.chunk || 4096;
            for (let o = 0; o < buf.length; o += chunk) {
              const part = buf.subarray(o, Math.min(buf.length, o + chunk));
              let s = '';
              for (let i = 0; i < part.length; i++) s += String.fromCharCode(part[i]);
              await api('/m/efr32radio/x/upload_chunk', { offset: o, data: btoa(s) });
              go.lastChild.textContent = 'Uploading ' + Math.round((o + part.length) * 100 / buf.length) + '%';
            }
            ctx.efr.md = await api('/m/efr32radio/x/mode_set', { mode: target, source: 'upload', confirm: conf.value.trim(), name: f.name });
          } catch (e) { api('/m/efr32radio/x/upload_cancel', {}).catch(() => {}); throw e; }
          toast('Installing ' + f.name, 'ok');
          close();
        });
        efrRefresh(ctx, true);
      } }, icon('upload'), h('span', 'Install'));
      add(p, [fld('Type ' + word + ' to confirm', conf), h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
    });
  }
  // the Z-Stack router: it says nothing over the UART - what the gateway knows of it (its image, the chip), Check again and a restart
  function efrSettings(page, ctx, fields) {
    ctx.efrSet = { el: h('div.efr-settings'), fields, sig: '' };
    add(page, ctx.efrSet.el);
    efrDrawSettings(ctx);
  }
  function efrDrawSettings(ctx) {
    const S2 = ctx.efrSet;
    if (!S2) return;
    const mode = efrModeOf(ctx);
    if (S2.sig === mode || isBusy(S2.el) || S2.el.contains(document.activeElement)) return;
    S2.sig = mode;
    clear(S2.el);
    const byKey = {};
    for (const f of S2.fields) byKey[f.key] = f;
    const used = new Set();
    const mine = [], other = [];
    for (const g of EFR_SET_GROUPS) {
      const fs = g.keys.map((k) => byKey[k]).filter(Boolean);
      if (!fs.length) continue;
      if (g.modes.includes(mode)) { mine.push([g.title, fs]); fs.forEach((f) => used.add(f.key)); }
    }
    for (const g of EFR_SET_GROUPS) {
      const fs = g.keys.map((k) => byKey[k]).filter((f) => f && !used.has(f.key));
      if (!fs.length) continue;
      const have = other.find((x) => x[0] === g.title);
      if (have) for (const f of fs) { if (!have[1].includes(f)) have[1].push(f); } else other.push([g.title, fs.slice()]);
      fs.forEach((f) => used.add(f.key));
    }
    const rest = S2.fields.filter((f) => !used.has(f.key));
    if (rest.length) mine.push(['Other', rest]);
    const form = h('form.card.efr-set');
    const groupEl = ([title, fs]) => h('div.efr-set-g', h('div.sub-h', title), h('div.form-grid', fs.map((f) => fieldEl(f, ctx.d.settings[f.key], 'edit'))));
    if (mine.length) add(form, mine.map(groupEl));
    else add(form, h('div.help', mode === 'zigbee_router' ? 'Nothing to set here for the router: its channel, network and TX power are the router image\'s own (it takes them from the network it joins).' : 'Nothing to set for this mode.'));
    if (other.length) {
      const names = { zigmon: 'ZIGMon radio', zigbee_ncp: 'the coordinator', thread_rcp: 'the Thread RCP' };
      const of = [...new Set(EFR_SET_GROUPS.filter((g) => !g.modes.includes(mode)).flatMap((g) => g.modes))].map((m) => names[m]).filter(Boolean).join(', ');
      add(form, h('details.efr-set-other', h('summary', 'Settings of other modes (' + of + ')'), h('div.help', 'Kept as they are; they apply when the ' + EC() + ' runs in that mode.'), other.map(groupEl)));
    }
    const save = h('button.primary', { type: 'submit' }, 'Save settings');
    add(form, h('div.card-foot', { style: 'padding-top:4px' }, save));
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      withBusy(save, async () => {
        await api('/m/efr32radio/settings', readForm(form, S2.fields, 'edit'));
        ctx.d = await api('/m/efr32radio');
        toast('Saved', 'ok');
        S2.sig = '';
        efrRefresh(ctx, true);
      });
    });
    add(S2.el, [section('Settings', h('span.dim.small', 'for ' + (MODE_NAME[mode] || mode))), form]);
  }
  async function efrModePost(ctx, call, body, btn, what) {
    ctx.efr.busy = true;
    try {
      await withBusy(btn, async () => { ctx.efr.md = await api('/m/efr32radio/x/' + call, body); toast(what, 'ok'); });
    } catch (e) { /* withBusy showed it */ }
    ctx.efr.busy = false;
    setTimeout(() => efrRefresh(ctx, true), 400);
  }
  // the switch: where the image comes from, the warning when a coordinator stops, the typed confirm
  // (1.3.1) pre: {src, variant} - a row of Images from GitHub opens it with its own image chosen
  function efrModeSheet(ctx, id, pre) {
    const md = ctx.efr.md || {}, m = (md.modes || []).find((x) => x.id === id) || {};
    openSheet((p, close) => {
      // (1.3.2) the mode's images ZIGMon offers: "From ZIGMon" (ZIGMon sends the image, its SHA-256 checked by the gateway)
      const zimgs = efrZigImgs.filter((x) => x.mode === id).sort((a, b) => (a.variant ? 1 : 0) - (b.variant ? 1 : 0));
      const srcs = id === 'zigmon' && m.image !== 'pinned' ? [['builtin', 'Built in']] : m.image === 'pinned' ? [['github', 'From GitHub (pinned)']] : [];
      if (zimgs.length) srcs.push(['zigmon', 'From ZIGMon']);
      if (id !== 'zigmon' || efrTI) srcs.push(['upload', 'Upload a ' + EIMG()]);
      srcs.push(['none', 'Already installed']);
      let src = pre && srcs.some((x) => x[0] === pre.src) ? pre.src : srcs[0][0], buf = null, fname = '';
      // (variants) which build of the mode the source gives: the standard one, or ZIGMon's variant (the running one marked -
      // only when its build is known)
      const pins = efrPins(md, id), curV = efrCurVariant(md, id);
      const listOf = (s) => (s === 'zigmon' ? zimgs : s === 'github' ? pins : []);
      const pick = (list, want) => (list.some((x) => (x.variant || '') === want) ? want : list.some((x) => (x.variant || '') === curV) ? curV : (list[0] && list[0].variant) || '');
      let variant = pick(listOf(src), pre ? pre.variant || '' : curV === null ? '' : curV);
      const varBox = h('div.efr-variants', { hidden: true });
      const showVariants = () => {
        clear(varBox);
        const list = listOf(src);
        if (list.length < 2) return;
        if (!list.some((x) => (x.variant || '') === variant)) variant = pick(list, variant);
        const vseg = segmented(list.map((x) => {
          const [main, sub] = efrVariantParts(id, x), run = md.mode === id && curV !== null && (x.variant || '') === curV;
          const subs = [sub, run ? 'installed' : ''].filter((y) => y).join(' · ');
          return [x.variant || '', [h('span.seg-main', main), subs ? h('span.seg-sub', subs) : null]];
        }), variant, (v) => { variant = v; showSrc(); });
        add(varBox, [h('div.sub-h', 'Build'), vseg.el]);
      };
      const conf = textIn('', { autocomplete: 'off', placeholder: md.confirm_word || 'REPLACE', 'aria-label': 'Type REPLACE' });
      const inp = h('input', { type: 'file', accept: efrTI ? '.hex,.bin' : '.gbl', hidden: true });
      const fileInfo = h('div.fw-detail');
      const zone = h('label.fw-drop', icon('upload'), h('div.t', 'Choose the ' + (efrTI ? '.hex or .bin' : '.gbl')), h('div.s', m.product + ' for ' + EBOARD() + (m.baud ? ' (' + m.baud + ' baud' + (m.flow ? ', software flow control' : '') + ')' : '')), inp);
      const upBox = h('div', zone, fileInfo);
      const help = h('div.help');
      const showSrc = () => {
        showEl(upBox, src === 'upload');
        const list = listOf(src);
        showEl(varBox, list.length > 1);
        const vp = list.find((x) => (x.variant || '') === variant);
        const what = vp ? ': ' + vp.product + ' ' + vp.version + (vp.variant ? ' (' + (vp.variant_label || vp.variant) + ')' : '') + (vp.file ? ', ' + vp.file : '') + '.' : '.';
        setText(help, src === 'github' ? 'The gateway fetches the image pinned in the signed release (Updates from GitHub must be on), checks its size and SHA-256, then installs it' + (pins.length > 1 ? what : '.')
          : src === 'zigmon' ? 'ZIGMon sends the image from its repository (fetched from the signed release, checked there); the gateway checks its SHA-256 and kind, then installs it' + what +
            ' ZIGMon does so if it allows install requests from gateways; otherwise it says so here, and an administrator can send it from ZIGMon (Send now).'
          : src === 'none' ? 'Nothing is written: the gateway only looks for ' + m.product + ' (for an image installed with other tools).'
          : src === 'builtin' ? 'ZIGMon radio, built into this gateway firmware.' : 'Its kind is checked (a Zigbee image for the Zigbee modes, a Thread image for the RCP).');
      };
      const seg = segmented(srcs, src, (v) => { src = v; showVariants(); showSrc(); });
      showVariants();
      inp.addEventListener('change', async () => {
        const f = inp.files[0];
        if (!f) return;
        buf = new Uint8Array(await f.arrayBuffer());
        fname = f.name;
        const g = efrTI ? efrTiImage(buf, f.name) : efrGbl(buf);
        clear(fileInfo);
        if (!g.ok) { buf = null; add(fileInfo, banner('crit', 'alert', h('b', f.name + ': not installable'), h('div', g.why))); return; }
        add(fileInfo, kv([['File', f.name], ['Size', bytes(buf.length)], ['Kind', EFR_KIND[g.kind] || g.kind]]));
      });
      const warn = m.warning ? banner('warn', 'alert', h('b', 'Before you switch: '), m.warning) : null;
      const go = h('button.primary', { onclick: async () => {
        if (conf.value.trim() !== (md.confirm_word || 'REPLACE') && (src !== 'none' || m.warning)) { toast('Type ' + (md.confirm_word || 'REPLACE') + ' to confirm', 'warn'); conf.focus(); return; }
        if (src === 'upload' && !buf) { toast('Choose the ' + (efrTI ? '.hex or .bin' : '.gbl') + ' first', 'warn'); return; }
        await withBusy(go, async () => {
          if (src === 'upload') {
            try {
              const b = await api('/m/efr32radio/x/upload_begin', efrTI ? { size: buf.length, name: fname } : { size: buf.length });
              const chunk = b.chunk || 4096;
              for (let o = 0; o < buf.length; o += chunk) {
                const part = buf.subarray(o, Math.min(buf.length, o + chunk));
                let s = '';
                for (let i = 0; i < part.length; i++) s += String.fromCharCode(part[i]);
                await api('/m/efr32radio/x/upload_chunk', { offset: o, data: btoa(s) });
                go.lastChild.textContent = 'Uploading ' + Math.round((o + part.length) * 100 / buf.length) + '%';
              }
            } catch (e) { api('/m/efr32radio/x/upload_cancel', {}).catch(() => {}); throw e; }
          }
          if (src === 'zigmon') {   // (1.3.2) asked of ZIGMon: it sends the image (begin {mode, variant}), the gateway switches then
            ctx.efr.fw = await api('/m/efr32radio/x/fw_mode_request', Object.assign({ mode: id, confirm: conf.value.trim() }, variant ? { variant } : {}));
            toast('Asked ZIGMon to send ' + m.label + (variant ? ' (' + variant + ')' : ''), 'ok');
            close();
            return;
          }
          ctx.efr.md = await api('/m/efr32radio/x/mode_set', Object.assign({ mode: id, source: src, confirm: conf.value.trim() }, src === 'upload' && fname ? { name: fname } : {},
            src === 'github' && variant ? { variant } : {}));
          toast('Switching to ' + m.label, 'ok');
          close();
        });
        efrRefresh(ctx, true);
      } }, icon('radio'), h('span', md.mode === id ? 'Install' : 'Switch'));
      add(p, [h('h2', md.mode === id ? 'Install ' + m.label : 'Switch to ' + m.label), h('p.lead', id === 'zigbee_ncp' ? 'The ' + EC() + ' becomes a Zigbee coordinator for Zigbee2MQTT or ZHA, reached over the network at TCP ' + m.port + ' (adapter "' + (efrTI ? 'zstack' : 'ember') + '").'
        : id === 'thread_rcp' ? 'The ' + EC() + ' becomes an OpenThread radio co-processor for a border router on another host, reached at TCP ' + m.port + '.'
        : id === 'zigbee_router' ? 'The ' + EC() + ' becomes a Zigbee router that joins your network on its own: it extends the mesh; nothing is bridged.'
        : 'ZIGMon\'s own radio firmware: BLE receive and send, the 2.4 GHz remotes, the spectrum.'),
        m.third_party ? h('div.help', efrTI ? 'A TI Z-Stack (Koenkk\'s builds, or ZIGMon\'s build of them) or SMLIGHT\'s OpenThread RCP - not ZIGMon\'s own firmware. ZIGMon only installs it over the chip\'s ROM bootloader and bridges its UART.' : 'A Silicon Labs stack (EmberZNet / OpenThread), built by others (a community build or SMLIGHT\'s) - not by ZIGMon. ZIGMon only installs it and bridges its UART.') : null,
        h('div.sub-h', 'The image'), seg.el, varBox, help, upBox, warn, fld('Type ' + (md.confirm_word || 'REPLACE') + ' to confirm', conf),
        h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
      showSrc();
    });
  }
  // a RAIL status as the radio sent it (an sl_status_t): its name and its number in hex ("invalid parameter (0x21)")
  function efrStatus(n, name) {
    const hex = '0x' + Number(n || 0).toString(16).toUpperCase().padStart(2, '0');
    return name ? name + ' (' + hex + ')' : 'status ' + hex;
  }
  // (1.3.0) the link test and the radio self-test
  function efrDiagCard(ctx, ui) {
    ui.ping = h('button', { onclick: (e) => efrPost(ctx, 'link_test', { n: 50 }, e.currentTarget, '50 pings to the ' + EC()) }, icon('refresh'), 'Link test');
    ui.self = h('button.primary', { onclick: (e) => efrPost(ctx, 'self_test', {}, e.currentTarget, 'The radio self-test runs (1 s)') }, icon('wave'), 'Radio self-test');
    ui.pingOut = h('div.efr-diag-line');
    ui.selfKv = liveKv([['rx', 'Receive'], ['rssi', 'RSSI'], ['tx', 'Send'], ['ev', 'Radio events']]);
    ui.verdict = h('div');
    return h('div.card.efr-diag', h('h2', icon('gauge'), 'Diagnostics'),
      h('div.help', 'Link test: 50 pings over the UART, their round trips. Radio self-test: the ' + EC() + ' listens on 2440 MHz for 1 s (RSSI), then sends one advertisement and waits for its TX done.'),
      h('div.gap'), h('div.sub-h', 'Link'), ui.pingOut, h('div.sub-h', 'Radio'), ui.selfKv.el, ui.verdict, foot(h('div.left'), h('div.row', ui.ping, ui.self)));
  }
  function efrPatchDiag(ctx, st) {
    const ui = ctx.efrUi, lt = st.link_test || {}, t = st.self_test || {};
    const ready = st.state === 'ready';
    ui.ping.disabled = ui.self.disabled = !ready || lt.running || t.running;
    setText(ui.pingOut, lt.sent ? lt.answered + ' of ' + lt.sent + ' answered' + (lt.retried ? ' (' + lt.retried + ' after a retry)' : '') +
      (lt.answered ? ' · round trip ' + (lt.min_us / 1000).toFixed(1) + ' / ' + (lt.avg_us / 1000).toFixed(1) + ' / ' + (lt.max_us / 1000).toFixed(1) + ' ms (min / avg / max)' : '') +
      (lt.running ? ' · running…' : lt.at ? ' · ' + ago(lt.at) : '') : (lt.running ? 'running…' : ready ? 'Not run yet.' : 'Needs ZIGMon radio running' + (st.mode && st.mode !== 'zigmon' ? ' (this mode: ' + (MODE_NAME[st.mode] || st.mode).replace(/^the /, '') + ')' : '') + '.'));
    const has = t.rssi_valid !== undefined;
    ui.selfKv.set('rx', has ? (t.rx_status === 255 ? 'the scan PHY did not load' + (t.rx_step ? ' (' + t.rx_step + ')' : '') : t.rx_status ? 'refused: ' + (t.rx_step || 'RAIL_StartRx') + ' ' + efrStatus(t.rx_status, t.rx_status_name) : 'started · ' + t.radio_state) : t.running ? 'running…' : '');
    ui.selfKv.set('rssi', has ? (t.rssi_valid ? t.rssi_valid + ' valid samples · ' + t.rssi_min + ' to ' + t.rssi_max + ' dBm, average ' + t.rssi_avg : 'no valid sample (' + t.rssi_invalid + ' invalid)') : '');
    ui.selfKv.set('tx', has ? (t.tx_status === 255 ? 'the BLE PHY did not load' + (t.tx_step ? ' (' + t.tx_step + ')' : '') : t.tx_status ? 'refused: ' + (t.tx_step || 'RAIL_StartTx') + ' ' + efrStatus(t.tx_status, t.tx_status_name) : t.tx_done === 'sent' ? 'sent, TX done after ' + t.tx_ms + ' ms' : t.tx_done === 'failed' ? 'aborted' : 'no TX done event') : '');
    ui.selfKv.set('ev', has ? t.rail_events + ' during the test · RF path ' + t.rf_path : '');
    const v = t.at ? (t.verdict ? 'v:' + t.verdict : 'ok') : '';
    if (ui.verdictSig !== v) {
      ui.verdictSig = v;
      clear(ui.verdict);
      if (t.at) add(ui.verdict, t.verdict ? banner('crit', 'alert', h('b', 'Our radio set-up: '), t.verdict) : banner('ok', 'check', h('b', 'The receiver and the transmitter work'), ' · ' + ago(t.at)));
    }
  }
  // (1.3.1) the radio's firmware, laid out as the gateway's own Firmware page: what runs (a card), then
  //   Images from ZIGMon  - ZIGMon radio built into this gateway firmware, and the versions ZIGMon offers;
  //   Images from GitHub  - the signed release: ZIGMon radio and every mode's pinned image, each build (variant); one check;
  //                         its own source (a fork's esp32/dist/), the release key's signature still required;
  //   Upload a .gbl       - a drop zone.
  // Every image is a row with its own action: Installed (Install again…), Install… (another build of the mode), Switch… (another mode).
  // Each install is checked afterwards; ZIGMon radio is put back when a mode's image does not answer.
  function efrFwCard(ctx, ui) {
    ui.fwBadge = h('span.badge.plain');
    ui.fwRun = h('div.fw-ver');
    ui.fwRunSub = h('div.dim.small');
    ui.fwProg = h('div.fw-sending', { hidden: true });
    ui.fwProgT = h('span');
    ui.fwProgB = h('b');
    ui.fwProgI = h('i', { style: 'width:2%' });
    add(ui.fwProg, [h('div.mem-row', ui.fwProgT, ui.fwProgB), h('div.fw-bar', ui.fwProgI)]);
    ui.fwLast = h('div');
    ui.fwWarn = h('div.efr-warn', { hidden: true }, icon('alert'), h('div', h('b', 'It does not run ZIGMon radio'),
      h('div', 'Installing ZIGMon radio replaces it (Zigbee on this stick stops). The bootloader stays, so it can be put back any time (Upload a ' + EIMG() + ').')));
    ui.keptT = h('div.help');
    const run = h('div.card.efr-fw', h('h2', icon('chip'), 'Radio firmware', h('span.right', ui.fwBadge)),
      h('div.efr-fw-run', h('div', ui.fwRun, ui.fwRunSub)), ui.fwProg, ui.fwLast, ui.fwWarn, ui.keptT,
      foot(h('div.help', 'Every install goes through ' + EBL() + '. A ZIGMon radio that does not answer within a few seconds is replaced by the one that ran before; a mode\'s image that does not answer, by ZIGMon radio.')));
    // ---- Images from ZIGMon ----
    ui.zCheck = h('button.small', { onclick: (e) => withBusy(e.currentTarget, async () => {
      await efrRefresh(ctx, true);
      const n = ((ctx.efr.fw || {}).offer || []).length;
      toast(n ? n + ' version' + (n === 1 ? '' : 's') + ' offered by ZIGMon' : 'ZIGMon offers nothing yet', 'ok');
    }) }, icon('refresh'), 'Check for updates');
    ui.req = h('div');
    ui.zList = h('div');
    ui.conf = textIn('', { autocomplete: 'off', placeholder: 'REPLACE', 'aria-label': 'Type REPLACE' });
    ui.confFld = fld('Type REPLACE to replace the firmware', ui.conf);
    ui.zHelp = h('div.help');
    const zig = h('div.card.efr-fw-zig', ui.req, ui.zList, ui.confFld, ui.zHelp);
    // ---- Images from GitHub: one check (ZIGMon radio's build and every pinned image of the same signed release) ----
    ui.ghCheck = h('button.small', { onclick: (e) => efrFwPost(ctx, 'fw_github_check', {}, e.currentTarget, 'Checking GitHub') }, icon('refresh'), 'Check GitHub');
    ui.ghSw = h('input', { type: 'checkbox' });
    ui.ghSw.addEventListener('change', () => withBusy(null, async () => {
      const on = ui.ghSw.checked;
      try { await api('/fw/github/settings', { github: on }); toast('Updates from GitHub ' + (on ? 'on' : 'off'), 'ok'); } catch (e) { ui.ghSw.checked = !on; throw e; }
      efrRefresh(ctx, true);
    }));
    ui.ghState = h('div');
    ui.ghList = h('div');
    ui.ghSrc = h('div');
    const gh = h('div.card.fw-gh.efr-fw-gh', switchFld(ui.ghSw, 'Updates from GitHub',
      'The same switch as on the Firmware page. The images are listed in the signed firmware.json: the gateway checks the ZIGMon release key\'s signature, then each image\'s size and SHA-256 before it installs it.'),
    ui.ghState, ui.ghList, ui.ghSrc);
    // ---- Upload a .gbl ----
    ui.upInp = h('input', { type: 'file', accept: efrTI ? '.hex,.bin' : '.gbl', hidden: true });
    ui.upZone = h('label.fw-drop', icon('upload'), h('div.t', 'Drop a ' + (efrTI ? '.hex or .bin' : '.gbl') + ' here'), h('div.s', 'or click to choose the file'), ui.upInp);
    const pick = (f) => { if (f) efrUploadSheet(ctx, f); ui.upInp.value = ''; };
    ui.upInp.addEventListener('change', () => pick(ui.upInp.files[0]));
    ui.upZone.addEventListener('dragover', (e) => { e.preventDefault(); if (!ui.upInp.disabled) ui.upZone.classList.add('over'); });
    ui.upZone.addEventListener('dragleave', () => ui.upZone.classList.remove('over'));
    ui.upZone.addEventListener('drop', (e) => { e.preventDefault(); ui.upZone.classList.remove('over'); if (!ui.upInp.disabled && e.dataTransfer.files[0]) pick(e.dataTransfer.files[0]); });
    const up = h('div.card.efr-fw-up', h('h2', icon('upload'), 'Install from a file'), ui.upZone,
      h('div.help', { style: 'margin-top:14px' }, efrTI ? ['ZIGMon radio, a Zigbee image (Z-Stack: installed as the coordinator or the router) or a Thread RCP (OpenThread) for the CC2652P of the SLZB-06U - ',
        'Koenkk\'s Z-Stack firmware too (github.com/Koenkk/Z-Stack-firmware, CC1352P2_CC2652P_launchpad), as Intel hex or a whole-flash .bin. Its records and size are checked here, again by the gateway; an image that turns the ROM bootloader off is refused.']
        : ['ZIGMon radio, a Zigbee image (EmberZNet: installed as the coordinator or the router) or a Thread RCP (OpenThread) for the EFR32MG26 of the SLZB-06Mg26 - ',
        'SMLIGHT\'s Zigbee firmware too (smlight.tech, Flasher / firmware). Its tags and CRC are checked here, again by the gateway; a bootloader upgrade is refused.']));
    // (1.10.0) the CC2652P as the EFR32: ZIGMon radio built in, the modes' images ZIGMon offers (its repository's)
    return h('div.efr-fw-area', run, section('Images from ZIGMon', ui.zCheck), zig, section('Images from GitHub', ui.ghCheck), gh, section('Upload a ' + EIMG()), up);
  }
  function efrInstallBuiltin(ctx, btn) {
    const st = ctx.efr.st || {}, fw = ctx.efr.fw || {}, b = fw.builtin || st.builtin || {}, run = (fw.running || {}).version;
    const ours = st.firmware === 'zigmon';
    if (!ours && ctx.efrUi.conf.value.trim() !== st.confirm_word) { toast('Type ' + st.confirm_word + ' to confirm', 'warn'); ctx.efrUi.conf.focus(); return; }
    const down = ours && run && vcmp(b.version, run) < 0;
    const go = () => efrPost(ctx, 'install', { source: 'builtin', confirm: ctx.efrUi.conf.value.trim(), downgrade: !!down }, btn, 'Installing ZIGMon radio ' + b.version);
    if (!down) return go();
    confirmSheet('Downgrade to ' + b.version + '?', 'ZIGMon radio ' + b.version + ' is older than the running ' + run + '. It is checked after the install; if it does not answer, ' + run + ' goes back.', 'Downgrade', 'danger').then((ok) => { if (ok) go(); });
  }
  // a row of an image list, as the Firmware page's: its name, badges, size, lines below, the SHA-256; its action at the right
  function efrImgRow(attrs, title, badges, size, lines, sha, btn) {
    return h('div.item.fw-item', attrs, h('div.fw-item-main',
      h('div.row', h('span.t', title), badges, size ? h('span.s', bytes(size)) : null),
      lines.filter((x) => x).map((x) => (x.nodeType ? x : h('div.s', x))),
      sha ? h('div.s.mono', 'SHA-256 ' + String(sha).slice(0, 16) + '…') : null), btn);
  }
  function efrPatchFw(ctx, st, fw) {
    const ui = ctx.efrUi;
    fw = fw || {};
    efrZigImgs = (fw.offer_images || []).filter((x) => !x.board || !fw.board || x.board === fw.board);
    const md = ctx.efr.md || {}, mode = efrModeOf(ctx), third = mode !== 'zigmon';
    const ins = st.install || {}, sw = md.switch;
    const fwBusy = !!(fw.state && fw.state !== 'idle');
    const busy = !!(fwBusy || ins.running || sw || st.state === 'flashing');
    const ours = st.firmware === 'zigmon', run = fw.running || {}, rv = run.version || (ours && st.info ? st.info.version : '');
    const b = fw.builtin || st.builtin || {};
    // ---- what runs ----
    if (third) {
      const cur = (md.modes || []).find((m) => m.id === md.mode) || {}, ms = md.mode_state;
      ui.fwBadge.className = 'badge ' + (busy ? 'info' : !st.on ? 'plain' : ms === 'running' || ms === 'assumed' ? 'ok' : 'warn');
      setText(ui.fwBadge, busy ? 'Installing' : !st.on ? 'Module off' : ms === 'running' ? 'Running' : ms === 'assumed' ? 'Assumed running' : 'Not running');
      setText(ui.fwRun, efrImageLabel(md) || cur.label || '');
      ui.fwRun.className = 'fw-ver efr-fw-other';
      setText(ui.fwRunSub, !st.on ? 'the module is off: the ' + EC() + ' is held in reset' : (md.label || '') + ' · on the ' + EC() + (efrTI ? ' · a Texas Instruments stack, not ZIGMon radio' : ' · a Silicon Labs stack, not built by ZIGMon'));
      showEl(ui.fwWarn, false);
      setText(ui.keptT, '');
    } else {
      const offers0 = (fw.offer || []).filter((o) => !o.board || o.board === fw.board);
      const newer = ours ? offers0.some((o) => vcmp(o.version, rv) > 0) : offers0.length > 0;
      const [bk, bw] = busy ? ['info', 'Updating'] : !st.on ? ['plain', 'Module off'] : !ours ? ['warn', st.firmware === 'unknown' ? 'Unknown' : 'Not ZIGMon radio'] : newer || vcmp(b.version, rv) > 0 ? ['info', 'Update available'] : ['ok', 'Up to date'];
      ui.fwBadge.className = 'badge ' + bk;
      setText(ui.fwBadge, bw);
      setText(ui.fwRun, ours ? 'ZIGMon radio ' + (rv || '') : st.firmware_label || 'unknown');
      ui.fwRun.className = ours ? 'fw-ver' : 'fw-ver efr-fw-other';   // another firmware's long name: smaller
      setText(ui.fwRunSub, ours ? 'running on the ' + EC() + ' · ' + (fw.target || 'efr32mg26') : st.state === 'off' ? 'the module is off: the ' + EC() + ' is held in reset' : 'not ZIGMon\'s radio firmware');
      showEl(ui.fwWarn, !ours && st.on && st.state !== 'starting');
      const k = fw.kept;
      setText(ui.keptT, k ? 'Kept to go back to: ZIGMon radio ' + k.version + (k.data_partition ? ' (also on the data partition)' : ' (in memory, until a restart)') : '');
    }
    // an install going on: written, checked, or the one before going back
    showEl(ui.fwProg, busy);
    if (busy) {
      const upd = fw.update;
      if (third || sw) {
        const pct = sw ? sw.progress : ins.total ? Math.round(100 * ins.sent / ins.total) : 0;
        setText(ui.fwProgT, 'Installing ' + (MODE_NAME[(sw && sw.to) || md.mode] || 'the image') + ' · ' + efrPhaseWord((sw && sw.phase) || ins.phase));
        setText(ui.fwProgB, pct + '%');
        ui.fwProgI.style.width = Math.max(2, pct) + '%';
      } else {
        const phase = fw.state === 'receiving' ? 'Receiving from ZIGMon' : ins.phase === 'checking' ? 'Checking that it answers' : ins.phase === 'restoring' ? 'It did not answer: putting back the one before' : 'Writing over XMODEM';
        setText(ui.fwProgT, phase + (upd && upd.version ? ' · ' + upd.version : ''));
        const pct = fw.progress || 0;
        setText(ui.fwProgB, fw.state === 'receiving' && upd ? bytes(upd.received || 0) + ' of ' + bytes(upd.size || 0) + ' · ' + pct + '%' : ins.total ? bytes(ins.sent) + ' of ' + bytes(ins.total) + ' · ' + pct + '%' : '');
        ui.fwProgI.style.width = Math.max(2, pct) + '%';
      }
    }
    // the last install: ZIGMon radio's (fw.last), or the mode's ("Installed the Zigbee router: 304 KB written")
    const la = third ? md.last : fw.last;
    const lsig = la && (third ? la.at : true) && !busy ? [third ? 'm' : 'z', la.ok, la.restored, la.msg, la.at, md.mode].join('|') : '';
    if (ui.lastSig !== lsig) {
      ui.lastSig = lsig;
      clear(ui.fwLast);
      if (lsig && third) {
        const what = (la.msg || '').split(';')[0].replace(/^\s+|\s+$/g, '');
        add(ui.fwLast, banner(la.ok ? 'ok' : la.restored ? 'warn' : 'crit', la.ok ? 'check' : 'alert',
          h('b', la.ok ? 'Installed ' + (MODE_NAME[md.mode] || md.label) + ': ' : la.restored ? 'Not installed, ZIGMon radio is back: ' : 'Not installed: '), la.ok ? what : la.msg, la.at ? h('span.dim', ' · ' + ago(la.at)) : null));
      } else if (lsig) {
        add(ui.fwLast, banner(la.ok ? 'ok' : la.restored ? 'warn' : 'crit', la.ok ? 'check' : 'alert',
          h('b', la.ok ? 'Installed: ' : la.restored ? 'Not installed, the one before is back: ' : 'Not installed: '), la.msg, la.at ? h('span.dim', ' · ' + ago(la.at)) : null));
      }
    }
    showEl(ui.confFld, !third && !ours);
    if (st.confirm_word && ui.conf.placeholder !== st.confirm_word) ui.conf.placeholder = st.confirm_word;
    efrPatchZig(ctx, st, fw, md, { third, ours, rv, b, busy });
    efrPatchGh(ctx, st, fw, md, { third, ours, rv, busy });
    ui.upInp.disabled = busy || !st.on;
    ui.upZone.classList.toggle('off', ui.upInp.disabled);
  }
  // Images from ZIGMon: ZIGMon radio built into this gateway firmware, and what ZIGMon offers (installed when asked)
  function efrPatchZig(ctx, st, fw, md, o) {
    const ui = ctx.efrUi, { third, ours, rv, b, busy } = o;
    const focusIn = (el) => isBusy(el) || el.contains(document.activeElement);
    // (1.3.2) a radio mode's image asked of ZIGMon too (fw.mode_request)
    // (1.3.3) with ZIGMon's answer to each (its view, state and reason)
    const rqs = (r) => r ? '@' + r.at + '~' + (r.view || '') + '~' + JSON.stringify(r.answer || null) : '';
    const rq = fw.request, mrq = fw.mode_request, rsig = (rq ? rq.version + rqs(rq) : '') + (mrq ? '|' + mrq.mode + ':' + mrq.variant + rqs(mrq) : '');
    if (ui.reqSig !== rsig && !focusIn(ui.req)) {
      ui.reqSig = rsig;
      clear(ui.req);
      if (rq) {
        add(ui.req, reqBanner(rq, 'Install of ZIGMon radio ' + rq.version, {
          help: 'ZIGMon installs it if it allows install requests from gateways.',
          again: (b) => efrFwPost(ctx, 'fw_request_again', {}, b, 'Asked ZIGMon again'),
          cancel: (b) => efrFwPost(ctx, 'fw_request_cancel', {}, b, 'Request cancelled') }));
      }
      if (mrq) {
        const mm = (md.modes || []).find((x) => x.id === mrq.mode) || {};
        // (1.3.3) the build in words ("64 children"), as the offer names it - never its id
        const im = efrZigImgs.find((x) => x.mode === mrq.mode && (x.variant || '') === (mrq.variant || '')) || {};
        const vw = mrq.variant ? mrq.variant_label || im.variant_label || mrq.variant : '';
        add(ui.req, reqBanner(mrq, (mm.label || mrq.mode) + ' ' + (mrq.version || '') + (vw ? ' (' + vw + ')' : ''), {
          help: 'ZIGMon sends it if it allows install requests from gateways; the gateway checks its SHA-256 and switches the radio.',
          again: (b) => efrFwPost(ctx, 'fw_mode_request_again', {}, b, 'Asked ZIGMon again'),
          cancel: (b) => efrFwPost(ctx, 'fw_mode_request_cancel', {}, b, 'Request cancelled') }));
      }
    }
    const offers = (fw.offer || []).filter((x) => !x.board || x.board === fw.board).sort((x, y) => vcmp(y.version, x.version));
    // (1.3.2) the radio modes' images ZIGMon offers, each a row as under Images from GitHub (Installed only for the running build)
    const zimgs = efrZigImgs;
    const run = efrRunning(md);
    const sig = JSON.stringify([offers.map((x) => [x.version, x.sha256]), b.version, b.size, rv, ours, third, rsig, busy, st.on, md.module_on,
      zimgs.map((x) => [x.mode, x.variant, x.version, x.sha256]), md.mode, run.known, run.variant, run.version, run.sha]);
    if (ui.zSig === sig || focusIn(ui.zList)) return;
    ui.zSig = sig;
    clear(ui.zList);
    const toZig = () => h('button', { disabled: !md.module_on || busy, onclick: () => efrModeSheet(ctx, 'zigmon') }, icon('radio'), 'Switch…');
    const list = h('div.list.fw-offer');
    // (1.3.2) an offer that IS the built-in image (the same SHA-256, or the same version where one has none): one row with both
    // sources, the built-in one's action - the local copy, nothing to download
    const sameAsBuiltin = (x) => !!b.version && (x.sha256 && b.sha256 ? x.sha256.toLowerCase() === b.sha256.toLowerCase() : x.version === b.version);
    const twin = offers.find(sameAsBuiltin);
    // built in: always at hand
    if (b.version) {
      const c = ours && rv ? vcmp(b.version, rv) : 1;
      const rel = third || !ours ? null : c > 0 ? badge('Newer', 'info') : c < 0 ? badge('Older', 'warn') : badge('Installed', 'ok');
      let btn;
      if (third) btn = toZig();
      else {
        btn = h('button' + (c > 0 || !ours ? '.primary' : ''), { disabled: !st.on || busy, onclick: (e) => efrInstallBuiltin(ctx, e.currentTarget) }, icon(c > 0 || !ours ? 'play' : 'refresh'),
          h('span', !ours ? 'Install ZIGMon radio' : c > 0 ? 'Install ' + b.version : c < 0 ? 'Downgrade to ' + b.version : 'Install again'));
      }
      list.appendChild(efrImgRow({ 'data-src': 'builtin' }, 'ZIGMon radio ' + b.version, [rel, badge('Built in', 'plain'), twin ? badge('From ZIGMon', 'plain') : null], b.size,
        [twin && twin.notes ? h('div.fw-notes', twin.notes) : null,
          'in this gateway firmware, always at hand · BLE receive and send, raw GFSK, energy scan, the spectrum' + (twin ? ' · ZIGMon offers the same image' : '')], b.sha256, btn));
    }
    for (const x of offers) {
      if (x === twin || sameAsBuiltin(x)) continue;
      const c = !third && ours && rv ? vcmp(x.version, rv) : 1;
      const asked = rq && rq.version === x.version;
      let btn = null;
      if (third) btn = toZig();
      else if (c !== 0) {
        btn = h('button' + (c > 0 ? '.primary' : ''), { disabled: busy || asked || !st.on, onclick: async (e) => {
          const b2 = e.currentTarget;
          if (c < 0 && !await confirmSheet('Downgrade to ' + x.version + '?', x.version + ' is older than the running ' + rv + '. It is checked after the install; if it does not answer, ' + rv + ' goes back.', 'Ask ZIGMon to downgrade', 'danger')) return;
          efrFwPost(ctx, 'fw_request', { version: x.version }, b2, 'Asked ZIGMon to install ' + x.version);
        } }, icon(asked ? 'check' : c > 0 ? 'play' : 'refresh'), asked ? 'Asked' : c > 0 ? 'Install' : 'Downgrade');
      }
      const rel = third ? null : c > 0 ? badge('Newer', 'info') : c < 0 ? badge('Older', 'warn') : badge('Installed', 'ok');
      list.appendChild(efrImgRow({ 'data-src': 'zigmon' }, 'ZIGMon radio ' + x.version, [rel, badge('From ZIGMon', 'plain')], x.size,
        [x.notes ? h('div.fw-notes', x.notes) : null, 'offered by ZIGMon (its firmware repository)'], x.sha256, btn));
    }
    for (const m of (md.modes || []).filter((y) => y.id !== 'zigmon')) {
      for (const x of zimgs.filter((y) => y.mode === m.id).sort((p, q) => (p.variant ? 1 : 0) - (q.variant ? 1 : 0))) {
        const v = x.variant || '', { name, btn, rel } = efrModeImgRow(ctx, md, m, x, 'zigmon', busy || !!fw.mode_request);
        list.appendChild(efrImgRow({ 'data-src': 'zigmon-mode', 'data-mode': m.id, 'data-variant': v }, name, [rel, badge('From ZIGMon', 'plain')], x.size,
          [m.label + (v ? ' · ' + efrVariantWords(m.id, x) : ''), 'in ZIGMon\'s repository (fetched from the signed release); ZIGMon sends it when asked'], x.sha256, btn));
      }
    }
    // (1.10.0) the CC2652P: an image ZIGMon may not hold (SMLIGHT's RCP: no redistribution) - the same row, fetched by the
    // gateway from its maker when installed
    if (efrTI) {
      for (const m of (md.modes || []).filter((y) => y.id !== 'zigmon')) {
        for (const x of ((md.github || {}).images || []).filter((y) => y.mode === m.id && y.maker && !zimgs.some((z) => z.mode === y.mode && (z.variant || '') === (y.variant || '')))) {
          const v = x.variant || '', { name, btn, rel } = efrModeImgRow(ctx, md, m, x, 'github', busy);
          list.appendChild(efrImgRow({ 'data-src': 'maker', 'data-mode': m.id, 'data-variant': v }, name, [rel, badge('From ' + x.maker, 'plain')], x.size,
            [m.label, 'its maker\'s licence allows no redistribution: ZIGMon never keeps it; the gateway fetches it from ' + x.maker + ' when installed'], x.sha256, btn));
        }
      }
    }
    add(ui.zList, list);
    setText(ui.zHelp, third ? 'ZIGMon radio is another mode here: Switch… installs the built-in one (BLE, the 2.4 GHz remotes and the spectrum come back); a newer one is offered here afterwards.' +
        (zimgs.length ? ' The radio modes\' images come from ZIGMon\'s repository: Install… asks ZIGMon to send one (if it allows install requests from gateways).' : '')
      : offers.length || zimgs.length ? 'ZIGMon sends the versions in its firmware repository after it connects; Install asks it to send one (if it allows install requests from gateways).'
      : 'ZIGMon offers no other radio firmware yet: it sends the radio images in its firmware repository after it connects.');
  }
  // Images from GitHub: the signed release's ZIGMon radio, every mode's pinned images (each build), their source
  function efrPatchGh(ctx, st, fw, md, o) {
    const ui = ctx.efrUi, { third, ours, rv, busy } = o;
    const g = fw.github || {}, mg = md.github || {}, l = g.latest;
    const enabled = !!(g.enabled || mg.enabled);
    const working = (g.state && g.state !== 'idle') || (mg.state && mg.state !== 'idle');
    if (ui.ghSw.checked !== enabled && !isBusy(ui.ghSw)) ui.ghSw.checked = enabled;
    ui.ghSw.disabled = !!working;
    ui.ghCheck.disabled = !enabled || !!working || !!g.busy || busy;
    // checking, or downloading (ZIGMon radio, or a mode's image)
    const p = (g.state === 'downloading' ? g.progress : mg.progress) || {};
    const wsig = working ? [g.state, mg.state, p.received, p.size].join('|') : '';
    if (ui.ghStSig !== wsig) {
      ui.ghStSig = wsig;
      clear(ui.ghState);
      if (working) {
        const dl = g.state === 'downloading' || mg.state === 'downloading', pct = p.size ? Math.min(100, Math.round(p.received * 100 / p.size)) : 0;
        add(ui.ghState, !dl ? h('div.fw-gh-state', h('div.spin'), h('span', 'Checking GitHub…'))
          : h('div.fw-sending', h('div.mem-row', h('span', 'Downloading from GitHub'), h('b', bytes(p.received || 0) + ' of ' + bytes(p.size || 0) + ' · ' + pct + '%')), h('div.fw-bar', h('i', { style: 'width:' + Math.max(2, pct) + '%' }))));
      }
    }
    const curV = efrCurVariant(md, md.mode), runV = (md.image && md.image.version) || '', runSha = (md.image && md.image.sha256) || '';
    const modes = (md.modes || []).filter((m) => m.id !== 'zigmon' || efrTI);   // (1.9.0) the CC2652P's ZIGMon radio is a pin
    // (the age of the look in minutes: not redrawn on every poll for its seconds)
    const lsig = l ? Object.assign({}, l, { checked_ago: Math.floor((l.checked_ago || 0) / 60) }) : null;
    const sig = JSON.stringify([enabled, lsig, g.error, mg.error, mg.images, mg.known, mg.checked_at, md.mode, curV, runV, runSha, efrZigImgs.length, rv, ours, busy, st.on, md.module_on, !!working]);
    if (ui.ghSig !== sig && !isBusy(ui.ghList) && !ui.ghList.contains(document.activeElement)) {
      ui.ghSig = sig;
      clear(ui.ghList);
      if (!enabled) {
        add(ui.ghList, h('div.help', 'Updates from GitHub are off (off by default): switched on, the gateway lists the radio images of the signed release here - ZIGMon radio and each mode\'s pinned image.'));
      } else {
        const list = h('div.list.fw-offer');
        const checked = (at, agoS) => (at ? 'checked ' + ago(at) : agoS !== undefined ? 'checked ' + dur(agoS) + ' ago' : '');
        // ZIGMon radio in the release
        if (l && l.for_this_board) {
          const c = !third && ours && rv ? vcmp(l.version, rv) : 1;
          let btn = null;
          if (third) btn = h('button', { disabled: !md.module_on || busy, onclick: () => efrModeSheet(ctx, 'zigmon') }, icon('radio'), 'Switch…');
          else if (c !== 0) {
            btn = h('button' + (c > 0 ? '.primary' : ''), { disabled: busy || g.busy || !st.on, onclick: async (e) => {
              const b2 = e.currentTarget, down = c < 0;
              if (!await confirmSheet((down ? 'Downgrade to ' : 'Install ') + l.version + ' from GitHub?', (down ? l.version + ' is older than the running ' + rv + '. ' : '') +
                'The gateway downloads ' + bytes(l.size) + ', checks it against the signed firmware.json, installs it over the bootloader and checks that it answers (else the one before goes back).', down ? 'Downgrade' : 'Install', down ? 'danger' : 'primary')) return;
              efrFwPost(ctx, 'fw_github_install', { downgrade: down }, b2, 'Downloading ZIGMon radio ' + l.version + ' from GitHub');
            } }, icon(c > 0 ? 'play' : 'refresh'), c > 0 ? 'Install' : 'Downgrade');
          }
          const rel = third ? badge('ZIGMon radio', 'plain') : c > 0 ? badge('Newer', 'info') : c < 0 ? badge('Older', 'warn') : badge('Installed', 'ok');
          list.appendChild(efrImgRow({ 'data-mode': 'zigmon', 'data-variant': '' }, 'ZIGMon radio ' + l.version, [rel, badge('Signed', 'ok')], l.size,
            ['in the gateway release ' + l.release + ' on GitHub' + (checked(l.checked_at, l.checked_ago) ? ', ' + checked(l.checked_at, l.checked_ago) : '')], l.sha256, btn));
        }
        // every mode's pinned images: the installed one, another build of the mode, another mode
        for (const m of modes) {
          for (const x of efrPins(md, m.id)) {
            const v = x.variant || '', { name, btn, rel } = efrModeImgRow(ctx, md, m, x, 'github', busy);
            list.appendChild(efrImgRow({ 'data-mode': m.id, 'data-variant': v }, name, [rel, badge('Signed', 'ok')], x.size,
              [m.label + (v ? ' · ' + efrVariantWords(m.id, x) : '') + ' · ' + x.file,
                'built by ' + (x.source || 'others') + ' · pinned in the signed release' + (mg.checked_at ? ', checked ' + ago(mg.checked_at) : '')], x.sha256, btn));
          }
        }
        if (list.childNodes.length) add(ui.ghList, list);
        else if (!working && !g.error && !mg.error) {
          add(ui.ghList, h('div.empty', icon('cloud'), h('div', 'Not checked yet.'),
            h('div.help', { style: 'margin-top:6px' }, 'Check GitHub lists the radio images of the signed release: ZIGMon radio and each mode\'s pinned image, every build.')));
        }
        if (l && !l.for_this_board) add(ui.ghList, banner('warn', 'alert', 'GitHub\'s release ' + l.release + ' has no ZIGMon radio for this board.'));
        if (third && mg.known && !efrPins(md, md.mode).length) add(ui.ghList, h('div.help', 'The signed release pins no image of ' + (MODE_NAME[md.mode] || md.mode) + ' for this board: upload its ' + EIMG() + ' below.'));
        if (g.error && !working) add(ui.ghList, banner('crit', 'alert', h('b', 'GitHub: '), g.error, g.error_at ? h('span.dim', ' · ' + ago(g.error_at)) : null));
        if (mg.error && !working) add(ui.ghList, banner('crit', 'alert', h('b', 'Pinned images: '), mg.error, mg.error_at ? h('span.dim', ' · ' + ago(mg.error_at)) : null));
      }
    }
    // the radio images' own source (a fork's esp32/dist/): "" follows the gateway firmware's source
    const rurl = mg.radio_url || '', gwUrl = mg.gateway_url || g.url || '', dflt = mg.default_url || gwUrl;
    const ssig = JSON.stringify([enabled, rurl, gwUrl, dflt]);
    if (ui.ghSrcSig !== ssig && !isBusy(ui.ghSrc) && !ui.ghSrc.contains(document.activeElement)) {
      ui.ghSrcSig = ssig;
      clear(ui.ghSrc);
      if (enabled) {
        const url = textIn(rurl, { type: 'url', maxlength: 160, placeholder: gwUrl || dflt, 'aria-label': 'Folder with firmware.json' });
        const save = h('button.small', { onclick: () => withBusy(save, async () => {
          await api('/fw/github/settings', { github_radio_url: url.value.trim() || 'default' });
          toast('Source saved', 'ok');
          ui.ghSrcSig = '';
          efrRefresh(ctx, true);
        }) }, 'Save');
        const back = rurl ? h('button.small', { onclick: () => withBusy(back, async () => { await api('/fw/github/settings', { github_radio_url: 'default' }); ui.ghSrcSig = ''; efrRefresh(ctx, true); }) }, 'Default') : null;
        add(ui.ghSrc, h('details.fw-gh-src', h('summary', 'Source: ', rurl ? h('span.mono.small', rurl)
          : gwUrl && gwUrl !== dflt ? ['the gateway firmware\'s (', h('span.mono.small', gwUrl), ')'] : 'the ZIGMon repository (esp32/dist on main)'),
        fld('Folder with firmware.json', url, 'https://, ending in /. Default: ' + (gwUrl || dflt) + (gwUrl && gwUrl !== dflt ? ' (the gateway firmware\'s source)' : '') +
          '. Another fork\'s folder works too: its firmware.json must still be signed by the ZIGMon release key.'), foot(back, save)));
      }
    }
  }
  async function efrFwPost(ctx, call, body, btn, what) {
    ctx.efr.busy = true;
    try {
      await withBusy(btn, async () => { ctx.efr.fw = await api('/m/efr32radio/x/' + call, body); toast(what, 'ok'); });
    } catch (e) { /* withBusy showed it */ }
    ctx.efr.busy = false;
    setTimeout(() => efrRefresh(ctx, true), 400);
  }
  async function efrPost(ctx, call, body, btn, what) {
    ctx.efr.busy = true;
    try {
      await withBusy(btn, async () => { await api('/m/efr32radio/x/' + call, body); toast(what, 'ok'); });
    } catch (e) { /* withBusy showed it */ }
    ctx.efr.busy = false;
    setTimeout(() => efrRefresh(ctx, true), 400);
  }
  // a .gbl from disk: checked here (the tags, the CRC), uploaded in pieces, then installed after a typed confirmation
  function efrGbl(buf) {
    const v = new DataView(buf.buffer, buf.byteOffset, buf.byteLength);
    const r = { ok: false, kind: 'other', product: '', version: 0, why: '' };
    let o = 0, first = true;
    const crcT = new Uint32Array(256);
    for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; crcT[n] = c >>> 0; }
    const crc32 = (a, n) => { let c = 0xFFFFFFFF; for (let i = 0; i < n; i++) c = crcT[(c ^ a[i]) & 0xFF] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };
    for (;;) {
      if (o + 8 > buf.length) { r.why = 'not a .gbl (no END tag)'; return r; }
      const id = v.getUint32(o, true), len = v.getUint32(o + 4, true);
      if (o + 8 + len > buf.length) { r.why = 'not a .gbl (a tag runs past the end)'; return r; }
      if (first && id !== 0x03A617EB) { r.why = 'not a .gbl (no GBL header)'; return r; }
      first = false;
      if (id === 0xF40A0AF4 && len >= 28) {
        const t = v.getUint32(o + 8, true);
        r.version = v.getUint32(o + 12, true);
        r.product = String.fromCharCode(...buf.slice(o + 20, o + 36)).replace(/\0.*$/, '');
        r.kind = r.product.startsWith('ZIGMon radio') ? 'zigmon' : t & 1 ? 'zigbee' : t & 2 ? 'thread' : t & 0x28 ? 'bluetooth' : 'other';
      }
      if (id === 0xF50909F5) { r.why = 'it carries a bootloader upgrade: refused (the bootloader is never written)'; return r; }
      if (id === 0xFC0404FC) {
        if (crc32(buf, o + 8) !== v.getUint32(o + 8, true)) { r.why = 'damaged: its CRC does not match'; return r; }
        r.ok = true;
        return r;
      }
      o += 8 + len;
    }
  }
  // (1.3.1) a .gbl dropped on Upload a .gbl: checked here (the tags, the CRC), then installed after a typed confirmation -
  // ZIGMon radio (or another application) over what runs; a Zigbee image as the coordinator or the router, a Thread image
  // as the RCP (a switch of the radio mode, as the mode's Switch… with an upload)
  async function efrUploadSheet(ctx, f) {
    if (efrTI) return efrTiUploadSheet(ctx, f);
    const st = ctx.efr.st || {}, md = ctx.efr.md || {};
    const buf = new Uint8Array(await f.arrayBuffer());
    const g = efrGbl(buf);
    const word = md.confirm_word || st.confirm_word || 'REPLACE';
    openSheet((p, close) => {
      add(p, [h('h2', 'Install ' + f.name), h('p.lead', 'On the EFR32MG26 of this SLZB-06Mg26, over the Gecko bootloader (never written).')]);
      if (!g.ok) { add(p, [banner('crit', 'alert', h('b', f.name + ': not installable'), h('div', g.why)), h('div.actions', h('button', { onclick: close }, 'Close'))]); return; }
      const ver = ((g.version >>> 16) & 0xFFFF) + '.' + ((g.version >>> 8) & 0xFF) + '.' + (g.version & 0xFF);
      add(p, kv([['File', f.name], ['Size', bytes(buf.length)], ['Kind', EFR_KIND[g.kind] || g.kind], ['Product', g.product || '-'],
        ['Version', g.kind === 'zigmon' ? ver : '0x' + g.version.toString(16).padStart(8, '0')]]));
      // a Zigbee or Thread image: which mode it becomes (the mode's own switch: its bridge or router, checked afterwards)
      const modes = (md.modes || []).filter((m) => (g.kind === 'zigbee' && /^zigbee_/.test(m.id)) || (g.kind === 'thread' && m.id === 'thread_rcp'));
      let target = modes.length ? (modes.find((m) => m.id === md.mode) || modes[0]).id : '';
      const warnBox = h('div');
      const showWarn = () => {
        clear(warnBox);
        const m = modes.find((x) => x.id === target);
        if (m && m.warning) add(warnBox, banner('warn', 'alert', h('b', 'Before you switch: '), m.warning));
      };
      if (modes.length > 1) add(p, [h('div.sub-h', 'Install as'), segmented(modes.map((m) => [m.id, m.label + (m.id === md.mode ? ' · this mode' : '')]), target, (v) => { target = v; showWarn(); }).el]);
      else if (modes.length) add(p, h('div.help', 'Installed as ' + modes[0].label + '.'));
      add(p, warnBox);
      showWarn();
      const ours = st.firmware === 'zigmon', rv = ours && st.info ? st.info.version : '';
      const down = g.kind === 'zigmon' && rv && vcmp(ver, rv) < 0;
      const needConf = !!target || g.kind !== 'zigmon' || !ours;
      if (g.kind !== 'zigmon' && !target) add(p, banner('warn', 'alert', h('b', 'This replaces the EFR32\'s firmware'), h('div', 'Make sure it is meant for the EFR32MG26 of this board.')));
      const conf = textIn('', { placeholder: word, autocomplete: 'off', 'aria-label': 'Type REPLACE' });
      const go = h('button.primary', { onclick: async () => {
        if (needConf && conf.value.trim() !== word) { toast('Type ' + word + ' to confirm', 'warn'); conf.focus(); return; }
        if (down && !await confirmSheet('Downgrade to ' + ver + '?', 'ZIGMon radio ' + ver + ' is older than the running ' + rv + '. It is checked after the install; if it does not answer, ' + rv + ' goes back.', 'Downgrade', 'danger')) return;
        await withBusy(go, async () => {
          try {
            const b = await api('/m/efr32radio/x/upload_begin', { size: buf.length });
            const chunk = b.chunk || 4096;
            for (let o = 0; o < buf.length; o += chunk) {
              const part = buf.subarray(o, Math.min(buf.length, o + chunk));
              let s = '';
              for (let i = 0; i < part.length; i++) s += String.fromCharCode(part[i]);
              await api('/m/efr32radio/x/upload_chunk', { offset: o, data: btoa(s) });
              go.lastChild.textContent = 'Uploading ' + Math.round((o + part.length) * 100 / buf.length) + '%';
            }
            if (target) ctx.efr.md = await api('/m/efr32radio/x/mode_set', { mode: target, source: 'upload', confirm: conf.value.trim(), name: f.name });
            else await api('/m/efr32radio/x/install', { source: 'upload', confirm: conf.value.trim(), downgrade: !!down });
          } catch (e) { api('/m/efr32radio/x/upload_cancel', {}).catch(() => {}); throw e; }
          toast('Installing ' + f.name, 'ok');
          close();
        });
        efrRefresh(ctx, true);
      } }, icon('upload'), h('span', 'Install'));
      add(p, [needConf ? fld('Type ' + word + ' to confirm', conf) : null, h('div.actions', h('button', { onclick: close }, 'Cancel'), go)]);
    });
  }
  // the spectrum: bars of the smoothed level, the peak held, Wi-Fi 1/6/11 and the Zigbee channels marked; a waterfall
  function efrDrawSpec(ctx) {
    const el = ctx.efrSpec;
    if (!el) return;
    const st = ctx.efr.st || {}, on = !!(ctx.d.settings || {}).spectrum, sp = ctx.efr.sp;
    clear(el);
    if (!on || st.state !== 'ready') {
      const sw = h('button.primary', { onclick: (e) => withBusy(e.currentTarget, async () => { await api('/m/efr32radio/settings', { spectrum: true }); ctx.d = await api('/m/efr32radio'); efrRefresh(ctx, true); }) }, icon('wave'), 'Switch the spectrum on');
      add(el, h('div.empty', icon('wave'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, st.state !== 'ready' ? 'Needs ZIGMon radio on the ' + EC() : 'The spectrum is off'),
        h('div', st.state !== 'ready' ? 'Install it above; then the ' + EC() + ' sweeps 2400-2483 MHz here.' : 'The ' + EC() + ' sweeps 2400-2483 MHz: Wi-Fi, Zigbee, Bluetooth and interference (an oven, a camera) show up. It shares the radio with the BLE receiver.'),
        on || st.state !== 'ready' ? null : h('div', { style: 'margin-top:14px' }, sw)));
      return;
    }
    if (!sp || !sp.level) { add(el, h('div.empty', h('span.spin'), 'The first sweep...')); return; }
    const chart = h('canvas.efr-chart', { 'aria-label': 'The 2.4 GHz spectrum' });
    const fall = h('canvas.efr-fall', { 'aria-label': 'Waterfall: the last sweeps, the newest on top' });
    const z = sp.zigbee || [], best = sp.best_zigbee, bw = sp.best_wifi;
    const zrow = h('div.efr-zig');
    z.forEach((v, k) => {
      const ch = 11 + k, q = Math.max(0, Math.min(1, (v + 100) / 45));
      zrow.appendChild(h('div.efr-z' + (ch === best ? '.best' : ''), { title: 'Zigbee ' + ch + ' (' + (2405 + 5 * k) + ' MHz): ' + v + ' dBm' },
        h('i', { style: 'height:' + Math.round(6 + q * 34) + 'px;background:' + efrColor(v) }), h('b', String(ch)), h('span', String(v))));
    });
    add(el, [h('div.efr-head',
      h('div', h('span.dim', 'Quietest Zigbee channel '), h('b.efr-big', best ? String(best) : '-'), best ? h('span.dim', ' · ' + (2405 + 5 * (best - 11)) + ' MHz') : null),
      h('div', h('span.dim', 'Quietest Wi-Fi of 1 / 6 / 11 '), h('b.efr-big', bw ? String(bw) : '-')),
      h('div.dim.small', sp.sweeps + ' sweeps' + (sp.at ? ' · ' + fmtTime(sp.at, true) : ''))),
    chart, h('div.efr-legend.small.dim', h('span.k.lv', 'level'), h('span.k.pk', 'peak held'), h('span.k.wf', 'Wi-Fi 1 / 6 / 11'), h('span.k.zg', 'Zigbee 11 - 26')),
    h('div.sub-h', 'Zigbee channels, noise'), zrow,
    h('div.sub-h', 'Waterfall'), fall]);
    requestAnimationFrame(() => { efrChart(chart, sp); efrFall(fall, sp); });
  }
  function efrColor(v) {
    // -100 dBm: quiet (blue) ... -40 dBm: loud (red)
    const q = Math.max(0, Math.min(1, (v + 100) / 60));
    const hue = 220 - q * 220;
    return 'hsl(' + hue + ',85%,' + (40 + q * 15) + '%)';
  }
  function efrCanvas(c, hgt) {
    const r = window.devicePixelRatio || 1, w = c.clientWidth || 600;
    c.width = Math.round(w * r);
    c.height = Math.round(hgt * r);
    c.style.height = hgt + 'px';
    const g = c.getContext('2d');
    g.setTransform(r, 0, 0, r, 0, 0);
    return [g, w, hgt];
  }
  function efrChart(c, sp) {
    const narrow = (c.clientWidth || 600) < 520;
    const [g, w, H] = efrCanvas(c, narrow ? 190 : 240);
    const css = getComputedStyle(document.documentElement);
    const dim = css.getPropertyValue('--dim').trim() || '#8B94A3', line = css.getPropertyValue('--line').trim() || '#262C37';
    const L = narrow ? 30 : 40, R = 8, T = 18, B = 22, pw = w - L - R, ph = H - T - B;
    const lo = -105, hi = -35, x = (mhz) => L + (mhz - 2400 + 0.5) / 84 * pw, y = (v) => T + (1 - (Math.max(lo, Math.min(hi, v)) - lo) / (hi - lo)) * ph;
    g.font = '11px system-ui, sans-serif';
    g.fillStyle = dim;
    g.strokeStyle = line;
    g.lineWidth = 1;
    for (let v = -100; v <= -40; v += 20) {
      g.beginPath(); g.moveTo(L, y(v) + 0.5); g.lineTo(w - R, y(v) + 0.5); g.stroke();
      g.fillText(String(v), 2, y(v) + 4);
    }
    // Wi-Fi 1/6/11: 22 MHz wide
    for (const [ch, lab] of [[1, 'Wi-Fi 1'], [6, 'Wi-Fi 6'], [11, 'Wi-Fi 11']]) {
      const c0 = 2412 + 5 * (ch - 1);
      g.fillStyle = 'rgba(88,166,255,.08)';
      g.fillRect(x(c0 - 11), T, x(c0 + 11) - x(c0 - 11), ph);
      g.strokeStyle = 'rgba(88,166,255,.45)';
      g.beginPath(); g.moveTo(x(c0 - 11), T); g.lineTo(x(c0 - 11), T + ph); g.moveTo(x(c0 + 11), T); g.lineTo(x(c0 + 11), T + ph); g.stroke();
      g.fillStyle = '#58A6FF';
      g.fillText(lab, x(c0) - g.measureText(lab).width / 2, 12);
    }
    // the bars
    const bwid = Math.max(1, pw / 84 - (narrow ? 0.5 : 1));
    sp.level.forEach((v, i) => {
      if (v <= sp.floor) return;
      g.fillStyle = efrColor(v);
      g.fillRect(x(2400 + i) - bwid / 2, y(v), bwid, T + ph - y(v));
    });
    g.fillStyle = 'rgba(230,233,239,.85)';
    sp.peak.forEach((v, i) => { if (v > sp.floor) g.fillRect(x(2400 + i) - bwid / 2, y(v) - 1, bwid, 2); });
    // Zigbee channel ticks
    g.fillStyle = dim;
    for (let k = 0; k < 16; k++) {
      const m = 2405 + 5 * k;
      const best = 11 + k === sp.best_zigbee;
      g.fillStyle = best ? '#3FB950' : dim;
      g.fillRect(x(m) - 1, T + ph + 2, 2, 5);
      if (!narrow || k % 3 === 0 || best) { const t = String(11 + k); g.fillText(t, x(m) - g.measureText(t).width / 2, H - 2); }
    }
  }
  function efrFall(c, sp) {
    const rows = sp.waterfall || [];
    const [g, w, H] = efrCanvas(c, Math.max(48, Math.min(144, rows.length * 3)));
    const rh = H / Math.max(1, Math.min(rows.length, 48)), cw = w / 84;
    rows.forEach((r, k) => {
      for (let b = 0; b < 84; b++) {
        const v = parseInt(r.substr(2 * b, 2), 16) - 128;
        if (v <= sp.floor) continue;
        g.fillStyle = efrColor(v);
        g.fillRect(b * cw, k * rh, Math.ceil(cw), Math.ceil(rh));
      }
    });
  }
  // ---- (1.3.0) the Wi-Fi sniffer ------------------------------------------------------------------------------
  // Tabs: Access points, Clients, Channels, Security, Export, Settings. Its own 2 s timer (not startPoll: a filter
  // being typed in must not stop the tables) fetches the status and the open tab's list and PATCHES what is drawn:
  // rows are kept by their address and their cells patched, so sort, filter, scroll, an open row and a selection
  // stay; a table the user is at work in (isBusy) is left until the next tick. The Settings form is drawn once.
  const WS_TABS = [['aps', 'Access points'], ['clients', 'Clients'], ['channels', 'Channels'], ['security', 'Security'], ['export', 'Export'], ['settings', 'Settings']];
  const WS_CALL = { aps: 'aps', clients: 'clients', channels: 'channels', security: 'alerts' };
  const WS_SEC = { Open: 'crit', WEP: 'crit', WPA: 'warn', WPA2: 'plain', 'WPA2/WPA3': 'ok', WPA3: 'ok', OWE: 'info' };
  const WS_KIND = { deauth_flood: 'Deauthentication flood', disassoc_flood: 'Disassociation flood', beacon_flood: 'Beacon flood',
    evil_twin: 'Evil twin', weak_twin: 'Twin with weaker security', new_ap: 'New access point', probe_flood: 'Probe flood', eapol: 'WPA handshake seen',
    // (PROTOCOL.md 18.6) shown once their switch is on (or they happened)
    own_deauth: 'Attack on your network', spoofed_deauth: 'Spoofed deauthentication', jamming: 'Possible jamming', jamming_over: 'Jamming over' };
  const WS_KIND_OF = { own_deauth: 'own', spoofed_deauth: 'own', jamming: 'jam', jamming_over: 'jam' };
  function wsPage(page, ctx) {
    const r = route();
    const t = WS_TABS.find((x) => x[0] === r.parts[2]);
    ctx.ws = { tab: t ? t[0] : 'aps', st: null, data: {}, sort: {}, filter: {}, open: new Set(), views: {} };
    ctx.wsTop = h('div.ws-top');
    ctx.wsTabs = h('div.tabs.ws-tabs', { role: 'tablist' });
    ctx.wsBody = h('div.ws-body');
    add(page, [ctx.wsTop, ctx.wsTabs, ctx.wsBody]);
    for (const [k, label] of WS_TABS) {
      const b = h('button', { type: 'button', role: 'tab', 'data-tab': k }, label);
      b.addEventListener('click', () => { ctx.ws.tab = k; history.replaceState(null, '', '#/m/wifisniff/' + k); wsShowTab(ctx); wsTick(ctx); });
      ctx.wsTabs.appendChild(b);
    }
    wsShowTab(ctx);
    wsTick(ctx);
    clearInterval(S.wsTimer);
    S.wsTimer = setInterval(() => {
      if (ctx.token !== S.pageToken) { clearInterval(S.wsTimer); return; }
      if (document.hidden || !$('#sheet').hidden) return;
      wsTick(ctx);
    }, 2000);
  }
  async function wsTick(ctx) {
    if (ctx.ws.ticking) return;
    ctx.ws.ticking = true;
    try {
      const st = await api('/m/wifisniff/x/status').catch(() => null);
      if (ctx.token !== S.pageToken) return;
      if (st) ctx.ws.st = st;
      const call = WS_CALL[ctx.ws.tab];
      const tab = ctx.ws.tab;
      if (call && st && st.enabled) {
        const d = await api('/m/wifisniff/x/' + call).catch(() => null);
        if (ctx.token !== S.pageToken) return;
        if (d) ctx.ws.data[tab] = d;
      }
      wsDrawTop(ctx);
      if (tab === ctx.ws.tab) wsUpdate(ctx);
    } finally { ctx.ws.ticking = false; }
  }
  function wsShowTab(ctx) {
    for (const b of ctx.wsTabs.children) { const on = b.dataset.tab === ctx.ws.tab; b.classList.toggle('on', on); b.setAttribute('aria-selected', on ? 'true' : 'false'); }
    const ws = ctx.ws;
    if (!ws.views[ws.tab]) ws.views[ws.tab] = ({ aps: wsApsView, clients: wsClientsView, channels: wsChannelsView, security: wsSecurityView, export: wsExportView, settings: wsSettingsView })[ws.tab](ctx);
    clear(ctx.wsBody);
    ctx.wsBody.appendChild(ws.views[ws.tab].el);
    wsUpdate(ctx);
  }
  function wsUpdate(ctx) {
    const v = ctx.ws.views[ctx.ws.tab];
    if (v && v.update) v.update(ctx.ws.data[ctx.ws.tab] || {}, ctx.ws.st || {});
  }
  // the status card: built once, patched (the switch is the module's bar above it, modBar)
  function wsDrawTop(ctx) {
    const st = ctx.ws.st || {};
    let t = ctx.wsTopParts;
    if (!t) {
      t = ctx.wsTopParts = { chip: h('span.badge'), sub: h('div.ent-sub'), stats: {}, box: null };
      const box = h('div.stats.ws-stats');
      for (const [k, label] of [['frames', 'Frames heard'], ['aps', 'Access points'], ['stations', 'Stations'], ['channel', 'Channel now'],
        ['dropped', 'Dropped (queue full)'], ['memory', 'Tables'], ['learn', 'Learning trusted APs']]) {
        const b = h('b');
        t.stats[k] = { el: h('div.stat', h('span', label), b), b };
        box.appendChild(t.stats[k].el);
      }
      t.box = box;
      add(ctx.wsTop, h('div.card.ws-head',
        h('div.row.ws-headrow', h('div', { style: 'min-width:0;flex:1' }, h('div.ws-name', h('b', 'Radio'), t.chip), t.sub)),
        box,
        h('div.help.ws-legal', icon('shield'), ' Monitor only your own home and networks. Nothing of a frame\'s payload is ever read or kept: management and control frames, and of data frames the 802.11 header only. WPA handshakes are counted, never stored.')));
    }
    const on = st.enabled, active = st.active;
    patch(t.chip, st.chip || (on ? 'Sniffer' : 'Off'));
    t.chip.className = 'badge ' + (active ? 'info' : on ? 'warn' : 'plain');
    patch(t.sub, !on ? 'Off: switch it on above, or choose "Sniffer" on the Wi-Fi page (the Wi-Fi mode). It needs Ethernet carrying the network ' +
      '(then the radio hops the 2.4 GHz channels) or, on a board without Ethernet, Wi-Fi connected (then it listens on that one channel). ' +
      'Its tables cost ' + (st.memory && st.memory.tables_kb ? st.memory.tables_kb : 'a few') + ' KB of PSRAM while on.'
      : !active ? (st.radio === 'sniffer_wait' ? 'Waiting: Wi-Fi is the station now (Ethernet has no address, or Wi-Fi is joining).' : 'Starting...')
        : st.hopping ? 'Hopping ' + (st.channels || []).length + ' channels, ' + st.dwell_ms + ' ms each, while Ethernet carries the network.'
          : st.radio === 'sniffer_same' ? 'Wi-Fi carries the network: listening on the station\'s channel only (no hopping).' : 'Listening on one channel.');
    const set = (k, v) => patch(t.stats[k].b, v);
    set('frames', active || st.frames ? String(st.frames || 0) : '-');
    set('aps', st.aps !== undefined ? String(st.aps) + (st.memory ? ' of ' + st.memory.aps_max : '') : '-');
    set('stations', st.stations !== undefined ? String(st.stations) + (st.memory ? ' of ' + st.memory.stations_max : '') : '-');
    set('channel', active ? String(st.channel) : '-');
    set('dropped', String(st.dropped || 0));
    set('memory', st.memory && st.memory.tables_kb ? st.memory.tables_kb + ' KB' + (st.pcap && st.pcap.on ? ' + pcap ' + bytes(st.pcap.capacity) : '') : '-');
    set('learn', st.learn_left ? dur(st.learn_left) + ' left' : 'done');
    t.stats.learn.el.hidden = !active;
    t.box.hidden = !on;
  }
  // A live table: rows kept by key, cells patched; click a header to sort, the filter above it filters at once.
  // (blesniff) opt.open(row): a click opens that (a sheet) instead of the row's detail below it; empty: words or a function
  function wsTable(ctx, name, cols, keyOf, detail, empty, opt) {
    const ws = ctx.ws;
    const def = cols.find((c) => c.def) || cols[0];
    const srt = ws.sort[name] || (ws.sort[name] = { k: def.k, dir: def.desc ? -1 : 1 });
    const filter = h('input.ws-filter', { type: 'search', placeholder: 'Filter', 'aria-label': 'Filter the ' + name, value: ws.filter[name] || '', autocomplete: 'off', spellcheck: 'false' });
    const count = h('span.dim.small.ws-count');
    const thead = h('tr'), tbody = h('tbody');
    const wrap = h('div.ws-tw', h('table.ws-table', h('thead', thead), tbody));
    const emptyRow = h('tr.ws-empty', h('td', { colspan: cols.length }, typeof empty === 'function' ? '' : empty));
    const rows = new Map();
    let last = [];
    for (const c of cols) {
      const th = h('th' + (c.r ? '.r' : '') + (c.hp ? '.hide-phone' : '') + (c.td ? '.' + c.td : ''), { tabindex: '0', title: 'Sort by ' + c.label }, c.label, h('span.ws-ar'));
      const go = () => { if (srt.k === c.k) srt.dir = -srt.dir; else { srt.k = c.k; srt.dir = c.desc ? -1 : 1; } mark(); draw(last, true); };
      th.addEventListener('click', go);
      th.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); go(); } });
      c.th = th;
      thead.appendChild(th);
    }
    function mark() { for (const c of cols) { c.th.classList.toggle('sorted', c.k === srt.k); c.th.dataset.dir = c.k === srt.k ? (srt.dir > 0 ? 'asc' : 'desc') : ''; } }
    mark();
    filter.dataset.keep = 'ws-' + name;
    const qs = wsQs(cols, () => last);
    filter.addEventListener('input', () => { ws.filter[name] = filter.value; draw(last, true); });
    function makeRow(k) {
      const tr = h('tr.ws-row', { tabindex: '0' });
      const cells = cols.map((c) => {
        const v = h('span.v'), s = c.sub ? h('span.s') : null, g = c.tags ? h('span.own-tags') : null;
        tr.appendChild(h('td' + (c.r ? '.r' : '') + (c.hp ? '.hide-phone' : '') + (c.mono ? '.mo' : '') + (c.td ? '.' + c.td : ''), v, g, s));
        return { v, s, g };
      });
      const e = { tr, cells, dt: null, dc: null };
      const toggle = () => { if (opt && opt.open) { if (e.r) opt.open(e.r); return; } if (!detail) return; if (ws.open.has(k)) ws.open.delete(k); else ws.open.add(k); draw(last, true); };
      tr.addEventListener('click', (ev) => { if (!ev.target.closest('button,a,input') && !(window.getSelection && String(window.getSelection()).length)) toggle(); });
      tr.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') toggle(); });
      return e;
    }
    function fill(e, r, k) {
      e.r = r;
      cols.forEach((c, i) => {
        const x = e.cells[i];
        patch(x.v, c.text(r));
        const cls = 'v' + (c.cls ? ' ' + (c.cls(r) || '') : '');
        if (x.v.className !== cls) x.v.className = cls;
        if (x.s) patch(x.s, c.sub(r) || '');
        if (x.g) {   // (23.8) the tags: drawn again only when they change
          const tg = c.tags(r) || [], key = JSON.stringify(tg);
          if (x.g.dataset.k !== key) { x.g.dataset.k = key; clear(x.g); add(x.g, tg.map((t) => ownTag(t[0], t[1], t[2]))); }
          x.g.hidden = !tg.length;
        }
      });
      const open = detail && ws.open.has(k);
      e.tr.classList.toggle('open', !!open);
      if (open) {
        if (!e.dt) { e.dc = h('td', { colspan: cols.length }); e.dt = h('tr.ws-detail', e.dc); }
        const key = JSON.stringify(r);
        if (e.dk !== key) { e.dk = key; clear(e.dc); add(e.dc, detail(r)); }
      } else if (e.dt) { e.dt.remove(); e.dt = null; e.dk = null; }
    }
    function draw(list, force) {
      last = list || [];
      if (!force && isBusy(wrap)) return;           // a pointer, a selection or a button in the table: next tick
      const q = qsCompile(filter.value, qs);
      const c = cols.find((x) => x.k === srt.k) || def;
      const val = (r) => (c.sort ? c.sort(r) : String(c.text(r)).toLowerCase());
      const shown = q ? last.filter(q) : last.slice();
      shown.sort((a, b) => { const x = val(a), y = val(b); return (x < y ? -1 : x > y ? 1 : 0) * srt.dir || (keyOf(a) < keyOf(b) ? -1 : 1); });
      patch(count, q ? shown.length + ' of ' + last.length : String(last.length));
      const keep = new Set();
      let at = tbody.firstChild;
      for (const r of shown) {
        const k = keyOf(r);
        keep.add(k);
        let e = rows.get(k);
        if (!e) { e = makeRow(k); rows.set(k, e); }
        fill(e, r, k);
        if (e.tr !== at) tbody.insertBefore(e.tr, at); else at = at.nextSibling;
        at = e.tr.nextSibling;
        if (e.dt) { if (e.dt !== at) tbody.insertBefore(e.dt, at); at = e.dt.nextSibling; }
      }
      for (const [k, e] of rows) if (!keep.has(k)) { e.tr.remove(); if (e.dt) e.dt.remove(); rows.delete(k); }
      if (!shown.length) { if (emptyRow.parentNode !== tbody) tbody.appendChild(emptyRow); patch(emptyRow.firstChild, q && last.length ? 'Nothing matches the filter.' : typeof empty === 'function' ? empty() : empty); }
      else if (emptyRow.parentNode) emptyRow.remove();
    }
    const bar = h('div.ws-bar', h('label.ws-search', icon('search'), filter), count);
    qsAttach(filter, qs);
    return { bar, wrap, draw, filter };
  }
  // the search spec of a wsTable: its columns are the fields (k, the label's first word too), a column's text its
  // value (qget: a list of them instead), its tags a field of their own; a plain word is looked for in a cell's text,
  // its second line and its tags, as one piece of text, as the filter always did. ex: the commonest values shown.
  function wsQs(cols, rows) {
    const spec = { phrase: true, rows, fields: [] };
    const tagsOf = (r) => [].concat(...cols.map((c) => (c.tags ? (c.tags(r) || []).map((t) => t[1]) : [])));
    spec.text = (r) => cols.map((c) => String(c.text(r)) + (c.sub ? '\n' + (c.sub(r) || '') : '')).concat(tagsOf(r)).join('\n');
    const field = (f, ex) => {
      Object.defineProperty(f, 'ex', { get: () => ex || qsValues(spec, f).slice(0, 3).map((x) => x.v).join(', ') });
      spec.fields.push(f);
    };
    for (const c of cols) {
      if (c.qs === false) continue;
      const w = (String(c.label).toLowerCase().match(/^[a-z]+/) || [''])[0];
      field({ k: c.k, label: c.label, also: w && w !== c.k ? [w] : [], get: c.qget || c.text }, c.ex);
    }
    if (cols.some((c) => c.tags)) field({ k: 'tag', label: 'Tag', get: tagsOf }, 'Yours, Trusted');
    return spec;
  }
  function wsAgo(s) { return s < 5 ? 'now' : s < 60 ? s + ' s' : s < 3600 ? Math.floor(s / 60) + ' min' : Math.floor(s / 3600) + ' h'; }
  function wsSsid(a) { return a.hidden ? (a.ssid ? a.ssid + ' (hidden)' : '(hidden network)') : a.ssid; }
  // (PROTOCOL.md 23.8) a device of yours, and one the user trusts, as a tag: a pill with an icon (both sniffers' tables,
  // the Bluetooth sniffer's sheet and tracker cards). kind 'yours' | 'trusted'; title: where it comes from.
  function ownTag(kind, text, title) {
    return h('span.own-tag.' + kind, { title: title || '' }, icon(kind === 'yours' ? 'home' : 'shield'), h('span', text));
  }
  // (PROTOCOL.md 18.5) your network as ZIGMon read it from UniFi: an access point of yours, and the line saying what came;
  // (23.8) one ZIGMon has (a Shelly's or a gateway's soft AP)
  function wsApTags(a) {
    const t = [];
    if (a.own) t.push(['yours', 'Yours', 'Your access point, from ZIGMon (UniFi)' + (a.own_ap ? ': ' + a.own_ap : '')]);
    else if (a.zigmon) t.push(['yours', 'Yours', a.zigmon.text || 'In ZIGMon']);
    if (a.trusted && !a.own) t.push(['trusted', 'Trusted', 'Marked trusted by you']);
    return t;
  }
  function wsApSub(a) {
    return [a.own ? 'UniFi' + (a.own_ap ? ' ' + a.own_ap : ' AP') : '', !a.own && a.zigmon ? 'in ZIGMon: ' + a.zigmon.name : '',
      a.vendor || (a.random ? 'randomised address' : ''), a.own || a.trusted ? '' : a.watched ? 'not trusted' : ''].filter(Boolean).join(' · ');
  }
  function wsOwnText(o) {
    if (!o || !o.have) return '';
    const n = (v, one, many) => (v || 0) + ' ' + (v === 1 ? one : many);
    return 'Your network from ZIGMon (UniFi): ' + n(o.ssids, 'SSID', 'SSIDs') + ', ' + n(o.aps, 'access point', 'access points') +
      ', updated ' + (o.ago === undefined ? '-' : o.ago < 60 ? 'just now' : wsAgo(o.ago) + ' ago') + '.';
  }
  function wsOwnMore(o) {
    if (!o || !o.have) return '';
    return [o.heard !== undefined ? o.heard + ' of their access points heard here' : '',
      o.channels && o.channels.length ? '2.4 GHz channels in use: ' + o.channels.join(', ') : '',
      o.cleared ? o.cleared + ' earlier alert' + (o.cleared === 1 ? '' : 's') + ' about them cleared' : '',
      o.watch === 'manual' ? 'your SSIDs in Settings win (only those are watched)' : 'their SSIDs are watched with the gateway\'s own Wi-Fi',
      o.dropped ? o.dropped + ' left out (over the limits)' : ''].filter(Boolean).join(' · ');
  }
  // (1.3.4) nothing from ZIGMon yet: the box says so and where it is switched on (in ZIGMon, not here), so the
  // UniFi link is found from this page too
  const WS_OWN_WHERE = 'Switch it on in ZIGMon: Settings → Devices → ESP32 gateways → “Tell the gateways’ Wi-Fi sniffers my UniFi network” ' +
    '(ZIGMon needs its UniFi controller set up). Until then the gateway learns your access points by itself.';
  function wsOwnBox() {
    const t = h('b'), m = h('div.dim.small');
    const el = h('div.ws-own', icon('shield'), h('div', t, m));
    el.hidden = true;
    return { el, update: (o) => {
      const k = wsOwnText(o), none = !k && !!o && o.have === false;
      el.hidden = !k && !none;
      el.classList.toggle('none', none);
      patch(t, k || 'Your network from ZIGMon (UniFi): not received');
      patch(m, k ? wsOwnMore(o) : WS_OWN_WHERE);
    } };
  }
  function wsApsView(ctx) {
    const t = wsTable(ctx, 'access points', [
      { k: 'ssid', label: 'Network', text: wsSsid, tags: wsApTags, sub: wsApSub, cls: (a) => a.watched && !a.trusted ? 'warn-t' : a.hidden ? 'dim' : '' },
      { k: 'bssid', label: 'BSSID', mono: true, hp: true, text: (a) => a.bssid },
      { k: 'ch', label: 'Ch', r: true, text: (a) => a.ch || '-', sort: (a) => a.ch },
      { k: 'rssi', label: 'Signal', r: true, def: true, desc: true, text: (a) => dbm(a.rssi), sort: (a) => a.rssi, sub: (a) => a.min + ' / ' + a.max },
      { k: 'sec', label: 'Security', text: (a) => a.sec, cls: (a) => 'badge ' + (WS_SEC[a.sec] || 'plain'), sub: (a) => [a.pmf ? 'PMF ' + a.pmf : '', a.ent ? 'Enterprise' : '', a.wps ? 'WPS' : ''].filter(Boolean).join(' · ') },
      { k: 'std', label: 'Standard', hp: true, text: (a) => '802.11' + a.std, sub: (a) => a.width + ' MHz' + (a.streams ? ' · ' + a.streams + ' stream' + (a.streams > 1 ? 's' : '') : '') },
      { k: 'clients', label: 'Clients', r: true, desc: true, text: (a) => String(a.clients) + (a.bss_sta !== undefined ? ' (' + a.bss_sta + ')' : ''), sort: (a) => a.clients },
      { k: 'bps', label: 'Beacons/s', r: true, hp: true, desc: true, text: (a) => fmtNum(a.bps, 1), sort: (a) => a.bps },
      { k: 'ago', label: 'Last seen', r: true, text: (a) => wsAgo(a.ago), sort: (a) => a.ago },
    ], (a) => a.bssid, (a) => wsApDetail(ctx, a), 'No access points heard yet.');
    const el = h('div.card.ws-card', t.bar, t.wrap);
    return { el, update: (d) => t.draw(d.items || []) };
  }
  function wsApDetail(ctx, a) {
    const trust = a.watched && !a.own ? h('button.small', { type: 'button', onclick: (e) => withBusy(e.currentTarget, async () => {
      await api('/m/wifisniff/x/trust', { bssid: a.bssid, trusted: !a.trusted });
      toast(a.trusted ? 'No longer trusted: ' + a.bssid : 'Trusted: ' + a.bssid, 'ok');
      wsTick(ctx);
    }) }, icon(a.trusted ? 'x' : 'shield'), a.trusted ? 'Do not trust' : 'Trust this access point') : null;
    return h('div.ws-det', kv([['BSSID', h('span.mono', a.bssid)], ['Vendor', a.vendor || (a.random ? 'a locally administered (randomised) address' : 'not in the table')],
      ['SSID', a.hidden ? (a.ssid ? a.ssid + ' (hidden, named by a probe response)' : 'hidden') : a.ssid], ['Channel', a.ch + ' · ' + a.width + ' MHz'],
      ['Security', a.sec + (a.ent ? ', Enterprise (802.1X)' : '') + (a.pmf ? ', PMF ' + a.pmf : ', no PMF')], ['Standard', '802.11' + a.std + (a.streams ? ', ' + a.streams + ' spatial stream' + (a.streams > 1 ? 's' : '') : '')],
      ['Signal', dbm(a.rssi) + ' (min ' + a.min + ', max ' + a.max + ')'], ['Beacon interval', a.bi + ' TU (' + Math.round(a.bi * 1.024) + ' ms), ' + fmtNum(a.bps, 1) + ' heard per second'],
      ['Country', a.cc], ['Stations', a.clients + ' seen' + (a.bss_sta !== undefined ? ', ' + a.bss_sta + ' by its BSS Load' : '') + (a.bss_util !== undefined ? ', channel ' + a.bss_util + ' % busy by its own count' : '')],
      ['First seen', wsAgo(a.seen) + ' ago'], ['Yours', a.own ? 'by your network from ZIGMon (UniFi)' + (a.own_ap ? ': access point ' + a.own_ap : '') : a.zigmon ? a.zigmon.text || a.zigmon.name : ''],
      ['Watched', a.watched ? (a.own ? 'one of your networks, your access point' : a.trusted ? 'one of your networks, trusted' : 'one of your networks, NOT trusted') : '']]), trust);
  }
  function wsClientsView(ctx) {
    const t = wsTable(ctx, 'clients', [
      { k: 'mac', label: 'Station', mono: true, text: (c) => c.mac, tags: (c) => c.zigmon ? [['yours', 'Yours', c.zigmon.text || 'In ZIGMon']] : [],
        sub: (c) => [c.zigmon ? 'in ZIGMon: ' + c.zigmon.name : '', c.random ? 'randomised address' : c.vendor || ''].filter(Boolean).join(' · ') },
      { k: 'net', label: 'Network', text: (c) => c.ssid || (c.bssid ? c.bssid : 'not associated'), cls: (c) => c.bssid ? '' : 'dim' },
      { k: 'rssi', label: 'Signal', r: true, desc: true, text: (c) => c.rssi ? dbm(c.rssi) : '-', sort: (c) => c.rssi || -200 },
      { k: 'fps', label: 'Frames/s', r: true, desc: true, def: true, text: (c) => fmtNum(c.fps, 1), sort: (c) => c.fps },
      { k: 'bytes', label: 'Volume', r: true, hp: true, desc: true, text: (c) => c.bytes < 1024 ? c.bytes + ' B' : bytes(c.bytes), sort: (c) => c.bytes, sub: (c) => c.frames + ' frames' },
      { k: 'probes', label: 'Searches for', hp: true, text: (c) => (c.probes || []).join(', '), qget: (c) => c.probes || [], cls: () => 'dim' },
      { k: 'ago', label: 'Last seen', r: true, text: (c) => wsAgo(c.ago), sort: (c) => c.ago },
    ], (c) => c.mac, null, 'No stations heard yet.');
    const note = h('div.help.ws-note', icon('info'), ' Phones and laptops use a randomised address per network (and change it): one device can show up as several. The volume counts the frames\' lengths only; no payload is read.');
    const el = h('div.card.ws-card', t.bar, t.wrap, note);
    return { el, update: (d) => t.draw(d.items || []) };
  }
  function wsChannelsView(ctx) {
    const head = h('div.ws-chhead');
    const chart = h('canvas.ws-chart', { 'aria-label': 'Wi-Fi channels: utilisation and frames' });
    const hint = h('div');
    const t = wsTable(ctx, 'channels', [
      { k: 'ch', label: 'Channel', def: true, text: (c) => String(c.ch), sort: (c) => c.ch },
      { k: 'util', label: 'Air time', r: true, desc: true, text: (c) => fmtNum(c.util, 1) + ' %', sort: (c) => c.util },
      { k: 'fps', label: 'Frames/s', r: true, desc: true, text: (c) => fmtNum(c.fps, 1), sort: (c) => c.fps },
      { k: 'aps', label: 'APs', r: true, desc: true, text: (c) => String(c.aps), sort: (c) => c.aps },
      { k: 'mix', label: 'Mgmt / ctrl / data', r: true, hp: true, text: (c) => c.mgmt + ' / ' + c.ctrl + ' / ' + c.data, sort: (c) => c.frames },
      { k: 'noise', label: 'Noise', r: true, hp: true, text: (c) => c.noise !== undefined ? dbm(Math.round(c.noise)) : '-', sort: (c) => c.noise || -200 },
      { k: 'load', label: 'Overlap load', r: true, hp: true, text: (c) => fmtNum(c.load, 1), sort: (c) => c.load },
      { k: 'listen', label: 'Listened', r: true, hp: true, text: (c) => dur(c.listen_s || 0), sort: (c) => c.listen_s },
    ], (c) => String(c.ch), null, 'No channel listened to yet.');
    const big = {};
    for (const [k, label] of [['recommend', 'Quietest for a new network'], ['busiest', 'Busiest'], ['own', 'Your network']]) {
      big[k] = h('b.efr-big');
      head.appendChild(h('div', h('span.dim', label + ' '), big[k]));
    }
    const el = h('div', h('div.card.ws-card', head, chart, h('div.efr-legend.small.dim', h('span.k.lv', 'air time %'), h('span.k.pk', 'frames/s'), h('span.k.wf', 'your channel'), h('span.k.rc', 'recommended')), hint),
      h('div', { style: 'height:16px' }), h('div.card.ws-card', t.bar, t.wrap));
    return { el, update: (d) => {
      patch(big.recommend, d.recommend ? String(d.recommend) : '-');
      patch(big.busiest, d.busiest ? String(d.busiest) : '-');
      patch(big.own, d.own ? String(d.own) : '-');
      const key = d.hint || '';
      if (hint.dataset.k !== key) { hint.dataset.k = key; clear(hint); if (key) add(hint, banner('warn', 'alert', key)); }
      t.draw(d.items || []);
      if (d.items && d.items.length) requestAnimationFrame(() => wsChart(chart, d));
    } };
  }
  function wsChart(c, d) {
    const narrow = (c.clientWidth || 600) < 520;
    const [g, w, H] = efrCanvas(c, narrow ? 180 : 220);
    const css = getComputedStyle(document.documentElement);
    const dim = css.getPropertyValue('--dim').trim() || '#8B94A3', line = css.getPropertyValue('--line').trim() || '#262C37';
    const items = d.items || [], n = items.length;
    const L = narrow ? 30 : 38, R = 8, T = 14, B = 22, pw = w - L - R, ph = H - T - B;
    const y = (v) => T + (1 - Math.max(0, Math.min(100, v)) / 100) * ph;
    const maxF = Math.max(10, ...items.map((x) => x.fps || 0));
    g.font = '11px system-ui, sans-serif';
    g.strokeStyle = line;
    g.fillStyle = dim;
    for (let v = 0; v <= 100; v += 25) { g.beginPath(); g.moveTo(L, y(v) + 0.5); g.lineTo(w - R, y(v) + 0.5); g.stroke(); g.fillText(v + '%', 2, y(v) + 4); }
    const bw = pw / n;
    items.forEach((x, i) => {
      const x0 = L + i * bw + bw * 0.15, ww = bw * 0.7;
      if (x.ch === d.own) { g.fillStyle = 'rgba(88,166,255,.10)'; g.fillRect(L + i * bw, T, bw, ph); }
      g.fillStyle = x.ch === d.recommend ? '#3FB950' : efrColor(-100 + Math.min(60, x.util));
      g.fillRect(x0, y(x.util), ww, T + ph - y(x.util));
      // frames/s: a tick
      g.fillStyle = 'rgba(230,233,239,.85)';
      g.fillRect(x0, T + ph - (x.fps / maxF) * ph - 1, ww, 2);
      g.fillStyle = x.ch === d.recommend ? '#3FB950' : x.ch === d.own ? '#58A6FF' : dim;
      const lab = String(x.ch);
      g.fillText(lab, L + i * bw + bw / 2 - g.measureText(lab).width / 2, H - 6);
      if (x.aps && !narrow) { g.fillStyle = dim; const a = x.aps + ' AP'; g.fillText(a, L + i * bw + bw / 2 - g.measureText(a).width / 2, Math.max(T + 10, y(x.util) - 4)); }
    });
  }
  function wsSecurityView(ctx) {
    const sum = h('div.ws-kinds');
    const list = h('div.list.ws-alerts');
    const items = new Map();
    // (1.5.5) forget the alerts here (and their counts above); what the sniffer hears stays
    const clr = h('button.small.ghost', { type: 'button', title: 'Forget these alerts and their counts on this gateway (ZIGMon keeps its own)',
      onclick: (e) => withBusy(e.currentTarget, async () => {
        if (!items.size && !list.querySelector('.ws-alert')) { toast('No alerts to clear', 'ok'); return; }
        if (!await confirmSheet('Clear the alerts?', 'The alerts listed here and the counts above are forgotten on this gateway. What it hears stays, and a new attack raises a new alert.', 'Clear', 'danger')) return;
        const r = await api('/m/wifisniff/x/clear_alerts', {});
        for (const [, x] of items) x.el.remove();
        items.clear();
        toast((r && r.cleared ? r.cleared : 0) + ' alert(s) cleared', 'ok');
        wsTick(ctx);
      }) }, icon('trash'), 'Clear');
    const learn = h('div.help');
    const own = wsOwnBox();
    const atk = wsAttacksCard(ctx);
    const el = h('div.ws-stack', h('div.card.ws-card', h('h2', icon('shield'), 'Security monitor'), own.el, learn, sum), atk.el,
      h('div.card.ws-card', h('h2', icon('alert'), 'Alerts', h('span.right.ws-alert-tools', h('span.dim.small', 'newest first'), clr)), list));
    return { el, update: (d, st) => {
      if (isBusy(el)) return;
      own.update(st.own);
      atk.update(st);
      clear(sum);
      const pk = d.per_kind || {}, on = st.attacks || {};
      for (const k of Object.keys(WS_KIND)) {
        if (WS_KIND_OF[k] && !on[WS_KIND_OF[k]] && !pk[k]) continue;   // (18.6) off and never happened: not shown
        add(sum, h('div.ws-kind' + (pk[k] ? (WS_KIND_OF[k] && k !== 'jamming_over' ? '.hit.crit' : '.hit') : ''), h('b', String(pk[k] || 0)), h('span', WS_KIND[k])));
      }
      patch(learn, (st.learn_left ? 'Learning your access points for ' + dur(st.learn_left) + ' more: until then, the access points of your networks are trusted as they appear. ' : '') +
        (st.own && st.own.have && st.own.watch !== 'manual' ? 'Your networks: the gateway\'s own Wi-Fi and the SSIDs from ZIGMon (UniFi); an access point of yours is recognised by its BSSID and its security. '
          : 'Your networks: the SSIDs in Settings (default: the gateway\'s own Wi-Fi). ') + (d.sent !== undefined ? d.sent + ' alerts sent to ZIGMon' + (d.held_back ? ', ' + d.held_back + ' lost to the rate limit' : '') + '. ' : '') +
        (d.eapol ? d.eapol + ' WPA handshake frames seen (counted only).' : ''));
      const rows = d.items || [];
      if (!rows.length && !items.size) { if (!list.firstChild) list.appendChild(h('div.empty', icon('shield'), 'No alerts. Deauthentication floods, evil twins of your networks, beacon and probe floods show up here.')); return; }
      if (list.firstChild && list.firstChild.classList && list.firstChild.classList.contains('empty')) clear(list);
      const keep = new Set();
      let at = list.firstChild;
      for (const a of rows) {
        keep.add(a.seq);
        let e = items.get(a.seq);
        if (!e) {
          const when = h('span.dim.small'), note = h('div.s.ws-cleared');
          e = { el: h('div.item.ws-alert.' + a.level, h('span.badge.' + (a.level === 'info' ? 'plain' : a.level), WS_KIND[a.kind] || a.kind),
            h('div', { style: 'min-width:0;flex:1' }, h('div.t', a.text), h('div.s', [a.mac ? 'From ' + a.mac : '', a.target ? (a.target === 'FF:FF:FF:FF:FF:FF' ? 'to every station' : 'to ' + a.target) : '', a.channels && a.channels.length ? wsChRange(a.channels) : 'channel ' + a.ch].filter(Boolean).join(' · ')), note), when), when, note };
          items.set(a.seq, e);
        }
        patch(e.when, a.at ? fmtTime(a.at, true) : wsAgo(a.ago) + ' ago');
        // (18.5) an access point that turned out to be yours (ZIGMon's UniFi description): cleared, with the note why
        e.el.classList.toggle('cleared', !!a.cleared);
        patch(e.note, a.cleared ? (a.note || 'Your access point (from ZIGMon, UniFi): cleared automatically') : '');
        e.note.hidden = !a.cleared;
        if (e.el !== at) list.insertBefore(e.el, at); else at = at.nextSibling;
        at = e.el.nextSibling;
      }
      for (const [k, e] of items) if (!keep.has(k)) { e.el.remove(); items.delete(k); }
    } };
  }
  // (PROTOCOL.md 18.6) Attacks and jamming: the two switches, the jamming detector's state and the 2.4 GHz channels it
  // judges (bad / normal / still learning) - patched in place every tick
  // (18.6) "channels 1-13" / "channels 1, 6, 11": a jamming alert's channels, runs folded
  function wsChRange(cs) {
    const runs = [];
    for (const c of cs) { const r = runs[runs.length - 1]; if (r && c === r[1] + 1) r[1] = c; else runs.push([c, c]); }
    return (cs.length > 1 ? 'channels ' : 'channel ') + runs.map((r) => r[0] === r[1] ? String(r[0]) : r[1] === r[0] + 1 ? r[0] + ', ' + r[1] : r[0] + '\u2013' + r[1]).join(', ');
  }
  function wsAttacksCard(ctx) {
    const headline = h('div.ws-jam-t'), sub = h('div.dim.small.ws-jam-s');
    const ownChip = h('span.badge'), ownSub = h('div.dim.small');
    const jamChip = h('span.badge'), jamSub = h('div.dim.small');
    const strip = h('div.ws-jam-strip', { role: 'img' });
    const legend = h('div.ws-jam-legend.small.dim', h('span.k.bad', 'Affected'), h('span.k.ok', 'Normal'), h('span.k.learn', 'Learning'));
    const warn = h('div');
    const meter = h('div.ws-jam-meter', h('i'));
    const go = h('button.small', { type: 'button', onclick: () => { history.replaceState(null, '', '#/m/wifisniff/settings'); ctx.ws.tab = 'settings'; wsShowTab(ctx); } }, icon('cog'), 'Open Settings');
    const empty = h('div.empty', icon('shield'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'Both are off'),
      h('div', 'Attacks on your network (deauthentication against your access points, spoofed frames) and possible jamming of the 2.4 GHz band. Switch them on in Settings.'),
      h('div', { style: 'margin-top:14px' }, go));
    const tiles = h('div.ws-atk-tiles',
      h('div.ws-atk-tile', h('div.ws-atk-h', h('b', 'Attacks on your network'), ownChip), ownSub),
      h('div.ws-atk-tile', h('div.ws-atk-h', h('b', 'Jamming detector'), jamChip), jamSub));
    const body = h('div', tiles, warn, h('div.ws-jam', h('div.ws-jam-head', h('div', { style: 'min-width:0;flex:1' }, headline, sub)), meter, strip, legend));
    const el = h('div.card.ws-card', h('h2', icon('wave'), 'Attacks and jamming'), empty, body);
    let cells = [], max = 0;
    return { el, update: (st) => {
      const a = st.attacks || {};
      const anyOn = !!(a.own || a.jam);
      empty.hidden = anyOn || !st.active;
      body.hidden = !anyOn;
      el.hidden = !st.enabled;
      if (!anyOn) return;
      patch(ownChip, a.own ? (a.own_ready ? 'Watching' : 'Waiting') : 'Off');
      ownChip.className = 'badge ' + (a.own ? (a.own_ready ? 'ok' : 'warn') : 'plain');
      patch(ownSub, !a.own ? 'Off in Settings.' : a.own_ready ? 'Deauthentication against your access points from ' + ((ctx.d.settings || {}).own_deauth_threshold || 10) + ' frames in 10 s, and frames spoofed in their name.'
        : 'Needs your network from ZIGMon (UniFi): ZIGMon sends it when "Tell the gateways’ Wi-Fi sniffers my UniFi network" is on.');
      const bad = a.bad || [], jamming = !!a.jamming, learning = a.jam && a.listened && a.learned < Math.min(3, a.listened);
      patch(jamChip, !a.jam ? 'Off' : jamming ? 'Jamming' : learning ? 'Learning' : bad.length ? 'Suspicious' : 'Normal');
      jamChip.className = 'badge ' + (!a.jam ? 'plain' : jamming ? 'crit' : learning ? 'info' : bad.length ? 'warn' : 'ok');
      patch(jamSub, !a.jam ? 'Off in Settings.' : 'Said after ' + (a.min_s || 30) + ' s across the band' + (a.efr ? '; the EFR32 spectrum is used too.' : '.'));
      el.querySelector('.ws-jam').hidden = !a.jam;
      if (!a.jam) { clear(warn); return; }
      const why = { beacons: 'beacons lost', own: 'your access points unheard', noise: 'noise floor up', efr: 'the EFR32 sees the whole band raised' };
      const ev = (a.why || []).map((w) => why[w] || w).join(', ');
      const nch = st.max_channel || 13;
      patch(headline, jamming ? (bad.length ? bad.length + ' of ' + nch + ' channels affected' : 'The whole band raised') : learning ? 'Learning what is normal' : bad.length ? 'Something on ' + bad.length + ' channel' + (bad.length > 1 ? 's' : '') : 'The 2.4 GHz band looks normal');
      patch(sub, jamming ? 'For ' + dur(a.since || 0) + ' so far' + (ev ? ': ' + ev : '') + (a.rise ? ' (+' + a.rise + ' dB)' : '') + '.'
        : learning ? 'Each channel needs about 20 s of listening first: ' + a.learned + ' of ' + a.listened + ' channels learned.'
          : bad.length ? (a.suspect_s ? 'Suspicious for ' + a.suspect_s + ' s of the ' + (a.min_s || 30) + ' s before it is said.' : 'Not across the band: a microwave oven or one access point restarting looks like this.')
            : 'Beacons and the noise floor as usual on ' + a.learned + ' channel' + (a.learned === 1 ? '' : 's') + '.');
      const k = jamming ? 'crit' : '';
      if (warn.dataset.k !== k) {
        warn.dataset.k = k;
        clear(warn);
        if (jamming) add(warn, banner('crit', 'alert', h('b', 'Possible jamming on 2.4 GHz. '), 'Wi-Fi and Zigbee links nearby may drop. A jammer is illegal in most countries: look for a device that appeared recently, or note the time for the police.'));
      }
      const pct = jamming ? 100 : Math.min(100, Math.round(100 * (a.suspect_s || 0) / (a.min_s || 30)));
      meter.hidden = jamming || !a.suspect_s;
      meter.firstChild.style.width = pct + '%';
      meter.title = 'Suspicious ' + (a.suspect_s || 0) + ' s of ' + (a.min_s || 30) + ' s';
      const n = st.max_channel || 13;
      if (n !== max) {
        max = n;
        clear(strip);
        strip.style.setProperty('--n', String(n));
        cells = [];
        for (let c = 1; c <= n; c++) { const e = h('span.ws-jam-c', h('b', String(c))); cells.push(e); strip.appendChild(e); }
      }
      const known = new Set(a.learned_ch || []);
      cells.forEach((e, i) => {
        const c = i + 1, isBad = bad.indexOf(c) >= 0;
        const cls = 'ws-jam-c ' + (isBad ? 'bad' : known.has(c) ? 'ok' : 'learn');
        if (e.className !== cls) e.className = cls;
        e.title = 'Channel ' + c + ': ' + (isBad ? 'beacons lost or noise raised' : known.has(c) ? 'normal' : 'still learning');
      });
      strip.setAttribute('aria-label', bad.length ? 'Channels affected: ' + bad.join(', ') : 'No channel affected');
    } };
  }
  function wsExportView(ctx) {
    const info = h('div.stats');
    const parts = {};
    for (const [k, label] of [['records', 'Frames kept'], ['bytes', 'File size'], ['cap', 'Ring buffer']]) { parts[k] = h('b'); info.appendChild(h('div.stat', h('span', label), parts[k])); }
    const dl = h('button.primary', { type: 'button' }, icon('download'), 'Download pcap');
    dl.addEventListener('click', () => withBusy(dl, () => download({ what: 'wifipcap' }, true, 'Download the Wi-Fi capture',
      'It lists the networks and devices around you (addresses, names they search for). No payload and no key material is in it. Keep it private.')));
    const clr = h('button', { type: 'button', onclick: (e) => withBusy(e.currentTarget, async () => {
      if (!await confirmSheet('Clear what the sniffer knows?', 'The access points, stations, channel counts, alerts and the captured frames are forgotten; it starts afresh.', 'Clear', 'danger')) return;
      await api('/m/wifisniff/x/clear', {});
      toast('Cleared', 'ok');
      wsTick(ctx);
    }) }, icon('trash'), 'Clear all');
    const off = h('div');
    const el = h('div.card.ws-card', h('h2', icon('download'), 'Capture (pcap)'),
      h('div.help', 'A pcap file (radiotap, link type 127) for Wireshark: the management and control frames, and of data frames the 802.11 header only - never a payload; a WPA handshake\'s frames are cut to their header too. A ring in PSRAM: the oldest frames go first. The admin password is asked again; the link works once.'),
      off, info, h('div.card-foot.between', clr, dl));
    return { el, update: (d, st) => {
      const p = st.pcap || {};
      patch(parts.records, String(p.records || 0));
      patch(parts.bytes, bytes(p.bytes || 0));
      patch(parts.cap, p.on ? bytes(p.capacity) : 'off');
      dl.disabled = !p.on || !p.records;
      const why = !p.psram ? 'This board has no PSRAM: no room for a capture.' : !p.setting ? 'Off in Settings ("Keep frames for the pcap download").' : !st.enabled ? 'The sniffer is off.' : '';
      if (off.dataset.k !== why) { off.dataset.k = why; clear(off); if (why) add(off, banner('info', 'info', why)); }
    } };
  }
  function wsSettingsView(ctx) {
    const sc = ctx.d.schema || {}, vals = ctx.d.settings || {};
    const fields = (sc.settings || []).filter((f) => f.key !== 'enabled' && f.type !== 'objects');
    const own = wsOwnBox();
    const form = h('form');
    const fg = h('div.form-grid');
    for (const f of fields) fg.appendChild(fieldEl(f, vals[f.key], 'edit'));
    // presence by Wi-Fi: the tracked devices
    const rows = h('div.ws-tracks');
    const addRow = (t) => {
      const nm = textIn(t.name, { maxlength: 32, placeholder: 'Living-room TV', 'aria-label': 'Name' });
      const mc = textIn(t.mac, { maxlength: 17, placeholder: 'AA:BB:CC:DD:EE:FF', 'aria-label': 'MAC address', class: 'mono' });
      const aw = h('input', { type: 'number', min: 1, max: 120, value: t.away || 10, 'aria-label': 'Away after (minutes)', inputmode: 'numeric' });
      const row = h('div.ws-track', nm, mc, h('label.ws-away', aw, h('span.dim.small', 'min')), h('button.small.ghost', { type: 'button', title: 'Remove', onclick: () => row.remove() }, icon('trash')));
      row._get = () => ({ name: nm.value.trim(), mac: mc.value.trim(), away: Number(aw.value) || 10, id: t.id || undefined });
      row._set = (n, m) => { nm.value = n; mc.value = m; aw.value = 10; };
      row._name = nm;
      rows.appendChild(row);
      return row;
    };
    // (1.3.0) a heard station picked in the sheet: into an empty row if there is one, else a new row; Save settings stores it
    const pick = (name, mac) => {
      const empty = Array.from(rows.children).find((r) => { const g = r._get(); return !g.name && !g.mac; });
      const row = empty || addRow({});
      row._set(name, mac);
      row._name.focus();
      row._name.select();
      toast('Added ' + mac + ' \u2014 check the name, then Save settings', 'ok');
    };
    const maxTracks = ((sc.settings || []).find((f) => f.key === 'tracked') || {}).max_items || 8;
    for (const t of vals.tracked || []) addRow(t);
    const save = h('button.primary', { type: 'submit' }, 'Save settings');
    add(form, [fg, h('div.sub-h', { style: 'margin-top:18px' }, icon('presence'), 'Presence by Wi-Fi: tracked devices'),
      h('div.help', 'Fixed devices only: modern phones and laptops randomise their MAC address, so they cannot be followed this way (and should not be). A device is "here" while heard within its minutes.'),
      rows, h('div.row.ws-trackadd', h('button.small', { type: 'button', onclick: () => addRow({}) }, icon('plus'), 'Add a device'),
        h('button.small', { type: 'button', 'data-ws-pick': '', onclick: () => wsPickSheet(ctx, Array.from(rows.children).map((r) => r._get()), maxTracks, pick) },
          icon('search'), 'Add from heard devices')),
      h('div.card-foot', { style: 'padding-top:4px' }, save)]);
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      withBusy(save, async () => {
        const body = readForm(form, fields, 'edit');
        body.tracked = Array.from(rows.children).map((r) => r._get()).filter((x) => x.name || x.mac);
        await api('/m/wifisniff/settings', body);
        ctx.d = await api('/m/wifisniff');
        toast('Saved', 'ok');
      });
    });
    // (1.3.5) your network from ZIGMon (UniFi) into the fields: filled in to check and save, or emptied so it applies by
    // itself and stays current; and ZIGMon asked to read UniFi and send it again now. An empty field shows UniFi's value.
    const field = (k) => form.querySelector('[data-key="' + k + '"]');
    const flash = (el) => { if (!el) return; el.classList.remove('ws-filled'); void el.offsetWidth; el.classList.add('ws-filled'); };
    let ownList = null;
    const hints = () => {
      if (!ownList || !ownList.have) return;
      const ph = (k, v) => { const el = field(k); if (el && v) el.placeholder = 'from UniFi: ' + v; };
      ph('watch_ssids', (ownList.ssids || []).join(', '));
      ph('trusted_bssids', ownList.heard && ownList.heard.length ? 'your access points (' + (ownList.aps || []).length + '), recognised by themselves' : '');
      ph('watch_channels', (ownList.channels || []).join(','));
    };
    const loadOwn = async () => { try { ownList = await api('/m/wifisniff/x/own'); hints(); } catch (e) { /* the box says what came */ } return ownList; };
    // (1.5.6) one choice instead of three buttons: where your networks and access points come from.
    //  - From ZIGMon (UniFi): the two fields stay empty, so what ZIGMon sends applies by itself and stays current (saved
    //    at once); the fields show it, greyed.
    //  - My own list: the fields filled in from ZIGMon to start from, then edited and saved; it stays as typed.
    // ZIGMon sends your network on its own every few minutes; "Refresh now" only asks it to read UniFi at once.
    const OWN_KEYS = ['watch_ssids', 'trusted_bssids'];
    const ownMode = () => OWN_KEYS.some((k) => { const el = field(k); return el && el.value.trim(); }) ? 'own' : 'zigmon';
    const segZ = h('button', { type: 'button', 'data-v': 'zigmon' }, icon('shield'), 'From ZIGMon (UniFi)');
    const segO = h('button', { type: 'button', 'data-v': 'own' }, icon('edit'), 'My own list');
    const seg = h('div.seg.ws-ownseg', { role: 'group', 'aria-label': 'Where your networks come from' }, segZ, segO);
    const modeHelp = h('div.help.ws-ownhelp');
    const showMode = () => {
      const m = ownMode(), have = !!(ownList && ownList.have);
      segZ.classList.toggle('on', m === 'zigmon');
      segO.classList.toggle('on', m === 'own');
      for (const k of OWN_KEYS) { const el = field(k); if (el) { el.readOnly = m === 'zigmon'; el.classList.toggle('ws-from-zigmon', m === 'zigmon'); } }
      patch(modeHelp, m === 'zigmon'
        ? (have ? 'Your networks and access points come from ZIGMon (UniFi) and stay current by themselves: nothing to keep up to date here. Recommended.'
          : 'Waiting for ZIGMon: until it sends your network (UniFi in ZIGMon\'s Settings), the gateway\'s own Wi-Fi and the access points heard in the first 10 minutes count as yours.')
        : 'Your own list below wins over ZIGMon\'s and stays as typed: a new access point or SSID in UniFi is not picked up. Edit it, then Save settings.');
    };
    segZ.addEventListener('click', (e) => withBusy(e.currentTarget, async () => {
      if (ownMode() === 'zigmon') return;
      for (const k of OWN_KEYS) { const el = field(k); if (el) { el.value = ''; flash(el); } }
      hints();
      showMode();
      form.requestSubmit(save);   // saved at once: there is nothing to check
    }));
    segO.addEventListener('click', () => {
      if (ownMode() === 'own') return;
      const o = ownList;
      const set = (k, v) => { const el = field(k); if (el) { el.readOnly = false; el.value = v; flash(el); el.dispatchEvent(new Event('input', { bubbles: true })); } };
      if (o && o.have) {
        let trust = '';
        for (const b of o.heard || []) {
          const nx = trust ? trust + ', ' + b : b;
          if (nx.length > 300 || nx.split(',').length > 16) break;
          trust = nx;
        }
        set('watch_ssids', (o.ssids || []).slice(0, 16).join(', '));
        set('trusted_bssids', trust);
        toast('Filled in from ZIGMon to start from \u2014 edit, then Save settings', 'ok');
      } else {
        const el = field('watch_ssids');
        if (el) { el.readOnly = false; el.focus(); }
        toast('Type your SSIDs (and your access points\' BSSIDs), then Save settings', 'ok');
      }
      segZ.classList.remove('on');
      segO.classList.add('on');
      for (const k of OWN_KEYS) { const el = field(k); if (el) { el.readOnly = false; el.classList.remove('ws-from-zigmon'); } }
      patch(modeHelp, 'Your own list below wins over ZIGMon\'s and stays as typed: a new access point or SSID in UniFi is not picked up. Edit it, then Save settings.');
    });
    for (const k of OWN_KEYS) { const el = field(k); if (el) el.addEventListener('input', () => { if (!el.readOnly) { segZ.classList.toggle('on', ownMode() === 'zigmon'); segO.classList.toggle('on', ownMode() === 'own' || !segZ.classList.contains('on')); } }); }
    const askBtn = h('button.small.ghost', { type: 'button', title: 'ZIGMon sends your network every few minutes by itself; this asks it to read UniFi and send it now',
      onclick: (e) => withBusy(e.currentTarget, async () => {
        await api('/m/wifisniff/x/own_refresh', {});
        toast('ZIGMon asked: it reads UniFi and sends your network within a minute', 'ok');
        setTimeout(async () => { await loadOwn(); showMode(); }, 20000);
      }) }, icon('refresh'), 'Refresh now');
    const tools = h('div.ws-owntools', h('div.ws-ownrow', seg, askBtn), modeHelp);
    loadOwn().then(showMode);
    showMode();
    return { el: h('div.card.ws-card', h('h2', icon('cog'), 'Settings'), own.el, tools, form), update: (d, st) => {
      own.update(st.own);
      if (st.own && st.own.have && (!ownList || !ownList.have || ownList.ago > (st.own.ago || 0) + 30)) loadOwn().then(showMode);
    } };
  }
  // ---- (1.11.0) the Bluetooth sniffer (blesniff) --------------------------------------------------------------
  // The Wi-Fi sniffer's page for Bluetooth advertisements: tabs Devices, Trackers, Activity, Security, Export,
  // Settings; the same 2 s timer of its own that patches what is drawn (wsTable: sort, filter and scroll stay), the
  // same status card. A device's row opens a sheet with everything heard of it and its Trust switch.
  const BZ_TABS = [['devices', 'Devices'], ['trackers', 'Trackers'], ['activity', 'Activity'], ['security', 'Security'], ['export', 'Export'], ['settings', 'Settings']];
  const BZ_CALL = { devices: 'devices', trackers: 'devices', security: 'alerts' };
  const BZ_TRACKERS = ['airtag', 'findmy', 'smarttag', 'tile', 'chipolo'];
  const BZ_KIND = { tracker_following: 'Tracker following', ble_spam: 'Popup spam', impersonation: 'Name impersonation',
    adv_flood: 'Advertising flood', new_tracker: 'New tracker', new_device: 'New device' };
  const BZ_CRIT = { tracker_following: 1, ble_spam: 1, impersonation: 1 };
  const BZ_ADDR = { public: 'public address', static: 'random static address', rpa: 'randomised address', nrpa: 'randomised address (non-resolvable)' };
  // 16-bit service UUIDs said in words (the rest as they are)
  const BZ_UUID = { '0xFEAA': 'Eddystone', '0xFE2C': 'Fast Pair', '0xFD5A': 'SmartTag', '0xFEED': 'Tile', '0xFEEC': 'Tile', '0xFE33': 'Chipolo',
    '0xFE65': 'Chipolo', '0xFE95': 'MiBeacon', '0xFCD2': 'BTHome', '0xFD50': 'Tuya', '0xA201': 'Tuya', '0x1812': 'HID', '0x180D': 'Heart rate',
    '0x180F': 'Battery', '0x180A': 'Device info', '0x1800': 'GAP', '0x1801': 'GATT', '0xFD6F': 'Exposure notification', '0x181A': 'Environment',
    '0x1809': 'Thermometer', '0x181C': 'User data', '0xFE9F': 'Google', '0xFD44': 'Apple', '0xFE03': 'Amazon' };
  const BZ_SETTINGS = [
    ['Scanning', 'radio', ['active', 'scan_window', 'scan_period']],
    ['Alerts', 'shield', ['tracker_minutes', 'tracker_gap', 'spam_threshold', 'flood_threshold', 'alert_hold', 'learn', 'new_alerts', 'alerts_zigmon']],
    ['Privacy and capture', 'lock', ['share_macs', 'pcap', 'trusted']]];
  function bzUuid(u) { const k = '0x' + String(u || '').replace(/^0x/i, '').toUpperCase(); return BZ_UUID[k] || k; }
  function bzName(d) { return d.name || (d.zigmon && d.zigmon.name) || (d.configured && d.configured.name) || '(no name)'; }
  function bzRandom(d) { return d.addr === 'rpa' || d.addr === 'nrpa'; }
  function bzIsTracker(d) { return !!d.tracker || BZ_TRACKERS.indexOf(d.kind) >= 0; }
  function bzKindCls(d) { return 'badge ' + (d.separated ? 'crit' : bzIsTracker(d) ? (bzMine(d) ? 'ok' : 'warn') : 'plain'); }
  function bzKindText(d) { return (d.kind_words || d.kind || 'Bluetooth device') + (d.separated ? ' · separated' : ''); }
  function bzVendor(d) { return d.vendor || (d.company !== undefined && d.company !== null && d.company !== 0xFFFF ? 'Company 0x' + Number(d.company).toString(16).toUpperCase().padStart(4, '0') : ''); }
  // (PROTOCOL.md 23.8) one of yours: a device ZIGMon has, or a sensor set up in BLE sensors here; trusted: the user's list
  function bzYours(d) { return !!(d.zigmon || d.configured); }
  function bzMine(d) { return bzYours(d) || !!d.trusted; }
  const BZ_VIA = { zigbee: 'Zigbee', shelly: 'Shelly Wi-Fi', ble: 'Bluetooth', gateway: 'gateway' };
  function bzYoursText(d) {
    if (d.zigmon) return d.zigmon.text || ('In ZIGMon as ' + d.zigmon.name);
    if (d.configured) return 'Your BLE sensor on this gateway: ' + d.configured.name;
    return '';
  }
  function bzTags(d) {
    const t = [];
    if (bzYours(d)) t.push(['yours', 'Yours', bzYoursText(d)]);
    if (d.trusted) t.push(['trusted', 'Trusted', 'Marked trusted by you: never a tracker alert']);
    return t;
  }
  function bzWhere(d) {
    if (d.zigmon) return 'in ZIGMon' + (d.zigmon.name !== d.name ? ': ' + d.zigmon.name : '') + (BZ_VIA[d.zigmon.via] ? ' (' + BZ_VIA[d.zigmon.via] + ')' : '');
    if (d.configured) return 'BLE sensor here: ' + d.configured.name;
    return '';
  }
  function bzSub(d) {
    return [bzWhere(d), bzVendor(d), d.kind_words || '', bzRandom(d) ? 'randomised address' : ''].filter(Boolean).join(' · ');
  }
  // how long a device has been near (first heard ... last heard), in seconds
  function bzNear(d) { return Math.max(0, (d.first || 0) - (d.last || 0)); }
  function bzOn(ctx) { return ((ctx.d || {}).module || {}).enabled !== false; }
  function bzPage(page, ctx) {
    const r = route();
    const t = BZ_TABS.find((x) => x[0] === r.parts[2]);
    ctx.ws = { tab: t ? t[0] : 'devices', st: null, data: {}, sort: {}, filter: {}, open: new Set(), views: {} };
    ctx.wsTop = h('div.ws-top');
    ctx.wsTabs = h('div.tabs.ws-tabs', { role: 'tablist' });
    ctx.wsBody = h('div.ws-body');
    add(page, [ctx.wsTop, ctx.wsTabs, ctx.wsBody]);
    for (const [k, label] of BZ_TABS) {
      const b = h('button', { type: 'button', role: 'tab', 'data-tab': k }, label);
      b.addEventListener('click', () => bzGo(ctx, k));
      ctx.wsTabs.appendChild(b);
    }
    bzShowTab(ctx);
    bzTick(ctx);
    clearInterval(S.wsTimer);
    S.wsTimer = setInterval(() => {
      if (ctx.token !== S.pageToken) { clearInterval(S.wsTimer); return; }
      if (document.hidden || !$('#sheet').hidden) return;
      bzTick(ctx);
    }, 2000);
  }
  function bzGo(ctx, k) { ctx.ws.tab = k; history.replaceState(null, '', '#/m/blesniff/' + k); bzShowTab(ctx); bzTick(ctx); }
  async function bzTick(ctx) {
    if (ctx.ws.ticking) return;
    ctx.ws.ticking = true;
    try {
      const st = await api('/m/blesniff/x/status').catch(() => null);
      if (ctx.token !== S.pageToken) return;
      if (st) ctx.ws.st = st;
      const tab = ctx.ws.tab, call = BZ_CALL[tab];
      if (call && st && st.running !== false && bzOn(ctx)) {
        const d = await api('/m/blesniff/x/' + call).catch(() => null);
        if (ctx.token !== S.pageToken) return;
        if (d) { ctx.ws.data[tab] = d; if (call === 'devices') ctx.ws.data.devices = ctx.ws.data.trackers = d; }
      }
      bzDrawTop(ctx);
      if (tab === ctx.ws.tab) bzUpdate(ctx);
    } finally { ctx.ws.ticking = false; }
  }
  function bzShowTab(ctx) {
    for (const b of ctx.wsTabs.children) { const on = b.dataset.tab === ctx.ws.tab; b.classList.toggle('on', on); b.setAttribute('aria-selected', on ? 'true' : 'false'); }
    const ws = ctx.ws;
    if (!ws.views[ws.tab]) ws.views[ws.tab] = ({ devices: bzDevicesView, trackers: bzTrackersView, activity: bzActivityView, security: bzSecurityView, export: bzExportView, settings: bzSettingsView })[ws.tab](ctx);
    clear(ctx.wsBody);
    ctx.wsBody.appendChild(ws.views[ws.tab].el);
    bzUpdate(ctx);
  }
  function bzUpdate(ctx) {
    const v = ctx.ws.views[ctx.ws.tab];
    if (v && v.update) v.update(ctx.ws.data[ctx.ws.tab] || {}, ctx.ws.st || {});
  }
  // off / switched on but not running: the words a tab shows instead of its data
  function bzWhy(ctx) {
    const st = ctx.ws.st || {};
    if (!bzOn(ctx)) return 'The Bluetooth sniffer is off: switch it on above.';
    if (!ctx.ws.st) return '';
    if (st.running === false) return 'Not running: ' + (st.why || 'the Bluetooth scanner is not listening (Bluetooth is off, or the gateway is still starting).');
    return '';
  }
  function bzEmpty(ctx, none) { return !bzWhy(ctx) ? none : !bzOn(ctx) ? 'Nothing is heard while it is off.' : 'Nothing is heard while it does not run.'; }
  function bzState(ctx) {
    const el = h('div.bz-state');
    return { el, update: () => {
      const why = bzWhy(ctx), kind = !bzOn(ctx) ? 'info' : 'warn';
      if (el.dataset.k === why) return;
      el.dataset.k = why;
      clear(el);
      if (why) add(el, banner(kind, kind === 'info' ? 'power' : 'alert', why));
    } };
  }
  function bzScanText(sc) {
    if (!sc) return '';
    const all = !sc.period || sc.window >= sc.period;
    return (all ? 'Listening all the time' : 'Listening ' + sc.window + ' s of every ' + sc.period + ' s') +
      (sc.active ? ', actively (asking for names: scan responses)' : ', passively') + (sc.efr ? '; the EFR32 radio feeds it too.' : '.');
  }
  // the status card: built once, patched
  function bzDrawTop(ctx) {
    const st = ctx.ws.st || {};
    let t = ctx.wsTopParts;
    if (!t) {
      t = ctx.wsTopParts = { chip: h('span.badge'), efr: h('span.badge.info', 'EFR32'), sub: h('div.ent-sub'), stats: {}, box: null };
      const box = h('div.stats.ws-stats');
      for (const [k, label] of [['devices', 'Devices in the table'], ['now', 'Heard now (60 s)'], ['trackers', 'Trackers'], ['randomised', 'Randomised'],
        ['rate', 'Adverts/s'], ['dropped', 'Dropped'], ['learn', 'Learning']]) {
        const b = h('b');
        t.stats[k] = { el: h('div.stat', h('span', label), b), b };
        box.appendChild(t.stats[k].el);
      }
      t.box = box;
      add(ctx.wsTop, h('div.card.ws-head',
        h('div.row.ws-headrow', h('div', { style: 'min-width:0;flex:1' }, h('div.ws-name', h('b', 'Bluetooth'), t.chip, t.efr), t.sub)),
        box,
        h('div.help.ws-legal', icon('shield'), ' Only what devices broadcast to everyone is heard: their advertisements, never a connection\'s content. Addresses and names stay on this gateway unless "Send addresses to ZIGMon" is on in Settings.')));
    }
    const on = bzOn(ctx), run = on && st.running !== false && !!ctx.ws.st;
    patch(t.chip, !on ? 'Off' : !ctx.ws.st ? 'Starting' : run ? 'Listening' : 'Not running');
    t.chip.className = 'badge ' + (!on ? 'plain' : run ? 'ok' : 'warn');
    t.efr.hidden = !run || !(st.scan && st.scan.efr);
    t.efr.title = 'An EFR32 radio feeds the scanner too';
    patch(t.sub, !on ? 'Off: switch it on above. It listens to the Bluetooth advertisements around the gateway with the shared scanner (as BLE sensors and presence do) and recognises ' +
      'trackers (AirTag, SmartTag, Tile, Chipolo), popup spam, advertising floods and devices using the name of yours.'
      : !ctx.ws.st ? 'Starting...' : !run ? (st.why ? cap(st.why) : 'The Bluetooth scanner is not listening.') : bzScanText(st.scan));
    const set = (k, v) => patch(t.stats[k].b, v);
    set('devices', st.devices !== undefined ? String(st.devices) + (st.capacity ? ' of ' + st.capacity : '') : '-');
    set('now', st.now !== undefined ? String(st.now) : '-');
    set('trackers', st.trackers !== undefined ? String(st.trackers) : '-');
    set('randomised', st.randomised !== undefined ? String(st.randomised) : '-');
    set('rate', st.adverts_s !== undefined ? fmtNum(st.adverts_s, 1) : '-');
    set('dropped', String(st.dropped || 0));
    set('learn', st.learn_left ? dur(st.learn_left) + ' left' : 'done');
    t.stats.learn.el.hidden = !run || !st.learn_left;
    t.stats.trackers.el.classList.toggle('bz-hot', !!st.trackers);
    t.box.hidden = !run;
  }
  // (23.8) which devices the table shows: all, yours (ZIGMon's, a sensor set up here, trusted) or the others
  const BZ_WHO = [['all', 'All'], ['yours', 'Yours'], ['others', 'Others']];
  function bzDevicesView(ctx) {
    const state = bzState(ctx);
    const t = wsTable(ctx, 'devices', [
      { k: 'name', label: 'Device', td: 'bz-dev', text: bzName, tags: bzTags, sub: bzSub,
        cls: (d) => d.separated ? 'crit-t' : bzIsTracker(d) && !bzMine(d) ? 'warn-t' : d.name || bzYours(d) ? '' : 'dim' },
      { k: 'mac', label: 'Address', mono: true, hp: true, text: (d) => d.mac, sub: (d) => ({ public: 'public', static: 'random static', rpa: 'randomised', nrpa: 'randomised' })[d.addr] || '' },
      { k: 'kind', label: 'Kind', hp: true, td: 'bz-kindc', text: bzKindText, cls: bzKindCls, sub: (d) => d.reading || '' },
      { k: 'rssi', label: 'Signal', r: true, def: true, desc: true, text: (d) => dbm(d.rssi), sort: (d) => d.rssi, sub: (d) => d.rssi_min + ' / ' + d.rssi_max },
      { k: 'rate', label: 'Adv/s', r: true, hp: true, desc: true, text: (d) => fmtNum(d.rate, 1), sort: (d) => d.rate, sub: (d) => d.adverts + ' heard' },
      { k: 'svc', label: 'Services', hp: true, td: 'bz-svc', text: (d) => (d.services || []).map(bzUuid).join(', ') || '-', qget: (d) => (d.services || []).map(bzUuid), cls: () => 'dim' },
      { k: 'last', label: 'Last seen', r: true, text: (d) => wsAgo(d.last), sort: (d) => d.last, sub: (d) => 'first ' + wsAgo(d.first) },
    ], (d) => d.mac, null, () => bzEmpty(ctx, ctx.ws.who === 'yours' ? 'None of yours heard now.' : 'No Bluetooth device heard yet.'), { open: (d) => bzDetail(ctx, d) });
    ctx.ws.who = ctx.ws.who || 'all';
    const who = h('div.seg.bz-who', { role: 'group', 'aria-label': 'Show' });
    let last = {};
    const counts = {};
    for (const [k, label] of BZ_WHO) {
      counts[k] = h('span.bz-who-n');
      const b = h('button', { type: 'button', 'data-v': k }, k === 'yours' ? icon('home') : null, label, counts[k]);
      b.addEventListener('click', () => { ctx.ws.who = k; mark(); draw(true); });
      who.appendChild(b);
    }
    const mark = () => { for (const b of who.children) b.classList.toggle('on', b.dataset.v === ctx.ws.who); };
    const draw = (force) => {
      const all = bzWhy(ctx) ? [] : last.items || [];
      const n = { all: all.length, yours: all.filter(bzMine).length };
      n.others = n.all - n.yours;
      for (const [k] of BZ_WHO) patch(counts[k], String(n[k]));
      t.draw(all.filter((d) => ctx.ws.who === 'yours' ? bzMine(d) : ctx.ws.who === 'others' ? !bzMine(d) : true), force);
    };
    mark();
    t.bar.insertBefore(who, t.bar.firstChild.nextSibling);
    const note = h('div.help.ws-note', icon('info'), ' Phones, watches and earbuds use a randomised address that changes every few minutes: one device can show up as several. ',
      h('b', 'Yours'), ': a device ZIGMon has (Zigbee, Shelly, Bluetooth, the gateways) or a sensor set up in BLE sensors here; ', h('b', 'Trusted'), ': marked by you. Click a row for everything heard of it.');
    const el = h('div', state.el, h('div.card.ws-card', t.bar, t.wrap, note));
    return { el, update: (d) => { state.update(); last = d; draw(); } };
  }
  // ---- (23.7) the sheet of one device: everything its advertisements say (x/device), its Trust switch ----------------
  // a reading's icon by its key
  const BZ_QIC = { temperature: 'thermo', dew_point: 'thermo', humidity: 'drop', moisture: 'leaf', battery: 'bolt', voltage: 'bolt', power: 'bolt',
    energy: 'bolt', current: 'bolt', illuminance: 'sun', uv: 'sun', light_level: 'sun', pressure: 'gauge', co2: 'cloud', tvoc: 'cloud', pm25: 'cloud',
    pm10: 'cloud', conductivity: 'leaf', mass: 'gauge', mass_lb: 'gauge', speed: 'wave', accel_x: 'wave', accel_y: 'wave', accel_z: 'wave', accel: 'wave',
    gyro: 'wave', rotation: 'refresh', tx_power: 'radio', movement: 'wave', adverts: 'history', uptime: 'clock', duration: 'clock', count: 'history',
    volume: 'drop', water: 'drop', gas: 'flame', precipitation: 'drop', rpm: 'fan', distance_mm: 'target', distance_m: 'target' };
  const BZ_PRESS = { press: 'press', double_press: 'double press', triple_press: 'triple press', long_press: 'long press', long_double_press: 'long double press',
    long_triple_press: 'long triple press', hold_press: 'hold', none: 'no event', rotate_left: 'turned left', rotate_right: 'turned right' };
  function bzFmt(v, d) {
    if (v === null || v === undefined) return '-';
    const n = Number(v);
    return (Math.abs(n) >= 100000 ? Math.round(n).toLocaleString('en-US') : n.toFixed(Math.max(0, Math.min(3, d || 0)))).replace(/^-/, '\u2212');
  }
  // a reading's colour by what it measures
  const BZ_QTONE = { temperature: 'q-heat', dew_point: 'q-heat', humidity: 'q-water', moisture: 'q-water', volume: 'q-water', water: 'q-water', precipitation: 'q-water',
    battery: 'q-power', voltage: 'q-power', power: 'q-power', energy: 'q-power', current: 'q-power', illuminance: 'q-light', uv: 'q-light', light_level: 'q-light',
    pressure: 'q-air', co2: 'q-air', tvoc: 'q-air', pm25: 'q-air', pm10: 'q-air', gas: 'q-heat' };
  function bzTile(ic, label, value, unit, tone, sub) {
    return h('div.bz-tile' + (tone ? '.' + tone : ''), h('span.bz-tile-ic', icon(ic)),
      h('div.bz-tile-b', h('div.bz-tile-l', label), h('div.bz-tile-v', h('b', value), unit ? h('span.bz-tile-u', unit) : null), sub ? h('div.bz-tile-s', sub) : null));
  }
  function bzSec(ic, title, ...kids) { return h('section.bz-sec', h('h3.bz-sec-h', icon(ic), title), ...kids); }
  function bzValTiles(vals) {
    return h('div.bz-tiles', (vals || []).map((v) => bzTile(BZ_QIC[v.k] || 'sensor', v.label, v.k === 'uptime' ? dur(Math.round(v.v)) : bzFmt(v.v, v.d), v.k === 'uptime' ? '' : v.unit,
      BZ_QTONE[v.k] || '')));
  }
  function bzHex(hex) {   // "0A1B2C..." in groups of two, wrapped
    return h('code.bz-hex', String(hex || '').replace(/(..)/g, '$1 ').trim() || '(empty)');
  }
  function bzAdvSec(title, a) {
    if (!a) return null;
    const rows = [];
    for (const x of a.service_data || []) rows.push(h('div.bz-ad', h('span.bz-ad-k', 'Service data ' + x.uuid + (x.name ? ' · ' + x.name : '')), bzHex(x.hex)));
    for (const x of a.manufacturer || []) rows.push(h('div.bz-ad', h('span.bz-ad-k', 'Manufacturer ' + x.company + (x.vendor ? ' · ' + x.vendor : '')), bzHex(x.hex)));
    for (const x of a.other || []) rows.push(h('div.bz-ad', h('span.bz-ad-k', 'AD type ' + x.type), bzHex(x.hex)));
    const facts = [a.len + ' bytes', a.ago !== undefined ? 'heard ' + (a.ago < 5 ? 'just now' : wsAgo(a.ago) + ' ago') : '',
      a.flags ? 'flags 0x' + Number(a.flags.v).toString(16).toUpperCase().padStart(2, '0') + (a.flags.words && a.flags.words.length ? ' (' + a.flags.words.join(', ') + ')' : '') : ''].filter(Boolean).join(' · ');
    return h('div.bz-raw', h('div.bz-raw-h', h('b', title), h('span.dim.small', facts)), bzHex(a.hex), rows.length ? h('div.bz-ads', rows) : null);
  }
  function bzReadings(r) {
    if (!r) return null;
    const meta = [r.source_words, r.model, r.packet_id !== undefined ? 'packet ' + r.packet_id : '', r.fw ? 'firmware ' + r.fw : '', r.device_type ? 'device type ' + r.device_type : '',
      r.counter !== undefined ? 'counter ' + r.counter : '', r.text ? '“' + r.text + '”' : ''].filter(Boolean);
    const kids = [];
    if (r.state === 'encrypted') {
      kids.push(h('div.bz-enc', icon('lock'), h('div', h('b', 'Encrypted (' + r.encryption + ') – no key on this gateway'),
        h('div.dim.small', 'Nothing of it is decoded. If it is yours, add it in BLE sensors with its key (the BTHome key or the Xiaomi bindkey); other people\'s encrypted data stays encrypted.'))));
    } else if (r.state === 'key_failed') {
      kids.push(h('div.bz-enc.warn', icon('alert'), h('div', h('b', 'Encrypted (' + r.encryption + ') – the key set here does not fit'),
        h('div.dim.small', 'Check its key in BLE sensors. Nothing of it is decoded.'))));
    } else if (r.state === 'unreadable') {
      kids.push(h('div.bz-enc', icon('lock'), h('div', h('b', 'Encrypted (' + (r.encryption || 'a scheme without a key to set') + ') – not readable'))));
    }
    if (r.state === 'decrypted') kids.push(h('div.bz-dec', icon('unlock'), 'Decrypted with the key set for it in BLE sensors on this gateway'));
    if ((r.values || []).length) kids.push(bzValTiles(r.values));
    if ((r.binary || []).length) kids.push(h('div.bz-tiles', r.binary.map((b) => bzTile(b.on ? 'check' : 'x', b.label, b.on ? 'On' : 'Off', '', b.on ? 'on' : ''))));
    if ((r.events || []).length) kids.push(h('div.bz-evs', r.events.map((e) => h('span.chip', icon(e.k === 'dimmer' ? 'refresh' : 'bolt'),
      (e.k === 'button' ? 'Button ' + e.n : e.k === 'dimmer' ? 'Dimmer' : 'Command') + ': ' + (BZ_PRESS[e.v] || e.v) + (e.k === 'dimmer' && e.steps ? ' (' + e.steps + ' steps)' : '')))));
    if (r.state === 'plain' || r.state === 'decrypted') if (!(r.values || []).length && !(r.binary || []).length && !(r.events || []).length) kids.push(h('div.dim.small', 'No readings in its last frame.'));
    kids.push(h('div.bz-meta', meta.join(' · ')));
    return bzSec('thermo', 'Readings', ...kids);
  }
  function bzBeacon(b) {
    if (!b) return null;
    let body;
    if (b.type === 'ibeacon') body = kv([['UUID', h('span.mono', b.uuid)], ['Major', String(b.major)], ['Minor', String(b.minor)], ['Measured power', dbm(b.power) + ' at 1 m']]);
    else if (b.type === 'eddystone_uid') body = kv([['Namespace', h('span.mono', b.namespace)], ['Instance', h('span.mono', b.instance)], ['TX power', dbm(b.tx0) + ' at 0 m']]);
    else if (b.type === 'eddystone_url') body = kv([['URL', h('span.mono', b.url)], ['TX power', dbm(b.tx0) + ' at 0 m']]);
    else if (b.type === 'eddystone_tlm') body = bzValTiles(b.values);
    else if (b.type === 'eddystone_eid') body = kv([['Ephemeral id', h('span.mono', b.eid)], ['TX power', dbm(b.tx0) + ' at 0 m']]);
    else if (b.type === 'eddystone_etlm') body = h('div.bz-enc', icon('lock'), h('div', h('b', 'Encrypted telemetry – not readable')));
    return bzSec('radio', 'Beacon · ' + (b.words || b.type), body);
  }
  function bzDetail(ctx, d) {
    openSheet((p, close) => {
      p.classList.add('bz-wide');
      const sw = h('input.toggle', { type: 'checkbox', checked: !!d.trusted, 'aria-label': 'Trusted' });
      const swHelp = h('div.help', d.trusted ? 'Trusted: never a tracker alert for it, tagged "Trusted" in the lists.' : 'Trust a tracker of your own (or one of your household\'s): no tracker alert for it, tagged "Trusted".');
      const tags = h('span.own-tags');
      const drawTags = (x) => { clear(tags); add(tags, bzTags(x).map((t) => ownTag(t[0], t[1], t[2]))); };
      sw.addEventListener('change', async () => {
        const want = sw.checked;
        sw.disabled = true;
        try {
          await api('/m/blesniff/x/trust', { mac: d.mac, trusted: want });
          d.trusted = want;
          drawTags(d);
          patch(swHelp, want ? 'Trusted: never a tracker alert for it, tagged "Trusted" in the lists.' : 'No longer trusted.');
          toast((want ? 'Trusted: ' : 'No longer trusted: ') + (d.name || d.mac), 'ok');
        } catch (e) { fail(e); sw.checked = !want; } finally { sw.disabled = false; }
      });
      drawTags(d);
      const body = h('div.bz-sh-body', h('div.bz-loading.dim', 'Reading what it sends\u2026'));
      add(p, [h('div.bz-sh-head', h('span.bz-ic' + (d.separated ? '.crit' : bzIsTracker(d) && !bzMine(d) ? '.warn' : bzYours(d) ? '.ok' : ''), icon(bzIsTracker(d) ? 'tag' : bzYours(d) ? 'home' : 'bluetooth')),
        h('div', { style: 'min-width:0;flex:1' }, h('h2', { style: 'margin:0' }, d.name || (d.zigmon && d.zigmon.name) || d.kind_words || bzName(d)),
          h('div.bz-sh-sub', h('span.' + bzKindCls(d).replace(' ', '.'), bzKindText(d)), tags))),
        d.separated ? banner('crit', 'alert', h('b', 'Separated from its owner. '), 'An AirTag away from its iPhone says so in its advertisement. Near you for ' + dur(bzNear(d)) + (bzIsTracker(d) && !bzMine(d) ? ': if you do not know it, look in your bag, your coat and your car.' : '.')) : null,
        body,
        h('label.field.switch.bz-trust', sw, h('span', 'Trusted'), swHelp),
        h('div.actions', h('button', { type: 'button', onclick: () => { close(); bzTick(ctx); } }, 'Close'))]);
      const fill = (x, dec, why) => {
        clear(body);
        const near = bzNear(x), tm = ((ctx.d || {}).settings || {}).tracker_minutes || 20;
        const id = (dec && dec.ident) || {}, adv = (dec && dec.adv) || {};
        const svc = (x.services || []).map((u) => { const w = bzUuid(u), k = '0x' + String(u).replace(/^0x/i, '').toUpperCase(); return w === k ? k : w + ' (' + k + ')'; }).join(', ');
        const s128 = ((dec && (dec.data_adv || dec.adv) || {}).services128 || []).concat(adv.services128 || []).filter((v, i, a) => a.indexOf(v) === i);
        add(body, [
          why ? h('div.help', icon('info'), ' ', why) : null,
          bzReadings(dec && dec.readings),
          bzBeacon(dec && dec.beacon),
          bzSec('bluetooth', 'Identity', kv([['Address', h('span.mono', x.mac)], ['Address kind', BZ_ADDR[x.addr] || x.addr],
            ['Name', x.name || 'none sent' + (bzOn(ctx) && !((ctx.d || {}).settings || {}).active ? ' (an active scan in Settings asks for it)' : '')],
            ['Yours', bzYoursText(x)], ['Vendor', bzVendor(x) || id.maker || 'not sent'], ['Kind', bzKindText(x) + (id.what && id.what !== x.kind_words ? ' · ' + id.what : '')],
            ['Category', id.category && id.category !== 'unknown' ? cap(id.category) : ''], ['Appearance', id.appearance || (adv.appearance && adv.appearance.words) || ''],
            ['Apple messages', (dec && dec.apple || []).join(', ')], ['Services', svc], ['128-bit services', s128.length ? h('span.mono.small', s128.join(', ')) : '']])),
          bzSec('wave', 'Signal', h('div.bz-tiles',
            bzTile('radio', 'Signal now', fmtNum(x.rssi_last !== undefined ? x.rssi_last : x.rssi, 0), 'dBm', '', 'average ' + fmtNum(x.rssi, 0) + ' dBm'),
            bzTile('target', 'Strongest', fmtNum(x.rssi_max, 0), 'dBm', '', 'weakest ' + fmtNum(x.rssi_min, 0) + ' dBm'),
            bzTile('history', 'Adverts', fmtNum(x.rate, 1), '/s', '', x.adverts + ' heard'),
            x.tx !== undefined && x.tx !== null ? bzTile('bolt', 'TX power', fmtNum(x.tx, 0), 'dBm', '', 'sent by the device') : null,
            bzTile('clock', 'First heard', wsAgo(x.first), x.first >= 5 ? 'ago' : '', '', 'last ' + (x.last < 5 ? 'just now' : wsAgo(x.last) + ' ago')),
            bzIsTracker(x) ? bzTile('tag', 'Near for', dur(near), '', !bzMine(x) && near >= tm * 60 ? 'crit' : '', 'a tracker alert after ' + tm + ' min') : null),
            h('div.bz-meta', [x.discoverable ? 'discoverable (it says so in its flags)' : 'not discoverable', BZ_ADDR[x.addr] || ''].filter(Boolean).join(' · '))),
          dec ? bzSec('terminal', 'Raw advertisements', bzAdvSec('Last advertisement', dec.adv), bzAdvSec('Last advertisement with data', dec.data_adv)) : null]);
      };
      fill(d, null, '');
      api('/m/blesniff/x/device', { mac: d.mac }).then((r) => {
        if (!p.isConnected) return;
        const x = r && r.device ? Object.assign({}, d, r.device) : d;
        fill(x, x.decoded || null, x.decoded ? '' : 'Its advertisements could not be decoded here.');
        drawTags(x);
      }).catch(() => { if (p.isConnected) fill(d, null, 'Not heard any more (or this firmware has no device sheet): what the list had.'); });
    });
  }
  function bzTrackersView(ctx) {
    const state = bzState(ctx);
    const grid = h('div.bz-trackers');
    const head = h('div.help');
    const cards = new Map();
    const card = (d) => {
      const bar = h('i'), barT = h('span.bz-fol-t'), sig = h('span.bz-sig'), sub = h('div.bz-tr-s'), name = h('div.bz-tr-t'), pill = h('span'), mark = h('span');
      const trust = h('button.small.ghost', { type: 'button' });
      const el = h('div.card.bz-tracker', h('div.bz-tr-top', h('span.bz-ic', icon('tag')), h('div', { style: 'min-width:0;flex:1' }, name, sub), sig),
        h('div.bz-tr-mid', pill, mark),
        h('div.bz-fol', h('div.bz-fol-h', h('span', 'Following?'), barT), h('div.bz-fol-bar', bar)),
        h('div.bz-tr-foot', trust));
      el.addEventListener('click', (e) => { if (!e.target.closest('button')) bzDetail(ctx, el._d); });
      trust.addEventListener('click', () => withBusy(trust, async () => {
        const d = el._d;
        await api('/m/blesniff/x/trust', { mac: d.mac, trusted: !d.trusted });
        toast((d.trusted ? 'No longer trusted: ' : 'Trusted: ') + (d.name || d.mac), 'ok');
        bzTick(ctx);
      }));
      return { el, upd: (d) => {
        el._d = d;
        const tm = ((ctx.d || {}).settings || {}).tracker_minutes || 20, near = bzNear(d), pct = Math.min(100, Math.round(100 * near / 60 / tm));
        const mine = bzMine(d), following = !mine && (near >= tm * 60);
        patch(name, d.name || d.kind_words || 'Tracker');
        patch(sub, [d.mac, BZ_ADDR[d.addr] || '', bzVendor(d)].filter(Boolean).join(' · '));
        clear(sig);
        add(sig, [bars(d.rssi), h('b', dbm(d.rssi))]);
        pill.className = bzKindCls(d);
        patch(pill, bzKindText(d));
        const tk = JSON.stringify(bzTags(d));
        if (mark.dataset.k !== tk) { mark.dataset.k = tk; clear(mark); mark.className = 'own-tags'; add(mark, bzTags(d).length ? bzTags(d).map((x) => ownTag(x[0], x[1], x[2])) : badge('not yours', 'plain')); }
        bar.style.width = (mine ? 0 : pct) + '%';
        el.dataset.tone = following ? 'crit' : d.separated && !mine ? 'crit' : !mine && pct >= 50 ? 'warn' : mine ? 'ok' : '';
        patch(barT, mine ? 'no alert for it' : 'near for ' + Math.round(near / 60) + ' of ' + tm + ' min' + (following ? ' · following' : ''));
        clear(trust);
        add(trust, [icon(d.trusted ? 'x' : 'shield'), d.trusted ? 'Do not trust' : 'Trust']);
        trust.hidden = bzYours(d);
      } };
    };
    const el = h('div', state.el, h('div.card.ws-card', h('h2', icon('tag'), 'Trackers near the gateway'), head, grid));
    return { el, update: (d) => {
      state.update();
      if (isBusy(grid)) return;
      const tm = ((ctx.d || {}).settings || {}).tracker_minutes || 20;
      patch(head, 'AirTags and other Find My accessories, Samsung SmartTags, Tile and Chipolo. One that is not yours and stays near for ' + tm +
        ' minutes (no gap longer than ' + (((ctx.d || {}).settings || {}).tracker_gap || 10) + ' min) raises a critical alert; an AirTag separated from its owner counts at once. Trust your own.');
      const list = bzWhy(ctx) ? [] : (d.items || []).filter(bzIsTracker).sort((a, b) => (!!b.separated - !!a.separated) || (!bzMine(a) ? -1 : 0) - (!bzMine(b) ? -1 : 0) || (bzNear(b) - bzNear(a)) || (b.rssi - a.rssi));
      const keep = new Set();
      let at = grid.firstChild;
      for (const x of list) {
        keep.add(x.mac);
        let c = cards.get(x.mac);
        if (!c) { c = card(x); cards.set(x.mac, c); }
        c.upd(x);
        if (c.el !== at) grid.insertBefore(c.el, at); else at = at.nextSibling;
        at = c.el.nextSibling;
      }
      for (const [k, c] of cards) if (!keep.has(k)) { c.el.remove(); cards.delete(k); }
      let empty = grid.querySelector('.empty');
      if (!list.length) {
        if (!empty) { empty = h('div.empty', icon('tag'), h('span')); grid.appendChild(empty); }
        patch(empty.lastChild, bzEmpty(ctx, null) || 'No tracker heard. AirTags, SmartTags, Tile and Chipolo trackers near the gateway show up here.');
      } else if (empty) empty.remove();
    } };
  }
  function bzActivityView(ctx) {
    const state = bzState(ctx);
    const tiles = { rate: rsTile('Adverts/s now'), now: rsTile('Devices now'), trk: rsTile('Trackers'), rnd: rsTile('Randomised') };
    const devC = h('div.rs-chart-wrap'), rateC = h('div.rs-chart-wrap');
    const kinds = h('div.bz-kinds');
    const duty = h('span.rs-meter', h('i')), dutyT = h('b'), mode = h('b'), efr = h('span'), win = h('b');
    const scan = h('div.bz-scan',
      h('div.bz-scan-row', h('span.dim', 'Scan duty'), h('div.bz-duty', duty, dutyT)),
      h('div.bz-scan-row', h('span.dim', 'Window / period'), win),
      h('div.bz-scan-row', h('span.dim', 'Scanning'), mode),
      h('div.bz-scan-row', h('span.dim', 'EFR32 radio'), efr));
    let sig = '';
    const el = h('div.ws-stack', state.el,
      h('div.card.ws-card', h('h2', icon('gauge'), 'Now'), h('div.rs-tiles', tiles.rate.el, tiles.now.el, tiles.trk.el, tiles.rnd.el)),
      h('div.grid.g2.bz-charts',
        h('div.card.ws-card', h('h2', icon('bluetooth'), 'Devices heard', h('span.right', rsLegend([['a', 'a minute, last 60 min']]))), devC),
        h('div.card.ws-card', h('h2', icon('wave'), 'Adverts per second', h('span.right', rsLegend([['e', 'a minute, last 60 min']]))), rateC)),
      h('div.grid.g2.bz-charts',
        h('div.card.ws-card', h('h2', icon('tag'), 'Kinds heard', h('span.right.small.dim', 'now')), kinds),
        h('div.card.ws-card', h('h2', icon('radio'), 'The scanner'), scan, h('div.help', { style: 'margin-top:12px' }, 'The scanner is shared with BLE sensors, presence and the Bluetooth proxy: the sniffer hears what it hears. With a ZIGMon radio (EFR32) on the board, the adverts it hears come here too, Bluetooth long range included.'))));
    return { el, update: (d, st) => {
      state.update();
      const run = !bzWhy(ctx);
      tiles.rate.set(run ? fmtNum(st.adverts_s || 0, 1) : '-', run && st.adverts_total !== undefined ? Number(st.adverts_total).toLocaleString() + ' since ' + (st.since ? dur(st.since) + ' ago' : 'the start') : '');
      tiles.now.set(run ? String(st.now || 0) : '-', run && st.devices !== undefined ? st.devices + ' in the table' + (st.capacity ? ' of ' + st.capacity : '') : '');
      tiles.trk.set(run ? String(st.trackers || 0) : '-', 'AirTag, SmartTag, Tile, Chipolo', run && st.trackers ? 'warn' : '');
      tiles.rnd.set(run ? String(st.randomised || 0) : '-', run && st.now ? Math.round(100 * (st.randomised || 0) / Math.max(1, st.devices || st.now)) + ' % of the table' : 'changing addresses');
      const sc = st.scan || {};
      const pct = sc.duty_pct !== undefined ? sc.duty_pct : sc.period ? Math.round(100 * sc.window / sc.period) : 0;
      duty.className = 'rs-meter ' + (pct >= 80 ? 'ok' : pct >= 30 ? 'warn' : 'crit');
      duty.firstChild.style.width = Math.max(0, Math.min(100, pct)) + '%';
      patch(dutyT, run ? pct + ' %' : '-');
      patch(win, sc.window ? sc.window + ' s / ' + sc.period + ' s' : '-');
      patch(mode, !run ? '-' : sc.active ? 'Active (asks for names)' : 'Passive (listens only)');
      efr.className = 'badge ' + (sc.efr ? 'ok' : 'plain');
      patch(efr, sc.efr ? 'Feeds the scanner' : 'Not feeding');
      // the charts: drawn again only when the history changed (or the box's width)
      const H = run ? (st.history || []).slice().sort((a, b) => b.t - a.t) : [];
      const now = Date.now() / 1000;
      const k = JSON.stringify(H) + devC.clientWidth;
      if (k !== sig && el.isConnected) {
        sig = k;
        const xs = H.map((p) => now - p.t * 60);
        clear(devC);
        add(devC, rsChart(xs, [{ vals: H.map((p) => p.devices), cls: 'a', area: true }], { w: devC.clientWidth, min: 0, h: 170, empty: run ? 'The first minute comes soon.' : 'Not listening.' }));
        clear(rateC);
        add(rateC, rsChart(xs, [{ vals: H.map((p) => p.rate), cls: 'e', area: true }], { w: rateC.clientWidth, min: 0, h: 170, empty: run ? 'The first minute comes soon.' : 'Not listening.' }));
      } else if (!el.isConnected) sig = '';
      // the kinds as bars, the trackers amber
      const ks = run ? (st.kinds || []).filter((x) => x.n > 0).slice().sort((a, b) => b.n - a.n || String(a.words || a.kind).localeCompare(String(b.words || b.kind))) : [];
      const kk = JSON.stringify(ks);
      if (kinds.dataset.k !== kk) {
        kinds.dataset.k = kk;
        clear(kinds);
        const max = Math.max(1, ...ks.map((x) => x.n));
        if (!ks.length) add(kinds, h('div.empty', icon('bluetooth'), run ? 'Nothing heard yet.' : 'Not listening.'));
        for (const x of ks) {
          const trk = BZ_TRACKERS.indexOf(x.kind) >= 0;
          add(kinds, h('div.bz-kind' + (trk ? '.trk' : ''), { title: x.n + ' ' + (x.words || x.kind) },
            h('span.bz-kind-l', x.words || x.kind), h('span.bz-kind-b', h('i', { style: 'width:' + Math.max(2, Math.round(100 * x.n / max)) + '%' })), h('b', String(x.n))));
        }
      }
    } };
  }
  function bzSecurityView(ctx) {
    const state = bzState(ctx);
    const sum = h('div.ws-kinds');
    const list = h('div.list.ws-alerts');
    const items = new Map();
    const learn = h('div.help');
    const clr = h('button.small.ghost', { type: 'button', title: 'Forget these alerts and their counts on this gateway (ZIGMon keeps its own)',
      onclick: (e) => withBusy(e.currentTarget, async () => {
        if (!items.size && !list.querySelector('.ws-alert')) { toast('No alerts to clear', 'ok'); return; }
        if (!await confirmSheet('Clear the alerts?', 'The alerts listed here and the counts above are forgotten on this gateway. What it hears stays, and a new tracker or attack raises a new alert.', 'Clear', 'danger')) return;
        const r = await api('/m/blesniff/x/clear_alerts', {});
        for (const [, x] of items) x.el.remove();
        items.clear();
        toast((r && r.cleared !== undefined ? r.cleared : 'The') + ' alert(s) cleared', 'ok');
        ctx.ws.data.security = {};
        bzTick(ctx);
      }) }, icon('trash'), 'Clear');
    const el = h('div.ws-stack', state.el, h('div.card.ws-card', h('h2', icon('shield'), 'Security monitor'), learn, sum),
      h('div.card.ws-card', h('h2', icon('alert'), 'Alerts', h('span.right.ws-alert-tools', h('span.dim.small', 'newest first'), clr)), list));
    return { el, update: (d, st) => {
      state.update();
      if (isBusy(el)) return;
      const s = (ctx.d || {}).settings || {};
      clear(sum);
      const pk = d.total_by_kind || {};
      for (const k of Object.keys(BZ_KIND)) {
        if (k === 'new_device' && !s.new_alerts && !pk[k]) continue;   // off and never happened: not shown
        add(sum, h('div.ws-kind' + (pk[k] ? (BZ_CRIT[k] ? '.hit.crit' : '.hit') : ''), h('b', String(pk[k] || 0)), h('span', BZ_KIND[k])));
      }
      patch(learn, (st.learn_left ? 'Learning what is around for ' + dur(st.learn_left) + ' more: until then a new device is not "new". ' : '') +
        'Trackers that stay near (' + (s.tracker_minutes || 20) + ' min), Bluetooth popup spam (a Flipper\'s "BLE spam": ' + (s.spam_threshold || 20) + ' addresses in 10 s), advertising floods and a device using the name of one of yours. ' +
        (s.alerts_zigmon === false ? 'Not sent to ZIGMon (off in Settings).' : 'Warnings and critical alerts go to ZIGMon as security events.'));
      const rows = bzWhy(ctx) && !(d.items || []).length ? [] : d.items || [];
      if (!rows.length && !items.size) { if (!list.firstChild) list.appendChild(h('div.empty', icon('shield'), 'No alerts. Trackers following you, popup spam, advertising floods and impersonation of your devices show up here.')); return; }
      if (list.firstChild && list.firstChild.classList && list.firstChild.classList.contains('empty')) clear(list);
      const keep = new Set();
      let at = list.firstChild;
      for (const a of rows) {
        keep.add(a.seq);
        let e = items.get(a.seq);
        if (!e) {
          const when = h('span.dim.small');
          e = { el: h('div.item.ws-alert.' + a.level, h('span.badge.' + (a.level === 'info' ? 'plain' : a.level), BZ_KIND[a.kind] || a.kind),
            h('div', { style: 'min-width:0;flex:1' }, h('div.t', a.text), h('div.s', [a.mac ? 'From ' + a.mac : '', a.name ? '"' + a.name + '"' : '', a.kind === 'ble_spam' || a.kind === 'adv_flood' ? a.count + ' addresses' : ''].filter(Boolean).join(' · '))), when), when };
          items.set(a.seq, e);
        }
        patch(e.when, a.at ? fmtTime(a.at, true) : wsAgo(a.ago || 0) + ' ago');
        if (e.el !== at) list.insertBefore(e.el, at); else at = at.nextSibling;
        at = e.el.nextSibling;
      }
      for (const [k, e] of items) if (!keep.has(k)) { e.el.remove(); items.delete(k); }
    } };
  }
  function bzCsv(items) {
    const q = (v) => { const s = v === undefined || v === null ? '' : String(v); return /[",\n\r]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s; };
    const head = ['mac', 'address', 'name', 'vendor', 'company', 'kind', 'kind_words', 'tracker', 'separated', 'rssi', 'rssi_min', 'rssi_max', 'adverts_s', 'adverts',
      'services', 'tx_power', 'discoverable', 'first_s_ago', 'last_s_ago', 'trusted', 'zigmon'];
    const rows = items.map((d) => [d.mac, d.addr, d.name, bzVendor(d), d.company !== undefined && d.company !== null && d.company !== 0xFFFF ? '0x' + Number(d.company).toString(16).toUpperCase().padStart(4, '0') : '',
      d.kind, d.kind_words, bzIsTracker(d) ? 1 : 0, d.separated ? 1 : 0, d.rssi, d.rssi_min, d.rssi_max, d.rate, d.adverts, (d.services || []).join(' '), d.tx,
      d.discoverable ? 1 : 0, d.first, d.last, d.trusted ? 1 : 0, d.zigmon ? d.zigmon.name || '' : '']);
    return [head].concat(rows).map((r) => r.map(q).join(',')).join('\r\n') + '\r\n';
  }
  function bzExportView(ctx) {
    const state = bzState(ctx);
    const info = h('div.stats.bz-exp-stats');
    const parts = {};
    for (const [k, label] of [['on', 'Capture'], ['records', 'Adverts kept'], ['bytes', 'File size'], ['cap', 'Ring buffer']]) {
      parts[k] = h('b');
      parts[k + 'El'] = h('div.stat', h('span', label), parts[k]);
      info.appendChild(parts[k + 'El']);
    }
    const dl = h('button.primary', { type: 'button' }, icon('download'), 'Download pcap');
    dl.addEventListener('click', () => withBusy(dl, () => download({ what: 'blepcap' }, true, 'Download the Bluetooth capture',
      'It lists the Bluetooth devices around you (their addresses, names and what they advertise). Keep it private.')));
    const csvN = h('b');
    const csv = h('button.primary', { type: 'button' }, icon('download'), 'Download CSV');
    csv.addEventListener('click', () => withBusy(csv, async () => {
      const d = await api('/m/blesniff/x/devices');
      const items = d.items || [];
      const n = new Date(), stamp = n.getFullYear() + z2(n.getMonth() + 1) + z2(n.getDate()) + '-' + z2(n.getHours()) + z2(n.getMinutes());
      const a = h('a', { href: URL.createObjectURL(new Blob([bzCsv(items)], { type: 'text/csv' })), download: 'bluetooth-devices-' + stamp + '.csv', style: 'display:none' });
      document.body.appendChild(a);
      a.click();
      setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 2000);
      toast('Downloading ' + items.length + ' device' + (items.length === 1 ? '' : 's') + ' as CSV', 'ok');
    }));
    const clr = h('button', { type: 'button', onclick: (e) => withBusy(e.currentTarget, async () => {
      if (!await confirmSheet('Clear what the sniffer knows?', 'The devices, the last hour\'s history and the captured adverts are forgotten; it starts afresh. The alerts stay (Security: Clear).', 'Clear', 'danger')) return;
      await api('/m/blesniff/x/clear', {});
      toast('Cleared', 'ok');
      bzTick(ctx);
    }) }, icon('trash'), 'Clear all');
    const off = h('div');
    const el = h('div.ws-stack', state.el, h('div.grid.g2.bz-export',
      h('div.card.ws-card', h('h2', icon('download'), 'Capture (pcap)'),
        h('div.help', 'A pcap file for Wireshark (link type 251, Bluetooth LE link layer): the advertisements as heard - addresses, names, manufacturer and service data. Advertising only: no connection is ever followed. A ring in PSRAM: the oldest go first. The admin password is asked again; the link works once.'),
        off, info, h('div.card-foot.between', clr, dl)),
      h('div.card.ws-card', h('h2', icon('box'), 'Device table (CSV)'),
        h('div.help', 'The Devices tab as a spreadsheet: address, name, vendor, kind, signal, adverts, services, first and last heard, trusted. Made here in the browser from what the gateway lists now.'),
        h('div.stats.bz-exp-stats', h('div.stat', h('span', 'Devices'), csvN), h('div.stat', h('span', 'Columns'), h('b', '21'))), h('div.card-foot', csv))));
    return { el, update: (d, st) => {
      state.update();
      const s = (ctx.d || {}).settings || {};
      const p = st.pcap || {};
      const has = st.pcap !== undefined, setting = has && p.setting !== undefined ? p.setting : !!s.pcap;
      const psram = has && p.psram !== undefined ? p.psram : !(st.capacity && st.capacity <= 48);
      const on = has ? !!p.on : setting && psram && st.running !== false;
      patch(parts.on, on ? 'On' : 'Off');
      parts.on.className = on ? 'bz-on' : '';
      patch(parts.records, String(p.records || 0));
      patch(parts.bytes, bytes(p.bytes || 0));
      parts.recordsEl.hidden = parts.bytesEl.hidden = !has;
      patch(parts.cap, p.capacity ? bytes(p.capacity) : psram ? '64 KB in PSRAM' : 'none (no PSRAM)');
      dl.disabled = !on || (has && !p.records);
      patch(csvN, st.devices !== undefined && !bzWhy(ctx) ? String(st.devices) : '-');
      csv.disabled = !!bzWhy(ctx) || !st.devices;
      const why = !psram ? 'This board has no PSRAM: no room for a capture.' : !setting ? 'Off in Settings ("Keep adverts for the pcap download").' : !bzOn(ctx) ? 'The sniffer is off.' : '';
      if (off.dataset.k !== why) { off.dataset.k = why; clear(off); if (why) add(off, banner('info', 'info', why)); }
    } };
  }
  function bzSettingsView(ctx) {
    const sc = ctx.d.schema || {}, vals = ctx.d.settings || {};
    const fields = (sc.settings || []).filter((f) => f.key !== 'enabled' && f.type !== 'objects' && f.web !== false);
    const form = h('form');
    const used = new Set();
    for (const [title, ic, keys] of BZ_SETTINGS) {
      const fs = keys.map((k) => fields.find((f) => f.key === k)).filter(Boolean);
      if (!fs.length) continue;
      fs.forEach((f) => used.add(f.key));
      const fg = h('div.form-grid');
      for (const f of fs.filter((x) => x.type !== 'bool').concat(fs.filter((x) => x.type === 'bool'))) fg.appendChild(fieldEl(f, vals[f.key], 'edit'));
      add(form, [h('div.sub-h.bz-sub-h', icon(ic), title), fg]);
    }
    const rest = fields.filter((f) => !used.has(f.key));
    if (rest.length) {
      const fg = h('div.form-grid');
      for (const f of rest) fg.appendChild(fieldEl(f, vals[f.key], 'edit'));
      add(form, [h('div.sub-h.bz-sub-h', icon('cog'), 'More'), fg]);
    }
    const save = h('button.primary', { type: 'submit' }, 'Save settings');
    add(form, h('div.card-foot', { style: 'padding-top:4px' }, save));
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      withBusy(save, async () => {
        await api('/m/blesniff/settings', readForm(form, fields, 'edit'));
        ctx.d = await api('/m/blesniff');
        toast('Saved', 'ok');
        bzTick(ctx);
      });
    });
    const zm = bzZigmonCard(ctx);
    return { el: h('div', zm.el, h('div.card.ws-card.bz-settings', h('h2', icon('cog'), 'Settings'),
      h('div.help', { style: 'margin:0 0 6px' }, 'An active scan asks every device for its scan response (its name) and costs their batteries a little: passive is the default. Alerts never fire for a trusted tracker or a device ZIGMon knows.'), form)),
    update: (d, st) => zm.update(st.zigmon) };
  }
  // (PROTOCOL.md 23.8) "Your devices from ZIGMon": what ZIGMon told this gateway it has (by kind), when, how many are
  // heard here now; "Refresh now" asks ZIGMon to send the list again (the gateway's event known_wanted)
  function bzZigmonCard(ctx) {
    const title = h('b'), sub = h('div.dim.small.bz-zm-sub'), kinds = h('div.bz-zm-kinds'), heard = h('div.bz-zm-heard');
    const ask = h('button.small.ghost', { type: 'button', title: 'ZIGMon sends the list by itself after every change; this asks it to send it now' }, icon('refresh'), 'Refresh now');
    ask.addEventListener('click', () => withBusy(ask, async () => {
      await api('/m/blesniff/x/known_refresh', {});
      toast('ZIGMon asked: it sends your devices within a minute', 'ok');
      setTimeout(() => bzTick(ctx), 15000);
    }));
    const el = h('div.card.ws-card.bz-zm', h('div.bz-zm-top', h('span.bz-zm-ic', icon('home')), h('div', { style: 'min-width:0;flex:1' }, title, sub), ask), kinds, heard);
    let k0 = '';
    return { el, update: (z) => {
      z = z || {};
      const key = JSON.stringify(z);
      if (key === k0) return;
      k0 = key;
      el.classList.toggle('none', !z.have);
      patch(title, z.have ? 'Your devices from ZIGMon' : 'Your devices from ZIGMon: not received yet');
      patch(sub, z.have ? (z.count || 0) + ' device' + (z.count === 1 ? '' : 's') + ', updated ' + (z.ago === undefined ? '-' : z.ago < 60 ? 'just now' : wsAgo(z.ago) + ' ago') +
        '. Tagged "Yours" in Devices and Trackers, never a tracker alert.'
        : 'ZIGMon sends the devices it already has (Zigbee, Shelly, Bluetooth sensors, the other gateways) by itself once this gateway is paired, and again after every change. Only addresses and names: nothing goes back.');
      clear(kinds);
      if (z.have) {
        add(kinds, [['gateways', 'Gateways', 'eth'], ['zigbee', 'Zigbee', 'mesh'], ['shelly', 'Shelly', 'wifi'], ['ble', 'BLE sensors', 'bluetooth']].map(([k, l, ic]) =>
          h('div.bz-zm-k' + (z[k] ? '' : '.zero'), icon(ic), h('b', String(z[k] || 0)), h('span', l))));
      }
      kinds.hidden = !z.have;
      clear(heard);
      if (z.have) add(heard, [h('span.chip.ok', icon('bluetooth'), (z.heard_now || 0) + ' of them heard over Bluetooth in the last minute'),
        h('span.chip', icon('home'), (z.yours_now || 0) + ' of the devices heard now are yours')]);
      heard.hidden = !z.have;
    } };
  }
  // (1.3.0) "Add from heard devices": the stations the sniffer heard (x/clients - on this gateway only, for the admin;
  // nothing new goes to ZIGMon) to pick a tracked device from. A locally administered address (the second hex digit
  // 2, 6, A or E) is a phone's or laptop's private, randomised one: it changes, so it is marked, sorted last and only
  // added after "Add anyway". Rows already in the list (saved or not) are marked and cannot be added twice.
  const WS_PICK_SORT = [['stable', 'Stable addresses first'], ['ago', 'Last seen'], ['rssi', 'Signal']];
  function wsRandomMac(c) { return !!c.random || /^.[26AE]/i.test(c.mac || ''); }
  function wsMacKey(m) { return String(m || '').toUpperCase().replace(/[^0-9A-F]/g, ''); }
  function wsPickName(c) {
    const n = c.vendor || c.ssid || (c.probes || [])[0] || '';
    return n.length > 32 ? n.slice(0, 32).trim() : n;
  }
  // its search: a word in the address, vendor, network or probes (all the words), or by field
  const WS_PICK_QS = (rows) => ({ rows,
    text: (c) => [c.mac, c.vendor, c.ssid, c.bssid].concat(c.probes || []).filter(Boolean).join(' '),
    fields: [
      { k: 'mac', label: 'Address', also: ['address'], ex: '00:00:5E:00:53', get: (c) => c.mac, suggest: false },
      { k: 'vendor', label: 'Vendor', ex: 'Brother, Sonos', get: (c) => c.vendor },
      { k: 'ssid', label: 'Network', also: ['network', 'net'], ex: 'Home Wi-Fi', get: (c) => c.ssid || (c.bssid ? '' : 'not associated') },
      { k: 'bssid', label: 'Access point', also: ['ap'], get: (c) => c.bssid, suggest: false },
      { k: 'probes', label: 'Searches for', also: ['searches', 'probe'], get: (c) => c.probes || [] },
      { k: 'ch', label: 'Channel', also: ['channel'], ex: '1, 6, 11', get: (c) => c.ch ? String(c.ch) : '' },
      { k: 'addr', label: 'Address kind', ex: 'stable, random', get: (c) => wsRandomMac(c) ? 'random' : 'stable' }] });
  function wsPickSheet(ctx, tracked, maxTracks, pick) {
    openSheet((p, close) => {
      const have = new Map();
      for (const t of tracked) if (t.mac) have.set(wsMacKey(t.mac), t.name || t.mac);
      const full = tracked.filter((t) => t.name || t.mac).length >= maxTracks;
      const q = h('input', { type: 'search', placeholder: 'Filter: address, vendor, network', 'aria-label': 'Filter heard devices', autocomplete: 'off', spellcheck: 'false' });
      const sort = h('select', { 'aria-label': 'Sort' }, WS_PICK_SORT.map(([k, l]) => h('option', { value: k }, l)));
      const hide = h('input.toggle', { type: 'checkbox', 'aria-label': 'Hide those already tracked' });
      const status = h('div.help.ws-pick-st', 'Loading...');
      const list = h('div.list.learn-list.ws-pick');
      const refresh = h('button', { type: 'button' }, icon('refresh'), 'Refresh');
      let items = [], probesShown = false, armed = '';
      const pqs = WS_PICK_QS(() => items);
      add(p, [h('h2', 'Add from heard devices'),
        h('p.lead', 'The stations this sniffer has heard. Pick a fixed device (a TV, a printer, a console); it fills a row below, and Save settings keeps it.'),
        h('div.help.ws-pick-why', icon('info'), ' Addresses whose second hex digit is 2, 6, A or E are locally administered: phones and laptops make up such a private address per network and change it, so they cannot be tracked. Shown on this gateway only - nothing here is sent to ZIGMon.'),
        full ? banner('warn', 'alert', maxTracks + ' tracked devices at most: remove one first.') : null,
        h('div.ws-bar.ws-pick-bar', h('label.ws-search', icon('search'), qsAttach(q, pqs)), sort),
        h('label.learn-filter', hide, h('span', 'Hide those already tracked')),
        status, list, h('div.actions', refresh, h('button.primary', { type: 'button', onclick: close }, 'Done'))]);
      const draw = () => {
        const m = qsCompile(q.value, pqs);
        const key = sort.value;
        let shown = items.filter((c) => !(hide.checked && have.has(wsMacKey(c.mac))));
        if (m) shown = shown.filter(m);
        const byAgo = (a, b) => (a.ago || 0) - (b.ago || 0), byRssi = (a, b) => (b.rssi || -200) - (a.rssi || -200);
        shown.sort(key === 'rssi' ? byRssi : key === 'ago' ? byAgo : (a, b) => (wsRandomMac(a) - wsRandomMac(b)) || byAgo(a, b));
        clear(list);
        const nRand = items.filter(wsRandomMac).length;
        status.textContent = !items.length ? '' : items.length + ' heard (' + (items.length - nRand) + ' with a stable address, ' + nRand + ' randomised)' + (shown.length < items.length ? ', ' + shown.length + ' shown' : '') + '.';
        if (!shown.length) { list.appendChild(h('div.item', h('span.dim', items.length ? 'Nothing matches.' : ctx.ws.st && ctx.ws.st.enabled === false ? 'The sniffer is off: switch the Wi-Fi mode to Sniffer (Wi-Fi page) and let it listen for a while.' : 'No stations heard yet. A device that only sends data frames is heard with "Data frame headers" on.'))); return; }
        for (const c of shown) list.appendChild(wsPickRow(c, have.get(wsMacKey(c.mac)), full, probesShown, armed === c.mac, () => { armed = c.mac; draw(); }, () => { close(); pick(wsPickName(c), c.mac); }));
      };
      const load = () => withBusy(refresh, async () => {
        const d = await api('/m/wifisniff/x/clients');
        items = d.items || [];
        probesShown = !!d.probes_shown;
        if (d.running === false && !items.length) status.textContent = 'The sniffer is not running.';
        draw();
      });
      q.addEventListener('input', draw);
      sort.addEventListener('change', draw);
      hide.addEventListener('change', draw);
      refresh.addEventListener('click', load);
      load();
    });
  }
  function wsPickRow(c, trackedAs, full, probesShown, armed, arm, go) {
    const rnd = wsRandomMac(c);
    const net = c.bssid ? 'On ' + (c.ssid ? '"' + c.ssid + '" (' + c.bssid + ')' : c.bssid) : 'Not associated';
    const seen = [c.rssi ? dbm(c.rssi) : 'signal -', c.ch ? 'ch ' + c.ch : '', (c.frames || 0) + ' frame' + (c.frames === 1 ? '' : 's'), 'seen ' + (c.ago < 5 ? 'now' : wsAgo(c.ago) + ' ago')].filter(Boolean).join(' · ');
    const probes = probesShown && c.probes && c.probes.length ? h('div.s', 'Searches for: ' + c.probes.join(', ')) : null;
    let right;
    if (trackedAs) right = badge('tracked: ' + trackedAs, 'ok');
    else if (full) right = null;
    else if (!rnd) right = h('button.small.primary', { type: 'button', onclick: go }, icon('plus'), 'Add');
    else if (!armed) right = h('button.small', { type: 'button', onclick: arm }, 'Add anyway...');
    else right = h('button.small.danger', { type: 'button', onclick: go }, icon('plus'), 'Add anyway');
    return h('div.item.ws-pick-row' + (rnd ? '.rot' : '') + (trackedAs ? '.dimmed' : ''), { 'data-mac': c.mac },
      h('div.ws-pick-main', h('div.t', h('span.mono', c.mac), ' ', rnd ? h('span.chip.warn', 'random — changes, can\'t be tracked') : c.vendor ? h('span.dim', c.vendor) : null),
        h('div.s', net), probes, h('div.s', seen),
        armed && !trackedAs ? h('div.s.warn-t', 'This address is made up by the device and changes (per network, often every day or two): the tracked device would soon be "away" for good.') : null),
      h('div.ws-pick-side', bars(c.rssi), right));
  }
  async function lrRefresh(ctx, force) {
    const d = await api('/m/lightremote').catch(() => null);
    if (!d || ctx.token !== S.pageToken) return;
    ctx.d = d;
    if (force || (!interacting(ctx) && $('#sheet').hidden)) ctx.view.draw(ctx);
  }

  async function modulePage(page, id, token) {
    const d = await api('/m/' + encodeURIComponent(id));
    const m = d.module, sc = d.schema || {}, col = sc.collection;
    const mod = S.modules.find((x) => x.id === id) || {};
    const ov = mod.overview || {};
    setTitle(id === 'led' ? 'LEDs' : m.name, badge('module v' + m.version, 'plain'));
    if (m.parent) {   // (1.5.0) a submodule: where it belongs
      const t = $('#title');
      t.textContent = '';
      add(t, [h('a.crumb', { href: '#/m/' + m.parent }, m.parent_name || m.parent), h('span.crumb-sep', icon('chevron')), h('span', m.name)]);
    }
    const ctx = { id, d, col, token, cards: h('div.grid.g3'), view: MODULE_VIEWS[id] || null };
    const on = m.enabled !== false;
    const own = !!(ctx.view && ctx.view.all);   // a module that keeps its switch with its settings (ir, rf433, lightremote)
    add(page, modBar(ctx));                      // the switch, the same bar on every module page
    if (id === 'led') {   // (1.6.4) silent mode and the Ethernet jack's LEDs: the board's, whether the module is on or off
      const sl = await api('/system/silent').catch(() => null);
      if (sl) {
        const rj = (sl.leds || {}).rj45 ? rj45Card(sl) : null;
        sl.onSaved = (r) => { Object.assign(sl, r); if (rj) rj._draw(); };
        add(page, [section('Every LED'), h('div.grid.g2', silentCard(sl), rj)]);
      }
    }
    if (childrenOf(id).length) add(page, subModules(id, on));   // (1.5.0) its submodules, each with its switch
    if (!on && id === 'audio') {   // (Pi, and every board) what the module does, and its switch, before it is on
      const go = h('button.primary', { onclick: () => withBusy(go, async () => { await api('/m/audio/enabled', { enabled: true }); toast('Audio is on', 'ok'); render(); }) }, icon('power'), 'Switch Audio on');
      add(page, h('div.card', h('h2', icon('speaker'), 'Audio'),
        h('p.lead', S.session && S.session.board === 'rpi-zero2w'
          ? 'Plays ZIGMon\'s sounds, sirens and spoken alerts on a Bluetooth speaker (paired here: Scan, Pair) and/or the Pirate Audio HAT\'s headphone output, records from a Bluetooth headset, and streams to ZIGMon for live listening.'
          : 'Plays ZIGMon\'s sounds and sirens on a speaker, records, and streams to ZIGMon for live listening.'),
        h('div.card-foot', go)));
    }
    if (!on && !own) {
      ctx.view = null;
    } else if (ctx.view && ctx.view.page) {
      ctx.view.page(page, ctx);
    } else if (col) {
      const addBtn = h('button.primary', { onclick: () => itemSheet(ctx, null, 'hand') }, icon('plus'), 'Add ' + (col.item || 'item'));
      const right = [addBtn];
      if (importsOf(col).length) right.unshift(h('button.hide-phone', { onclick: () => itemSheet(ctx, null, 'import0') }, icon('cloud'), 'Import'));
      add(page, section(col.title || 'Items', right));
      page.appendChild(ctx.cards);
      drawItems(ctx);
    } else if (ctx.view) {
      ctx.cards = h('div.grid.g2');
      page.appendChild(ctx.cards);
      if (ctx.view.all) {
        // (1.1.0) the pins other modules hold, for the wiring card; learning may already run
        ctx.pins = ((await api('/m/' + id + '/x/pins').catch(() => ({}))).pins) || [];
        if (d.settings.learning) ctx.learn = await api('/m/' + id + '/x/learn').catch(() => null);
        if (id === 'lightremote' && d.settings.detect && d.settings.detect !== 'off') ctx.learn = await api('/m/lightremote/x/detect').catch(() => null);
      }
      ctx.view.draw(ctx);
    } else {
      add(page, section('Entities'));
      page.appendChild(ctx.cards);
      drawEntities(ctx);
    }
    // (a module view draws some settings as controls of its own, or all of them; the form has the rest; the switch is the card above)
    const fields = (sc.settings || []).filter((f) => f.key !== 'enabled' && f.web !== false && !(ctx.view && (ctx.view.all || ctx.view.keys.includes(f.key))));
    if (fields.length && ctx.view && ctx.view.settings && (on || own)) {
      ctx.view.settings(page, ctx, fields);   // (radio modes) the EFR32 page: its settings grouped by mode
    } else if (fields.length) {
      add(page, section('Settings'));
      const form = h('form.card');
      const fg = h('div.form-grid');
      // (1.5.0) a submodule's: the values first, then its switches together (no gaps where a switch sat beside a field)
      const order = (d.parent || mod.parent) ? fields.filter((f) => f.type !== 'bool').concat(fields.filter((f) => f.type === 'bool')) : fields;
      for (const f of order) fg.appendChild(fieldEl(f, d.settings[f.key], 'edit'));
      form.appendChild(fg);
      const save = h('button.primary', { type: 'submit' }, 'Save settings');
      form.appendChild(h('div.card-foot', { style: 'padding-top:4px' }, save));
      form.addEventListener('submit', (e) => {
        e.preventDefault();
        withBusy(save, async () => { await api('/m/' + id + '/settings', readForm(form, fields, 'edit')); toast('Saved', 'ok'); ctx.refresh(true); });
      });
      page.appendChild(form);
    }
    // The state, every 2 s: drawn again unless the user is busy with a control.
    ctx.refresh = async (force) => {
      const st = await api('/state').catch(() => null);
      if (!st || token !== S.pageToken) return;
      for (const k in st.entities) if (k.startsWith(id + '.')) ctx.d.states[k] = st.entities[k];
      noteJobs(st.jobs || []);
      if (force || !interacting(ctx)) drawItemsOrEntities(ctx);
    };
    if (ctx.view && ctx.view.refresh) ctx.refresh = (force) => ctx.view.refresh(ctx, force);
    if (on || own) startPoll(() => { if (token === S.pageToken) ctx.refresh(); }, ctx.view && ctx.view.poll || 2000);
  }
  // (1.3.0) The module's switch: the same bar at the top of every module page. Most modules switch with
  // moduleToggle (/m/<id>/enabled: live, or by a restart). One that keeps its switch with its settings
  // (ownsSwitch: ir, rf433, lightremote) sets ctx.own = { set(on), why() } in its view: set(on) saves its
  // settings with "enabled", as its Save does; why() says what it needs before it can run (its pins), or null.
  // barSync(ctx) draws that again: the view calls it once drawn, and as its pins are typed. (A view with "all"
  // and "enabled": it draws every setting but switches by /m/<id>/enabled, as the Wi-Fi sniffer.)
  function modBar(ctx) {
    const d = ctx.d, m = d.module, col = ctx.col, own = !!(ctx.view && ctx.view.all && !ctx.view.enabled);
    const on = own ? !!(d.settings || {}).enabled : m.enabled !== false;   // (theirs: the "enabled" of their settings)
    const n = d.items && d.items.length;
    const pins = own && ctx.id !== 'localrules';
    const offText = 'Off: it does not run' + (pins ? ', no pin is touched' : '') + ' and ZIGMon sees no entities of it. Its settings below are kept' +
      (n ? ', and its ' + n + ' ' + ((col && col.item) || 'item') + (n === 1 ? '' : 's') + '.' : '.');
    const sub = h('div.ent-sub', on ? 'Switch it off to stop it completely: no task, no radio time, no memory, no entities' + (pins ? ', no pins' : '') + '.' : offText);
    let t;
    if (!own) t = moduleToggle(m);
    else {
      t = h('input.toggle', { type: 'checkbox', checked: on, title: m.name + ': ' + (on ? 'on' : 'off'), 'aria-label': m.name + ' on/off' });
      t.addEventListener('change', async () => {
        const want = t.checked;
        t.disabled = true;
        t.classList.add('busy');
        try {
          if (!ctx.own) throw new Error(m.name + ': the page is still loading');
          await ctx.own.set(want);
        } catch (e) { fail(e); t.checked = !want; t.disabled = false; } finally { t.classList.remove('busy'); barSync(ctx); }
      });
    }
    // (1.5.0) a submodule whose parent is off: it cannot be switched on, and the bar says why
    if (m.parent && !m.parent_on && !on) {
      t.disabled = true;
      t.title = 'Switch on ' + (m.parent_name || m.parent) + ' first';
      sub.textContent = '';
      add(sub, ['It runs on ', h('a', { href: '#/m/' + m.parent }, m.parent_name || m.parent), ', which is off: switch that on first. Its settings below are kept.']);
    } else if (m.parent && !m.parent_on) {
      sub.textContent = '';
      add(sub, ['Resting: ', h('a', { href: '#/m/' + m.parent }, m.parent_name || m.parent), ' is off, so it gets no radio time. Its state and settings are kept.']);
    } else if (m.clash && !on) {   // (1.5.4) another submodule that is on needs the receiver it would need
      t.disabled = true;
      t.title = 'Cannot run with ' + m.clash_name;
      sub.textContent = '';
      add(sub, ['Cannot run with ', h('a', { href: '#/m/' + m.clash }, m.clash_name), ': both need the ' + EC() + '\'s receiver nearly all the time. Switch that off first.']);
    } else if (m.clash && m.waits) {
      sub.textContent = '';
      add(sub, ['Waiting: ', h('a', { href: '#/m/' + m.clash }, m.clash_name), ' needs the ' + EC() + '\'s receiver nearly all the time, so this one gets none. Switch one of them off.']);
    }
    const bar = h('div.card.mod-switch' + (on ? '' : '.mod-off'),
      h('div.ent-icon.' + (on ? 'on' : 'none'), icon(m.icon || 'box')),
      h('div', { style: 'min-width:0' }, h('div.ent-name', on ? m.name + ' is on' : m.pending === 'on' ? m.name + ': switching on (restarting)' : m.name + ' is off'), sub),
      h('div.spacer'), t);
    ctx.bar = { el: bar, t, sub, offText, on };
    return bar;
  }
  // (1.5.0) A module's submodules: a card each - its icon, name, what it does, how it is, its switch, its page
  function subModules(id, parentOn) {
    const wrap = h('div');
    add(wrap, section('Submodules', h('span.small.dim', parentOn ? 'Each has its own switch and page' : 'Switch this module on to use them')));
    const grid = h('div.grid.g3.subs');
    for (const c of childrenOf(id)) {
      const on = c.enabled !== false, ov = c.overview || {};
      const t = moduleToggle(c, () => render());
      if (!parentOn && !on) { t.disabled = true; t.title = 'Switch this module on first'; }
      // (1.5.4) cannot run beside a submodule that is on: its switch rests, the card says with which
      const blocked = c.clash && !on, waits = c.clash && on && c.waits;
      if (blocked) { t.disabled = true; t.title = 'Cannot run with ' + c.clash_name; }
      const card = h('a.card.sub-card' + (on ? '' : '.off') + (blocked || waits ? '.clash' : ''), { href: '#/m/' + c.id },
        h('div.sub-top', h('div.ent-icon.' + (on ? 'on' : 'none'), icon(c.icon || 'box')), h('div.sub-name', c.name), h('div.spacer'), t),
        h('div.sub-text', blocked ? 'Cannot run with ' + c.clash_name + ': both need the receiver nearly all the time'
          : waits ? 'Waiting: ' + c.clash_name + ' has the receiver' : ov.text || (on ? 'On' : 'Off')),
        h('div.sub-foot', (blocked || waits) ? h('span.dot.warn') : ov.level && on ? h('span.dot.' + ov.level) : null,
          h('span', on ? (parentOn ? (waits ? 'Waiting' : 'Open') : 'Resting') : 'Off'), icon('chevron')));
      grid.appendChild(card);
    }
    wrap.appendChild(grid);
    return wrap;
  }
  // (ownsSwitch) off and not ready to run yet (no pins): the switch is disabled and the bar says why
  function barSync(ctx) {
    const b = ctx.bar;
    if (!b || !ctx.own || b.on || b.t.classList.contains('busy')) return;
    let why = null;
    try { why = ctx.own.why ? ctx.own.why() : null; } catch (e) { why = null; }
    b.t.disabled = !!why;
    b.el.classList.toggle('mod-blocked', !!why);
    patch(b.sub, why || b.offText);
  }
  // A slider being dragged, a field being typed in, a command just sent: no redraw now.
  // (1.3.0) the whole page counts, not only ctx.cards: the EFR32 card's typed REPLACE lives in ctx.efrTop,
  // a view's settings form beside its cards (isBusy, at the top of this file)
  function interacting(ctx) {
    if (Date.now() < (ctx.hold || 0) || ctx.dirty) return true;
    return isBusy($('#view')) || isBusy(ctx.cards);
  }

  function drawEntities(ctx) {
    clear(ctx.cards);
    if (!ctx.d.entities.length) ctx.cards.appendChild(h('div.empty', icon('box'), 'Nothing here yet.'));
    for (const e of ctx.d.entities) ctx.cards.appendChild(entityCard(ctx, e, null));
  }
  function drawItems(ctx) {
    const { d, col } = ctx;
    clear(ctx.cards);
    if (!d.items.length) {
      ctx.cards.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon(d.module.icon), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No ' + (col.item || 'item') + 's yet'),
        h('div', col.import ? 'Add one by hand, pick it from a BLE scan, or import your locks from your Yeelock account.'
          : importsOf(col).length ? 'Add one by hand, pick it from a BLE scan, or import your locks with their keys.' : 'Add the first one.'),
        h('div', { style: 'height:16px' }),
        h('div.row', { style: 'justify-content:center' }, h('button.primary', { onclick: () => itemSheet(ctx, null, 'hand') }, icon('plus'), 'Add ' + (col.item || 'item')),
          importsOf(col).length ? h('button', { onclick: () => itemSheet(ctx, null, 'import0') }, icon('cloud'), col.import ? 'Import from account' : 'Import') : null)));
      return;
    }
    for (const it of d.items) {
      if (it.enabled === false && col.switch) { ctx.cards.appendChild(offItemCard(ctx, it)); continue; }
      const e = d.entities.find((x) => x.id === it.entity) || { id: it.entity, name: it.name, type: 'unknown', actions: [], confirm: [] };
      ctx.cards.appendChild(entityCard(ctx, e, it));
    }
  }
  // (lock switch) An item's own on/off switch (the collection's `switch`): on its card, styled as every switch here.
  function itemSwitch(ctx, item) {
    const on = item.enabled !== false;
    const t = h('input.toggle.item-switch', { type: 'checkbox', checked: on, 'aria-label': item.name + ' on/off' });
    t.addEventListener('change', async () => {
      const want = t.checked;
      t.disabled = true;
      t.classList.add('busy');
      try {
        await api('/m/' + ctx.id + '/x/' + ctx.col.switch.call, { id: item.id, enabled: want });
        toast(item.name + (want ? ' is on' : ' is off: the gateway leaves it alone and ZIGMon does not see it'), 'ok');
        render();
      } catch (e) { fail(e); t.checked = !want; t.disabled = false; } finally { t.classList.remove('busy'); }
    });
    return h('label.item-sw', { title: item.name + ': ' + (on ? 'on' : 'off') + ' - ' + (ctx.col.switch.hint || '') }, t);
  }
  // (lock switch) A lock switched off: greyed, "Off", no actions - its switch, Edit and Delete only.
  function offItemCard(ctx, item) {
    return h('div.card.ent.item-off',
      h('div.ent-head', h('div.ent-icon.none', icon(ctx.d.module.icon || 'lock')),
        h('div', { style: 'min-width:0' }, h('div.ent-name', item.name), h('div.ent-sub', lockSub(item))),
        h('div.spacer'), badge('Off', 'plain')),
      h('div.help.item-off-note', 'Switched off: the gateway does not connect to it and ZIGMon does not see it. Its settings and keys are kept.'),
      h('div.ent-foot', itemSwitch(ctx, item), h('div.spacer'),
        h('button.small.ghost', { onclick: () => itemSheet(ctx, item, 'hand') }, icon('edit'), 'Edit'),
        h('button.small.ghost', { onclick: () => deleteItem(ctx, item) }, icon('trash'), 'Delete')));
  }

  function entityCard(ctx, e, item) {
    const st = ctx.d.states[e.id] || {};
    const busy = !!st.busy;
    const isLock = e.type === 'lock';
    const value = st.value;
    const iconClass = busy ? 'busy' : st.available === false ? 'off' : value === 'locked' ? 'locked' : value === 'unlocked' ? 'unlocked' : '';
    const valueBadge = st.available === false ? badge('Unreachable', 'crit') : busy ? badge(st.step ? cap(st.step) + '\u2026' : 'Working', 'info')
      : value === 'locked' ? badge('Locked', 'ok') : value === 'unlocked' ? badge('Unlocked', 'warn') : badge(value === undefined || value === 'unknown' ? 'Unknown' : String(value), 'plain');
    const attrs = st.attrs || {};
    const meta = h('div.ent-meta');
    if (attrs.battery !== undefined && attrs.battery !== null) {
      const b = attrs.battery;
      add(meta, h('span', h('span.batt' + (b < 20 ? '.low' : b < 45 ? '.mid' : ''), h('i', { style: 'width:' + Math.max(2, Math.min(100, b)) * 0.2 + 'px' })), b + '%'));
    } else if (isLock) add(meta, h('span', h('span.batt'), 'battery ?'));
    if (attrs.rssi) add(meta, h('span', bars(attrs.rssi), attrs.rssi + ' dBm'));
    if (item && item.in_range) add(meta, h('span', badge('in range', 'ok')));
    for (const a of e.attrs || []) {
      if (a.key === 'battery' || a.key === 'rssi') continue;
      if (attrs[a.key] !== undefined) add(meta, h('span', a.label + ': ' + attrs[a.key] + (a.unit || '')));
    }
    // (lock switch) the item's own on/off switch, at the end of its line
    if (item && ctx.col && ctx.col.switch) add(meta, itemSwitch(ctx, item));

    const ctl = entityControl(ctx, e, st);   // (1.0.2) select, number, switch: a control of their own
    const acts = h('div.acts');
    for (const a of e.actions || []) {
      if (a === 'set') continue;  // drawn as a control (select, number), or the module's settings form
      if (ctl && ctl.toggle && (a === 'on' || a === 'off')) continue;
      const info = ACT[a] || { icon: 'bolt', label: cap(a), verb: cap(a) };
      const b = h('button' + (a === 'open' ? '.ok' : ''), { disabled: busy, title: info.label, onclick: () => runAction(ctx, e, a, b) }, icon(info.icon), info.label);
      acts.appendChild(b);
    }
    const nActs = acts.childNodes.length;
    if (nActs && nActs < 4) acts.style.gridTemplateColumns = 'repeat(' + nActs + ',1fr)';

    const last = st.last;
    let lastEl = null;
    if (last) {
      lastEl = h('div.last.' + (last.ok ? 'ok' : 'bad'), h('span', { style: 'color:' + (last.ok ? 'var(--ok)' : 'var(--crit)') }, last.ok ? '✓' : '✕'),
        h('div', { title: cap(last.action) + (last.msg ? ' - ' + last.msg : '') }, h('b', cap(last.action)), ' ', last.msg ? '- ' + last.msg : '', h('span.dim', last.at ? '  · ' + ago(last.at) : '')));
    }
    const problem = st.problem || (last && !last.ok && last.problem);
    const card = h('div.card.ent',
      h('div.ent-head', h('div.ent-icon.' + (iconClass || (e.type === 'switch' && value === 'on' ? 'on' : 'none')), icon(isLock ? (value === 'unlocked' ? 'unlock' : 'lock') : e.type === 'sensor' ? 'sensor' : e.type === 'switch' ? 'switch' : e.type === 'number' ? 'gauge' : e.type === 'select' ? 'cog' : 'box')),
        h('div', { style: 'min-width:0' }, h('div.ent-name', e.name), h('div.ent-sub', item ? lockSub(item) : e.id)),
        h('div.spacer'), ctl && ctl.toggle ? (st.available === false ? valueBadge : ctl.toggle) : ctl ? (st.available === false || busy ? valueBadge : null) : valueBadge),
      meta.childNodes.length ? meta : null,
      ctl && ctl.el ? ctl.el : null,
      problem && PROBLEM[problem] ? banner(problem === 'wrong_key' ? 'crit' : 'warn', problem === 'wrong_key' ? 'key' : 'alert', PROBLEM[problem]) : null,
      nActs ? acts : null,
      lastEl || (nActs ? h('div.last.none', h('span', '·'), h('div', 'No action yet')) : null),
      item ? h('div.ent-foot',
        ctx.col.check ? h('button.small.ghost', { disabled: busy, title: ctx.col.check.hint, onclick: (ev) => checkItem(ctx, item, ev.currentTarget) }, icon('check'), ctx.col.check.label || 'Check') : null,
        h('button.small.ghost', { onclick: () => itemSheet(ctx, item, 'hand') }, icon('edit'), 'Edit'),
        h('button.small.ghost', { onclick: () => deleteItem(ctx, item) }, icon('trash'), 'Delete')) : null);
    return card;
  }

  // ---- (1.0.2) controls for the generic entity types -------------------------------------------------
  function optList(e) { return (e.options || []).map((o) => (typeof o === 'object' ? [String(o.value), o.label || String(o.value)] : [String(o), cap(o)])); }
  function disableAll(el, off) { for (const b of el.querySelectorAll('button,input,select')) b.disabled = !!off; return el; }
  // A range with its value; sends while dragged (at most every 300 ms) and once released.
  function slider(min, max, step, value, onset, ctx, off) {
    const out = h('output', String(value));
    const r = h('input', { type: 'range', min, max, step: step || 1, value, disabled: off, 'aria-label': 'value' });
    let tm = null, sent = value;
    const send = () => { clearTimeout(tm); tm = null; const v = Number(r.value); if (v !== sent) { sent = v; onset(v); } };
    r.addEventListener('pointerdown', () => { if (ctx) ctx.hold = Date.now() + 60000; });
    r.addEventListener('input', () => { out.textContent = r.value; if (ctx) ctx.hold = Date.now() + 60000; if (!tm) tm = setTimeout(send, 300); });
    r.addEventListener('change', () => { send(); if (ctx) ctx.hold = Date.now() + 1500; });
    return h('div.slider', r, out);
  }
  function entityControl(ctx, e, st) {
    const acts = e.actions || [];
    const off = st.available === false || !!st.busy;
    if (e.type === 'switch' && acts.includes('on') && acts.includes('off')) {
      const t = h('input.toggle', { type: 'checkbox', checked: st.value === 'on', disabled: off, title: e.name + ': on/off', 'aria-label': e.name });
      t.addEventListener('change', () => sendCommand(ctx, e, t.checked ? 'on' : 'off'));
      return { toggle: t };
    }
    if (e.type === 'select' && acts.includes('set')) {
      const opts = optList(e);
      const cur = st.value === undefined || st.value === null ? '' : String(st.value);
      let el;
      if (opts.length <= 4 && opts.reduce((n, o) => n + o[1].length, 0) <= 34) {
        el = segmented(opts, cur, (v) => sendCommand(ctx, e, 'set', v)).el;
      } else {
        el = h('select', { 'aria-label': e.name }, opts.map(([v, l]) => h('option', { value: v }, l)));
        el.value = cur;
        el.addEventListener('change', () => { sendCommand(ctx, e, 'set', el.value); el.blur(); });
      }
      return { el: disableAll(h('div.ent-ctl', el), off) };
    }
    if (e.type === 'number' && acts.includes('set')) {
      const min = e.min !== undefined ? e.min : 0, max = e.max !== undefined ? e.max : 100;
      const v = Number(st.value);
      return { el: h('div.ent-ctl', slider(min, max, e.step || 1, isFinite(v) ? v : min, (x) => sendCommand(ctx, e, 'set', x), ctx, off)) };
    }
    return null;
  }
  // A command from a control: no toast when it works (the control shows it), the state again soon.
  async function sendCommand(ctx, e, action, value) {
    if (!ctx.hold || ctx.hold < Date.now() + 400) ctx.hold = Date.now() + 400;
    try {
      await api('/command', value === undefined ? { entity: e.id, action } : { entity: e.id, action, args: { value } });
      const st = ctx.d.states[e.id] = ctx.d.states[e.id] || {};
      st.value = value !== undefined ? value : action === 'on' || action === 'off' ? action : st.value;
    } catch (err) {
      fail(err);
      ctx.hold = 0;
    }
    setTimeout(() => ctx.refresh && ctx.refresh(), 450);
  }

  async function runAction(ctx, e, action, btn) {
    const info = ACT[action] || { label: cap(action), verb: cap(action) };
    if ((e.confirm || []).includes(action)) {
      const ok = await confirmSheet(info.label + ' ' + e.name + '?', action === 'open' ? 'The lock opens and locks itself again after a few seconds.' : 'The lock stays unlocked until you lock it.', info.label, 'primary');
      if (!ok) return;
    }
    await withBusy(btn, async () => {
      const r = await api('/command', { entity: e.id, action });
      S.jobs[r.job] = { label: info.label + ' ' + e.name };
      toast(info.verb + ' ' + e.name + '...');
      (ctx.d.states[e.id] = ctx.d.states[e.id] || {}).busy = true;
      drawItemsOrEntities(ctx);
    });
  }
  function drawItemsOrEntities(ctx) { if (ctx.view) ctx.view.draw(ctx); else if (ctx.col) drawItems(ctx); else drawEntities(ctx); }
  function noteJobs(jobs) {
    for (const j of jobs) {
      const w = S.jobs[j.id];
      if (!w || j.status !== 'done') continue;
      delete S.jobs[j.id];
      toast(w.label + ': ' + (j.ok ? 'done' : 'failed') + (j.msg ? ' - ' + j.msg : ''), j.ok ? 'ok' : 'crit');
    }
  }
  async function checkItem(ctx, item, btn) {
    await withBusy(btn, async () => {
      const r = await api('/m/' + ctx.id + '/x/' + ctx.col.check.call, { id: item.id });
      S.jobs[r.job] = { label: 'Check ' + item.name };
      toast('Checking ' + item.name + '...');
    });
  }
  async function deleteItem(ctx, item) {
    if (!await confirmSheet('Delete ' + item.name + '?', 'Its settings and sign key are erased from the gateway. ZIGMon loses this entity.', 'Delete', 'danger')) return;
    try { await api('/m/' + ctx.id + '/items/' + encodeURIComponent(item.id) + '/delete', {}); toast('Deleted', 'ok'); render(); } catch (e) { fail(e); }
  }

  // Add / edit sheet: by hand, from a scan, or imported from the cloud.
  // a lock card's second line: a Yeelock's S/N and key; (1.4.0) a Tuya lock's uuid, key and what opens it
  function lockSub(item) {
    if (item.sn !== undefined) return 'S/N ' + item.sn + ' · key ' + keyShort(item.key);
    if (item.uuid !== undefined) {
      const opens = item.preset === 'auto' ? (item.decided ? 'auto: ' + item.decided : 'auto') : item.preset;
      // (1.6.1) the Security V2 key too: a lock that has V2 switched on says when it is missing
      const v2 = item.sec_key && item.sec_key !== 'not set' ? ' · V2 key ' + keyShort(item.sec_key)
        : item.security_v2 ? ' · no V2 key' : '';
      return item.uuid + (item.mac ? ' · ' + item.mac : '') + ' · key ' + keyShort(item.local_key) + v2 + (opens ? ' · ' + opens : '');
    }
    return item.entity || item.id;
  }

  function itemSheet(ctx, item, tab) {
    const col = ctx.col, id = ctx.id;
    const editing = !!item;
    openSheet((p, close) => {
      const tabs = [['hand', editing ? 'Details' : 'By hand']];
      if (!editing && col.discover) tabs.push(['scan', 'Scan']);
      const ims = importsOf(col);
      if (!editing) ims.forEach((im, i) => tabs.push(['import' + i, im.tab || 'Account']));
      const tabBar = h('div.tabs');
      const body = h('div');
      const show = (t) => {
        for (const b of tabBar.children) b.classList.toggle('on', b.dataset.t === t);
        clear(body);
        if (t === 'hand') handTab(body, prefill);
        else if (t === 'scan') scanTab(body);
        else importTab(body, ims[Number(t.slice(6)) || 0]);
      };
      let prefill = item ? Object.assign({}, item) : {};
      for (const [t, label] of tabs) {
        const b = h('button', { type: 'button', onclick: () => show(t) }, label);
        b.dataset.t = t;
        tabBar.appendChild(b);
      }
      add(p, [h('h2', editing ? 'Edit ' + item.name : 'Add ' + (col.item || 'item')),
        h('p.lead', editing ? 'Leave the key empty to keep the stored one.' : 'A new ' + (col.item || 'item') + ' is checked right after it is saved (it never unlocks).'),
        tabs.length > 1 ? tabBar : null, body]);
      show(tab && tabs.find((x) => x[0] === tab) ? tab : 'hand');

      function handTab(el, pre) {
        const form = h('form');
        for (const f of col.fields) {
          if (editing && f.create_only) continue;
          form.appendChild(fieldEl(f, editing && f.type === 'secret' ? item[f.key] : pre[f.key], editing ? 'edit' : 'new'));
        }
        const save = h('button.primary', { type: 'submit' }, editing ? 'Save' : 'Add');
        add(form, h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), save));
        form.addEventListener('submit', (e) => {
          e.preventDefault();
          let data;
          try { data = readForm(form, col.fields.filter((f) => !(editing && f.create_only)), editing ? 'edit' : 'new'); } catch (err) { return toast(err.message, 'crit'); }
          withBusy(save, async () => {
            await api('/m/' + id + '/items' + (editing ? '/' + encodeURIComponent(item.id) : ''), data);
            close();
            toast(data.enabled === false ? (editing ? 'Saved; it is switched off' : 'Added, switched off') : editing ? 'Saved; checking the lock...' : 'Added; checking the lock...', 'ok');
            render();
          });
        });
        el.appendChild(form);
      }

      function scanTab(el) {
        const list = h('div.list');
        list.hidden = true;
        const hint = h('div.help', col.discover.hint || '');
        const btn = h('button.primary', { type: 'button', onclick: () => run() }, icon('search'), col.discover.label || 'Scan');
        add(el, [hint, h('div', { style: 'height:12px' }), btn, h('div', { style: 'height:14px' }), list]);
        async function run() {
          await withBusy(btn, async () => {
            let r = await api('/m/' + id + '/discover', {});
            for (let i = 0; i < 40 && r.running; i++) {
              await new Promise((res) => setTimeout(res, 800));
              r = await api('/m/' + id + '/discover');
            }
            draw(r.results || []);
          });
        }
        function draw(res) {
          clear(list);
          list.hidden = false;
          if (!res.length) list.appendChild(h('div.item', h('span.dim', 'Nothing found. Wake the lock (touch it) and scan again.')));
          for (const x of res) {
            add(list, h('div.item' + (x.known ? '' : '.pick'), { onclick: x.known ? null : () => { prefill = Object.assign({ sn: x.sn, name: x.in_account || '' }, x.fill || {}); show('hand'); } },
              bars(x.rssi), h('div', h('div.t', x.label), h('div.s', x.detail + (x.in_account ? ' · "' + x.in_account + '" in your account' : ''))),
              h('div.spacer'), x.known ? badge('added: ' + x.known_as, 'ok') : badge('Add', 'info')));
          }
        }
        if (ctx.d.discover && ctx.d.discover.results && ctx.d.discover.results.length) draw(ctx.d.discover.results);
      }

      function importTab(el, im) {
        if (im.kind === 'file') return fileTab(el, im);
        const form = h('form');
        for (const f of im.fields) form.appendChild(fieldEl(f, '', 'new'));
        const go = h('button.primary', { type: 'submit' }, icon('cloud'), im.button || 'Fetch my locks');
        add(form, [h('div.help', { style: 'margin:-4px 0 14px' }, im.help), h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go)]);
        el.appendChild(form);
        form.addEventListener('submit', (e) => {
          e.preventDefault();
          let data;
          try { data = readForm(form, im.fields, 'new'); } catch (err) { return toast(err.message, 'crit'); }
          withBusy(go, async () => {
            let r;
            try { r = await api('/m/' + id + '/x/' + im.call, data); } finally {
              for (const inp of form.querySelectorAll('input[type=password]')) inp.value = '';  // never kept
            }
            for (let i = 0; i < 40 && r.running; i++) {
              await new Promise((res) => setTimeout(res, 800));
              r = await api('/m/' + id + '/x/' + im.call);
            }
            if (r.error) throw new Error(r.error);
            pick(el, r.results || []);
          });
        });
      }
      // (1.4.1) A key file: read here, in the browser; only each device's name, id, local_key, uuid, category and Bluetooth address go on.
      function fileTab(el, im) {
        const file = h('input', { type: 'file', accept: '.json,application/json,text/plain', hidden: true });
        const text = h('textarea.mono', { rows: 6, placeholder: 'or paste the file here - or a key listing as a script prints it', spellcheck: 'false', autocomplete: 'off' });
        text.dataset.key = 'keyfile';
        const zt = h('div.t', 'Drop the key file here'), zs = h('div.s', 'or click to choose it · .json');
        const zone = h('label.fw-drop.kf-drop', icon('upload'), zt, zs, file);
        const show = (name) => {
          zone.classList.toggle('has', !!name);
          zt.textContent = name || 'Drop the key file here';
          zs.textContent = name ? 'read · click to choose another' : 'or click to choose it · .json';
        };
        const take = (f) => {
          if (!f) return;
          if (f.size > 4 * 1024 * 1024) { toast('That file is too big for a key file', 'crit'); return; }
          f.text().then((t) => { text.value = t; show(f.name); }).catch(() => toast('The file could not be read', 'crit'));
        };
        file.addEventListener('change', () => take(file.files && file.files[0]));
        zone.addEventListener('dragover', (e) => { e.preventDefault(); zone.classList.add('over'); });
        zone.addEventListener('dragleave', () => zone.classList.remove('over'));
        zone.addEventListener('drop', (e) => { e.preventDefault(); zone.classList.remove('over'); take(e.dataTransfer.files && e.dataTransfer.files[0]); });
        text.addEventListener('input', () => { if (zone.classList.contains('has')) { file.value = ''; show(''); } });
        const go = h('button.primary', { type: 'button' }, icon('upload'), im.button || 'Read the file');
        add(el, [h('div.help', { style: 'margin:-4px 0 14px' }, im.help),
          zone, h('label.field', { style: 'margin-top:14px' }, h('span', 'Contents'), text),
          h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go)]);
        go.addEventListener('click', () => withBusy(go, async () => {
          let devices;
          try { devices = (KEY_FILES[im.format] || tuyaKeyFile)(text.value); } finally { text.value = ''; file.value = ''; show(''); }   // never kept in the page
          const r = await api('/m/' + id + '/x/' + im.call, { devices });
          if (r.error) throw new Error(r.error);
          pick(el, r.results || []);
        }));
      }
      function pick(el, res) {
        clear(el);
        if (!res.length) { el.appendChild(banner('warn', 'info', col.import ? 'The account has no locks.' : 'No devices found.')); return; }
        const list = h('div.list');
        const boxes = [];
        for (const x of res) {
          const cb = h('input', { type: 'checkbox', checked: x.has_key && !x.known && x.lock !== false, disabled: !x.has_key });
          cb.dataset.sn = x.sn;
          boxes.push(cb);
          add(list, h('label.item.pick', cb, h('div', h('div.t', x.name), h('div.s', x.sub || ('S/N ' + x.sn + ' · key ' + keyShort(x.key))),
            x.why ? h('div.s', { style: 'color:var(--warn)' }, x.why) : null), h('div.spacer'),
            h('div.row', { style: 'gap:6px;justify-content:flex-end' },
              x.in_range ? badge('in range', 'ok') : badge('not in range', 'plain'), x.known ? badge('added', 'info') : null)));
        }
        const go = h('button.primary', { type: 'button' }, 'Add selected');
        go.addEventListener('click', () => withBusy(go, async () => {
          const sns = boxes.filter((b) => b.checked).map((b) => b.dataset.sn);
          if (!sns.length) throw new Error('Choose at least one lock');
          const r = await api('/m/' + id + '/x/cloud_import', { sns });
          close();
          toast(r.added + ' lock' + (r.added === 1 ? '' : 's') + ' added; checking them now' + (r.warning ? ' (' + r.warning + ')' : ''), r.warning ? 'crit' : 'ok');
          render();
        }));
        add(el, [h('div.help', { style: 'margin-bottom:12px' }, 'Tick the locks to add. Their ' + (col.import ? 'sign keys' : 'keys') + ' stay in the gateway\'s memory for 10 minutes at most; only the ones you add are saved.'),
          list, h('div.actions', h('button', { type: 'button', onclick: () => { api('/m/' + id + '/x/cloud_clear', {}).catch(() => {}); close(); } }, 'Cancel'), go)]);
      }
    });
  }


  // ==== (1.3) GPIO, I2C sensors, 1-Wire, local rules; more Wi-Fi networks; health; the backup =================
  // The module pages draw their settings themselves (view.all); their lists are the "objects" fields of the
  // module's schema (PROTOCOL.md 11.5.3), edited here item by item and saved as the whole list, as ZIGMon does.
  const fmtWhen13 = (ts) => (ts ? fmtDT(ts) : 'never');
  function objField(ctx, key) { return ((ctx.d.schema || {}).settings || []).find((f) => f.key === key) || { item_fields: [] }; }
  function whenOk(f, item) { const w = f.when && f.when.kind; return !w || w.includes(item.kind); }
  // one input for an item field (numbers keep their step: 0.001 for a scale)
  function itemInput(f, v) {
    if (f.type === 'bool') return h('input.toggle', { type: 'checkbox', checked: !!v, 'aria-label': f.label });
    if (f.type === 'select') {
      const s = h('select', { 'aria-label': f.label }, (f.options || []).map((o) => h('option', { value: o.value }, o.label || o.value)));
      s.value = v === undefined || v === null ? (f.default !== undefined ? String(f.default) : ((f.options || [])[0] || {}).value || '') : String(v);
      return s;
    }
    const a = { 'aria-label': f.label };
    if (f.type === 'number') Object.assign(a, { type: 'number', inputmode: 'decimal', step: f.step || 1, min: f.min, max: f.max });
    else Object.assign(a, { maxlength: f.max_len || 64, autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false' });
    const el = h('input', a);
    const val = v === undefined || v === null ? f.default : v;
    if (val !== undefined && val !== null) el.value = val;
    return el;
  }
  function readItemInput(f, el) {
    if (f.type === 'bool') return el.checked;
    if (f.type === 'number') {
      if (el.value === '') return undefined;
      const n = Number(el.value);
      if (!isFinite(n) || (f.min !== undefined && n < f.min) || (f.max !== undefined && n > f.max)) { el.classList.add('bad'); el.focus(); throw new Error(f.label + ': ' + (f.min !== undefined ? f.min + ' to ' + f.max : 'a number')); }
      return n;
    }
    return el.value.trim();
  }
  // A sheet that edits one item of an objects field; the fields follow its kind (`when`).
  function itemSheet13(title, lead, fields, item, onSave, extra) {
    openSheet((p, close) => {
      const it = Object.assign({}, item);
      const form = h('form.pair-grid.item13');
      const ins = {};
      const draw = () => {
        clear(form);
        for (const f of fields) {
          if (f.readonly || !whenOk(f, it)) continue;
          const el = ins[f.key] || (ins[f.key] = itemInput(f, it[f.key]));
          const wrap = f.type === 'bool' ? h('label.field.switch.wide', el, h('div', h('span', f.label), f.help ? h('div.help', { style: 'margin-top:2px' }, f.help) : null))
            : h('label.field' + (f.type === 'text' && (f.max_len || 0) > 20 ? '.wide' : ''), h('span', f.label, f.unit ? ' (' + f.unit + ')' : ''), el, f.help ? h('div.help', f.help) : null);
          form.appendChild(wrap);
          if (f.key === 'kind' || f.key === 'trigger' || f.key === 'action') el.onchange = () => { it[f.key] = el.value; draw(); };
        }
        if (extra) extra(form, ins, it);
        add(form, h('div.actions.wide', h('button', { type: 'button', onclick: close }, 'Cancel'), save));
      };
      const save = h('button.primary', { type: 'submit' }, item.id ? 'Save' : 'Add');
      add(p, [h('h2', title), lead ? h('p.lead', lead) : null, form]);
      draw();
      form.addEventListener('submit', (e) => {
        e.preventDefault();
        const out = Object.assign({}, item);
        try {
          for (const f of fields) {
            if (f.readonly || !ins[f.key] || !whenOk(f, it)) continue;
            const v = readItemInput(f, ins[f.key]);
            if (v !== undefined) out[f.key] = v;
          }
        } catch (err) { return toast(err.message, 'crit'); }
        withBusy(save, async () => { await onSave(out); close(); });
      });
    });
  }
  async function saveList(ctx, key, list, okText) {
    await api('/m/' + ctx.id + '/settings', { [key]: list });
    toast(okText || 'Saved', 'ok');
    render();
  }
  function listOf(ctx, key) { return ((ctx.d.settings || {})[key] || []).map((x) => Object.assign({}, x)); }
  async function deleteFromList(ctx, key, item, what) {
    if (!await confirmSheet('Delete ' + item.name + '?', what, 'Delete', 'danger')) return;
    try { await saveList(ctx, key, listOf(ctx, key).filter((x) => x.id !== item.id), 'Deleted'); } catch (e) { fail(e); }
  }
  // The module's own card: its switch, its pins (as numbers), the rest of the scalar settings.
  // (1.3) Live updates of the module pages (with isBusy / clear, the rules at the top). A page is drawn once
  // (and again after a save, through clear: what was typed stays); the poll only
  // patches the regions that show live values (liveSlot13): each is drawn again when what it shows changed,
  // and never while the user is in it - focused on a control, selecting its text - or while a command is
  // being answered. The settings cards (modCard13) are never drawn again by a poll: typing survives.
  function userIn13(el) {
    if (isBusy(el)) return true;   // (the page's rule, app.js top) - and any control of the card focused:
    const a = document.activeElement;
    if (a && a !== document.body && el.contains(a)) return true;
    const sel = window.getSelection ? window.getSelection() : null;
    if (sel && !sel.isCollapsed && sel.rangeCount) {
      const r = sel.getRangeAt(0);
      if (el.contains(r.startContainer) || el.contains(r.endContainer)) return true;
    }
    return false;
  }
  // make() -> { key, el }: key says what el shows (a change of key draws it again)
  function liveSlot13(ctx, make) {
    let cur = make();
    (ctx.live13 = ctx.live13 || []).push(() => {
      if (!cur.el.isConnected || Date.now() < (ctx.hold || 0) || userIn13(cur.el)) return;
      const nx = make();
      if (nx.key === cur.key) return;
      cur.el.replaceWith(nx.el);
      cur = nx;
    });
    return cur.el;
  }
  const liveKey13 = (ctx, eid) => JSON.stringify(ST(ctx, eid)) + '|' + Math.floor(Date.now() / 60000);   // "3 min ago" moves too
  async function live13Refresh(ctx, force) {
    const st = await api('/state').catch(() => null);
    if (!st || ctx.token !== S.pageToken) return;
    for (const k in st.entities) if (k.startsWith(ctx.id + '.')) ctx.d.states[k] = st.entities[k];
    noteJobs(st.jobs || []);
    if (force) return ctx.view.draw(ctx);
    for (const p of ctx.live13 || []) p();
  }
  // (need: the pins it cannot be switched on without; the switch is the bar at the top, modBar)
  function modCard13(ctx, title, ic, keys, notes, need) {
    const st = ctx.d.settings || {}, sc = (ctx.d.schema || {}).settings || [];
    const ins = {};
    const grid = h('div.form-grid');
    for (const k of keys) {
      const f = sc.find((x) => x.key === k);
      if (!f) continue;
      const el = ins[k] = itemInput(f, st[k]);
      grid.appendChild(f.type === 'bool' ? switchFld(el, f.label, f.help) : fld(f.label + (f.unit ? ' (' + f.unit + ')' : ''), el, f.help));
    }
    const values = (en) => {
      const v = { enabled: en };
      for (const k of keys) { const f = sc.find((x) => x.key === k); if (f && ins[k]) { const x = readItemInput(f, ins[k]); if (x !== undefined) v[k] = f.type === 'select' && /^\d+$/.test(x) ? Number(x) : x; } }
      return v;
    };
    const save = h('button.primary', { type: 'button' }, 'Save');
    save.addEventListener('click', () => { let v; try { v = values(!!st.enabled); } catch (e) { return fail(e); } saveModule(ctx, v, save, title + ': saved'); });
    const pin = (k) => (ins[k] && ins[k].value !== '' ? Number(ins[k].value) : -1);
    ctx.own = {
      set: (en) => ownSwitch(ctx, values(en), title + (en ? ' is on' : ' is off')),
      why: () => (need || []).some((k) => pin(k) < 0) ? pinsFirst(st) : null,
    };
    const card = dirtyOn(ctx, h('div.card', h('h2', icon(ic), title), grid, notes ? h('div.help', notes) : null, h('div.card-foot', h('div.help', st.enabled ? 'On' : 'Off: no pin is touched.'), save)));
    card.addEventListener('input', () => barSync(ctx));
    queueMicrotask(() => barSync(ctx));
    return card;
  }
  const ST = (ctx, eid) => (ctx.d.states || {})[eid] || {};
  function valueLine(v, unit) { return v === null || v === undefined ? '-' : (typeof v === 'number' ? String(+v.toFixed(Math.abs(v) >= 1000 ? 1 : Math.abs(v) >= 10 ? 2 : 3)).replace(/^-/, '\u2212') : String(v)) + (unit ? ' ' + unit : ''); }

  // ---- GPIO ----------------------------------------------------------------------------------------------------
  const GPIO_WIRING_HEAD = [
    'ESP32-S3-DevKitC-1, free for wires:',
    '  out/in/PWM  15 16 17 18 21 38-42 47',
    '  ADC1        1 2 4-10',
    '  never       0 3 45 46 19 20 26-37 43 44 48',
    '',
  ];
  // (1.7.0) the ESP32-C5 (the Waveshare ESP32-C5-WIFI6-KIT: GPIO 6 is its battery's voltage)
  const GPIO_WIRING_C5 = [
    'ESP32-C5 (WIFI6-KIT, DevKitC-1), free for wires:',
    '  out/in/PWM  0 1 4-10 23 24',
    '  ADC1        1 4 5 6 (6: the kit\'s battery)',
    '  never       2 3 25-28 11-14 15-22',
    '',
  ];
  const GPIO_WIRING_TAIL = [
    'Relay board:  GPIO ── IN, 5V ── VCC',
    'Contact:      GPIO ── contact ── GND',
    '              (pull-up, invert)',
    'S0 meter:     GPIO ── S0+, S0- ── GND',
    'Analog:       at most 3.1 V at the pin',
  ];
  const gpioWiring = () => (isC5() ? GPIO_WIRING_C5 : GPIO_WIRING_HEAD).concat(GPIO_WIRING_TAIL).join('\n');
  const GPIO_KIND = { output: 'Output', input: 'Input', button: 'Button', pwm: 'PWM', adc: 'Analog', counter: 'Counter' };
  const GPIO_ICON = { output: 'switch', input: 'shield', button: 'bolt', pwm: 'gauge', adc: 'wave', counter: 'drop' };
  function gpioView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    ctx.cards.className = 'irrf';
    clear(ctx.cards);
    ctx.live13 = [];
    add(ctx.cards, [
      st.problem ? banner('crit', 'alert', st.problem) : null,
      h('div.grid.g2', modCard13(ctx, 'GPIO', 'switch', [], 'Each pin is one item below: a relay, a contact, a button, a dimmer or fan, an analog input or a meter\'s pulses.'),
        wiringCard('Wiring', gpioWiring(), 'Strapping, flash and PSRAM pins are refused, and so is a pin another module holds.', ctx.pins, 'gpio'))]);
    const items = st.items || [];
    const fields = objField(ctx, 'items').item_fields || [];
    const addBtn = h('button.primary', { type: 'button', onclick: () => gpioSheet(ctx, { kind: 'output' }, fields) }, icon('plus'), 'Add a pin');
    add(ctx.cards, section('Pins', items.length ? badge(items.length + ' of ' + (st.max_items || 16), 'plain') : null, addBtn));
    const g = h('div.grid.g3');
    if (!items.length) g.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('switch'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No pin set up yet'), 'Add a relay, a door contact, a button, a dimmer, an analog input or a meter.'));
    for (const it of items) g.appendChild(liveSlot13(ctx, () => ({ key: liveKey13(ctx, 'gpio.' + it.id), el: gpioCard(ctx, it, fields, on) })));
    ctx.cards.appendChild(g);
  }
  // what the gateway takes for a field left empty, by kind (gpio_logic.cpp defaults())
  const GPIO_DEF = {
    output: { pulse_ms: 0 }, input: { debounce_ms: 30 }, button: { debounce_ms: 30, long_ms: 800, double_ms: 350 },
    pwm: { freq_hz: 1000, min_pct: 0 }, adc: { scale: 1, offset: 0, unit: 'mV', decimals: 0, interval_s: 10 },
    counter: { debounce_ms: 20, offset: 0, unit: 'kWh', decimals: 3, interval_s: 60, per_unit: 1000, rate_unit: 'W', rate_scale: 1000 },
  };
  function gpioSheet(ctx, it, fields) {
    itemSheet13(it.id ? 'Edit ' + it.name : 'Add a pin', 'One GPIO: what it is wired to, and how it behaves.', fields, it, async (out) => {
      const list = listOf(ctx, 'items');
      const i = list.findIndex((x) => x.id === it.id);
      if (it.id && i >= 0) list[i] = out; else list.push(out);
      await saveList(ctx, 'items', list, it.id ? 'Saved' : 'Added ' + out.name);
    }, (form, ins, cur) => {
      const def = GPIO_DEF[cur.kind] || {};
      for (const k in def) if (ins[k] && ins[k].tagName === 'INPUT') ins[k].placeholder = String(def[k]);
      if (ins.gpio) ins.gpio.placeholder = cur.kind === 'adc' ? '1-10' : '15';
    });
  }
  function gpioCard(ctx, it, fields, on) {
    const eid = 'gpio.' + it.id, st = ST(ctx, eid), a = st.attrs || {};
    const e = (ctx.d.entities || []).find((x) => x.id === eid) || { id: eid, name: it.name, actions: [] };
    let head = null, body = null, lit = false;
    if (it.kind === 'output') {
      const t = h('input.toggle', { type: 'checkbox', checked: st.value === 'on', disabled: !on, 'aria-label': it.name });
      t.addEventListener('change', () => sendCommand(ctx, e, t.checked ? 'on' : 'off'));
      head = t;
      lit = st.value === 'on';
      body = h('div.ent-meta', h('span', 'GPIO ' + it.gpio), it.active_low ? h('span', 'active low') : null, it.pulse_ms ? h('span', 'pulse ' + it.pulse_ms + ' ms') : null, h('span', 'at power-up: ' + it.power_on));
    } else if (it.kind === 'input' || it.kind === 'button') {
      lit = st.value === true;
      const words = it.kind === 'button' ? (lit ? 'Pressed' : 'Released') : it.device_class === 'door' || it.device_class === 'window' ? (lit ? 'Open' : 'Closed') : it.device_class === 'motion' ? (lit ? 'Motion' : 'Clear') : (lit ? 'On' : 'Off');
      head = badge(words, lit ? 'warn' : 'plain');
      body = h('div.ent-meta', h('span', 'GPIO ' + it.gpio + ', pull-' + it.pull + (it.invert ? ', inverted' : '')),
        it.kind === 'button' ? h('span', a.presses ? a.presses + ' press' + (a.presses === 1 ? '' : 'es') + ', last ' + (a.press || '') + ' ' + ago(a.last_press) : 'not pressed yet') : h('span', a.last_change ? 'changed ' + ago(a.last_change) : 'no change yet'));
    } else if (it.kind === 'pwm') {
      const lvl = it.pwm_as === 'light' ? (st.value === 'on' ? a.brightness || 0 : 0) : Number(st.value || 0);
      lit = lvl > 0;
      head = badge(lvl + ' %', lit ? 'ok' : 'plain');
      body = h('div.ent-ctl', slider(0, 100, 1, lvl, (v) => sendCommand(ctx, e, 'set', v), ctx, !on));
    } else if (it.kind === 'adc') {
      head = badge(st.available === false ? 'No reading' : valueLine(st.value, it.unit), 'plain');
      body = h('div.ent-meta', h('span', 'GPIO ' + it.gpio), h('span', (a.mv !== undefined ? a.mv : '-') + ' mV at the pin'), h('span', 'x ' + it.scale + (it.offset ? ' + ' + it.offset : '')));
    } else {
      head = badge(valueLine(a.total, it.unit), 'plain');
      body = h('div.ent-meta', h('span', 'rate ' + valueLine(a.rate, it.rate_unit)), h('span', (a.pulses || 0) + ' pulses'), h('span', it.per_unit + ' imp/' + (it.unit || 'unit')));
    }
    const setTotal = it.kind === 'counter' ? h('button.small.ghost', { type: 'button', title: 'Type what the meter shows', onclick: () => counterSheet(ctx, it, a.total) }, icon('gauge'), 'Reading') : null;
    return h('div.card.ent',
      h('div.ent-head', h('div.ent-icon.' + (lit ? 'on' : 'none'), icon(GPIO_ICON[it.kind] || 'switch')),
        h('div', { style: 'min-width:0' }, h('div.ent-name', it.name), h('div.ent-sub', GPIO_KIND[it.kind] + ' · GPIO ' + it.gpio + ' · ' + eid)), h('div.spacer'), head),
      body,
      h('div.ent-foot', setTotal, h('div.spacer'),
        h('button.small.ghost', { type: 'button', onclick: () => gpioSheet(ctx, it, fields) }, icon('edit'), 'Edit'),
        h('button.small.ghost', { type: 'button', onclick: () => deleteFromList(ctx, 'items', it, 'The pin is let go; ZIGMon loses this entity.') }, icon('trash'), 'Delete')));
  }
  function counterSheet(ctx, it, total) {
    openSheet((p, close) => {
      const v = h('input', { type: 'number', step: 'any', inputmode: 'decimal', value: total || 0 });
      const ok = h('button.primary', { type: 'button' }, 'Set');
      ok.addEventListener('click', () => withBusy(ok, async () => { await api('/m/gpio/x/counter', { id: it.id, total: Number(v.value) }); close(); toast('The total follows the meter now', 'ok'); render(); }));
      add(p, [h('h2', 'The meter reads'), h('p.lead', 'Type what the meter shows now; the counter continues from it (its offset is set).'), fld('Total (' + (it.unit || 'units') + ')', v), h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), ok)]);
    });
  }

  // ---- I2C sensors and 1-Wire --------------------------------------------------------------------------------------
  const I2C_WIRING = [
    'I2C (3.3 V sensor boards)            DevKitC suggestion',
    '  SDA ── SDA                          GPIO 8',
    '  SCL ── SCL                          GPIO 9',
    '  VCC ── 3V3,  GND ── GND',
    '  Pull-ups: most breakout boards have 4.7-10 kΩ on board;',
    '  several boards on one bus: one set of pull-ups is enough.',
  ].join('\n');
  const OW_WIRING = [
    'DS18B20 (several on one wire)        DevKitC suggestion',
    '  DQ  ── GPIO ──[4.7 kΩ]── 3V3        GPIO 14',
    '  VDD ── 3V3   (not parasite power)',
    '  GND ── GND',
  ].join('\n');
  async function scanSheet(ctx, title, lead, row) {
    openSheet((p, close) => {
      const list = h('div.list.learn-list');
      const status = h('div.help', 'Scanning...');
      add(p, [h('h2', title), h('p.lead', lead), status, h('div', { style: 'height:10px' }), list, h('div.actions', h('button.primary', { type: 'button', onclick: close }, 'Done'))]);
      (async () => {
        try { await api('/m/' + ctx.id + '/x/scan', {}); } catch (e) { status.textContent = e.message; return; }
        let r = { running: true };
        for (let i = 0; i < 30 && r.running; i++) { await sleep(700); r = await api('/m/' + ctx.id + '/x/scan').catch(() => ({ running: false, found: [] })); }
        const found = r.found || [];
        status.textContent = found.length ? found.length + ' found.' : 'Nothing answers: check the wiring, 3.3 V and the pull-ups.';
        for (const x of found) list.appendChild(row(x, close));
      })();
    });
  }
  function i2cView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    ctx.cards.className = 'irrf';
    clear(ctx.cards);
    ctx.live13 = [];
    const scan = h('button', { type: 'button', disabled: !on || !st.bus_ok, onclick: () => i2cScan(ctx) }, icon('search'), 'Scan the bus');
    add(ctx.cards, [on && st.bus_problem ? banner('crit', 'alert', st.bus_problem) : null,
      h('div.grid.g2', modCard13(ctx, 'I2C bus', 'chip', ['sda', 'scl', 'khz'], null, ['sda', 'scl']), wiringCard('Wiring', I2C_WIRING, 'BME280/BMP280/BME680, SHT3x/SHT4x, AHT20, BH1750, VEML7700, SCD40/41, SGP40, INA219/INA226: datasheet maths, no extra library.', ctx.pins, 'i2c'))]);
    const devs = st.devices || [];
    const fields = objField(ctx, 'devices').item_fields || [];
    add(ctx.cards, section('Devices', scan, h('button.primary', { type: 'button', onclick: () => i2cSheet(ctx, { kind: 'bme280', address: '0x76' }, fields) }, icon('plus'), 'Add')));
    const g = h('div.grid.g3');
    if (!devs.length) g.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('thermo'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No device yet'), on ? 'Scan the bus: it lists what answers and suggests what each one is.' : 'Set SDA and SCL, switch it on, then scan.'));
    for (const x of devs) {
      g.appendChild(liveSlot13(ctx, () => ({ key: liveKey13(ctx, 'i2c.' + x.id),
        el: sensorCard13(ctx, 'i2c.' + x.id, x.name, (x.kind || '').toUpperCase() + ' at ' + x.address, () => i2cSheet(ctx, x, fields), () => deleteFromList(ctx, 'devices', x, 'ZIGMon loses this sensor.')) })));
    }
    ctx.cards.appendChild(g);
  }
  function i2cSheet(ctx, it, fields) {
    itemSheet13(it.id ? 'Edit ' + it.name : 'Add an I2C device', 'Its kind and address (Scan finds both), how often it is read and its corrections.', fields, it, async (out) => {
      const list = listOf(ctx, 'devices');
      const i = list.findIndex((x) => x.id === it.id);
      if (it.id && i >= 0) list[i] = out; else list.push(out);
      await saveList(ctx, 'devices', list, it.id ? 'Saved' : 'Added ' + out.name);
    });
  }
  function i2cScan(ctx) {
    const fields = objField(ctx, 'devices').item_fields || [];
    scanSheet(ctx, 'Scan the I2C bus', 'Every address from 0x08 to 0x77 is asked; the chip-id registers tell most kinds apart.', (x, close) => {
      const addBtn = x.suggest && !x.known ? h('button.small', { type: 'button', onclick: () => { close(); i2cSheet(ctx, { kind: x.suggest, address: x.hex, name: x.name }, fields); } }, icon('plus'), 'Add') : null;
      return h('div.item', h('div.cap-n.mono', x.hex), h('div', h('div.t', x.name || 'Not a sensor this firmware knows'), h('div.s', x.what || (x.candidates || []).join(', ') || '')),
        h('div.spacer'), x.known ? badge('added', 'info') : addBtn);
    });
  }
  function sensorCard13(ctx, eid, name, sub, onEdit, onDelete) {
    const st = ST(ctx, eid), a = st.attrs || {};
    const e = (ctx.d.entities || []).find((x) => x.id === eid) || { attrs: [] };
    const rows = (e.attrs || []).filter((x) => a[x.key] !== undefined).map((x) => h('div.q', h('span.dim', x.label), h('b', valueLine(a[x.key], x.unit))));
    const ok = st.available !== false;
    return h('div.card.ent',
      h('div.ent-head', h('div.ent-icon.' + (ok ? 'on' : 'off'), icon('thermo')), h('div', { style: 'min-width:0' }, h('div.ent-name', name), h('div.ent-sub', sub)), h('div.spacer'),
        ok ? badge(valueLine(st.value, e.unit), 'ok') : badge(st.problem_text || 'No reading', 'warn')),
      rows.length ? h('div.qgrid', rows) : null,
      h('div.ent-meta', h('span', a.last_seen ? 'read ' + ago(a.last_seen) : 'not read yet'), h('span.mono', eid)),
      h('div.ent-foot', h('div.spacer'), h('button.small.ghost', { type: 'button', onclick: onEdit }, icon('edit'), 'Edit'), h('button.small.ghost', { type: 'button', onclick: onDelete }, icon('trash'), 'Delete')));
  }
  function owView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    ctx.cards.className = 'irrf';
    clear(ctx.cards);
    ctx.live13 = [];
    const sens = st.sensors || [];
    const fields = objField(ctx, 'sensors').item_fields || [];
    const scan = h('button', { type: 'button', disabled: !on, onclick: () => scanSheet(ctx, 'Search the wire', 'Every ROM id on the 1-Wire bus (Maxim\'s search).', (x, close) =>
      h('div.item', h('div', h('div.t.mono', x.rom), h('div.s', x.ds18b20 ? 'DS18B20' : 'family 0x' + Number(x.family).toString(16))), h('div.spacer'),
        x.known ? badge(x.name || 'added', 'info') : h('button.small', { type: 'button', onclick: () => { close(); owSheet(ctx, { rom: x.rom, resolution: '12' }, fields); } }, icon('plus'), 'Add'))) }, icon('search'), 'Scan');
    add(ctx.cards, [on && st.problem ? banner('warn', 'alert', st.problem) : null,
      h('div.grid.g2', modCard13(ctx, '1-Wire', 'thermo', ['pin', 'interval_s'], null, ['pin']), wiringCard('Wiring', OW_WIRING, 'Up to ' + (st.max_items || 12) + ' sensors on one pin, each known by its ROM id.', ctx.pins, 'onewire'))]);
    add(ctx.cards, section('Sensors', scan, h('button.primary', { type: 'button', onclick: () => owSheet(ctx, { resolution: '12' }, fields) }, icon('plus'), 'Add')));
    const g = h('div.grid.g3');
    if (!sens.length) g.appendChild(h('div.empty', { style: 'grid-column:1/-1' }, icon('thermo'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No sensor yet'), 'Scan the wire and add the ROM ids it finds.'));
    for (const x of sens) {
      g.appendChild(liveSlot13(ctx, () => ({ key: liveKey13(ctx, 'onewire.' + x.id),
        el: sensorCard13(ctx, 'onewire.' + x.id, x.name, x.rom + ' · ' + x.resolution + ' bits', () => owSheet(ctx, x, fields), () => deleteFromList(ctx, 'sensors', x, 'ZIGMon loses this sensor.')) })));
    }
    ctx.cards.appendChild(g);
  }
  function owSheet(ctx, it, fields) {
    itemSheet13(it.id ? 'Edit ' + it.name : 'Add a DS18B20', 'Its ROM id (from a scan), a name, the resolution and an offset.', fields, it, async (out) => {
      const list = listOf(ctx, 'sensors');
      const i = list.findIndex((x) => x.id === it.id);
      if (it.id && i >= 0) list[i] = out; else list.push(out);
      await saveList(ctx, 'sensors', list, it.id ? 'Saved' : 'Added ' + out.name);
    });
  }

  // ---- Local rules --------------------------------------------------------------------------------------------------
  const TRIG_WORDS = { press: 'pressed', state: 'changes', above: 'rises above', below: 'falls below', time: 'at', offline: 'ZIGMon unreachable for' };
  const ACT_WORDS = { on: 'switch on', off: 'switch off', toggle: 'toggle', press: 'press', night: 'night light', full: 'full', lock: 'lock', unlock: 'unlock', open: 'open', led: 'Status LED' };
  function ruleSentence(r, ents) {
    const nm = (id) => { const e = ents.find((x) => x.id === id); return e ? e.name : id || '?'; };
    let when;
    if (r.trigger === 'press') when = nm(r.source) + ' is pressed' + (r.match && r.match !== 'any' ? ' (' + r.match + ')' : '');
    else if (r.trigger === 'state') when = nm(r.source) + ' becomes ' + (r.match === 'on' ? 'on' : r.match === 'off' ? 'off' : 'on or off');
    else if (r.trigger === 'above' || r.trigger === 'below') when = nm(r.source) + (r.attr ? ' ' + r.attr : '') + ' ' + TRIG_WORDS[r.trigger] + ' ' + r.threshold + (r.hysteresis ? ' (±' + r.hysteresis + ')' : '');
    else if (r.trigger === 'time') when = 'at ' + r.at + ', ' + r.days;
    else when = 'ZIGMon is unreachable for ' + r.offline_min + ' min';
    const then = r.action === 'led' ? 'the Status LED: ' + r.arg : ACT_WORDS[r.action] + ' ' + nm(r.target);
    return [h('b', 'When '), when, h('b', ' → '), then];
  }
  async function rulesLoad(ctx) {
    if (!ctx.ents) ctx.ents = (await api('/m/localrules/x/entities').catch(() => ({ entities: [] }))).entities || [];
    return ctx.ents;
  }
  function rulesView(ctx) {
    const d = ctx.d, st = d.settings || {}, on = !!st.enabled;
    ctx.cards.className = 'irrf';
    clear(ctx.cards);
    ctx.live13 = [];
    const rules = st.rules || [];
    add(ctx.cards, [
      st.allow_locks ? banner('warn', 'lock', h('b', 'Locks are allowed in local rules. '), 'A rule can lock, unlock or open a Yeelock with nobody asked - check each one.') : null,
      h('div.grid.g2', modCard13(ctx, 'Local rules', 'bolt', ['offline_s', 'allow_locks']),
        h('div.card', h('h2', icon('info'), 'On the gateway itself'), h('div.help', 'These rules run here, so they work while ZIGMon or the network is down. ZIGMon shows each rule as a switch (on = enabled), with how often it fired.'),
          h('div.gap'), kv([['ZIGMon now', st.zigmon_offline ? badge('Offline', 'warn') : badge('Online', 'ok')], ['Rules', rules.length + ' of ' + (st.max_items || 24)]])))]);
    add(ctx.cards, section('Rules', h('button.primary', { type: 'button', disabled: !on, onclick: () => ruleSheet(ctx, null) }, icon('plus'), 'Add a rule')));
    const list = h('div.list.rules13');
    if (!rules.length) list.appendChild(h('div.empty', icon('bolt'), h('div', { style: 'font-weight:600;color:var(--text);margin-bottom:4px' }, 'No rule yet'), 'For example: when the GPIO button is pressed, toggle the relay - also while ZIGMon is down.'));
    // (the names of the entities arrive once: the rows are drawn again with them, the rest of the page stays)
    for (const r of rules) list.appendChild(liveSlot13(ctx, () => ({ key: liveKey13(ctx, 'localrules.' + r.id) + '|' + (ctx.ents ? ctx.ents.length : -1), el: ruleRow13(ctx, r, ctx.ents || [], on) })));
    ctx.cards.appendChild(list);
    // (PROTOCOL.md 20) the fallback rules ZIGMon sent: read-only, apart from the user's own
    const fb = st.from_zigmon;
    if (fb) {
      const box = h('div.fb20');
      ctx.cards.appendChild(box);
      const drawFb = () => { clear(box); add(box, fallbackView(fb, ctx.ents || [])); };
      drawFb();
      ctx.live13.push(drawFb);
    }
    if (!ctx.ents) rulesLoad(ctx).then(() => { if (ctx.token === S.pageToken) for (const p of ctx.live13 || []) p(); });
  }
  // ---- (PROTOCOL.md 20) Fallback rules from ZIGMon: what ZIGMon translated for this gateway, read-only -----------------
  const FB_PRESS = { press: 'single press', double_press: 'double press', triple_press: 'triple press', long_press: 'long press', hold_press: 'hold' };
  const FB_OPS = { '>=': '≥', '<=': '≤', '==': '=', '!=': '≠', '>': '>', '<': '<' };
  const fbSpan = (s) => (s % 3600 === 0 ? s / 3600 + ' h' : s % 60 === 0 ? s / 60 + ' min' : s + ' s');
  // [when, then] in words: "Doorbell button: double press", "toggle Shelly plug 192.0.2.31"
  function fallbackWords(r, ents) {
    const nm = (id) => { const e = ents.find((x) => x.id === id); return e ? e.name : id || '?'; };
    const src = ents.find((x) => x.id === r.src) || {};
    const yesNo = r.on === 'cond' && !r.attr && r.op === '==' && (r.value === 0 || r.value === 1) && ['binary_sensor', 'switch', 'light'].includes(src.type);
    const BIN = { door: ['opens', 'closes'], window: ['opens', 'closes'], garage_door: ['opens', 'closes'], opening: ['opens', 'closes'],
      motion: ['sees motion', 'is clear'], occupancy: ['sees somebody', 'is clear'], moisture: ['gets wet', 'is dry'] };
    const when = r.on === 'press'
      ? nm(r.src) + ': ' + (r.press ? FB_PRESS[r.press] || r.press.replace(/_/g, ' ') : 'any press')
      : yesNo ? nm(r.src) + ' ' + (BIN[src.device_class] || ['turns on', 'turns off'])[r.value === 1 ? 0 : 1]
        : nm(r.src) + (r.attr ? ' ' + r.attr : '') + ' becomes ' + (FB_OPS[r.op] || r.op) + ' ' + r.value;
    const t = r.target || {};
    const what = t.shelly ? 'Shelly plug ' + t.shelly + (t.ch ? ' (switch ' + t.ch + ')' : '') : nm(t.entity);
    return [when, (r.do === 'toggle' ? 'toggle ' : 'switch ' + r.do + ' ') + what];
  }
  function fallbackView(fb, ents) {
    const rules = fb.rules || [];
    const state = rules.length ? (fb.active ? badge('Running: ZIGMon is offline', 'warn') : badge('Standing by', 'ok')) : badge('None', 'plain');
    const card = h('div.card.fb20-card', h('h2', icon('cloud'), h('span.fb20-h', 'Fallback rules from ZIGMon'), h('span.right', state)));
    if (!rules.length) {
      add(card, h('div.empty.fb20-empty', icon('cloud'), h('div.fb20-empty-t', 'None from ZIGMon'),
        h('div', fb.paired ? 'Switch on “Fallback rules from ZIGMon” for this gateway in ZIGMon (its Fallback section). ZIGMon then sends the rules and buttons this gateway can run on its own, and keeps them up to date.'
          : 'Pair this gateway with ZIGMon first: it sends them once “Fallback rules from ZIGMon” is on for it.')));
      return [card];
    }
    add(card, h('div.help.fb20-help', 'Made by ZIGMon from its own rules and buttons - read-only here, change them in ZIGMon. They run only after ZIGMon has been unreachable for '
      + fbSpan(fb.grace_s || 60) + ' and stop the moment it is back. Your own rules above are not touched.'));
    if (fb.stored === false) add(card, banner('warn', 'warn', h('b', 'In memory only. '), 'The settings storage is full: after a restart they are gone until ZIGMon sends them again.'));
    add(card, h('div.fb20-meta',
      h('span', h('b', rules.length + ' of ' + (fb.max || 32)), ' rules'),
      h('span', 'received ', h('b', fb.received_at ? fmtWhen13(fb.received_at) : 'since this start')),
      h('span', 'ZIGMon away ', h('b', (fb.outages || 0) + '×'), ' since this start')));
    const list = h('div.list.fb20-list');
    for (const r of rules) {
      const tags = [];
      if (r.wait_s) tags.push(badge('waits ' + fbSpan(r.wait_s), 'info'));
      if (r.cooldown_s) tags.push(badge('cooldown ' + fbSpan(r.cooldown_s), 'plain'));
      if ((r.target || {}).shelly) tags.push(badge('over the LAN', 'plain'));
      const w = fallbackWords(r, ents);
      list.appendChild(h('div.item.fb20-item', h('span.fb20-ic', icon(r.on === 'press' ? 'bolt' : 'gauge')),
        h('div.fb20-t', h('div.t', w[0]), h('div.s', h('span.fb20-then', '→ '), w[1])),
        tags.length ? h('div.fb20-tags', tags) : null));
    }
    add(card, list);
    const fired = fb.fired || [];
    if (fired.length) {
      add(card, h('div.fb20-log', h('div.fb20-log-h', 'Done while ZIGMon was away'),
        fired.slice().reverse().map((f) => h('div.fb20-log-r', h('span', { class: 'dotc ' + (f.ok ? 'ok' : 'crit') }),
          h('span.fb20-log-w', (f.at ? fmtWhen13(f.at) : 'before the clock was set')),
          h('span.fb20-log-m', (() => {
            const r = rules.find((x) => x.id === f.rule);
            const w = r ? fallbackWords(r, ents) : [f.name, f.do + ' ' + f.target];
            return w[0] + ' → ' + w[1] + (f.ok ? '' : ': ' + (f.msg || 'failed'));
          })())))));
    }
    return [card];
  }
  // One rule's row: its switch and how often it fired follow the state of localrules.<id> (attrs count, fired_at).
  function ruleRow13(ctx, r0, ents, on) {
    const s = ST(ctx, 'localrules.' + r0.id), a = s.attrs || {};
    const r = Object.assign({}, r0, s.value === undefined ? {} : { enabled: s.value === 'on' || s.value === true },
      a.count === undefined ? {} : { count: a.count }, a.fired_at === undefined ? {} : { fired_at: a.fired_at });
    {
      const t = h('input.toggle', { type: 'checkbox', checked: r.enabled !== false, disabled: !on, 'aria-label': r.name + ' enabled' });
      t.addEventListener('change', () => withBusy(null, async () => { await api('/command', { entity: 'localrules.' + r.id, action: t.checked ? 'on' : 'off' }); toast(r.name + (t.checked ? ' enabled' : ' disabled'), 'ok'); }));
      const run = h('button.small.ghost', { type: 'button', disabled: !on, title: 'Run its action now' }, icon('play'), 'Run');
      run.addEventListener('click', () => withBusy(run, async () => { const x = await api('/m/localrules/x/run', { id: r.id }); toast(x.msg || 'Done', x.ok ? 'ok' : 'crit'); }));
      return h('div.item.rule13', t,
        h('div', { style: 'min-width:0;flex:1' }, h('div.t', r.name, r.when === 'offline' ? h('span', { style: 'margin-left:8px' }, badge('only while ZIGMon is offline', 'info')) : null), h('div.s', ruleSentence(r, ents)),
          h('div.s.dim', r.count ? 'fired ' + r.count + ' time' + (r.count === 1 ? '' : 's') + ', last ' + fmtWhen13(r.fired_at) : 'not fired yet', r.cooldown_s ? ' · cooldown ' + r.cooldown_s + ' s' : '')),
        h('div.row.rule-acts', run, h('button.small.ghost', { type: 'button', onclick: () => ruleSheet(ctx, r0) }, icon('edit'), 'Edit'),
          h('button.small.ghost', { type: 'button', onclick: () => deleteFromList(ctx, 'rules', r0, 'The rule is forgotten.') }, icon('trash'), 'Delete')));
    }
  }
  // The editor: what happens (a picker of the gateway's own entities), then what is done.
  async function ruleSheet(ctx, r) {
    const ents = await rulesLoad(ctx);
    const allowLocks = !!(ctx.d.settings || {}).allow_locks;
    const it = Object.assign({ enabled: true, trigger: 'press', match: 'any', action: 'toggle', when: 'always', cooldown_s: 2, hysteresis: 0.5, at: '07:00', days: 'daily', offline_min: 5 }, r || {});
    openSheet((p, close) => {
      const body = h('div.pair-grid.item13');
      const name = textIn(it.name || '', { maxlength: 32 });
      const pick = (types, value, act) => {
        const s = h('select', h('option', { value: '' }, '- choose -'), ents.filter((e) => types.includes(e.type) && (!act || (e.actions || []).some((a) => act.includes(a)))).map((e) => h('option', { value: e.id }, e.name + ' (' + e.id + ')')));
        s.value = value || '';
        return s;
      };
      const st = {};
      const draw = () => {
        clear(body);
        add(body, fld('Name', name));
        const trig = h('select', Object.entries({ press: 'A button is pressed', state: 'A sensor or switch changes', above: 'A value rises above', below: 'A value falls below', time: 'At a time of day', offline: 'ZIGMon is unreachable' }).map(([v, l]) => h('option', { value: v }, l)));
        trig.value = it.trigger;
        trig.onchange = () => { it.trigger = trig.value; draw(); };
        add(body, fld('When', trig));
        if (it.trigger === 'press') {
          st.source = pick(['binary_sensor', 'button', 'sensor'], it.source);
          st.match = h('select', [['any', 'Any press'], ['single', 'Single'], ['double', 'Double'], ['long', 'Long']].map(([v, l]) => h('option', { value: v }, l)));
          st.match.value = ['single', 'double', 'long'].includes(it.match) ? it.match : 'any';
          add(body, [fld('Button', st.source, 'A GPIO button (its presses), a BLE button.'), fld('Press', st.match)]);
          const learn = h('button.small', { type: 'button' }, icon('search'), 'Press it now');
          learn.addEventListener('click', () => withBusy(learn, async () => {
            const before = (await api('/m/localrules/x/events')).last || 0;
            for (let i = 0; i < 20; i++) {
              await sleep(500);
              const ev = await api('/m/localrules/x/events');
              const n = (ev.events || []).filter((x) => x.seq > before && ['single', 'double', 'long', 'triple', 'press'].includes(x.kind)).pop();
              if (n) { it.source = n.entity; it.match = ['single', 'double', 'long'].includes(n.kind) ? n.kind : 'any'; draw(); return toast('Heard ' + n.entity + ' (' + n.kind + ')', 'ok'); }
            }
            toast('Nothing pressed in 10 s', 'crit');
          }));
          add(body, h('div.field.wide', learn, h('div.help', 'Press the button within 10 s: it is picked with its press type.')));
        } else if (it.trigger === 'state') {
          st.source = pick(['binary_sensor', 'switch', 'lock', 'light'], it.source);
          st.match = h('select', [['any', 'On or off'], ['on', 'On / open / true'], ['off', 'Off / closed / false']].map(([v, l]) => h('option', { value: v }, l)));
          st.match.value = ['on', 'off'].includes(it.match) ? it.match : 'any';
          add(body, [fld('Sensor or switch', st.source), fld('Becomes', st.match)]);
        } else if (it.trigger === 'above' || it.trigger === 'below') {
          st.source = pick(['sensor', 'number', 'climate'], it.source);
          const e = ents.find((x) => x.id === it.source);
          st.attr = h('select', h('option', { value: '' }, 'its value'), ((e || {}).attrs || []).map((k) => h('option', { value: k }, k)));
          st.attr.value = it.attr || '';
          st.source.onchange = () => { it.source = st.source.value; it.attr = ''; draw(); };
          st.threshold = h('input', { type: 'number', step: 'any', inputmode: 'decimal', value: it.threshold !== undefined ? it.threshold : '' });
          st.hysteresis = h('input', { type: 'number', step: 'any', min: 0, inputmode: 'decimal', value: it.hysteresis });
          add(body, [fld('Sensor', st.source), fld('Value', st.attr), fld('Threshold', st.threshold), fld('Hysteresis', st.hysteresis, 'It fires again only after coming back this far.')]);
        } else if (it.trigger === 'time') {
          st.at = h('input', { type: 'time', value: it.at });
          st.days = h('select', [['daily', 'Every day'], ['weekdays', 'Weekdays'], ['weekend', 'Weekend'], ['mon', 'Mondays'], ['sun', 'Sundays']].map(([v, l]) => h('option', { value: v }, l)));
          st.days.value = it.days;
          if (!st.days.value) { st.days.appendChild(h('option', { value: it.days }, it.days)); st.days.value = it.days; }
          add(body, [fld('At', st.at, 'Local time: it needs the clock (NTP).'), fld('Days', st.days)]);
        } else {
          st.offline = h('input', { type: 'number', min: 1, max: 1440, value: it.offline_min });
          add(body, fld('For (min)', st.offline));
        }
        const act = h('select', Object.entries(ACT_WORDS).filter(([v]) => allowLocks || !['lock', 'unlock', 'open'].includes(v)).map(([v, l]) => h('option', { value: v }, cap(l))));
        act.value = it.action;
        act.onchange = () => { it.action = act.value; draw(); };
        add(body, fld('Then', act));
        if (it.action === 'led') {
          st.arg = h('select', ['identify', 'off', 'status', 'white', 'red', 'green', 'blue', 'yellow', 'cyan', 'magenta', 'orange'].map((v) => h('option', { value: v }, cap(v))));
          st.arg.value = it.arg || 'identify';
          add(body, fld('LED', st.arg));
        } else {
          const types = { on: ['switch', 'light'], off: ['switch', 'light'], toggle: ['switch', 'light'], press: ['button'], night: ['light'], full: ['light'], lock: ['lock'], unlock: ['lock'], open: ['lock'] }[it.action] || ['switch'];
          st.target = pick(types, it.target, [it.action === 'toggle' ? 'on' : it.action]);
          add(body, fld('Target', st.target, it.action === 'press' ? 'A learned IR or 433 MHz code.' : null));
        }
        st.when = h('select', h('option', { value: 'always' }, 'Always'), h('option', { value: 'offline' }, 'Only while ZIGMon is offline'));
        st.when.value = it.when;
        st.cool = h('input', { type: 'number', min: 0, max: 65535, value: it.cooldown_s });
        add(body, [fld('Runs', st.when), fld('Cooldown (s)', st.cool, 'At most once in this time.')]);
        if (['lock', 'unlock', 'open'].includes(it.action)) add(body, h('div.wide', banner('warn', 'lock', 'This rule moves a lock with nobody asked.')));
        // what was chosen stays when the form is drawn again (another trigger or action)
        const keep = { source: 'source', match: 'match', target: 'target', arg: 'arg', when: 'when', cool: 'cooldown_s', threshold: 'threshold', hysteresis: 'hysteresis', at: 'at', days: 'days', offline: 'offline_min' };
        for (const k in keep) if (st[k] && !st[k].onchange) st[k].addEventListener('change', () => { it[keep[k]] = st[k].value; });
      };
      const read = () => {
        const out = Object.assign({}, r || {}, { name: name.value.trim(), trigger: it.trigger, action: it.action, enabled: it.enabled !== false });
        if (!out.name) throw new Error('Name: required');
        if (st.source && ['press', 'state', 'above', 'below'].includes(it.trigger)) { out.source = st.source.value; if (!out.source) throw new Error('Choose what it watches'); }
        if (st.match && ['press', 'state'].includes(it.trigger)) out.match = st.match.value;
        if (it.trigger === 'above' || it.trigger === 'below') { out.attr = st.attr.value; out.threshold = Number(st.threshold.value); out.hysteresis = Number(st.hysteresis.value || 0); if (st.threshold.value === '') throw new Error('Threshold: a number'); }
        if (it.trigger === 'time') { out.at = st.at.value; out.days = st.days.value; }
        if (it.trigger === 'offline') out.offline_min = Number(st.offline.value);
        if (it.action === 'led') out.arg = st.arg.value; else { out.target = st.target.value; if (!out.target) throw new Error('Choose the target'); }
        out.when = st.when.value;
        out.cooldown_s = Number(st.cool.value || 0);
        return out;
      };
      const save = h('button.primary', { type: 'button' }, r ? 'Save' : 'Add');
      save.addEventListener('click', () => {
        let out;
        try { out = read(); } catch (e) { return toast(e.message, 'crit'); }
        withBusy(save, async () => {
          const list = listOf(ctx, 'rules');
          const i = r ? list.findIndex((x) => x.id === r.id) : -1;
          if (i >= 0) list[i] = out; else list.push(out);
          await saveList(ctx, 'rules', list, r ? 'Saved' : 'Added ' + out.name);
          close();
        });
      });
      add(p, [h('h2', r ? 'Edit ' + r.name : 'A new rule'), h('p.lead', 'When something happens on the gateway, do something on the gateway.'), body,
        h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), save)]);
      draw();
    });
  }

  // ---- Wi-Fi: more networks -----------------------------------------------------------------------------------------
  const hint13 = (m) => { const x = /\(\.\.(.{1,2})\)/.exec(m || ''); return x ? 'set ••' + x[1] : /^set/.test(m || '') ? 'set' : 'not set'; };
  async function wifiNetsCard(page) {
    let n;
    try { n = await api('/wifi/nets'); } catch (e) { return; }
    const s = n.settings || {};
    const rows = [];
    for (let i = 2; i <= 5; i++) {
      const ssid = textIn(s['net' + i + '_ssid'] || '', { maxlength: 32, 'aria-label': 'Network ' + i + ' name' });
      const pw = h('input', { type: 'password', autocomplete: 'new-password', maxlength: 63, placeholder: s['net' + i + '_ssid'] ? 'unchanged (' + hint13(s['net' + i + '_password']) + ')' : 'password', 'aria-label': 'Network ' + i + ' password' });
      const pr = numIn(s['net' + i + '_priority'] || i, 1, 5, { 'aria-label': 'Network ' + i + ' priority' });
      rows.push({ i, ssid, pw, pr });
    }
    const mp = numIn(s.main_priority || 1, 1, 5, { 'aria-label': 'Network 1 priority' });
    const sb = h('input.toggle', { type: 'checkbox', checked: s.switch_back !== false });
    const sbm = numIn(s.switch_back_min || 5, 1, 1440);
    const state = {};
    for (const x of n.networks || []) state[x.n] = x;
    const stBadge = (k) => { const x = state[k]; if (!x) return null; return x.current ? badge('joined', 'ok') : x.joining ? badge('joining', 'info') : x.fails ? badge('failed ' + x.fails + 'x' + (x.retry_in ? ', again in ' + x.retry_in + ' s' : ''), 'warn') : null; };
    const save = h('button.primary', { type: 'button' }, 'Save networks');
    save.addEventListener('click', () => withBusy(save, async () => {
      const v = { main_priority: Number(mp.value) || 1, switch_back: sb.checked, switch_back_min: Number(sbm.value) || 5 };
      for (const r of rows) { v['net' + r.i + '_ssid'] = r.ssid.value.trim(); v['net' + r.i + '_priority'] = Number(r.pr.value) || r.i; if (r.pw.value) v['net' + r.i + '_password'] = r.pw.value; }
      await api('/wifi/nets', v);
      toast('Saved: the gateway falls back to these', 'ok');
      render();
    }));
    const table = h('div.nets13',
      h('div.net13.head', h('span', '#'), h('span', 'Network'), h('span', 'Password'), h('span', 'Priority'), h('span')),
      h('div.net13', h('span.mono', '1'), h('span', (state[1] || {}).ssid || 'the network above'), h('span.dim', 'on the card above'), mp, stBadge(1)),
      rows.map((r) => h('div.net13', h('span.mono', String(r.i)), r.ssid, r.pw, r.pr, stBadge(r.i))));
    add(page, [section('More networks'), h('div.card',
      h('h2', icon('wifi'), 'Fallback networks', h('span.right', n.active ? badge((n.networks || []).length + ' networks', 'info') : badge('none', 'plain'))),
      h('div.help', { style: 'margin-bottom:10px' }, 'Up to four more networks. When the gateway cannot join one within 20 s it tries the next by priority (1 = preferred); a fallback always uses DHCP. Passwords are write-only.'),
      table, h('div.form-grid', switchFld(sb, 'Switch back', 'On a fallback, look for a more preferred network and go back to it.'), fld('Look every (min)', sbm)),
      foot(save))]);
  }

  // ---- System: health and the backup ---------------------------------------------------------------------------------
  async function healthCard() {
    let x;
    try { x = await api('/recovery'); } catch (e) { return null; }
    const s = x.settings || {};
    const wk = h('input.toggle', { type: 'checkbox', checked: !!s.weekly_reboot });
    const days = h('select', [['sun', 'Sundays'], ['mon', 'Mondays'], ['sat', 'Saturdays'], ['daily', 'Every day'], ['weekdays', 'Weekdays'], ['weekend', 'Weekends']].map(([v, l]) => h('option', { value: v }, l)));
    days.value = s.reboot_days || 'sun';
    if (!days.value) { days.appendChild(h('option', { value: s.reboot_days }, s.reboot_days)); days.value = s.reboot_days; }
    const at = h('input', { type: 'time', value: s.reboot_at || '04:00' });
    const wd = segmented([['off', 'Off'], ['network', 'No network'], ['zigmon', 'No ZIGMon']], s.watchdog || 'off');
    const wdm = numIn(s.watchdog_min || 30, 5, 1440);
    const save = h('button.primary', { type: 'button' }, 'Save');
    save.addEventListener('click', () => withBusy(save, async () => {
      await api('/recovery', { weekly_reboot: wk.checked, reboot_days: days.value, reboot_at: at.value, watchdog: wd.value, watchdog_min: Number(wdm.value) || 30 });
      toast('Saved', 'ok');
    }));
    return h('div.card', h('h2', icon('shield'), 'Restarts and recovery', h('span.right', x.safe_mode ? badge('Safe mode', 'crit') : null)),
      switchFld(wk, 'Weekly reboot', 'Off by default. It needs the clock (NTP).'), h('div.inline', fld('On', days), fld('At', at)),
      h('div.field', h('span.lbl', 'Connectivity watchdog'), wd.el, h('div.help', 'Restarts the gateway when that has been missing this long; the wait doubles after each restart that did not help (up to a day).')),
      fld('After (min)', wdm),
      kv([['Last reset', x.last_reset], ['Early crashes in a row', String(x.early_crashes || 0)], ['Watchdog', x.watchdog_missing_s ? 'missing for ' + dur(x.watchdog_missing_s) : '']]),
      foot(save));
  }
  function download13(name, text) {
    const a = h('a', { href: URL.createObjectURL(new Blob([text], { type: 'application/json' })), download: name });
    document.body.appendChild(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
  }
  async function backupCard(s) {
    const info = await api('/backup/info').catch(() => ({}));
    const sec = h('input.toggle', { type: 'checkbox' });
    const pass = h('input', { type: 'password', autocomplete: 'new-password', placeholder: '8+ characters', disabled: true });
    const pass2 = h('input', { type: 'password', autocomplete: 'new-password', disabled: true });
    sec.addEventListener('change', () => { pass.disabled = pass2.disabled = !sec.checked; if (sec.checked) pass.focus(); });
    const dl = h('button.primary', { type: 'button' }, icon('disk'), 'Download a backup');
    dl.addEventListener('click', () => withBusy(dl, async () => {
      if (sec.checked && pass.value !== pass2.value) throw new Error('The passphrases differ');
      if (sec.checked && pass.value.length < 8) throw new Error('The passphrase: 8 characters or more');
      const r = await fetch('/api/backup/export', { method: 'POST', credentials: 'same-origin', cache: 'no-store', headers: { 'Content-Type': 'application/json', 'X-Gw-Csrf': S.csrf || '1' },
        body: JSON.stringify(sec.checked ? { secrets: true, passphrase: pass.value } : { secrets: false }) });
      const text = await r.text();
      if (!r.ok) { let m = 'HTTP ' + r.status; try { m = JSON.parse(text).error || m; } catch (e) { /* not JSON */ } throw new Error(m); }
      pass.value = pass2.value = '';
      download13('zigmon-gw-' + (s.hostname || s.id) + '-' + new Date().toISOString().slice(0, 10) + (sec.checked ? '-sealed' : '') + '.json', text);
      toast('Backup downloaded', 'ok');
    }));
    // (1.6.1) every secret unencrypted, readable: the admin password again and "plaintext" typed
    const px = h('button.danger', { type: 'button' }, icon('alert'), 'Export in plain text...');
    px.addEventListener('click', () => openSheet((p, close) => {
      const pw = h('input', { type: 'password', autocomplete: 'current-password' });
      const cf = h('input', { type: 'text', autocomplete: 'off', placeholder: 'plaintext', spellcheck: 'false' });
      const go = h('button.danger', { type: 'button', disabled: true }, icon('disk'), 'Download unencrypted');
      const ready = () => { go.disabled = !pw.value || cf.value.trim() !== 'plaintext'; };
      pw.addEventListener('input', ready);
      cf.addEventListener('input', ready);
      go.addEventListener('click', () => withBusy(go, async () => {
        const r = await fetch('/api/backup/export', { method: 'POST', credentials: 'same-origin', cache: 'no-store',
          headers: { 'Content-Type': 'application/json', 'X-Gw-Csrf': S.csrf || '1' },
          body: JSON.stringify({ plain: true, password: pw.value, confirm: cf.value.trim() }) });
        const text = await r.text();
        pw.value = '';
        if (!r.ok) { let m = 'HTTP ' + r.status; try { m = JSON.parse(text).error || m; } catch (e) { /* not JSON */ } throw new Error(m); }
        download13('zigmon-gw-' + (s.hostname || s.id) + '-' + new Date().toISOString().slice(0, 10) + '-PLAINTEXT.json', text);
        toast('Plain export downloaded - keep it safe', 'warn');
        close();
      }));
      p.appendChild(h('h2', icon('alert'), 'Export in plain text'));
      p.appendChild(h('p.lead', 'The whole configuration in one file, every secret readable.'));
      p.appendChild(banner('warn', 'alert', 'The file holds every password and key of this gateway unencrypted - Wi-Fi, the ZIGMon pairing, '
        + 'every lock\'s keys - and each module\'s keys in words. Whoever has it can join the Wi-Fi, pair with the gateway and open '
        + 'the locks. Keep it safe; delete it when done. A restore takes it as it takes a sealed backup.'));
      p.appendChild(h('div.gap'));
      p.appendChild(fld('Admin password', pw));
      p.appendChild(fld('Type plaintext to confirm', cf));
      p.appendChild(h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go));
      pw.focus();
    }));
    const file = h('input', { type: 'file', accept: '.json,application/json', hidden: true });
    const rs = h('button', { type: 'button', onclick: () => file.click() }, icon('upload'), 'Restore from a file...');
    file.addEventListener('change', () => { if (file.files[0]) restoreFlow(file.files[0]); file.value = ''; });
    return h('div.card', h('h2', icon('disk'), 'Backup and restore'),
      h('div.help', 'Every setting of the gateway and its modules: locks, sensors, tags, learned IR and 433 MHz codes, lamps, rules, pins. The TLS key is never in it (new hardware makes its own).'),
      h('div.gap'), switchFld(sec, 'Include the secrets', 'Wi-Fi passwords, the admin password, the ZIGMon pairing, the lock keys - sealed with a passphrase (AES-256-GCM).'),
      pwPair({ a: pass, b: pass2, label: 'Passphrase', label2: 'Repeat the passphrase' }).el,   // (1.15.3) the shared pair
      kv([['Settings', String(info.entries || '-')], ['Config hash', info.config_hash ? h('span.mono', info.config_hash.slice(0, 16) + '…') : '']]),
      h('div.card-foot', file, rs, px, dl));
  }
  async function restoreFlow(f) {
    if (f.size > 128 * 1024) return toast('Not a gateway backup (too large)', 'crit');
    const buf = new Uint8Array(await f.arrayBuffer());
    try { const j = JSON.parse(new TextDecoder().decode(buf)); if (j.zgw_backup !== 1) throw new Error(); } catch (e) { return toast('Not a gateway backup', 'crit'); }
    for (let off = 0; off < buf.length || off === 0; off += 8192) {
      const r = await rawPost('/backup/chunk?offset=' + off, buf.slice(off, off + 8192));
      if (r.status !== 200) return toast((r.body && r.body.error) || 'upload failed', 'crit');
      if (off + 8192 >= buf.length) break;
    }
    let pv = await api('/backup/preview', {}).catch((e) => { fail(e); return null; });
    if (!pv) return;
    openSheet((p, close) => {
      const pass = h('input', { type: 'password', autocomplete: 'off', placeholder: 'the backup\'s passphrase' });
      const list = h('div.list.preview13');
      const boxes = {};
      const typed = textIn('', { placeholder: 'restore', 'aria-label': 'type restore' });
      const go = h('button.danger', { type: 'button' }, 'Restore and restart');
      const draw = () => {
        clear(list);
        for (const s of pv.sections || []) {
          const d = s.diff || {};
          const cb = boxes[s.id] || (boxes[s.id] = h('input', { type: 'checkbox', checked: s.here !== false && !s.flagged && !s.pairing }));
          cb.disabled = s.here === false || (s.pairing && pv.secrets !== 'open');
          const bad = (s.pins || []).filter((x) => x.problem);
          add(list, h('label.item.pick', cb, h('div', { style: 'min-width:0;flex:1' }, h('div.t', s.title),
            h('div.s', s.pairing ? (pv.secrets === 'open' ? 'Takes over the old gateway\'s pairing (ZIGMon keeps talking to it with the old key; it shows a new certificate)' : 'Sealed: give the passphrase')
              : s.here === false ? 'Its module is not in this firmware' : (s.changes ? s.changes + ' change' + (s.changes === 1 ? '' : 's') : 'the same as now') + ' · ' + s.entries + ' setting' + (s.entries === 1 ? '' : 's') + (s.secrets ? ' + ' + s.secrets + ' secret' + (s.secrets === 1 ? '' : 's') : '')),
            bad.length ? h('div.s', { style: 'color:var(--warn)' }, 'Pins not on this board: ' + bad.map((x) => 'GPIO ' + x.pin + ' (' + x.role + ': ' + x.problem + ')').join('; ') + ' - the module stays off until they are changed') : null),
          s.pairing ? null : s.changes ? badge(d.changed + ' changed, ' + d.new + ' new' + (d.gone ? ', ' + d.gone + ' removed' : ''), 'info') : badge('same', 'plain')));
        }
      };
      const open = h('button', { type: 'button' }, icon('key'), 'Open the secrets');
      open.addEventListener('click', () => withBusy(open, async () => {
        pv = await api('/backup/preview', { passphrase: pass.value });
        if (pv.secrets === 'wrong') toast('Wrong passphrase', 'crit'); else toast('Secrets opened', 'ok');
        draw();
      }));
      go.addEventListener('click', () => withBusy(go, async () => {
        if (typed.value.trim() !== 'restore') throw new Error('Type restore to confirm');
        const sections = Object.keys(boxes).filter((k) => boxes[k].checked && !boxes[k].disabled);
        if (!sections.length) throw new Error('Choose at least one section');
        await api('/backup/apply', { sections, passphrase: pass.value, confirm: 'restore' });
        close();
        awaitReboot('The backup is restored; the gateway restarts with it.', 'Restore', '#/system');
      }));
      const src = pv.source || {};
      add(p, [h('h2', 'Restore a backup'),
        h('p.lead', 'Of ', h('b', src.name || src.id), ' (' + (src.board || 'generic') + ', firmware ' + (src.fw || '?') + '), made ' + fmtWhen13(src.created) + '. ',
          pv.same_gateway ? 'This gateway.' : 'Another gateway: its pins and its network settings come along.'),
        !pv.same_board ? banner('warn', 'alert', 'Another board profile (' + src.board + ' to ' + pv.board + '): pins this board does not have are flagged below.') : null,
        pv.plain ? banner('warn', 'alert', 'A plain (unencrypted) export: its secrets need no passphrase. Delete the file when the restore is done.')
          : pv.secrets !== 'none' ? h('div.inline', fld('Passphrase', pass), h('div.field', h('span', ' '), open)) : h('div.help', 'This backup has no secrets: the gateway keeps its own Wi-Fi password, admin password and lock keys.'),
        list, fld('Type restore to confirm', typed), h('div.actions', h('button', { type: 'button', onclick: () => { api('/backup/clear', {}).catch(() => {}); close(); } }, 'Cancel'), go)]);
      draw();
    });
  }
  async function systemExtras13(page, s) {
    const [hc, bc] = await Promise.all([healthCard(), backupCard(s)]);
    add(page, [section('Recovery'), h('div.grid.g2', bc, hc)]);
    if (s.host) {   // (Pi)
      await piHelperCard(page);
      await piSshCard(page);
    }
  }
  // (Pi, helper 3) the root helper and the system files (its units, the first start reader, the BlueZ policy): an
  // update over the air carries them and the helper puts them in place after checking the program's signature itself.
  // A helper from before that cannot: then the one step by hand, with the exact command to copy.
  async function piHelperCard(page) {
    const box = h('div');
    add(page, [section('Root helper and system files'), box]);
    const words = {
      current: ['In place', 'ok'], updated: ['Updated', 'ok'], newer: ['Newer than this firmware', 'ok'], checking: ['Checking...', 'info'],
      failed: ['Not updated', 'warn'], old: ['Needs one step by hand', 'crit'], none: ['No helper', 'crit'], unknown: ['Not checked yet', 'info'],
    };
    const draw = (st) => {
      clear(box);
      let [txt, kind] = words[st.state] || [st.state || '?', 'info'];
      // (1.15.3) the helper is current and only this program came without a signed firmware.json (from a file, or an
      // older ZIGMon): nothing is wrong and nothing is to do - the other system files come with the next update
      const waitsNext = st.state === 'failed' && st.helper > 0 && st.helper >= st.bundled && /no signed firmware\.json/i.test(st.error || '');
      if (waitsNext) [txt, kind] = ['Helper in place', 'ok'];
      const again = h('button', { type: 'button' }, icon('refresh'), 'Check again');
      again.addEventListener('click', () => withBusy(again, async () => {
        draw(await api('/system/helper', {}));
        toast('Checked', 'ok');
      }));
      const card = h('div.card', h('h2', icon('shield'), 'Root helper', h('span.right', badge(txt, kind))),
        kv([['Running helper', st.helper > 0 ? 'version ' + st.helper : st.helper === -1 ? 'none answered' : 'not asked yet'],
          ['This firmware carries', 'helper ' + st.bundled],
          ['Program', st.slot === 'base' ? 'the installed one' : st.slot ? 'update slot ' + st.slot : ''],
          ['Taken from', st.from || ''],
          ['Changed last time', (st.changed || []).join(', ')],
          ['Checked', st.at ? new Date(st.at * 1000).toLocaleString() : '']]),
        waitsNext ? banner('info', 'info', h('b', 'Nothing to do. '), 'The helper is current; the other system files (its units, the first start reader, the Bluetooth policy) come with the next update from ZIGMon 5.93.2 or later - this program came without the signed list they are checked against (an update from a file, or from an older ZIGMon).')
          : st.error && st.state !== 'old' ? banner(kind === 'crit' ? 'crit' : 'warn', 'alert', st.error) : null,
        h('div.help', 'An update over the air brings the helper, its systemd units, the first start reader and the Bluetooth policy too; root takes them only from a program whose firmware.json is signed by the ZIGMon release key.'),
        foot(again));
      add(box, card);
      if (st.command) {
        const cmd = h('pre.efr-snip', st.command);
        const copy = h('button', { type: 'button', onclick: () => copyText(st.command, 'The command') }, icon('copy'), 'Copy');
        add(box, h('div.card', h('h2', icon('alert'), 'Once by hand'),
          banner('warn', 'alert', st.error || 'The root helper is older than this firmware.'),
          h('div.help', 'Log in to the Pi over SSH (or its USB console) and run this once. It puts the new helper in place from where this gateway gets its updates and restarts the gateway, which then puts the rest of the system files in by itself. From then on every update does it alone.'),
          cmd, foot(copy)));
      }
    };
    let st = await api('/system/helper').catch((e) => ({ state: 'failed', error: e.message }));
    draw(st);
    if (st.state === 'unknown' || st.state === 'checking') setTimeout(async () => { st = await api('/system/helper').catch(() => st); draw(st); }, 20000);
  }
  // (Pi) SSH and the Pi's own users: on/off, password and root login, the people's accounts with sudo and their SSH
  // keys, root's password. Every change asks for the admin password again; the root helper checks it all once more
  // (sshd -t before sshd takes a new setting; root and zigmon-gw untouchable; the last sudo user stays).
  async function piSshCard(page) {
    const box = h('div');
    add(page, [section('SSH and users'), box]);
    let st = await api('/system/ssh').catch((e) => ({ error: e.message }));
    const askPw = (title, text) => new Promise((resolve) => {
      openSheet((p, close) => {
        const pw = h('input', { type: 'password', autocomplete: 'current-password' });
        const go = h('button.primary', { type: 'submit' }, icon('check'), 'Apply');
        const f = h('form', h('label.field', h('span', 'Admin password (this gateway\'s)'), pw),
          h('div.actions', h('button', { type: 'button', onclick: () => { close(); resolve(null); } }, 'Cancel'), go));
        f.addEventListener('submit', (e) => { e.preventDefault(); close(); resolve(pw.value); });
        add(p, [h('h2', title), text ? banner('warn', 'alert', text) : null, f]);
        setTimeout(() => pw.focus(), 0);
      });
    });
    // true when it was done (the admin password given and the helper took it)
    const act = async (action, args, title, warn, btn) => {
      const pw = await askPw(title, warn);
      if (pw === null) return false;
      let done = false;
      const run = async () => { st = await api('/system/ssh', { action, args, password: pw }); toast('Done', 'ok'); done = true; draw(); };
      if (btn) await withBusy(btn, run); else await run().catch(fail);
      return done;
    };
    let qText = '';
    const draw = () => {
      clear(box);
      if (st.error) { add(box, banner('crit', 'alert', h('b', 'SSH and users: '), st.error)); return; }
      const users = st.users || [];
      const sudoKeys = users.some((u) => u.sudo && (u.keys || []).length);
      // SSH itself, password and root login
      const sshSw = h('input.toggle', { type: 'checkbox', checked: !!st.enabled });
      sshSw.addEventListener('change', () => act('ssh-enable', { on: sshSw.checked }, sshSw.checked ? 'Switch SSH on?' : 'Switch SSH off?',
        sshSw.checked ? 'Anyone on your network can then try to log in: keep passwords long, or use keys only.' : 'Logging in over the network stops; the web UI and the USB console stay.').then(draw));
      const pwSw = h('input.toggle', { type: 'checkbox', checked: !!st.password_auth });
      pwSw.addEventListener('change', () => act('sshd-config', { password_auth: pwSw.checked, root_login: st.root_login }, pwSw.checked ? 'Allow logging in with a password?' : 'Keys only?',
        pwSw.checked ? 'Passwords can be guessed: keys are safer.' : (sudoKeys ? 'Only the users\' SSH keys log in from now on.' : 'No user with sudo has an SSH key: you could lock yourself out (the USB console still works). Add a key first.')).then(draw));
      const root = h('select', [['no', 'No'], ['prohibit-password', 'With an SSH key only'], ['yes', 'Yes, with the password too']].map(([v, l]) => { const o = h('option', { value: v }, l); if (v === st.root_login) o.selected = true; return o; }));
      root.addEventListener('change', () => act('sshd-config', { password_auth: st.password_auth, root_login: root.value }, 'Root login: ' + root.selectedOptions[0].textContent + '?',
        root.value === 'yes' ? 'root with a password over SSH is the first thing attackers try: use it only on a network you trust, with a long password.' : '').then(draw));
      // (1.15.3) root's password typed twice
      const rootPw = pwPair({ label: 'Root password' + (st.root_password ? ' (set: type a new one to replace it)' : ' (none: root cannot use a password)'), noColon: true });
      const rootGo = rootPw.bind(h('button', { type: 'button', 'data-act': 'root-password', onclick: (e) => {
        if (!rootPw.ok()) return;
        act('root-password', { password: rootPw.value() }, 'Set root\'s password?', 'root can then log in with it where root login allows a password (and on the USB console).', e.currentTarget).then((ok) => { if (ok) rootPw.clear(); });
      } }, 'Set'));
      add(box, h('div.grid.g2',
        h('div.card', h('h2', icon('shield'), 'SSH', h('span.right', badge(st.enabled ? 'On' : 'Off', st.enabled ? 'ok' : 'plain'))),
          switchFld(sshSw, 'SSH server', 'Logging in over the network (port 22).'),
          switchFld(pwSw, 'Password login', 'Off: only SSH keys (safer).'),
          fld('Root login', root, 'Who may log in as root over SSH.'),
          rootPw.el, h('div.card-foot', rootGo),
          rootKeys()),
        usersCard(users)));
    };
    // (1.15.6) root's own SSH keys, for "Root login: with an SSH key only": listed, one added, one removed (helper 4)
    const rootKeys = () => {
      const ks = st.root_keys || [];
      const rows = ks.map((k) => h('div.pu-key',
        h('span.badge.plain.mono', String(k.type || '').replace('ssh-', '')),
        h('span.pu-kc', k.comment || '(no comment)'), h('span.mono.dim.pu-fp', String(k.fp || '').replace(/^SHA256:/, '').slice(0, 12) + '…'),
        st.root_keys_edit ? h('button.icon', { type: 'button', 'data-act': 'root-key-del', title: 'Remove this key', 'aria-label': 'Remove root\'s key ' + (k.comment || k.fp),
          onclick: (e) => act('root-key-del', { fp: k.fp }, 'Remove this key from root?', st.root_login === 'prohibit-password' && ks.length === 1 ? 'It is root\'s only key: root cannot log in over SSH without it.' : '', e.currentTarget).then(draw) }, icon('x')) : null));
      const wrap = h('div.root-keys', h('div.pu-sub', 'Root\'s SSH keys'),
        rows.length ? h('div.pu-keys', rows) : h('div.help', st.root_login === 'prohibit-password' ? 'None yet: with "With an SSH key only" root cannot log in over SSH until a key is added here.' : 'None.'));
      if (!st.root_keys_edit) {
        wrap.appendChild(h('div.help', 'Adding a key for root needs the newer root helper: it comes with the next firmware update from ZIGMon (System - Root helper).'));
        return wrap;
      }
      const key = h('textarea', { rows: 2, placeholder: 'ssh-ed25519 AAAA... you@pc', spellcheck: 'false', 'aria-label': 'A new SSH key for root' });
      const addKey = h('button', { type: 'button', 'data-act': 'root-key-add', onclick: (e) => {
        const v = key.value.trim(); if (!v) return;
        act('root-key-add', { key: v }, 'Add this key for root?', 'Whoever has its private key can then log in as root where root login allows a key.', e.currentTarget).then((ok) => { if (ok) key.value = ''; draw(); });
      } }, icon('key'), 'Add key');
      wrap.appendChild(h('div.field', key));
      wrap.appendChild(h('div.pu-line', addKey));
      return wrap;
    };
    // (1.15.3) the users as one list - one compact row each, edited in a sheet - not a card each (ten users were ten cards)
    const USERS_QS = (rows) => ({ rows,
      text: (u) => [u.name, u.sudo ? 'sudo' : '', (u.keys || []).map((k) => k.comment || '').join(' ')].join(' '),
      fields: [
        { k: 'name', label: 'Name', ex: 'jan, eva', get: (u) => u.name },
        { k: 'sudo', label: 'sudo', ex: 'yes, no', get: (u) => (u.sudo ? 'yes' : 'no') },
        { k: 'keys', label: 'SSH keys', also: ['key'], ex: '0, 1, 2', get: (u) => String((u.keys || []).length) },
        { k: 'comment', label: 'Key comment', ex: 'jan@laptop', get: (u) => (u.keys || []).map((k) => k.comment || '').join(' '), suggest: false }] });
    const lastSudoOf = (u, users) => u.sudo && users.filter((x) => x.sudo).length === 1;
    const usersCard = (users) => {
      const addBtn = h('button.primary', { type: 'button', 'data-act': 'user-new', onclick: () => editUser(null) }, icon('plus'), 'Add a user');
      const list = h('div.pu-list', { role: 'list' });
      // the shared query search, shown once the list is long enough to need it
      const box = h('input', { type: 'search', placeholder: 'Filter: name, sudo:yes, keys:0', 'aria-label': 'Filter the users', autocomplete: 'off', spellcheck: 'false', value: qText });
      const filter = users.length > 6 ? box : null;
      const paint = () => {
        clear(list);
        const m = filter ? qsCompile(box.value, USERS_QS(() => users)) : null;
        const shown = m ? users.filter(m) : users;
        for (const u of shown) list.appendChild(userRow(u, users));
        if (!users.length) list.appendChild(h('div.help.pu-empty', 'No user of your own yet: add one to log in over SSH.'));
        else if (!shown.length) list.appendChild(h('div.help.pu-empty', 'No user matches the filter.'));
      };
      box.addEventListener('input', () => { qText = box.value; paint(); });
      paint();
      return h('div.card.pu-card', h('h2', icon('user'), 'Users', h('span.right', badge(users.length + ' user' + (users.length === 1 ? '' : 's'), 'plain'))),
        filter ? h('label.ws-search.pu-search', icon('search'), qsAttach(box, USERS_QS(() => users))) : null,
        list, h('div.card-foot', addBtn));
    };
    const userRow = (u, users) => {
      const nk = (u.keys || []).length, last = lastSudoOf(u, users);
      const edit = h('button.small', { type: 'button', 'data-act': 'user-edit', onclick: () => editUser(u.name) }, icon('edit'), 'Edit');
      const del = h('button.small.danger', { type: 'button', 'data-act': 'user-del', disabled: last, title: last ? 'The last user with sudo stays' : 'Delete ' + u.name,
        'aria-label': 'Delete ' + u.name, onclick: (e) => act('user-del', { name: u.name }, 'Delete the user ' + u.name + '?', 'Their home folder goes too. This cannot be undone.', e.currentTarget) }, icon('trash'));
      return h('div.pu-row', { role: 'listitem', 'data-user': u.name },
        h('span.pu-av', u.name.slice(0, 1).toUpperCase()),
        h('div.pu-who', h('b', u.name),
          h('div.pu-badges', u.sudo ? badge('sudo', 'info') : null, badge(nk + ' key' + (nk === 1 ? '' : 's'), nk ? 'ok' : 'plain'),
            last ? badge('the last sudo user', 'warn') : null)),
        h('div.pu-acts', edit, del));
    };
    // the sheet: a new user (name, password twice, sudo) or one user's sudo, keys and password
    const editUser = (name) => {
      const users = st.users || [];
      const u = name ? users.find((x) => x.name === name) : null;
      if (name && !u) return;
      const again = () => { if (name && (st.users || []).some((x) => x.name === name)) editUser(name); };
      openSheet((p, close) => {
        const run = async (action, args, title, warn) => { close(); const ok = await act(action, args, title, warn); if (action !== 'user-del') again(); return ok; };
        if (!u) {
          const nm = h('input', { maxlength: 31, placeholder: 'e.g. jan', autocapitalize: 'off', spellcheck: 'false', 'aria-label': 'User name' });
          const pw = pwPair({ label: 'Password', noColon: true });
          const sudo = h('input.toggle', { type: 'checkbox', checked: true });
          const go = pw.bind(h('button.primary', { type: 'button', 'data-act': 'user-add' }, icon('plus'), 'Add user'));
          go.addEventListener('click', () => {
            const n = nm.value.trim().toLowerCase();
            if (!/^[a-z_][a-z0-9_-]{0,30}$/.test(n)) { toast('A name: a-z, 0-9, _ and -', 'crit'); return; }
            if (!pw.ok()) return;
            close();
            act('user-add', { name: n, password: pw.value(), sudo: sudo.checked }, 'Add the user ' + n + '?', sudo.checked ? 'With sudo the user can do anything on the Pi.' : '');
          });
          add(p, [h('h2', icon('user'), 'Add a user'), fld('User name', nm, 'a-z, 0-9, _ and -'), pw.el,
            switchFld(sudo, 'sudo', 'May run commands as root (administer the Pi).'),
            h('div.actions', h('button', { type: 'button', onclick: close }, 'Cancel'), go)]);
          return;
        }
        const last = lastSudoOf(u, users);
        const sudoSw = h('input.toggle', { type: 'checkbox', checked: !!u.sudo, disabled: last });
        sudoSw.addEventListener('change', () => run('user-sudo', { name: u.name, on: sudoSw.checked }, (sudoSw.checked ? 'Give ' : 'Take ') + u.name + ' sudo?', ''));
        const keys = (u.keys || []).map((k) => h('div.pu-key',
          h('span.badge.plain.mono', String(k.type || '').replace('ssh-', '')),
          h('span.pu-kc', k.comment || '(no comment)'), h('span.mono.dim.pu-fp', String(k.fp || '').replace(/^SHA256:/, '').slice(0, 12) + '…'),
          h('button.icon', { type: 'button', title: 'Remove this key', 'aria-label': 'Remove the key ' + (k.comment || k.fp), onclick: () => run('key-del', { name: u.name, fp: k.fp }, 'Remove this key from ' + u.name + '?', '') }, icon('x'))));
        const key = h('textarea', { rows: 2, placeholder: 'ssh-ed25519 AAAA... you@pc', spellcheck: 'false', 'aria-label': 'A new SSH key' });
        const addKey = h('button', { type: 'button', 'data-act': 'key-add', onclick: () => { const v = key.value.trim(); if (!v) return; run('key-add', { name: u.name, key: v }, 'Add this key for ' + u.name + '?', ''); } }, icon('key'), 'Add key');
        const pw = pwPair({ label: 'New password', noColon: true });
        const setPw = pw.bind(h('button', { type: 'button', 'data-act': 'user-password', onclick: () => { if (pw.ok()) run('user-password', { name: u.name, password: pw.value() }, 'Set ' + u.name + '\'s password?', ''); } }, 'Set password'));
        add(p, [h('h2', icon('user'), u.name, h('span.right', u.sudo ? badge('sudo', 'info') : null)),
          switchFld(sudoSw, 'sudo', last ? 'The last user with sudo keeps it.' : 'May administer the Pi.'),
          h('div.pu-sub', 'SSH keys'), keys.length ? h('div.pu-keys', keys) : h('div.help', 'No key: this user logs in with the password (where allowed).'),
          h('div.field', key), h('div.pu-line', addKey),
          h('div.pu-sub', 'Password'), pw.el, h('div.pu-line', setPw),
          h('div.actions', h('button', { type: 'button', onclick: close }, 'Close'))]);
      });
    };
    draw();
  }

  window.addEventListener('hashchange', () => {
    if (/^#sso=/.test(location.hash || '')) { ssoBoot(); return; }   // (1.15.5) opened again from ZIGMon in this tab
    if (!$('#app').hidden) render();
  });
  ssoBoot();
})();
