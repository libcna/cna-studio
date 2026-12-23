#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Tries a packaged Studio on another distribution than the one that made it. Nothing of Studio is compiled there.
#
#   <enter the other root> tools/verify-studio-package-elsewhere.sh <checkout> [scenario...]
#
# Runs as root inside that distribution, in a mount namespace of its own, where the checkout is at the same
# path as outside; it is hidden before anything starts. On Ubuntu 24.04 the packages g++ ninja-build zlib1g-dev
# libzstd-dev clangd gdb xvfb xauth libegl1 libgles2 libgl1-mesa-dri libxtst6 libxcursor1 libxi6 libxrandr2 libxss1
# libxkbcommon0 have to be there, and CMake 3.30, which may lie in /root/cmake. `tools/package-studio.sh` and the
# window tests come first. Works in build-consumer/studio-package-elsewhere.
set -euo pipefail
root="$(cd "$1" && pwd)"; shift
[[ $# -gt 0 ]] || set -- sprites behaviour debugging
[[ $EUID -eq 0 ]] || { echo "this mounts, and has to be root of a namespace"; exit 2; }

work="$root/build-consumer/studio-package-elsewhere"
rm -rf "$work"; mkdir -p "$work/home" /opt/studio /opt/test /opt/textures /work
cp -r "$root/examples/MovingCube" "$work/MovingCube"
cp "$root/build/tests/cna-studio-editor-e2e" "$work/window-test"
textures="$root/examples/HelloSprites/Assets/Textures"
mount --bind "$root/build/package/cna-studio" /opt/studio
mount --bind "$work" /work
mount --bind "$textures" /opt/textures
# The window test takes the packaged editor's place, so that it finds the packaged templates and SDK.
for part in sdk share; do mkdir -p "/opt/test/$part"; mount --bind "/opt/studio/$part" "/opt/test/$part"; done
mkdir -p /opt/test/bin; cp /work/window-test /opt/studio/bin/cna-scene-player /opt/test/bin/
mount -t tmpfs none "/$(cut -d/ -f2 <<< "$root")"
mkdir -p "$root/tests" "$textures"; mount --bind /opt/textures "$textures"

export HOME=/work/home CCACHE_DISABLE=1 CMAKE_BUILD_PARALLEL_LEVEL=3 SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy
[[ -d /root/cmake/bin ]] && export PATH="/root/cmake/bin:$PATH"
cd /
grep PRETTY_NAME /etc/os-release; g++ --version | head -1; cmake --version | head -1
on_screen() { timeout 300 xvfb-run -a -s "-screen 0 1440x900x24" "$@"; }
on_screen /opt/studio/bin/cna-studio-editor /work/MovingCube/MovingCube.cnaproject --graphics=OPENGLES3 --frames=30 \
    --screenshot=/work/editor.png > /work/editor.log 2>&1 || { cat /work/editor.log; exit 1; }
[[ -s /work/editor.png ]] || { echo "the packaged editor drew no picture"; exit 1; }
echo "the packaged editor opens a project and draws it"
for scenario in "$@"; do
    LD_LIBRARY_PATH=/opt/test/sdk/lib on_screen /opt/test/bin/window-test "$scenario" --graphics=OPENGLES3 "--work-dir=/work/$scenario" \
        > "/work/$scenario.log" 2>&1 || { grep -v "^ok" "/work/$scenario.log" | tail -30; exit 1; }
    echo "$scenario works"
done
