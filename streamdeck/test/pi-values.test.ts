/**
 * 1.3.6 fix: "Long press: on for N minutes" in a Control key's inspector. Picking a time (a chip) saved
 * the minutes as a word ("30"): the page then read the setting as unset - the section collapsed and the
 * switch went off - and so it stayed when the inspector was opened again. A chip of a number setting saves
 * a number now, and the page reads the minutes as the plugin does.
 */
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { describe, it } from "node:test";
import { fileURLToPath } from "node:url";
import { normalizeAction } from "../src/core/settings.js";
import { chipValue, longMinutesOf, NUMERIC } from "../src/pi/pi-values.js";

const here = dirname(fileURLToPath(import.meta.url));
const piSource = readFileSync(join(here, "..", "..", "src", "pi", "pi.ts"), "utf8");

/** The page's save: the patch over the settings, unset keys dropped (pi.ts saveSettings). */
function save(settings: Record<string, unknown>, patch: Record<string, unknown>): Record<string, unknown> {
  const s: Record<string, unknown> = { ...settings, ...patch };
  for (const k of Object.keys(s)) if (s[k] === undefined) delete s[k];
  return s;
}

describe("1.3.6 fix: Long press: on for N minutes stays on when a time is picked", () => {
  it("the switch on, a chip, typed minutes: still on, with those minutes - after a save, a reopen (JSON) and the plugin's own reading", () => {
    let s: Record<string, unknown> = { item: "Plug-1" };
    assert.equal(longMinutesOf(s), null, "off at first");
    s = save(s, { longMinutes: 30 });                          // the switch: on, at 30 min
    for (const chip of ["5", "10", "15", "30", "60", "120"]) {
      s = save(s, { longMinutes: chipValue("longMinutes", chip) });
      const reopened = JSON.parse(JSON.stringify(s)) as Record<string, unknown>;
      assert.equal(longMinutesOf(reopened), Number(chip), "on after picking " + chip);
      assert.equal(normalizeAction(reopened).longMinutes, Number(chip), "the key does the long press with " + chip);
    }
    s = save(s, { longMinutes: 25 });                          // typed: "or minutes of your own"
    assert.equal(longMinutesOf(s), 25);
    assert.equal(normalizeAction(s).longMinutes, 25);
    s = save(s, { longMinutes: undefined });                   // the switch: off
    assert.equal(longMinutesOf(s), null);
    assert.equal(normalizeAction(s).longMinutes, undefined);
  });

  it("a chip of a number setting saves a number; of a word setting, the word", () => {
    assert.equal(chipValue("longMinutes", "30"), 30);
    for (const k of ["span", "step", "decimals", "minutes", "muteMinutes", "lightBright", "lightKelvin", "longMinutes"]) assert.ok(NUMERIC.has(k), k);
    assert.equal(chipValue("powerUnit", "small"), "small");
    assert.equal(chipValue("lightDial", "brightness"), "brightness");
  });

  it("minutes kept as a word by 1.3.6 still read as on (the plugin read them so), anything else as off", () => {
    assert.equal(longMinutesOf({ longMinutes: "30" }), 30);
    assert.equal(normalizeAction({ longMinutes: "30" }).longMinutes, 30);
    for (const v of [0, 721, 2.5, "", "x", true, null]) assert.equal(longMinutesOf({ longMinutes: v }), null, String(v));
  });

  it("the page uses them: every chip saves through chipValue, the long-press section reads longMinutesOf", () => {
    assert.match(piSource, /saveSettings\(\{ \[key\]: chipValue\(key, v\) \}\)/);
    assert.match(piSource, /const lm = longMinutesOf\(settings\);/);
    assert.ok(!/typeof settings\.longMinutes === "number"/.test(piSource), "no check that a chip's word fails");
  });
});
