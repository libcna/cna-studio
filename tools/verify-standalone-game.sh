#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Proves that a game needs neither Studio nor its checkout.
#
#   tools/verify-standalone-game.sh <sdk> [renderer...]
#
# Builds a copy of examples/MovingCube in build-consumer/moving-cube with nothing but CMake, a
# compiler and the SDK, installs it, and runs the installed directory in a sandbox where this
# repository, the SDK and /usr/local do not exist. Checks movement, the saved speed and the picture.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
sdk="$(cd "$1" && pwd)"; shift
renderers=("$@"); [[ ${#renderers[@]} -gt 0 ]] || renderers=(SOFTWARE OPENGLES3)
work="$root/build-consumer/moving-cube"

mkdir -p "$work"
# The build directory is kept, so that a second run compiles only what changed.
for item in CMakeLists.txt MovingCube.cnaproject Source Scenes Assets; do
    rm -rf "${work:?}/$item"
    cp -r --preserve=timestamps "$root/examples/MovingCube/$item" "$work/$item"
done
cd "$work"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_PREFIX_PATH=$sdk" \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache > configure.log
cmake --build build --parallel 3 > build.log || { cat build.log; exit 1; }
rm -rf dist
touch Assets/spare.txt
cmake --install build --prefix dist > /dev/null
rm Assets/spare.txt; touch dist/mine.txt
cmake --install build --prefix dist --strip > install.log
[[ ! -e dist/Assets/spare.txt && -e dist/mine.txt ]] || { echo "an installation leaves what the project no longer has, or takes what is not its own"; exit 1; }
rm dist/mine.txt

printf '10 +D\n70 -D\n' > keys.txt
rm -rf out; mkdir out

game() { # <speed> <name> <renderer or headless>
    local speed="$1" name="$2" mode=(--headless)
    [[ "$3" == headless ]] || mode=("--graphics=$3" "--screenshot=/out/$name.png" "--size=$([[ "$3" == SOFTWARE ]] && echo 240x135 || echo 960x540)")
    rm -rf "run-$name"; cp -al dist "run-$name"  # sed replaces the one file it changes
    sed -i "s/\"speed\": 3\b/\"speed\": $speed/" "run-$name/Scenes/Main.cnascene"
    # A new root: what is not listed is not there.
    local command=(bwrap --unshare-all --die-with-parent --ro-bind /usr /usr --tmpfs /usr/local
        --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/bin /bin --ro-bind /etc /etc
        --proc /proc --dev /dev --tmpfs /tmp --ro-bind "run-$name" /game --bind out /out --ro-bind keys.txt /keys.txt
        --setenv SDL_AUDIODRIVER dummy --setenv HOME /tmp --chdir /)
    local arguments=("${mode[@]}" --lockstep --frames=90 --input-script=/keys.txt "--dump-world=/out/$name.json")
    if [[ "$3" == headless ]]; then
        timeout 60 "${command[@]}" /game/MovingCube "${arguments[@]}" > "out/$name.log" 2>&1
    else
        timeout 60 "${command[@]}" xvfb-run -a -s "-screen 0 1280x800x24" /game/MovingCube "${arguments[@]}" > "out/$name.log" 2>&1
    fi || { echo "$name failed:"; cat "out/$name.log"; return 1; }
    rm -rf "run-$name"
}

jobs=()
game 3 headless-3 headless & jobs+=($!)
game 6 headless-6 headless & jobs+=($!)
for renderer in "${renderers[@]}"; do game 3 "$renderer" "$renderer" & jobs+=($!); done
for job in "${jobs[@]}"; do wait "$job"; done

python3 - "${renderers[@]}" <<'P'
import json, sys
def cube(name):
    world = json.load(open(f"out/{name}.json"))
    return next(e for e in world["entities"] if e["name"] == "Cube")["position"]
slow, fast = cube("headless-3"), cube("headless-6")
assert abs(slow[0] - 3.0) < 0.01, f"60 steps at speed 3 should reach x = 3, not {slow}"
assert abs(fast[0] - 6.0) < 0.01, f"the saved speed was ignored: {fast}"
for name in sys.argv[1:]:
    assert cube(name) == slow, f"{name} and the headless run disagree: {cube(name)} {slow}"
    try:
        from PIL import Image
    except ImportError:
        print("no Pillow: the pictures were not checked"); continue
    image = Image.open(f"out/{name}.png").convert("RGB")
    at = lambda x, y: image.getpixel((x * image.width // 960, y * image.height // 540))
    sky, floor, box = at(20, 20), at(480, 400), at(670, 265)
    assert sky == (92, 120, 150), f"{name}: the clear colour is {sky}"
    assert max(floor) - min(floor) < 40 and max(floor) > 60, f"{name}: the floor is {floor}"
    assert box[0] > 1.5 * box[2] and box[0] > 100, f"{name}: no orange cube where it should be: {box}"
print("standalone game: movement, saved speed", "and pictures" if len(sys.argv) > 1 else "", "are right")
P
du -sh dist | cut -f1 | sed 's/^/installed size: /'
