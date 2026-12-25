#!/bin/bash
# Gets the repositories that Tree MD is built with, in the commits of .github/siblings.txt, into the directory beside this
# checkout. What is there already is left as it is.
#
# usage: tools/fetch_siblings.sh
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
while read -r name commit; do
    [[ -z $name || $name == \#* ]] && continue
    target=$root/../$name
    if [ -e "$target" ]; then echo "$name is there already"; continue; fi
    git init -q "$target"
    git -C "$target" remote add origin "https://github.com/libcna/$name.git"
    git -C "$target" fetch -q --depth 1 origin "$commit"
    git -C "$target" -c advice.detachedHead=false checkout -q FETCH_HEAD
    # Only those of the repository itself: SDL_mixer has more of its own, which are not used.
    git -C "$target" submodule update -q --init --depth 1
    echo "$name $commit"
done < "$root/.github/siblings.txt"
