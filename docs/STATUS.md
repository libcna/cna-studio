# Status, plan and handoff of the game environment

The one place that says what works *now*. `plan.md`, `HANDOFF.md` and `NEXT.md` describe Studio 1.0.
Scope: [ADR-003](ADR-003-GAME-ENVIRONMENT.md). Last updated: 2026-12-23.

**Version 2.0.0-alpha.** What a beta still waits for is under [Next](#next).

"Tested" names an automated test. "Partial" says what is missing. Nothing is listed because it has a
menu entry.

## Milestones

| | State |
|---|---|
| 0 Restore the baseline | Core and CNA-enabled builds work on Linux, and their tests run |
| 1 New CNAUI shell | **Works.** `cna-studio-editor` opens a project, shows its scene in 3D and 2D, selects from the picture or the tree, edits in the Inspector and with the gizmo, undoes, saves, reopens, and stays right after resizing. `CnaStudioEditor_editing` does all of it with a real pointer and keyboard on a virtual screen |
| 2 Gameplay, the moving cube | **Works**, in the window too: project, cube, behaviour, a compile error with its place, Play, the cube walks by keyboard, the speed is edited meanwhile, Pause, Step, Stop, a crash (`CnaStudioEditor_behaviour`). The game alone gives the same result (`CnaStudioGameWorkflow`, `CnaGameRunsWithoutStudio`) |
| 3 Editor workflows | **Works**, with the gaps listed below: assets, materials, prefabs, moving panels, recovery, recent projects, preferences (`CnaStudioEditor_assets`, `_layout`, `_recovery`), and a 2D game made from nothing in the window, played by keyboard, then run alone (`CnaStudioEditor_sprites`) |
| 4 C++ editing | **Works.** The Code mode has the project's files, tabs, colours, find and replace, search in the project, completion, errors as you type, go to definition and back (`CnaStudioEditor_code`, `CnaStudioEditor_behaviour`). Ctrl+Shift+E opens the project or the file in the user's own editor (`CnaStudioEditor_layout`). An input method is written and not exercised |
| 5 Hardening | Partly: the 1.0 interface is gone, with everything only it used; a packaged Studio, an idle editor that rests, the SDK, a stripped 18 MB game, verification in a sandbox |

## Feature parity and new features

| Feature | State | Evidence |
|---|---|---|
| Read and write 1.0 projects, scenes, prefabs, assets byte for byte | Tested | `CnaStudioTests`, `SceneInstanceTests` |
| Unknown components, properties and fields survive | Tested | same, `GameplayProjectTests` |
| +Y up scenes; a 1.0 scene converts only on request, with undo | Tested | `SceneViewTests`, `SceneCoordinatesTests` |
| Entities, transforms, behaviours, lifecycle, fixed steps | Tested | `CnaGameplayTests` |
| Bodies that fall, push, roll, bounce and rest, in 2D and 3D; triggers, rays, moving platforms, floors of tiles; the same steps give the same result. 300 crates in a heap take 0.7 ms a step | Tested; from a scene made with Studio to the finished game too | `CnaGameplayTests`, `CnaStudioGameWorkflow` |
| A figure that walks (`Character`): stairs up and down, slopes, sliding off steep ones, jumping, lifts, pushing bodies, triggers and layers. Walls that move and bodies that hit it push it, by their weight. `raycast` and `overlapSphere` by layer | Tested in the runtime, in 3D and 2D; in the editor adding it | `CnaGameplayTests`, `EditorSessionTests` |
| Joints (hinge, ball, fixed, slider, distance) with limits, motors, springs and breaking; the shape of a model; layers that pass through each other; smooth motion between two steps | Tested in the runtime, in 2D and 3D; in the editor adding a joint and choosing layers | `CnaGameplayTests`, `EditorSessionTests`, `CnaStudioEditor_editing` |
| Vehicles in 3D and 2D: sprung wheels that steer, drive, brake and slide, five gears, no lean beyond a limit | Tested in the runtime; in the editor adding a vehicle and a wheel. `examples/Buggy` was looked at: a jump, a skid with smoke, crates, bumps. No tracks and no motorcycle that keeps its balance; engine sound is the game's | `CnaGameplayTests`, `EditorSessionTests`, `CnaStudioEditor_editing` |
| Particles in 2D and 3D: rate, burst, colour, size, drag, gravity, light; those of the selected entity fly in the editor | Tested, by both renderers | `CnaGameplayTests`, `CnaGameplayPictures`, `CnaStudioEditor_editing` |
| Skeletal animation of glTF models: any number of joints, blending, Follow Joint, plays in the editor | Tested, by both renderers; one animation over another on a part of the body; morph targets, played and set from C++, also on a mesh that a skeleton bends | `CnaGameplayTests`, `CnaGameplayPictures`, `CnaStudioTests`, `CnaStudioEditor_assets` |
| Profiler: each frame's parts, and what each behaviour takes; the source by a double click | Tested; no times of the graphics card | `CnaGameplayTests`, `CnaStudioTests`, `CnaStudioEditor_sprites` |
| Colliders get the size of what is seen, and are drawn | Tested | `EditorSessionTests` |
| The licences of the libraries go with a finished game, in `Licenses` | Looked at | |
| Named input actions; keyboard, mouse, gamepad | Tested: a real mouse pointer under Xvfb, and a gamepad that SDL makes up, unplugged too. No real gamepad was held | `CnaGameplayTests`, `CnaGameplayDevices` |
| Meshes, imported models, textured PBR materials, directional, point and spot lights, shadows of a directional light, on OPENGLES3 and SOFTWARE | Tested by picture, in both kinds of scene. So are a model's own pictures, beside it and inside its file, and base, normal, emissive, roughness and metalness maps, surfaces of one side and of two, and fog; SOFTWARE draws no fog, and the game says so | `CnaGameplayPictures`, `CnaGameRunsWithoutStudio` |
| Sprites | Tested, by picture too | `SceneViewTests`, `CnaGameplayPictures` |
| Text in a font of the project, in the scene or on the window, written by a behaviour while the game runs; wrapped at words; letters from another font of the project where the first has none. No shaping | Tested, by picture on both renderers, and in a finished game | `TextTests`, `CnaGameplayPictures`, `CnaStudioEditor_sprites` |
| The interface of a game: panels, buttons, switches, sliders, bars, text fields, lists that scroll; by mouse, keys and gamepad; its events told to behaviours; made, moved and sized in the editor | Tested: the runtime by number and by picture on both renderers, the rest with the mouse and keyboard in `examples/Ember`. The gamepad only as numbers. No input method (Chinese, Japanese) tried | `UiTests`, `CnaGameplayPictures`, `EditorSessionTests`, `CnaStudioEditor_interface` |
| Saved games and settings; scenes that fade; music across scenes; time held or slowed; loudness by group | Tested; in the browser the settings survive loading the page anew; on Windows in Wine. Music across scenes and the loudness of groups only as numbers | `ProgressTests`, `CnaExampleEmber`, `CnaExampleEmberInABrowser`, `CnaExampleEmberInWine` |
| Finding the way, on the ground and in a picture seen from above | Tested as numbers, and by the keeper of `examples/Beacon`. One floor; no doors that open while somebody walks | `NavigationTests`, `CnaExampleBeacon` |
| `examples/Beacon`, a whole 3D game: an island, a cave and a lighthouse; talking, a goal, a lever and a door, crates to push, a raft that carries, a saved game, a pause, a key the player chooses, an end | Tested as it would be shipped: all of it is played by keys and mouse from the menu to the end, in three parts, each from the saved game of the one before; for Linux and for Windows in Wine, and the menu, looking about and walking in a browser. Made by a script, as Ember is | `CnaExampleBeacon`, `_InABrowser`, `_InWine` |
| Looking about with a held mouse, a gamepad that shakes, keys the player chooses | The mouse tested in a browser and as numbers, the keys in `examples/Beacon`. **No gamepad has been shaken** | `CnaGameplayTests`, `CnaExampleBeacon` |
| `examples/Ember`, a whole 2D game: a menu with settings, three levels, enemies, lives, a pause, a saved game, losing and an end | Tested as it would be shipped: every level is won by the keyboard, the saved game goes on, losing begins anew, the end is reached; for Linux and for Windows in Wine, and the menu and a level in a browser. Its pictures, sounds and scenes were made by a script, not by hand in the editor; the editor opens, changes and plays them | `CnaExampleEmber`, `_InABrowser`, `_InWine`, `CnaStudioEditor_interface` |
| Tilemaps, sprite animation | Tested, by picture too, in both kinds of scene. | `SceneViewTests`, `CnaGameplayPictures` |
| Audio | What a game sends to the sound card is measured: side, strength, import volume, loops, stopping, an entity that is gone. **Nobody has listened to it.** While Studio pauses a game its sounds are silent and go on: CNA Engine cannot hold them | `CnaGameplayDevices`, `CnaStudioEditor_upkeep` |
| A sky from a panorama, and the light and reflections of it; made, turned and edited in Studio | Tested by number, by picture on both renderers, and with the mouse. A panorama of 2048 x 1024 takes 0.16 s once, when it is first drawn; turning it 7 ms. 8 bits a colour, no HDR | `EnvironmentLightTests`, `CnaGameplayPictures`, `EditorAssetTests`, `CnaStudioEditor_upkeep` |
| Create a project, a behaviour, build, find the error, play, crash, stop | Tested | `CnaStudioGameWorkflow` |
| Fields in the Inspector from the build's metadata, undo, save, reopen, live edit | Tested, except that the live edit's effect is checked only inside the runtime | `CnaStudioGameWorkflow`, `PlaySessionTests` |
| Asset browser: folders, search, pictures, import, rename, move, copy, delete with undo, drop into the scene or onto a field | Tested, files dropped by another program and the import dialog too | `EditorAssetTests`, `CnaStudioEditor_assets`, `CnaStudioEditor_leaving` |
| Files changed by other programs are noticed | Tested | `EditorAssetTests` |
| Materials and import settings in the Inspector | Tested | `EditorAssetTests`, `CnaStudioEditor_assets` |
| Assets by kind, favourites, those used last, ordered by name, kind, age or size, large pictures; what uses an asset and what it uses | Tested; the orders only by use | `EditorAssetTests`, `CnaStudioEditor_upkeep` |
| A file that went away is a problem with a remedy: another file of its name takes its place, in every scene when nothing uses that one, or the scene refers to nothing | Tested | same |
| How a texture is read (wrap, filter, smaller copies) and how loud a sound is, from the import settings. 1.0 offered these and nothing obeyed them | Textures tested by picture on both renderers; loudness measured in the sound | `CnaGameplayPictures` |
| Searching the entities, locking, hiding; copying a value from one property to another | Tested | `EditorSessionTests`, `CnaStudioEditor_upkeep` |
| What the game is built for: several choices of system, renderer, configuration | Tested to the project file, with undo. Only Linux with OPENGLES3 or SOFTWARE was ever built. Copying the build's commands: not tested | same |
| Sprite animations play in the view | Tested without a window | `EditorSessionTests` |
| The scene a finished game begins with, chosen from the assets | Tested; the menu item not | `EditorAssetTests` |
| Prefabs in the editor: create, place, what differs, apply, revert | Tested | same |
| Panels moved by their tabs, closed, shown again, kept between runs | Tested. A panel cannot float in a window of its own | `CnaStudioEditor_layout` |
| Unsaved work offered after the editor was killed; a damaged scene is refused and the open one stays; recent projects | Tested | `CnaStudioEditor_recovery` |
| Unsaved code offered as well; how old a copy is and whether the file is newer; a recovered scene keeps its file | Tested; the offer of code only without a window | `StudioRecoveryTests`, `CodeWorkspaceTests` |
| The same project open in two Studios is said; a scene changed by another program is asked about before either is lost | Tested without a window | `StudioFileWriteTests`, `EditorAssetTests` |
| Files are replaced whole or not at all, also when two programs write the same one, when one is killed, and when the disk is full; scenes and projects are brought to the disk before they replace the old | Tested, with processes that write at once and are killed. A real loss of power was not tried | `StudioFileWriteTests` |
| A step of the history that fails half way takes back what it did; what cannot be taken back is said | Tested | `CommandTests` |
| A scene that cannot be written: the reason is shown, the editor stays open when it was to leave, the file keeps what it had | Tested with a directory nobody may write to; for a full disk see below | `CnaStudioEditor_leaving`, `StudioFileWriteTests` |
| A game that never comes back from a behaviour, in its first frames too: the console says it does not answer, Stop ends it within two seconds | Tested; not for a program of its own, which tells Studio nothing | `CnaStudioGameWorkflow` |
| The values of several selected entities at once: only the number that was changed is given to the others; components added and removed | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Layers: their list, selecting what is on one. They say what collides with what; they sort and hide nothing, in the game neither, as in 1.0 | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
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
| Build and Play of a project with a `CMakeLists.txt` of its own (`XnaCompatible`): the program it makes is run, or debugged. It cannot be paused or stepped as a scene. The template builds with the SDK, without a checkout of CNA | Tested, with builds | `CnaStudioGameWorkflow` |
| Making a 1.0 project a game with C++ behaviours; files in the way are renamed, not lost | Tested, with a build | `GameplayProjectTests`, `CnaStudioGameWorkflow`, `CnaStudioEditor_old` |
| A game ends when Studio is killed | The cause, an inherited connection, is tested. The killing itself was tried once by hand: 0.2 s | `PlayerTests` |
| Named layouts; panels that float over the others inside the window | Tested | `CnaStudioEditor_layout` |
| Loading the scene anew in the running game | Tested | `CnaStudioEditor_behaviour` |
| The history as a list; a click goes to that step | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Group and ungroup; the 3D view from six sides, with or without perspective | Tested | `EditorSessionTests`, `CnaStudioEditor_editing` |
| Restart of the running game | Tested | `CnaStudioEditor_behaviour` |
| Tiles: painting, erasing, filling, taking one, a sheet to choose from; another size of the map keeps every tile in its place | Tested | `EditorSessionTests`, `CnaStudioEditor_tiles` |
| Studio as a package, `build/package/cna-studio`, 128 MB with the SDK, 350 MB with those for web pages and Windows too | Tested on Debian 13 in a sandbox without this checkout: opens a project; makes, builds, plays and ships a 2D game | `CnaStudioPackageRunsAlone` |
| Game > Make Finished Game writes `dist`, which runs without Studio, and removes what the project no longer has | Tested | `CnaStudioEditor_sprites` |
| Preferences: interface size, external editor, build jobs, rescue copies, reopening the last project | Tested. The rows of a layout keep their share of the window, so a large interface may leave the picture narrow until View > Reset Layout | `CnaStudioEditor_layout`, `CnaStudioEditor_leaving` |
| Screens of high resolution: the interface, the first window and the lines in the picture are as large as the desktop's setting says, in steps of a quarter; the user's own size multiplies it | Tested on X11 at 200 %; at 150 %, and at 200 % under Wayland (Weston without a screen), looked at: sharp and of the right size. **Not tried**: a real such screen, the mouse under Wayland at 200 %, moving the window between two unlike screens | `CnaStudioEditor_editing_at_200`, `_assets_at_200`, `_layout_at_200` |
| Leaving with unsaved work, by the menu, the keys or the close button of the window, asks first | Tested; a window manager's button is imitated by its message | `CnaStudioEditor_leaving` |
| A full disk: what cannot be written leaves the file as it was, is said in the Console and is no step of the history; an undo that finds no room can be tried again | Tested with a limit on the size of files, which fails at the same place; the editor also opened a project on a disk that was full | `EditorAssetTests` |
| Text of a source file: byte-exact files, undo, UTF-8 and UTF-16 positions, tabs, search | Tested | `CodeEditingTests` |
| clangd: completion, diagnostics, go to definition, hover | Tested against clangd 19 | `CodeEditingTests` |
| Debugging with GDB 15 and 16 and LLDB 19: breakpoints that follow the text, steps, calls, variables, halting a running game, crashes, thrown exceptions | Tested with all three, also with 16 runs at once on three cores. A breakpoint changed while the game runs halts it for a moment | `DebugAdapterTests` |
| The same in the window: the Debugger panel, values under the pointer, watched expressions, breakpoints kept from run to run | Tested with GDB only. Only the thread that stopped is shown. The editor asks to come to the front when the game stops; no desktop was there to see it obeyed. A game that holds the pointer when it stops may keep it | `CnaStudioEditor_debugging`, `CodeWorkspaceTests` |
| The game without Studio, SDK and checkout | Tested on Linux x86-64 | `CnaGameRunsWithoutStudio` |
| Prefabs in the runtime | Instantiation and references tested; overrides use 1.0's own code | `SceneInstanceTests` |
| Ubuntu 22.04 with GCC 13.4: the runtime, the SDK, the players and the command line | Tested there on 2026-12-23: every test of `-LE slow`, the windowed one on a display from outside. The editor was not built there. A package made on Debian 13 needs a newer C library than Ubuntu 22.04 has: make it on the oldest system it is for | |
| Ubuntu 24.04 with GCC 13.3, HarfBuzz 8.3 and a CMake that is not its own: CNA, the editor, the SDK and the package built there, with the packages the CI job `editor` installs | Tested there on 2026-12-23: every test, also the slow ones, those in the window and those alone in bubblewrap | `ctest` in a build made there |
| Ubuntu 24.04 with the package made on Debian 13: the editor, and in its window a 2D game made, built, played and shipped, a behaviour with a compile error, clangd 18, a crash, and debugging with GDB 15 | Tested there on 2026-12-23 with GCC 13.3. CMake has to be newer than its own 3.28 | `tools/verify-studio-package-elsewhere.sh` |
| Game > Make Web Page writes `dist-web`, the game as a page (Emscripten 6.0.9, WebGL 2). MovingCube is 8.4 MB before a server compresses it | Tested in headless Chrome 155: the picture, a key that is held, the page made from Studio, from the menu too. Walker, Crates and Buggy (skeleton, shapes, physics, vehicles, particles, shadows) were looked at once: right, and Walker and Crates 60 pictures a second at 960x540 on a Radeon 780M. Sound, gamepads, touch, other browsers and telephones not tried | `CnaGameRunsInABrowser`, `CnaStudioGameWorkflow` |
| Game > Make Game for Windows writes `dist-windows`, made on Linux with MinGW-w64 14, drawn with Direct3D 9 | Tested in Wine 10 with its own Direct3D: movement, the picture, a directory with letters of several languages in its name, the menu item. Walker and Crates (skeleton, physics, particles, shadows) were looked at once: right. **On Windows 10 itself** (22H2, in VirtualBox, 2026-12-23) Ember and Beacon were played by keys to their end without a window, with their saved games, and drew right pictures with SOFTWARE. That machine's Direct3D 9 driver refuses CNA's textures ([G-15](CNA-GAPS.md)); Studio builds CNA with CNA's own later fix for that as a patch, and a 3D game of 14,900 entities was looked at there on 2026-12-27, drawn by Direct3D 9: right, at about four pictures a second in that machine. Where Direct3D 9 fails for another reason a game starts anew with OpenGL 3.3 (there: a window, but lit surfaces too bright by that machine's OpenGL driver), and where nothing draws a window says why. **Direct3D on a real graphics card is not tried**, nor sound and gamepads | `CnaGameRunsInWine`, `CnaStudioGameWorkflow`, `CnaStudioEditor_sprites` |
| Studio itself on Windows or macOS; games for macOS | **Never built** | |

## What 1.0 had and the editor has not

The 1.0 interface was removed on 2026-12-22; `archive/studio-1.0.0` keeps it. Its panels were compared with the
editor by what they contain, after a first comparison by menu commands had missed a good deal. What is left:

- "Package" of a 1.0 project as C++ sources is only in `cna-studio --export`. **Make It a C++ Game** leads to a
  finished game.
- The estimate of a texture's memory, and three settings of a texture and one of a sound that nothing ever obeyed
  (compressed format, sRGB, premultiplied alpha, streaming). The files keep them.
- Captured pictures of single panels, and the benchmark of the old interface.

Missing in both:

- A plugin's panel cannot show pictures, take drops or open context menus.

## Cost of the idle editor

Measured with MovingCube open, 1440x900, under Xvfb with Mesa's software OpenGL, on a machine that was busy
with other work: 62 and 72 % of one core and about 260 MB in two runs, where it was 689 % before. Of that the
editor's own thread takes about 5 %; the rest is Mesa drawing the interface ten times a second, which a
graphics card would do. Not measured on a graphics card.

At rest the scene's picture is not drawn again and the window ten times a second; for half a second after any
input, and during a build, up to 120 times. `CnaStudioEditor_editing` checks that it does come to rest.

## Limits of the input

The keyboard, the mouse and the gamepad are asked once a picture. A key that goes down and up again within one picture is not
seen; at 60 pictures a second nobody is so quick, at five it happens.

## Limits of the renderer

The editor's window needs OPENGLES3: CNA's SOFTWARE renderer opens no window. The editor refuses it unless a
screenshot is asked for.

Three directional lights. One point or spot light per mesh, the strongest, unless the scene asks for more: with
**Lamps per Surface** above 1, a mesh is drawn once more for each further lamp that reaches it, up to that many, with
nothing but that lamp's light, added to the picture. Surfaces that are seen through get one lamp. No separate occlusion
map, only one shared with roughness and metalness.

What is drawn: only meshes whose bounds are in the picture; four or more of the same mesh, material, shadow and lamp in
one draw; a model beyond its **Draw Distance** not at all, beyond its **Far Distance** as its **Far Model**. Shadows come
from one map, into which only that is drawn whose shadow can fall into the picture (`ShadowReach.hpp`), a model with a **Shadow Model** as that; with a **Shadow Distance** it lies round what is before the camera, and with one below nought there are
none and nothing is paid for them. A player's setting `renderScale` below one draws the scene that much smaller and
stretches it over the window, with the interface sharp on top; at nought `PictureSize.hpp` chooses how much smaller by how long
pictures take. Models and pictures are still read when
they are first needed, in the frame that needs them: a scene with many of them halts when it begins, and when something
new comes into view. Colliders without a body are asked about one by one in every step: two thousand boxes for the
walls of a town took four fifths of the step, and the same town as nine Model Colliders of boxes put together takes a
fifth of it. `gameplay/tests/SequenceTests.cpp` tests the scene in a scene, the sequence, the shared animations
and the list of components by kind; how these scenes look is tried with `../last-tram`, not by a picture test yet. The
software renderer draws about two 960x540 frames a second and is for tests. It also leaves out some
pixels on the line that two triangles share; that is in CNA 0.3.0, not here.

A point or spot light weakens by Studio's rule, (1 - distance / range)², whatever the unit. CNA's
effect would divide by the square of the plain distance, which made lamps invisible in scenes
measured in pixels; `SceneRenderer.cpp` draws each item at the scale of its light instead.

## Commands

All builds use the shared ccache and at most four jobs.

```
tools/fetch-dependencies.sh
cmake -S . -B build -G Ninja -DCNA_STUDIO_WITH_CNA=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build build --parallel 4
cd build && ctest -j 4 -LE slow            # `slow` compiles CNA several times, the first time
tools/verify-standalone-game.sh build/sdk  # the shipped game, in a sandbox
cmake --build build --target cna-game-sdk && cmake --build build --target cna-studio-package
tools/verify-studio-package.sh build       # the packaged Studio, in a sandbox
cmake --build build --target cna-game-sdk-web   # for web pages; the first time as long as CNA takes
tools/verify-web-game.sh build/sdk-web     # a game in headless Chrome; CTest runs it after the next configure
cmake --build build --target cna-game-sdk-windows   # the same for Windows, with MinGW-w64
tools/verify-windows-game.sh build/sdk-windows      # a game in Wine; -DCNA_STUDIO_WINEPREFIX=... spares a prefix of 1.4 GB
~/deps/ubuntu-24.04-enter.sh $PWD/tools/verify-studio-package-elsewhere.sh $PWD   # the package on another distribution; the first word enters it
```

Last results, 2026-12-23, Debian 13, GCC 14.2, Mesa llvmpipe under Xvfb, with web pages, games for Windows, characters, shapes of models and vehicles:

| | |
|---|---|
| CNA enabled, all of it, the slow ones too | 62 of 63 in the last whole run, four at a time, 10 minutes. `CnaExampleBeaconInABrowser` failed, as it pressed a key for less time than a picture took. It holds the key longer now and has passed every time since, also beside other tests |
| Without CNA: Debug with AddressSanitizer, Debug with UndefinedBehaviorSanitizer, Clang 19 Release, GCC 14.2 Release with `CNA_STUDIO_REQUIRE_PINNED` | 18 of 18 each, nothing reported, no warnings, 13 to 49 s |

There are fewer cases than the 116 of before because those of the old interface went with it.

Tests that open windows do so on an Xvfb which CTest starts and stops. `CNA_STUDIO_TEST_DISPLAY` names
another display; a build directory configured before 2026-12-22 may still name `:0`, your desktop.

`slow` builds and runs every template, the export, and `CnaStudioCoreWorkflow`, each with a CNA of its own. Those stay
from run to run, and only the game and the configuration start from nothing: a run writes 71 MB, where building CNA
six times anew wrote gigabytes. Do not delete the trees in `build/tests` to be sure. The first run of
`CnaStudioCoreWorkflow` took 18 minutes with a cold cache.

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

What a beta waits for: the CI run on real machines, and a game drawn by a real graphics card on Windows.

For towns and games of that size, see [`ADR-004-LARGE-WORLDS.md`](ADR-004-LARGE-WORLDS.md): what is there (large scenes,
a scene in a scene, sequences, shared animations, several lamps a surface) and what is not (reading models on another
thread, an editor for roads and terrain, ragdolls, post-processing). `../last-tram` is the game that asks for it.

1. A game on a Windows machine with a graphics card. Windows in VirtualBox has played both examples, but without its driver.
2. CI runs on GitHub since 2026-12-25; how it ends there is not yet written down here. By hand its steps pass on Ubuntu 24.04: the job `linux` (GCC 13.3 Debug,
   Clang 18 Release, warnings as errors) and `editor` (as a Release); those of `sanitizers` on Debian 13. What GitHub's
   own machines differ in is unknown.
3. The editor on a real screen of high resolution, and used by hand under Wayland; tests have no mouse there.
