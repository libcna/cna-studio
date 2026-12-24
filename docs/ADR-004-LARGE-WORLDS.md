# ADR-004: Towns, and what a game of that size asks of Studio

**Status:** accepted, 2026-12-23. It adds to [`ADR-003-GAME-ENVIRONMENT.md`](ADR-003-GAME-ENVIRONMENT.md) and takes nothing
back from it.

## What was asked

A game in the manner of the open-world gangster games of 2002: a town of the thirties with streets, a streetcar and an
elevated railway, cars one can take, people on the pavements, police, missions with scenes between them, a menu with
chapters and a free ride. It is being made beside this repository, in `../last-tram`, and what it lacked in Studio
was to be added here as something every game can use, not as something made for that one.

## What was decided

1. **The runtime draws large scenes itself.** Culling by the camera's frustum, drawing many of one mesh at once, a
   draw distance and a far model for each Model Renderer, and shadows round the camera are part of `SceneRenderer`, on
   for every scene, with nothing to switch on. A game does not write a renderer to have a town.
2. **A scene can be part of another** (`CNA.SceneInclude`). The town is one scene; every mission includes it. This is
   the answer to "additive loading" for now: all of it is read when the scene begins.
3. **What happens one after another is written as lines** (`CNA.Sequence`, `CNA.Trigger`), not drawn as a graph and
   not placed on a timeline with tracks. A cutscene and a mission are the same thing to it. A game adds lines of its
   own. This is deliberately less than a sequencer: it has no editor of its own, only a text field, and it is enough
   to make a mission of ten minutes with voices, cameras and saved places.
4. **Figures share their animations** (`ModelAnimation::movesFrom`), by the names of their joints, with no retargeting
   beyond the size of the hips' way. A graph of animation states stays out: a behaviour names the clip in every frame.
5. **Lamps**: the number of lamps that light one surface is a setting of the scene, paid for with one more draw of the
   surface for each. A town at night needs four to six.
6. **Terrain, roads along curves and scattering stay out of the editor**, as ADR-003 said of terrain. The town of
   `last-tram` is laid out by a program that writes models and an ordinary scene; Studio opens that scene like any
   other. An editor for curves and roads would be the next large piece and is not begun.

7. **Where a thing is in its body does not depend on where the body is in the world.** A world of two kilometres
   has places that single-precision numbers hold to a tenth of a millimetre. The physics found the place of a
   collider on a child entity from the difference of two such places, thought the body had changed its shape every
   few steps, and made it anew, and a vehicle's wheels with it: cars out there braked by themselves. It is found from
   the entities between the two now (`Transform::within`). The world itself still has one origin: nothing is moved
   towards the camera, and ten kilometres out the picture, not the physics, would begin to tremble.

## What it does not do yet

- Models and pictures are read in the frame that first needs them. A town halts for some seconds when it begins.
  Reading on another thread, with a loading screen, is the next step of this ADR and is not written.
- Many colliders without a body are slow: the runtime looks at each of them in every step. A town joins its walls into
  a few Model Colliders (`ModelCollider.model`). The runtime should keep what has not moved; it does not yet.
- The whole screen was only asked of a virtual display without a window manager, which refused it without harm.
- No simplification of models by Studio: a far model is made by whoever makes the model.
- No ragdoll, no inverse kinematics, no motion taken from the root joint.
- No post-processing (CNA Engine has a chain for it; nothing here uses it), no reverberation.
- A Sequence cannot do two things at once, except by two Sequences.

## Why not more

Each of the points above exists because a scene of the game needed it and showed that it works. The pieces that are
left out are those the game could do without, or do by a program of its own, and that would have been made on a guess.
