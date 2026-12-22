# Coordinates, scale and rotation

A scene states which way its Y axis points, in its `coordinates` field. Everything else follows.

| | `yUp` (format version 2, new 3D scenes) | `yDown` (Studio 1.0 and new 2D scenes) |
|---|---|---|
| Axes | +X right, +Y up, +Z towards the viewer; right-handed, as in XNA | +X right, +Y down, +Z towards a 2D viewer, who sees a mirror image of a right-handed space |
| Camera looks along | its -Z, with its +Y up, rolls with its rotation | perspective: its +Z, never rolls; orthographic: into the screen, never rotates |
| Light travels along | its -Z | its +Z |
| `Transform::up()` | rotated +Y | rotated -Y |
| Written as | version 2 with `"coordinates": "yUp"` | version 1 without the field, byte for byte as Studio 1.0 wrote it |

Common to both:

- **Units.** One unit is whatever the game decides; primitives are one unit large. For sprites one
  texel is one unit before the entity's scale. Fixed step: 1/60 s.
- **Rotation** is a unit quaternion `[x, y, z, w]`, applied as XNA applies it. Rotations compose
  parent after child.
- **Transforms.** Scale, then rotation, then position, then the parent's. A rotated child of an
  unevenly scaled parent keeps its rotation and takes the scale by component; there is no shear.
- **Projection.** `fieldOfView` is vertical, in degrees. `orthographicSize` is the visible height in
  units. Both keep the height and let the width follow the window.
- **Sprites** hang down from their origin in the entity's XY plane and are upright in both kinds.
  Larger `layerDepth` is further back, then the entity's sort order, then the scene's order.

## Render space

There is one renderer, one picker and one set of light rules, and all of them work in +Y up,
right-handed space with clockwise front faces. A `yDown` world is mirrored into it when it is drawn
(`gameplay/src/SceneView.cpp`). With row vectors, M = diag(1, -1, 1) and W an entity's matrix:

    p_render = p_world * M          M * M = 1
    W_render = M * W * M            position (x, -y, z), quaternion (-x, y, -z, w), scale unchanged

Conjugating by M rather than multiplying once keeps the determinant's sign, so culling needs no
special case, and applying it to the whole chain of parents gives the same matrix as applying it to
each link. `ChildTransformsSurviveTheMirror` checks this with an off-axis point.

**Imported models.** glTF is +Y up with counter-clockwise faces. `ModelImport` stores +Y down, which
is what Studio 1.0's scenes needed. The renderer mirrors the vertices back when it uploads them. That
one reflection also turns the winding clockwise, so indices are left alone. A model therefore stands
upright in both kinds of scene (`ImportedModelsStandUprightInBothKindsOfScene`, with a mesh that is
symmetric about no axis).

## Existing scenes are not flipped

Opening and saving a `yDown` scene leaves it `yDown`. A file without `coordinates` is `yDown`, and an
unknown value is an error rather than a guess. Converting a scene changes positions, rotations and
the meaning of cameras and lights in every entity, so it is only ever an explicit, undoable command.
