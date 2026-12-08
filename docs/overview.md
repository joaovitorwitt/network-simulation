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
              │  Presentation (future)       │
              │  design tool: SDL3, OpenGL,  │
              │  Dear ImGui                  │
              └──────────────┬───────────────┘
                             │ depends on
┌──────────────┐             ▼
│ apps/cli     │──────► ┌──────────────┐ ◄────── tests/ (Catch2)
│ (terminal)   │        │  core        │
└──────────────┘        │  netsim_core │
                        └──────────────┘
```

- **core** — the simulation itself, as a C++20 static library with no graphics or
  platform code. Everything else is a client of it. It is **deterministic**: the same
  input and the same random seed always produce the same result, which makes scenarios
  reproducible, bugs replayable and tests reliable.
- **apps/cli** — a terminal front end. Today it only prints the version; later it will
  run scenarios and dump traffic, which is the fastest way to inspect the simulation
  without the graphical tool.
- **tests** — Catch2 unit tests for the core.
- **Presentation layer** (not started) — the design tool: editor, inspectors and
  diagrams on SDL3, OpenGL 3.3 and Dear ImGui, built for desktop and for the browser via
  Emscripten.

The dependency direction is one-way: nothing in `core/` may include or link anything from
the presentation layer. See [decisions/0001](decisions/0001-separate-core-from-presentation.md).

## Status

Early phase: repository and toolchain set up, simulation not started. The structure and
plans described in these docs are the current direction and are expected to evolve.
