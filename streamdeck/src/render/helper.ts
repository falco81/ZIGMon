/**
 * ZIGMon's deck tile helper (deckrender/helper.mjs, built from this file by rollup): ZIGMon's daemon runs it as a
 * long-lived child and asks it, one JSON line on stdin each, to draw a gateway's tile as this plugin draws a key -
 * then rasterizes that SVG with resvg (vendored, deckrender/resvg/*.node) and the bundled Inter (deckrender/fonts),
 * so the same input gives the same pixels everywhere. One JSON line answers on stdout, in the order asked.
 *
 *   {"id": 1, "op": "hello"}                                  -> {"id":1,"ok":true,"version":"1.6.1","raster":true}
 *   {"id": 9, "op": "clean", "settings": {...}}                -> {"id":9,"ok":true,"settings":{...as a tile keeps them}}
 *   {"id": 2, "op": "svg", "tile": {item, kind?, settings?, series?, now?}}           -> {"id":2,"ok":true,"svg":"<svg ..."}
 *   {"id": 3, "op": "render", "tile": {...}, "w": 98, "h": 101, "bg": "#0d1117"}
 *        -> {"id":3,"ok":true,"w":98,"h":101,"fmt":"rgb565le","data":"<base64>","sha":"<sha256 of the svg>"}
 *
 * The key (144 x 144) is drawn into the largest square the tile holds, centred; the rest is `bg`. Nothing is read
 * or written but stdin and stdout, and the files beside this script.
 */
import { createHash } from "node:crypto";
import { existsSync, readdirSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { createInterface } from "node:readline";
import { fileURLToPath } from "node:url";
import { cleanSettings, PLUGIN_VERSION, renderTile, type TileInput } from "./tile.js";

interface Rendered { width: number; height: number; pixels: Buffer }
interface ResvgCtor { new (svg: string, options: string): { render(): Rendered } }

const here = dirname(fileURLToPath(import.meta.url));
const require = createRequire(import.meta.url);

/** The resvg for this machine, or why there is none. */
function loadResvg(): { Resvg: ResvgCtor | null; why: string } {
  const arch = process.arch === "x64" ? "x64" : process.arch === "arm64" ? "arm64" : null;
  if (process.platform !== "linux" || !arch) return { Resvg: null, why: `no resvg for ${process.platform}-${process.arch}` };
  const file = join(here, "resvg", `resvgjs.linux-${arch}-gnu.node`);
  if (!existsSync(file)) return { Resvg: null, why: `missing ${file}` };
  try {
    const b = require(file) as { Resvg: ResvgCtor };
    return { Resvg: b.Resvg, why: "" };
  } catch (e) {
    return { Resvg: null, why: `resvg: ${(e as Error).message}` };
  }
}

const fontDir = join(here, "fonts");
const fontFiles = existsSync(fontDir) ? readdirSync(fontDir).filter((f) => /\.(otf|ttf)$/i.test(f)).sort().map((f) => join(fontDir, f)) : [];
const { Resvg, why } = loadResvg();

/** The options resvg takes as JSON: our fonts only (never the system's - the same pixels on every server). */
function resvgOptions(side: number, bg: string): string {
  return JSON.stringify({
    fitTo: { mode: "width", value: side },
    // opaque: the key over the tile's background (no alpha left to blend)
    background: bg,
    font: { loadSystemFonts: false, fontFiles, defaultFontFamily: "Inter", sansSerifFamily: "Inter" },
    shapeRendering: 2, textRendering: 1, imageRendering: 0,
  });
}

function hexRgb(bg: unknown): [number, number, number] {
  const m = typeof bg === "string" ? /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(bg) : null;
  return m ? [parseInt(m[1]!, 16), parseInt(m[2]!, 16), parseInt(m[3]!, 16)] : [0, 0, 0];
}

/** The tile's pixels: the key in the largest square, centred, over `bg`; RGB565, little-endian, row by row. */
export function rasterize(svg: string, w: number, h: number, bg: unknown): Buffer {
  if (!Resvg) throw new Error(why);
  const side = Math.max(1, Math.min(w, h));
  const [br, bgg, bb] = hexRgb(bg);
  const hex = "#" + [br, bgg, bb].map((c) => c.toString(16).padStart(2, "0")).join("");
  const img = new Resvg(svg, resvgOptions(side, hex)).render();
  const out = Buffer.alloc(w * h * 2);
  const ox = Math.floor((w - img.width) / 2), oy = Math.floor((h - img.height) / 2);
  const px = img.pixels;
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      let r = br, g = bgg, b = bb;
      const sx = x - ox, sy = y - oy;
      if (sx >= 0 && sy >= 0 && sx < img.width && sy < img.height) {
        const i = (sy * img.width + sx) * 4;
        r = px[i]!;
        g = px[i + 1]!;
        b = px[i + 2]!;
      }
      const v = ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
      out.writeUInt16LE(v, (y * w + x) * 2);
    }
  }
  return out;
}

function size(v: unknown): number | null {
  return typeof v === "number" && Number.isInteger(v) && v >= 8 && v <= 480 ? v : null;
}

/** One question, one answer. */
export function answer(q: Record<string, unknown>): Record<string, unknown> {
  const id = q.id ?? null;
  try {
    switch (q.op) {
      case "hello":
        return { id, ok: true, version: PLUGIN_VERSION, raster: !!Resvg, why: Resvg ? undefined : why, fonts: fontFiles.length };
      case "clean":
        return { id, ok: true, settings: cleanSettings(q.settings) };
      case "svg":
        return { id, ok: true, svg: renderTile(q.tile as TileInput) };
      case "render": {
        const w = size(q.w), h = size(q.h);
        if (w === null || h === null) return { id, ok: false, error: "w, h: 8-480" };
        const svg = renderTile(q.tile as TileInput);
        const t0 = Date.now();
        const data = rasterize(svg, w, h, q.bg);
        return { id, ok: true, w, h, fmt: "rgb565le", data: data.toString("base64"), sha: createHash("sha256").update(svg).digest("hex"), ms: Date.now() - t0 };
      }
      default:
        return { id, ok: false, error: "op: hello, svg or render" };
    }
  } catch (e) {
    return { id, ok: false, error: String((e as Error)?.message ?? e).slice(0, 300) };
  }
}

const main = process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1];
if (main) {
  const rl = createInterface({ input: process.stdin, crlfDelay: Infinity });
  rl.on("line", (line) => {
    if (!line.trim()) return;
    let q: Record<string, unknown>;
    try {
      q = JSON.parse(line) as Record<string, unknown>;
    } catch {
      process.stdout.write(JSON.stringify({ id: null, ok: false, error: "not JSON" }) + "\n");
      return;
    }
    process.stdout.write(JSON.stringify(answer(q)) + "\n");
  });
  rl.on("close", () => process.exit(0));
}
