#!/usr/bin/env bash
# Build the standalone demo on the configured external build volume.
set -euo pipefail
cd "$(dirname "$0")/../.."
source tools/env/build_volume.sh
volume=$(aiverse_build_volume)
: "${BUILD_ROOT:="$volume/AIVERSE-builds/mechanics520-lab"}"
case "$BUILD_ROOT" in "$volume"/*) ;; *) echo "Use an external BUILD_ROOT" >&2; exit 1 ;; esac
out="$BUILD_ROOT/web"
mkdir -p "$BUILD_ROOT/tmp" "$out"
export TMPDIR="$BUILD_ROOT/tmp" EM_CACHE="$BUILD_ROOT/emcache"
sdk=$(dirname "$(command -v em++)")
version=$(tr -d '\r\n' < platform/web/emscripten-version.txt)
em++ --version | grep -F "$version" >/dev/null || { echo "Activate Emscripten $version"; exit 1; }
python3 -B demos/transmute/shader_pack.py "$BUILD_ROOT/shaders.wgslpack"
sources=(demos/mechanics520/*.cpp engine/core/{Fixed,FixedMath}.cpp
         engine/sim/Simulation.cpp engine/data/Json.cpp engine/world/{SpatialWorld,TriangleCollision}.cpp
         engine/render/ImGuiLayer.cpp engine/gfx/{webgpu/GfxWebGPU,vulkan/VkGlslText}.cpp
         third_party/imgui/{imgui,imgui_draw,imgui_tables,imgui_widgets}.cpp)
em++ -std=c++20 -Oz -DNDEBUG -I. -Ithird_party/imgui -Ilibraries/include -sSTACK_SIZE=1048576 -ffile-prefix-map="$PWD"=. -sENVIRONMENT=web \
  -DAIVERSE_WITH_WEBGPU=1 --use-port=emdawnwebgpu -sALLOW_MEMORY_GROWTH=1 -sEXIT_RUNTIME=0 \
  --embed-file "$BUILD_ROOT/shaders.wgslpack@/shaders.wgslpack" \
  --embed-file engine/assets/fonts/ui.ttf@/engine/assets/fonts/ui.ttf \
  "${sources[@]}" -o "$out/index.js"
cp demos/mechanics520/{index.html,viewer.js} "$out/"
cat LICENSE "$EM_CACHE/ports/emdawnwebgpu/emdawnwebgpu_pkg/webgpu/src/LICENSE" third_party/imgui/LICENSE.txt engine/assets/fonts/LICENSE-ui.txt "$sdk/LICENSE" "$sdk/system/lib/libcxx/LICENSE.TXT" "$sdk/system/lib/libc/musl/COPYRIGHT" \
    | tr -d '\r' > "$out/THIRD_PARTY_NOTICES.txt"
PYTHONPATH=tools/site python3 -B - "$out" <<'PYTHON'
from pathlib import Path
from sys import argv
from web_demos import check_portable
for item in Path(argv[1]).iterdir():
    check_portable(item.read_bytes(), item.name)
print("Web bundle passed path scan")
PYTHON
