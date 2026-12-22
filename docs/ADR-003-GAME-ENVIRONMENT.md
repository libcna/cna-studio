# ADR-003: Studio becomes an environment for making games

**Date:** 2026-12-22. **Status:** accepted. Supersedes ADR-001 for everything after 1.0.

ADR-001 cut Studio down to a companion for CNA applications and declared it complete at 1.0.0, in
maintenance, with code written in an external editor. That was right for that product and stays as
its record. `plan.md`, `HANDOFF.md`, `NEXT.md` and the roadmaps describe it and are not a backlog for
what follows.

The new goal: create a project, build its world visually, attach a small C++ behaviour written in
Studio, tune it in the Inspector, play, and ship the game without Studio. Three parts, each testable
alone:

1. **Editor**, on CNAUI. Keeps working when the user's code does not compile or their game crashes.
2. **Gameplay runtime**, `gameplay/`. Never links the editor. Owns the one interpretation of a scene
   that the editor's view, Play and the shipped game share.
3. **The user's project.** Owns its CMake files, sources, scenes and assets. The user's code runs only
   in the project's own executable, never in Studio's process.

Decisions that follow:

- The runtime's core does not include CNA, so lifecycle, ordering and coordinates are tested without a
  device. Rendering and audio are a layer on CNA Engine, not a second renderer.
- A component is declared once, in C++. The build writes `components.json`; Studio reads that file. It
  neither parses headers nor loads user binaries.
- A code change restarts the game. Hot reload is deferred.
- Documents keep their formats. A new meaning gets a new version, and what a build does not know it
  keeps. See `COORDINATES.md` for the first case.
- Out of the first release: shader graphs, visual scripting, terrain, a general IDE.

The repository continues the history of `cna-studio/` in cna-cemetery (last commit there
`96adc9763921`), which stays as it is.
