# Project overview

## What it is

A program for designing computer networks and learning how they work: SolidWorks or
AutoCAD, but for networks. The user builds a network in an editor (wiring hosts, switches
and routers, assigning IP addresses, configuring routes and services), runs it, and
inspects what happens: an ARP exchange, a TCP handshake, a DNS lookup, a routing loop.
The simulation follows Kurose and Ross, *Computer Networking: A Top-Down Approach*, and
other sources, so what the user sees matches what the textbook teaches. The tool may have
game-like elements (guided exercises, challenges), but it is not a game. See
[decisions/0004](decisions/0004-network-design-and-learning-tool.md).

The key promise is **realism**: frames and packets in the tool are the real protocol
structures, and what happens on a simulated wire should match what Wireshark would show
on a real one.

## Structure

```
              ┌──────────────────────────────┐
              │  apps/designer (design tool) │
              └──────┬───────────────┬───────┘
                     │ depends on    │
                     ▼               │
                  ┌──────────────┐   │
                  │  design      │   │
                  │netsim_design │   │
                  └──────┬───────┘   │
                         ▼           ▼
┌──────────────┐  ┌──────────────┐  ┌──────────────────────────────┐
│ apps/cli     │─►│  core        │  │  engine (engine::<module>)   │
│ (terminal)   │  │  netsim_core │  │  core, math, platform (SDL3),│
└──────────────┘  └──────────────┘  │  render (OpenGL 3.3),        │
                         ▲          │  debug_ui (Dear ImGui), data │
                         │          └──────────────────────────────┘
        tests/ (Catch2): netsim_tests, design_tests, engine_tests,
                         and a smoke test of netsim-designer
```

- **core** — the simulation itself, as a C++20 static library with no graphics or
  platform code. Everything else is a client of it. It is **deterministic**: the same
  input and the same random seed always produce the same result, which makes scenarios
  reproducible, bugs replayable and tests reliable.
- **design** (`netsim::design`) — the design document: a `NetworkConfig` from the core
  plus what only the diagram needs (where each device is drawn), and the operations that
  edit it (add a host, connect two devices, remove a link...). Every change goes through
  these operations, so editor logic is tested without a window and undo has one place to
  record changes. It depends only on the core for now; reading and writing design files
  as JSON will add `engine::data`
  ([decisions/0010](decisions/0010-design-documents-and-library-layout.md)).
- **apps/cli** — a terminal front end. Today it only prints the version; later it will
  run scenarios and dump traffic, which is the fastest way to inspect the simulation
  without the graphical tool.
- **engine** — the foundation of the graphical tool: windows and input (SDL3), 2D
  drawing and text (OpenGL 3.3, stb_truetype), developer UI (Dear ImGui), JSON and PNG
  files (yyjson, stb_image). Copied once from carcosa v0.1.0 and owned here since
  ([decisions/0005](decisions/0005-one-time-copy-of-the-carcosa-engine.md)). Each module is
  a static library `engine::<module>`; their design is explained in
  [decisions/carcosa/](decisions/carcosa/).
- **tests** — Catch2 unit tests: `netsim_tests` for the core, `design_tests` for the
  design document, `engine_tests` for the engine (headless: CI has no GPU), and a
  CTest smoke test that starts `netsim-designer --smoke-test`.
- **apps/designer** (`netsim-designer`) — the design tool: editor, inspectors and
  diagrams, built on the engine and the core, for desktop and, after version 1, for the browser via
  Emscripten ([decisions/0011](decisions/0011-editor-interface-with-dear-imgui.md),
  [decisions/0013](decisions/0013-web-editor-after-version-1.md)). Today it opens a window
  with a menu bar, a status bar and three empty panels (Diagram, Properties, Frames)
  docked like an IDE; `--smoke-test` starts it without a screen, for CI.

The dependency direction is one-way: nothing in `core/` may include or link anything from
the engine or the presentation layer. See [decisions/0001](decisions/0001-separate-core-from-presentation.md).

## Status

Early phase: repository, toolchain and engine foundation in place; the core carries
Ethernet frames across links, and the design document can be edited from code; the
design tool opens its window, with empty panels. The scope and order of work for version 1
are in the [roadmap](roadmap.md). The structure and plans described in these docs are the
current direction and are expected to evolve.
