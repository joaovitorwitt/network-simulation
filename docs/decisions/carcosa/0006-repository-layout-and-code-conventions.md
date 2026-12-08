# ADR-0006: Repository layout and code conventions

- **Status:** Proposed
- **Date:** 2026-11-26

## Context

Before writing code we need to decide where modules live, how headers are organized, how names are
written, how strictly the no-exceptions rule is enforced and what kind of libraries we build.
Changing these later means touching every file.

## Options considered

### Where modules live

- `engine/<module>/`: groups engine code apart from `samples/`, `tests/`, `tools/`.
- `modules/<module>/`: matches the word "module" in ADR-0004, but is easy to confuse with C++20
  modules, which we rejected.
- `src/<module>/` or top-level `core/`, `math/`: common, but the top level gets crowded.

### Header layout

- `include/carcosa/<module>/` (public) + `src/` (private): includes read
  `#include <carcosa/math/vec2.hpp>`, so names never clash with a game's own headers, and the public
  API is visible at a glance.
- Flat folder: fewer directories, but no public/private separation and clash-prone include names.

### Naming

- `PascalCase` types, `snake_case` functions/variables/files: close to C and Python habits.
- All `snake_case` (standard-library style): types and functions look alike.
- All `PascalCase` (Unreal style): unfamiliar to the owner; noisy for free functions.

### Enforcing no exceptions

- By convention only: easy to break by accident.
- With compiler flags on engine targets: the compiler rejects `throw` and `try`.

### Library type

- Static: simpler, no export macros, games ship one binary.
- Shared: faster incremental links for huge projects; needs export macros and DLL handling.

## Decision

- Modules live in **`engine/<module>/`**.
- Each module has **`include/carcosa/<module>/*.hpp`** (public) and **`src/*.cpp`** (private).
- **Types `PascalCase`; functions, variables, parameters, namespaces and files `snake_case`;
  constants and enumerators `PascalCase`; macros `CARCOSA_UPPER_CASE`.** No `m_` prefixes.
  Headers use `.hpp` and `#pragma once`. Enforced by clang-tidy (`readability-identifier-naming`).
- **No-exceptions is enforced with compiler flags on engine targets** (`-fno-exceptions`; on MSVC
  `/EHs-c-` and `_HAS_EXCEPTIONS=0`). Tests keep exceptions because Catch2 needs them. RTTI stays on.
- Engine modules are **static libraries**.

## Consequences

- Every new module follows the same skeleton (see `engine/core/` as the example).
- Naming violations show up as clang-tidy warnings in the editor and fail CI.

## Revisit when

- Link times grow enough to justify shared libraries, or hot-reloading code becomes a goal.
