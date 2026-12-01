/**
 * (1.3.6) The messages of the Light dial's and the Room page's property inspectors (ui/pi-extras.js):
 * the connection as every inspector shows it, and what may be picked - lights, rooms and scenes for a
 * dial, the rooms for a page. Connecting, pairing and the rest are the other inspectors' messages,
 * handled the same way (piapi.ts).
 */
import type { Hub } from "./hub.js";
import { dialFits, levelOf } from "./lightdial.js";
import { handlePi, statusMessage, type PiReply } from "./piapi.js";
import { roomDevices, roomsOf } from "./roompage.js";

export type ExtrasKind = "lightdial" | "roompage";

export function extrasCatalog(hub: Hub, kind: ExtrasKind): PiReply {
  if (kind === "roompage") {
    return {
      t: "catalog", kind, phase: hub.currentPhase,
      rooms: roomsOf(hub).map((r) => ({ id: r.id, name: r.name, devices: roomDevices(r.item, hub).length })),
    };
  }
  const items = hub.allItems().filter((i) => dialFits(i)).slice(0, 2000).map((i) => {
    const st = hub.state(i.id) ?? i.state;
    const lv = levelOf(i, st);
    return {
      id: i.id, name: i.name, room: i.room, kind: i.kind, allowed: i.allowed || i.kind === "room", on: lv.on,
      dimmable: lv.dimmable, ct: lv.hasCt, pct: lv.pct,
    };
  });
  return { t: "catalog", kind, phase: hub.currentPhase, items, features: { group: hub.supports("group-dim") === true } };
}

export async function extrasPiReplies(hub: Hub, kind: ExtrasKind, raw: unknown): Promise<PiReply[]> {
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) return [];
  const m = raw as Record<string, unknown>;
  if (m.t === "hello" || m.t === "catalog") return [statusMessage(hub), extrasCatalog(hub, kind)];
  // connecting, pairing, a certificate, an update: as every other inspector (its catalogue left out)
  if (!["connect", "cancel", "pin", "unpin", "disconnect", "retry", "update"].includes(String(m.t))) return [];
  const out = (await handlePi(hub, "control", raw)).filter((r) => r.t !== "catalog" && r.t !== "preview");
  if (out.some((r) => r.t === "status")) out.push(extrasCatalog(hub, kind));
  return out;
}
