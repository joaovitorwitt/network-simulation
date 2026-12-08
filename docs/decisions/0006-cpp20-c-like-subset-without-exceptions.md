# 0006. C++20 written as a C-like subset, without exceptions

- Status: Accepted
- Date: 2026-12-07
- Amends: [0002](0002-cpp20-cmake-toolchain.md)

## Context

[0002](0002-cpp20-cmake-toolchain.md) chose C++20 but said nothing about which parts of the
language to use. The presentation layer starts from code copied from carcosa
([0005](0005-one-time-copy-of-the-carcosa-engine.md)), which is written as a C-like subset
of C++20 and compiled without exceptions. The rest of this repository used the compiler
defaults, with exceptions on.

Mixing code built with and without exceptions in one program is risky with Microsoft's
standard library, which is compiled differently in each mode (`_HAS_EXCEPTIONS`). The
simulation core today holds only a version function, so changing its rules now costs
almost nothing; later it would mean rewriting error handling.

## Decision

All code in this repository (the simulation core, the engine modules and the apps) follows
the same rules:

- **Plain structs and free functions** by default. Inheritance only for interfaces whose
  implementations must coexist at run time.
- **No exceptions:** errors are returned as values (`engine::core::Result<T>` in the
  engine). The build enforces it: `netsim_set_project_options()` compiles each of our
  targets with `-fno-exceptions` or `/EHs-c-` (plus `_HAS_EXCEPTIONS=0` with Microsoft's
  standard library).
- **Test executables keep exceptions on** (`netsim_set_test_options()`), because Catch2
  uses them internally.
- No `dynamic_cast` (enforced in review; RTTI stays on because it costs little).
- Restrained templates, mainly for math and container-like types.
- No raw `new`/`delete`: use RAII owners (`std::unique_ptr`, containers, own handles).
- No C++20 modules for now: tool support, especially clangd, is not ready.

## Consequences

- Standard library operations that would throw (such as running out of memory in
  `std::vector::push_back`) terminate the program instead. Nothing may rely on catching
  `std::bad_alloc`.
- Third-party libraries that report errors with exceptions need their non-throwing API or
  must be avoided. The current ones (SDL3, Dear ImGui, yyjson, stb) do not throw.
- The CLI no longer needs a `try`/`catch` around `main`.
- Error paths are visible in function signatures, which suits protocol code: a malformed
  packet is an expected input, not an exceptional one.
