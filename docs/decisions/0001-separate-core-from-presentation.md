# 0001. Separate the simulation core from the presentation layer

- Status: Accepted; the game and Steam parts are superseded by [0004](0004-network-design-and-learning-tool.md)
- Date: 2026-11-11

> Note (2026-12-07): the project is no longer a game; see
> [0004](0004-network-design-and-learning-tool.md). The core/presentation split below still
> holds; read "game" as "the design tool".

## Context

The project is a game, but its value is the correctness of the network simulation. The
game will need a window, a renderer, input, audio, Steam integration and a browser build;
none of that is needed to decide what an ARP request or a TCP segment does.

## Decision

Split the code in two:

1. **core** (`netsim_core`): pure C++20 library with the whole simulation. No window,
   graphics, engine or platform APIs.
2. **Presentation** (future): own 2D engine on SDL3, own renderer, Dear ImGui for internal
   tools, Steamworks SDK; also built for WebAssembly with Emscripten.

The core never depends on the presentation layer. Frontends (CLI, tests, game) depend on
the core.

## Consequences

- The simulation can be developed and tested entirely from the terminal, before any
  graphics work.
- The core compiles anywhere a C++20 compiler exists, which keeps the Emscripten build
  simple.
- The core must expose enough state (events, packets, device state) for a UI to draw it,
  without knowing how it is drawn.
