# CNA Studio — Architecture

> Sections 1 to 3 and 6 to 16 were written for 1.0 and say why things are as they are; the parts about its
> interface were removed with it in December 2026. Section 5 is the shape of today.

> This document supersedes `ANALYSIS.md` for anything concerning CNA's current shape.
> `ANALYSIS.md` is retained as the historical record of the CNA Editor prototype: its sixteen
> decisions explain why the imported code looks the way it does, and most of them still hold (§11
> restates them). But it audited an **older CNA revision** and its renderer table, backend counts
> and capability claims are stale. Where the two disagree, this document is correct. That retirement
> is a recorded decision, not an accident:
> [`ADR-002-THE-FOUR-SILENT-QUESTIONS.md`](ADR-002-THE-FOUR-SILENT-QUESTIONS.md) Decision 3.

**Audit basis:** `libcna/cna` branch `next` at `e05b3d0f026e0926741f89459daf02579240399d`,
`libcna/sharp-runtime` branch `next` at `0c82d9b888bdf5f7d5663c77942f339bcb2a7445`, both read on
2026-09-14.

---

## 1. The invariant

> **CNA is the framework. CNA Studio is a lightweight visual development companion for CNA
> applications. A project authored by Studio remains a normal project for CNA or one of its
> supported bindings, and builds and runs without CNA Studio.**

The middle sentence used to read *the professional authoring environment*, which was true of the
programme this repository was running and is not true of the product
[`ADR-001-SCOPE-REDUCTION.md`](ADR-001-SCOPE-REDUCTION.md) reduced it to. The invariant itself --
the third sentence -- is unchanged, and is the one thing the reduction did not touch.

For the one language implemented today, that reads:

```
C++ project ──▶ the project's own CMake ──▶ CNA
```

**This used to say "a CNA Studio project remains a CNA *C++* project"**, and the change is a
generalisation rather than a widening of scope. CNA has several language bindings, and a project
authored for one of them is still a CNA project; the old wording made C++ a property of Studio's
*model* rather than of a project, which is the assumption §13 exists to keep out of the Project
Hub, project creation, build orchestration, source opening, component metadata and packaging. C++
remains the only required and fully implemented gameplay-language workflow.

Every decision below is tested against that sentence. Four consequences follow, and they are not
negotiable:

1. **Studio is never a runtime dependency.** A game authored in Studio builds and runs with Studio
   uninstalled — and preferably rebuilds from source with Studio uninstalled too. There is no
   Studio-only runtime container, no proprietary project format that hides the source, and no
   mandatory Studio-generated build step that cannot be reproduced by hand.
2. **Studio drives the project's own build system, and never replaces it.** For a C++ project that
   is the project's own CMake. Studio may *create* and *maintain* a sensible default build file for
   a project it created, but that file stays editable, and the exact configure and build commands
   Studio runs are always visible.
3. **Hand-written source is never overwritten.** Code generation writes to a clearly separated
   generated subtree — `Generated/` for C++, and whatever the language's adapter names — with
   deterministic, reviewable output.
4. **Game and user code runs outside the Studio process.** Play mode is a separate `cna-player`
   process (§6), and a packaged game has no Studio in it at all.

This is enforced by test, not by good intentions: `STUDIO-02051` exports a project into an empty
directory, configures it with nothing but CMake and a CNA checkout, compiles it and runs it, with
Studio not consulted after the export; `STUDIO-08011` does the same for every project template,
from creation rather than from export.

---

## 2. What changed in CNA since the prototype

The prototype's analysis is out of date in ways that matter to the architecture. The four
significant ones:

### 2.1 Renderer and platform are separate axes

The prototype modelled one flat "backend" concept. Current CNA does not:

| Axis | CMake variable | Chooses |
|------|----------------|---------|
| Renderer | `CNA_GRAPHICS_RENDERER` | How pixels are produced |
| Platform | `CNA_PLATFORM` | Where the window, events and input come from |

`cmake/PlatformSelection.cmake` says so explicitly, and rejects invalid combinations rather than
tolerating them until something dereferences null. Studio models these separately everywhere:
target profiles, the Build panel, diagnostics and the capability contract.

**Platforms implemented today:** `SDL3` (default), `HEADLESS`, and `TERMINAL` (POSIX only).
**Reserved but unimplemented, and a hard configure error:** `SDL12`, `WIN32`, `EMSCRIPTEN`.

### 2.2 The renderer identities are CNA's, and they change

CNA 0.3.0, which Studio pins, has ten: `OPENGLES3`, `OPENGL33`, `WEBGL2`, `WEBGPU`, `HEADLESS`,
`SOFTWARE`, `STUB`, `DIRECTX9`, `SDLGPU`, `FNA3D`. The revision before it had 50, and Studio went on
offering all of them until 2026-12-22, because nothing compared its table with CNA's.
`TheCataloguesAreThoseOfTheCnaThisBuildUses` does now. The prototype's table of 14 is older still:

- `EASYGL`, the prototype's *default* renderer, is no longer a renderer identity at all. EasyGL
  became a renderer **family** serving five GL profiles (`OPENGLES2`, `OPENGLES3`, `OPENGL33`,
  `WEBGL1`, `WEBGL2`), with the GL profile a runtime value. A project naming `easygl` names
  something that cannot be built.
- `D3D11`, `D3D12`, `D3D9` and `DX3` were renamed to the `DIRECTXnn` form.
- `ASCII` is no longer a renderer; the equivalent presentation is a CNAEXT post-process effect
  applied on top of an ordinary renderer.

Studio's catalogue (`CNA/Studio/Project/RendererCatalog.hpp`) classifies them all, models platforms
as their own axis, and carries a **legacy alias table** so a `.cnaproject` written by the prototype
migrates rather than failing — and is told what changed, because silently substituting a renderer
changes what a user's game ships on. A renderer that CNA dropped has no replacement in that table:
the project opens, says so, and cannot be built until its author chooses another.

Studio must never hard-code this list. `STUDIO-02030` adds a test that fails loudly when CNA
registers an identity Studio has not classified, and a guard test rejects scattered
`name == "vulkan"` comparisons anywhere outside the catalogue itself.

### 2.3 Capability reporting is now a first-class runtime model

This is the most important change, and it replaces the prototype's hand-maintained capability
table outright.

`GraphicsDevice::GetRendererCapabilityProfileEXT()` returns a `CNA::RendererCapabilityProfile`:
an immutable snapshot built and cached after native renderer creation, carrying

- **32 atomic `RendererFeature` entries**, each answered as `Supported`, `Restricted`,
  `Unsupported` or `Unknown` — with an optional English qualification on each;
- **22 numeric `RendererLimit` values**, each with an explicit known/unknown flag;
- **per-`SurfaceFormat` usage masks** (`TextureStorage`, `Sampled`, `Filterable`, `RenderTarget`,
  `Blendable`, `StorageRead`/`Write`/`Atomic`, transfer, mip, multisample);
- a generated English capability report.

The four-state answer matters. `Unknown` means *the renderer has not classified this*, which is
not the same as *no*. Studio treats `Unknown` as not-satisfied for a **required** feature and says
so — a tool that starts and then fails to draw is worse than one that refuses with a reason.

The older, coarser `CNA::GraphicsCapability` enum still exists and is still queryable through
`GraphicsDevice::SupportsCapability()`. Studio prefers `RendererFeature`.

### 2.4 CNAEXT is a substantial modern rendering layer

`modules/graphics-ext` publishes 98 public headers: PBR materials, clustered forward shading,
cascaded and cube shadow maps, image-based lighting, a post-process chain (bloom, tonemapping,
SSAO, SSR, DoF, motion blur, FXAA, colour grading), compute shaders, storage buffers, GPU timers,
render-target pooling and a render pipeline. It also publishes `ShaderEffect` for source-based
shaders across six shader dialects.

This is what makes a Studio viewport that draws what the game draws possible, rather than a
wireframe preview. The material and lighting workflows target it. The shader-graph workstream that
also did is [out of scope](ROADMAP-OUT-OF-SCOPE.md).

---

## 3. Studio host renderer versus game target renderer

These are two independent concepts and conflating them is the single easiest way to get this
product's architecture wrong.

|  | Studio host renderer | Game target renderer |
|--|----------------------|----------------------|
| Draws | CNA Studio's own UI and viewport | The user's game |
| Chosen by | What Studio was compiled against | The project's target profile |
| Must satisfy | The Studio host capability contract (§4) | Whatever the *game* needs |
| Lives in | The `cna-studio` process | The `cna-player` process, or the packaged build |

Studio may run on a modern Vulkan-capable renderer while the user previews and packages their game
on an entirely different one. A project that uses only classic XNA-compatible functionality must
**not** be denied a renderer merely because that renderer cannot host Studio's UI. The separate
player process (§6) is what makes this natural rather than exotic.

---

## 4. What the editor needs of a renderer

A window, depth and stencil, `PbrEffect` and render targets. OPENGLES3 has them and is what the editor is tested
with. CNA's SOFTWARE renderer opens no window, so the editor takes it only for a screenshot. A project may name
any renderer for its game; that choice is not the editor's (§3).

---

## 5. Module architecture

| Module | Responsibility | Depends on |
|--------|----------------|------------|
| `cna-studio-core` | Ids, JSON, property values, component descriptions, the history of commands, files | |
| `cna-studio-scene`, `-assets`, `-project` | The documents and their formats; importers; templates, building | core |
| `cna-studio-runtime-bridge` | The protocol between Studio and a running game | core |
| `cna-studio-context` | An open project: scene, assets, selection, undo, recovery, build and play | the documents, the bridge |
| `cna-studio-plugins` | Manifests, loading, what a plugin adds | context |
| `cna-studio-code` | Text, caret, colouring, the language server's client | core |
| `cna-studio-workspace` | Dock tree, shortcuts, preferences, saved layouts; it draws nothing | core |
| `cna-studio-editor-core` | What the editor does: assets, prefabs, code files, the scene view's cameras, picking and gizmos | context, code, workspace. No CNA, no CNAUI |
| `cna-studio-editor-window` | The window: CNAUI's controls round a picture that the gameplay runtime draws | editor-core, `cna-gameplay`, CNAUI |
| `cna-gameplay` | The runtime in the game, in Play and in the editor's picture | core, scene, assets and the protocol; nothing of an editor |

Everything above `cna-studio-editor-window` in this table is built and tested without CNA. CNAUI owns the window,
the device and the frame loop; `ViewPainter` lets the runtime draw the scene into a texture of the same device,
which CNAUI then shows. Nothing is read back from the graphics card, except for a screenshot.

`tests/ArchitectureGuardTests.cpp` holds these edges: `TheEditorsSessionNeedsNoWindow`, `AGameNeedsNoEditor`,
`OnlyTheCnaLinkedModulesIncludeCnaHeaders`, `TheInterfaceOf10StaysGone`.

---

## 6. Process architecture

Studio and the game run in **separate processes**, and this is structural rather than merely
prudent:

- CNA's renderer is selected at compile time, so Studio and the game may be linked against
  different CNA builds and cannot share an address space;
- a game crash must not take Studio down;
- user gameplay C++ must not be able to corrupt Studio's document state;
- several renderer/player configurations can coexist.

Game C++ executes in the game process. Studio does not load arbitrary user gameplay code into
itself for convenience when the process boundary is available and safer.

---

## 7. The interfaces that were

The prototype used Dear ImGui, 1.0 an interface of its own on CNA, and both are gone. CNAUI replaced them
([ADR-003](ADR-003-GAME-ENVIRONMENT.md)); [UI-RENDER-PATH](UI-RENDER-PATH.md) and
[MIGRATION-INVENTORY](MIGRATION-INVENTORY.md) are the record of the first change.

---

## 8. Two project kinds

A project declares what it is, and Studio respects that:

| Kind | Studio offers |
|------|---------------|
| `CnaNative` | The full authoring environment: scenes, entities, components, inspector, gizmos, prefabs, play mode, viewports |
| `XnaCompatible` | Asset browser, importer settings, content preview, renderer configuration, Play — and nothing else |

A hand-written XNA-style CNA game is never forced through Studio's entity/component model to use
Studio's tooling. CNA remains usable with no Studio at all; this distinction is how that stays
true in practice rather than in principle.

---

## 9. Data architecture

**Authoring data and runtime data are separate concerns in the same file.** Editor-only state —
panel layout, outliner expansion, selection, gizmo settings, viewport camera, notes — lives in a
named sub-object the runtime scene compiler drops wholesale. It never pollutes shipped gameplay
state.

**Assets are referenced by id, never by path.** Every asset carries a UUID in a `.cnaasset`
sidecar. Moving a file touches no scene and breaks no reference.

**Every document mutation goes through a command.** Undo is retrofitted at nobody's convenience:
by the time you notice it is missing, every call site is a place undo silently does not work.

**Formats are deterministic, versioned and migratable.** Stable ordering, no timestamp churn, a
migration chain that runs on every load, and unknown plugin components that survive a save/load
round trip untouched.

**File formats are CNA formats.** `.cnaproject`, `.cnascene`, `.cnaasset` and `.cnaprefab` did not
change when the product was renamed, and will not change without a migration path and tests. Two
JSON keys still read `editorState` and `editorApiVersion` because existing files and built plugins
depend on them; they are pinned deliberately and documented in `docs/FORMATS.md`.

---

## 10. Architecture guard tests

Important boundaries are enforced by machinery, not by comments. The guards, each a real test:

| Guard | What it prevents |
|-------|------------------|
| No `CNA::Internal::*` in Studio | Reaching into CNA's internals instead of reporting a gap |
| Only the modules that draw include CNA headers | Losing the core that is tested without a screen |
| No direct Vulkan/D3D/OpenGL/Metal/WebGPU calls | Renderer-specific code leaking into Studio |
| Nothing of the 1.0 interface returns | Two editors to keep |
| An unclassified CNA renderer identity fails a test | A hard-coded renderer list rotting silently |
| Generated game builds with Studio unavailable | Studio becoming a runtime or build dependency |
| Shipping game output contains no editor-only code | Editor code shipping in a game |
| Every document mutation goes through a command | Undo silently not working |
| Unknown components survive save/load | Losing a user's data when a plugin is missing |
| Files are byte-deterministic across saves | Version-control churn |
| `ROADMAP-ARCHIVE.md`'s status breakdown matches the phase files | A ledger that is quoted and wrong |
| Every unfinished task is classified exactly once by the scope reduction | Work that is neither authorised nor explicitly unauthorised |
| No service reaches another through a locator or a singleton | Services that were separated on paper and still talk through globals |

### 10.1 Dependencies are constructor arguments

The rule the shell decomposition (§5, `STUDIO-02050`) is built on:

> **The set of things a service can reach is the set visible in its constructor.**

There is no service locator and no registry. `StudioPlayService` takes a context, a log and a
notification sink; that is the whole of what it can touch, which is why its rules can be exercised
with two doubles and a lambda rather than by constructing the object that binds every panel in
Studio.

A locator would undo that one `get<T>()` at a time, and it would arrive the way
`StudioShellPanels` reached 1421 lines: by a sequence of individually reasonable additions, each
one saving a constructor argument in a hurry. Review does not catch it, because a locator added
later looks exactly like the code around it. So `STUDIO-02059` catches it instead, by scanning for
the four structures every locator and every singleton is actually built from — renaming
`instance()` to `shared()` evades none of them:

1. a mutable `static` holding a Studio type — the storage, whether function-local, a class static
   member, or file-scope;
2. a `static` function handing out a reference or pointer to a Studio type — the accessor.
   Returning **by value** is a factory (`Uuid::generate`, `Project::createDefault`) and is fine:
   the caller gets a thing rather than *the* thing;
3. a mutable namespace-scope variable of a Studio type — the same storage without the keyword;
4. `static T& get()` — the generic locator, which rules 1–3 miss because `T` names nothing.

`std::type_index` and `typeid` are refused too: a registry keyed on runtime type identity is a
locator with an extra step, and Studio has no other use for runtime type identity.

**What it deliberately does not ban.** A mutable `static` that holds no Studio type — a CRC lookup
table, a thread-local random engine — is a cache of a pure function, not a dependency anybody has.
Failing those would make the guard painful enough to be switched off, which is the only way a guard
actually dies. The discriminator is whether the static holds one of Studio's own *published* types:
a type declared inside a single `.cpp` cannot be what one part of Studio reaches another through,
because nothing outside that file can name it.

The guard is proved against fixtures rather than against a committed violation: it is fed each
prohibited shape and required to flag it, and fed the by-value factories, constants, members and
parameters that surround the real code and required to stay silent. An absence assertion that has
never been shown to fail is an assertion about nothing.

**Exceptions are sites, not patterns.** One construct is recorded as accepted — the Dear ImGui
prototype's clipboard adapter, whose hooks have nowhere instance-shaped to live because ImGui's
clipboard callbacks are C function pointers reached through a global context. It is named by file
and declaration with the task that deletes it (`STUDIO-07030`), and a second test requires every
recorded exception to still match something, so an exception cannot outlive the thing it excused.

---

## 11. Decisions inherited from the prototype

These are recorded in `ANALYSIS.md` as D-01 … D-16 and are **kept**: CNA public API only; UI behind
an abstraction; CNA optional and off by default; a document model rather than an ECS; hand-written
reflection metadata; undo as a hard rule; editor state separated from runtime data; assets by id;
play mode as a separate process; two project kinds; manifest-first plugins; zero external
dependencies in the core; the toolkit boundary as a data type; `cna-player` living in this
repository; the window host as a free function.

One is **superseded**: the prototype decided that a custom UI system was "not for v1". Studio has
one, built and shipped (§5, §7), and Dear ImGui is gone.

---

## 12. Open architectural questions

Recorded rather than guessed at. Each has a task id in the archived roadmap
([`ROADMAP-ARCHIVE.md`](ROADMAP-ARCHIVE.md)); §15 says which of them the scope reduction retired.

| Id | Question |
|----|----------|
| `STUDIO-15001` | Which C++ reflection mechanism for project-defined gameplay components — registration functions, descriptor files, lightweight macros, or a small project-side generator? Decided on maintainability and ABI safety, not elegance |
| `STUDIO-16020` | How does player output reach a Studio viewport efficiently without compromising the separate-process architecture? |
| `STUDIO-16021` | Does native code hot reload beyond "rebuild and restart the player with state restored" earn its reliability cost? |
| `STUDIO-02010` | Which of the renderer identities actually exhibit G-03's render-target flip? |

---

## 13. The language and toolchain seam

**Decision.** Studio addresses a project's language through one registered adapter
(`CNA/Studio/Project/LanguageAdapter.hpp`). C++ is the only implementation and the only language
whose workflow is required to work; nothing in the generic model branches on which language a
project is written in. Recorded here, with what was rejected, because the decision is not
reversible cheaply once it has been made the other way.

### 13.1 Why the invariant had to be generalised

The invariant this whole product is held to used to read:

> CNA is the framework. CNA Studio is a visual development companion. A CNA Studio project
> remains a CNA **C++** project.

That is right about what is being built first and wrong as a permanent architectural statement, for
a reason that has nothing to do with ambition: **CNA has several language bindings**, and a project
authored for one of them is still a CNA project. The sentence as written makes C++ a property of
*Studio's model* rather than of a project, and a model with that in it grows the shape below without
anybody deciding to:

```
if (language == Cpp)  { … }
else if (language == …) { … }
```

in the Project Hub, in project creation, in build orchestration, in opening a source file, in
component metadata, in packaging. Each addition is individually reasonable; the sum is a rewrite of
every panel that grew one. So the invariant is now:

> **CNA is the framework. CNA Studio is the authoring environment. A project authored by Studio
> remains a normal project for CNA or one of its supported bindings, and builds and runs without
> CNA Studio.**

and for C++ specifically:

```
C++ project ──▶ the project's own CMake ──▶ CNA
```

Studio drives the native build system of the selected project language. It never replaces it. The
three consequences in §1 are unchanged and apply to every language: Studio is never a runtime
dependency, hand-written source is never overwritten, and authored data stays human-readable,
deterministic and version-control friendly. Game and user code continues to execute outside the
Studio process.

### 13.2 The shape

```
CNA Studio
    |
    +-- StudioLanguageRegistry          an ordinary object, constructed and handed to what needs it
            |
            +-- C++ adapter             implemented; drives CMake
            +-- binding adapter         future; none written on speculation
            +-- ...
```

`StudioContext` holds the registry, next to the component registry and for the same reason: it is
shared, non-UI state that every panel needs and none should construct for itself. It is not a
service locator — it is a member of an object that is already a constructor argument everywhere,
which is the distinction §10.1 draws.

A `.cnaproject` carries `"language": "cpp"`. The key is written only when set, so an existing
project file does not gain a diff the first time Studio touches it; an absent key means "this
build's default", which the registry resolves, and which is C++ because C++ is the only language
Studio has ever authored.

### 13.3 What the adapter owns

Each row is a boundary that was already present in the code or in the plan. None was invented for a
language that does not exist yet — the seam is the size of the boundaries that are real today, and
`STUDIO-02085`'s guard test checks that this table and the interface still agree.

| Boundary | Where it lives now |
|----------|--------------------|
| project language/toolchain identity | `StudioLanguageDescriptor::id`, `displayName`, `toolchainName` |
| project/template compatibility with a language | `supportsProjectKind`, and a template's `languages` list |
| toolchain availability | `probeToolchain` — asked before anything is offered, never after a failure |
| configure/build commands | `planBuild`, returning a `StudioBuildJob` the language-neutral `BuildProcess` runs |
| creation of source/project files | `projectFiles`, given a `StudioProjectScaffold` |
| run/debug/Play integration | **language-neutral today, and stays so where it can be.** Play runs `cna-player` over the project's *data* (§6), which no language is involved in. Launching the project's own built executable is Phase 16/17 work and will ask the adapter, whose `planBuild` already names the directory it put one in |
| opening the project and source files in an external IDE | `StudioLanguageDescriptor::sourceFileExtensions` and `sourceDirectory` locate them (`STUDIO-15010`) |
| gameplay-component metadata | the files it is read from are `sourceDirectory` + `sourceFileExtensions`; the mechanism is `STUDIO-15001`, still open |
| generated code ownership | `generatedDirectory`, a subtree the tool owns outright |
| hand-written source ownership | `sourceDirectory`, which generation never writes into |
| package/export workflow | `exportStandalone` |
| standalone build verification | `standaloneBuildInstructions`, which is what `--export` prints and what CI runs |

### 13.4 What the C++ adapter owns, concretely

Everything under `include/CNA/Studio/Project/Cpp/` and `src/project/cpp/`: CMake discovery, the
configure and build command lines, the translation of a `StudioTargetProfile` into `-D` cache
entries, the generated `CMakeLists.txt` and `Source/Main.cpp`, the project-owned scene runtime that
travels inside an exported tree, and the standalone export itself. It reproduces exactly what
Studio did before the seam existed; introducing an abstraction and a behaviour change together is
how a regression becomes impossible to attribute.

### 13.5 How the boundary is enforced

Three guard tests, not prose:

| Guard | What it prevents |
|-------|------------------|
| `OnlyTheCppLanguageAdapterKnowsHowACppProjectIsBuilt` | Any file outside the adapter's two directories including one of its headers or naming one of its symbols |
| `NoStudioCodeBranchesOnWhichLanguageAProjectIsWrittenIn` | The `if (language == …)` chain, in the generic model |
| `TheLanguageSeamStillCarriesEveryBoundaryItWasIntroducedFor` | §13.3 and the interface drifting apart |

The rule is a **directory**, not a list of exempt files: a list has to be edited when a file is
added, which means it gets edited by whoever is adding the file that breaks it. There is exactly one
named exemption, `src/project/StudioBuiltInLanguages.cpp` — somewhere has to name the adapters a
build ships, and that file holds that one function and nothing else, so the exemption cannot quietly
come to cover something more.

### 13.6 Rejected alternatives

| Rejected | Why |
|----------|-----|
| **Leave it. C++ is the only language and may be the only one** | The cost of the seam is one interface with one implementation. The cost of not having it is discovering, when a binding is finally wanted, that the answer is spread across the Hub, the Build panel, the export command and the packaging workflow. The two costs are not comparable, and only one of them is paid later |
| **A plugin framework: discovery, manifests, dynamic registration** | Every part of that is machinery for a problem nobody has. There is one adapter, compiled in, listed in one function. A registration protocol before there is anything to register is a protocol designed against imagined requirements |
| **Speculative adapters for CNA's other bindings** | Writing an adapter for a binding whose actual contract has not been inspected produces a guess that later has to be *unpicked* rather than extended — and it would be the only implementation nobody could test. The seam's value is that adding one is an addition |
| **A `ProjectLanguage` enum in the generic model** | An enum is a branch waiting to be written, and the compiler encourages it: every `switch` over it with a `default` is a place a new language silently does the wrong thing. A string id resolved once to an adapter has no such site |
| **Put the seam at the build step only** | Building is the loudest boundary but not the only one, and the others are the ones that would have rotted quietly: creating a project's files, packaging it, locating its source. A seam around the build alone would have let the Project Hub learn what a `CMakeLists.txt` is, which is the failure this exists to prevent |
| **Generalise the toolchain path preference to a per-language map now** | Not earned. `StudioPreferences::cmakePath` is a persisted key with one language behind it; a map with one entry buys nothing and costs a format migration. Recorded as a known non-generic remainder on `STUDIO-02087` rather than done on speculation |
| **A visual scripting language as the second "binding"** | Out of scope by an existing decision (`ROADMAP-ARCHIVE.md`, *Deliberately not built*), and again by [ADR-001](ADR-001-SCOPE-REDUCTION.md). C++ first, and excellent, before anything else |

### 13.7 What this deliberately does not do

It does not make Studio multi-language. The language chooser in the Project Hub offers what the
registry holds, which today is C++ alone. It does not build an embedded IDE, add visual scripting,
or move any gameplay or runtime responsibility out of CNA or a binding and into Studio. It buys one
property and no others: **adding a CNA binding later is an addition, not a rewrite.**

---

## 14. Project creation

**Three contributors, and none of them knows about the others.**

```
template ──▶ scenes, assets, the starting world, the renderer and platform it was authored for
language ──▶ the build file, the entry point, the project-owned runtime
creation ──▶ the .cnaproject, the directory layout, and refusing before anything is written
```

That split is what §13 and `STUDIO-08005` are both for. A template carrying a `CMakeLists.txt`
would be a template secretly about C++, and there would be one copy of it per template to keep in
step; a language carrying a starting scene would be a language secretly about 3D.

**A template is data plus a file tree.** A directory holding a `template.json` and a `content/`
subtree, found on a search path — beside the executable for an installed Studio, and the source
tree baked in at configure time for a development build. Nothing about a template is compiled,
registered, or listed in a C++ table, and `STUDIO-08011`'s CTest cases are generated by globbing
the same directory, so a template added without touching code is a template CI creates and builds.

**A project Studio creates is buildable in place, not only after being exported.** `Scenes/` and
`Assets/` stay where the editor writes them and the generated build stages them beside the
executable, so the same directory is the authoring tree and the source tree — which is how every
other C++ project on the machine works. Export remains what it always was: a copy of the project
somewhere else, for shipping.

**Creation refuses before it writes, never during.** A creation that failed halfway would leave a
directory that is neither a project nor empty, and the user would be left working out which files
were theirs. Validation is a separate function with its own tests, creation calls it first and
stops, and the `.cnaproject` is written *last* — a directory with one in it is one the Hub lists as
a project.

**Content is copied byte for byte, UUIDs included.** Two projects created from one template share
their scene and entity ids, which is harmless — those ids are scoped to a scene — and it is what
makes creation reproducible. Generating fresh ids would make the same template produce a different
tree every time, which is a worse property than the one it fixes.

**Opening never refuses over what is wrong with a project.** A project whose startup scene is
missing, whose renderer no longer exists or whose language this build cannot author still opens,
and `STUDIO-08012`'s diagnostics say what is wrong and what to do about it. A broken project is
exactly the project somebody needs the editor for, and an editor that refuses to open it has
removed the only tool that could have fixed it.

---

## 15. The scope reduction

**On 2026-09-22 CNA Studio stopped being a general-purpose editor programme.** The decision, its
reasoning and its costs are [`ADR-001-SCOPE-REDUCTION.md`](ADR-001-SCOPE-REDUCTION.md); this
section records only what it means for the architecture.

**The invariant in §1 is unchanged** — it is the one thing the reduction did not touch, and the
reason it did not have to. A project authored in Studio was always an ordinary CNA project that
builds without Studio, so removing Studio features removes nothing from a user's project.

**What the architecture is now sized for.** The bounded Core workflow in
[`../plan.md`](../plan.md): create or open a project, manage assets, edit and save scenes,
manipulate objects, edit the modelled properties, play, build through the project's own CMake, read
the failure, recover, and hand off to an external IDE.

**Architectural consequences worth naming:**

- **The language seam (§13) stays and is not extended.** It exists so that a second CNA binding
  would be an addition rather than a rewrite; no second adapter is planned, and the open questions
  in §12 about speculative adapters are now answered by the scope decision rather than deferred.
- **No reflection system for project-defined C++ components will be added.** That was the largest
  new subsystem in §12's neighbourhood, and it is
  [out of active scope](ROADMAP-OUT-OF-SCOPE.md). The Inspector stays driven by the descriptor
  model it already has.
- **Process separation (§6) is final.** Nothing will embed the player's output in a Studio viewport
  or reload native code into a running game; both were the routes by which that separation would
  have been negotiated away.
- **The renderer and platform model (§2, §3, §4) is complete and is maintained, not grown.** New
  CNA renderer identities are absorbed by the catalogue, which is what the catalogue is for.
- **The plugin host stays; a plugin SDK does not arrive.** Loading plugins that add panels, menus,
  component types and importers continues to work and continues to be tested. It does not become a
  versioned public ABI.
- **A new guard test enforces the classification itself** —
  `EveryUnfinishedTaskIsClassifiedExactlyOnceByTheScopeReduction` in `ArchitectureGuardTests.cpp`
  fails if an unfinished task stops being classified, is classified twice, or names nothing. It is
  listed in §10's table.

---

## 16. Compatibility, user files and baselines

Three things a maintainer reaches for that are decided rather than open. Each is stated fully in
[`ADR-002-THE-FOUR-SILENT-QUESTIONS.md`](ADR-002-THE-FOUR-SILENT-QUESTIONS.md), which `plan.md`
`CORE-08` exists to have written; this section is the pointer from where the question gets asked.

**There is no compatibility shim for the renamed public API, and none is owed.** No `CNA::Editor`
alias, no `cna-editor` target alias, no transitional header. The repository installs no headers,
exports no CMake package, publishes no release and carries no tag, so no consumer can be depending
on the old names. The one surface that has ever had a version boundary is the plugin C ABI, and it
already has one: `kStudioPluginApiVersion`, matched exactly before a plugin is loaded.
`LegacyEditorIdentifiersSurviveOnlyInHistoricalRecords` fails if a legacy identifier reappears.

**User files live under `cna-studio`, and nothing is migrated from the prototype's `cna-editor`
directories.** `getStudioConfigDirectory()` and `getStudioStateDirectory()` resolve both from the
environment (§ `CNA/Studio/Core/UserPaths.hpp`). The prototype's layout and recovery formats are
unreadable by today's code and the prototype was never distributed, so a migration would be an
unexercisable branch running on every start-up for data belonging to nobody.
`StudioUserDirectoriesAreStudioNamedAndMigrateNothing` holds both properties.

**What the editor costs is in [STATUS](STATUS.md)**: at rest, while typing, while scrolling. `CnaStudioEditor_code`
prints the time of a frame each time it runs, and `CnaStudioEditor_editing` checks that an idle editor rests.
