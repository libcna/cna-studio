#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Builds examples/MovingCube for Windows with that SDK and MinGW-w64, and plays what would be shipped in Wine.
#
#   tools/verify-windows-game.sh <windows sdk>
#
# Works in build-consumer/moving-cube-windows. Needs Wine, Xvfb and Pillow. CNA_STUDIO_WINEPREFIX names a Wine
# prefix to use; without it one is made in the same place, which takes 1.4 GB. Checks movement and the picture.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
sdk="$(cd "$1" && pwd)"
work="$root/build-consumer/moving-cube-windows"

mkdir -p "$work"
# A name that no single code page of Windows has.
game="dist Jiří 日本"
export LC_ALL=C.UTF-8
for item in CMakeLists.txt MovingCube.cnaproject Source Scenes Assets; do
    rm -rf "${work:?}/$item"
    cp -r --preserve=timestamps "$root/examples/MovingCube/$item" "$work/$item"
done
cd "$work"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$sdk/lib/cmake/CnaGameplay/windows.cmake" \
    "-DCMAKE_PREFIX_PATH=$sdk" -DCMAKE_CXX_COMPILER_LAUNCHER=ccache > configure.log
cmake --build build --parallel 4 > build.log || { cat build.log; exit 1; }
cmake --install build --prefix "$game" --strip > install.log

printf '10 +D\n70 -D\n' > "$game/keys.txt"
rm -f "$game"/out.*
# Without Mono and Gecko, which a new prefix would offer to fetch.
export WINEPREFIX="${CNA_STUDIO_WINEPREFIX:-$work/wine}" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml="
(cd "$game" && env -u WAYLAND_DISPLAY -u SDL_VIDEODRIVER SDL_AUDIODRIVER=dummy timeout 180 xvfb-run -a -s "-screen 0 1280x800x24" \
    wine MovingCube.exe --lockstep --frames=90 --size=960x540 --input-script=keys.txt --dump-world=out.json --screenshot=out.png > ../run.log 2>&1) \
    || { echo "the game failed:"; cat run.log; exit 1; }

python3 - "$game" <<'P'
import json, sys
from PIL import Image
world = json.load(open(sys.argv[1] + "/out.json"))
cube = next(e for e in world["entities"] if e["name"] == "Cube")["position"]
assert abs(cube[0] - 3.0) < 0.01, f"60 steps at speed 3 should reach x = 3, not {cube}"
image = Image.open(sys.argv[1] + "/out.png").convert("RGB")
assert image.size == (960, 540), f"the picture is {image.size}"
sky, floor, box = (image.getpixel(at) for at in ((20, 20), (480, 400), (670, 265)))
assert sky == (92, 120, 150), f"the clear colour is {sky}"
assert max(floor) - min(floor) < 40 and max(floor) > 60, f"the floor is {floor}"
assert box[0] > 1.5 * box[2] and box[0] > 100, f"no orange cube where it should be: {box}"
print("game for Windows, in Wine: movement and picture are right")
P
rm -f "$game/keys.txt" "$game"/out.*
du -sh "$game" | cut -f1 | sed 's/^/installed size: /'
