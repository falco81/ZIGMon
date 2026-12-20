/**
 * The Classic drawing of Security alerts, Power & cost and Gateway health (house-status.ts), in the frame
 * the other summaries share (extra-render.ts: the tile, a small picture beside it, the big words, a detail,
 * the name at the foot) and House power's frame for the power with its graph. Every text through text(),
 * every colour from palette.ts or the user's own.
 */
import { powerKey, segments, summaryKey, toneColour } from "./extra-render.js";
import type { Summary } from "./extra.js";
import { SEVERITIES, type Severity } from "./house-status.js";
import { P } from "./palette.js";
import { fitSized, sized, type ClassicOpts } from "./render.js";
import { fit, icon, ONE, rect, text } from "./svg.js";

export function renderHouse(s: Summary, o: ClassicOpts = {}): string {
  switch (s.kind) {
    case "alerts":
      return alertsKey(s, o);
    case "energy":
      return s.x.today ? todayKey(s, o) : powerKey(s, o);
    case "gateways":
      return gatewaysKey(s, o);
    case "radio":
      return radioKey(s, o);
    case "smoke":
      return smokeKey(s, o);
    default:
      return summaryKey(s, o, () => "");
  }
}

/** Security alerts: a three-step severity meter beside the shield, lit up to the most serious; muted, a bell struck through on the tile. */
function alertsKey(s: Summary, o: ClassicOpts): string {
  const sev = (s.x.severity as Severity) ?? "none";
  const step = SEVERITIES.indexOf(sev);
  const muted = s.x.muted === true && s.online && (o.info?.mode ?? true);
  // the hush: a small round badge on the tile's corner, as Windows & doors marks heat escaping
  const corner = muted ? `<circle cx="58" cy="16" r="11.5" fill="${P.bg}"/><circle cx="58" cy="16" r="9.5" fill="${P.panel2}" stroke="${P.dim}" stroke-width="1.4"/>`
    + icon("bellOff", 52, 10, 12, P.text, 2.1) : "";
  return summaryKey(s, o, (i, c, m) => {
    if (!i.graph && !i.mode) return "";
    let out = "";
    // a bigger icon leaves less beside it: the bars need 24 px, the word 22 more
    const bars = i.graph && m.w >= 24;
    if (bars) {
      // three bars rising, the ones up to the severity in its colour (none: one quiet green bar)
      for (let k = 0; k < 3; k++) {
        const h = 7 + k * 4.5, x = m.x + k * 8.5;
        const on = step >= k + 1 || (step === 0 && k === 0);
        out += rect(x, 56 - h, 6, h, 2, on ? (step === 0 ? (s.offAccent ?? P.ok) : c) : P.line, on ? "" : `fill-opacity="0.9"`);
      }
    }
    const word = i.mode ? s.mode : "";
    const dx = bars ? 30 : 0;
    if (word && m.w - dx >= 22) {
      const z = sized(o.ts ?? ONE, "mode", 11.5, 14);
      out += text(m.x + dx, 55, fit(word.toUpperCase(), z, m.w - dx, 750), { size: z, weight: 750, fill: c, spacing: 0.6, role: "mode" });
    }
    return out;
  }, muted ? P.dim : s.active ? s.accent : undefined, undefined, corner);
}

/** Power & cost, today: the kWh since midnight big, the cost under it, "TODAY" beside the tile. */
function todayKey(s: Summary, o: ClassicOpts): string {
  return summaryKey(s, o, (i, c, m) => {
    if (!i.mode || m.w < 40) return "";
    const z = sized(o.ts ?? ONE, "mode", 11.5, 14);
    return icon("calendar", m.x, 42, 14, c, 2) + text(m.x + 18, 54, fit("Today", z, m.w - 18, 750), { size: z, weight: 750, fill: c, role: "mode" });
  }, s.x.money ? P.text : P.dim);
}

/** Gateway health: a segment for each gateway beside the router (the fine ones green); a press: "1 of 2" and each one's name and reason. */
function gatewaysKey(s: Summary, o: ClassicOpts): string {
  const cycling = s.x.at !== null && s.x.at !== undefined;
  return summaryKey(s, o, (i, c, m) => {
    const total = Number(s.x.total) || 0;
    if (cycling && i.mode && m.w >= 22) {
      const z = sized(o.ts ?? ONE, "mode", 12, 15);
      return text(m.x, 55, fit(s.mode, z, m.w, 750), { size: z, weight: 750, fill: c, role: "mode" });
    }
    if (!i.graph || !total || cycling || m.w < 16) return "";
    return segments(m.x, 46, m.w, 8, total, Number(s.x.ok) || 0, s.offAccent && !s.active ? s.offAccent : P.ok, s.active ? c : P.line);
  }, s.active ? toneColour(s) : undefined, (i, c) => {
    // the reason or the names, whole: a smaller size before it is ever cut
    if (!i.detail || !s.detail || !s.online) return "";
    const T = o.ts ?? ONE;
    // "Sklep · radio update due" too long for the key even smaller: the reason alone, which matters more
    const cut = s.detail.lastIndexOf(" · ");
    let f = fitSized(T, "detail", s.detail, [13, 12, 11], 118, 650);
    if (f.text !== s.detail && cut > 0) f = fitSized(T, "detail", s.detail.slice(cut + 3), [13, 12, 11], 118, 650);
    return text(14, 113 + (f.size - 13) * 0.4, f.text, { size: f.size, weight: cycling ? 650 : 600, fill: s.active ? c : P.dim, role: "detail" });
  });
}


/**
 * (1.5.0) Zigbee & radio: beside the radar a noise meter - five bars from the floor (-100 dBm) up to the channel's
 * noise, the ones above its usual level in the state's colour - and the channel under it; the devices heard or the
 * trouble big, the noise against its baseline under.
 */
function radioKey(s: Summary, o: ClassicOpts): string {
  const noise = typeof s.x.noise === "number" ? s.x.noise : null;
  const baseline = typeof s.x.baseline === "number" ? s.x.baseline : null;
  return summaryKey(s, o, (i, c, m) => {
    let out = "";
    const bars = i.graph && noise !== null && m.w >= 22;
    if (bars) {
      // -100 dBm no bar, -50 dBm all five; lit to the noise, those past the baseline in the state's colour
      const lit = Math.max(1, Math.min(5, Math.round((noise! + 100) / 10)));
      const usual = baseline !== null ? Math.max(0, Math.min(5, Math.round((baseline + 100) / 10))) : lit;
      for (let k = 0; k < 5; k++) {
        const h = 5 + k * 3.2, x = m.x + k * 4.6;
        const on = k < lit;
        const col = !on ? P.line : k >= usual && s.active ? c : s.offAccent && !s.active ? s.offAccent : P.ok;
        out += rect(x, 56 - h, 3.2, h, 1.2, col, on ? "" : `fill-opacity="0.9"`);
      }
    }
    const dx = bars ? 26 : 0;
    const ch = typeof s.x.channel === "number" ? String(s.x.channel) : "";
    if (i.mode && ch && m.w - dx >= 16) {
      // the channel: its number, "CH" small over it
      const z = sized(o.ts ?? ONE, "mode", 13, 16);
      out += text(m.x + dx, 41, "CH", { size: sized(o.ts ?? ONE, "unit", 8, 10), weight: 750, fill: P.muted, spacing: 0.8, role: "unit" })
        + text(m.x + dx, 56, fit(ch, z, m.w - dx, 750), { size: z, weight: 750, fill: s.active ? c : P.text, role: "mode" });
    }
    return out;
  }, s.active ? toneColour(s) : undefined, (i, c) => {
    // the line under, whole: a smaller size before it is ever cut, then its first part alone
    if (!i.detail || !s.detail || !s.online) return "";
    const T = o.ts ?? ONE;
    let f = fitSized(T, "detail", s.detail, [13, 12, 11], 118, 650);
    const cut = s.detail.indexOf(" · ");
    if (f.text !== s.detail && cut > 0) f = fitSized(T, "detail", s.detail.slice(0, cut), [13, 12, 11], 118, 650);
    return text(14, 113 + (f.size - 13) * 0.4, f.text, { size: f.size, weight: 600, fill: s.active ? c : P.dim, role: "detail" });
  });
}

/**
 * (1.6.0) Smoke detectors: a segment for each detector beside the detector icon (the clear ones green, the rest in the
 * state's colour); ALARM big in red with the detector's name under it, else Clear and how many.
 */
function smokeKey(s: Summary, o: ClassicOpts): string {
  return summaryKey(s, o, (i, c, m) => {
    const total = Number(s.x.total) || 0;
    if (!i.graph || !total || m.w < 16) return "";
    const fine = total - (Number(s.x.alarm) || 0) - (Number(s.x.offline) || 0);
    return segments(m.x, 46, m.w, 8, total, Math.max(0, fine), s.offAccent && !s.active ? s.offAccent : P.ok, s.active ? c : P.line);
  }, s.active ? toneColour(s) : undefined, (i, c) => {
    if (!i.detail || !s.detail || !s.online) return "";
    const f = fitSized(o.ts ?? ONE, "detail", s.detail, [13, 12, 11], 118, 650);
    return text(14, 113 + (f.size - 13) * 0.4, f.text, { size: f.size, weight: s.active ? 650 : 600, fill: s.active ? c : P.dim, role: "detail" });
  });
}
