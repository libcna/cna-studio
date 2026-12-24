# The editor

[Getting started](GETTING-STARTED.md) makes a first game. This is what is where. How well each thing was tested
is in [STATUS](STATUS.md).

## The window

The scene's entities on the left, the picture in the middle, the Inspector on the right, and Assets, Console,
Build, Problems and History below. A panel goes where its tab is dragged; View shows hidden ones, keeps
arrangements under a name, and resets them. The buttons **2D, 3D, Game, Code** choose what is in the middle.
Everything is as large as the desktop's settings ask for; **Edit > Preferences** makes it larger or smaller than that.

## The scene

**+** adds an entity, on top or under the selected one. In the list, drag an entity onto another to put it
inside; F2 renames; the field above searches. From the context menu, or the Edit menu:

- **Show or Hide** (Ctrl+H): a hidden entity is not drawn and not updated, in the game neither.
- **Lock or Unlock** (Ctrl+L): a locked entity cannot be picked in the picture, moved or deleted.
- **Group**, **Duplicate**, and **Create Prefab**.

In the picture, a click selects, a drag over nothing selects a frame, the right mouse button turns the camera
and with W A S D flies. **F** goes to what is selected. The tools are Select, Move, Rotate, Scale and Tiles
(Q W E R T); Snap moves in steps. View has the picture's kinds (edges, normals, one part of the material), six
sides, the grid, and **Play Animations**.

A scene of a 3D game has +Y up. One of a 2D game counts in pixels, +Y down.

**Text.** "Text" stands in the scene; "Text on Screen" stays in its place on the window, as a score does. The first
one puts a font and its licence into the project's `Assets/Fonts`; any `.ttf` or `.otf` among the assets can be
chosen instead. The Inspector takes several lines, and has them once you leave the field. With **Width** long lines are
wrapped. What is on the window is moved by the mouse like everything else, and keeps to its anchor.

**Interface.** **Create > Interface** has panels, menus, buttons, labels, pictures, switches, sliders, bars and text
fields. What is created while a panel or menu is selected goes inside it, and a menu arranges what it holds. Drag an
element to move it, or its edge to make it larger. A button's **Opens** names the scene it leads to; everything else is
told to a behaviour, as [Writing games](WRITING-GAMES.md) shows. In the running game mouse, keys and gamepad all work.

**Tiles.** Select an entity with a Tilemap and the Tiles tool, and choose a tile in the Inspector. The mouse
paints; with Shift it fills a rectangle, with Ctrl erases, with Alt takes the tile under it.

## The Inspector

It shows what is selected: an entity's components, several entities' common ones, an asset, or the scene's light
and fog. A changed value has an arrow that takes it back. The context menu of a property's name copies its value
and pastes it into the same kind of property elsewhere. A number changes by dragging the arrows beside it.

**Audio Source** and sound files have **Listen**.

An asset's page also tells what the file holds, **what uses it** and **what it uses**; a click goes there.

## Assets

Files put into the project's `Assets` appear by themselves; Import and dropping copy them there. Drag an asset
into the picture to place it, or onto a field. The list can show one folder, or from the whole project one kind,
your favourites, or what you used last, ordered by name, kind, age or size. **Large** makes the pictures big.

A glTF model brings its `.bin` and its pictures along, into a folder with its name. What it names outside its own folder,
such as `../textures/wall.png`, is not brought, and the log says so. Pictures that lie inside a `.glb` or `.gltf` need
nothing. To give a model another look, give its parts materials of the project. A surface is seen from its front; one
that its model calls double-sided, or whose material has **Double Sided**, from behind as well.

The context menu renames, duplicates, deletes, makes a favourite, shows the file in the file manager, reads it
again, and for a scene makes it the one the game begins with.

**Make a Sky of It** in a picture's menu surrounds the scene with it. The picture is a panorama: twice as wide as
high, with what is in front (-Z) in its middle. The scene is then lit by it, and smooth and metallic things reflect
it. How bright it is, which way it is turned, and whether it is seen, belongs to the scene: click where nothing is,
and the Inspector shows **Scene Environment**. A 2D view and a camera without perspective show no sky.

Every asset has an identity in a `.cnaasset` file beside it, and scenes refer to that. Rename and move in Studio, or
move both files. When a file was moved without the other, **Problems** says who misses it; the context menu there,
or the page of the asset, offers files of the same name.

## Code

The project's files, with completion, errors as you type and go to definition by `clangd` where it is installed.
Ctrl+Shift+F searches the project. Ctrl+Shift+E opens the project or the file in your own editor, set in Edit >
Preferences. Changes made there are noticed.

## Falling, pushing, touching

**Add Component > Physics > Rigid Body** makes a thing fall and be pushed. It needs a shape: Studio adds a box or
a sphere of the size of what is seen. A collider without a Rigid Body is a wall or a floor. New floors have one; to an
older floor add a **Box Collider**. The shape of what is selected is drawn green, that of a trigger blue; **View > All
Colliders** shows every one.

A tilemap gets a **Tilemap Collider**: every tile stops things, or those whose numbers are in its list.

A model gets a **Model Collider**: its own triangles, for ground and buildings, or with **Convex** a hull round it. What
has a Rigid Body always gets the hull.

**Character** is for a figure that walks: up stairs as high as its Step Height and slopes as steep as its Steepest,
along walls, on lifts, and pushing what is light enough. It has a collider, a capsule as a rule, and no Rigid Body.
A behaviour says where it goes. `examples/Walker` has stairs and a ramp for it.

**Joint** holds an entity to another: a door on its **Hinge**, the links of a chain (**Ball**), a rope or a spring
(**Distance**), a lift (**Slider**). It is drawn yellow where the entity is selected. A Hinge and a Slider can have
limits and a motor, and every joint can break.

**Vehicle** makes a Rigid Body drive. It drives towards -Z, away from you in a new scene, and in a 2D scene to the right. Give it
an entity for each wheel, put where the wheel is when the vehicle stands, with a **Wheel**; its circle and its travel
are drawn yellow. Studio takes the size from what is seen and lets the front ones steer. A low **Center Of Mass** keeps
it from tipping over, and the friction of the ground counts as much as the **Grip**. A behaviour is its driver;
`examples/Buggy` has one.

What collides with what is chosen by layer in Entity > Layers. A body that jerks on a fast screen becomes even with
**Smooth**.

**Trigger** makes a collider only report what touches it: a coin, a goal. Friction and bounciness belong to the
collider, mass and drag to the body. **Freeze Rotation** keeps a walking figure upright. How strong gravity is belongs
to the scene: click where nothing is. In a 2D scene everything stays in the plane of the picture, and a hundred pixels
fall like a metre.

## Models that move

A glTF model with animations gets a **Model Animation** when it is placed. Choose the **Animation** by its name; it
plays in the scene view while the entity is selected, or always with View > Play Animations. **Blend Time** is how long
the game takes to go over from one to the next. An entity under the model with **Follow Joint** is held by the joint you
choose, as a sword by a hand. `examples/Walker` is a figure that walks and waves.

## Smoke, sparks, rain

**Add Component > Rendering > Particle Emitter** lets many small pictures begin at the entity and fly to where its own
up is; turn the entity to aim. Those of the selected entity fly in the scene view as well. **Additive** is for fire and
light, a negative **Gravity Scale** for smoke, a large **Area** for rain. For an explosion set Rate 0, a Burst, a
short Duration and **Remove When Done**, and make a prefab of it.

## Where the time goes

The **Profiler** panel shows a bar for each frame of the running game: its own code, physics, animations and particles,
drawing, and all else. The table tells what each behaviour takes per frame, all its entities together; a double click
opens its source. Point at a bar for its numbers, and press **Hold** to keep what you see. The numbers are times of the
processor: a game that has little work and is slow all the same waits for the graphics card or the display. Numbers of a
game built with **Debug** are larger than those of the finished one.

## Finding a mistake

A click on a line's number, or F9, sets a breakpoint. **Debug** (Ctrl+F5) builds the game for a debugger, beside the
other build, and runs it. Where it stops, the line is marked and the **Debugger** panel shows the calls that led
there and the variables. A name under the pointer tells its value; an expression in the field below the variables is
shown at every stop. A crash stops the game too, at the line that did it.

F5 goes on. F10 goes to the next line, F11 into the function it calls, Shift+F11 out of this one. **Halt** stops a
game wherever it is. **Stop at exceptions** stops it where any exception is thrown.

It needs GDB 14 or newer, or LLDB with `lldb-dap`. Breakpoints are kept for each project, but not in it.

## Build, Play, ship

- **Build** (Ctrl+B) compiles the game. Errors are under Problems, the whole output under Build. It needs a C++23
  compiler, CMake 3.30, Ninja, and zlib and zstd with their development files: on Debian 13
  `apt install g++ cmake ninja-build zlib1g-dev libzstd-dev`. Ubuntu 24.04 has the same packages, but a CMake that is
  too old; cmake.org has newer ones.
- **Play** (F5), Pause, Step, Stop, Restart. The game is a process of its own.
- **Game > Built For…** chooses the system, renderer, configuration, and keeps several such choices. Its last
  button copies the commands of the build for a terminal.
- **Game > Make Finished Game** writes `dist/`.
- **Game > Make Web Page** writes `dist-web/`, the game as a page for any web server. It needs
  [Emscripten](https://emscripten.org) and the SDK for the web; without them it says what is missing.
- **Game > Make Game for Windows** writes `dist-windows/`, for 64-bit Windows. It needs MinGW-w64 (on Debian and
  Ubuntu the package `g++-mingw-w64-x86-64`) and the SDK for Windows.
- **Game > Compare Renderers** draws the same step of the game with each renderer.

## When something goes wrong

Everything done to a scene or an asset can be undone, from the Edit menu or the History panel. Unsaved work, in scenes
and in the code, is copied aside every so often; after a crash Studio offers it, and tells how old it is and whether the
file was saved since. When another program changed the open scene, Studio asks before one of the two is lost. A project
that is open in another Studio already is said to be; both can go on, but the one that saves last wins. What cannot be saved, because the disk is full or
the directory is not yours, stays open. When the console says that the game does not answer, a behaviour is busy or
never comes back: **Stop** ends it, and **Debug**, then **Halt**, shows the line it is at. Help > Diagnostics has what a report needs.

## Keys

| | |
|---|---|
| Ctrl+N, Ctrl+O | New 3D scene, open a scene |
| Ctrl+Shift+N, Ctrl+Shift+O | New project, open a project |
| Ctrl+S, Ctrl+Shift+S | Save, save the scene under another name |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+D, Ctrl+G, Ctrl+Shift+G | Duplicate, group, ungroup |
| Ctrl+H, Ctrl+L | Show or hide, lock or unlock |
| Ctrl+B | Build |
| F5, Shift+F5, Ctrl+Shift+F5 | Play or go on, stop, restart |
| Ctrl+F5, F9 | Debug, breakpoint in this line |
| F10, F11, Shift+F11 | Step over, into, out |
| Q W E R T, F | The tools, go to the selection |
| Ctrl+Shift+F, Ctrl+Shift+E | Find in files, open in your own editor |

The keys of the menu's commands can be changed in Edit > Shortcuts. Held, they work once; Undo, Redo, Step Over and
Step Into go on.

## What it does not do

No visual scripting, no shader graph, no terrain, no cloth. Text is not shaped: Arabic and Devanagari come out wrong.
An animated model collides as it stands without its animation. A sky is a picture of 8 bits a colour: no HDR files.
