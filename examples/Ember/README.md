# Ember

A platformer: an ember lights its way out of a mine. A menu with settings, three levels, beetles and bats, lanterns
that remember where you were, a pause, a saved game and an end.

Arrows or A and D walk, Space jumps, higher when held; Escape pauses. A gamepad works too.

Open `Ember.cnaproject` in CNA Studio and press Play, or build it as any project:

```
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<CnaGameplay SDK> && cmake --build build && ./build/Ember
```

| Where | What it shows |
|---|---|
| `Source/Hero.cpp` | A `Character` with a jump that forgives a late or an early key |
| `Source/Hud.cpp`, `Source/Menu.cpp` | One behaviour that serves a whole interface, a pause, settings |
| `Source/Gate.cpp` | The next scene, through the dark, and the saved game |
| `Source/Follow.cpp` | A camera that keeps to its level |
| `Source/Crawler.cpp`, `Source/Bat.cpp` | Enemies that feel their way with `raycast`, or see how near one is |

`Tools/make-content.py` made the pictures, sounds and first scenes; all of them belong to this repository, under its
licence. The font is IBM Plex Sans, under the licence beside it. `Tools/play-through.py` finds out whether the levels
can be won, by winning them.
