# ADR-0004: Module structure and dependency rules

- **Status:** Proposed
- **Date:** 2026-11-26

## Context

The engine serves several games with different needs (a 2D puzzle game, later a 3D narrative
game). Games should use only the parts they need, and the code must stay understandable as it
grows. Without explicit rules, modules tend to depend on each other in circles.

## Options considered

- **One monolithic library:** simplest build. Cons: everything depends on everything; games link
  code they do not use; hard to test pieces in isolation.
- **Separate modules with explicit dependency rules:** each module is its own CMake library.
  Cons: more CMake files; rules must be documented and kept.

## Decision

Separate modules, each a static CMake library named `carcosa_<module>` with the alias
`carcosa::<module>`:

| Module | Purpose | Status |
|---|---|---|
| core | types, asserts, logging, memory, time, files | started |
| math | vectors, matrices, geometry | started |
| platform | windows, input, events (SDL3) | started |
| render | rendering interface + OpenGL backend | started |
| text | font loading and text rendering (stb_truetype) | when needed |
| audio | sound playback | when needed |
| debug_ui | developer tools (Dear ImGui) | started |
| physics | collision and dynamics | when a game needs it |

Plus `samples/` (small programs that exercise modules) and `tests/` (automated tests).

Dependency rules:

```mermaid
graph TD
    math --> core
    platform --> core
    render --> core
    render --> math
    render --> platform
    text --> render
    audio --> core
    audio --> platform
    debug_ui --> render
    physics --> core
    physics --> math
```

- `core` depends on nothing in the engine.
- **`math` and `physics` never depend on `platform` or `render`.** They must stay pure, testable
  and usable on any platform.
- Physics exposes a **debug-draw interface** that `render` implements (dependency inversion): physics
  says *what* to draw, render decides *how*.

Outside the engine:

- The **Steamworks SDK** lives in the games, not here.
- **network-simulation's simulation core** stays in its own repository.

How games consume carcosa:

- Through CMake `FetchContent`, pinned to a Git tag of this repository.
- To develop a game and the engine at the same time, configure the game with
  `-DFETCHCONTENT_SOURCE_DIR_CARCOSA=<path to local carcosa checkout>`; CMake then uses the local
  folder instead of downloading.

## Consequences

- Each module has its own `CMakeLists.txt`; the dependency graph above is enforced by which
  libraries each target links.
- Tests and samples are off by default when carcosa is consumed by a game (ADR-0002).
- The diagram must be updated whenever a module or a dependency is added.

## Revisit when

- A rule blocks a real need (for example, a module that genuinely needs two forbidden dependencies).
