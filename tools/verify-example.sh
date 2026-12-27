#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Builds an example with an SDK alone, installs it as it would be shipped, and plays it from the menu to the end.
#
#   tools/verify-example.sh <Ember|Beacon> <sdk> [linux|web|windows]
#
# Works in build-consumer/<example>, <example>-web or <example>-windows. What is played is in the example's
# Tools/verify.sh and, for the web, Tools/verify.mjs, with the keys in Tools/Won that its play-through.py found out.
# For the web and Windows the same is needed as for verify-web-game.sh and verify-windows-game.sh.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
name="$1"
sdk="$(cd "$2" && pwd)"
kind="${3:-linux}"
[[ -f "$root/examples/$name/Tools/verify.sh" ]] || { echo "there is no example $name to be played"; exit 2; }
emsdk="${EMSDK:-$HOME/emsdk}"
work="$root/build-consumer/${name,,}"
configure=("-DCMAKE_PREFIX_PATH=$sdk")
case "$kind" in
    linux) ;;
    web) work+="-web"; configure+=("-DCMAKE_FIND_ROOT_PATH=$sdk" "-DCMAKE_TOOLCHAIN_FILE=$emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake") ;;
    windows) work+="-windows"; configure+=("-DCMAKE_TOOLCHAIN_FILE=$sdk/lib/cmake/CnaGameplay/windows.cmake") ;;
    *) sed -n '3,8p' "$0"; exit 2 ;;
esac

mkdir -p "$work"
for item in CMakeLists.txt "$name.cnaproject" Source Scenes Assets Settings; do
    rm -rf "${work:?}/$item"
    cp -r --preserve=timestamps "$root/examples/$name/$item" "$work/$item"
done
cd "$work"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "${configure[@]}" -DCMAKE_CXX_COMPILER_LAUNCHER=ccache > configure.log 2>&1 || { cat configure.log; exit 1; }
cmake --build build --parallel 3 > build.log 2>&1 || { cat build.log; exit 1; }
rm -rf "${work:?}/dist" "${work:?}/played"
mkdir played
cmake --install build --prefix dist --strip > install.log

if [[ "$kind" == web ]]; then
    if [[ -z "${NODE_PATH:-}" ]]; then
        for modules in "$emsdk"/node/*/lib/node_modules; do
            if [[ -d "$modules/playwright" ]]; then export NODE_PATH="$modules"; fi
        done
    fi
    env -u WAYLAND_DISPLAY xvfb-run -a -s "-screen 0 1280x800x24" node "$root/tools/verify-example.mjs" "$name" dist played
    exit
fi

game=("$work/dist/$name")
if [[ "$kind" == windows ]]; then
    export WINEPREFIX="${CNA_STUDIO_WINEPREFIX:-$work/wine}" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml="
    game=(wine "$work/dist/$name.exe")
fi
if [[ "$kind" == linux && ! -x "${game[0]}" ]]; then game=("$(find "$work/dist" -name "$name" -type f -perm -u+x | head -1)"); fi

# play <name> <frames> <what the game is given...>, with the keys on standard input
play() {
    local name="$1" frames="$2"; shift 2
    cat > "played/$name.keys"
    (cd played && timeout 120 "${game[@]}" --headless --lockstep "--frames=$frames" "--input-script=$name.keys" "--dump-world=$name.json" "$@" > "$name.log" 2>&1) \
        || { echo "the game failed:"; cat "played/$name.log"; exit 1; }
}
expect() { grep -qE "$2" "played/$1" || { echo "played/$1 does not say: $2"; cat "played/${1%.*}.log" 2> /dev/null; exit 1; }; }

source "$root/examples/$name/Tools/verify.sh"

# Where the graphics driver refuses, as this one without OpenGL does, the game goes on without one.
if [[ "$kind" == linux ]]; then
    (cd played && env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 60 "${game[@]}" --lockstep --frames=20 --save-directory=driver --screenshot=driver.png > driver.log 2>&1) \
        || { echo "without a graphics driver the game fails:"; cat played/driver.log; exit 1; }
    expect driver.log 'going on with the renderer SOFTWARE'
    [[ -s played/driver.png ]] || { echo "and draws nothing"; exit 1; }
fi
echo "$name for $kind: $shows are right"
du -sh dist | cut -f1 | sed 's/^/installed size: /'
