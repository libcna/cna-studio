#!/usr/bin/env bash
# SPDX-License-Identifier: MS-PL
#
# Makes Studio as it can be taken to another computer.
#
#   tools/package-studio.sh <build directory>
#
# writes <build directory>/package/cna-studio: bin with the editor, sdk with what games are built
# against, share with the project templates. Needs an up-to-date SDK (target cna-game-sdk). The SDK for web
# pages (target cna-game-sdk-web) goes along as sdk-web when it was built.
set -euo pipefail

build="$(cd "$1" && pwd)"
sdk="$build/sdk"; out="$build/package/cna-studio"
[[ -f "$sdk/lib/cmake/CnaGameplay/CnaGameplayConfig.cmake" ]] || { echo "no SDK in $sdk; build the target cna-game-sdk first" >&2; exit 1; }

rm -rf "$out"; mkdir -p "$out"
cmake --install "$build" --component cna-studio --prefix "$out" --strip > "$build/package.log"
cp -a "$sdk" "$out/sdk"
# Without what only a debugger inside the engine would read.
find "$out/sdk/lib" -name '*.a' -exec strip --strip-debug {} +
find "$out/sdk/lib" -name '*.so*' -type f -exec strip --strip-unneeded {} +
if [[ -f "$build/sdk-web/lib/cmake/CnaGameplay/CnaGameplayConfig.cmake" ]]; then cp -a "$build/sdk-web" "$out/sdk-web"; fi
du -sh "$out" "$out"/*
