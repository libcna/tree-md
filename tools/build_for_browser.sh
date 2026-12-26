#!/bin/bash
# Makes Tree MD a page for a browser, with Emscripten: dist/tree-md-<version>-browser.zip, a folder of files for any web server.
#
# usage: tools/build_for_browser.sh [<options of cmake for the first time>...]
#
# Needs an Emscripten SDK in ~/emsdk (or EMSDK), and what tools/fetch_sources.sh browser gets. JOBS is how many compilers may
# run at once (3). The build is in build-probe/browser, which is kept, so that the next one takes little time.
# To try it: python3 -m http.server -d build-probe/browser/page, then open http://localhost:8000. A page of the web has to
# come by https://, or the browser gives it no clipboard.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build=$root/build-probe/browser
jobs=${JOBS:-3}
# shellcheck disable=SC1091
source "${EMSDK:-$HOME/emsdk}/emsdk_env.sh" > /dev/null 2>&1
export EMCC_CORES=$jobs BINARYEN_CORES=$jobs
launcher=()
if command -v ccache > /dev/null; then launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache); else echo "ccache is missing; this takes longer" >&2; fi
[ -e "$build/build.ninja" ] || emcmake cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCNAUI_BUILD_TESTS=OFF "${launcher[@]}" "$@"
cmake --build "$build" --parallel "$jobs" --target tree-md

page=$build/page
mkdir -p "$page"
cp "$build"/index.html "$build"/index.js "$build"/index.wasm "$build"/index.data "$root/LICENSE" "$page/"
# The licences of all that is in it.
licenses=$page/licenses
mkdir -p "$licenses"
for each in md4c/LICENSE.md libwebp/COPYING libwebp/PATENTS lunasvg/LICENSE lunasvg/plutovg/LICENSE lunasvg/plutovg/source/FTL.TXT hunspell/license.hunspell hunspell/COPYING.MPL \
    monocypher/LICENCE.md noto-emoji/OFL.txt dejavu/LICENSE dictionaries/cs_CZ-LICENSE.txt dictionaries/en_US-LICENSE.txt; do cp "$root/third_party/$each" "$licenses/${each//\//-}"; done
cp "$HOME/deps/nlohmann_json-v3.11.3/LICENSE.MIT" "$licenses/nlohmann_json.txt"
cp "$HOME/deps/harfbuzz-10.2.0/COPYING" "$licenses/harfbuzz.txt"
cp -r "$build/cna-sdl-prebuilt/install/share/licenses/." "$licenses/"
version=$(sed -n 's/^project(.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -1)
mkdir -p "$root/dist"
archive=$root/dist/tree-md-$version-browser.zip
rm -f "$archive"
(cd "$page" && zip -q -r "$archive" .)
ls -l "$archive"
