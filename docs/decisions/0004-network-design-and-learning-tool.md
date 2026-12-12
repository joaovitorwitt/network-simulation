# 0004. network-simulation is a network design and learning tool, not a game

- Status: Accepted
- Date: 2026-12-07
- Supersedes: the game and Steam parts of [0001](0001-separate-core-from-presentation.md)

## Context

The project started as a puzzle game about computer networks, in the spirit of Turing
Complete and Zachtronics games, to ship on Steam. In December 2026 the owner changed its
direction:

- network-simulation becomes a program in the style of SolidWorks or AutoCAD, but for
  computer networks: a tool for **learning** how networks work and for **designing** them.
- Its simulation follows Kurose and Ross, *Computer Networking: A Top-Down Approach*, plus
  other sources (RFCs, vendor documentation).
- It may keep game-like elements inside the simulation (guided exercises, challenges,
  visual feedback), but it is not a game and is not built around levels.
- The stack stays the same: C++20 written as a C-like subset, CMake presets, SDL3,
  OpenGL 3.3, Dear ImGui, yyjson, stb and Catch2.

The same decision turned the sibling project carcosa, until then a game engine meant to be
shared, into a horror game. The two projects must be independent of each other.

## Decision

- network-simulation is a **network design and learning tool**. Its users build a network
  in an editor (devices, links, addresses, routes, services), run it, and inspect what
  happens at every layer.
- **Protocol realism stays the main differentiator:** frames and packets are the real
  protocol structures, and what happens on a simulated wire must match what Wireshark
  would show on a real one.
- The split from [0001](0001-separate-core-from-presentation.md) stays: a deterministic
  simulation core with no graphics, and a presentation layer on top of it. The
  presentation layer is now a desktop design tool (docking panels, property editors,
  undo and redo, document files, precise drawing of diagrams), not a game.
- Steam and Steamworks are no longer part of the plan. A browser build with Emscripten
  stays a goal, because it suits a learning tool.
- The presentation layer starts from a one-time copy of carcosa's engine code, recorded
  in [0005](0005-one-time-copy-of-the-carcosa-engine.md).

## Consequences

- Docs and code stop talking about levels, players and puzzles; they talk about
  documents (network designs), users and scenarios.
- Determinism ([0003](0003-deterministic-simulation.md)) still matters: a scenario must
  replay the same way for a student, in a test and in a bug report.
- Teaching material follows the layers of Kurose and Ross, top-down: application,
  transport, network, link. The order in which protocols are implemented can follow the
  same outline or start from the link layer, whichever makes the simulator testable
  sooner; [0007](0007-build-protocols-from-the-link-layer-up.md) chose the link layer.
- Game-like elements, if any are added, live in the presentation layer or in scenario
  files, never as special cases inside the protocol code.
