# Status, plan and handoff of the game environment

The one place that says what works *now*. `plan.md`, `HANDOFF.md` and `NEXT.md` describe Studio 1.0.
Scope: [ADR-003](ADR-003-GAME-ENVIRONMENT.md). Last updated: 2026-12-22.

"Tested" names an automated test. "Partial" says what is missing. Nothing is listed because it has a
menu entry.

## Milestones

| | State |
|---|---|
| 0 Restore the baseline | Core and CNA-enabled builds work on Linux, and their tests run. The 1.0 desktop starts on CNA 0.3.0 without shadows and sky |
| 1 New CNAUI shell | **Works.** `cna-studio-editor` opens a project, shows its scene in 3D and 2D, selects from the picture or the tree, edits in the Inspector and with the gizmo, undoes, saves, reopens, and stays right after resizing. `CnaStudioEditor_editing` does all of it with a real pointer and keyboard on a virtual screen |
| 2 Gameplay, the moving cube | **Works**, in the window too: project, cube, behaviour, a compile error with its place, Play, the cube walks by keyboard, the speed is edited meanwhile, Pause, Step, Stop, a crash (`CnaStudioEditor_behaviour`). The game alone gives the same result (`CnaStudioGameWorkflow`, `CnaGameRunsWithoutStudio`) |
| 3 Editor workflows | **Works**, with the gaps listed below: assets, materials, prefabs, moving panels, recovery, recent projects, preferences (`CnaStudioEditor_assets`, `_layout`, `_recovery`), and a 2D game made from nothing in the window, played by keyboard, then run alone (`CnaStudioEditor_sprites`) |
| 4 C++ editing | **Works.** The Code mode has the project's files, tabs, colours, find and replace, search in the project, completion, errors as you type, go to definition and back (`CnaStudioEditor_code`, `CnaStudioEditor_behaviour`). Ctrl+Shift+E opens the project or the file in the user's own editor (`CnaStudioEditor_layout`). An input method is written and not exercised |
| 5 Hardening | Partly: a packaged Studio, an idle editor that rests, the SDK, a stripped 18 MB game, verification in a sandbox |

## Feature parity and new features

| Feature | State | Evidence |
|---|---|---|
| Read and write 1.0 projects, scenes, prefabs, assets byte for byte | Tested | `CnaStudioTests`, `SceneInstanceTests` |
| Unknown components, properties and fields survive | Tested | same, `GameplayProjectTests` |
| +Y up scenes; a 1.0 scene converts only on request, with undo | Tested | `SceneViewTests`, `SceneCoordinatesTests` |
| Entities, transforms, behaviours, lifecycle, fixed steps, collisions of boxes | Tested | `CnaGameplayTests` |
| Named input actions; keyboard, mouse, gamepad | Keyboard tested; mouse and gamepad written, not exercised | `CnaGameplayTests` |
| Meshes, imported models, textured PBR materials, directional, point and spot lights, shadows of a directional light, on OPENGLES3 and SOFTWARE | Tested by picture, in both kinds of scene. So are base, normal, emissive, roughness and metalness maps and fog; SOFTWARE draws no fog, and the game says so | `CnaGameplayPictures`, `CnaGameRunsWithoutStudio` |
| Sprites | Tested, by picture too | `SceneViewTests`, `CnaGameplayPictures` |
| Tilemaps, sprite animation | Tested, by picture too, in both kinds of scene. | `SceneViewTests`, `CnaGameplayPictures` |
| Audio | Written, compiles, **not exercised** | |
| Sky and environment light | **Missing.** CNA retired what 1.0 used | [DEPENDENCIES](DEPENDENCIES.md) |
| Create a project, a behaviour, build, find the error, play, crash, stop | Tested | `CnaStudioGameWorkflow` |
| Build and Play in the 1.0 shell for a game with behaviours | The choice of the executable is tested; pressing the button in a window is not | `GameplayProjectTests` |
| Fields in the Inspector from the build's metadata, undo, save, reopen, live edit | Tested, except that the live edit's effect is checked only inside the runtime | `CnaStudioGameWorkflow`, `PlaySessionTests` |
| Asset browser: folders, search, pictures, import, rename, move, copy, delete with undo, drop into the scene or onto a field | Tested. Dropping files from another program and the file chooser: written, **not exercised** | `EditorAssetTests`, `CnaStudioEditor_assets` |
| Files changed by other programs are noticed | Tested | `EditorAssetTests` |
| Materials and import settings in the Inspector | Tested | `EditorAssetTests`, `CnaStudioEditor_assets` |
| Prefabs in the editor: create, place, what differs, apply, revert | Tested | same |
| Panels moved by their tabs, closed, shown again, kept between runs | Tested. A panel cannot float in a window of its own | `CnaStudioEditor_layout` |
| Unsaved work offered after a crash; recent projects | Tested | `CnaStudioEditor_recovery` |
| The values of several selected entities at once: only the number that was changed is given to the others; components added and removed | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Layers: their list, selecting what is on one. They sort and hide nothing, in the game neither, as in 1.0 | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Colour, light, metallic or roughness alone, edges, normals, boxes, the gizmo in the middle. Metallic and roughness show the material's number, not its map | Tested; metallic and roughness only by use of the same code | `EditorSessionTests`, `CnaStudioEditor_editing` (pixels) |
| Changing the shortcuts of the menu's commands; the tools' letters (Q W E R T F) are fixed | Tested | `CnaStudioEditor_layout` |
| What is missing or contradictory in the scene is listed under Problems; a click selects the entity | Tested | `CnaStudioEditor_layout` |
| Comparing renderers: the same step of the game drawn by each, with the difference | Tested | `CnaStudioEditor_sprites` (the same picture); a 3D scene differs in 0.014 % of the points |
| A picture of the view, or of the game while it runs, saved to `Captures` | Tested | `CnaStudioEditor_sprites` |
| About and diagnostics, to copy into a report | Tested; copying not | `CnaStudioEditor_sprites` |
| Plugins of 1.0: components, commands, panels of texts, buttons, boxes, fields and trees; `--plugins=DIR` or `plugins/` beside the program | Tested with a real library | `CnaStudioEditor_plugins` |
| Moving and turning along the entity's own axes; the grid can be hidden | Tested; the grid only by use | `EditorSessionTests` |
| Mouse as in Maya or Blender, speed of flying, direction of the wheel | Tested; the speed only by use | `EditorSessionTests` |
| Light colours | Tested, looked at | `CnaStudioEditor_layout` |
| Play of a 1.0 project without building it, by `cna-scene-player`. Unlike 1.0's player it also draws the models of a 2D scene | Tested in the window. Two pictures compared with 1.0's by eye | `CnaStudioEditor_old` |
| Build and Play of a project with a `CMakeLists.txt` of its own (`XnaCompatible`): the program it makes is run. It cannot be paused or stepped. The template builds with the SDK, without a checkout of CNA | Tested, with builds | `CnaStudioGameWorkflow` |
| Making a 1.0 project a game with C++ behaviours; files in the way are renamed, not lost | Tested, with a build | `GameplayProjectTests`, `CnaStudioGameWorkflow`, `CnaStudioEditor_old` |
| A game ends when Studio is killed | The cause, an inherited connection, is tested. The killing itself was tried once by hand: 0.2 s | `PlayerTests` |
| Named layouts; panels that float over the others inside the window | Tested | `CnaStudioEditor_layout` |
| Loading the scene anew in the running game | Written; from the menu not tested | `GameWorkflowE2E` tests the message |
| The history as a list; a click goes to that step | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Group and ungroup; the 3D view from six sides, with or without perspective | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Restart of the running game | Tested | `CnaStudioEditor_behaviour` |
| Tiles: painting, erasing, filling, taking one, a sheet to choose from; another size of the map keeps every tile in its place | Tested | `EditorSessionTests`, `CnaStudioEditor_tiles` |
| Studio as a package, `build/package/cna-studio`, 128 MB with the SDK | Tested on Debian 13 in a sandbox without this checkout: opens a project; makes, builds, plays and ships a 2D game | `CnaStudioPackageRunsAlone` |
| Game > Make Finished Game writes `dist`, which runs without Studio, and removes what the project no longer has | Tested | `CnaStudioEditor_sprites` |
| Preferences: interface size, external editor, build jobs, rescue copies, reopening the last project | Size, editor and keeping them are tested; build jobs and reopening are written, **not exercised**. The rows of a layout keep their share of the window, so a large interface may leave the picture narrow until View > Reset Layout | `CnaStudioEditor_layout` |
| Text of a source file: byte-exact files, undo, UTF-8 and UTF-16 positions, tabs, search | Tested | `CodeEditingTests` |
| clangd: completion, diagnostics, go to definition, hover | Tested against clangd 19 | `CodeEditingTests` |
| The game without Studio, SDK and checkout | Tested on Linux x86-64 | `CnaGameRunsWithoutStudio` |
| Prefabs in the runtime | Instantiation and references tested; overrides use 1.0's own code | `SceneInstanceTests` |
| Windows, macOS, web | **Never built** | |

## What the 1.0 interface has and the new editor does not

- "Package" of a 1.0 project as C++ sources. `cna-studio --export` still does it, and **Make It a C++ Game**
  leads to a finished game.

Things that look missing and are not, or are missing in both:

- A scene's sky (`.cnaenv`, in the scene's `environment`) is drawn and lights the scene in neither. CNA
  dropped what 1.0 drew it with; 1.0 still offers the setting. Its values are read and kept.
- A plugin's panel cannot show pictures, take drops or open context menus. 1.0's native interface did not
  draw such panels at all.

This list was compared command by command, once wrongly: Play of 1.0 projects was missing from it.

## Cost of the idle editor

Measured with MovingCube open, 1440x900, under Xvfb with Mesa's software OpenGL, on a machine that was busy
with other work: 62 and 72 % of one core and about 260 MB in two runs, where it was 689 % before. Of that the
editor's own thread takes about 5 %; the rest is Mesa drawing the interface ten times a second, which a
graphics card would do. Not measured on a graphics card.

At rest the scene's picture is not drawn again and the window ten times a second; for half a second after any
input, and during a build, up to 120 times. `CnaStudioEditor_editing` checks that it does come to rest.

## Limits of the renderer

The editor's window needs OPENGLES3: CNA's SOFTWARE renderer opens no window. The editor refuses it unless a
screenshot is asked for.

Three directional lights; one point or spot light per mesh, the strongest; no separate occlusion
map, only one shared with roughness and metalness; no mipmaps; sprites are filtered linearly. The
software renderer draws about two 960x540 frames a second and is for tests. It also leaves out some
pixels on the line that two triangles share; that is in CNA 0.3.0, not here.

A point or spot light weakens by Studio's rule, (1 - distance / range)², whatever the unit. CNA's
effect would divide by the square of the plain distance, which made lamps invisible in scenes
measured in pixels; `SceneRenderer.cpp` draws each item at the scale of its light instead.

## Commands

All builds use the shared ccache and at most three jobs.

```
tools/fetch-dependencies.sh
cmake -S . -B build -G Ninja -DCNA_STUDIO_WITH_CNA=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build build --parallel 3
cd build && ctest -j 6 -LE slow            # `slow` compiles CNA again, several times
tools/verify-standalone-game.sh build/sdk  # the shipped game, in a sandbox
cmake --build build --target cna-game-sdk && cmake --build build --target cna-studio-package
tools/verify-studio-package.sh build       # the packaged Studio, in a sandbox
```

Last results, 2026-12-22, Debian 13, GCC 14.2, Mesa llvmpipe under Xvfb, CNA enabled: **116 of
116** CTest cases with `-LE slow`, the last failing one after its expectation was corrected and in a run of its
own. The AddressSanitizer result below is older than the floating panels, the scene player and the
conversion of 1.0 projects.

Without CNA, Debug with AddressSanitizer (`build-asan/`, `-DCNA_STUDIO_WITH_CNA=OFF`): **77 of 77**, nothing
reported, 259 s with three jobs on a busy machine.

Tests that open windows do so on an Xvfb which CTest starts and stops. `CNA_STUDIO_TEST_DISPLAY` names
another display; a build directory configured before 2026-12-22 may still name `:0`, your desktop.

The `slow` label: 8 of 8 (every template built and run, the export, and `CnaStudioCoreWorkflow`, which
compiles all of CNA and took 18 minutes with a cold cache; all eight took 2 minutes with a warm one).

Editing text, RelWithDebInfo, 50 visible lines coloured after each key near the top of the file:

| Lines | Load | First look at the end | Key, median | Key, 99th percentile |
|---|---|---|---|---|
| 1 000 | 0.3 ms | 0.7 ms | 0.04 ms | 0.06 ms |
| 10 000 | 3.5 ms | 8.4 ms | 0.04 ms | 0.14 ms |
| 100 000 | 31 ms | 94 ms | 0.05 ms | 1.0 ms |

This is the model and the colouring, without drawing. In the window, 1440x900, OPENGLES3 drawn by the
processor (llvmpipe), frame to frame, printed by `CnaStudioEditor_code`:

| Lines | Typing, median | 99th percentile | Scrolling, median | 99th percentile |
|---|---|---|---|---|
| 1 000 | 12.1 ms | 14.8 ms | 10.1 ms | 18.0 ms |
| 10 000 | 12.5 ms | 15.6 ms | 11.9 ms | 18.3 ms |
| 100 000 | 15.3 ms | 20.5 ms | 12.7 ms | 18.0 ms |

Completion and checking need clangd and the first build, which writes the compile commands.

## Next

1. Audio, gamepad and mouse in a running game are written and not exercised.
2. Leaving out the 1.0 interface.
3. Trying the package on another distribution. It needs CMake,
   Ninja and a C++23 compiler there, as for any game project, and the C++ library it was built with or a newer one.
