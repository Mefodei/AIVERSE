#!/usr/bin/env bash
# Ships a WGSL pack with a project's release web build (docs/webgpu.md, "Shipping the pack").
#
#   tools/webgpu/ship_pack.sh record $AIVERSEBUILD $PROJECT $TINT $GLSL_TOOL $WORK [aiversebuild args ...]
#   tools/webgpu/ship_pack.sh verify $WEB_DIR $WORK
#
# record  Builds a recording copy of $PROJECT for the web with game.json graphics.web = "webgpu" (WebGPU backend,
#         no pack yet), records its programs on desktop and phone profiles including the quality-governor ladder
#         (record_pack.sh, MOBILE=1), and writes the pack to $PROJECT/webgpu/shaders.wgslpack. The project's own
#         game.json is not changed: in auto mode aiversebuild then builds WebGPU by default and ships the pack
#         next to index.html (tools/aiversebuild/WebGraphics.h). The extra arguments go to both aiversebuild runs
#         of the caller, e.g. --portable-paths, so the recorded build matches the shipped one.
# verify  Checks a shipped web build: the pack is there, the page opened as a player (no ?gfx=) settles on WebGPU
#         on desktop and phone profiles, in the menu, in a match and down the quality ladder (any program missing
#         from the pack would reload the page on WebGL2), and the same build without its pack falls back to WebGL2.
#
# Needs Node.js with Playwright (Chromium) and Python 3. $TINT: tools/webgpu/build_tint.sh. $GLSL_TOOL: host
# target aiverse_glsl_webgpu_spv. QUERIES overrides the scenes (default: menu and '&map=0&spectate').
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
# First Python 3 that runs (Windows: python3 is often missing or the Microsoft Store stub), as record_pack.sh.
py3='import sys, json; sys.exit(sys.version_info[0] < 3)'
if python3 -c "$py3" >/dev/null 2>&1; then py=(python3)
elif python -c "$py3" >/dev/null 2>&1; then py=(python)
elif py -3 -c "$py3" >/dev/null 2>&1; then py=(py -3)
else echo "ship_pack.sh: no working Python 3 (tried python3, python, py -3)" >&2; exit 1
fi
read -r -a queries <<< "${QUERIES:-}"
[ ${#queries[@]} -gt 0 ] || queries=('' '&map=0&spectate')
# Same rung timing as record_pack.sh (checked by aiverse_tests lighting_quality_governor_pack_ladder there).
ladder='&adaptive-fake-ms=40' ladder_seconds=150

cmd=${1:-}; shift || true
case "$cmd" in
record)
    [ $# -ge 5 ] || { echo "usage: ship_pack.sh record AIVERSEBUILD PROJECT TINT GLSL_TOOL WORK [args]" >&2; exit 2; }
    aiversebuild=$1 project=$2 tint=$3 tool=$4 work=$5; shift 5
    rm -rf "$work/project" "$work/record"
    mkdir -p "$work"
    cp -R "$project" "$work/project"
    rm -f "$work/project/webgpu/shaders.wgslpack"
    # graphics.web = "webgpu" in the copy only (same rules as WebGraphics.h withWebGraphicsMode).
    "${py[@]}" - "$work/project/game.json" <<'EOF'
import json, sys
p = sys.argv[1]
with open(p, encoding='utf-8') as f:
    # game.json is JSONC: whole-line // comments are allowed (the engine's reader skips them).
    game = json.loads(''.join(l for l in f if not l.lstrip().startswith('//')))
g = game.get('graphics')
if isinstance(g, str):
    g = {t: g for t in ('windows', 'linux', 'android')} if g in ('vulkan', 'gl') else {}
elif not isinstance(g, dict):
    g = {}
g['web'] = 'webgpu'
game['graphics'] = g
with open(p, 'w', encoding='utf-8') as f:
    json.dump(game, f, indent=2, ensure_ascii=False)
EOF
    "$aiversebuild" --project "$work/project" --target web --out "$work/record" "$@"
    web=$work/record/web
    [ -f "$web/index.html" ] || { echo "ship_pack.sh: no web build in $web" >&2; exit 1; }
    MOBILE=1 bash "$here/record_pack.sh" "$web" "$work/corpus" "$tint" "$tool" "${queries[@]}"
    [ -s "$web/shaders.wgslpack" ] || { echo "ship_pack.sh: recording produced no pack" >&2; exit 1; }
    mkdir -p "$project/webgpu"
    cp "$web/shaders.wgslpack" "$project/webgpu/shaders.wgslpack"
    echo "pack: $(wc -c < "$project/webgpu/shaders.wgslpack") bytes -> <project>/webgpu/shaders.wgslpack"
    ;;
verify)
    [ $# -ge 2 ] || { echo "usage: ship_pack.sh verify WEB_DIR WORK" >&2; exit 2; }
    web=$1 work=$2
    [ -s "$web/shaders.wgslpack" ] || { echo "ship_pack.sh: $web has no shaders.wgslpack" >&2; exit 1; }
    mkdir -p "$work"
    fail=0
    play() {   # play <expected backend> <dir> <seconds> <mobile 0|1> <query>
        local want=$1 dir=$2 seconds=$3 mobile=$4 q=$5 out
        out=$(node "$here/record_misses.mjs" --dir "$dir" --corpus "$work/verify-corpus" --gfx default --play 1 \
              --seconds "$seconds" ${q:+--query "$q"} $([ "$mobile" = 1 ] && echo --mobile 1)) || true
        local got; got=$(echo "$out" | sed -n 's/^settled: //p' | tail -1)
        echo "verify mobile=$mobile query='$q': settled ${got:-none}, expected $want"
        if [ "$got" != "$want" ]; then echo "$out" | tail -20; fail=1; fi
    }
    for mobile in 0 1; do
        for q in "${queries[@]}"; do play webgpu "$web" 60 "$mobile" "$q"; done
        play webgpu "$web" "$ladder_seconds" "$mobile" "${queries[${#queries[@]}-1]}$ladder"
    done
    # Without the pack the same build must still start (WebGL2 at start, no reload loop).
    rm -rf "$work/nopack"; cp -R "$web" "$work/nopack"; rm -f "$work/nopack/shaders.wgslpack"
    play webgl2 "$work/nopack" 60 0 ''
    [ $fail = 0 ] || { echo "ship_pack.sh: the shipped build does not stay on WebGPU (stale or incomplete pack)" >&2; exit 1; }
    echo "verify: pack $(wc -c < "$web/shaders.wgslpack") bytes, WebGPU on every checked profile, WebGL2 without the pack"
    ;;
*)
    echo "usage: ship_pack.sh record|verify ... (see the header)" >&2; exit 2;;
esac
