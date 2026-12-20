/**
 * ZIGMon for Stream Deck - the plugin's entry point. Registers the actions (twenty-four with 1.4's Light dial and Room page), connects to
 * the Stream Deck app, then starts the one shared connection to ZIGMon (core/hub.ts).
 */
import streamDeck from "@elgato/streamdeck";
import { execFile, spawn } from "node:child_process";
import { mkdirSync, watch, type FSWatcher } from "node:fs";
import { readFile } from "node:fs/promises";
import { homedir, hostname, tmpdir } from "node:os";
import { join } from "node:path";
import {
  AwayAction, BatteriesAction, BlindsAction, ComputedAction, ControlAction, DimmerAction, HeatGroupAction, OpeningsAction, PowerAction, ReadingAction, RoomAction,
  SceneAction, SecurityAction, SmsAction, StatusAction, ThermostatAction, TimerAction, TvAppAction, TvKeyAction, TvPowerAction, TvRemoteAction, ZigbeeAction,
} from "./actions/index.js";
import { useHub } from "./actions/base.js";
import { handlerExe, HANDLER_KEY, launchPlan, setLauncher, setOpenReader, setOpenWatcher } from "./core/deckapp.js";
import { AlertsAction, EnergyAction, GatewaysAction, RadioAction, SmokeAction } from "./actions/house.js";
import { LightDialAction, RoomPageAction } from "./actions/extras.js";
import { sendStatus } from "./actions/pi-bridge.js";
import type { DeckInfo } from "./core/client.js";
import { NodeTransport } from "./core/http.js";
import { Hub } from "./core/hub.js";
import { DpapiProtector, FakeProtector } from "./core/secrets.js";
import type { GlobalSettings } from "./core/settings.js";

// "info", never "trace": trace would log every message, the stored (encrypted) key among them
streamDeck.logger.setLevel("info");
const log = streamDeck.logger.createScope("zigmon");

function decks(): DeckInfo[] {
  return streamDeck.devices.toArray().map((d) => ({
    id: d.id, type: Number(d.type), name: d.name, cols: d.size?.columns ?? 0, rows: d.size?.rows ?? 0,
  }));
}

const hub = new Hub({
  store: {
    load: () => streamDeck.settings.getGlobalSettings(),
    save: (g: GlobalSettings) => streamDeck.settings.setGlobalSettings(g),
  },
  // the plugin is for Windows; elsewhere (development only) the key is merely obscured
  protector: process.platform === "win32" ? new DpapiProtector() : new FakeProtector(),
  transport: (a) => new NodeTransport(a),
  decks,
  computer: () => hostname(),
  log: (m) => log.info(m),
  tempDir: () => process.env.TEMP || tmpdir(),
  open: async (path) => {
    // Stream Deck owns .streamDeckPlugin files: opening one asks to install it
    const child = spawn("explorer.exe", [path], { detached: true, windowsHide: true, shell: false, stdio: "ignore" });
    child.on("error", () => log.warn("could not open the downloaded update"));
    child.unref();
  },
  // Security alerts: the alert in ZIGMon, in the browser
  openUrl: (url) => void streamDeck.system.openUrl(url).catch(() => log.warn("could not open the dashboard")),
});
useHub(hub);

// (1.3.6) a key that opens a window of ZIGMon Notifier on this computer, and the app's small "open" file watched only
// while such a key is shown. (1.3.7) The URI goes straight to the app's own exe - the one it registered for its URI under
// HKCU, read with reg.exe (no shell) - as `--deck <uri>`; explorer.exe with a custom scheme proved unreliable.
if (process.platform === "win32") {
  const reg = join(process.env.SystemRoot || process.env.windir || "C:\\Windows", "System32", "reg.exe");
  setLauncher((uri, failed) => {
    execFile(reg, ["query", HANDLER_KEY, "/ve"], { windowsHide: true, timeout: 4000, maxBuffer: 8192 }, (err, out) => {
      const plan = launchPlan(uri, err ? null : handlerExe(String(out)));
      if (!plan) {
        log.warn("the desktop app has not registered its Stream Deck link (ZIGMon does not allow it, or it is not set up)");
        failed("notregistered");
        return;
      }
      const child = spawn(plan.file, plan.args, { detached: true, windowsHide: false, shell: false, stdio: "ignore" });
      child.on("error", () => {
        log.warn("could not start the desktop app");
        failed("noanswer");
      });
      child.unref();
    });
  });
  const folder = join(process.env.LOCALAPPDATA || join(homedir(), "AppData", "Local"), "ZIGMon Notifier");
  setOpenReader(() => readFile(join(folder, "deck-open.json"), "utf8").then((t) => (t.length <= 4096 ? t : null), () => null));
  setOpenWatcher((changed) => {
    let timer: ReturnType<typeof setTimeout> | null = null;
    const read = () => {
      timer = null;
      readFile(join(folder, "deck-open.json"), "utf8").then((t) => changed(t.length <= 4096 ? t : null), () => changed(null));
    };
    let w: FSWatcher | null = null;
    try {
      mkdirSync(folder, { recursive: true });
      w = watch(folder, { persistent: false }, (_e, name) => {
        if (name && String(name).toLowerCase() !== "deck-open.json") return;
        if (!timer) timer = setTimeout(read, 80);
      });
      w.on("error", () => undefined);
    } catch {
      w = null;
    }
    read();
    return () => {
      if (timer) clearTimeout(timer);
      w?.close();
    };
  });
}

let pending: ReturnType<typeof setTimeout> | null = null;
hub.onStatus(() => {
  if (pending) return;
  pending = setTimeout(() => {
    pending = null;
    void sendStatus(hub).catch(() => undefined);
  }, 200);
});

streamDeck.actions.registerAction(new ControlAction());
streamDeck.actions.registerAction(new ReadingAction());
streamDeck.actions.registerAction(new ThermostatAction());
streamDeck.actions.registerAction(new DimmerAction());
streamDeck.actions.registerAction(new BlindsAction());
streamDeck.actions.registerAction(new SceneAction());
streamDeck.actions.registerAction(new StatusAction());
// (1.3, ZIGMon 5.59.4)
for (const a of [new PowerAction(), new SecurityAction(), new HeatGroupAction(), new AwayAction(), new OpeningsAction(), new BatteriesAction(),
  new ZigbeeAction(), new TimerAction(), new RoomAction(), new SmsAction(), new ComputedAction()]) streamDeck.actions.registerAction(a);
// (1.3.2) the Samsung TVs
for (const a of [new TvPowerAction(), new TvKeyAction(), new TvAppAction(), new TvRemoteAction()]) streamDeck.actions.registerAction(a);
// (1.3.6) the Light dial (a light, a room or a scene on a Stream Deck + dial) and the Room page keys
for (const a of [new LightDialAction(), new RoomPageAction()]) streamDeck.actions.registerAction(a);

// the house's own health: Security alerts, Power & cost, Gateway health
for (const a of [new AlertsAction(), new EnergyAction(), new GatewaysAction(), new RadioAction(), new SmokeAction()]) streamDeck.actions.registerAction(a);

streamDeck.system.onSystemDidWakeUp(() => hub.retryNow());
streamDeck.devices.onDeviceDidConnect(() => hub.resubscribe());

await streamDeck.connect();
await hub.start();
