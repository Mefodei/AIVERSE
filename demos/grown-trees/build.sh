#!/usr/bin/env bash
# Builds demos/grown-trees/index.html: one self-contained page (engine code, viewer and licences inside).
# Needs em++ on PATH (Emscripten 6.0.13). OUT defaults to a temporary folder.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=${OUT:-$(mktemp -d)}
mkdir -p "$out"
sdk=$(dirname "$(command -v em++)")
em++ -std=c++20 -O3 -I. -DNDEBUG -fwasm-exceptions -ffile-prefix-map="$PWD"=. -Wall -Wextra -Werror \
    -sSINGLE_FILE=1 -sMODULARIZE=1 -sEXPORT_NAME=createTerra -sENVIRONMENT=worker -sSTACK_SIZE=2097152 -sALLOW_MEMORY_GROWTH=1 \
    -sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8,HEAPF32,HEAPU32 demos/grown-trees/Tree.cpp -o "$out/engine.js"
cat LICENSE "$sdk/LICENSE" "$sdk/system/lib/libcxx/LICENSE.TXT" "$sdk/system/lib/libc/musl/COPYRIGHT" | tr -d '\r' > "$out/notices.txt"
python3 - "$out" <<'P'
import html, pathlib, sys
out = pathlib.Path(sys.argv[1]); here = pathlib.Path('demos/grown-trees')
page = (here / 'page.html').read_text(encoding='utf-8')
engine = (out / 'engine.js').read_text(encoding='utf-8')
assert '</script' not in engine
for mark, text in {'@ENGINE@': engine, '@VIEWER@': (here / 'viewer.js').read_text(encoding='utf-8'), '@NOTICES@': html.escape((out / 'notices.txt').read_text(encoding='utf-8'))}.items():
    assert page.count(mark) == 1
    page = page.replace(mark, text)
(here / 'index.html').write_text(page, encoding='utf-8', newline='\n')
print('index.html', len(page.encode()) // 1024, 'KB')
P
