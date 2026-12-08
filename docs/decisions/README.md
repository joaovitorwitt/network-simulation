# Architecture decision records

Short records of architectural decisions: the context, what was decided, and the
consequences. They describe the **current direction**, not permanent rules — the project
is in an early phase and any of them can change. While things are still moving, it is
fine to edit a record directly; once the project stabilizes, prefer writing a new record
that supersedes the old one, so the history of *why* is kept.

| # | Decision | Status |
|---|---|---|
| [0001](0001-separate-core-from-presentation.md) | Separate the simulation core from the presentation layer | Accepted, partly superseded by 0004 |
| [0002](0002-cpp20-cmake-toolchain.md) | C++20 with CMake presets, Ninja and pinned FetchContent dependencies | Accepted |
| [0003](0003-deterministic-simulation.md) | The simulation is deterministic across platforms | Accepted |
| [0004](0004-network-design-and-learning-tool.md) | network-simulation is a network design and learning tool, not a game | Accepted |
| [0006](0006-cpp20-c-like-subset-without-exceptions.md) | C++20 written as a C-like subset, without exceptions | Accepted |

## Template

```markdown
# NNNN. Title

- Status: Proposed | Accepted | Superseded by NNNN
- Date: YYYY-MM-DD

## Context
## Decision
## Consequences
```
