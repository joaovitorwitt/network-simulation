# ADR-0001: Language: C++20 written as a C-like subset

- **Status:** Proposed
- **Date:** 2026-11-26

## Context

carcosa is a game engine written by one developer who is learning modern C++ and graphics
programming, and who knows C and Python. It must be readable, debuggable and fast, and it will be
consumed by C++ games (network-simulation is already C++). The language choice affects everything
else: libraries, tools, hiring of future help, and how easy the code is to learn from.

## Options considered

### Option A: C (C11/C17)

- Pros: small language, easy to learn completely; trivial bindings to other languages (one reason
  Box2D v3 is written in C); fast compile times.
- Cons: no operator overloading, so math reads as `vec2_add(a, vec2_scale(b, 2.0f))`; no RAII, so
  every resource must be released by hand; the consuming games are C++ anyway.
- The main argument for C, easy bindings, does not apply: we do not plan to call carcosa from other
  languages.

### Option B: Full modern C++20 (idiomatic, any feature)

- Pros: everything the language offers; strong standard library.
- Cons: huge surface area for a beginner; heavy templates, exceptions and deep class hierarchies
  make code harder to read, debug and compile quickly.

### Option C: C++20 written as a C-like subset

- Pros: operator overloading keeps math readable (`a + b * 2.0f`); RAII releases resources
  automatically; consistent with network-simulation; a small, explicit set of features is easier
  to learn and review.
- Cons: the rules must be written down and enforced; some C++ idioms found online will not apply.

## Decision

**Option C.** C++20, written as a C-like subset, with these rules:

- Plain structs and free functions by default.
- Inheritance only for boundary interfaces (for example a render backend), and only when two
  implementations must coexist at runtime. While there is one implementation, prefer a plain
  header of free functions with the implementation file chosen by CMake.
- No exceptions in engine code: errors are returned as values. Enforced with compiler flags on
  engine targets (see ADR-0006).
- No `dynamic_cast`. RTTI stays enabled because its cost is negligible; the ban is enforced in
  review.
- Restrained templates, mainly for math types.
- No raw `new`/`delete`: use RAII owners (`std::unique_ptr`, containers, our own handles).
- No C++20 modules for now: tool support, especially clangd, is not ready.
- Everything lives in `namespace carcosa::<module>`.

The detailed, checkable rules are in carcosa's `docs/reference/coding-standard.md` (not copied; in this repository see [0006](../0006-cpp20-c-like-subset-without-exceptions.md)).

## Consequences

- With exceptions disabled, standard library operations that would throw (such as running out of
  memory in `std::vector::push_back`) terminate the program instead. For a game this is the
  desired behavior, but it means we never rely on catching `std::bad_alloc`.
- Third-party libraries that report errors with exceptions need care. Example: nlohmann/json throws
  on parse errors by default; when the data module arrives we must either use its non-throwing API
  (`json::parse(text, nullptr, false)` with `JSON_NOEXCEPTION`) or pick a library with error codes.
  This will be its own decision.
- Tests (Catch2) use exceptions internally; the no-exceptions flag applies to engine targets only.

## Revisit when

- clangd and all three compilers support C++20 modules reliably.
- A real need for language bindings appears (for example, a scripting layer in another language).
