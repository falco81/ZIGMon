/**
 * (1.3.6) Room pages: a page of keys that shows one room of the house at a time.
 *
 * The Stream Deck SDK lets a plugin neither make pages nor lay keys out on its own; the only page a
 * plugin may switch to is a profile bundled with it, made beforehand in the Stream Deck app for one
 * model of deck. So the room page is built from keys the user places once - Room page keys, each with
 * a role:
 *
 *   slot             shows one device of the room; behaves as its own key (toggle, power, a reading...)
 *   title            the room's name, temperature and lights on; a press goes to the next page
 *   prevRoom/nextRoom  the room before / after, in ZIGMon's order
 *   prevPage/nextPage  more devices than slots: the page before / after
 *
 * All the Room page keys on one deck share one room and one page (RoomPager). The slots are filled in
 * the order they sit on the deck - row by row, left to right (the SDK gives each key's coordinates) -
 * so a page of any size works on any deck: 32 keys of an XL, 15 of a Stream Deck, 6 of a Mini, 8 of a +.
 * Nothing is fetched for this: the rooms and what is in them are in the catalogue already (ZIGMon 1.4
 * sends each room's "page"; an older one its members), and the slots' states come down the one long
 * poll every key shares.
 */
import { phaseNotice } from "./notice.js";
import type { Hub, HubView } from "./hub.js";
import { P } from "./palette.js";
import type { Item } from "./protocol.js";
import { keySvg, renderNotice, renderPair } from "./render.js";
import { dataUri, fit, icon, rect, text, wrap2 } from "./svg.js";
import { ActionView, type ActionKind, type Surface } from "./views.js";

export const ROOM_ROLES = ["slot", "title", "prevRoom", "nextRoom", "prevPage", "nextPage"] as const;
export type RoomRole = (typeof ROOM_ROLES)[number];

export interface RoomPageSettings {
  role?: RoomRole;
  /** The room the page starts on (its ZIGMon id); none = the first. */
  room?: string;
}

export function normalizeRoomPage(raw: unknown): RoomPageSettings {
  const o = raw && typeof raw === "object" && !Array.isArray(raw) ? (raw as Record<string, unknown>) : {};
  const s: RoomPageSettings = {};
  if (typeof o.role === "string" && (ROOM_ROLES as readonly string[]).includes(o.role) && o.role !== "slot") s.role = o.role as RoomRole;
  if (typeof o.room === "string" && /^[^\u0000-\u001f\u007f]{1,60}$/.test(o.room)) s.room = o.room;
  return s;
}

/** The kinds a slot shows (an older ZIGMon sends no page: the members of these kinds are taken). */
const SLOT_KINDS = new Set(["light", "socket", "switch", "lock", "cover", "dimmer", "thermostat", "reading", "sensor"]);

export interface RoomEntry {
  id: string;
  name: string;
  item: Item;
}

/** The rooms a page goes through: ZIGMon's, in its order, each with its room item (one this deck may see). */
export function roomsOf(hub: Pick<Hub, "allRooms" | "item">): RoomEntry[] {
  const out: RoomEntry[] = [];
  for (const r of hub.allRooms()) {
    const it = hub.item("room:" + r.id);
    if (it) out.push({ id: r.id, name: r.name, item: it });
  }
  return out;
}

/** The ids a room's slots show, in order: its page, or (an older ZIGMon) its members of the kinds a slot shows. */
export function roomDevices(room: Item, hub: Pick<Hub, "item">): string[] {
  const src = room.page ?? (room.members ?? []).filter((id) => {
    const it = hub.item(id);
    return !!it && SLOT_KINDS.has(it.kind) && !/:color$/.test(id);
  });
  const seen = new Set<string>();
  return src.filter((id) => !!hub.item(id) && !seen.has(id) && !!seen.add(id));
}

export interface Coords {
  column: number;
  row: number;
}

/** The slots in the order they sit on the deck: row by row, left to right; any without coordinates after them. */
export function slotOrder<T extends { coords?: Coords }>(slots: T[]): T[] {
  return slots
    .map((s, i) => ({ s, i }))
    .sort((a, b) => {
      const ca = a.s.coords, cb = b.s.coords;
      if (ca && cb) return ca.row - cb.row || ca.column - cb.column || a.i - b.i;
      if (ca) return -1;
      if (cb) return 1;
      return a.i - b.i;
    })
    .map((x) => x.s);
}

/** One page of a room: what each of `slots` keys shows (null: an empty slot), and how many pages there are. */
export function pageFill(ids: string[], slots: number, page: number): { ids: (string | null)[]; page: number; pages: number } {
  const pages = Math.max(1, Math.ceil(ids.length / Math.max(1, slots)));
  const p = ((page % pages) + pages) % pages;
  const out: (string | null)[] = [];
  for (let i = 0; i < slots; i++) out.push(ids[p * slots + i] ?? null);
  return { ids: out, page: p, pages };
}

/** Which of the Room page's ordinary keys a slot's item is drawn and pressed as. */
export function slotKind(it: Item): ActionKind {
  switch (it.kind) {
    case "cover":
      return "blinds";
    case "thermostat":
      return "thermostat";
    case "dimmer":
      return "dimmer";
    case "reading":
    case "sensor":
      return "reading";
    default:
      return it.actions.length ? "control" : "reading";
  }
}

// ---------------------------------------------------------------- the room and page one deck is on

export class RoomPager {
  private roomId: string | null = null;
  page = 0;
  readonly views = new Set<RoomPageView>();

  constructor(readonly hub: Hub, readonly deckId: string) {}

  rooms(): RoomEntry[] {
    return roomsOf(this.hub);
  }

  /** The room shown: the one gone to, else the one a key starts on, else the first. */
  room(): RoomEntry | null {
    const all = this.rooms();
    if (!all.length) return null;
    const want = this.roomId ?? [...this.views].map((v) => v.settings.room).find((r) => !!r) ?? null;
    return all.find((r) => r.id === want) ?? all[0]!;
  }

  roomIndex(): number {
    const r = this.room();
    return r ? this.rooms().findIndex((x) => x.id === r.id) : -1;
  }

  neighbour(d: 1 | -1): RoomEntry | null {
    const all = this.rooms();
    if (all.length < 2) return null;
    const i = this.roomIndex();
    return all[(i + d + all.length) % all.length]!;
  }

  slots(): RoomPageView[] {
    return slotOrder([...this.views].filter((v) => v.role === "slot"));
  }

  devices(): string[] {
    const r = this.room();
    return r ? roomDevices(r.item, this.hub) : [];
  }

  fill(): { ids: (string | null)[]; page: number; pages: number } {
    const f = pageFill(this.devices(), this.slots().length, this.page);
    this.page = f.page;
    return f;
  }

  /** What one slot shows now. */
  slotId(v: RoomPageView): string | null {
    const i = this.slots().indexOf(v);
    if (i < 0) return null;
    return this.fill().ids[i] ?? null;
  }

  goRoom(d: 1 | -1): void {
    const n = this.neighbour(d);
    if (!n) return;
    this.roomId = n.id;
    this.page = 0;
    this.changed();
  }

  goPage(d: 1 | -1): void {
    const f = this.fill();
    if (f.pages < 2) return;
    this.page = (f.page + d + f.pages) % f.pages;
    this.changed();
  }

  /** Every key of the page shows the new room or page; the hub hears the new ids once (it waits 150 ms for them all). */
  changed(): void {
    for (const v of this.views) v.place();
    this.hub.resubscribe();
  }
}

const pagers = new Map<string, RoomPager>();

/** The pager of one deck (made at its first Room page key). */
export function pagerFor(hub: Hub, deckId: string): RoomPager {
  let p = pagers.get(deckId);
  if (!p || p.hub !== hub) {
    p = new RoomPager(hub, deckId);
    pagers.set(deckId, p);
  }
  return p;
}

// ---------------------------------------------------------------- the keys

/** The title key: the room's name big, its temperature and lights on, which room of how many, the page dots. */
export function renderRoomTitle(o: { name: string; index: number; count: number; temp: number | null; on: number | null; lights: number | null; page: number; pages: number }): string {
  const c = P.info;
  let b = rect(14, 14, 30, 30, 9, c, `fill-opacity="0.16" stroke="${c}" stroke-opacity="0.5" stroke-width="1.5"`) + icon("sofa", 19, 19, 20, c, 1.9);
  b += text(130, 34, `${o.index + 1}/${o.count}`, { size: 13, weight: 700, fill: P.dim, anchor: "end" });
  const lines = wrap2(o.name, 22, 120, 750);
  const size = lines.length > 1 ? 19 : 22;
  const ls = lines.length > 1 ? wrap2(o.name, size, 120, 750) : lines;
  ls.forEach((l, i) => (b += text(14, 70 + i * (size + 3), l, { size, weight: 750, fill: P.text })));
  const facts: string[] = [];
  if (o.temp !== null) facts.push((Math.round(o.temp * 10) / 10).toFixed(1) + "°");
  if (o.lights !== null && o.lights > 0) facts.push((o.on ?? 0) + "/" + o.lights + " on");
  const fy = ls.length > 1 ? 116 : 98;
  if (facts.length) b += text(14, fy, fit(facts.join("  ·  "), 14, 118, 650), { size: 14, weight: 650, fill: P.warn });
  if (o.pages > 1) {
    const w = o.pages * 12 - 4, x0 = 72 - w / 2;
    for (let i = 0; i < o.pages; i++) b += rect(x0 + i * 12, 128, 8, 4, 2, i === o.page ? c : P.line);
  }
  return keySvg(b, c);
}

/** A key that goes somewhere: the arrow in its tile, what it does, where it leads. */
export function renderRoomNav(o: { dir: "left" | "right" | "up" | "down"; title: string; line: string; enabled: boolean }): string {
  const c = o.enabled ? P.info : P.muted;
  let b = rect(44, 18, 56, 56, 16, c, `fill-opacity="${o.enabled ? 0.14 : 0.06}" stroke="${c}" stroke-opacity="${o.enabled ? 0.5 : 0.3}" stroke-width="1.5"`);
  b += icon(o.dir, 54, 28, 36, c, 2.2);
  b += text(72, 98, fit(o.title, 14, 124, 700), { size: 14, weight: 700, fill: o.enabled ? P.text : P.dim, anchor: "middle" });
  if (o.line) b += text(72, 117, fit(o.line, 12.5, 124, 600), { size: 12.5, weight: 600, fill: P.dim, anchor: "middle" });
  return keySvg(b);
}

/** An empty slot: a quiet dashed place, so the page reads as a grid and not as broken keys. */
export function renderEmptySlot(): string {
  const b = rect(30, 30, 84, 84, 18, "none", `stroke="${P.line}" stroke-width="2" stroke-dasharray="6 6"`) + `<circle cx="72" cy="72" r="3" fill="${P.line}"/>`;
  return keySvg(b);
}

export interface RoomSurface extends Surface {
  coords?: Coords;
}

/** One Room page key. A slot draws through an ordinary key's view of its item (so it looks and acts as that key does). */
export class RoomPageView implements HubView {
  settings: RoomPageSettings;
  private inner: ActionView | null = null;
  private innerKind: ActionKind | null = null;
  private lastImage = "";
  private disposed = false;

  constructor(private readonly pager: RoomPager, readonly surface: RoomSurface, settings: unknown, readonly coords?: Coords) {
    this.settings = normalizeRoomPage(settings);
    pager.views.add(this);
  }

  get role(): RoomRole {
    return this.settings.role ?? "slot";
  }

  private get hub(): Hub {
    return this.pager.hub;
  }

  ids(): string[] {
    if (this.inner) return this.inner.ids();
    const r = this.role === "title" ? this.pager.room() : null;
    return r ? [r.item.id] : [];
  }

  /** Puts this key on what the page shows now. */
  place(): void {
    if (this.disposed) return;
    if (this.role !== "slot") {
      this.dropInner();
      this.draw(true);
      return;
    }
    const id = this.pager.slotId(this);
    const it = id ? this.hub.item(id) : undefined;
    if (!it || phaseNotice(this.hub, this.surface.deckId)) {
      this.dropInner();
      this.draw(true);
      return;
    }
    const kind = slotKind(it);
    if (this.inner && this.innerKind === kind) {
      if (this.inner.settings.item !== it.id) this.inner.setSettings({ item: it.id, showRoom: false });
      return;
    }
    this.dropInner();
    // the room is the title's to say: a slot shows the device alone
    this.inner = new ActionView(kind, this.hub, this.surface, { item: it.id, showRoom: false });
    this.innerKind = kind;
    this.lastImage = "";
    this.inner.draw(true);
  }

  private dropInner(): void {
    this.inner?.dispose();
    this.inner = null;
    this.innerKind = null;
  }

  refresh(): void {
    if (this.disposed) return;
    // a catalogue that changed (a room added, a device moved) may change what this slot shows
    if (this.role === "slot") {
      const want = phaseNotice(this.hub, this.surface.deckId) ? null : this.pager.slotId(this);
      if ((this.inner?.settings.item ?? null) !== want) return this.place();
      if (this.inner) return this.inner.refresh();
    }
    this.draw();
  }

  setSettings(s: unknown): void {
    this.settings = normalizeRoomPage(s);
    this.pager.changed();
  }

  dispose(): void {
    this.disposed = true;
    this.dropInner();
    this.pager.views.delete(this);
    // the other slots move up into its place
    for (const v of this.pager.views) v.place();
  }

  /** The key as it is now (for the inspector's preview). */
  image(): string {
    return this.inner ? this.inner.previewImage() : dataUri(this.svg());
  }

  private svg(): string {
    const n = phaseNotice(this.hub, this.surface.deckId);
    if (n && "pair" in n) return renderPair(n.pair);
    if (n) return renderNotice(n);
    const room = this.pager.room();
    if (!room) return renderNotice({ icon: "sofa", title: "No rooms", lines: ["add them in ZIGMon", "Rooms & heating"], tone: "muted" });
    const f = this.pager.fill();
    switch (this.role) {
      case "slot":
        return renderEmptySlot();
      case "title": {
        const st = this.hub.state(room.item.id) ?? room.item.state;
        const num = (v: unknown) => (typeof v === "number" && Number.isFinite(v) ? v : null);
        return renderRoomTitle({
          name: room.name, index: this.pager.roomIndex(), count: this.pager.rooms().length, temp: st.value ?? num(st.attrs.temperature),
          on: num(st.attrs.lights_on), lights: num(st.attrs.lights), page: f.page, pages: f.pages,
        });
      }
      case "prevRoom":
      case "nextRoom": {
        const nb = this.pager.neighbour(this.role === "prevRoom" ? -1 : 1);
        return renderRoomNav({ dir: this.role === "prevRoom" ? "left" : "right", title: this.role === "prevRoom" ? "Previous room" : "Next room", line: nb?.name ?? "the only room", enabled: !!nb });
      }
      case "prevPage":
      case "nextPage":
        return renderRoomNav({ dir: this.role === "prevPage" ? "up" : "down", title: this.role === "prevPage" ? "Previous page" : "Next page", line: f.pages > 1 ? `Page ${f.page + 1} of ${f.pages}` : "all on one page", enabled: f.pages > 1 });
    }
  }

  draw(force = false): void {
    if (this.disposed) return;
    if (this.inner) return this.inner.draw(force);
    const img = dataUri(this.svg());
    if (force || img !== this.lastImage) {
      this.lastImage = img;
      void this.surface.setImage(img);
    }
  }

  keyDown(): void {
    if (this.inner) return this.inner.keyDown();
    if (phaseNotice(this.hub, this.surface.deckId)) {
      this.hub.retryNow();
      return;
    }
    switch (this.role) {
      case "prevRoom":
        return this.pager.goRoom(-1);
      case "nextRoom":
        return this.pager.goRoom(1);
      case "prevPage":
        return this.pager.goPage(-1);
      case "nextPage":
      case "title":
        return this.pager.goPage(1);
      default:
        return;
    }
  }

  keyUp(): void {
    this.inner?.keyUp();
  }
}
