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
#   qt-6.8.2-mingw                https://download.qt.io/, the part qtbase of Qt 6.8.2 for MinGW, unpacked. Qt for Linux has to
#                                 be installed in the same version, as its tools run while this is built.
#   sqlite-amalgamation-3550000   https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
#   nlohmann_json-v3.11.3         https://github.com/nlohmann/json, tag v3.11.3
#   curl-mingw-8.22.0             https://curl.se/windows/, the package for win64-mingw, unpacked
# makensis is taken from the system or from ~/deps/nsis, where the packages nsis and nsis-common of Debian are unpacked.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
jobs=${JOBS:-3}
deps=$HOME/deps
prefix=$deps/tree-md-mingw
qt=$deps/qt-6.8.2-mingw
compiler=$(command -v x86_64-w64-mingw32-g++-posix || command -v x86_64-w64-mingw32-g++) # as in cmake/windows.cmake
launcher=()
if command -v ccache > /dev/null; then launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache); else echo "ccache is missing; this takes longer" >&2; fi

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

# --- the libraries that lie beside the program ---
runtime=$root/build-probe/runtime
rm -rf "$runtime"
mkdir -p "$runtime"/{platforms,imageformats,licenses/Qt}
cp "$qt"/bin/Qt6{Core,Gui,Widgets}.dll "$runtime/"
cp "$qt/plugins/platforms/qwindows.dll" "$runtime/platforms/"
cp "$qt"/plugins/imageformats/{qgif,qjpeg}.dll "$runtime/imageformats/"
cp "$root"/packaging/windows/qt/* "$runtime/licenses/Qt/"
cp /usr/share/doc/libqt6core6*/copyright "$runtime/licenses/Qt/qtbase-copyright.txt" # of the same version, see above
cp /usr/share/doc/gcc-mingw-w64-base/copyright "$runtime/licenses/Qt/gcc-copyright.txt"
cp /usr/share/doc/mingw-w64-x86-64-dev/copyright "$runtime/licenses/Qt/mingw-w64-copyright.txt"
for library in libstdc++-6 libgcc_s_seh-1 libwinpthread-1; do cp "$("$compiler" -print-file-name=$library.dll)" "$runtime/"; done
x86_64-w64-mingw32-strip --strip-unneeded "$runtime"/lib*.dll
# Nothing may be missing that is not a part of Windows.
for file in "$root/build-probe/tree-md.exe" "$runtime"/*.dll "$runtime"/*/*.dll; do
    for needed in $(x86_64-w64-mingw32-objdump -p "$file" | sed -n 's/.*DLL Name: //p'); do
        case $needed in
            libcurl-x64.dll) ;; # the installation of the program takes it from its own place
            Qt6* | lib*) if [ ! -e "$runtime/$needed" ]; then echo "$file needs $needed" >&2; exit 1; fi ;;
        esac
    done
done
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
