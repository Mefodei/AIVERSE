#!/usr/bin/env bash
# Records, translates and packs the WebGPU programs of a web game build (docs/webgpu.md, W3).
#
#   tools/webgpu/record_pack.sh $WEB_BUILD $CORPUS $TINT $GLSL_TOOL [query ...]
#
# $WEB_BUILD  web build directory of the game (AIVERSE_WEBGPU=ON), served from localhost by the recorder
# $CORPUS     shader corpus directory, kept between runs (only new programs are added)
# $TINT       Tint executable (github.com/google/dawn, target `tint`)
# $GLSL_TOOL  aiverse_glsl_webgpu_spv from a host build
# query       extra URL parameters per recording run, e.g. '' (menu) and '&map=0&spectate' (a match)
#
# MOBILE=1 records every query a second time as a phone (portrait, touch: the mobile tier's programs).
# Every query is also recorded under a fake frame load (?adaptive-fake-ms): the adaptive quality governor
# (engine/render/QualityGovernor) then walks its whole ladder down, so the pack holds the programs of the lower
# shadow / light / material tiers a slow phone steps down to (without them the page reloads on WebGL2 at the first step).
# Each query is recorded until a run finds no new program. The pack is written to $WEB_BUILD/shaders.wgslpack,
# where the page fetches it on WebGPU; pass the same file to CMake as AIVERSE_WEBGPU_PACK to keep it on relink.
set -euo pipefail
build=$1 corpus=$2 tint=$3 tool=$4; shift 4
[ $# -gt 0 ] || set -- '' '&map=0&spectate'
# Ladder runs: every frame counts as slow (over the 36.7 ms bound) and the run is long enough for every rung
# (CTest aiverse_tests lighting_quality_governor_pack_ladder checks both against the governor).
ladder_load_ms=40 ladder_seconds=150
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$corpus"
# First Python 3 that runs: on Windows python3 is often missing or the Microsoft Store stub (exits 9009).
py3='import sys; sys.exit(sys.version_info[0] < 3)'
if [ -n "${PYTHON:-}" ] && "$PYTHON" -c "$py3" >/dev/null 2>&1; then py=("$PYTHON")
elif python3 -c "$py3" >/dev/null 2>&1; then py=(python3)
elif python -c "$py3" >/dev/null 2>&1; then py=(python)
elif py -3 -c "$py3" >/dev/null 2>&1; then py=(py -3)
else echo "record_pack.sh: no working Python 3 (tried \$PYTHON, python3, python, py -3); set PYTHON" >&2; exit 1
fi
pack() {
    "${py[@]}" "$here/wgsl_corpus.py" --corpus "$corpus" --out "$work/wgsl" --tint "$tint" --glsl-tool "$tool" >/dev/null || true
    "${py[@]}" "$here/wgsl_pack.py" --wgsl "$work/wgsl" --out "$build/shaders.wgslpack"
}
devices=(desktop); [ "${MOBILE:-0}" = 1 ] && devices+=(mobile)
for dev in "${devices[@]}"; do
for load in '' "&adaptive-fake-ms=$ladder_load_ms"; do
for q in "$@"; do
    q=$q$load seconds=60; [ -n "$load" ] && seconds=$ladder_seconds
    for run in 1 2 3 4 5 6; do
        out=$(node "$here/record_misses.mjs" --dir "$build" --corpus "$corpus" --seconds $seconds ${q:+--query "$q"} \
              --show '\[quality\]' $([ "$dev" = mobile ] && echo --mobile 1))
        # ladder runs: the [quality] lines show how far down the governor got (a slow adapter may end mid-ladder)
        echo "$out" | grep -E 'misses this run|settled:|\[quality\]' || true
        if ! grep -qx 'settled: webgpu' <<< "$out"; then
            echo "record_pack: WebGPU unavailable on $dev (query '$q'); cannot collect WGSL programs" >&2
            echo "$out" | tail -20 >&2
            exit 1
        fi
        if [ ! -s "$build/shaders.wgslpack" ] && grep -q '^misses this run: 0,' <<< "$out" &&
           ! compgen -G "$corpus/*.pair" >/dev/null && ! compgen -G "$corpus/*.comp.glsl" >/dev/null &&
           ! compgen -G "$corpus/*.spv" >/dev/null; then
            echo "record_pack: no shaders observed on $dev without a pack" >&2
            echo "$out" | tail -20 >&2
            exit 1
        fi
        # Stop when the pack covers the scene; pairs already in the corpus (an earlier run) still need a repack.
        echo "$out" | grep -q 'misses this run: 0,' && break
        pack
    done
done
done
done
[ -f "$build/shaders.wgslpack" ] || pack
