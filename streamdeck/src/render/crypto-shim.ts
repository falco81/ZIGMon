/**
 * node:crypto for the browser copy of the key drawing (web/deck-render.js): settings.ts, tls.ts and hub-adjacent
 * modules import it for things the drawing never calls (a new install id, comparing pins). What a page can do, it does.
 */
export function randomBytes(n: number): { toString(enc: string): string } {
  const b = new Uint8Array(n);
  globalThis.crypto.getRandomValues(b);
  return { toString: () => Array.from(b, (x) => x.toString(16).padStart(2, "0")).join("") };
}
export function timingSafeEqual(a: Uint8Array, b: Uint8Array): boolean {
  if (a.length !== b.length) return false;
  let d = 0;
  for (let i = 0; i < a.length; i++) d |= a[i]! ^ b[i]!;
  return d === 0;
}
