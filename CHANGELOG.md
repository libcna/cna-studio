# Changelog

CNA Studio's releases, newest first.

## The convention

`plan.md` `CORE-11`. Short, because a convention nobody can remember is one nobody follows.

- **Versions are `MAJOR.MINOR.PATCH`**, set in `CMakeLists.txt`'s `project()` and reported by
  `cna-studio --version` and by Help > About. There is one place to change it.
- **`MAJOR`** changes when the Core workflow's shape changes — a step added, a step removed, or a
  project file that an older Studio can no longer open. Under maintenance mode this is not
  expected to move.
- **`MINOR`** changes when a maintained behaviour changes in a way a user would notice: a fix that
  alters what a gesture does, an adaptation to a CNA API change, a small usability fix inside the
  Core workflow.
- **`PATCH`** changes for a fix that does not change what anything does — a crash, a leak, a
  sanitizer or warning finding, a correctness bug whose correct behaviour is what people already
  expected.
- **Every entry names what changed for a *user***, not what changed in the code. "The Content
  Browser's search no longer builds a card per match" is a code note; "searching a large project
  no longer stutters" is the entry. Where an entry has a task id, it cites it.
- **An entry is written when the change lands**, under an `Unreleased` heading, and the heading is
  renamed on the day a version is cut. A changelog reconstructed from the log at release time is a
  changelog written by whoever can be bothered.

There are no pre-releases, no release branches and no tags older than this file. `docs/ORIGIN.md`
records where the code came from before any of it.

---

## Unreleased: 2.0.0-alpha

CNA Studio 2 is an environment for making whole games, with an editor of its own look in place of the 1.0 interface:
[`docs/ADR-003-GAME-ENVIRONMENT.md`](docs/ADR-003-GAME-ENVIRONMENT.md). What works, and what tests it, is in
[`docs/STATUS.md`](docs/STATUS.md). The newest of it:

### Added

- **A game has a title and an icon**: `Icon.png` beside the project is the icon of its window, of its program for Windows
  and of its page in the browser; the title, and what is not shipped with it, are said in its `CMakeLists.txt`.
- **A shadow for texts**: *Shadow* of a Text is a soft edge round its letters, so that they can be read before a bright sky.
- **More of a gamepad**: its triggers are buttons as well as axes, an axis can be taken away from another
  (`"-PadLeftTrigger"`), and `input().byGamepad()` says whether the gamepad was used last, for a game that names its keys.
  An input script moves sticks and triggers with `FRAME %AXIS,VALUE`.
- **Fog takes the colour of the sky behind it**: *Fog from the Sky* in the scene's environment says how much, from 0 to 1.
  At dusk, when the sky is red in the west and blue in the east, what is far off no longer stands out against it.
  What has faded wholly is as bright as the sky that is drawn, and an **Environment Intensity** above one lights the scene
  more without bleaching the clouds.
- **What is hidden is not drawn**: an Occluder is a shape of few triangles that lies within the walls of a house, or within a
  hill, and is never seen. Whatever is wholly behind it is left out of the picture, and of what wet ground and water mirror.
  In a town that is most of what lies before the camera.
- **Large scenes**: what is not in the picture is not drawn, many of the same thing are drawn at once, a Model Renderer
  has a **Draw Distance** and a simpler **Far Model**, and a scene too large for one shadow map has a **Shadow Distance**
  round the camera. A town of 2,600 entities is drawn from the 150 that are before the camera.
- **Streets at night**: a scene says how many lamps reach one surface (**Lamps per Surface**), a Light has a **Draw
  Distance**, and **Glow** dims or brightens what materials give off, so that one town has its windows dark by day and
  lit by night.
- **Shadows of leaves**: a Model Renderer has a **Shadow Model** that casts the shadow in its place and is not seen itself.
  Leaves are pictures with holes, and those cast nothing: with solid ones in its Shadow Model a tree gives shade.
- **Water**: a Model Renderer with **Waves** above nought is water. Two dozen waves run over it, each as fast as waves
  of its length are, and what stands round it is mirrored in it and pulled about by them. The player's setting
  `reflections` leaves the waves and spares the mirror, and the line of `CNA_GAME_FRAME_STATS` says what the mirror costs.
- **A picture as large as the machine can keep up with**: with the player's setting `renderScale` at nought the scene is
  drawn smaller, down to half as wide and high as the window, for as long as that brings more pictures a second, and larger
  again when there is time for it. What lies on the window stays sharp. Where the processor is what a picture waits
  for, a smaller one would gain nothing and is left alone.
- **`CNA_GAME_SCREEN_STATS=60`** in the environment has a game say every sixty frames how large its window, its picture and
  the desktop are, where the pointer is, and how far the mouse has gone while the game held it.
- **For a slow machine**: a game draws its scene smaller than the window and stretches it when the player's setting
  `renderScale` is below one, and what lies on the window stays sharp; a scene whose **Shadow Distance** is below
  nought has no shadows and pays for none; and with `CNA_GAME_FRAME_STATS=60` in the environment a game says every
  sixty frames what one cost to get ready and to draw, how much was drawn, and which models cost most triangles and
  most draws.
  A game says in its log which driver draws it, and warns when that is one that draws on the processor;
  `World::drawnBy()` gives the same to a game for its options, and `World::Profile` now has the time spent drawing
  and the draw calls and triangles of the last picture.
- **A large world costs less in every frame**: the interface is placed by looking only where there is some of it
  (a world of eleven thousand entities was walked through twice a frame for a few dozen elements); physics looks only
  at the entities with a body, a figure or a collider, and finds them anew only when a component comes or goes; and
  the materials of models and material assets are made once and kept until something is read anew, not made in every
  frame. In a town of eleven thousand entities these three were a third of a frame.
- **The lamps on a long thing are those near the eye**: a wall as long as a street is reached by a dozen lamps and
  drawn with as many as the scene's **Lamps per Surface**; they were the first of the scene's list, and are now those
  nearest to whoever looks.
- **A joint turned by the game**: `ModelAnimation::turnJoint` turns a joint and all below it on top of whatever
  plays, for a head that looks at somebody. `ModelAnimation::moveJoint` moves one likewise, for a body that falls.
- **A game takes less memory**: CNA's copies of every picture and mesh, kept for a graphics card that loses them, are
  kept only on Windows, where Direct3D 9 does; and the points of a model's part that neither bends nor changes its
  form are let go once they are on the card.
- **A renderer that cannot light a scene from its sky**, as the one for Windows cannot, gives it the sky's middling
  colour as light from everywhere instead of a warning: a scene made for the sky's light was black there wherever
  the sun did not reach.
- **Something to read while a scene is loaded**: a UI Element with **Over Curtain** is drawn over the dark the
  picture fades to, it and what is in it; and one picture is shown with the curtain closed before the next scene is
  read, so that it is on the window for as long as the reading takes.
- **Finding an entity by its name** no longer walks through all of them: the world keeps the first of each name. A
  game that writes a dozen words on its screen in every frame asked a world of eleven thousand that many times.
- **A Vehicle whose driver changes gears**: with `manual` set by the game, `shift` is the gear and `clutch` the pedal,
  and nothing shifts by itself.
- **A scene as part of another** (**Scene Include**): the town that ten missions take place in is made once.
- **Sequence** and **Trigger**: what happens one after another, written as lines — wait, move, play, say with a
  subtitle and a voice, fade, change the camera, go to another scene — and lines of the game's own. Cutscenes and the
  course of a mission need no behaviour of their own.
- **Animations of another model** (**Animations From** of a Model Animation): twenty figures on one skeleton share one
  file of walks. A **Far Model** moves as the model does.
- **A Model Collider of another model**, with simpler shapes than the one that is seen. A town's walls, kerbs and lamp
  posts as a few such models cost a fifth of what two thousand boxes cost in every step.
- **The whole screen**: a game fills it when the player's setting `fullscreen` is on; F11 and Alt+Enter change it.
- **Menus and everything else a player uses by hand**: panels, buttons, switches, sliders, bars, text fields and lists,
  made and placed in the editor, used by mouse, keys and gamepad, and told to a behaviour.
- **Saved games and settings** that outlive a scene and the program, on Linux, Windows and in a browser.
- **Scenes that change through the dark**, music that goes on from one to the next, time that can be held or slowed,
  and loudness by group of sounds.
- **Text that is wrapped**, and letters taken from another font of the project where the first has none.
- **`examples/Ember`**, a whole 2D game: a menu with settings, three levels, a pause, a saved game and an end.
- **`examples/Beacon`**, a whole 3D game: an island, a cave and a lighthouse, a keeper to talk to, and a story that is saved.
- **A mouse that looks about**, a gamepad that shakes, and keys that the player chooses.
- **Finding the way** round what stands about, for whoever the game moves itself, in 3D and seen from above.
- Importing a glTF model brings the files it needs.
- Unsaved **code** is offered after a crash, as scenes were. The offer tells how old it is and whether the file is newer.
- Studio says when a project is already open in another Studio, and asks when another program changed the open scene.
- Releases are made from pinned dependencies, and every build carries the list of what it was made of.

### Fixed

- **A game that could not draw was heard and not seen.** Where the graphics driver failed before the first picture, a game
  went on with the renderer `SOFTWARE`, which opens no window: on a Windows whose Direct3D 9 refuses the textures of
  CNA 0.3.0, as the one of VirtualBox does, there was sound and nothing else. Studio now builds CNA with CNA's own
  later fix for those textures (`cmake/patches/cna`, see `docs/DEPENDENCIES.md`), and Direct3D 9 draws there. Where it
  fails for another reason, a game for Windows has OpenGL 3.3 as well and starts anew with it; where nothing can draw,
  a window says why. `SOFTWARE` is left for runs that write a picture to a file.
- **In a browser the mouse turned the view slower the larger the page was.** A game that holds the mouse was told how far
  it went in points of its own window, of which a page twice as wide has half as many for the same way of the hand. It
  is told now as the page has it, on a page of any size; `CNA_GAME_SCREEN_STATS` says how far that was in all, and the
  example Beacon is tried for it in a browser.
- **A scene was heard before it was seen.** Its music and sounds began while its models and pictures were still being read,
  seconds before the first picture. They begin with it now; music that the scene before it had as well plays on.
- **A game in 3D runs faster.** What stood beside or behind the camera was drawn into the shadow map although its shadow
  fell where nobody looked, and so was what stands behind walls with all of its shadow: in the street of a town that was
  most of it. And asking an entity for one of its components, which a frame does many thousand times, now
  costs next to nothing; the step of a town's physics and behaviour is a fifth shorter for it.
- **A game for Windows did not fill the screen under Wine, and the mouse reached only a part of it.** It asked Direct3D for the
  whole screen, the window stayed as small as it was, and the game went by the size it had asked for. It
  is a window without a frame over the whole desktop now, on Windows as well.
- **A game for Windows was darker in the shade than the same game on Linux.** Direct3D 9 has no light from the sky in CNA,
  and what stood in for it was one colour from everywhere: nothing mirrored the sky, which is half of the light of asphalt
  in the shade. It is about as bright as it should be now. `CNA_GAME_SKY_LIGHT=plain` in the environment shows on any
  machine what such a renderer makes of a scene.
- **A game crashed after its SDK was made again.** The headers of an SDK keep the dates of their sources, which may be
  older than the game's last build: then nothing was compiled, and old code ran with new libraries. The SDK now says which
  headers it has, and with others a game is compiled again whatever their dates.
- **Glass showed a white disc where one stands right before it.** The table of what a surface reflects is read with
  wrapping, so what is seen squarely took half of what is seen edge on.
- **A project that was copied or moved is built where it is now.** It brought its build directory along, CMake refused
  the cache in it, and Studio said the build had failed with no errors.
- **A vehicle far from the origin braked by itself.** Where a collider on an entity below a body is in that body was
  found from the places of both in the world. A kilometre out those are known to a tenth of a millimetre only, the
  body seemed to change its shape every few steps and was made anew, and a vehicle with it: its wheels stopped
  turning each time. It is now found from the entities between the two (`Transform::within`), the same wherever
  they are. Any body with colliders below it was made anew needlessly out there, which also cost time.
- **A picture of the interface did not turn with its entity.** A needle or an arrow whose entity was turned about Z was
  drawn as it lay. It turns about the middle of its box now.
- **A line of a Sequence that is skipped ends where it would have.** Skipping `fade in` in its first moment left the
  curtain half drawn for the rest of the scene, and a skipped `move` left the thing on its way.
- A recovered scene forgot which file it came from, and saving it could write over the scene the game begins with.
- A copied asset kept the identity of the original, so that scenes could find either of the two.
- A step that failed half way, and could not be taken back whole, is said and no longer counts as undone.
- Two programs that saved the same file at once could mix their work; now one of the two is there whole.
- **Models were drawn without their own pictures**, whether those lay beside the model or inside its file.
- **A surface that its model says has two sides was seen from one.** A leaf, a flag, a pane of glass or the cloth of a
  roof vanished for whoever looked from behind. glTF's `doubleSided` is read now, a material of the project has
  **Double Sided** in the Inspector, and both sides are lit as a front is.
- **A game for Windows could save nothing** with the C library that many Windows programs use (`msvcrt.dll`).
- A game whose graphics driver refuses goes on without one, slowly, instead of ending at once.
- `cna-studio-editor --scene=` takes a scene as the project names it.
- A key held while one scene gave way to the next counted as pressed anew in it.

- **The light theme now reaches the viewport.** Choosing Light in Preferences rethemed the panels
  and left the scene viewport black, because the CNA scene renderer carried its own colours instead
  of reading the theme's. The viewport's background, grid and origin line now come from the same
  theme the panels do, and the headless preview and the CNA renderer agree about them for the first
  time. The game view and the camera preview are unchanged: those clear to the *camera's* colour,
  because they are pictures of the game rather than of the editor.

---

## 1.0.0 — 2026-09-23

**The Core workflow is complete, and CNA Studio enters maintenance mode.**

What 1.0.0 means here is narrower than it usually is, and is worth stating: the eleven steps
[`plan.md`](plan.md) names are built, tested and documented, and planned feature development has
stopped. It is not a claim of parity with Unity, Unreal, Godot or any other tool —
[`docs/ADR-001-SCOPE-REDUCTION.md`](docs/ADR-001-SCOPE-REDUCTION.md) says at length why that
comparison is not one this product is trying to win.

### You can now

- **Build your project and read the failure.** The Build panel runs your own CMake, shows every
  command before it runs and hands them to the clipboard untruncated. Clean and incremental are two
  gestures. A compiler error — GCC, Clang, MSVC or CMake's own — is a row naming the file, the line
  and the message, and activating it opens that place in your editor. The whole unparsed log is one
  button away. (`CORE-01`)
- **Hand the project back to your IDE.** Tools > Open Project in External Editor, and Open Main
  Source, using the editor you name in Preferences. The preference had existed since the prototype
  and had never had a caller: Studio was claiming an integration it did not have. (`CORE-02`)
- **Say what a tri-state CNA option should be.** `CNA_ENABLE_VIDEO` is `OFF`, `AUTO` or `ON` in the
  target profile, so a project that *requires* video can say so. Projects written before this build
  exactly as they did. (`CORE-01`)
- **See what you have selected.** A box round a whole multi-selection and a cross at the point it
  turns about, in both viewports. (`CORE-03`)
- **Read a property grid.** The label column is sized from its labels instead of being 38% of the
  panel, so a property called `x` sits beside its value rather than a screen away from it.
  (`CORE-04`)
- **Search a large project without stutter.** A search over a hundred thousand assets costs a
  screenful. It used to build a card for every match, twice a frame, while forty were on screen.
  (`CORE-05`)
- **Resize the window and have nothing else change.** The scene no longer stretches for a frame.
  (`CORE-07`)

### Under it

- **Paint order is separable from input order.** A control that must win a click against the row it
  sits on is described first, as the router requires, and painted last, through
  `StudioFrame::paintOverSurface`. Four defects came out of the two being the same thing — a
  disclosure triangle that vanished on alternate rows, a visibility toggle that was never once on
  screen — and the per-widget guards are replaced by one that fails on the shape. (`CORE-06`)
- **One test walks the whole workflow** against a real CNA build: create, import, edit, save,
  reopen, build, play, kill the player, recover. (`CORE-10`)
- **Four questions the roadmap left open are answered**, in
  [`docs/ADR-002`](docs/ADR-002-THE-FOUR-SILENT-QUESTIONS.md) — including that no compatibility
  shims are owed for the renamed API and no migration is owed for the prototype's state directory,
  each with the reasoning and a test. (`CORE-08`)
- **The product is documented**: [getting started](docs/GETTING-STARTED.md), a
  [user guide](docs/USER-GUIDE.md) that says plainly what Studio does not do, and the
  [renderer and platform model](docs/RENDERERS-AND-PLATFORMS.md) for contributors. (`CORE-09`)

### Known and deliberate

Everything in the user guide's *What Studio does not do* list. The one worth repeating here is that
**non-Latin text renders as boxes**: localisation and accessibility were cut on budget rather than
on merit, and that is recorded as the least comfortable line in `ADR-001`.

### From here

Maintenance: bug fixes, compatibility fixes, adaptation to CNA API changes, security and
correctness work, small usability fixes inside the Core workflow, and features justified by a
demonstrated recurring need in a real maintained CNA application. Not working through a backlog.
