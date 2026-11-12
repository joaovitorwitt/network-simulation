# Project overview

## What it is

A puzzle game about computer networks. Each level gives the player a network that must
be built or repaired — wiring hosts and switches, assigning IP addresses, configuring
routes, fixing a broken ARP table, getting a TCP handshake or a DNS lookup to complete.
The player learns how the Internet actually works by making it work.

The key promise is **realism**: frames and packets in the game are the real protocol
structures, and what happens on a simulated wire should match what Wireshark would show
on a real one.

## Structure

```
              ┌──────────────────────────────┐
              │  Presentation (future)       │
              │  SDL3 engine, renderer,      │
              │  Dear ImGui tools, Steamworks│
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
  input and the same random seed always produce the same result, which makes levels
  reproducible, bugs replayable and tests reliable.
- **apps/cli** — a terminal front end. Today it only prints the version; later it will
  run scenarios and dump traffic, which is the fastest way to inspect the simulation
  without a game UI.
- **tests** — Catch2 unit tests for the core.
- **Presentation layer** (not started) — the game: its own 2D engine on SDL3, built for
  desktop (Steam) and for the browser via Emscripten.

The dependency direction is one-way: nothing in `core/` may include or link anything from
the presentation layer. See [decisions/0001](decisions/0001-separate-core-from-presentation.md).

## Status

Early phase: repository and toolchain set up, simulation not started. The structure and
plans described in these docs are the current direction and are expected to evolve.
