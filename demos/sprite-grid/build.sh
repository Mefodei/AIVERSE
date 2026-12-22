#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
source tools/env/build_volume.sh
volume=$(aiverse_build_volume)
: "${BUILD_ROOT:="$volume/AIVERSE-builds/sprite-grid"}"
case "$BUILD_ROOT" in "$volume"/*) ;; *) exit 1 ;; esac
export TMPDIR="$BUILD_ROOT/tmp" EM_CACHE="$BUILD_ROOT/emcache"
mkdir -p "$TMPDIR" "$BUILD_ROOT/web"
sdk=$(dirname "$(command -v em++)")
em++ --version | grep -F "$(tr -d '\r\n' < platform/web/emscripten-version.txt)" >/dev/null
em++ -std=c++20 -Oz -I. -DNDEBUG -ffile-prefix-map="$PWD"=. \
    -sENVIRONMENT=web -sSINGLE_FILE=1 -sALLOW_MEMORY_GROWTH=1 \
    -sEXPORTED_RUNTIME_METHODS=stringToNewUTF8,HEAPF32 -sEXPORTED_FUNCTIONS=_free demos/sprite-grid/main.cpp \
    engine/data/Json.cpp engine/core/Fixed.cpp -o "$BUILD_ROOT/grid.js"
cat LICENSE "$sdk/LICENSE" "$sdk/system/lib/libcxx/LICENSE.TXT" "$sdk/system/lib/libc/musl/COPYRIGHT" > "$BUILD_ROOT/licenses"
PYTHONPATH=tools/site python3 -B - "$BUILD_ROOT" <<'PY'
import html,sys
from pathlib import Path
from web_demos import check_portable
b=Path(sys.argv[1])
s=Path("demos/sprite-grid/template.html").read_text()
s=s.replace("@LICENSES@",html.escape((b/"licenses").read_text())).replace("@ENGINE@",(b/"grid.js").read_text())
data=s.encode()
check_portable(data,"sprite-grid")
(b/"web/index.html").write_bytes(data)
PY
