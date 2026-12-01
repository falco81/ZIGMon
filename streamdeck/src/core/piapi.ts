/**
 * The messages between the property inspectors and the plugin (sendToPlugin /
 * sendToPropertyInspector). The inspectors never talk to ZIGMon themselves and never see
 * the key: they ask the plugin, which answers with what may be shown.
 */
import { cleanGlyph } from "./glyphs.js";
import type { Hub } from "./hub.js";
import { fits, type ActionKind } from "./views.js";

export type PiRequest =
  | { t: "hello" }
  | { t: "catalog" }
  | { t: "preview" }
  | { t: "connect"; address: string }
  | { t: "cancel" }
  | { t: "pin"; fingerprint: string }
  | { t: "unpin" }
  | { t: "disconnect" }
  | { t: "retry" }
  | { t: "update" }
  /** (1.3) This action type's default sizes, text and elements ({ textValue: 150, sizeIcon: 120, ... }; {} clears them). */
  | { t: "sizeDefaults"; sizes: Record<string, number> }
  /** (1.3.5) The key drawn with this icon (null = Automatic), lit and unlit, for the icon picker's preview. */
  | { t: "glyph"; glyph: string | null }
  /** (1.3.6) Every key's countdown (frame, time) and watts (decimals, unit, kW); a part left out is kept, {} clears it. */
  | { t: "lookDefaults"; countdown?: { frame?: boolean; text?: boolean }; power?: Record<string, string> };

/** (1.3.5) What draws the key with another icon: lit and unlit, or null (no key, or a notice on it). */
export type GlyphPreview = (glyph: string | null) => { on: string; off: string } | null;

export type PiReply = Record<string, unknown> & { t: string };

export function statusMessage(hub: Hub): PiReply {
  return { t: "status", status: hub.status() as unknown as Record<string, unknown> };
}

export function catalogMessage(hub: Hub, kind: ActionKind): PiReply {
  const items = hub.allItems().filter((i) => fits(kind, i)).map((i) => {
    const st = hub.state(i.id) ?? i.state;
    return {
      id: i.id, name: i.name, room: i.room, kind: i.kind, icon: i.icon, cap: i.cap, allowed: i.allowed, hold: i.hold,
      actions: i.actions, attrs: i.attrs, valueText: st.valueText, on: st.on, online: st.online, ...(i.act ? { act: i.act } : {}),
      // (1.3.3) a lamp that does not report: its state assumed (the Light key's choices say so)
      ...(st.attrs.assumed === true ? { assumed: true } : {}),
      // (1.3) a computed value: what over what, for the Computed builder
      ...(i.calc ? { calc: { ...i.calc } } : {}),
      // (1.3.2) a TV: its apps, for the TV App picker
      ...(i.tv ? { tv: { apps: i.tv.apps.map((a) => ({ ...a })), ...(i.tv.brand ? { brand: i.tv.brand } : {}), ...(i.tv.keys ? { keys: [...i.tv.keys] } : {}) } } : {}),
    };
  });
  const msg: PiReply = { t: "catalog", kind, rooms: hub.allRooms().map((r) => r.name), items, phase: hub.currentPhase };
  // (1.3) Away / Home: the switches it may turn off as well, each under its own capability
  if (kind === "away") msg.extras = awayChoices(hub);
  // (1.3) SMS, Write new: ZIGMon's contacts and groups for the picker (no numbers), or null when it sent none
  if (kind === "sms") {
    const b = hub.smsBook();
    msg.sms = b ? { contacts: b.contacts.map((c) => ({ ...c })), groups: [...b.groups] } : null;
  }
  return msg;
}

/** (1.3) What an Away key may switch off with it: whatever can be switched off, but the summaries and Away itself. */
export function awayChoices(hub: Hub): Record<string, unknown>[] {
  return hub.allItems().filter((i) => i.actions.includes("off") && (i.cap === "switch" || i.cap === "dim") && fits("control", i)).slice(0, 500).map((i) => ({
    id: i.id, name: i.name, room: i.room, kind: i.kind, icon: i.icon, cap: i.cap, allowed: i.allowed, hold: i.hold,
  }));
}

/** (1.3) The sizes (text and elements) every key of this action type draws with unless it sets its own. */
export function sizeDefaultsMessage(hub: Hub, kind: ActionKind): PiReply {
  return { t: "sizeDefaults", kind, sizes: hub.sizeDefaults(kind) ?? {} };
}

/** (1.3.6) Every key's countdown and watts, as the plugin keeps them. */
export function lookDefaultsMessage(hub: Hub): PiReply {
  return { t: "lookDefaults", countdown: hub.countdownDefaults?.() ?? { frame: true, text: true }, power: hub.powerDefaults?.() ?? {} };
}

/** What a preview function gives: the key as it is, and (1.1) the Look section's pictures. */
export type Preview = () => string | { image: string; looks?: unknown; facts?: unknown; elems?: unknown } | null;

export function previewMessage(preview?: Preview): PiReply[] {
  const p = preview?.();
  if (!p) return [];
  if (typeof p === "string") return [{ t: "preview", image: p }];
  return [{ t: "preview", image: p.image, ...(p.looks ? { looks: p.looks } : {}), ...(p.facts ? { facts: p.facts } : {}), ...(p.elems ? { elems: p.elems } : {}) }];
}

/** (1.3.5) The icon picker's preview: only one of GLYPHS (else Automatic) is drawn, and only our own pictures go back. */
export function glyphMessage(raw: unknown, draw?: GlyphPreview): PiReply[] {
  const g = cleanGlyph(raw) ?? null;
  const p = draw?.(g);
  if (!p || !p.on.startsWith("data:image/svg+xml") || !p.off.startsWith("data:image/svg+xml")) return [];
  return [{ t: "glyph", glyph: g ?? "auto", on: p.on, off: p.off }];
}

export async function handlePi(hub: Hub, kind: ActionKind, raw: unknown, preview?: Preview, glyph?: GlyphPreview): Promise<PiReply[]> {
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) return [];
  const m = raw as Record<string, unknown>;
  switch (m.t) {
    case "hello":
      return [statusMessage(hub), catalogMessage(hub, kind), sizeDefaultsMessage(hub, kind), lookDefaultsMessage(hub), ...previewMessage(preview)];
    case "preview":
      return previewMessage(preview);
    case "catalog":
      return [catalogMessage(hub, kind)];
    case "connect": {
      const r = await hub.connect(typeof m.address === "string" ? m.address : "");
      return [{ t: "connect", ok: r.ok, error: r.error ?? "" }, statusMessage(hub)];
    }
    case "cancel":
      hub.cancelPairing();
      return [statusMessage(hub)];
    case "pin": {
      const r = await hub.pinCertificate(typeof m.fingerprint === "string" ? m.fingerprint : "");
      return [{ t: "pin", ok: r.ok, error: r.error ?? "" }, statusMessage(hub)];
    }
    case "unpin":
      await hub.unpin();
      return [statusMessage(hub)];
    case "disconnect":
      await hub.disconnect();
      return [statusMessage(hub), catalogMessage(hub, kind)];
    case "retry":
      hub.retryNow();
      return [statusMessage(hub)];
    case "update":
      void hub.installUpdate();
      return [statusMessage(hub)];
    case "glyph":
      return glyphMessage(m.glyph, glyph);
    case "sizeDefaults": {
      const sizes = m.sizes && typeof m.sizes === "object" && !Array.isArray(m.sizes) ? (m.sizes as Record<string, unknown>) : {};
      await hub.setSizeDefaults(kind, sizes);
      return [sizeDefaultsMessage(hub, kind), ...previewMessage(preview)];
    }
    case "lookDefaults": {
      if (m.countdown !== undefined) await hub.setCountdownDefaults(m.countdown);
      if (m.power !== undefined) await hub.setPowerDefaults(m.power);
      return [lookDefaultsMessage(hub), ...previewMessage(preview)];
    }
    default:
      return [];
  }
}
