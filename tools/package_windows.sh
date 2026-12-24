#!/bin/bash
# Makes dist/tree-md-<version>-windows-x86_64.zip on Linux, with MinGW-w64.
#
# usage: tools/package_windows.sh
#
# The build is in build-probe/, which is kept, so that the next one takes little time. The libraries are built once,
# into ~/deps/tree-md-mingw, from these sources in ~/deps:
#   freetype-2.13.3               https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz
#   sqlite-amalgamation-3550000   https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
#   nlohmann_json-v3.11.3         https://github.com/nlohmann/json, tag v3.11.3
#   curl-mingw-8.22.0             https://curl.se/windows/, the package for win64-mingw, unpacked
#   harfbuzz-10.2.0               see the README of cna-ui
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
jobs=${JOBS:-4}
toolchain=$root/../cna/cmake/toolchains/mingw-w64.cmake
deps=$HOME/deps
prefix=$deps/tree-md-mingw
launcher=()
if command -v ccache > /dev/null; then launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache); else echo "ccache is missing; this takes longer" >&2; fi

if [ ! -e "$prefix/lib/libfreetype.a" ]; then
    cmake -S "$deps/freetype-2.13.3" -B "$deps/freetype-2.13.3/build" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON "${launcher[@]}"
    cmake --build "$deps/freetype-2.13.3/build" --parallel "$jobs" --target install
fi
if [ ! -e "$prefix/lib/libsqlite3.a" ]; then
    mkdir -p "$prefix/lib" "$prefix/include"
    x86_64-w64-mingw32-gcc -O2 -DSQLITE_ENABLE_FTS5 -DSQLITE_THREADSAFE=1 -c "$deps/sqlite-amalgamation-3550000/sqlite3.c" -o "$prefix/lib/sqlite3.o"
    x86_64-w64-mingw32-ar rcs "$prefix/lib/libsqlite3.a" "$prefix/lib/sqlite3.o"
    rm "$prefix/lib/sqlite3.o"
    cp "$deps/sqlite-amalgamation-3550000/sqlite3.h" "$prefix/include/"
fi
if [ ! -d "$prefix/include/nlohmann" ]; then
    cmake -S "$deps/nlohmann_json-v3.11.3" -B "$deps/nlohmann_json-v3.11.3/build" -DJSON_BuildTests=OFF -DCMAKE_INSTALL_PREFIX="$prefix" > /dev/null
    cmake --install "$deps/nlohmann_json-v3.11.3/build" > /dev/null
fi

curl=$deps/curl-mingw-8.22.0/curl-8.22.0_3-win64-mingw
[ -e "$root/build-probe/build.ninja" ] || cmake -S "$root" -B "$root/build-probe" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$root/cmake/windows.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCURL_INCLUDE_DIR="$curl/include" -DCURL_LIBRARY="$curl/lib/libcurl.dll.a" "${launcher[@]}"
cmake --build "$root/build-probe" --parallel "$jobs" --target tree-md treemd_tests
(cd "$root/build-probe" && cpack)
rm -rf "$root/dist/_CPack_Packages"
