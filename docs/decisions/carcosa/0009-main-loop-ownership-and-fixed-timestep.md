# ADR-0009: Main loop: game-owned building blocks first, fixed timestep

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Every game runs one loop, many times per second: read input, advance the world, draw a frame.
Milestone M2 (the `platform` module) has to decide two things about that loop:

1. **Who owns it.** Does the game write the `while` loop itself and call engine functions
   (the engine is a *library*), or does the engine run the loop and call the game's functions
   (the engine is a *framework*)?
2. **How time advances.** Each pass, the world moves forward by some amount of time, the
   *timestep* (`dt`). Is `dt` the real duration of the last frame (variable), or always the same
   value (fixed)?

Constraints:

- The owner wants to understand every part of the engine, so hidden control flow has a cost.
- network-simulation is a puzzle game whose rules (packet arrival, queue overflow, timeouts)
  must give the same result every time, so a puzzle solved on one machine stays solved on
  another. Replays and exact unit tests of the simulation are valuable.
- A web build (Emscripten) is planned. Browsers do not allow an endless loop: they call the
  program once per frame (`emscripten_set_main_loop` or `requestAnimationFrame`).
- `core` already has a monotonic `Stopwatch` (ADR-0008) to measure frame time.

## Options considered

### 1. Who owns the loop

#### Option 1A: the game owns the loop (library)

The game writes `main()` and the loop, calling `create_window`, `poll_events`, `present`, ...

- Pros: nothing is hidden; the loop can be read top to bottom, stepped through in a debugger and
  reordered; matches the C-like style of plain functions; a game can do unusual things (redraw
  only when something changes, a loading screen with its own loop) without asking the engine.
- Cons: every game repeats the same setup and loop code; each game can get the timing wrong in
  its own way; the web port needs each game's loop restructured.

#### Option 1B: the engine owns the loop (framework)

The game passes callbacks (`update`, `draw`) to `carcosa::run()`, which runs the loop.

- Pros: games are shorter; the timing logic is written once; the web port is handled inside the
  engine, so game code does not change; debug UI and profiling hook into one place.
- Cons: control flow is hidden ("who calls my function?"); anything unusual needs an engine
  option; the engine makes decisions on the game's behalf.

#### Option 1C: both, building blocks first, optional `run()` later

The building blocks of 1A are the public API; `carcosa::run()` is a thin layer built on them,
added later.

- Pros: the visibility of 1A while learning; the convenience and web support of 1B when needed;
  a game that outgrows `run()` falls back to the same building blocks instead of fighting the
  engine.
- Cons: two ways to write a game, both to document and test; the web-port benefit only applies to
  games that use `run()`.

### 2. How time advances

#### Option 2A: variable timestep

`update(dt)` receives the measured duration of the last frame.

- Pros: simplest loop (one update per frame); motion is as smooth as the frame rate.
- Cons: results depend on the frame rate, because floating-point arithmetic over different step
  sizes gives different results; a slow frame produces a large `dt`, which can make fast objects
  pass through things ("tunneling") and timers skip events; not reproducible, so no replays and no
  exact simulation tests.

#### Option 2B: fixed timestep with an accumulator

The world always advances in steps of exactly 1/60 s. Each frame adds the measured time to an
accumulator and runs as many fixed steps as fit; the remainder carries over to the next frame.
Drawing happens once per frame.

- Pros: deterministic: the same inputs give the same sequence of states, which enables replays,
  exact unit tests ("after 600 steps the packet is at the router") and fair puzzles; stable, since
  steps are never large.
- Cons: a slightly more complex loop; on displays faster than 60 Hz some frames redraw an
  unchanged world, so motion can look slightly less smooth; if one step takes longer than 1/60 s
  to compute, the game falls further behind every frame (the "spiral of death") unless the number
  of steps per frame is capped.

#### Option 2C: fixed timestep with interpolation

As 2B, but drawing blends each object between its previous and current state by how far the
accumulator is into the next step.

- Pros: everything 2B gives, plus smooth motion at any refresh rate.
- Cons: every moving object must keep its previous state; rendering code becomes more involved;
  not needed before there is motion worth smoothing.

#### Option 2D: clamped variable timestep

As 2A, but `dt` is capped (for example at 0.05 s).

- Pros: almost as simple as 2A; avoids the worst spikes.
- Cons: still depends on the frame rate, so still not reproducible.

## Decision

- **Loop ownership: option 1C, in order.** M2 delivers the building blocks (window, events,
  input state, presenting a frame) as plain functions, and `hello_window` uses them in its own
  visible loop. `carcosa::run()` is added later, built only on those public building blocks, when
  a second game or the web build makes the repeated loop code worth removing.
- **Timestep: option 2B.** The simulation advances in fixed steps of **1/60 s**, drawing happens
  once per frame, and catch-up is capped. Interpolation (option 2C) can be added later without
  changing game rules.
- The accumulator logic is a small, tested helper in `core` (no SDL needed), next to
  `Stopwatch`, so games and the future `run()` share one implementation:
  - The accumulator is kept in **integer nanoseconds**, so no rounding error builds up over a long
    session. The step is 16'666'667 ns, which is 1/60 s rounded to the nearest nanosecond.
  - Each frame, the helper is given the measured frame time and returns how many steps to run.
  - **At most 5 steps per frame.** Time beyond that is dropped, so after a long pause (a
    breakpoint, a dragged window) the game slows down briefly instead of freezing to catch up.
  - The game calls `update` with the constant step in seconds (`to_seconds(timestep.step)`,
    about 1/60 s), never with a measured duration.
  - The fraction of a step left in the accumulator is available for later interpolation.

## Consequences

- Game code is written as "advance the world by one step", which is easy to test: a test calls the
  update function N times without any clock or window.
- The world changes at most 60 times per second. On 120/144 Hz displays, frames between steps
  redraw the same state until interpolation is added.
- Determinism has limits. A fixed timestep gives the same results for the same build on the same
  kind of machine. Different compilers or optimization flags can still round floating-point
  operations differently, so bit-identical results *across platforms* are not guaranteed.
  Game rules that must match everywhere (network-simulation's packet timings) should count time in
  integer steps (ticks), not in accumulated `f64` seconds.
- Input is read once per frame, but a frame may run zero, one or several steps. Games must treat
  input as state ("is the key down now?") or as events queued for the next step, not as something
  that happens exactly once per `update`.
- The step length and the catch-up cap are constants for now. They become parameters if a game
  needs a different rate (for example a physics-heavy game running at 120 Hz).

## Revisit when

- Motion on high-refresh displays looks noticeably jerky (add interpolation, option 2C).
- The web build starts, or a second game repeats the same loop code (add `carcosa::run()`).
- A game needs a different simulation rate (make the step configurable).
- A feature needs bit-identical results across platforms (lockstep multiplayer, cross-platform
  replays): consider fixed-point arithmetic or strict floating-point settings.
