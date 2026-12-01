import type { Hub } from "./hub.js";
import type { NoticeModel } from "./render.js";

/**
 * (1.3.6) What a key or dial of the new actions shows instead of its content while there is nothing
 * to show: not connected, pairing, switched off, this deck not approved yet - the same words every
 * other key says (views.ts), in one place for the Light dial and the Room page.
 */
export function phaseNotice(hub: Hub, deckId: string): NoticeModel | { pair: string } | null {
  const code = hub.pairCode;
  if (code) return { pair: code };
  switch (hub.currentPhase) {
    case "setup":
    case "unpaired":
      return { icon: "zigmon", title: "Connect", lines: ["to ZIGMon in this", "key's settings"], tone: "info" };
    case "pairing":
      return { icon: "hourglass", title: "Pairing…", lines: ["asking ZIGMon"], tone: "info" };
    case "cert":
      return { icon: "shieldAlert", title: "Certificate", lines: ["check it in the", "key's settings"], tone: "warn" };
    case "off":
      return { icon: "lock", title: "Switched off", lines: ["allow it in ZIGMon", "Settings → Stream Deck"], tone: "warn" };
    case "revoked":
      return { icon: "unlink", title: "Disconnected", lines: ["pair again in the", "key's settings"], tone: "crit" };
    case "denied":
      return { icon: "close", title: "Denied", lines: ["ZIGMon refused", "this Stream Deck"], tone: "crit" };
    case "connecting":
      return { icon: "refresh", title: "Connecting…", lines: [], tone: "muted" };
    case "offline":
      return { icon: "wifiOff", title: "ZIGMon offline", lines: ["reconnecting…"], tone: "crit" };
    case "online":
      break;
  }
  if (hub.deckIsApproved(deckId) === false) return { icon: "deck", title: "Approve deck", lines: ["in ZIGMon →", "Settings → Stream Deck"], tone: "warn" };
  return null;
}
