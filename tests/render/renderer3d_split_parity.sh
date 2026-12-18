#!/usr/bin/env bash
# Renderer3D split parity on Metal (macOS): the current renderer against the renderer sources of BASE must give
# byte-identical frames. Used for the render/renderer3d-split stages (docs/agent-handoffs/agent-50-renderer-webgpu.md).
#
#   tests/render/renderer3d_split_parity.sh BASE BUILD_DIR [JOBS]
#
# Builds the Metal fixtures at HEAD, runs them through CTest (plus aiverse_tests, whose recording-device cases call
# Renderer3D::render), dumps their frames, then checks out engine/render and CMakeLists.txt of BASE, rebuilds the
# same fixtures, dumps again, restores HEAD and compares every frame byte for byte:
#   selection_outline_metal  12 raw RGBA8/RGBA16F colour+depth frames (outline overlay, occlusion, resize)
#   selection_window_metal   4 drawable images and the RGBA16F velocity of a skinned walk (motion, outline)
#   additive_blend_frame     16 captures of additive/blend models and particles (transparent models, PRISMA)
#   sun_vsm_renderer_casters pass/fail of the sun shadow and VSM caster pages
# Output paths are printed relative to BUILD_DIR. Exit 1 on any build/test failure or differing frame.
set -u
base=$1 B=$2 jobs=${3:-8}
[ "$(uname)" = Darwin ] || { echo "renderer3d_split_parity.sh: needs macOS (Metal)"; exit 77; }
P="$B/split-parity"; rm -rf "$P"; mkdir -p "$P/head" "$P/base"
targets="aiverse_selection_outline_metal aiverse_selection_window_metal aiverse_additive_blend_frame aiverse_sun_vsm_renderer_casters_metal"
head=$(git rev-parse HEAD)
fail=0
build() {   # build <label> <targets...>
    local label=$1; shift
    cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_STUDIO_HTML5=OFF > "$P/$label-configure.log" 2>&1 &&
    cmake --build "$B" -j "$jobs" --target "$@" > "$P/$label-build.log" 2>&1
    local rc=$?
    grep -E "warning: .*engine/render/Renderer3D[A-Za-z]*\.cpp" "$P/$label-build.log" | sed "s#$PWD/##" | sort -u | head -20
    echo "build $label: exit $rc"
    [ $rc = 0 ] || { tail -20 "$P/$label-build.log" | sed "s#$PWD/##; s#$B#\$BUILD_DIR#g"; return 1; }
}
bin() { find "$B" -type f -perm -u+x -name "$1" | head -1; }
dumps() {
    local d="$P/$1" rc
    "$(bin aiverse_selection_outline_metal)" --dump "$d/outline.raw" > "$d/outline.txt" 2>&1; rc=$?
    echo "selection_outline_metal exit $rc: $(tail -2 "$d/outline.txt" | tr '\n' ' ')"; [ $rc = 0 ] || fail=1
    AIVERSE_BACKGROUND=1 "$(bin aiverse_selection_window_metal)" --capture "$d/window" > "$d/window.txt" 2>&1; rc=$?
    echo "selection_window_metal exit $rc: $(tail -2 "$d/window.txt" | tr '\n' ' ')"; [ $rc = 0 ] || fail=1
    AIVERSE_BACKGROUND=1 AIVERSE_ADDITIVE_CAPTURE="$d/additive" "$(bin aiverse_additive_blend_frame)" > "$d/additive.txt" 2>&1; rc=$?
    echo "additive_blend_frame exit $rc"; [ $rc = 0 ] || fail=1
    AIVERSE_BACKGROUND=1 "$(bin aiverse_sun_vsm_renderer_casters_metal)" > "$d/vsm.txt" 2>&1; rc=$?
    echo "sun_vsm_renderer_casters_metal exit $rc: $(tail -1 "$d/vsm.txt")"; [ $rc = 0 ] || fail=1
}
echo "== HEAD $head"
build head $targets aiverse_tests || exit 1
ctest --test-dir "$B" -R '^(selection_outline_metal|selection_window_metal|additive_blend_frame|sun_vsm_renderer_casters_metal|aiverse_tests)$' \
    -j 2 > "$P/ctest.log" 2>&1 || fail=1
grep -E "Test +#|tests passed|tests failed" "$P/ctest.log" | sed -E 's/ +Test +#[0-9]+:/ /'
dumps head
echo "== BASE $base (engine/render and CMakeLists.txt)"
git checkout "$base" -- engine/render CMakeLists.txt
build base $targets; brc=$?
[ $brc = 0 ] && dumps base
# Files that exist only at HEAD stay (git checkout <rev> -- path never deletes); restore HEAD exactly.
git checkout HEAD -- engine/render CMakeLists.txt
git status --porcelain
[ $brc = 0 ] || exit 1
echo "== frames, HEAD vs BASE"
n=0 diff=0
for f in $(cd "$P/head" && find . -type f \( -name '*.raw' -o -name '*.png' -o -name '*.velocity' \) | sort); do
    n=$((n + 1))
    if cmp -s "$P/head/$f" "$P/base/$f"; then r=identical; else r=DIFFERENT; diff=$((diff + 1)); fi
    echo "${f#./} $(wc -c < "$P/head/$f" | tr -d ' ') bytes $r sha256 $(shasum -a 256 "$P/head/$f" | cut -c1-16)"
done
echo "frames: $n compared, $diff different"
[ $n -gt 0 ] && [ $diff = 0 ] && [ $fail = 0 ] || exit 1
echo "parity: OK"
