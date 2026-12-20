#!/usr/bin/env bash
# Records the compute kernels of the browser twin page and checks the twins (docs/webgpu.md, "5.0 browser
# twin verification"), starting from an empty pack. Used by CI on headless Chromium (SwiftShader) and usable
# on any machine with a WebGPU browser.
#
#   tools/webgpu/record_twins.sh $DIR $CORPUS $TINT $GLSL_TOOL $FAMILIES [record_misses args ...]
#
# $DIR       build directory with compute-gpu-web.html (CMake target aiverse_compute_gpu_web, AIVERSE_WEBGPU=ON)
# $CORPUS    compute corpus directory (kept between runs)
# $FAMILIES  comma-separated families (?only=), e.g. noise,grid-fields; the strict check requires all of them
# extra      passed to every record_misses.mjs run, e.g. --channel chrome --require-adapter metal (check run only
#            accepts --require-adapter, so put it in CHECK_ARGS instead)
#
# The page reports at most the first missing kernel of a family per run, so record -> translate -> pack is
# repeated until a run finds no new kernel (at most ROUNDS, default 24). Then the strict verdict runs: every
# family PASS, none skipped, no missing shader, a complete summary (tools/webgpu/twin_results.mjs).
# A software adapter run checks the WGSL translation and pack path, not hardware parity.
set -euo pipefail
dir=$1 corpus=$2 tint=$3 tool=$4 families=$5; shift 5
here=$(cd "$(dirname "$0")" && pwd)
py3='import sys; sys.exit(sys.version_info[0] < 3)'
if python3 -c "$py3" >/dev/null 2>&1; then py=(python3)
elif python -c "$py3" >/dev/null 2>&1; then py=(python)
else echo "record_twins.sh: no working Python 3" >&2; exit 1
fi
count=$(echo "$families" | tr ',' '\n' | grep -c .)
seconds=${SECONDS_PER_RUN:-600}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$corpus"
for round in $(seq 1 "${ROUNDS:-24}"); do
    out=$(node "$here/record_misses.mjs" --dir "$dir" --corpus "$corpus" --page compute-gpu-web.html \
          --query "&only=$families" --until '^TWINS (?:[0-9]+/|SKIP:)' --seconds "$seconds" "$@")
    echo "round $round: $(echo "$out" | grep -E 'misses this run' || echo 'no summary')"
    echo "$out" | grep -q 'new pairs written: 0' && break
    rm -rf "$work/wgsl"
    "${py[@]}" "$here/wgsl_corpus.py" --corpus "$corpus" --out "$work/wgsl" --tint "$tint" --glsl-tool "$tool" >/dev/null || true
    "${py[@]}" "$here/wgsl_pack.py" --wgsl "$work/wgsl" --out "$dir/shaders.wgslpack"
done
node "$here/record_misses.mjs" --dir "$dir" --corpus "$corpus" --query "&only=$families" \
    --check-twins "$count" --seconds "$seconds" "$@" ${CHECK_ARGS:-}
