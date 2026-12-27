# CNA Studio

A visual development environment for 2D and 3D games in C++23, on [CNA](https://github.com/libcna/cna), the
C++ reimplementation of the XNA 4.0 framework.

You build a scene, give its entities behaviours written in C++, tune their fields in the Inspector, press
Play, and ship a game that runs without Studio.

> **State.** 2.0 Alpha, on Linux. [`docs/STATUS.md`](docs/STATUS.md) says what works, what each claim is
> tested by, and what was never tried. Games also become web pages and programs for Windows; Studio itself was
> built on nothing but Linux.
> Studio 1.0, finished in September 2026, was a companion to an external editor. Why this repository goes
> further is in [ADR-003](docs/ADR-003-GAME-ENVIRONMENT.md). The 1.0 interface is gone; its projects open, play and
> build here, and its last sources are on the branch `archive/studio-1.0.0`.

![The editor with a 3D scene](docs/images/editor-3d.png)

Two whole games come with it, each from a menu to an end, with their source, scenes and saved games:
[`examples/Ember`](examples/Ember/README.md), a 2D platformer, and [`examples/Beacon`](examples/Beacon/README.md), a small
adventure in 3D. The tests play both to the end, as programs for Linux and for Windows, and open both in a browser.

![Ember and Beacon](docs/images/example-games.png)

## What is where

| | |
|---|---|
| [Getting started](docs/GETTING-STARTED.md) | From a clone to a cube that walks |
| [User guide](docs/USER-GUIDE.md) | The editor, part by part, and its keys |
| [Writing games](docs/WRITING-GAMES.md) | Behaviours, input, the runtime, direct use of CNA |
| [Status](docs/STATUS.md) | What works, how it was tested, what comes next |
| [Architecture](docs/ARCHITECTURE.md), [Formats](docs/FORMATS.md), [Coordinates](docs/COORDINATES.md) | How it is built |
| [Dependencies](docs/DEPENDENCIES.md), [Third-party notices](THIRD_PARTY_NOTICES.md) | What it is built from |
| `plan.md`, `HANDOFF.md`, `NEXT.md`, `ANALYSIS.md`, `plans/`, `web/1.0/` | History and presentation of 1.0 |

## The rule that shapes it

> **CNA Studio produces CNA games, not CNA Studio games.**

A project is a folder with a `CMakeLists.txt`, C++ sources, assets and scenes. It builds with CMake alone and
runs with Studio uninstalled. Studio never writes to a source file after making it. The game runs in a process
of its own, so its crash is not Studio's.

| Project kind | What it is |
|---|---|
| `CnaGameplay` | Scenes with C++ behaviours, on the runtime `CnaGameplay` |
| `CnaNative` | A project of 1.0: scenes without behaviours. Plays without a build, and can be made a C++ game |
| `XnaCompatible` | A program with its own `Initialize`, `LoadContent`, `Update`, `Draw`. Studio keeps its assets, builds and runs it |

## Build

The editor needs CNA and CNAUI at pinned revisions; the script puts them in `.deps/`, from sibling checkouts
when there are any. It also needs CMake 3.30, Ninja, a C++23 compiler, and the packages SDL needs for windows.

```bash
tools/fetch-dependencies.sh
cmake -S . -B build -G Ninja -DCNA_STUDIO_WITH_CNA=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --parallel 3
cmake --build build --target cna-game-sdk     # what games are built against
build/cna-studio-editor
```

Without `CNA_STUDIO_WITH_CNA` nothing is needed but a compiler and the physics library, which the script gets. That builds the documents, the editor's logic and
their tests, and the command-line tool, but nothing that draws:

```bash
tools/fetch-dependencies.sh jolt
cmake -S . -B build && cmake --build build --parallel 3 && ctest --test-dir build
```

| Program | |
|---|---|
| `cna-studio-editor` | The editor |
| `cna-studio` | Lists templates, makes, checks and exports projects from the command line |
| `cna-scene-player` | Shows the scenes of a project that has no program of its own |
| `cna-player` | The player's side of the protocol without drawing, for tests |

| Option | Default | |
|---|---|---|
| `CNA_STUDIO_WITH_CNA` | `OFF` | Build what draws: the editor, the runtime, the players |
| `CNA_STUDIO_BUILD_EDITOR` | `ON` | Of that, the editor |
| `CNA_STUDIO_BUILD_TESTS` | `ON` | |
| `CNA_STUDIO_WARNINGS_AS_ERRORS` | `OFF` | |

Commands for the tests, the package and the sandboxed check of a shipped game are in
[STATUS](docs/STATUS.md#commands).

## Contributing

- C++23, clean with `-Wall -Wextra -Wpedantic`; `// SPDX-License-Identifier: MS-PL` on top of every file.
- Every change of a document is a `StudioCommand`, so that it can be undone.
- Only the modules named in `tests/ArchitectureGuardTests.cpp` include CNA's headers.
- New behaviour comes with a test. A test that opens a window does so on a virtual screen.

## Licence

Microsoft Public License (Ms-PL), as CNA. See [`LICENSE`](LICENSE).
