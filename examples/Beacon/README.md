# Beacon

The light on the island has gone out. A small adventure in 3D: find the three power cells, bring them up the lighthouse,
and see the ships find their way home.

* An island in the evening, a cave, the inside of a lighthouse, a menu and an ending at night
* An animated explorer (a `Character`) that walks, jumps, climbs stairs, pushes crates and rides a raft; a camera that
  follows, looks about with the mouse and stays before walls
* A keeper to talk to, who wants something before giving something, and who finds the
  way to the lighthouse alone; a goal that says what comes next
* A lever, a door, a moving raft, crates to be pushed, a portal between the scenes that knows where one arrives
* Sun, shadows, fog, a panorama as sky, point lights and lamps that flicker, materials, water that mirrors
* Sounds, music, the sea all around; a pause with settings and a key for the jump that the player chooses
* The story is saved at every door, and `Continue` goes on there

`W A S D` or the left stick to walk, the mouse, the arrow keys or the right stick to look, `Space` or `A` to jump, `E` or
`X` to use what is near, `Escape`, `P` or `Start` to pause.

Open `Beacon.cnaproject` in CNA Studio and press Play, or build it by itself:

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<CnaGameplay SDK>
cmake --build build
./build/Beacon
```

## Where things are

`Source/Explorer.cpp` is the player, `OrbitCamera.cpp` the view. `Usable` marks what can be used and says how that is
called; the behaviour beside it does it: `Things.cpp` has cells, doors, levers, rafts and portals, `People.cpp` the keeper
and the machine of the lamp. `Story.hpp` reads out of the saved game what comes next, and `Hud.cpp` shows it.

The pictures, sounds, models and scenes were made by `Tools/make-content.py`; the scenes are ordinary ones, to be changed
in the editor. `Tools/play-through.py` finds out whether the game can be won, by winning it, and writes the keys to
`Tools/Won`; `tools/verify-example.sh` of this repository plays them again.

Everything here is under the repository's licence, but for the font IBM Plex Sans (SIL Open Font Licence, beside it).
