#!/usr/bin/env bash
# deckrender-vendor.sh - (esp32 PROTOCOL.md 25.4) what deckrender/ carries besides the helper itself, made again:
#   * deckrender/resvg/resvgjs.linux-{x64,arm64}-gnu.node and its LICENSE (MPL-2.0): @resvg/resvg-js 2.6.2's prebuilt
#     bindings, fetched with `npm pack` (registry.npmjs.org) - committed, so an install never fetches anything;
#   * deckrender/fonts/Inter-{Regular,Medium,SemiBold,Bold,ExtraBold}.otf: Inter (OFL-1.1, the fonts-inter package's
#     files) subset to the scripts ZIGMon draws (pip fonttools' pyftsubset);
#   * the bundles: streamdeck `npx rollup -c` writes deckrender/helper.mjs and web/deck-render.js;
#   * web/index.php's DECK_RENDER_JS cache key: the first 12 hex digits of web/deck-render.js's SHA-256.
#
#   tools/deckrender-vendor.sh [--fonts] [--resvg] [--bundle]      (none: all of them)
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
RESVG=2.6.2
INTER="${INTER_DIR:-/usr/share/fonts/opentype/inter}"
want_fonts= want_resvg= want_bundle=
[[ $# -eq 0 ]] && want_fonts=1 want_resvg=1 want_bundle=1
for a in "$@"; do case "$a" in --fonts) want_fonts=1 ;; --resvg) want_resvg=1 ;; --bundle) want_bundle=1 ;; *) echo "usage: $0 [--fonts] [--resvg] [--bundle]"; exit 2 ;; esac; done

if [[ -n "$want_resvg" ]]; then
    work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
    (cd "$work" && npm pack --silent "@resvg/resvg-js@$RESVG" "@resvg/resvg-js-linux-x64-gnu@$RESVG" "@resvg/resvg-js-linux-arm64-gnu@$RESVG" >/dev/null)
    mkdir -p "$HERE/deckrender/resvg"
    for t in "$work"/*.tgz; do mkdir -p "${t%.tgz}" && tar xzf "$t" -C "${t%.tgz}"; done
    cp "$work"/resvg-resvg-js-linux-x64-gnu-$RESVG/package/resvgjs.linux-x64-gnu.node "$HERE/deckrender/resvg/"
    cp "$work"/resvg-resvg-js-linux-arm64-gnu-$RESVG/package/resvgjs.linux-arm64-gnu.node "$HERE/deckrender/resvg/"
    cp "$work"/resvg-resvg-js-$RESVG/package/LICENSE "$HERE/deckrender/resvg/LICENSE"
    echo "resvg $RESVG: x64 and arm64"
fi
if [[ -n "$want_fonts" ]]; then
    mkdir -p "$HERE/deckrender/fonts"
    for w in Regular Medium SemiBold Bold ExtraBold; do
        python3 -m fontTools.subset "$INTER/Inter-$w.otf" \
            --unicodes="U+0020-007E,U+00A0-024F,U+0300-036F,U+0370-03FF,U+0400-04FF,U+1E00-1EFF,U+2000-206F,U+2070-209F,U+20A0-20CF,U+2100-214F,U+2190-21FF,U+2200-22FF,U+2300-23FF,U+2460-24FF,U+25A0-25FF,U+2600-26FF,U+2700-27BF" \
            --layout-features='kern,liga,calt,tnum,case,ccmp,locl,mark,mkmk' --output-file="$HERE/deckrender/fonts/Inter-$w.otf"
    done
    echo "Inter: five weights, subset"
fi
if [[ -n "$want_bundle" ]]; then
    (cd "$HERE/streamdeck" && npx rollup -c >/dev/null 2>&1)
    h="$(sha256sum "$HERE/web/deck-render.js" | cut -c1-12)"
    sed -i -E "s#^var DECK_RENDER_JS = 'deck-render.js\?v=[0-9a-f]+';#var DECK_RENDER_JS = 'deck-render.js?v=$h';#" "$HERE/web/index.php"
    grep -q "deck-render.js?v=$h'" "$HERE/web/index.php" || { echo "web/index.php: no DECK_RENDER_JS to update"; exit 1; }
    echo "bundles built; web/index.php loads deck-render.js?v=$h"
fi
