/**
 * (1.3) Where the elements lie on a key (tests only: svg.ts tagElems), for the element-size tests.
 */
import { boxOff, overlapArea, textBoxesOf, type Box } from "../src/core/svg.js";

export interface ElemBox { role: string; box: Box; base: Box; behind: boolean }

const box = (s: string): Box => {
  const [x, y, w, h] = s.split(" ").map(Number);
  return { x: x!, y: y!, w: w!, h: h! };
};

/** Every element the key drew, with its box and its box at 100 % in the same drawing. */
export function elemBoxes(svg: string): ElemBox[] {
  return [...svg.matchAll(/<g data-el="(\w+)" data-box="([^"]+)" data-base="([^"]+)"( data-behind="")?>/g)].map((m) => ({ role: m[1]!, box: box(m[2]!), base: box(m[3]!), behind: !!m[4] }));
}

/** The words of a key as boxes (those outside the elements). */
export function wordBoxes(svg: string): Box[] {
  // the elements' own words (the unread count, a graph's min / max) are theirs
  const bare = svg.replace(/<g data-el="[^"]*"[^>]*>[\s\S]*?<\/g><g data-end=""\/>/g, "");
  return textBoxesOf(bare).map((t) => ({ x: t.left, y: t.top, w: t.right - t.left, h: t.bottom - t.top }));
}

/** How much the elements of a role run into the words, in all (px²). */
export function wordOverlap(svg: string, role: string): number {
  const w = wordBoxes(svg);
  return elemBoxes(svg).filter((e) => e.role === role && !e.behind).reduce((a, e) => a + w.reduce((z, t) => z + overlapArea(e.box, t), 0), 0);
}

export { boxOff, overlapArea };
