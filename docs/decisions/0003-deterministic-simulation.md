# 0003. The simulation is deterministic across platforms

- Status: Accepted
- Date: 2026-11-11

## Context

Puzzle levels must behave the same for every player; solutions may be validated or
replayed; bugs must be reproducible from a seed; tests must not be flaky. Being
deterministic on one machine is easy, but the game runs on Windows (MSVC), Linux and the
browser (Clang/Emscripten), and several standard C++ facilities produce different results
on different standard libraries.

## Decision

Same input + same seed => same result, bit for bit, on every supported platform.
To get there the core follows these rules:

- **Randomness** comes only from a PRNG implemented in the project, seeded explicitly.
  `std::uniform_int_distribution` and friends are not used: their output is not
  specified by the standard and differs between MSVC, libstdc++ and libc++. `rand()` is
  not used.
- **Iteration order** never affects results: no logic depends on the order of
  `std::unordered_map`/`std::unordered_set`, or on pointer/address values.
- **Time** is a discrete simulated clock (integer ticks), never the wall clock.
- **Floating point** is avoided in simulation state; network protocols are integer-based
  anyway.
- No threads inside a simulation step unless their results are merged in a fixed order.

## Consequences

- A "golden" test can run a scenario and compare its output (e.g. a packet capture) to a
  stored file, on every CI platform.
- Some convenience is lost (no `<random>` distributions), in exchange for reproducibility.
