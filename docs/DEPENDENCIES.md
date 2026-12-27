# Dependencies and their revisions

`tools/fetch-dependencies.sh` prepares `.deps/` (not versioned). The pins are in
`cmake/StudioDependencyPins.cmake`. "Last tested" is what gets cloned where there is no sibling checkout.

| Dependency | Licence | Used by | Revision |
|---|---|---|---|
| CNA | MS-PL | runtime, editor | `81df8645124c`, the v0.3.0 release, with one patch: see below |
| CNA Engine | MIT | runtime: forward renderer, PBR materials, shadows, audio voices, key names | sibling checkout, last tested `d151220` |
| Sharp Runtime, easy-gl, meta-gl | see each repository | CNA | sibling checkouts, last tested `6f59d393`, `6fde799`, `9027351` |
| SDL3, SDL3_mixer | zlib | CNA | CNA's submodules |
| Jolt Physics | MIT | runtime: bodies, collisions, rays | `e77f175595e6`, the v5.6.0 release; also needed by a build without CNA |
| cgltf, stb_image | MIT, public domain | model and image import | in `third_party/` |
| CNAUI | MIT | the new editor only, never a game | `008e9b05ec4d` |

Sibling repositories are read-only here. Nothing is patched in them.

## What is patched

`cmake/patches/<name>/*.patch` are changes a dependency has made itself after its pin, which Studio cannot do without
until the pin moves. `tools/fetch-dependencies.sh` applies them to the checkout in `.deps/`, takes them off again before
it moves that checkout to another revision, and `--check` wants each of them there, whole. `dependencies.txt` names them
after the revision. A sibling is never patched: where `.deps/<name>` is a link to one, there is nothing to patch with.

| Patch | From | Why |
|---|---|---|
| `cna/directx9-without-a8b8g8r8.patch` | CNA `b08eee25c` (2026-12-23): its changes to `modules/renderers/directx9/src` and `include` | CNA 0.3.0 stores `SurfaceFormat::Color` as `D3DFMT_A8B8G8R8` and fails with the first texture where a Direct3D 9 driver has no such format, as the one of VirtualBox has not ([G-15](CNA-GAPS.md)). The whole of that CNA cannot be taken: see *Why CNA is pinned* |

## Working beside siblings, and releasing

`tools/fetch-dependencies.sh` links the checkouts that lie beside this repository, whatever revision they are at: that is
how one works on several of them at once. `tools/fetch-dependencies.sh --pinned` makes checkouts of its own at the pins
instead, and `--check` says what differs from them, a local change too.

Every configuration writes `dependencies.txt` into the build directory: Studio's version, the compiler, and the revision
of each dependency, with a mark where it is not the pin or has local changes. The SDK and the package carry it. With
`-DCNA_STUDIO_REQUIRE_PINNED=ON` a difference is an error instead of a warning. CI and a release use both.

## Why CNA is pinned

The commit after v0.3.0 (`ef352b6a0`) makes the static members `Vector2::Zero`, `One`, `UnitX` and
`UnitY` private. `CnaEngine::Graphics` (`MeshBuilder.hpp`, `MeshData.cpp`, `VertexLayouts.cpp`) and
cna-extended use them and stop compiling. v0.3.0 is also CNA Engine's own baseline. The pin can move
when CNA Engine compiles against a newer CNA.

## What Studio 1.0 used that CNA 0.3.0 no longer has

Reproduced by compiling, then resolved in Studio:

| Finding | Resolution |
|---|---|
| `CNA/Graphics/DirectionalLightEXT.hpp`, `ShadowMap.hpp`, `ShadowQuality.hpp`, `Skybox.hpp`, `EnvironmentProcessor.hpp`: retired with CNA's engine layer (`5572f3ca1`) | The 1.0 viewport draws no shadows, sky or environment light. The new `SceneRenderer` takes shadows from CNA Engine, makes the light of the sky itself (`gameplay/src/EnvironmentLight.cpp`) and hands it to the effect as `ImageBasedLightEXT`, which CNA has kept. |
| `CNA/Graphics/EngineLayerVersion.hpp`: retired | The capability report names CNA's version |
| `GraphicsRendererType::OpenGLES2`, `WebGL1`: removed | Dropped from the list of renderers with a bottom-left origin |
| `getCurrentGraphicsRendererType()` is a compile-time answer, and one executable can now hold several renderers | `GraphicsRendererSelection` is asked at run time |
| A shared CNA links executables with `-z nocopyreloc` | All of Studio is built position independent when it is built with CNA |

## Differences the runtime makes up for

| Finding | What Studio does |
|---|---|
| CNA Engine `d151220`: `MeshData::ComputeTangents` points the bitangent down the picture, along v. glTF's normal maps have green up the picture | `SceneRenderer.cpp` turns the tangent's W round after the call. When the engine changes this, `CnaGameplayPictures` fails and the line goes |
| CNA 0.3.0: the software renderer leaves fog out of physically based materials | The game reports it. Nothing is drawn in its place |

## Jolt Physics

Chosen over a solver of our own, which takes years to become stable, and over Box2D, because one library does both
kinds of game: a body can be held to the plane of a 2D scene. It is hidden: `gameplay/src/Physics.cpp` alone sees its
headers, and the SDK installs none. It is compiled for SSE 4.2 and nothing newer, on one thread, without debug
information. `tools/fetch-dependencies.sh jolt` links the shared checkout in `~/deps`, or clones the pinned revision.

## What a game needs

A game needs the SDK that `cmake --install build --prefix <sdk>` writes: Sharp Runtime, CNA, CNA
Engine and CnaGameplay, built together. It needs neither this repository nor Studio. Building
one takes CMake 3.30 (CNA's shared SDK asks for it), a C++23 compiler, and on Linux the development
package of zstd. The installed game needs the files beside it and the system's C++ runtime, libzstd
and graphics driver.
