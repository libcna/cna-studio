# Status, plan and handoff of the game environment

The one place that says what works *now*. `plan.md`, `HANDOFF.md` and `NEXT.md` describe Studio 1.0.
Scope: [ADR-003](ADR-003-GAME-ENVIRONMENT.md). Last updated: 2026-12-22.

"Tested" names an automated test. "Partial" says what is missing. Nothing is listed because it has a
menu entry.

## Milestones

| | State |
|---|---|
| 0 Restore the baseline | Core and CNA-enabled builds work on Linux, and their tests run. The 1.0 desktop starts on CNA 0.3.0 without shadows and sky |
| 1 New CNAUI shell | **Not started.** Waits for the owner's decision whether CNAUI may be compiled as a dependency here |
| 2 Gameplay, the moving cube | Works through Studio's services, the command line and the shipped game. The step that is missing is the user interface for it |
| 3 Editor workflows | Not started in the new shell. 1.0's workflows still work in the old one |
| 4 C++ editing | The model works without a user interface: text, undo, search, colours, clangd |
| 5 Hardening | Partly: the SDK, a stripped 18 MB game, verification in a sandbox |

## Feature parity and new features

| Feature | State | Evidence |
|---|---|---|
| Read and write 1.0 projects, scenes, prefabs, assets byte for byte | Tested | `CnaStudioTests`, `SceneInstanceTests` |
| Unknown components, properties and fields survive | Tested | same, `GameplayProjectTests` |
| +Y up scenes; a 1.0 scene converts only on request, with undo | Tested | `SceneViewTests`, `SceneCoordinatesTests` |
| Entities, transforms, behaviours, lifecycle, fixed steps, collisions of boxes | Tested | `CnaGameplayTests` |
| Named input actions; keyboard, mouse, gamepad | Keyboard tested; mouse and gamepad written, not exercised | `CnaGameplayTests` |
| Meshes, PBR materials, lights, shadows on OPENGLES3 and SOFTWARE | Tested by picture for primitives, a directional light and its shadow. Imported models, textured materials, point and spot lights: written, geometry tested, not yet checked by picture | `CnaGameRunsWithoutStudio` |
| Sprites, tilemaps, sprite animation | Order and geometry tested, not yet checked by picture | `SceneViewTests` |
| Audio | Written, compiles, **not exercised** | |
| Sky and environment light | **Missing.** CNA retired what 1.0 used | [DEPENDENCIES](DEPENDENCIES.md) |
| Create a project, a behaviour, build, find the error, play, crash, stop | Tested | `CnaStudioGameWorkflow` |
| Fields in the Inspector from the build's metadata, undo, save, reopen, live edit | Tested, except that the live edit's effect is checked only inside the runtime | `CnaStudioGameWorkflow`, `PlaySessionTests` |
| Text of a source file: byte-exact files, undo, UTF-8 and UTF-16 positions, tabs, search | Tested | `CodeEditingTests` |
| clangd: completion, diagnostics, go to definition, hover | Tested against clangd 19 | `CodeEditingTests` |
| The game without Studio, SDK and checkout | Tested on Linux x86-64 | `CnaGameRunsWithoutStudio` |
| Prefabs in the runtime | Instantiation and references tested; overrides use 1.0's own code | `SceneInstanceTests` |
| Windows, macOS, web | **Never built** | |

## Limits of the renderer

Three directional lights; one point or spot light per mesh, the strongest; no separate occlusion
map, only one shared with roughness and metalness; no mipmaps; sprites are filtered linearly. The
software renderer draws about two 960x540 frames a second and is for tests.

## Commands

All builds use the shared ccache and at most three jobs.

```
tools/fetch-dependencies.sh
cmake -S . -B build -G Ninja -DCNA_STUDIO_WITH_CNA=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build build --parallel 3
cd build && ctest -j 6 -LE slow            # `slow` compiles CNA again, several times
tools/verify-standalone-game.sh build/sdk  # the shipped game, in a sandbox
```

Last results, 2026-12-22, Debian 13, GCC 14.2, Mesa llvmpipe under Xvfb, CNA enabled: **97 of 97**
CTest cases (1859 cases of `cna-studio-tests`, 41 of `cna-gameplay-tests`) in 32 s with `-LE slow`.

Editing text, RelWithDebInfo, 50 visible lines coloured after each key near the top of the file:

| Lines | Load | First look at the end | Key, median | Key, 99th percentile |
|---|---|---|---|---|
| 1 000 | 0.3 ms | 0.7 ms | 0.04 ms | 0.06 ms |
| 10 000 | 3.5 ms | 8.4 ms | 0.04 ms | 0.14 ms |
| 100 000 | 31 ms | 94 ms | 0.05 ms | 1.0 ms |

This is the model and the colouring, without drawing.

## Next

1. The owner's answer about CNAUI, then the shell of milestone 1: scene tree, viewport, Inspector.
2. Check by picture: a textured glTF model, each kind of light, a sprite scene.
