#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Builds examples/MovingCube for the browser with the web SDK alone, and plays it in one without a window.
#
#   tools/verify-web-game.sh <web sdk>
#
# Works in build-consumer/moving-cube-web. Needs Emscripten (EMSDK, else ~/emsdk), Playwright, Chrome and Xvfb.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
sdk="$(cd "$1" && pwd)"
emsdk="${EMSDK:-$HOME/emsdk}"
work="$root/build-consumer/moving-cube-web"

mkdir -p "$work"
for item in CMakeLists.txt MovingCube.cnaproject Source Scenes Assets; do
    rm -rf "${work:?}/$item"
    cp -r --preserve=timestamps "$root/examples/MovingCube/$item" "$work/$item"
done
cd "$work"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake" \
    "-DCMAKE_FIND_ROOT_PATH=$sdk" "-DCMAKE_PREFIX_PATH=$sdk" -DCMAKE_CXX_COMPILER_LAUNCHER=ccache > configure.log
cmake --build build --parallel 4 > build.log || { cat build.log; exit 1; }
cmake --install build --prefix dist-web > install.log

if [[ -z "${NODE_PATH:-}" ]]; then
    for modules in "$emsdk"/node/*/lib/node_modules; do
        if [[ -d "$modules/playwright" ]]; then export NODE_PATH="$modules"; fi
    done
fi
# Without a window, but Chrome gives WebGL only where there is a display.
env -u WAYLAND_DISPLAY xvfb-run -a -s "-screen 0 1280x800x24" node "$root/tools/verify-web-game.mjs" dist-web pictures
du -shc dist-web/index.* | tail -1 | cut -f1 | sed 's/^/size of the page: /'
