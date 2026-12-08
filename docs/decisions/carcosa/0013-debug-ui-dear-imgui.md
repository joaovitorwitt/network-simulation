# ADR-0013: Debug UI: Dear ImGui with its official SDL3 and OpenGL backends

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Milestone M5 adds developer tools: windows with sliders, checkboxes and readouts to inspect and
tweak a running game (simulation speed, camera, frame time) without building a real UI. Dear
ImGui is the standard library for this in game development: the code describes the UI every frame
("immediate mode"), so adding a slider is one line.

ImGui needs two *backends*: one feeds it input (mouse, keyboard, text, clipboard), one draws the
triangles it produces. Questions: how to obtain ImGui, which backends, whether the tools exist in
release builds, and whether to add the Tracy profiler now.

Constraints: `platform` hides SDL from games, with an engine-only escape hatch,
`sdl_access.hpp` (ADR-0010); `render` uses glad as its OpenGL loader (ADR-0011); engine code has
no exceptions (ADR-0001), and ImGui does not use them.

## Options considered

### 1. Obtaining ImGui

- **FetchContent of a release archive, pinned by SHA256.** Pros: same as SDL3 and Catch2 (ADR-0002);
  updating is changing one version and hash. Cons: ImGui has no CMake build, so we define its
  target ourselves.
- **Vendored sources in `third_party/`.** Pros: no download. Cons: about 15 files to copy and keep
  in sync by hand.
- **Branch:** the normal release, or the *docking* branch (windows that dock together like an IDE,
  useful for a future editor). The docking branch is updated together with releases, so switching
  later changes only the download.

### 2. Backends

- **A. ImGui's official `imgui_impl_sdl3` and `imgui_impl_opengl3`.** Pros: maintained by ImGui's
  author and used by thousands of projects; handle clipboard, mouse cursors, text input, high-DPI
  and GL state saving. Cons: they need raw SDL events, so the platform must expose them to engine
  modules.
- **B. Our own backends on `Input` and `Renderer2D`.** Pros: consistent with carcosa's API;
  educational. Cons: `Renderer2D` lacks clipping rectangles (scissor) and 16-bit index batches
  that ImGui needs; text input, cursors and clipboard would all be re-implemented.

### 3. Release builds

- **Built by default; the game decides when to show it** (for example a toggle key). Pros: the
  tools are available while chasing release-only problems and in playtests. Cons: shipped
  executables are slightly larger (ImGui is roughly 1 MB of code).
- **Compiled out of release builds.** Pros: nothing extra ships. Cons: no tools exactly when a
  release-only bug appears.
- In both cases a CMake option (`CARCOSA_BUILD_DEBUG_UI`) lets a game leave the module out.

### 4. Tracy profiler

- **Now.** Pros: ready when needed. Cons: a viewer application to install and a network
  connection, for frames that currently do almost nothing.
- **Later**, when there is a performance question to answer. Pros: no cost until it pays off.
  Cons: none significant; adding it later is self-contained.

## Decision

- **ImGui by FetchContent**, normal release, pinned by hash; a `carcosa_imgui` CMake target builds
  its core files and the two backends as third-party code (no carcosa warning flags, `SYSTEM`
  includes).
- **Official backends (option A).** `imgui_impl_opengl3` uses glad
  (`IMGUI_IMPL_OPENGL_LOADER_CUSTOM`), so there is one OpenGL loader in the program.
- **Event hook:** `sdl_access.hpp` gains `set_sdl_event_hook(platform, hook, user_data)`.
  `poll_events` passes every SDL event to the hook before translating it into `Input`. Only
  engine modules use it (the debug UI); games never see SDL events.
- **Input capture:** `debug_ui::wants_mouse()` and `wants_keyboard()` report whether ImGui is
  using the input this frame, so a click on a slider does not also act on the game.
- **New module `carcosa::debug_ui`** (depends on core, platform, render): `init_debug_ui`
  returns a move-only owner; `begin_debug_ui_frame` / `end_debug_ui_frame` bracket ImGui calls.
  Game code calls ImGui functions directly (`ImGui::SliderFloat(...)`); wrapping ImGui's large API
  would add nothing. Built by default (`CARCOSA_BUILD_DEBUG_UI=ON`), present in release builds.
- **Tracy later**, recorded in the roadmap's maintenance backlog.

## Consequences

- Games include `imgui.h` in their debug code. This is the one third-party header games use
  directly; it is a deliberate exception to "games only see carcosa types" (ADR-0010), because
  ImGui *is* the API.
- ImGui changes OpenGL state while drawing; its backend restores what it changed, so it can be
  drawn after the game's own rendering in the same frame.
- CI builds and compiles everything, but drawing the UI is verified by running the samples, as for
  the rest of rendering (ADR-0011).

## Revisit when

- An in-game editor needs dockable windows (switch to the docking branch).
- A performance problem needs measuring (add Tracy).
- Release builds must be smaller (compile the debug UI out of release).
