#!/bin/bash
# Gets the sources of the libraries into ~/deps, where the build looks for them, and checks that they are the right ones.
# What is there already is left as it is.
#
# usage: tools/fetch_sources.sh windows | browser
#   what tools/package_windows.sh or tools/build_for_browser.sh needs; a build for Linux takes everything from the system
set -euo pipefail
deps=$HOME/deps
mkdir -p "$deps"
work=$(mktemp -d "$deps/fetch.XXXXXX")
trap 'rm -rf "$work"' EXIT

# get <directory in ~/deps> <directory in the archive, or . if it has none> <sha256> <address>
get() {
    if [ -e "$deps/$1" ]; then echo "$1 is there already"; return; fi
    local file=$work/${4##*/}
    curl -fsSL --retry 3 -o "$file" "$4"
    echo "$3  $file" | sha256sum --check --quiet
    mkdir "$work/$1"
    case $file in *.zip) unzip -q "$file" -d "$work/$1" ;; *.7z) (cd "$work/$1" && cmake -E tar xf "$file") ;; *) tar -xf "$file" -C "$work/$1" ;; esac
    if [ "$2" = . ]; then mv "$work/$1" "$deps/$1"; else mv "$work/$1/$2" "$deps/$1"; fi
    echo "$1"
}
if [ "${1:-}" != windows ] && [ "${1:-}" != browser ]; then sed -n 's/^# \{0,1\}//p' "$0" | sed -n '4,6p' >&2; exit 1; fi
qt=https://download.qt.io/online/qtsdkrepository
if [ "${1:-}" = windows ] || [ "${1:-}" = browser ]; then
    get sqlite-amalgamation-3550000 sqlite-amalgamation-3550000 c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782 https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
    get nlohmann_json-v3.11.3 json d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
fi
if [ "${1:-}" = windows ]; then
    get qt-6.8.2-mingw . 577dae1a94c480259960854dd2480d4ded03ab8473f5b73b3dbd1542df27d308 $qt/windows_x86/desktop/qt6_682/qt6_682/qt.qt6.682.win64_mingw/6.8.2-0-202501260838qtbase-Windows-Windows_10_22H2-Mingw-Windows-Windows_10_22H2-X86_64.7z
    get curl-mingw-8.22.0 . f38b0ac2e3a280fd414b607c874a21e6dd4d1ed0e2ae622afbf0020917446561 https://curl.se/windows/dl-8.22.0_3/curl-8.22.0_3-win64-mingw.zip
fi
