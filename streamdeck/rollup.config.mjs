import commonjs from "@rollup/plugin-commonjs";
import nodeResolve from "@rollup/plugin-node-resolve";
import typescript from "@rollup/plugin-typescript";

const sdPlugin = "com.zigmon.streamdeck.sdPlugin";

/**
 * Two bundles: the plugin itself (Node 24, as Stream Deck runs it) and the property
 * inspectors' shared script (a plain browser script). Not minified: the bundle stays
 * readable, and the build is the same bytes every time.
 * @type {import('rollup').RollupOptions[]}
 */
export default [
  {
    input: "src/plugin.ts",
    output: { file: `${sdPlugin}/bin/plugin.js`, format: "es", sourcemap: false },
    plugins: [
      {
        name: "watch-externals",
        buildStart() {
          this.addWatchFile(`${sdPlugin}/manifest.json`);
        },
      },
      typescript({ tsconfig: "./tsconfig.json", include: ["src/**/*.ts"], exclude: ["src/pi/**"] }),
      nodeResolve({ browser: false, exportConditions: ["node"], preferBuiltins: true }),
      commonjs(),
      {
        name: "emit-module-package-file",
        generateBundle() {
          this.emitFile({ fileName: "package.json", source: `{ "type": "module" }`, type: "asset" });
        },
      },
    ],
  },
  {
    input: "src/pi/pi.ts",
    output: { file: `${sdPlugin}/ui/pi.js`, format: "iife", name: "ZigmonPI", sourcemap: false },
    plugins: [typescript({ tsconfig: "./tsconfig.json", include: ["src/pi/**/*.ts", "src/core/icons.ts", "src/core/colour.ts", "src/core/palette.ts", "src/core/svg.ts", "src/core/render.ts", "src/core/scale.ts", "src/core/themes.ts", "src/core/kinds.ts", "src/core/smsbook.ts", "src/core/calc.ts", "src/core/textsizes.ts", "src/core/tv.ts", "src/core/hold.ts", "src/core/glyphs.ts", "src/core/size-rows.ts", "src/core/deckapp.ts", "src/core/heat-render.ts", "src/core/look-words.ts"] }), nodeResolve({ browser: true })],
  },
  {
    // (1.3.6) the Light dial's and the Room page's inspectors
    input: "src/pi/pi-extras.ts",
    output: { file: `${sdPlugin}/ui/pi-extras.js`, format: "iife", name: "ZigmonPIExtras", sourcemap: false },
    plugins: [typescript({ tsconfig: "./tsconfig.json", include: ["src/pi/pi-extras.ts", "src/core/icons.ts", "src/core/palette.ts", "src/core/colour.ts"] }), nodeResolve({ browser: true })],
  },
  {
    // ZIGMon's gateway decks: the key drawing for ZIGMon's web page (the deck tile editor's previews), a plain
    // browser script; node:crypto (imported, never called while drawing) answered by a small shim
    input: "src/render/browser.ts",
    output: { file: "../web/deck-render.js", format: "iife", name: "ZigmonDeckRender", sourcemap: false },
    plugins: [
      {
        name: "crypto-shim",
        resolveId(id) {
          return id === "node:crypto" ? new URL("./src/render/crypto-shim.ts", import.meta.url).pathname : null;
        },
      },
      typescript({ tsconfig: "./tsconfig.json", include: ["src/core/**/*.ts", "src/render/**/*.ts"] }),
      nodeResolve({ browser: true }),
    ],
  },
  {
    // ...and for ZIGMon's daemon: the helper that draws a tile and rasterizes it (deckrender/helper.mjs, Node 18+)
    input: "src/render/helper.ts",
    output: { file: "../deckrender/helper.mjs", format: "es", sourcemap: false },
    external: (id) => id.startsWith("node:"),
    plugins: [
      typescript({ tsconfig: "./tsconfig.json", include: ["src/core/**/*.ts", "src/render/**/*.ts"] }),
      nodeResolve({ browser: false, exportConditions: ["node"], preferBuiltins: true }),
    ],
  },
];
