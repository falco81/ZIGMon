/**
 * (1.3.5) The property inspector's Icon section: which glyph the key is drawn with, apart from its
 * look. "Automatic" (the key's own, as before) first, then every icon of glyphs.ts in its group,
 * a search over their names, the one set marked, and the key drawn by the plugin in its look with
 * the icon pointed at (lit and unlit). And a Scene key's "Show in the middle".
 * Only our own constant markup goes in as HTML (the icons); every word is a text node.
 */
import { GLYPH_GROUPS, GLYPHS, glyphDef, searchGlyphs } from "../core/glyphs.js";
import { iconMarkup } from "../core/icons.js";

export type Patch = Record<string, string | undefined>;

/** What the section keeps between the page's rebuilds (pi.ts holds it). */
export interface GlyphPickerState {
  open: boolean;
  query: string;
  /** The icon pointed at (hovered, focused), "auto" for Automatic; null = the one set. */
  hover: string | null;
  /** The key drawn with an icon, as the plugin sent it ("auto" for Automatic). */
  preview: { glyph: string; on: string; off: string } | null;
}

export interface GlyphPickerOpts {
  /** The setting now (none = Automatic). */
  current: string | undefined;
  /** The glyph the key draws by itself (what Automatic is). */
  auto: string;
  /** The key's colour, for the tiles. */
  accent: string;
  state: GlyphPickerState;
  /** The key as it is drawn now, lit and unlit (the preview until another icon is pointed at). */
  look?: { on: string; off: string } | null;
  /** Saves the settings changed. */
  save(patch: Patch): void;
  /** Draws the page again (the section opened or closed). */
  redraw(): void;
  /** Asks the plugin for the key drawn with this icon (null = Automatic). */
  ask(glyph: string | null): void;
}

const AUTO_WORDS = "automatic auto default own";

function el<K extends keyof HTMLElementTagNameMap>(tag: K, cls?: string, kids?: (Node | string | null | undefined | false)[]): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  for (const k of kids ?? []) if (k !== null && k !== undefined && k !== false) e.append(typeof k === "string" ? document.createTextNode(k) : k);
  return e;
}

function glyphSvg(name: string, cls = ""): SVGSVGElement {
  const s = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", ("i " + cls).trim());
  s.setAttribute("aria-hidden", "true");
  s.innerHTML = iconMarkup(name);
  return s;
}

/** The name of a setting's icon: "Automatic" for none. */
export function glyphName(id: string | undefined): string {
  return glyphDef(id)?.name ?? "Automatic";
}

/** Whether Automatic matches the query (it always does when there is none). */
function autoMatches(q: string): boolean {
  const words = q.toLowerCase().split(/\s+/).filter(Boolean);
  return words.every((w) => AUTO_WORDS.includes(w));
}

/** The pictures of the preview: the icon pointed at (as the plugin drew it), else the key as it is. */
function previewPictures(o: GlyphPickerOpts): { on: string; off: string; name: string } | null {
  const want = o.state.hover ?? (o.current ?? "auto");
  const p = o.state.preview;
  if (p && p.glyph === want) return { on: p.on, off: p.off, name: want === "auto" ? "Automatic" : glyphName(want) };
  return o.look && o.look.on && o.look.off ? { on: o.look.on, off: o.look.off, name: glyphName(o.current) } : null;
}

/** The Icon section (a card's part): the icon set, and when opened the grid to choose from. */
export function glyphSection(o: GlyphPickerOpts): HTMLElement {
  const sec = el("div", "glyphs" + (o.state.open ? " open" : ""));
  sec.dataset.glyphs = "1";
  const curName = glyphName(o.current);
  const head = el("h2", "", [glyphSvg("grid", "sm"), "Icon", el("span", "count", [o.current ? curName : "Automatic"])]);
  sec.append(head);
  // what is set, and a button to choose another
  const tileNow = el("div", "tile", [glyphSvg(o.current ?? o.auto)]);
  tileNow.style.setProperty("--c", o.accent);
  const toggle = el("button", "btn ghost gtoggle", [o.state.open ? "Done" : "Change…"]);
  toggle.type = "button";
  toggle.dataset.key = "glyphToggle";
  toggle.addEventListener("click", () => {
    o.state.open = !o.state.open;
    o.state.hover = null;
    if (o.state.open) o.ask(o.current ?? null);
    o.redraw();
  });
  const reset = o.current ? el("button", "btn ghost greset", ["Automatic"]) : null;
  if (reset) {
    reset.type = "button";
    reset.addEventListener("click", () => o.save({ glyph: undefined }));
  }
  sec.append(el("div", "picked gnow", [tileNow, el("div", "grow", [
    el("div", "n", [curName]),
    el("div", "s", [o.current ? "Drawn by every look, in place of the key's own icon" : "The key's own icon, as it has always been"]),
  ]), reset, toggle]));
  if (!o.state.open) return sec;

  // the preview: this key in its look with the icon pointed at
  const pics = previewPictures(o);
  const cap = el("div", "gcap muted small", [pics ? "Preview: " + pics.name : "Preview appears once the key is drawn"]);
  cap.dataset.pic = "glyph:name";
  const img = (k: "on" | "off", src: string | undefined) => {
    const i = el("img", "big") as HTMLImageElement;
    i.alt = "";
    i.dataset.pic = "glyph:" + k;
    if (src) i.src = src;
    return i;
  };
  sec.append(el("div", "pair gpair", [
    el("figure", "", [img("on", pics?.on), el("figcaption", "", [el("span", "dot ok"), "Lit"])]),
    el("figure", "", [img("off", pics?.off), el("figcaption", "", [el("span", "dot"), "Unlit"])]),
  ]), cap);

  // the search
  const q = el("input", "in") as HTMLInputElement;
  q.type = "search";
  q.placeholder = "Search icons (lamp, plug, tv…)";
  q.dataset.key = "glyphQuery";
  q.value = o.state.query;
  q.setAttribute("aria-label", "Search icons");
  sec.append(el("div", "search", [glyphSvg("search", "sm"), q]));

  // Automatic, then the groups
  const grid = el("div", "glist");
  const tiles: { id: string; btn: HTMLButtonElement; group: string }[] = [];
  const heads = new Map<string, HTMLElement>();
  const point = (id: string | null) => {
    o.state.hover = id;
    o.ask(id === null || id === "auto" ? null : id);
  };
  const tileOf = (id: string, name: string, glyph: string, group: string, title: string) => {
    const sel = (o.current ?? "auto") === id;
    const b = el("button", "gl" + (sel ? " sel" : "") + (id === "auto" ? " auto" : ""), [glyphSvg(glyph, "lg"), el("span", "", [name])]);
    b.type = "button";
    b.dataset.glyph = id;
    b.title = title;
    b.setAttribute("role", "radio");
    b.setAttribute("aria-checked", sel ? "true" : "false");
    b.style.setProperty("--c", o.accent);
    b.addEventListener("click", () => o.save({ glyph: id === "auto" ? undefined : id }));
    b.addEventListener("mouseenter", () => point(id));
    b.addEventListener("focus", () => point(id));
    tiles.push({ id, btn: b, group });
    return b;
  };
  const autoRow = el("div", "gg");
  autoRow.append(tileOf("auto", "Automatic", o.auto, "", "Automatic - the key's own icon"));
  grid.append(autoRow);
  for (const g of GLYPH_GROUPS) {
    const h3 = el("div", "room gh", [g.name]);
    h3.dataset.group = g.id;
    heads.set(g.id, h3);
    const row = el("div", "gg");
    for (const d of GLYPHS.filter((x) => x.group === g.id)) row.append(tileOf(d.id, d.name, d.id, g.id, d.name));
    grid.append(h3, row);
  }
  const none = el("div", "empty hidden", [glyphSvg("search"), "No icon is called that"]);
  grid.append(none);
  sec.append(grid);

  // the filter: in place, so what is typed and the pointer stay
  const filter = () => {
    const found = new Set(searchGlyphs(o.state.query).map((d) => d.id));
    const autoOn = autoMatches(o.state.query);
    const seen = new Set<string>();
    for (const t of tiles) {
      const on = t.id === "auto" ? autoOn : found.has(t.id);
      t.btn.hidden = !on;
      if (on) seen.add(t.group);
    }
    for (const [id, h] of heads) h.hidden = !seen.has(id);
    none.classList.toggle("hidden", found.size > 0 || autoOn);
  };
  q.addEventListener("input", () => {
    o.state.query = q.value;
    filter();
  });
  filter();
  return sec;
}

/** (1.3.5) A Scene key: what its middle shows - the scene's own (the default) or what its devices draw. */
export function sceneShowSection(current: string | undefined, save: (p: Patch) => void): HTMLElement[] {
  const wrap = el("div", "chips");
  const opts: [string | undefined, string, string][] = [[undefined, "Scene name / state", "scene"], ["power", "Total power of its devices", "bolt"]];
  for (const [v, word, iconName] of opts) {
    const on = (current === "power" ? "power" : undefined) === v;
    const c = el("button", "chip" + (on ? " on" : ""), [glyphSvg(iconName, "sm"), word]);
    c.type = "button";
    c.dataset.show = v ?? "scene";
    c.setAttribute("aria-pressed", on ? "true" : "false");
    c.addEventListener("click", () => save({ sceneShow: v }));
    wrap.append(c);
  }
  return [el("label", "f", ["Show in the middle"]), wrap,
    el("p", "muted small", ["Total power adds up the watts of the sockets and lights the scene switches that this deck may see - “—” when none of them reports power."])];
}
