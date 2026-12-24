/**
 * Security alerts, Power & cost, Gateway health (core/house-status.ts, house-render.ts): what each key draws
 * in every state, and what a press - and the Security alerts key's long press - does.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Command } from "../src/core/client.js";
import { HOLD_MS } from "../src/core/hold.js";
import { Hub as RealHub, type CommandResult, type Hub } from "../src/core/hub.js";
import { dashboardUrl, fmtKwh, fmtMoney, GW_STEP_MS, houseSummary, safeLink } from "../src/core/house-status.js";
import { FIXED_ITEM, isHouseKind, needs } from "../src/core/kinds.js";
import { P } from "../src/core/palette.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { NodeTransport } from "../src/core/http.js";
import { FakeProtector } from "../src/core/secrets.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { houseItems, MemoryStore, MockSurface } from "./fake-zigmon.js";

const NOW = Math.floor(Date.now() / 1000);
const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});

type Sent = Omit<Command, "deck"> & { deck?: string };

/** The three items, one of them patched (its attrs merged, or its act replaced). */
function items(id?: string, patch: Record<string, unknown> = {}, act?: unknown): Item[] {
  return houseItems(NOW).map((r) => {
    if (r.id !== id) return parseItem(r);
    const { attrs, ...rest } = patch as { attrs?: Record<string, unknown> };
    const st = { ...r.state, ...rest, attrs: { ...(r.state.attrs as object), ...(attrs ?? {}) } };
    return parseItem({ ...r, state: st, ...(act !== undefined ? { act } : {}) });
  });
}

function stub(list: Item[], o: { sent?: Sent[]; opened?: string[]; answer?: (c: Sent) => CommandResult; features?: string[] } = {}): Hub {
  const map = new Map(list.map((i) => [i.id, i]));
  const features = o.features ?? ["extended", "timer", "summaries-5.59.4", "house-status", "smoke"];
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [],
    series: (id: string) => (id === "house:energy" ? [120, 380, 260, 900, 640, 431.5] : null), supports: (f: string) => features.includes(f),
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined, allItems: () => [...map.values()], allRooms: () => [],
    openDashboard: (link: string) => {
      o.opened?.push(link);
      return true;
    },
    command: async (c: Sent) => {
      o.sent?.push(c);
      return o.answer ? o.answer(c) : { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
}

function view(kind: ActionKind, list: Item[], o: Parameters<typeof stub>[1] = {}, settings: Record<string, unknown> = {}) {
  const s = new MockSurface("Keypad", "D");
  const v = new ActionView(kind, stub(list, o), s, settings);
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

const texts = (svg: string) => [...svg.matchAll(/<text\b[^>]*>(.*?)<\/text>/gs)].map((m) => m[1]!.replace(/<[^>]+>/g, "")).join(" | ");
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

describe("the house's own health: the kinds", () => {
  it("three new actions with their fixed items, needing a ZIGMon that says house-status", () => {
    assert.deepEqual([FIXED_ITEM.alerts, FIXED_ITEM.energy, FIXED_ITEM.gateways], ["security:alerts", "house:energy", "status:gateways"]);
    for (const k of ["alerts", "energy", "gateways"]) {
      assert.ok(isHouseKind(k));
      assert.deepEqual(needs(k as "alerts"), ["extended", "house-status"]);
    }
    const old = view("alerts", items(), { features: ["extended", "timer", "summaries-5.59.4"] });
    assert.match(texts(old.s.svg), /Needs ZIGMon/);
  });

  it("the protocol keeps the new kinds and the hush's own capability", () => {
    const it = items().find((i) => i.id === "security:alerts")!;
    assert.equal(it.kind, "alerts");
    assert.equal(it.act?.mute?.cap, "alerts_mute");
    assert.equal(items().find((i) => i.id === "house:energy")!.cap, "energy");
    assert.equal(items().find((i) => i.id === "status:gateways")!.cap, "gateways");
  });

  it("only a hash route of the dashboard is ever opened", () => {
    assert.equal(safeLink("#alerts/5f3a9c01"), "#alerts/5f3a9c01");
    assert.equal(safeLink("#approvals/blocked"), "#approvals/blocked");
    for (const bad of ["https://evil.example/", "javascript:alert(1)", "#alerts/../x", "#alerts/<b>", "//evil", "#", 5, null]) assert.equal(safeLink(bad), null, String(bad));
    assert.equal(dashboardUrl("https://zigmon.example/zm", "#alerts/5f3a9c01"), "https://zigmon.example/zm/#alerts/5f3a9c01");
    assert.equal(dashboardUrl("https://zigmon.example", "https://evil.example"), null);
    assert.equal(fmtKwh(4.817), "4.82");
    assert.equal(fmtKwh(12.44), "12.4");
    assert.equal(fmtMoney(29.88, "CZK"), "29.88 CZK");
    assert.equal(fmtMoney(1240, "Kč"), "1 240 Kč");
  });

  it("the hub opens the paired dashboard's address with the link, nothing else", async () => {
    const opened: string[] = [];
    const hub = new RealHub({
      store: new MemoryStore({ address: "https://zigmon.example/zm", install: "a".repeat(32), pins: {} }), protector: new FakeProtector(),
      transport: (a) => new NodeTransport(a), decks: () => [], computer: () => "PC", openUrl: (u) => opened.push(u),
    });
    await hub.start();
    assert.equal(hub.openDashboard("#alerts/5f3a9c01"), true);
    assert.equal(hub.openDashboard("https://evil.example/"), false);
    assert.deepEqual(opened, ["https://zigmon.example/zm/#alerts/5f3a9c01"]);
  });
});

describe("Security alerts", () => {
  const sev = (s: string, open = 3) => view("alerts", items("security:alerts", { value: open, attrs: { open, severity: s } })).s.svg;

  it("the count, coloured by the most serious: none green, low blue, medium orange, high red", () => {
    assert.match(texts(sev("high")), /3.*alerts/);
    assert.ok(sev("high").includes(P.crit), "high: red");
    assert.ok(sev("medium").includes(P.orange) && !sev("medium").includes(P.crit), "medium: orange");
    assert.ok(sev("low").includes(P.info) && !sev("low").includes(P.crit), "low: blue");
    const none = sev("none", 0);
    assert.match(texts(none), /Quiet/);
    assert.ok(none.includes(P.ok) && !none.includes(P.crit), "none: green");
    assert.match(texts(sev("high")), /HIGH/);
  });

  it("muted: a struck bell on the tile and the time left", () => {
    const { s } = view("alerts", items("security:alerts", { attrs: { muted_until: NOW + 52 * 60 } }));
    assert.match(texts(s.svg), /Muted · 52 min/);
    assert.notEqual(s.svg, view("alerts", items()).s.svg);
  });

  it("a quick press opens the newest most serious alert in ZIGMon, and sends nothing", async () => {
    const sent: Sent[] = [], opened: string[] = [];
    const { v } = view("alerts", items(), { sent, opened });
    v.keyDown();
    await sleep(80);
    v.keyUp();
    assert.deepEqual(opened, ["#alerts/5f3a9c01"]);
    assert.equal(sent.length, 0);
    // a link that is not a hash route of the dashboard is never opened as it is
    const bad = view("alerts", items("security:alerts", { attrs: { link: "https://evil.example/" } }), { sent, opened });
    bad.v.keyDown();
    bad.v.keyUp();
    assert.equal(opened.at(-1), "#alerts");
  });

  it("a long press mutes for an hour, held; muted, a long press unmutes", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("alerts", items(), { sent });
    v.keyDown();
    await sleep(HOLD_MS + 150);
    v.keyUp();
    await sleep(20);
    assert.equal(sent.length, 1);
    assert.equal(sent[0]!.action, "mute");
    assert.equal(sent[0]!.minutes, 60);
    assert.ok((sent[0]!.held_ms ?? 0) >= HOLD_MS);
    await sleep(400);                    // the ring says Confirmed, then the toast
    assert.match(texts(s.svg), /Alerts muted/);
    const muted = view("alerts", items("security:alerts", { attrs: { muted_until: NOW + 1800 } }), { sent });
    muted.v.keyDown();
    await sleep(HOLD_MS + 150);
    muted.v.keyUp();
    await sleep(20);
    assert.equal(sent.at(-1)!.action, "unmute");
  });

  it("without the permission a long press shows a short Not allowed and sends nothing; the count is still shown", async () => {
    const sent: Sent[] = [], opened: string[] = [];
    const denied = { mute: { cap: "alerts_mute", allowed: false, hold: true }, unmute: { cap: "alerts_mute", allowed: false, hold: true } };
    const { v, s } = view("alerts", items("security:alerts", {}, denied), { sent, opened });
    assert.match(texts(s.svg), /3.*alerts/);
    // watching is allowed: no lock on the key (the long press alone is refused)
    assert.equal(s.svg, view("alerts", items()).s.svg);
    v.keyDown();
    await sleep(HOLD_MS + 150);
    v.keyUp();
    assert.equal(sent.length, 0);
    assert.equal(opened.length, 0);
    assert.match(texts(s.svg), /Not allowed/);
    assert.ok(s.alerts >= 1);
  });

  it("(1.6.1, ZIGMon 5.87) the Bluetooth sniffers' alerts counted beside the Wi-Fi sniffers' in Now", () => {
    const { v } = view("alerts", items("security:alerts", { value: 4, attrs: { open: 4, severity: "high", wifi: 1, ble: 2, ids: 1 } }));
    const f = v.facts()!;
    const keys = f.map(([k]) => k);
    assert.deepEqual(f.find(([k]) => k === "Bluetooth sniffers"), ["Bluetooth sniffers", "2"], JSON.stringify(f));
    assert.deepEqual(f.find(([k]) => k === "Wi-Fi sniffers"), ["Wi-Fi sniffers", "1"]);
    assert.equal(keys.indexOf("Bluetooth sniffers"), keys.indexOf("Wi-Fi sniffers") + 1, "right under the Wi-Fi sniffers");
    assert.equal(v.summary().detail, "1 Wi-Fi · 2 BT · 1 IDS");
    // an older ZIGMon (no ble): no Bluetooth line at all
    const old = view("alerts", items("security:alerts", { value: 1, attrs: { open: 1, severity: "high", wifi: 1, ids: 0 } })).v.facts()!;
    assert.ok(!old.some(([k]) => k === "Bluetooth sniffers"), JSON.stringify(old));
  });
});

describe("Power & cost", () => {
  it("the power now with the last hour's graph; a press: today's kWh and cost; again: back", () => {
    const sent: Sent[] = [];
    const { v, s } = view("energy", items(), { sent });
    assert.match(texts(s.svg), /432.*W/);
    assert.match(s.svg, /<path[^>]*d="M/, "the sparkline");
    assert.deepEqual(v.series(), [{ id: "house:energy", span: 3600 }]);
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /4\.82.*kWh/);
    assert.match(texts(s.svg), /29\.88 CZK/);
    assert.match(texts(s.svg), /Today/);
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /432/);
    assert.equal(sent.length, 0, "a press asks ZIGMon nothing");
  });

  it("no price: no cost; not counted yet: counting", () => {
    const { v, s } = view("energy", items("house:energy", { attrs: { cost_today: null, currency: null } }));
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /no price set/);
    const c = view("energy", items("house:energy", { attrs: { kwh_today: null, cost_today: null } }));
    c.v.keyDown();
    c.v.keyUp();
    assert.match(texts(c.s.svg), /counting/);
  });
});

describe("Gateway health", () => {
  it("green / orange / red with how many are fine", () => {
    const red = view("gateways", items()).s.svg;
    assert.match(texts(red), /1\/3/);
    assert.ok(red.includes(P.crit));
    const orange = view("gateways", items("status:gateways", { value: 2, attrs: { level: "warn", ok_n: 2, problems: ["Sklep · weak Wi-Fi"], problem_levels: ["warn"] } })).s.svg;
    assert.ok(orange.includes(P.orange) && !orange.includes(P.crit));
    const green = view("gateways", items("status:gateways", { value: 3, attrs: { level: "ok", ok_n: 3, problems: [], problem_levels: [] } })).s.svg;
    assert.match(texts(green), /3\/3/);
    assert.match(texts(green), /all fine/);
    assert.ok(green.includes(P.ok) && !green.includes(P.crit) && !green.includes(P.orange));
  });

  it("a press shows each problem gateway by name and reason, one after another, then the count again", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("gateways", items(), { sent });
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /Pracovna/);
    assert.match(texts(s.svg), /offline/);
    assert.match(texts(s.svg), /1 of 2/);
    await sleep(GW_STEP_MS + 120);
    assert.match(texts(s.svg), /Sklep/);
    assert.match(texts(s.svg), /radio update due/);
    assert.match(texts(s.svg), /2 of 2/);
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /1\/3/, "a press again: back at once");
    assert.equal(sent.length, 0);
  });

  it("all fine: a press says so", () => {
    const { v, s } = view("gateways", items("status:gateways", { value: 3, attrs: { level: "ok", ok_n: 3, problems: [], problem_levels: [] } }));
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /All fine/);
  });

  it("the summary never invents a level, a link or a number", () => {
    const it = items("status:gateways", { attrs: { level: "<b>", ok_n: 9, total: 3 } }).find((i) => i.id === "status:gateways")!;
    const s = houseSummary({ kind: "gateways", it, st: it.state, label: "G", forced: null, now: NOW, series: [], span: 3600, hold: false, allowed: true, minutes: 30,
      total: null, cycle: null, member: null, to: [], muteMinutes: 60, flip: null });
    assert.equal(s.state, "3/3");
    assert.equal(s.x.level, "ok");
  });
});

describe("(1.5.0) Zigbee & radio", () => {
  it("a fixed item under the Gateway health grant, a house kind", () => {
    assert.equal(FIXED_ITEM.radio, "status:radio");
    assert.ok(isHouseKind("radio"));
    assert.equal(items().find((i) => i.id === "status:radio")!.cap, "gateways");
  });

  it("interference orange with the noise above its baseline and the channel; jamming red; quiet green with the devices", () => {
    const warn = view("radio", items()).s.svg;
    assert.match(texts(warn), /Noisy/);
    assert.match(texts(warn), /-72 dBm · \+21 dB/);
    assert.match(texts(warn), /CH \| 15/);
    assert.ok(!texts(warn).includes("…"), texts(warn));
    assert.ok(warn.includes(P.orange) && !warn.includes(P.crit));
    const red = view("radio", items("status:radio", { attrs: { level: "crit", state: "jamming", noise: -55 } })).s.svg;
    assert.match(texts(red), /Jammed/);
    assert.ok(red.includes(P.crit));
    const quiet = view("radio", items("status:radio", { attrs: { level: "ok", state: "quiet", noise: -93 } })).s.svg;
    assert.match(texts(quiet), /Quiet/);
    assert.match(texts(quiet), /23 Zigbee devices/);
    assert.ok(!texts(quiet).includes("…"), texts(quiet));
    assert.ok(quiet.includes(P.ok) && !quiet.includes(P.orange) && !quiet.includes(P.crit));
    const open = view("radio", items("status:radio", { attrs: { level: "warn", state: "open" } })).s.svg;
    assert.match(texts(open), /Open/);
    assert.match(texts(open), /open to join/);
    const unk = view("radio", items("status:radio", { attrs: { level: "warn", state: "unknown", unknown: 2 } })).s.svg;
    assert.match(texts(unk), /2 unknown devices/);
  });

  it("a press shows the quieter channel and sends nothing", () => {
    const sent: Sent[] = [];
    const { v, s } = view("radio", items(), { sent });
    v.keyDown();
    v.keyUp();
    assert.match(texts(s.svg), /Channel 25/);
    assert.match(texts(s.svg), /11 dB quieter than 15/);
    assert.equal(sent.length, 0);
    const q = view("radio", items("status:radio", { attrs: { best: 15, gain: 0 } }));
    q.v.keyDown();
    q.v.keyUp();
    assert.match(texts(q.s.svg), /quietest/);
  });

  it("never takes a state, a word or a number it does not know", () => {
    const it = items("status:radio", { attrs: { state: "<script>", noise: "x", devices: -4 } }).find((i) => i.id === "status:radio")!;
    const s = houseSummary({ kind: "radio", it, st: it.state, label: "R", forced: null, now: NOW, series: [], span: 3600, hold: false, allowed: true, minutes: 30,
      total: null, cycle: null, member: null, to: [], muteMinutes: 60, flip: null });
    assert.equal(s.x.state, "quiet");
    assert.equal(s.x.noise, null);
    assert.equal(s.x.devices, 0);
    assert.ok(!JSON.stringify(s).includes("<script>"));
  });
});

describe("(1.6.0) Smoke detectors", () => {
  it("a fixed item, a house kind, needing a ZIGMon that says smoke (5.79)", () => {
    assert.equal(FIXED_ITEM.smoke, "house:smoke");
    assert.ok(isHouseKind("smoke"));
    assert.deepEqual(needs("smoke"), ["extended", "smoke"]);
    const old = view("smoke", items(), { features: ["extended", "timer", "summaries-5.59.4", "house-status"] });
    assert.match(texts(old.s.svg), /Needs ZIGMon/);
  });

  it("an alarm red with the detector's name; one offline orange; all clear green with how many", () => {
    const red = view("smoke", items()).s.svg;
    assert.match(texts(red), /ALARM/);
    assert.match(texts(red), /Smoke-Kuchyne/);
    assert.ok(red.includes(P.crit), "red");
    const off = view("smoke", items("house:smoke", { value: 0, attrs: { alarm: 0, offline: 1, names: [] } })).s.svg;
    assert.match(texts(off), /1 offline/);
    assert.ok(off.includes(P.orange) && !off.includes(P.crit));
    const calm = view("smoke", items("house:smoke", { value: 0, attrs: { alarm: 0, offline: 0, names: [] } })).s.svg;
    assert.match(texts(calm), /Clear/);
    assert.match(texts(calm), /3 detectors/);
    assert.ok(calm.includes(P.ok) && !calm.includes(P.crit) && !calm.includes(P.orange));
    assert.ok(!texts(calm).includes("…"), texts(calm));
  });

  it("a press asks again and sends nothing", () => {
    const sent: Sent[] = [];
    const { v } = view("smoke", items(), { sent });
    v.keyDown();
    v.keyUp();
    assert.equal(sent.length, 0);
  });

  it("never takes a word or a number it does not know", () => {
    const it = items("house:smoke", { attrs: { alarm: "x", detectors: -2, names: "<script>" } }).find((i) => i.id === "house:smoke")!;
    const s = houseSummary({ kind: "smoke", it, st: it.state, label: "S", forced: null, now: NOW, series: [], span: 3600, hold: false, allowed: true, minutes: 30,
      total: null, cycle: null, member: null, to: [], muteMinutes: 60, flip: null });
    assert.equal(s.x.alarm, 1);            // the value (1) said it, the bad attr did not
    assert.equal(s.x.total, 0);
    assert.deepEqual(s.x.names, []);
    assert.ok(!JSON.stringify(s).includes("<script>"));
  });
});
