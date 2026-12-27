#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Creates .deps/, the checkouts Studio is built from, at the revisions of cmake/StudioDependencyPins.cmake.
#
#   tools/fetch-dependencies.sh            for work: cna-engine, sharp-runtime, easy-gl and meta-gl are links to the
#                                          sibling directories, whatever is checked out there
#   tools/fetch-dependencies.sh --pinned   for a release: every one of them is a checkout of its own at its pin
#   tools/fetch-dependencies.sh --check    changes nothing, says what is there; fails unless all is at its pin, unchanged
#   tools/fetch-dependencies.sh jolt       only what a build without CNA needs
#
# A sibling clone is only ever read: objects are borrowed from it (git clone --shared) and its
# submodule worktrees are linked. Without a sibling the public repository is cloned.
#
# cmake/patches/<name>/*.patch are changes a dependency has made itself after its pin, and that Studio cannot do
# without until the pin moves: they are applied to the checkout in .deps/, never to a sibling.
#
# Safe to run again: a checkout already at its pin is left alone, and one with local changes is
# refused rather than reset.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
deps="$root/.deps"
pins="$root/cmake/StudioDependencyPins.cmake"
mode="${1:-}"
case "$mode" in ""|--pinned|--check|jolt) ;; *) sed -n '3,11p' "$0" >&2; exit 2 ;; esac
command -v git > /dev/null || { echo "git is needed" >&2; exit 1; }
[[ "$mode" == "--check" ]] || mkdir -p "$deps"

pin() { sed -n "s/^set($1 \"\\(.*\\)\")\$/\\1/p" "$pins"; }

patches() { local patch; for patch in "$root/cmake/patches/$1"/*.patch; do [[ -e "$patch" ]] && echo "$patch"; done; return 0; }
# Whether every patch of <name> is in its checkout, whole.
patched() { local patch; while read -r patch; do git -C "$deps/$1" apply --reverse --check "$patch" 2>/dev/null || return 1; done < <(patches "$1"); }
# What differs in the checkout of <name> from its revision: not the submodules that were linked, nor what its patches change.
changes() {
    local patch touched=""
    if patched "$1"; then while read -r patch; do touched+="$(git -C "$deps/$1" apply --numstat "$patch" | cut -f3)"$'\n'; done < <(patches "$1"); fi
    git -C "$deps/$1" status --porcelain --untracked-files=no --ignore-submodules=all | grep -v ' third_party/' | grep -vxF -f <(printf '%s' "$touched" | sed '/^$/d; s/^/ M /') || true
}
patch_() { # <name> apply|unapply
    local patch
    while read -r patch; do
        if [[ "$2" == apply ]]; then
            git -C "$deps/$1" apply --reverse --check "$patch" 2>/dev/null && continue
            git -C "$deps/$1" apply "$patch" || { echo "$1: $(basename "$patch") does not apply" >&2; exit 1; }
            echo "$1: patched with $(basename "$patch")"
        else
            git -C "$deps/$1" apply --reverse "$patch"
        fi
    done < <(patches "$1")
}

checkout() { # <name> <revision>
    local name="$1" revision="$2" sibling="$root/../$1" target="$deps/$1"
    [[ -L "$target" ]] && rm "$target"  # A link to the sibling, from a run without --pinned.
    if [[ ! -d "$target/.git" ]]; then
        if [[ -d "$sibling/.git" ]]; then
            git clone --quiet --shared --no-checkout "$sibling" "$target"
        else
            git clone --quiet --no-checkout "https://github.com/libcna/$name.git" "$target"
        fi
    fi
    if [[ "$(git -C "$target" rev-parse HEAD 2>/dev/null)" == "$revision" && -f "$target/CMakeLists.txt" ]]; then
        echo "$name: already at ${revision:0:12}"
        patch_ "$name" apply
        return
    fi
    if [[ -f "$target/CMakeLists.txt" && -n "$(changes "$name")" ]]; then
        echo "$name: .deps/$name has local changes; not touching it" >&2
        exit 1
    fi
    # The patches are of the revision that is left, and come off before it is.
    if [[ -f "$target/CMakeLists.txt" && -n "$(patches "$name")" ]] && patched "$name"; then patch_ "$name" unapply; fi
    git -C "$target" cat-file -e "$revision^{commit}" 2>/dev/null || git -C "$target" fetch --quiet origin
    git -C "$target" checkout --quiet --detach "$revision"
    echo "$name: checked out ${revision:0:12}"
    patch_ "$name" apply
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

# CNA looks for these beside its own directory, so .deps/ gets a link to each sibling, or a checkout
# where there is none. One that --pinned made stays until it is removed.
sibling() { # <name> <tested revision>
    if [[ "$mode" != "--pinned" && -d "$root/../$1" && ( -L "$deps/$1" || ! -e "$deps/$1" ) ]]; then
        ln -sfn "../../$1" "$deps/$1"
        [[ "$(git -C "$deps/$1" rev-parse HEAD 2>/dev/null)" == "$2" ]] || echo "$1: the sibling is not at the tested revision ${2:0:12}"
    else
        checkout "$1" "$2"
    fi
}

# Says what is there. Submodules are the pinned commit's own business, and links to them count as changes to git.
check() { # <name> <revision>
    local target="$deps/$1" found
    if ! found="$(git -C "$target" rev-parse HEAD 2>/dev/null)"; then echo "$1: missing"; wrong=1
    elif [[ "$found" != "$2" ]]; then echo "$1: at ${found:0:12}, wanted ${2:0:12}"; wrong=1
    elif ! patched "$1"; then echo "$1: at ${2:0:12}, without the patches of cmake/patches/$1"; wrong=1
    elif [[ -n "$(changes "$1")" ]]; then echo "$1: at ${2:0:12}, with local changes"; wrong=1
    else echo "$1: ${2:0:12}$(patches "$1" | sed 's|.*/| + |; s|\.patch$||' | tr -d '\n')"; fi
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

if [[ "$mode" == "--check" ]]; then
    wrong=0
    check cna "$(pin CNA_STUDIO_PIN_CNA)"
    check cna-engine "$(pin CNA_STUDIO_TESTED_CNA_ENGINE)"
    check sharp-runtime "$(pin CNA_STUDIO_TESTED_SHARP_RUNTIME)"
    check easy-gl "$(pin CNA_STUDIO_TESTED_EASY_GL)"
    check meta-gl "$(pin CNA_STUDIO_TESTED_META_GL)"
    check cna-ui "$(pin CNA_STUDIO_PIN_CNA_UI)"
    check jolt "$(pin CNA_STUDIO_PIN_JOLT)"
    exit "$wrong"
fi

jolt
[[ "$mode" == "jolt" ]] && exit 0
sibling sharp-runtime "$(pin CNA_STUDIO_TESTED_SHARP_RUNTIME)"
sibling easy-gl "$(pin CNA_STUDIO_TESTED_EASY_GL)"
sibling meta-gl "$(pin CNA_STUDIO_TESTED_META_GL)"
sibling cna-engine "$(pin CNA_STUDIO_TESTED_CNA_ENGINE)"
checkout cna "$(pin CNA_STUDIO_PIN_CNA)"
submodule cna third_party/SDL
submodule cna third_party/SDL_mixer
submodule cna third_party/draco
checkout cna-ui "$(pin CNA_STUDIO_PIN_CNA_UI)"
# One at its pin but changed by hand is no release either.
if [[ "$mode" == "--pinned" ]]; then exec "${BASH_SOURCE[0]}" --check; fi
