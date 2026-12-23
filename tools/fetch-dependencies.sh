#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Creates .deps/, the pinned dependency checkouts that a sibling checkout cannot provide at the
# revision Studio needs (cmake/StudioDependencyPins.cmake). Everything else -- cna-engine,
# sharp-runtime, easy-gl, meta-gl -- is used from the sibling directories as it is.
#
# A sibling clone is only ever read: objects are borrowed from it (git clone --shared) and its
# submodule worktrees are linked. Without a sibling the public repository is cloned.
#
# `tools/fetch-dependencies.sh jolt` gets only what a build without CNA needs.
#
# Safe to run again: a checkout already at its pin is left alone, and one with local changes is
# refused rather than reset.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
deps="$root/.deps"
pins="$root/cmake/StudioDependencyPins.cmake"
mkdir -p "$deps"

pin() { sed -n "s/^set($1 \"\\(.*\\)\")\$/\\1/p" "$pins"; }

checkout() { # <name> <revision>
    local name="$1" revision="$2" sibling="$root/../$1" target="$deps/$1"
    if [[ ! -d "$target/.git" ]]; then
        if [[ -d "$sibling/.git" ]]; then
            git clone --quiet --shared --no-checkout "$sibling" "$target"
        else
            git clone --quiet --no-checkout "https://github.com/libcna/$name.git" "$target"
        fi
    fi
    if [[ "$(git -C "$target" rev-parse HEAD 2>/dev/null)" == "$revision" && -f "$target/CMakeLists.txt" ]]; then
        echo "$name: already at ${revision:0:12}"
        return
    fi
    if [[ -f "$target/CMakeLists.txt" && -n "$(git -C "$target" status --porcelain --untracked-files=no --ignore-submodules=all | grep -v ' third_party/' || true)" ]]; then
        echo "$name: .deps/$name has local changes; not touching it" >&2
        exit 1
    fi
    git -C "$target" cat-file -e "$revision^{commit}" 2>/dev/null || git -C "$target" fetch --quiet origin
    git -C "$target" checkout --quiet --detach "$revision"
    echo "$name: checked out ${revision:0:12}"
}

# CNA builds SDL3 (and optionally Draco) from submodules. A sibling that has the pinned revision
# checked out is linked; otherwise the submodule is fetched.
submodule() { # <name> <path>
    local target="$deps/$1" sibling="$root/../$1" path="$2" wanted
    [[ -e "$target/$path/CMakeLists.txt" ]] && return
    wanted="$(git -C "$target" rev-parse "HEAD:$path")"
    if [[ -e "$sibling/$path/.git" && "$(git -C "$sibling/$path" rev-parse HEAD)" == "$wanted" ]]; then
        rmdir "$target/$path" 2>/dev/null || true
        ln -sfn "$(cd "$sibling/$path" && pwd)" "$target/$path"
        echo "$1/$path: linked from the sibling checkout"
    else
        git -C "$target" submodule update --init --depth 1 "$path"
    fi
}

# CNA looks for these beside its own directory, so .deps/ gets a link to each sibling.
sibling() { # <name> <revision to clone when there is no sibling>
    if [[ -d "$root/../$1" ]]; then
        ln -sfn "../../$1" "$deps/$1"
    elif [[ ! -d "$deps/$1" ]]; then
        git clone --quiet --no-checkout "https://github.com/libcna/$1.git" "$deps/$1"
        git -C "$deps/$1" checkout --quiet --detach "$2"
        echo "$1: cloned at ${2:0:12}"
    fi
}

# Jolt is no sibling. A shared checkout in ~/deps at the pinned revision is linked, not copied.
jolt() {
    local wanted shared="$HOME/deps/jolt" target="$deps/jolt"
    wanted="$(pin CNA_STUDIO_PIN_JOLT)"
    if [[ "$(git -C "$target" rev-parse HEAD 2>/dev/null)" == "$wanted" ]]; then
        echo "jolt: already at ${wanted:0:12}"
    elif [[ -e "$target" ]]; then
        echo "jolt: .deps/jolt is another revision; remove it to get ${wanted:0:12}" >&2
        exit 1
    elif [[ "$(git -C "$shared" rev-parse HEAD 2>/dev/null)" == "$wanted" ]]; then
        ln -sfn "$shared" "$target"
        echo "jolt: linked from $shared"
    else
        git init --quiet "$target"
        git -C "$target" fetch --quiet --depth 1 https://github.com/jrouwe/JoltPhysics.git "$wanted"
        git -C "$target" checkout --quiet --detach FETCH_HEAD
        echo "jolt: checked out ${wanted:0:12}"
    fi
}

jolt
[[ "${1:-}" == "jolt" ]] && exit 0
sibling sharp-runtime "$(pin CNA_STUDIO_TESTED_SHARP_RUNTIME)"
sibling easy-gl "$(pin CNA_STUDIO_TESTED_EASY_GL)"
sibling meta-gl "$(pin CNA_STUDIO_TESTED_META_GL)"
sibling cna-engine "$(pin CNA_STUDIO_TESTED_CNA_ENGINE)"
checkout cna "$(pin CNA_STUDIO_PIN_CNA)"
submodule cna third_party/SDL
submodule cna third_party/SDL_mixer
submodule cna third_party/draco
checkout cna-ui "$(pin CNA_STUDIO_PIN_CNA_UI)"
