import type { Item, ItemAction, ItemState } from "./protocol.js";

/**
 * (1.3.6) A lock's key (a Control key on a gateway's lock, e.g. a Yeelock): what it says - locked,
 * unlocked, jammed or unknown, and its battery - and the two presses unlocking asks for.
 *
 * Unlock and open are pressed twice within UNLOCK_WINDOW_MS: the first press shows "Press again to
 * unlock" for the window and (with a ZIGMon that arms it, feature "unlock-twice") tells ZIGMon, which
 * unlocks only on the second; the second press within the window is the real one. With an older
 * ZIGMon the first press sends nothing at all. Locking is one press.
 */
export const UNLOCK_WINDOW_MS = 1500;

/** The actions of a lock that open it - the ones pressed twice. */
export const UNLOCKS: readonly ItemAction[] = ["unlock", "open"];
export const isUnlock = (a: string): boolean => (UNLOCKS as readonly string[]).includes(a);

export type LockState = "locked" | "unlocked" | "jammed" | "unknown";

/** The lock's state in one word: ZIGMon's lock_state (1.3.6), else its on (on = unlocked). */
export function lockState(st: ItemState | undefined): LockState {
  const w = st?.attrs.lock_state;
  if (w === "locked" || w === "unlocked" || w === "jammed" || w === "unknown") return w;
  if (st?.attrs.jammed === true) return "jammed";
  return st?.on === true ? "unlocked" : st?.on === false ? "locked" : "unknown";
}

export const LOCK_WORDS: Readonly<Record<LockState, string>> = { locked: "Locked", unlocked: "Unlocked", jammed: "Jammed", unknown: "Unknown" };

/** The battery, as a key says it ("87%"), or "" when the lock does not say. */
export function lockBattery(st: ItemState | undefined): string {
  const b = typeof st?.battery === "number" ? st.battery : typeof st?.attrs.battery === "number" ? st.attrs.battery : null;
  return b === null || !Number.isFinite(b) ? "" : Math.max(0, Math.min(100, Math.round(b))) + "%";
}

/** What a lock's key shows: the word, the battery beside it, and whether that battery is low (≤ 20 %). */
export function lockFace(st: ItemState | undefined): { state: LockState; word: string; battery: string; low: boolean } {
  const state = lockState(st);
  const battery = lockBattery(st);
  return { state, word: LOCK_WORDS[state], battery, low: battery !== "" && parseInt(battery, 10) <= 20 };
}

/** Whether this item is a lock whose unlock this deck may ask: its own grant of "unlock", where ZIGMon says one. */
export function unlockGranted(it: Item, action: ItemAction): boolean {
  const g = it.act?.[action];
  return g ? g.allowed : it.allowed;
}

/**
 * The two presses: press() says what this press is - "arm" (the first: show the prompt, the window
 * starts) or "confirm" (the second, within the window). A press after the window arms again.
 */
export class DoublePress {
  private armedAt: number | null = null;
  private timer: ReturnType<typeof setTimeout> | null = null;

  constructor(
    private readonly onExpire: () => void = () => undefined,
    readonly windowMs = UNLOCK_WINDOW_MS,
    private readonly now: () => number = Date.now,
  ) {}

  get armed(): boolean {
    return this.armedAt !== null && this.now() - this.armedAt <= this.windowMs;
  }

  press(): "arm" | "confirm" {
    const t = this.now();
    if (this.armedAt !== null && t - this.armedAt <= this.windowMs) {
      this.reset();
      return "confirm";
    }
    this.armedAt = t;
    if (this.timer) clearTimeout(this.timer);
    this.timer = setTimeout(() => {
      this.timer = null;
      this.armedAt = null;
      this.onExpire();
    }, this.windowMs);
    (this.timer as { unref?: () => void }).unref?.();
    return "arm";
  }

  reset(): void {
    this.armedAt = null;
    if (this.timer) clearTimeout(this.timer);
    this.timer = null;
  }
}
