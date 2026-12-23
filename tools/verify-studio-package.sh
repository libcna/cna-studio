#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Proves that a packaged Studio needs nothing of its checkout.
#
#   tools/verify-studio-package.sh <build directory>
#
# Runs in a sandbox where this repository and /usr/local do not exist: first the packaged editor,
# which has to draw an example; then the window test `sprites` in the editor's place, which makes a
# project from the packaged templates, builds it with the packaged SDK, plays it and ships it.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="$(cd "$1" && pwd)"
package="$build/package/cna-studio"; work="$root/build-consumer/studio-package"
rm -rf "$work"; mkdir -p "$work/home"
cp -r "$root/examples/MovingCube" "$work/MovingCube"

# A system's own CMake can be too old for a game. The one in use comes along when it is somewhere else.
cmake="$(realpath "$(command -v cmake)")"; own_cmake=()
if [[ "$cmake" != /usr/bin/* ]]; then
    own_cmake=(--ro-bind "$cmake" /opt/cmake/bin/cmake)
    for part in "${cmake%/bin/*}"/share/cmake-*; do own_cmake+=(--ro-bind "$part" "/opt/cmake/share/${part##*/}"); done
fi

inside() {
    timeout 200 bwrap --unshare-all --die-with-parent --ro-bind /usr /usr --tmpfs /usr/local \
        --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/bin /bin --ro-bind /etc /etc \
        --proc /proc --dev /dev --tmpfs /tmp --bind "$work" /work \
        --ro-bind "$package/sdk" /opt/cna-studio/sdk --ro-bind "$package/share" /opt/cna-studio/share \
        --ro-bind "$package/bin/cna-studio-editor" /opt/cna-studio/bin/cna-studio-editor \
        --ro-bind "$package/bin/cna-scene-player" /opt/cna-studio/bin/cna-scene-player \
        --ro-bind "$build/tests/cna-studio-editor-e2e" /opt/cna-studio/bin/window-test \
        --dir "$root/tests" --ro-bind "$root/examples/HelloSprites/Assets/Textures" "$root/examples/HelloSprites/Assets/Textures" \
        "${own_cmake[@]}" --clearenv --setenv PATH /opt/cmake/bin:/usr/bin:/bin --setenv HOME /work/home --setenv CCACHE_DISABLE 1 --setenv CMAKE_BUILD_PARALLEL_LEVEL 3 \
        --setenv SDL_VIDEODRIVER x11 --setenv SDL_AUDIODRIVER dummy --chdir / \
        xvfb-run -a -s "-screen 0 1440x900x24" "$@"
}

inside /opt/cna-studio/bin/cna-studio-editor /work/MovingCube/MovingCube.cnaproject --graphics=OPENGLES3 \
    --frames=30 --screenshot=/work/editor.png > "$work/editor.log" 2>&1 || { cat "$work/editor.log"; exit 1; }
[[ -s "$work/editor.png" ]] || { echo "the packaged editor drew no picture"; exit 1; }
# The test is not part of the package, so it is told where the libraries are.
inside env LD_LIBRARY_PATH=/opt/cna-studio/sdk/lib /opt/cna-studio/bin/window-test sprites --graphics=OPENGLES3 --work-dir=/work/sprites \
    > "$work/sprites.log" 2>&1 || { tail -40 "$work/sprites.log"; exit 1; }
echo "the packaged Studio opens a project, and makes, builds, plays and ships a game"
