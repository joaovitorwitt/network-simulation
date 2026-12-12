# 0009. Discrete-event simulation with separate Edit and Run modes

- Status: Accepted
- Date: 2026-12-12

## Context

The core must be deterministic ([0003](0003-deterministic-simulation.md)) and a user must be
able to watch events that last nanoseconds. Two questions: how time advances, and whether the
network can be edited while it runs.

## Decision

**Time and events**

- The simulation is **event-driven**: the clock jumps from one event to the next. It does not
  advance in fixed steps.
- Time is an **unsigned 64-bit count of nanoseconds** since the start of the run. One byte takes
  800, 80 or 8 ns at 10, 100 or 1000 Mb/s, all exact integers, so links offer only those speeds.
- Events are ordered by **(time, insertion number)**: events at the same instant run in the order
  they were scheduled, on every platform.
- Links are full duplex and point to point. A frame of `n` buffer bytes arrives, whole, after
  `n + 12` byte times (preamble, start delimiter and FCS included) plus the propagation delay. The
  sender is busy for `n + 24` byte times, because of the interframe gap
  ([0008](0008-packets-are-real-bytes.md)). Devices act only on whole frames (store and forward).
- Frames that find the sender busy wait in a finite first-in, first-out queue; when it is full, the
  new frame is dropped.
- Each call that advances the simulation takes an **event budget**. When it runs out, the call
  returns and says so, so a broadcast storm cannot freeze the program.

**Edit and Run modes**

- Running copies the design and starts from time zero with empty tables. Stopping discards the
  run. The design cannot change during a run.
- What a user does during a run (such as a ping) is a **command** with a simulated time. The same
  design, seed and commands give the same run.
- The editor chooses how fast simulated time passes on screen; that speed never affects results.

Rejected: editing while running, as Packet Tracer allows. It is more fluid, but every possible
edit needs defined behavior for frames in flight, tables and timers.

## Consequences

- Runs can be replayed and compared with stored files.
- Showing a frame in flight needs its start and end times, so the core records them.
- 10 Gb/s links (0.8 ns per byte) would need a finer clock. Adding them means revisiting this.
- The engine's `FixedTimestep` is not used to advance the simulation.
