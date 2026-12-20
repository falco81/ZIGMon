/**
 * The Look section's size rows: the kinds of text each action type draws, and (1.3.6) what a key draws
 * as it is set up - a Scene key showing its devices' watts draws a value and a unit, one drawn as a
 * Control key draws On / off, and every key that may show a switch's countdown draws its time.
 * The inspector lists exactly these; "Use for every … key" carries every one of them.
 */
import type { ActionKind } from "./views.js";
import type { TextRole } from "./svg.js";

type Kind = ActionKind;

/** The roles each action draws, and what it calls them (the order is the rows'). */
export const TEXT_ROLES_OF: Record<Kind, [TextRole, string][]> = {
  control: [["value", "On / off"], ["detail", "Value (W…)"], ["name", "Name"], ["room", "Room"]],
  reading: [["value", "Value"], ["unit", "Unit"], ["name", "Name"], ["room", "Room"], ["detail", "Note, min / max"]],
  // (1.3) drawn exactly as a Reading
  computed: [["value", "Value"], ["unit", "Unit"], ["name", "Name"], ["room", "Room"], ["detail", "Trend, min / max"]],
  thermostat: [["value", "Measured"], ["unit", "Unit"], ["detail", "Target"], ["mode", "Mode / preset"], ["name", "Name"], ["room", "Room"]],
  dimmer: [["value", "Brightness"], ["detail", "On / off"], ["name", "Name"], ["room", "Room"]],
  blinds: [["value", "Position"], ["detail", "Moving"], ["name", "Name"], ["room", "Room"]],
  scene: [["name", "Name"], ["room", "Room"]],
  status: [["value", "Value"], ["detail", "Detail"], ["name", "Name"]],
  power: [["value", "Power now"], ["unit", "Unit"], ["detail", "kWh today"], ["mode", "Span"], ["name", "Name"]],
  security: [["value", "Alerts"], ["unit", "Unit"], ["detail", "Blocked"], ["mode", "New today"], ["name", "Name"]],
  heatgroup: [["value", "Rooms heating"], ["mode", "Mode"], ["detail", "Min – max °C"], ["name", "Name"]],
  away: [["value", "Away / Home"], ["detail", "Lights & heating"], ["mode", "By the dates"], ["name", "Name"]],
  openings: [["value", "How many open"], ["unit", "Unit"], ["detail", "Which"], ["mode", "Heat escaping"], ["name", "Name"]],
  batteries: [["value", "How many low"], ["unit", "Unit"], ["detail", "The lowest"], ["name", "Name"]],
  zigbee: [["value", "Online / offline"], ["unit", "Unit"], ["detail", "Last dropped"], ["name", "Name"]],
  alerts: [["value", "Open alerts"], ["unit", "open"], ["detail", "Where / muted"], ["mode", "Severity"], ["name", "Name"]],
  energy: [["value", "Power / kWh"], ["unit", "Unit"], ["detail", "Cost today"], ["mode", "Span / today"], ["name", "Name"]],
  gateways: [["value", "Fine / all"], ["detail", "The problem"], ["mode", "1 of 2"], ["name", "Name"]],
  smoke: [["value", "Alarm / clear"], ["detail", "Which / how many"], ["name", "Name"]],
  radio: [["value", "State / devices"], ["unit", "Unit"], ["detail", "Noise / channel"], ["mode", "Channel"], ["name", "Name"]],
  timer: [["value", "Countdown"], ["unit", "min"], ["detail", "Off at"], ["name", "Name"], ["room", "Room"]],
  room: [["value", "Temperature"], ["unit", "°C"], ["detail", "Humidity & on"], ["mode", "Heating"], ["name", "Name"]],
  sms: [["value", "Count / word"], ["unit", "Unit"], ["detail", "From / to"], ["mode", "Unread"], ["name", "Name"], ["badge", "Unread badge"]],
  tvpower: [["value", "On / off"], ["detail", "App"], ["mode", "Press"], ["name", "Name"]],
  tvkey: [["value", "Key"], ["detail", "App / power"], ["mode", "Power word"], ["name", "Name"]],
  tvapp: [["value", "App"], ["detail", "On screen"], ["mode", "Power word"], ["name", "Name"]],
  tvremote: [["value", "App / key"], ["detail", "Detail"], ["mode", "Push"], ["name", "Name"]],
};

/** (1.3.6) The action types that may draw a switch's countdown (the Timer has its own ring). */
export const COUNTDOWN_KINDS = new Set<Kind>(["control", "reading", "computed", "dimmer", "scene"]);
/** (1.3.6) The action types that may say watts. */
export const WATTS_KINDS = new Set<Kind>(["control", "reading", "computed", "scene", "power"]);

/**
 * (1.3.6) The text rows of this key as it is set up: a Scene key showing its devices' watts draws a value and a
 * unit, one drawn as a Control key draws On / off; every key that may show a switch's countdown draws its time.
 */
export function textRolesNow(kind: Kind, s: Record<string, unknown>): [TextRole, string][] {
  let roles = [...TEXT_ROLES_OF[kind]];
  if (kind === "scene") {
    const state = s.sceneState ?? (s.showState === false ? "hidden" : "run");
    // (the other looks say the state big: Run, Done, On, Off - and under the watts, On / Off)
    const head: [TextRole, string][] = s.sceneShow === "power" ? [["value", "Power"], ["unit", "Unit"], ["detail", "On / off"]]
      : [["value", state === "control" ? "On / off" : state === "hidden" ? "State (other looks)" : "Run / done (other looks)"]];
    roles = [...head, ...roles];
  }
  if (COUNTDOWN_KINDS.has(kind) && s.countdownText !== false && !roles.some(([r]) => r === "badge")) roles.push(["badge", "Countdown time"]);
  return roles;
}

