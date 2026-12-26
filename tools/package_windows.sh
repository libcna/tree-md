#!/bin/bash
# Makes dist/tree-md-<version>-windows-x86_64.zip and, with NSIS, the installer dist/tree-md-<version>-windows-setup.exe
# on Linux, with MinGW-w64.
#
# usage: tools/package_windows.sh [<options of cmake for the first time>...]
#
# tools/fetch_sources.sh windows gets the libraries that are named here. JOBS is how many compilers may run at once (3).
#
# The build is in build-probe/, which is kept, so that the next one takes little time. The libraries are built once,
# into ~/deps/tree-md-mingw, from these sources in ~/deps:
#   freetype-2.13.3               https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz
#   sqlite-amalgamation-3550000   https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
#   nlohmann_json-v3.11.3         https://github.com/nlohmann/json, tag v3.11.3
#   curl-mingw-8.22.0             https://curl.se/windows/, the package for win64-mingw, unpacked
#   harfbuzz-10.2.0               see the README of cna-ui
# makensis is taken from the system or from ~/deps/nsis, where the packages nsis and nsis-common of Debian are unpacked.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
jobs=${JOBS:-3}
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
    cmake -S "$deps/nlohmann_json-v3.11.3" -B "$deps/nlohmann_json-v3.11.3/build" -G Ninja -DJSON_BuildTests=OFF -DCMAKE_INSTALL_PREFIX="$prefix" > /dev/null
    cmake --install "$deps/nlohmann_json-v3.11.3/build" > /dev/null
fi

curl=$deps/curl-mingw-8.22.0/curl-8.22.0_3-win64-mingw
[ -e "$root/build-probe/build.ninja" ] || cmake -S "$root" -B "$root/build-probe" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$root/cmake/windows.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCURL_INCLUDE_DIR="$curl/include" -DCURL_LIBRARY="$curl/lib/libcurl.dll.a" "${launcher[@]}" "$@"
cmake --build "$root/build-probe" --parallel "$jobs" --target tree-md treemd_tests treemd_ui_tests
(cd "$root/build-probe" && cpack)

# --- the installer ---
version=$(sed -n 's/^project(.*VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -1)
nsis=$(command -v makensis || true)
if [ -z "$nsis" ] && [ -x "$deps/nsis/usr/bin/makensis" ]; then nsis=$deps/nsis/usr/bin/makensis; export NSISDIR=$deps/nsis/usr/share/nsis; fi
staged=$root/dist/_CPack_Packages/win64/ZIP/tree-md-$version-windows-x86_64
[ -d "$staged" ] || staged=$(dirname "$(find "$root/dist/_CPack_Packages" -name tree-md.exe | head -1)")
if [ -n "$nsis" ]; then
    # What is installed is listed, so that uninstalling removes these files only.
    lists=$root/build-probe/installer
    mkdir -p "$lists"
    (cd "$staged" && find . -type d -printf '%P\n' | sort | while IFS= read -r directory; do
        printf 'SetOutPath "$INSTDIR%s"\n' "${directory:+\\${directory//\//\\}}"
        find "./$directory" -maxdepth 1 -type f -printf '%f\n' | sort | while IFS= read -r file; do printf 'File "%s"\n' "$staged/${directory:+$directory/}$file"; done
    done) > "$lists/install.nsh"
    (cd "$staged" && find . -type f -printf '%P\n' | sort | while IFS= read -r file; do printf 'Delete "$INSTDIR\\%s"\n' "${file//\//\\}"; done
        find . -mindepth 1 -type d -printf '%P\n' | sort -r | while IFS= read -r directory; do printf 'RMDir "$INSTDIR\\%s"\n' "${directory//\//\\}"; done) > "$lists/uninstall.nsh"
    # What a version has installed that this one does not have; the installer has the version that it updates in $2.
    for removed in "$root"/packaging/removed-since-*.txt; do
        since=${removed##*-}
        printf '${If} $2 == "%s"\n' "${since%.txt}"
        while IFS= read -r file; do
            if [ -e "$staged/$file" ]; then echo "$file is in the package and in $removed" >&2; exit 1; fi
            printf 'Delete "$INSTDIR\\%s"\n' "${file//\//\\}"
        done < "$removed"
        # The directories, those inside others first. RMDir leaves one that has anything in it.
        while IFS= read -r file; do while [[ $file == */* ]]; do file=${file%/*}; printf '%s\n' "$file"; done; done < "$removed" | sort -ru |
            while IFS= read -r directory; do printf 'RMDir "$INSTDIR\\%s"\n' "${directory//\//\\}"; done
        printf '${EndIf}\n'
    done > "$lists/removed.nsh"
    "$nsis" -V2 -DVERSION="$version" -DLISTS="$lists" -DICON="$root/packaging/windows/tree-md.ico" -DOUTPUT="$root/dist/tree-md-$version-windows-setup.exe" "$root/packaging/windows/installer.nsi"
else
    echo "makensis is missing, so there is no installer" >&2
fi
rm -rf "$root/dist/_CPack_Packages"
