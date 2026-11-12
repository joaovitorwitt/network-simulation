# Architecture decision records

Short records of architectural decisions: the context, what was decided, and the
consequences. Records are not edited after they are accepted; a later record supersedes
an earlier one instead.

| # | Decision | Status |
|---|---|---|
| [0001](0001-separate-core-from-presentation.md) | Separate the simulation core from the presentation layer | Accepted |
| [0002](0002-cpp20-cmake-toolchain.md) | C++20 with CMake presets, Ninja and pinned FetchContent dependencies | Accepted |
| [0003](0003-deterministic-simulation.md) | The simulation is deterministic across platforms | Accepted |

## Template

```markdown
# NNNN. Title

- Status: Proposed | Accepted | Superseded by NNNN
- Date: YYYY-MM-DD

## Context
## Decision
## Consequences
```
