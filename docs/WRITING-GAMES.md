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

## Text and what lies on the window

A **Text** shows words in a TrueType or OpenType font of the project. **On Screen** beside it, or on an entity
around it, puts it on the window instead of in the scene; sprites too. The window counts as 720 units high whatever
its size, and the position is counted from the anchor. A behaviour writes the score:

```cpp
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

if (Entity* score = world().find("Score")) { score->get<Text>()->text = "Score " + std::to_string(points); }
```

There is no wrapping of long lines, and no shaping: scripts such as Arabic or Devanagari come out wrong.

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

`dist` runs on its own. `./MyGame --help` lists the options for automated tests: `--headless`,
`--lockstep`, `--frames`, `--input-script`, `--dump-world`, `--screenshot`.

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
server. The assets are in one file that is loaded before the game begins. What the game writes to files is gone
when the page is closed. Options go into the address: `?arg=--frames&arg=600`.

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
