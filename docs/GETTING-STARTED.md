# Getting started

From a clone to a cube that walks, and to a game that runs without Studio.

## 1. Build Studio

You need Linux, CMake 3.30 or newer (Ubuntu 24.04 has an older one), Ninja and a C++23 compiler (GCC 13 or Clang 16).
On Debian 13 and Ubuntu 24.04 these packages have the rest:

```bash
apt install g++ git ninja-build pkg-config zlib1g-dev libzstd-dev libfreetype-dev libharfbuzz-dev \
    libgl1-mesa-dev libegl1-mesa-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev \
    libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libasound2-dev libpulse-dev
```

`clangd` completes and checks code in the editor, and `gdb` debugs the game; both can come later.

```bash
tools/fetch-dependencies.sh
cmake -S . -B build -G Ninja -DCNA_STUDIO_WITH_CNA=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --parallel 4
cmake --build build --target cna-game-sdk
build/cna-studio-editor
```

`cna-game-sdk` is CNA and the gameplay runtime, built once. Games are compiled against it, so a game's first
build takes seconds and not the time CNA takes.

## 2. Make a project

On the first page, or with File > New Project, choose **3D Game** and a folder.

```
MovingCube/
├── MovingCube.cnaproject   what Studio opens
├── CMakeLists.txt          yours; an ordinary CMake project
├── Source/                 your C++
├── Assets/                 pictures, models, sounds, materials, prefabs
└── Scenes/Main.cnascene
```

The scene has a floor, a light and a camera. Add a cube with **+** above the entities.

## 3. Give the cube a behaviour

1. Select the cube. In the Inspector: **Add Component > New C++ Behaviour**, name it `Mover`.
2. Studio writes `Source/Mover.hpp` and `Source/Mover.cpp` and opens them in the Code mode. The class it writes
   already moves the entity with the arrow keys; change what you like.
3. Press **Build** (Ctrl+B). An error is listed under Problems; a click goes to its line.
4. The field `speed` is now in the Inspector. Type another number.

## 4. Play

Press **Play** (F5). The game runs in the Game mode, in a process of its own. Click into it and use the arrow
keys. Pause, Step and Stop are beside Play. A field changed while the game runs is changed in the game at once;
Stop throws away what the game did to the scene.

## 5. Ship it

**Game > Make Finished Game** writes `dist/`. It needs neither Studio nor CNA's sources. The same from a terminal:

```bash
cmake -S MovingCube -B MovingCube/build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/cna-studio/build/sdk
cmake --build MovingCube/build
```

## Without a window

```bash
build/cna-studio --list-templates
build/cna-studio --new-project=/tmp/MyGame --template=game-3d --project-name="My Game"
build/cna-studio --project="/tmp/MyGame/My Game.cnaproject" --check
```

Next: [the user guide](USER-GUIDE.md) and [writing games](WRITING-GAMES.md).
