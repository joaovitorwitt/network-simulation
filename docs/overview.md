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
              │  Design tool (future app)    │
              └──────┬───────────────┬───────┘
                     │ depends on    │
                     ▼               ▼
┌──────────────┐  ┌──────────────┐  ┌──────────────────────────────┐
│ apps/cli     │─►│  core        │  │  engine (engine::<module>)   │
│ (terminal)   │  │  netsim_core │  │  core, math, platform (SDL3),│
└──────────────┘  └──────────────┘  │  render (OpenGL 3.3),        │
                         ▲          │  debug_ui (Dear ImGui), data │
                         │          └──────────────────────────────┘
              tests/ (Catch2): netsim_tests, engine_tests
```

- **core** — the simulation itself, as a C++20 static library with no graphics or
  platform code. Everything else is a client of it. It is **deterministic**: the same
  input and the same random seed always produce the same result, which makes scenarios
  reproducible, bugs replayable and tests reliable.
- **apps/cli** — a terminal front end. Today it only prints the version; later it will
  run scenarios and dump traffic, which is the fastest way to inspect the simulation
  without the graphical tool.
- **engine** — the foundation of the graphical tool: windows and input (SDL3), 2D
  drawing and text (OpenGL 3.3, stb_truetype), developer UI (Dear ImGui), JSON and PNG
  files (yyjson, stb_image). Copied once from carcosa v0.1.0 and owned here since
  ([decisions/0005](decisions/0005-one-time-copy-of-the-carcosa-engine.md)). Each module is
  a static library `engine::<module>`; their design is explained in
  [decisions/carcosa/](decisions/carcosa/).
- **tests** — Catch2 unit tests: `netsim_tests` for the core, `engine_tests` for the
  engine (headless: CI has no GPU).
- **Design tool** (not started) — the application: editor, inspectors and diagrams,
  built on the engine and the core, for desktop and for the browser via Emscripten.

The dependency direction is one-way: nothing in `core/` may include or link anything from
the engine or the presentation layer. See [decisions/0001](decisions/0001-separate-core-from-presentation.md).

## Status

Early phase: repository, toolchain and engine foundation in place; simulation and design
tool not started. The scope and order of work for version 1 are in the
[roadmap](roadmap.md). The structure and plans described in these docs are the current
direction and are expected to evolve.
