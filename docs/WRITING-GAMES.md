# Writing a game

A project from the **3D Game** or **2D Game** template uses the gameplay runtime, CnaGameplay. You
write behaviours; the runtime opens the window, runs the loop, loads scenes, and feeds input.

A project of Studio 1.0 has scenes but no behaviours. Play shows it without building anything. **Game >
Make It a C++ Game** gives it the files it needs to have behaviours; its scenes and assets stay as they are,
and a `CMakeLists.txt` or `Source/Main.cpp` in the way is kept with `.studio-1.0` after its name.

## A behaviour

Studio writes this pair of files for you. They are yours: Studio never writes to them again.

```cpp
// Source/Mover.hpp
#pragma once
#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

class Mover final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Mover>& type);
    float speed = 3.0f;
protected:
    void onUpdate(float elapsed) override;
};
```

```cpp
// Source/Mover.cpp
#include "Mover.hpp"
#include "CNA/Gameplay/Input.hpp"
using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Mover, "MyGame.Mover")   // The id scenes store. Keep it when you rename the class.

void Mover::describe(ComponentType<Mover>& type)
{
    type.field("speed", &Mover::speed).range(0.0f, 20.0f).tooltip("Units per second");
}

void Mover::onUpdate(float elapsed)
{
    const Vector3 direction{input().axis("MoveX"), 0.0f, -input().axis("MoveY")};
    transform().translate(direction * (speed * elapsed));
}
```

In a 2D scene, which counts in pixels with +Y down, Studio writes the same class with `MoveY` on the Y axis
and a speed of 200 pixels per second.

`describe` is the only declaration of a field. The Inspector, the scene loader and property edits in a
running game all come from it. The default is the member's initial value.

- **Changing a value** needs no build: it is in the scene.
- **Changing code** needs a build, and Play makes one. The build ends by writing `components.json`,
  from which Studio learns the fields. Studio never loads your code into its own process.
- **A component whose code is gone** keeps its data in the scene and is shown as unknown. That is not
  the same as a component with default values.

`Component.hpp` specifies the order of the callbacks, and what happens when an entity is created or
destroyed inside one. In short: a creation takes effect at once and is updated from the next phase; a
destroyed entity stops at once and is freed at the end of the phase. An exception is reported and
switches off that behaviour only.

## Input

`input().axis("MoveX")`, `MoveY`, and the actions `Jump` and `Fire` exist without any setup (WASD,
arrows, gamepad). `Settings/Input.json` replaces them; see `Input.hpp` for the names.

To look about with the mouse, let the game hold it. The pointer is hidden then and meets no edge of the screen, and the
interface leaves it alone; let it go for a menu. Studio's pause and a new scene let it go as well. A browser hides the
pointer only after a click into the page, and gives it back at Escape.

```cpp
input().holdPointer(world().timeScale() > 0.0f);
heading -= input().pointerDelta().x * 0.0025f;
input().rumble(0.8f, 0.3f, 0.2f);  // The heavy and the light motor of the gamepad, and for how many seconds.
```

`world().rebind("Jump", {"K", "PadA"})` gives an action other keys, at once and in every scene after; `"MoveX+"` and
`"MoveX-"` are the two sides of an axis. It is kept with the settings: `world().settings().save()`. `input().pressedKey()`
is the key that went down in this frame, for a menu that asks for one, and `input().keysOf("Jump")` what to write there.
`Hud.cpp` of `examples/Beacon` does all of this.

`input().byGamepad()` says whether the gamepad was used last, so that a game can name the button there and the key
otherwise. The triggers of a gamepad are axes and buttons at once; an axis of `Settings/Input.json` whose `axes` are
`["PadRightTrigger", "-PadLeftTrigger"]` is the gas and the brake.

## Bodies

A `RigidBody` is moved by the physics after each `onFixedUpdate`, and its transform is written then. A behaviour steers
it by its velocity, or pushes it:

```cpp
#include "CNA/Gameplay/Collision.hpp"
#include "CNA/Gameplay/Components.hpp"

void Walker::onUpdate(float)
{
    RigidBody& body = *entity().get<RigidBody>();
    body.velocity.x = input().axis("MoveX") * speed;
    if (input().wasPressed("Jump") && body.onGround()) { body.addImpulse(transform().up() * jump * body.mass); }
}

void Walker::onCollisionEnter(const Collision& hit)
{
    if (hit.trigger && hit.other.name() == "Goal") { world().loadScene("Scenes/Won.cnascene"); }
}
```

`Collision` also says where the two touched and which way the other pushes. `raycast(world(), from, direction, 100.0f,
&entity())` finds the first collider on a line. `examples/Crates` throws balls at a pile of crates.

A figure on two legs is easier with a `Character` than with a `RigidBody`:

```cpp
void Hero::onUpdate(float)
{
    Character& body = *entity().get<Character>();
    body.walk = Vector3{input().axis("MoveX"), 0, -input().axis("MoveY")} * speed;
    if (input().wasPressed("Jump") && body.onGround()) { body.jump(5.0f); }
}
```

It falls, climbs stairs, slides along walls and rides on what moves; `velocity()` tells how fast it really went.
Set the transform only to put it somewhere else.

`raycast` and `overlapSphere(world(), center, radius)`, which finds all that is near, take a `QueryFilter` too:
only some layers, only what a certain layer collides with, or triggers as well.

A collider without a body stays where its transform is. When a behaviour moves it, it carries and pushes bodies; that
is how a lift is made. Move it in `onFixedUpdate`; `addForce` belongs there too. Two colliders without bodies stop nothing, but both are told.

A `Joint` is steered by its fields: `motorSpeed` opens a door, `position()` tells how far it is, and
`other = EntityRef{hook}` ties a rope. `isBroken()` says that it tore. `world().setLayersCollide("Ghosts", "Walls",
false)` changes for this scene what the project says about layers.

A `Vehicle` is driven the same way:

```cpp
void Driver::onUpdate(float)
{
    Vehicle& car = *entity().get<Vehicle>();
    car.throttle = input().axis("MoveY");   // -1 to 1; it brakes before it goes the other way
    car.steering = input().axis("MoveX");
    car.handBrake = input().isDown("Jump") ? 1.0f : 0.0f;
}
```

`speed()`, `engine()` and `gear()` tell what its sound should be, and `sliding()` of a `Wheel` when its tyre leaves smoke
at `groundPoint()`. The game moves the entities of the wheels itself.

A body with `smooth` set is also moved between two fixed steps: `onUpdate` then sees where it is by now.

A `ParticleEmitter` can be made in code as well, and `emit(20)` lets twenty more begin at once; the dust in
`examples/Crates` is one.

## Finding the way

`Navigation.hpp` finds the way round what stands about. `NavigationMap` looks once at a part of the scene and notes, square
by square, where somebody of that size can stand; `PathWalk` goes along what it found. In a scene seen from above, whose Y
points down, the map lies in the picture, and tiles and walls are what is in the way.

```cpp
#include "CNA/Gameplay/Navigation.hpp"

void Guard::onUpdate(float)
{
    if (!walk_.isWalking())  // `PathWalk walk_;` in the class
    {
        const NavigationMap map{world(), {0, 2, 0}, {40, 8, 40}, 0.5f};  // Middle, size, and the side of a square.
        walk_.begin(map.path(transform().worldPosition(), world().find("Post")->transform().worldPosition()));
    }
    entity().get<Character>()->walk = walk_.direction(entity()) * 2.0f;
}
```

A map costs a ray and two questions to the scene for every square: keep it, and make it anew when a door has opened.
Bodies and characters are not on it, as they move. It knows one floor, the highest under each square. The keeper of
`examples/Beacon` walks this way.

## Models that move

    ModelAnimation* animation = entity().get<ModelAnimation>();
    animation->clip = moving ? "Walk" : "Idle";       // goes over within `blend` seconds
    if (input().wasPressed("Fire")) { animation->play("Wave", false); }   // once, from its beginning
    if (animation->isDone()) { animation->play("Idle"); }

    animation->playOver("ArmRight", "Wave");   // on this joint and all below, while the rest walks on

A graph of states is not needed for this: say in every frame which `clip` it is, and it goes over by itself.

A mesh may also have shapes (glTF morph targets, shape keys in Blender): a face that smiles, eyes that shut. An
animation plays them like everything else. `animation->setShape("Smile", 0.7f)` sets one from the game, whatever
the animation says about it, and `releaseShape("Smile")` gives it back. The vertices are moved by the processor,
and only when a weight changed.

`animation->joint("HandLeft")` tells where a joint is in the scene.

Many figures on one skeleton need the walk only once: give their Model Animation another model in **Animations From**
(`movesFrom`), and they play its animations in place of their own. Joints of the same names turn alike; only the
topmost joint that moves from its place there, the hips, moves here, by as much as this figure is larger or smaller.

## Things that happen one after another

A **Sequence** runs lines from the top; one that takes time holds the others back:

    camera GateCamera
    move Gate to GateOpen in 2
    say "Guard" "It is open." 2.5 GuardVoice
    wait for inside
    scene Scenes/Yard.cnascene 0.5

`CNA/Gameplay/Sequence.hpp` lists them all: wait, signal, enable, disable, move, turn, camera, play, sound, silence,
text, say, fade, scene, set, if, unless, label, goto, speed, save, stop. `say` writes into the Text of the entity named
`Subtitle`. `wait for NAME` waits for `Sequence::signal(world(), "NAME")`, or for a **Trigger**: a component beside a
trigger collider that says a signal when something comes in. A game adds lines of its own:

    Sequence::addCommand(world(), "near", [this](Sequence&, const std::vector<std::string>& words, bool first, float elapsed) {
        return isNear(words[0], words[1]);   // called every frame until it says true
    });

`sequence.run("label")` begins at a label: so a mission goes on from where it was saved. What is wrong with a script
is said in the log when the scene begins.

## One scene in another

A **Scene Include** makes another scene of the project part of this one: its entities are created below the entity
that has it, with ids that are the same every time. A town is made once and included by every mission; what a mission
adds lies in the mission's own scene. The sky, the fog and the lamps per surface are those of the scene that includes.

## Text and what lies on the window

A **Text** shows words in a TrueType or OpenType font of the project. **On Screen** beside it, or on an entity
around it, puts it on the window instead of in the scene; sprites too. The window counts as 720 units high whatever
its size, and the position is counted from the anchor. A behaviour writes the score:

```cpp
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

if (Entity* score = world().find("Score")) { score->get<Text>()->text = "Score " + std::to_string(points); }
```

`width` wraps the lines at words. A letter the font lacks is taken from another font of the project that has it. There
is no shaping: scripts such as Arabic or Devanagari come out wrong.

## Buttons, menus, and what else is used by hand

Everything of the kind has a **Ui Element**: its size and which corner, edge or middle it keeps to. **Ui Button**,
**Ui Toggle**, **Ui Slider** and **Ui Text Input** can be used, **Ui Progress** and **Ui Image** are only seen, and a
**Ui Layout** arranges what is inside it in a column, a row or a grid, which may scroll. The mouse, the keyboard
(arrows, Tab, Enter, Escape is the game's) and a gamepad work without a line of code. What happened is told to the
element and to everything above it, so that one behaviour at the top serves a whole menu:

```cpp
#include "CNA/Gameplay/Ui.hpp"

void Menu::onUi(const UiEvent& event)
{
    if (event.kind == UiEvent::Kind::Changed && event.element.name() == "Music")
    {
        world().settings().set("volume.Music", static_cast<double>(event.element.get<UiSlider>()->value));
    }
    if (event.kind == UiEvent::Kind::Clicked && event.element.name() == "New Game") { world().loadScene("Scenes/Level1.cnascene", 0.4f); }
}
```

A button that only opens a scene needs none of it: its field `opens` names the scene. `world().ui().focus(entity)`
says where the keys begin; the field `focused` of an element does the same when it appears. Keys and clicks that the
interface used do not reach `input()` until they are let go. Disable an entity to hide a panel with all it holds.

## From scene to scene

`world().loadScene(path, 0.4f)` goes dark, changes, and becomes light again in so many seconds. A key held meanwhile
is still held afterwards, and not pressed anew. Music goes on when the next scene has a looping sound of the same
file that plays from the start.

What has to outlive a scene, and the program, has two places:

```cpp
world().progress().set("lives", 3);                       // this game: kept from scene to scene
world().progress().save();                                // and on the disk, when you say so
if (world().progress().isSaved()) { world().progress().load(); }
world().settings().set("volume.Sounds", 0.5);             // this player: read when the game starts
```

`save` returns what went wrong, or nothing. Several saved games are kept under names: `save("second")`. They lie in the
user's own directory (`~/.local/share/<game>`, `%APPDATA%\<game>`, the browser's storage); `--save-directory=DIR` names
another, for tests. The settings `volume` and `volume.<group>` are obeyed by themselves: an Audio Source has a **Group**,
`Sounds` unless you say otherwise.

The setting `fullscreen` makes the game fill the screen, at the size the desktop has; F11 and Alt+Enter change it and
save it. A menu sets it with `world().settings().set("fullscreen", true)`.

`world().setTimeScale(0.0f)` holds the game: bodies, animations, particles, and the `elapsed` that behaviours get. The
interface goes on; `world().realElapsed()` is the time for what should move all the same.

`examples/Ember` is a whole game made of this: a menu with settings, three levels, a pause, a saved game, an end.
`examples/Beacon` is one in 3D: an island, a cave and a lighthouse, somebody to talk to, a goal, and doors that lead from
one scene to a place in another.

## CNA itself

Include `CNA/Gameplay/CnaAccess.hpp` to reach the `Game`, the `GraphicsDevice` and a draw pass of
your own. That header says when you may draw, on which thread, who frees what, and which device
states are put back for you. An executable with its own `main` can link `CnaGameplay::Gameplay` and
call `runGame`, or use only CNA; a project of the **XNA-style** template has no scene runtime at all.

## Building without Studio

```
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<CnaGameplay SDK>
cmake --build build
./build/MyGame
cmake --install build --prefix dist --strip
```

In the `CMakeLists.txt` of the game, `cna_gameplay_add_game(MyGame TITLE "My Game" EXCLUDE Scenes/Dev)` says what its
window is called and which directories stay at home. A picture `Icon.png` beside the project file, 256 by 256 pixels, is
the icon of the window, of the program for Windows and of the page for the browser.

`dist` runs on its own. `./MyGame --help` lists the options for automated tests: `--headless`,
`--lockstep`, `--frames`, `--input-script`, `--dump-world`, `--screenshot`, `--save-directory`.

Where the graphics driver fails before the first picture, a game that was installed starts anew with the other renderer
it has that opens a window: a game for Windows is drawn by Direct3D 9 and, where that fails, by OpenGL 3.3. Where there
is no other, or that one fails too, a window says why there is no game. Only a run that writes a picture to a file
(`--frames` with `--screenshot`) goes on with the renderer `SOFTWARE`, which needs no driver and opens no window.
What was done is said on the standard error output. `--graphics=NAME` chooses a renderer and then takes no other.

### For the browser

The same project, with Emscripten's toolchain and the SDK for the web. That one is made beside the other with
`cmake --build build --target cna-game-sdk-web`, in Studio's own checkout.

```
cmake -S . -B build/web -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=<emsdk>/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake \
      -DCMAKE_FIND_ROOT_PATH=<web SDK> -DCMAKE_PREFIX_PATH=<web SDK>
cmake --build build/web
cmake --install build/web --prefix dist-web
python3 -m http.server -d dist-web
```

`dist-web` holds `index.html` and what it loads. A browser does not open it from the disk; it has to come from a
server. The assets are in one file that is loaded before the game begins. What `progress()` and `settings()` save stays
in the browser; other files the game writes are gone when the page is closed. Options go into the address: `?arg=--frames&arg=600`.

### For Windows, on Linux

With MinGW-w64 and the SDK for Windows, which `cmake --build build --target cna-game-sdk-windows` makes in
Studio's own checkout. The toolchain file is in that SDK.

```
cmake -S . -B build/windows -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=<Windows SDK>/lib/cmake/CnaGameplay/windows.cmake -DCMAKE_PREFIX_PATH=<Windows SDK>
cmake --build build/windows
cmake --install build/windows --prefix dist-windows --strip
```

`dist-windows` runs as it is. The game draws with Direct3D 9. It has no console; what it says goes to a file with
`MyGame.exe > log.txt 2>&1`.
