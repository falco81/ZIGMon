/**
 * The house's own health on three keys (ZIGMon with "house-status" in hello):
 *
 *   Security alerts  (security:alerts)  the open security alerts - the IDS on the server in front and the
 *                    ESP32 gateways' Wi-Fi and (1.6.1) Bluetooth sniffers, raised in the last 24 hours - coloured by the most
 *                    serious: none green, low blue, medium orange, high red. A press opens that alert in
 *                    ZIGMon (its link, e.g. #alerts/<id>); a long press hushes the alert notifications for an
 *                    hour (again: heard again) - "Hush the alerts" granted for this deck, always held.
 *   Power & cost     (house:energy)     the house's power now with the last hour's graph; a press shows
 *                    today: kWh since midnight and its cost (ZIGMon's price per kWh), a press again goes back.
 *   Gateway health   (status:gateways)  green / orange / red over the ESP32 gateways and their radios, "2/3";
 *                    a press shows the problem gateways one by one, by name and a short reason, for ~5 s.
 *
 * What each says is worked out here from the item's state (a Summary, as extra.ts makes for the others); the
 * Classic drawing is house-render.ts; every other look draws the Summary as a Face. Server words are only
 * ever text; colours come from palette.ts or the user's own.
 */
import { fmtPower, hhmm, summaryOf, type ExtraCtx, type Summary, type Tone } from "./extra.js";
import { minutesWord, type HouseKind } from "./kinds.js";
import { P } from "./palette.js";
import type { AttrValue, Item, ItemState } from "./protocol.js";

/** How long a long press hushes the alerts (ZIGMon takes 15-240 minutes). */
export const ALERT_MUTE_MINUTES = 60;
/** Gateway health: each problem gateway on the key this long, the whole round at least GW_SHOW_MS. */
export const GW_STEP_MS = 1700;
export const GW_SHOW_MS = 5000;

/** The severities, least first, and the colour each is drawn in. */
export const SEVERITIES = ["none", "low", "medium", "high"] as const;
export type Severity = (typeof SEVERITIES)[number];
export const SEVERITY_COLOUR: Readonly<Record<Severity, string>> = { none: P.ok, low: P.info, medium: P.orange, high: P.crit };
const SEVERITY_TONE: Readonly<Record<Severity, Tone>> = { none: "ok", low: "info", medium: "warn", high: "crit" };
export const SEVERITY_WORD: Readonly<Record<Severity, string>> = { none: "None", low: "Low", medium: "Medium", high: "High" };
/** Beside the severity bars there is room for four letters. */
const SEVERITY_SHORT: Readonly<Record<Severity, string>> = { none: "", low: "Low", medium: "Med", high: "High" };
const LEVEL_COLOUR: Readonly<Record<string, string>> = { ok: P.ok, warn: P.orange, crit: P.crit };

const numOf = (v: AttrValue | undefined): number | null => (typeof v === "number" && Number.isFinite(v) ? v : null);
const strOf = (v: AttrValue | undefined): string => (typeof v === "string" ? v : "");
const listOf = (v: AttrValue | undefined): string[] => (Array.isArray(v) ? v : []);
const intOf = (v: AttrValue | undefined): number => Math.max(0, Math.round(numOf(v) ?? 0));

export function severityOf(v: AttrValue | undefined): Severity {
  return (SEVERITIES as readonly string[]).includes(v as string) ? (v as Severity) : "none";
}

/**
 * A link ZIGMon sent, as the plugin will open it: a hash route of the dashboard ("#alerts/5f3a9c01",
 * "#approvals/blocked") and nothing else - never a host, a scheme or a path of its own.
 */
export function safeLink(v: unknown): string | null {
  return typeof v === "string" && /^#[a-z]{2,24}(\/[A-Za-z0-9_-]{1,40}){0,2}$/.test(v) ? v : null;
}

/** The dashboard's address with a link: "https://zigmon.example/#alerts/5f3a9c01". */
export function dashboardUrl(base: string, link: string): string | null {
  const l = safeLink(link);
  if (!l || !/^https?:\/\/[^/?#\s]+(\/[^?#\s]*)?$/.test(base)) return null;
  return base.replace(/\/+$/, "") + "/" + l;
}

/** "52 min", "1 h", "1 h 5" left of a hush ending at `until`. */
export function leftWord(until: number, now: number): string {
  return minutesWord(Math.max(1, Math.ceil((until - now) / 60)));
}

/** kWh as the key says them: "0.42", "12.4", "124". */
export function fmtKwh(v: number): string {
  const a = Math.abs(v);
  return a < 10 ? v.toFixed(2) : a < 100 ? v.toFixed(1) : String(Math.round(v));
}

/** A cost as the key says it: "15.60 CZK", "1 240 Kč". */
export function fmtMoney(v: number, currency: string): string {
  const num = Math.abs(v) < 1000 ? v.toFixed(2) : String(Math.round(v)).replace(/\B(?=(\d{3})+(?!\d))/g, " ");
  return currency ? num + " " + currency : num;
}

/** What the key's own view adds: Power & cost on today (1), the gateway shown (its index), else null. */
export interface HouseCtx extends ExtraCtx {
  flip: number | null;
}

/** The Summary of one of the three keys: all good said in green - unless the user chose an Off colour, which then wins. */
export function houseSummary(c: HouseCtx): Summary {
  const s = houseRaw(c);
  return !s.active && s.offAccent && s.stateColour === P.ok ? { ...s, stateColour: null } : s;
}

function houseRaw(c: HouseCtx): Summary {
  const base = summaryOf(c);
  const { st } = c;
  const a = st.attrs;
  const f = c.forced;
  switch (c.kind as HouseKind) {
    case "alerts": {
      const open = f ? (f === "on" ? 3 : 0) : intOf(a.open ?? st.value);
      const sev: Severity = f === "on" ? "high" : f === "off" ? "none" : open ? (severityOf(a.severity) === "none" ? "medium" : severityOf(a.severity)) : "none";
      const until = numOf(a.muted_until);
      const muted = !f && until !== null && until > c.now;
      const lit = open > 0;
      // (1.6.1, ZIGMon 5.87) the Bluetooth sniffers' beside the Wi-Fi sniffers'
      const wifi = intOf(a.wifi), ble = numOf(a.ble) === null ? null : intOf(a.ble), ids = intOf(a.ids);
      const from = [wifi ? wifi + " Wi-Fi" : "", ble ? ble + " BT" : "", ids ? ids + " IDS" : ""].filter(Boolean).join(" · ");
      return {
        ...base, room: null, icon: lit ? "shieldAlert" : "shieldOk", accent: c.accent ?? SEVERITY_COLOUR[sev], tone: SEVERITY_TONE[sev], active: lit && base.online,
        // "alerts" in Classic; the other looks put the count alone beside a giant number (SHORT_UNIT)
        state: lit ? String(open) : "Quiet", unit: lit ? (open === 1 ? "alert" : "alerts") : "", stateColour: lit ? null : P.ok,
        detail: muted ? "Muted · " + leftWord(until!, c.now) : lit ? from || SEVERITY_WORD[sev] + " severity" : "no open alerts",
        mode: lit ? SEVERITY_SHORT[sev] : "", hold: false, allowed: true,
        x: { open, severity: sev, muted, until: muted ? until : null, wifi, ble, ids, latest: strOf(a.latest), latestAt: numOf(a.latest_at), link: safeLink(a.link) },
      };
    }
    case "energy": {
      const today = c.flip === 1;
      const w = f === "off" ? 0 : st.value ?? numOf(a.power);
      const kwh = f ? 4.82 : numOf(a.kwh_today);
      const cost = f ? 29.88 : numOf(a.cost_today);
      const cur = f ? "CZK" : strOf(a.currency);
      const on = f ? f === "on" : (w ?? 0) > 0;
      const p = fmtPower(w);
      const money = cost !== null ? fmtMoney(cost, cur) : null;
      const x = { today, kwh, cost, currency: cur, money, power: w, meters: intOf(a.meters) };
      if (today) {
        return {
          ...base, room: null, icon: "bolt", accent: c.accent ?? P.warn, tone: "info", active: base.online, hold: false, allowed: true,
          state: kwh !== null ? fmtKwh(kwh) : "—", unit: kwh !== null ? "kWh" : "", detail: kwh === null ? "counting…" : money ?? "no price set",
          mode: "today", series: [], level: null, x,
        };
      }
      return {
        ...base, room: null, icon: "bolt", accent: c.accent ?? P.warn, tone: on ? "info" : "idle", active: on && base.online, hold: false, allowed: true,
        state: p.num, unit: p.unit, detail: "", mode: "1 h", series: c.series, level: null, x,
      };
    }
    case "gateways": {
      const total = f ? 3 : intOf(a.total);
      const ok = f ? (f === "on" ? 2 : 3) : Math.min(total, intOf(a.ok_n ?? st.value));
      const level = f === "on" ? "crit" : f === "off" ? "ok" : strOf(a.level) in LEVEL_COLOUR ? strOf(a.level) : "ok";
      const problems = f === "on" ? ["Garage · offline"] : f === "off" ? [] : listOf(a.problems);
      const levels = f === "on" ? ["crit"] : listOf(a.problem_levels);
      const lit = level !== "ok";
      const at = c.flip !== null && problems.length ? c.flip % problems.length : null;
      const tone: Tone = level === "crit" ? "crit" : level === "warn" ? "warn" : "ok";
      // one problem: its name and reason; more: their names (the colour says how bad, a press says why)
      const names = problems.map((p) => (p.lastIndexOf(" · ") > 0 ? p.slice(0, p.lastIndexOf(" · ")) : p));
      const shown = problems.length === 1 ? problems[0]! : problems.length ? names.join(", ") : total ? "all fine" : "";
      if (at !== null) {
        // a press: the problem gateways one by one - its name big, the reason under it in its colour
        const one = problems[at]!;
        const cut = one.lastIndexOf(" · ");
        const lv = levels[at] ?? level;
        return {
          ...base, room: null, icon: "router", accent: c.accent ?? LEVEL_COLOUR[lv] ?? P.crit, tone: lv === "crit" ? "crit" : "warn", active: base.online, hold: false, allowed: true,
          state: cut > 0 ? one.slice(0, cut) : one, unit: "", detail: cut > 0 ? one.slice(cut + 3) : "", mode: at + 1 + " of " + problems.length, level: total ? ok / total : null,
          x: { ok, total, level, problems, levels, at, shownLevel: lv },
        };
      }
      return {
        ...base, room: null, icon: "router", accent: c.accent ?? LEVEL_COLOUR[level]!, tone, active: lit && base.online, hold: false, allowed: true,
        state: total ? ok + "/" + total : "—", unit: "", stateColour: lit ? null : P.ok, detail: shown,
        mode: "", level: total ? ok / total : null,
        x: { ok, total, level, problems, levels, at: null, shownLevel: level },
      };
    }
    case "radio": {
      // (1.5.0) the EFR32 radios' Zigbee monitor and Interference guard: the worst state, the devices heard, the noise
      const RSTATES = ["jamming", "interference", "open", "unknown", "quiet"];
      const state = f === "on" ? "interference" : f === "off" ? "quiet" : RSTATES.includes(strOf(a.state)) ? strOf(a.state) : "quiet";
      const level = state === "jamming" ? "crit" : state === "quiet" ? "ok" : "warn";
      const devices = f ? 14 : intOf(a.devices ?? st.value);
      const unknown = f ? 0 : intOf(a.unknown);
      const noise = f === "on" ? -71 : f === "off" ? -94 : numOf(a.noise);
      const baseline = f ? -94 : numOf(a.baseline);
      const ch = f ? 15 : numOf(a.channel);
      const best = f === "on" ? 25 : f ? 15 : numOf(a.best);
      const gain = f === "on" ? 9 : f ? 0 : numOf(a.gain);
      // the big word fits the key; the line under says the rest
      const WORD: Record<string, string> = { jamming: "Jammed", interference: "Noisy", open: "Open", unknown: "New", quiet: "Quiet" };
      const lit = level !== "ok";
      const tone: Tone = level === "crit" ? "crit" : level === "warn" ? "warn" : "ok";
      // the line under: the noise against its baseline, else the devices
      const above = noise !== null && baseline !== null ? Math.round(noise - baseline) : null;
      const noisy = noise !== null ? Math.round(noise) + " dBm" + (above !== null && above > 0 ? " · +" + above + " dB" : "") : "";
      const detail = state === "open" ? "open to join" : state === "unknown" ? (unknown > 1 ? unknown + " unknown devices" : "a device not known")
        : lit ? noisy : devices === 1 ? "1 Zigbee device" : devices + " Zigbee devices";
      return {
        ...base, room: null, icon: "radar", accent: c.accent ?? LEVEL_COLOUR[level]!, tone, active: lit && base.online, hold: false, allowed: true,
        state: WORD[state]!, unit: "", stateColour: lit ? null : P.ok, detail,
        mode: ch !== null ? "ch " + ch : "", level: null,
        x: { state, level, devices, unknown, noise, baseline, channel: ch, best, gain, gateways: intOf(a.gateways), perMin: numOf(a.per_min) },
      };
    }
    case "smoke": {
      // (1.6.0) the smoke, gas and CO detectors: all clear in green, an alarm in red with the detector's name
      const alarm = f === "on" ? 1 : f === "off" ? 0 : numOf(a.alarm) !== null ? intOf(a.alarm) : intOf(st.value);
      const total = f ? 3 : intOf(a.detectors);
      const offline = f ? 0 : intOf(a.offline);
      const testing = f ? 0 : intOf(a.testing);
      const names = f === "on" ? ["Smoke-Kuchyne"] : f ? [] : listOf(a.names);
      const level = alarm ? "crit" : offline ? "warn" : "ok";
      const lit = level !== "ok";
      const tone: Tone = level === "crit" ? "crit" : level === "warn" ? "warn" : "ok";
      const word = alarm ? "ALARM" : offline ? (offline === 1 ? "1 offline" : offline + " offline") : testing ? "Testing" : "Clear";
      const detail = alarm ? (names.length ? names.join(", ") : alarm + " in alarm")
        : total === 1 ? "1 detector" : total + " detectors";
      return {
        ...base, room: null, icon: "detector", accent: c.accent ?? LEVEL_COLOUR[level]!, tone, active: lit && base.online, hold: false, allowed: true,
        state: word, unit: "", stateColour: lit ? null : P.ok, detail, mode: "", level: total ? (total - alarm - offline) / total : null,
        x: { alarm, total, offline, testing, names, level },
      };
    }
  }
  return base;
}

/** The inspector's "Now" rows of the three. */
export function houseFacts(kind: HouseKind, it: Item, st: ItemState, s: Summary, now: number): [string, string][] {
  const rows: [string, string][] = [];
  const add = (k: string, v: string | number | null | undefined) => {
    if (v !== null && v !== undefined && String(v) !== "") rows.push([k, String(v)]);
  };
  const a = st.attrs;
  switch (kind) {
    case "alerts":
      add("Open", String(s.x.open) + (s.x.open ? " · " + SEVERITY_WORD[s.x.severity as Severity].toLowerCase() + " severity" : ""));
      add("Wi-Fi sniffers", s.x.wifi as number);
      add("Bluetooth sniffers", s.x.ble as number);
      add("IDS (24 h)", s.x.ids as number);
      add("Latest", (s.x.latest as string) || null);
      add("Raised", numOf(a.latest_at) !== null ? hhmm(numOf(a.latest_at)!) : null);
      add("Notifications", s.x.muted ? "hushed until " + hhmm(s.x.until as number) : "heard");
      add("A press", "opens the alert in ZIGMon");
      add("A long press", (it.act?.mute?.allowed ? "" : "(not allowed here) ") + (s.x.muted ? "lets them be heard again" : "hushes them for 1 hour"));
      break;
    case "energy":
      add("Now", fmtPower(s.x.power as number | null).num + " " + fmtPower(s.x.power as number | null).unit);
      add("Today", s.x.kwh !== null ? fmtKwh(s.x.kwh as number) + " kWh" : "not counted yet");
      add("Cost today", (s.x.money as string | null) ?? "no price set in ZIGMon");
      add("Meters", s.x.meters as number);
      add("A press", s.x.today ? "back to the power now" : "today's kWh and cost");
      break;
    case "radio": {
      const x = s.x as Record<string, number | string | null>;
      add("State", ({ jamming: "jamming", interference: "interference on the channel", open: "the network is open to join", unknown: "a device it does not know", quiet: "quiet" } as Record<string, string>)[String(x.state)]);
      add("Zigbee devices", x.devices as number);
      add("Channel", x.channel as number | null);
      add("Noise", x.noise !== null ? x.noise + " dBm" + (x.baseline !== null ? " (usually " + x.baseline + ")" : "") : null);
      add("Frames / min", x.perMin as number | null);
      add("Quietest", x.best !== null && x.best !== x.channel ? "channel " + x.best + ((x.gain as number) > 0 ? ", " + x.gain + " dB quieter" : "") : x.best !== null ? "this one" : null);
      add("Gateways", x.gateways as number);
      add("A press", "shows the quietest channel");
      break;
    }
    case "smoke": {
      const x = s.x as Record<string, unknown>;
      add("Detectors", x.total as number);
      add("In alarm", (x.alarm as number) ? (x.names as string[]).join(", ") || String(x.alarm) : "none");
      add("Offline", (x.offline as number) || null);
      add("Testing now", (x.testing as number) || null);
      add("A press", "asks again");
      break;
    }
    case "gateways":
      add("Fine", s.state);
      for (const p of s.x.problems as string[]) add("·", p);
      add("A press", (s.x.problems as string[]).length ? "shows each problem on the key" : "says all is fine");
      break;
  }
  void now;
  return rows;
}

/** How long a Gateway health press keeps the problems on the key, for `count` of them. */
export function gatewayShowMs(count: number): number {
  return Math.max(GW_SHOW_MS, count * GW_STEP_MS);
}
