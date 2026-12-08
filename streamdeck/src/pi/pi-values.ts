/**
 * (1.3.6) What the property inspector saves for a chip, and how it reads a number back - kept apart
 * from the page (pi.ts) so a test can drive them. A chip's value is a word on the page ("30"); the
 * settings that are numbers must be saved as numbers, or the page reads them back as unset: the
 * "Long press: on for N minutes" switch turned itself off the moment a time was picked.
 */

/** The settings a chip saves as a number. */
export const NUMERIC = new Set(["pickSeconds", "span", "step", "decimals", "minutes", "muteMinutes", "lightBright", "lightKelvin", "longMinutes"]);

/** The value a chip saves under `key`. */
export function chipValue(key: string, v: string): string | number {
  return NUMERIC.has(key) ? Number(v) : v;
}

/** The most minutes a long press may ask for: ZIGMon's timer's limit. */
export const LONG_MINUTES_MOST = 720;

/**
 * The minutes of "Long press: on for N minutes" as the settings hold them, or null (off). A number
 * in a string (as a chip of 1.3.6 saved it) counts too, as the plugin itself reads it.
 */
export function longMinutesOf(s: Record<string, unknown>): number | null {
  const raw = s.longMinutes;
  if (raw === undefined || raw === null || raw === "" || typeof raw === "boolean") return null;
  const v = typeof raw === "number" ? raw : Number(raw);
  return Number.isInteger(v) && v >= 1 && v <= LONG_MINUTES_MOST ? v : null;
}
