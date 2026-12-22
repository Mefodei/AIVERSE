#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
source tools/env/build_volume.sh
volume=$(aiverse_build_volume)
: "${BUILD_ROOT:=$volume/AIVERSE-builds/ecology-510}"
case "$BUILD_ROOT" in "$volume"/*) ;; *) exit 1 ;; esac
out="$BUILD_ROOT/demos/ecology"
mkdir -p "$BUILD_ROOT/tmp" "$out"
export TMPDIR="$BUILD_ROOT/tmp"
sdk=$(dirname "$(command -v em++)")
em++ -std=c++20 -Oz -I. -Ilibraries/include -DNDEBUG -ffile-prefix-map="$PWD"=. \
    -sSTACK_SIZE=1048576 -sALLOW_MEMORY_GROWTH=1 -sENVIRONMENT=web -sEXPORTED_RUNTIME_METHODS=UTF8ToString \
    demos/ecology/Field.cpp engine/core/{Fixed,FixedMath}.cpp engine/game/Surface.cpp engine/spatial/CubeSphere.cpp -o "$out/index.js"
tr -d '\r' < demos/ecology/index.html >"$out/index.html"
cat LICENSE "$sdk/LICENSE" "$sdk/system/lib/libcxx/LICENSE.TXT" "$sdk/system/lib/libc/musl/COPYRIGHT" | tr -d '\r' >"$out/THIRD_PARTY_NOTICES.txt"
