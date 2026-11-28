/**
 * (1.3) Where text lies on a key, as svg.ts measures it: for the text-size tests.
 */
import { textBoxesOf, type TextBox } from "../src/core/svg.js";

export type { TextBox };
/** Every <text> outside a transformed group, with its box (svg.ts measures them, as the elements are placed by them). */
export const textBoxes = textBoxesOf;

/** How far the text runs off the 144 px key, at the worst (0 when inside). */
export function overflow(svg: string): { px: number; what: string } {
  let px = 0, what = "";
  for (const b of textBoxes(svg)) {
    const o = Math.max(-b.left, b.right - 144, -b.top, b.bottom - 144, 0);
    if (o > px) {
      px = o;
      what = `"${b.text}" ${Math.round(b.left)}..${Math.round(b.right)} x ${Math.round(b.top)}..${Math.round(b.bottom)}`;
    }
  }
  return { px, what };
}

/** Each role's sizes, from the texts and tspans that say their role; a text holding several roles is listed under each. */
export function roleSizes(svg: string): { role: string; size: number; shared: string[] }[] {
  const out: { role: string; size: number; shared: string[] }[] = [];
  for (const m of svg.matchAll(/<text ([^>]*)>(.*?)<\/text>/gs)) {
    const a = m[1]!;
    const size = Number(/font-size="([\d.]+)"/.exec(a)?.[1] ?? NaN);
    const roles = (/data-role="([^"]*)"/.exec(a)?.[1] ?? "").split(" ").filter(Boolean);
    const inner = [...m[2]!.matchAll(/<tspan([^>]*)>/g)].map((t) => ({
      size: Number(/font-size="([\d.]+)"/.exec(t[1]!)?.[1] ?? size), role: /data-role="([^"]*)"/.exec(t[1]!)?.[1] ?? "",
    })).filter((t) => t.role);
    const shared = [...new Set([...roles, ...inner.map((t) => t.role)])];
    if (roles[0]) out.push({ role: roles[0], size, shared });
    for (const r of roles.slice(1)) out.push({ role: r, size, shared });
    for (const t of inner) out.push({ role: t.role, size: t.size, shared });
  }
  return out;
}
