#!/bin/bash
# Gets the sources of the libraries into ~/deps, where the build looks for them, and checks that they are the right ones.
# What is there already is left as it is.
#
# usage: tools/fetch_sources.sh [windows | browser]
#   without an argument: HarfBuzz, which CNAUI needs; with "windows" also what tools/package_windows.sh needs, with "browser"
#   what tools/build_for_browser.sh needs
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
    case $file in *.zip) unzip -q "$file" -d "$work/$1" ;; *) tar -xf "$file" -C "$work/$1" ;; esac
    if [ "$2" = . ]; then mv "$work/$1" "$deps/$1"; else mv "$work/$1/$2" "$deps/$1"; fi
    echo "$1"
}
get harfbuzz-10.2.0 harfbuzz-10.2.0 620e3468faec2ea8685d32c46a58469b850ef63040b3565cde05959825b48227 https://github.com/harfbuzz/harfbuzz/releases/download/10.2.0/harfbuzz-10.2.0.tar.xz
if [ "${1:-}" = windows ]; then
    get freetype-2.13.3 freetype-2.13.3 0550350666d427c74daeb85d5ac7bb353acba5f76956395995311a9c6f063289 https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz
fi
if [ "${1:-}" = windows ] || [ "${1:-}" = browser ]; then
    get sqlite-amalgamation-3550000 sqlite-amalgamation-3550000 c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782 https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
    get nlohmann_json-v3.11.3 json d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
fi
if [ "${1:-}" = windows ]; then
    get curl-mingw-8.22.0 . f38b0ac2e3a280fd414b607c874a21e6dd4d1ed0e2ae622afbf0020917446561 https://curl.se/windows/dl-8.22.0_3/curl-8.22.0_3-win64-mingw.zip
fi
