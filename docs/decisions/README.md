# Architecture decision records

Short records of architectural decisions: the context, what was decided, and the
consequences. They describe the **current direction**, not permanent rules — the project
is in an early phase and any of them can change. While things are still moving, it is
fine to edit a record directly; once the project stabilizes, prefer writing a new record
that supersedes the old one, so the history of *why* is kept.

| # | Decision | Status |
|---|---|---|
| [0001](0001-separate-core-from-presentation.md) | Separate the simulation core from the presentation layer | Accepted, partly superseded by 0004 |
| [0002](0002-cpp20-cmake-toolchain.md) | C++20 with CMake presets, Ninja and pinned FetchContent dependencies | Accepted, amended by 0005 and 0006 |
| [0003](0003-deterministic-simulation.md) | The simulation is deterministic across platforms | Accepted |
| [0004](0004-network-design-and-learning-tool.md) | network-simulation is a network design and learning tool, not a game | Accepted |
| [0005](0005-one-time-copy-of-the-carcosa-engine.md) | One-time copy of the carcosa engine | Accepted |
| [0006](0006-cpp20-c-like-subset-without-exceptions.md) | C++20 written as a C-like subset, without exceptions | Accepted |

[carcosa/](carcosa/) holds carcosa's records 0001–0015, copied unchanged with the engine
code from carcosa v0.1.0 ([0005](0005-one-time-copy-of-the-carcosa-engine.md)). They explain
why the engine in `engine/` looks the way it does; their numbers are carcosa's, not ours
(code comments cite them as "carcosa ADR-NNNN"). New decisions go here, not there.

## Template

```markdown
# NNNN. Title

- Status: Proposed | Accepted | Superseded by NNNN
- Date: YYYY-MM-DD

## Context
## Decision
## Consequences
```
