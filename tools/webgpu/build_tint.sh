#!/usr/bin/env bash
# Builds the Tint command-line translator (SPIR-V -> WGSL) used to record WGSL packs (docs/webgpu.md,
# "Shipping the pack"). Only the `tint` executable is built: no Dawn backends, samples or tests.
#
#   tools/webgpu/build_tint.sh $OUT [$WORK]
#
# $OUT   directory that receives the `tint` executable (and tint.version: the Dawn tag it was built from)
# $WORK  scratch directory for the Dawn checkout and build (default: a temporary directory, removed afterwards)
#
# DAWN_TAG selects the Dawn release tag (default below; CI keys its cache on this script, so changing the tag
# rebuilds). DAWN_REPO overrides the source repository. The SPIR-V reader must be enabled: the stock Mac
# standalone Tint lacks it (docs/agent-handoffs/gpu-twins-webgpu-initial.md).
set -euo pipefail
out=$1 work=${2:-}
tag=${DAWN_TAG:-v20261023.194543}
repo=${DAWN_REPO:-https://github.com/google/dawn.git}
if [ -x "$out/tint" ] && [ "$(cat "$out/tint.version" 2>/dev/null)" = "$tag" ]; then
    echo "tint $tag already in $out"; exit 0
fi
cleanup=
if [ -z "$work" ]; then work=$(mktemp -d); cleanup=$work; fi
trap 'if [ -n "$cleanup" ]; then rm -rf "$cleanup"; fi' EXIT
src=$work/dawn bld=$work/dawn-build
[ -d "$src/.git" ] || git clone --quiet --depth 1 --branch "$tag" "$repo" "$src"
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}
gen=(); command -v ninja >/dev/null && gen=(-G Ninja)
# Dawn enables its C++20 module target when a test module compiles, but GCC 13 cannot scan module
# dependencies under Ninja ("dawncpp_module ... compiler does not provide a way to discover the import graph").
# Tint needs no modules: pre-set the check result so the target is never created.
cmake -S "$src" -B "$bld" ${gen[@]+"${gen[@]}"} -DCMAKE_BUILD_TYPE=Release -DDAWN_SUPPORTS_CXX_MODULES=OFF \
    -DDAWN_FETCH_DEPENDENCIES=ON -DDAWN_BUILD_SAMPLES=OFF -DDAWN_BUILD_TESTS=OFF \
    -DDAWN_ENABLE_VULKAN=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_OPENGLES=OFF -DDAWN_ENABLE_NULL=ON \
    -DDAWN_USE_X11=OFF -DDAWN_USE_WAYLAND=OFF -DDAWN_USE_GLFW=OFF \
    -DTINT_BUILD_CMD_TOOLS=ON -DTINT_BUILD_SPV_READER=ON -DTINT_BUILD_WGSL_READER=ON -DTINT_BUILD_WGSL_WRITER=ON \
    -DTINT_BUILD_TESTS=OFF -DTINT_BUILD_BENCHMARKS=OFF -DTINT_BUILD_FUZZERS=OFF >/dev/null
cmake --build "$bld" --target tint_cmd_tint_cmd --parallel "$jobs"
bin=$(find "$bld" -type f -name tint -perm -u+x | head -1)
[ -n "$bin" ] || { echo "build_tint.sh: no tint executable under the build directory" >&2; exit 1; }
mkdir -p "$out"
cp "$bin" "$out/tint"
echo "$tag" > "$out/tint.version"
echo "tint $tag -> $out/tint"
