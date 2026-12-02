/**
 * 1.3.6: a key that opens its window in ZIGMon Notifier on this computer (a topic overview, or one TV's remote) and
 * closes it pressed again - the press option kept strictly, the URI built only of the fixed names and a well-formed TV
 * id, a press that launches it (and sends nothing to ZIGMon), every key as it was unless chosen, the app's "open" file
 * read strictly, the key's mark, and the file watched only while such a key is shown.
 */
import assert from "node:assert/strict";
import { afterEach, describe, it } from "node:test";
import type { Command } from "../src/core/client.js";
import type { Hub } from "../src/core/hub.js";
import {
  APP_TOPICS, APP_TOPIC_WORDS, answerWords, appOpenNow, appPressUri, handlerExe, launchApp, launchPlan, listenOpen, openMark, opensApp, parseOpenFile, setLauncher,
  setOpenReader, setOpenWatcher, APP_ANSWER_MS, openWindows, topicChoices, topicFor, topicUri, tvUri, uriAsks, type AppAnswer,
} from "../src/core/deckapp.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { normalizeAction } from "../src/core/settings.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { extendedItems, MockSurface, sampleItems } from "./fake-zigmon.js";

const NOW = Math.floor(Date.now() / 1000);
const TV = "tv:0a1b2c3d4e5f";

function hubOf(items: Item[], sent: unknown[]): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [1, 2, 3],
    series: () => null, supports: () => true, deckIsApproved: () => true, resubscribe: () => sent.push("resubscribe"), retryNow: () => undefined,
    allItems: () => [...map.values()], allRooms: () => [],
    command: async (c: Omit<Command, "deck">) => {
      sent.push(c);
      return { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
}

const items = (): Item[] => [...sampleItems(), ...extendedItems(NOW)].map((r) => parseItem(r));
const views: ActionView[] = [];
function key(kind: ActionKind, settings: Record<string, unknown>, sent: unknown[] = []) {
  const s = new MockSurface("Keypad", "D");
  const v = new ActionView(kind, hubOf(items(), sent), s, settings);
  v.draw(true);
  views.push(v);
  return { v, s, sent };
}

afterEach(() => {
  for (const v of views.splice(0)) v.dispose();
  setLauncher(null);
  setOpenWatcher(null);
});

describe("the press option, kept strictly", () => {
  it("only onPress \"app\" and a known topic are kept; nothing else", () => {
    assert.deepEqual(normalizeAction({ onPress: "app", appTopic: "zigbee" }), { onPress: "app", appTopic: "zigbee" });
    assert.deepEqual(normalizeAction({ onPress: "APP", appTopic: "../x" }), {});
    assert.deepEqual(normalizeAction({ onPress: "zigmon-notifier://toggle/power", appTopic: 3 }), {});
    assert.deepEqual(normalizeAction({}), {}, "an existing key: no option, as before");
  });
  it("the informational and TV keys offer it; the others do not", () => {
    for (const k of ["security", "openings", "batteries", "zigbee", "power", "heatgroup", "away", "status", "room", "sms", "alerts", "energy", "gateways", "tvremote", "tvpower"])
      assert.ok(opensApp(k), k);
    for (const k of ["control", "reading", "thermostat", "dimmer", "blinds", "scene", "timer", "computed", "tvkey", "tvapp"]) assert.ok(!opensApp(k), k);
  });
  it("each key's own window; ZIGMon status, Room and SMS may choose another", () => {
    assert.equal(topicFor("security"), "security");
    assert.equal(topicFor("heatgroup"), "heating");
    assert.equal(topicFor("away"), "heating");
    assert.equal(topicFor("status"), "security");
    assert.equal(topicFor("status", "zigbee"), "zigbee");
    assert.equal(topicFor("security", "zigbee"), "security", "a key with a window of its own keeps it");
    assert.equal(topicFor("control"), null);
  });
  it("(1.3.9) Gateway health opens the gateways' own window; Zigbee network its list or its map", () => {
    assert.equal(topicFor("gateways"), "gateways", "1.3.8 opened the Zigbee network");
    assert.equal(appPressUri("gateways", { onPress: "app" }, "status:gateways"), "zigmon-notifier://toggle/gateways");
    assert.equal(topicFor("zigbee"), "zigbee", "the list, unless the map is chosen");
    assert.equal(topicFor("zigbee", "zigbeemap"), "zigbeemap");
    assert.equal(appPressUri("zigbee", { onPress: "app", appTopic: "zigbeemap" }, "status:zigbee"), "zigmon-notifier://toggle/zigbeemap");
    assert.equal(topicFor("zigbee", "power"), "zigbee", "the Zigbee key opens the Zigbee network only");
    assert.deepEqual([...topicChoices("zigbee")], ["zigbee", "zigbeemap"]);
    assert.ok(!topicChoices("status").includes("zigbeemap") && !topicChoices("room").includes("gateways"), "the others: the six overviews, as before");
    assert.equal(topicFor("status", "zigbeemap"), "security");
    assert.deepEqual(normalizeAction({ onPress: "app", appTopic: "zigbeemap" }), { onPress: "app", appTopic: "zigbeemap" });
  });
});

describe("(1.4.1) Power & cost may open the Energy & prices window", () => {
  it("power now unless chosen; Energy & prices when chosen; nothing else", () => {
    assert.equal(topicFor("energy"), "power", "as before: the house's power now");
    assert.equal(appPressUri("energy", { onPress: "app" }, "status:energy"), "zigmon-notifier://toggle/power");
    assert.equal(topicFor("energy", "energy"), "energy");
    assert.equal(appPressUri("energy", { onPress: "app", appTopic: "energy" }, "status:energy"), "zigmon-notifier://toggle/energy");
    assert.deepEqual([...topicChoices("energy")], ["power", "energy"]);
    assert.equal(topicFor("energy", "security"), "power", "only its two windows");
    assert.equal(topicFor("power", "energy"), "power", "House power keeps its own");
    assert.ok(!topicChoices("status").includes("energy"), "the others: the six overviews, as before");
    assert.deepEqual(normalizeAction({ onPress: "app", appTopic: "energy" }), { onPress: "app", appTopic: "energy" });
    assert.equal(APP_TOPIC_WORDS.energy, "Energy & prices");
  });
  it("the open mark and the app's answer know the window", () => {
    const open = parseOpenFile(JSON.stringify({ v: 1, topics: ["energy"], tvs: [], said: { at: 1, view: "energy", ok: true } }));
    assert.ok(open.topics.has("energy"));
    assert.equal(open.said?.view, "energy");
    assert.ok(appOpenNow("energy", { onPress: "app", appTopic: "energy" }, "status:energy", open));
    assert.ok(!appOpenNow("energy", { onPress: "app" }, "status:energy", open), "the power key's mark is the power window's");
  });
});

describe("the URI: only fixed names and a well-formed TV id", () => {
  it("topics", () => {
    for (const t of APP_TOPICS) assert.equal(topicUri(t), "zigmon-notifier://toggle/" + t);
    assert.throws(() => topicUri("settings" as never));
  });
  it("a TV, its id checked; anything else none", () => {
    assert.equal(tvUri(TV), "zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f");
    assert.equal(tvUri("remote:c0ffee654321:c3d901"), "zigmon-notifier://toggle/tv?id=remote%3Ac0ffee654321%3Ac3d901");
    for (const bad of ["tv:0A1B2C3D4E5F", "tv:0a1b", "tv:0a1b2c3d4e5f&x=1", "remote:c0ffee654321:C3", "tv:../../x", "", "calc.exe"])
      assert.equal(tvUri(bad), null, bad);
  });
  it("what a press launches", () => {
    assert.equal(appPressUri("security", {}, "status:security"), null, "unchosen: nothing");
    assert.equal(appPressUri("security", { onPress: "app" }, "status:security"), "zigmon-notifier://toggle/security");
    assert.equal(appPressUri("room", { onPress: "app", appTopic: "openings" }, "room:r1"), "zigmon-notifier://toggle/openings");
    assert.equal(appPressUri("tvremote", { onPress: "app" }, TV), "zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f");
    assert.equal(appPressUri("tvremote", { onPress: "app" }, "tv:bad"), null);
    assert.equal(appPressUri("tvremote", { onPress: "app" }, undefined), null);
  });
  it("only our own URIs are launched", () => {
    const got: string[] = [];
    setLauncher((u) => got.push(u));
    assert.equal(launchApp("https://example.com"), false);
    assert.equal(launchApp("zigmon-notifier://toggle/power" + "x".repeat(200)), false);
    assert.equal(launchApp("zigmon-notifier://toggle/power"), true);
    assert.deepEqual(got, ["zigmon-notifier://toggle/power"]);
    setLauncher(null);
    assert.equal(launchApp("zigmon-notifier://toggle/power"), false, "no launcher (not Windows): no");
  });
});

describe("a press", () => {
  it("set to open the app: the URI, and nothing to ZIGMon - no hold, not even the held acknowledgement", () => {
    const got: string[] = [];
    setLauncher((u) => got.push(u));
    const { v, sent } = key("security", { onPress: "app" });
    v.keyDown();
    v.keyUp();
    v.keyDown();
    v.keyUp();
    assert.deepEqual(got, ["zigmon-notifier://toggle/security", "zigmon-notifier://toggle/security"], "each press toggles in the app");
    assert.deepEqual(sent.filter((x) => typeof x === "object"), []);
  });
  it("a Batteries key, as always unless chosen: a press asks ZIGMon again, nothing is launched", () => {
    const got: string[] = [];
    setLauncher((u) => got.push(u));
    const { v, sent } = key("batteries", {});
    v.keyDown();
    v.keyUp();
    assert.deepEqual(got, []);
    assert.ok(sent.includes("resubscribe"));
  });
  it("a heating key, as always unless chosen: its next mode is sent", async () => {
    setLauncher(() => assert.fail("launched"));
    const { v, sent } = key("away", {});
    v.keyDown();
    v.keyUp();
    await new Promise((r) => setTimeout(r, 20));
    assert.ok(sent.some((x) => typeof x === "object" && (x as Command).action === "toggle"), JSON.stringify(sent));
  });
  it("a TV Remote key set to open: that TV's remote", () => {
    const got: string[] = [];
    setLauncher((u) => got.push(u));
    const { v, sent } = key("tvremote", { onPress: "app", item: TV });
    v.keyDown();
    v.keyUp();
    assert.deepEqual(got, ["zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f"]);
    assert.deepEqual(sent.filter((x) => typeof x === "object"), []);
  });
  it("no launcher (not on Windows): the key says so", () => {
    const { v, s } = key("power", { onPress: "app" });
    v.keyDown();
    v.keyUp();
    assert.equal(s.alerts, 1);
  });
});

describe("the app's open file and the key's mark", () => {
  it("read strictly", () => {
    const o = parseOpenFile('{"v":1,"topics":["power","nope",3],"tvs":["tv:0a1b2c3d4e5f","tv:BAD"]}');
    assert.deepEqual([...o.topics], ["power"]);
    assert.deepEqual([...o.tvs], [TV]);
    for (const bad of [null, "", "{", "[]", '{"v":2,"topics":["power"]}', "x".repeat(5000)]) assert.equal(parseOpenFile(bad).topics.size, 0);
  });
  it("whether a key's window is open", () => {
    const o = parseOpenFile('{"v":1,"topics":["heating"],"tvs":["tv:0a1b2c3d4e5f"]}');
    assert.ok(appOpenNow("away", { onPress: "app" }, "house:away", o));
    assert.ok(!appOpenNow("away", {}, "house:away", o), "a key not set to open never shows the mark");
    assert.ok(!appOpenNow("security", { onPress: "app" }, "status:security", o));
    assert.ok(appOpenNow("tvpower", { onPress: "app" }, TV, o));
  });
  it("the mark sits before the end of the picture, and the picture is otherwise the same", () => {
    const svg = '<svg xmlns="http://www.w3.org/2000/svg" width="144" height="144"><rect/></svg>';
    const m = openMark(svg);
    assert.ok(m.startsWith(svg.slice(0, -6)) && m.endsWith("</svg>") && m.includes('cx="128"'));
  });
  it("watched only while a key set to open is shown; its picture changes when its window opens", () => {
    let started = 0, stopped = 0;
    let push: (t: string | null) => void = () => undefined;
    setOpenWatcher((changed) => {
      started++;
      push = changed;
      return () => stopped++;
    });
    const plain = key("security", {});
    assert.equal(started, 0, "an ordinary key watches nothing");
    const { v, s } = key("security", { onPress: "app" });
    assert.equal(started, 1);
    const before = s.images.at(-1);
    push('{"v":1,"topics":["security"],"tvs":[]}');
    assert.notEqual(s.images.at(-1), before, "redrawn with the mark");
    assert.ok(Buffer.from(String(s.images.at(-1)).split(",")[1] ?? "", "base64").toString().includes('cx="128"')
      || decodeURIComponent(String(s.images.at(-1))).includes('cx="128"'));
    v.setSettings({});
    assert.equal(stopped, 1, "the last such key gone: the watch stops");
    plain.v.dispose();
    void listenOpen;
  });
});

// ------------------------------------------------------------------ (1.3.7) the launch that reaches the app on real Windows

describe("1.3.7: the press reaches the app's own exe, and the key hears back", () => {
  const REG = "\r\nHKEY_CURRENT_USER\\Software\\Classes\\zigmon-notifier\\shell\\open\\command\r\n"
    + "    (Default)    REG_SZ    \"C:\\Users\\jana\\AppData\\Local\\Programs\\ZIGMon Notifier\\ZigmonNotifier.exe\" --deck \"%1\"\r\n\r\n";
  const EXE = "C:\\Users\\jana\\AppData\\Local\\Programs\\ZIGMon Notifier\\ZigmonNotifier.exe";
  it("reads the exe from the command the app registers - that shape only", () => {
    assert.equal(handlerExe(REG), EXE);
    assert.equal(handlerExe(REG.replace("(Default)", "(Výchozí)")), EXE, "a Windows in another language names the default value otherwise");
    assert.equal(handlerExe(REG.replace("ZigmonNotifier.exe", "ZigmonNotifier (1).exe")), EXE.replace(".exe", " (1).exe"));
    for (const bad of [null, "", "ERROR: The system was unable to find the specified registry key or value.",
      REG.replace("--deck \"%1\"", "--deck \"%1\" & calc"), REG.replace("\"C:\\", "\"\\\\server\\"), REG.replace(".exe\"", ".bat\""),
      REG.replace("--deck", "--evil"), REG.replace("\\ZIGMon Notifier\\", "\\..\\..\\"), "    (Default)    REG_SZ    (value not set)"]) {
      assert.equal(handlerExe(bad), null, String(bad));
    }
  });
  it("starts the exe with --deck and the URI as an argument list (no shell, no explorer.exe)", () => {
    const exe = "C:\\Apps\\ZigmonNotifier.exe";
    assert.deepEqual(launchPlan("zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f", exe),
      { file: exe, args: ["--deck", "zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f"] });
    assert.deepEqual(launchPlan(topicUri("power"), exe), { file: exe, args: ["--deck", "zigmon-notifier://toggle/power"] });
    assert.equal(launchPlan(topicUri("power"), null), null, "not registered: nothing is started");
    for (const bad of ["https://x", "zigmon-notifier://toggle/power\" & calc", "zigmon-notifier://toggle/a b", "zigmon-notifier://toggle/" + "x".repeat(200)]) {
      assert.equal(launchPlan(bad, exe), null, bad);
    }
  });
  it("the TV key's URI is the id ZIGMon's TV list uses (tv:<12 hex>), read back by what the app says", () => {
    assert.equal(tvUri(TV), "zigmon-notifier://toggle/tv?id=tv%3A0a1b2c3d4e5f");
    assert.deepEqual(uriAsks(tvUri(TV)!), ["tv", TV]);
    assert.deepEqual(uriAsks(tvUri("remote:c0ffee654321:c3d901")!), ["tv", "remote:c0ffee654321:c3d901"]);
    assert.deepEqual(uriAsks(topicUri("power")), ["power", null]);
  });
  it("not registered: the key says the app is not set up for it", () => {
    const got: AppAnswer[] = [];
    setLauncher((_u, failed) => failed("notregistered"));
    assert.equal(launchApp(tvUri(TV)!, (r) => got.push(r), 50), true);
    assert.deepEqual(got, ["notregistered"]);
    assert.deepEqual(answerWords("notregistered")?.[0], "App not set up");
  });
  it("no answer in the open file within the wait: App not answering", async () => {
    setOpenWatcher(() => () => undefined);
    const got: AppAnswer[] = [];
    setLauncher(() => undefined);
    launchApp(tvUri(TV)!, (r) => got.push(r), 40);
    await new Promise((r) => setTimeout(r, 80));
    assert.deepEqual(got, ["noanswer"]);
    assert.equal(answerWords("noanswer")?.[0], "App not answering");
  });
  it("the app refused this TV (its words in the file) or opened it", () => {
    let push: (t: string | null) => void = () => undefined;
    setOpenWatcher((changed) => { push = changed; return () => undefined; });
    const got: AppAnswer[] = [];
    setLauncher(() => undefined);
    launchApp(tvUri(TV)!, (r) => got.push(r), 1000);
    push(JSON.stringify({ v: 1, topics: [], tvs: [], said: { at: Date.now(), view: "tv", id: TV, ok: false, why: "notv" } }));
    assert.deepEqual(got, ["notv"]);
    assert.equal(answerWords("notv")?.[0], "Not allowed for this TV");
    launchApp(tvUri(TV)!, (r) => got.push(r), 1000);
    push(JSON.stringify({ v: 1, topics: [], tvs: [TV] }));
    assert.deepEqual(got, ["notv", "ok"]);
    assert.equal(answerWords("ok"), null);
    assert.equal(parseOpenFile('{"v":1,"topics":[],"tvs":[],"said":{"at":1,"view":"tv","id":"tv:BAD","ok":false,"why":"<b>"}}').said?.why, null);
  });
});

// ------------------------------------------------------------------ (1.3.8) a second press closed the window, and the key said "App not answering"

describe("1.3.8: the press that closes the window is heard, even when the watch missed the app's write", () => {
  it("waits long enough for a second copy of the app's exe to start on a real Windows", () => {
    assert.ok(APP_ANSWER_MS >= 8000, String(APP_ANSWER_MS));
  });
  it("the window open, a press, the watch silent: the file read again at the end of the wait says it closed - no alert", async () => {
    let push: (t: string | null) => void = () => undefined;
    setOpenWatcher((changed) => { push = changed; return () => undefined; });
    const un = listenOpen(() => undefined);
    push(JSON.stringify({ v: 1, topics: ["power"], tvs: [] }));
    let file = JSON.stringify({ v: 1, topics: ["power"], tvs: [] });
    setOpenReader(async () => file);
    const got: AppAnswer[] = [];
    setLauncher(() => undefined);
    launchApp(topicUri("power"), (r) => got.push(r), 40);
    file = JSON.stringify({ v: 1, topics: [], tvs: [], said: { at: Date.now(), view: "power", id: null, ok: true } });   // written; no event
    await new Promise((r) => setTimeout(r, 100));
    assert.deepEqual(got, ["ok"]);
    assert.equal(openWindows().topics.has("power"), false, "and the key's mark taken off");
    // nothing changed at all (the file still says what came of an earlier press): App not answering, as before
    file = JSON.stringify({ v: 1, topics: [], tvs: [], said: { at: Date.now() - 60000, view: "power", id: null, ok: true } });
    launchApp(topicUri("power"), (r) => got.push(r), 40);
    await new Promise((r) => setTimeout(r, 100));
    assert.deepEqual(got, ["ok", "noanswer"]);
    // the file not there: App not answering
    setOpenReader(async () => null);
    launchApp(topicUri("security"), (r) => got.push(r), 40);
    await new Promise((r) => setTimeout(r, 100));
    assert.deepEqual(got, ["ok", "noanswer", "noanswer"]);
    setOpenReader(null);
    un();
  });
});

describe("1.3.8: the app's file with a byte order mark (as the app 1.4.8 wrote it)", () => {
  it("is read all the same", () => {
    const t = "\uFEFF" + JSON.stringify({ v: 1, topics: ["power"], tvs: [], said: { at: 5, view: "power", id: null, ok: true } });
    const r = parseOpenFile(t);
    assert.equal(r.topics.has("power"), true);
    assert.equal(r.said?.ok, true);
  });
});

