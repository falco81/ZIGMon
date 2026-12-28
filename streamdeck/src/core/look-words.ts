/**
 * The words the property inspector's Look card uses - what each action calls its pieces of information, the
 * graph's spans, the action types' and elements' names, the colours' tabs - shared with ZIGMon's own editor of a
 * gateway's deck tiles (src/render/tile.ts), so both offer the same choices in the same words. No DOM, no Node.
 */
import type { ActionKind } from "./views.js";
import type { ElemRole } from "./svg.js";
import { ACCENTS, P } from "./palette.js";
import { BUSY_COLOUR, lookFor } from "./render.js";
import { calcLook, parseCalcId } from "./calc.js";

type Kind = ActionKind;

/** What each action calls its pieces of information, and which it has. */
export const INFO: Record<Kind, [string, string, string][]> = {
  control: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "On / off", "power"], ["showDetail", "Value (W…)", "bolt"], ["showGraph", "Level bar", "dial"], ["showBattery", "Battery", "battery"]],
  reading: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "gauge"], ["showDetail", "Trend", "trendUp"], ["showGraph", "Graph", "pulse"], ["showBattery", "Battery", "battery"]],
  thermostat: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Measured", "thermo"], ["showDetail", "Target", "thermostat"], ["showMode", "Mode / preset", "layers"], ["showGraph", "Temperature graph", "pulse"]],
  dimmer: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "On / off", "power"], ["showDetail", "Brightness %", "sun"], ["showGraph", "Level bar", "dial"]],
  blinds: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "Position", "blinds"], ["showDetail", "Moving", "down"], ["showGraph", "Window", "window"]],
  scene: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"]],
  status: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "heart"], ["showDetail", "Detail", "info"]],
  // (1.3, ZIGMon 5.59.4)
  power: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Power now", "bolt"], ["showDetail", "kWh today", "sun"], ["showGraph", "Graph", "pulse"], ["showMode", "Span", "clock"]],
  security: [["showIcon", "Shield", "shield"], ["showName", "Name", "edit"], ["showState", "Alerts", "bell"], ["showDetail", "Blocked", "wall"], ["showMode", "New today", "clock"], ["showGraph", "Alert dots", "grid"]],
  heatgroup: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Rooms heating", "flame"], ["showMode", "Mode", "layers"], ["showDetail", "Min – max °C", "thermo"], ["showGraph", "Rooms bar", "dial"]],
  away: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Away / Home", "home"], ["showDetail", "Lights & heating", "bulbOn"], ["showMode", "By the dates", "calendar"]],
  openings: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "How many open", "windowOpen"], ["showDetail", "Which", "door"], ["showMode", "Heat escaping", "flame"], ["showGraph", "Sensors bar", "dial"]],
  batteries: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "How many low", "batteryLow"], ["showDetail", "The lowest", "battery"], ["showGraph", "Its level", "dial"]],
  zigbee: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Online / offline", "mesh"], ["showDetail", "Last dropped", "wifiOff"], ["showGraph", "Online bar", "dial"]],
  alerts: [["showIcon", "Shield", "shield"], ["showName", "Name", "edit"], ["showState", "Open alerts", "bell"], ["showDetail", "Where / muted", "bellOff"], ["showMode", "Severity", "alert"], ["showGraph", "Severity bars", "gauge"]],
  energy: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Power / kWh", "bolt"], ["showDetail", "Cost today", "calendar"], ["showGraph", "Last hour", "pulse"], ["showMode", "Span / today", "clock"]],
  gateways: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Fine / all", "router"], ["showDetail", "The problem", "alert"], ["showGraph", "Gateways bar", "dial"]],
  smoke: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Alarm / clear", "alert"], ["showDetail", "Which / how many", "edit"], ["showGraph", "Detectors bar", "dial"]],
  radio: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "State / devices", "radio"], ["showDetail", "Noise / channel", "alert"], ["showGraph", "Noise meter", "dial"], ["showMode", "Channel", "dial"]],
  timer: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "Countdown", "stopwatch"], ["showDetail", "Off at", "clock"], ["showGraph", "Ring", "dial"], ["showBattery", "Battery", "battery"]],
  room: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Temperature", "thermo"], ["showDetail", "Humidity & on", "drop"], ["showMode", "Heating", "flame"]],
  sms: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Count / word", "message"], ["showDetail", "From / to", "person"], ["showMode", "Unread", "inbox"]],
  computed: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "sigma"], ["showDetail", "Trend", "trendUp"], ["showGraph", "Graph", "pulse"]],
  // (1.3.2) the Samsung TVs
  tvpower: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "On / off", "power"], ["showDetail", "App", "apps"], ["showMode", "Press", "hand"], ["showGraph", "Small TV", "tv"]],
  tvkey: [["showIcon", "Key icon", "remote"], ["showName", "Name", "edit"], ["showState", "Key", "edit"], ["showDetail", "App / power", "apps"], ["showMode", "Power word", "power"], ["showGraph", "Small TV", "tv"]],
  tvapp: [["showIcon", "Icon", "apps"], ["showName", "Name", "edit"], ["showState", "App", "apps"], ["showDetail", "On screen", "tv"], ["showMode", "Power word", "power"], ["showGraph", "Small TV", "tv"]],
  tvremote: [["showIcon", "Pad / icon", "remote"], ["showName", "Name", "edit"], ["showState", "App / key", "apps"], ["showDetail", "Detail", "info"], ["showMode", "Push", "hand"], ["showGraph", "Small TV", "tv"]],
};

export const SPAN_WORDS: [number, string][] = [[3600, "1 h"], [21600, "6 h"], [86400, "24 h"], [604800, "7 d"]];

/** What a key of each action type is called, for "every … key". */
export const ACTION_WORDS: Record<Kind, string> = {
  control: "Control", reading: "Reading", thermostat: "Thermostat", dimmer: "Dimmer", blinds: "Blinds", scene: "Scene", status: "ZIGMon status",
  power: "House power", security: "Security", heatgroup: "Heating", away: "Away / Home", openings: "Windows & doors", batteries: "Batteries",
  zigbee: "Zigbee", timer: "Timer", room: "Room", sms: "SMS", computed: "Computed", alerts: "Security alerts", energy: "Power & cost", gateways: "Gateway health", radio: "Zigbee & radio", smoke: "Smoke detectors",
  tvpower: "TV Power", tvkey: "TV Key", tvapp: "TV App", tvremote: "TV Remote",
};

/** What each element is called in the rows. */
export const ELEM_WORDS: Record<ElemRole, string> = { icon: "Icon", badges: "Badges", graph: "Graph", meter: "Gauge / ring", bar: "Level bar" };

/** The named colours as the grid shows them: round the colour wheel, the quiet ones last. */
export const SWATCH_ORDER = ["red", "coral", "orange", "peach", "amber", "gold", "yellow", "lime", "green", "mint", "teal", "cyan", "sky", "blue",
  "indigo", "lavender", "purple", "magenta", "pink", "rose", "brown", "slate", "silver", "white"];

export const COLOUR_TAB_WORDS: Record<ColourTab, string> = { on: "On colour", off: "Off colour", busy: "Working colour" };

/** (1.3.4) What Auto means on each tab, under the chip. */
export const AUTO_WORDS: Record<ColourTab, string> = { on: "the item's own", off: "the look's own", busy: "amber" };

export type ColourTab = "on" | "off" | "busy";
/** (1.3.4) The colour tabs a key has: a lock's Control key also the Working colour (drawn while its command is on its way). */
export function colourTabsOf(kind: Kind, itemKind: string | undefined): ColourTab[] {
  return kind === "control" && itemKind === "lock" ? ["on", "off", "busy"] : ["on", "off"];
}

/** What Auto means for each colour: the item's own On colour as its key draws it, the look's grey off, amber working. */
export function autoColourOf(tab: ColourTab, kind: Kind, it: { id: string; kind: string; icon: string; on?: boolean | null; calc?: unknown } | undefined, smsMode?: unknown): string {
  if (tab === "off") return P.muted;
  if (tab === "busy") return BUSY_COLOUR;
  if (kind === "dimmer") return P.warn;
  if (kind === "thermostat") return P.orange;
  if (kind === "blinds") return P.purple;
  if (kind === "reading") return P.water;
  if (kind === "computed") return calcLook(it && typeof it.calc === "object" ? parseCalcId(it.id) ?? undefined : undefined).accent;
  if (kind === "status") return P.ok;
  // (1.3) the new actions' own colours, as their keys draw them
  const own: Partial<Record<Kind, string>> = {
    power: P.warn, security: P.crit, heatgroup: P.orange, away: ACCENTS.indigo!.colour, openings: P.warn, batteries: P.warn, zigbee: P.warn, timer: P.water, room: P.info,
    sms: smsMode === "status" ? ACCENTS.indigo!.colour : P.info,
  };
  if (own[kind]) return own[kind]!;
  return it ? lookFor(it.kind, it.icon, it.on).accent : P.info;
}
