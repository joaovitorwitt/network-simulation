# 0005. One-time copy of the carcosa engine

- Status: Accepted
- Date: 2026-12-07
- Amends: [0002](0002-cpp20-cmake-toolchain.md) (how dependencies are pinned)

## Context

carcosa was a game engine the owner wrote to be shared by this project and a future game:
modules `core`, `math`, `platform`, `render`, `debug_ui` and `data`, on SDL3, OpenGL 3.3,
Dear ImGui, yyjson and stb, tested with Catch2. With the change of direction in
[0004](0004-network-design-and-learning-tool.md), carcosa itself becomes that game (a 2D
cosmic horror game) and the owner wants the two projects fully independent: each must
build without access to the other's repository (carcosa's ADR-0016 records its side).

This repository's presentation layer had not started, so it needs that same foundation.
The options were:

- **Keep consuming carcosa** through FetchContent and a deploy key. Every engine change
  would have to suit both a design tool and a game, and this repository would depend on
  another private repository. Rejected: it is the dependency the owner wants gone.
- **Extract the engine to a third repository** both projects consume. Keeps one copy, but
  adds a repository, releases and the same coupling for one developer. Rejected.
- **Rewrite the foundation from scratch.** Fully independent, but repeats months of
  finished, tested work before the tool can make progress. Rejected.
- **Copy the engine once (chosen).** This repository takes the code at a fixed version and
  owns it from then on.

> Note: carcosa's ADR-0016 says this repository already consumed carcosa through
> FetchContent and a deploy key. It never did: before this copy, no file here referred to
> carcosa. carcosa's deploy key for this repository can therefore be removed at any time.

## Decision

Copy carcosa's engine code **once**, from tag `v0.1.0` (commit
`a3e3e3c4a005972afa5d27aa89e3f170a3adf2b6`), and own it here. carcosa is not a dependency
and is not tracked: no submodule, no FetchContent, no syncing.

What was copied, and where it lives:

| From carcosa `v0.1.0` | Here |
|---|---|
| `engine/{core,math,platform,render,debug_ui,data}` | `engine/<module>/` |
| `tests/{core,math,platform,render,data}` | `tests/engine/<module>/`, built as `engine_tests` |
| `third_party/{glad,stb,imgui}` | `third_party/` |
| `assets/fonts/` | `assets/fonts/` |
| `cmake/CarcosaDependencies.cmake` | `cmake/Dependencies.cmake` |
| `cmake/CarcosaCompileOptions.cmake`, `CarcosaAssets.cmake` | merged into `cmake/CompilerWarnings.cmake` and `cmake/Assets.cmake` |
| `THIRD_PARTY_NOTICES.txt`, `tools/check-notices.cmake` | same paths |
| `docs/decisions/0001`–`0015` | `docs/decisions/carcosa/`, unchanged, as the history of the engine's design |
| `.clang-tidy` | at first `engine/.clang-tidy` and `tests/engine/.clang-tidy`; merged into the root configuration later (see below) |

Not copied: the samples, the consumer test, the remaining tools, `assets/images` and
`assets/levels`, carcosa's other docs, and `engine/core/version.*` (this project already
has `netsim::version()`).

Renames, so nothing refers to a project that is now something else:

- Namespace `carcosa::<module>` becomes `engine::<module>`; headers `<carcosa/...>` become
  `<engine/...>`; targets `carcosa_<module>` become `engine_<module>` (alias
  `engine::<module>`). `netsim::` stays the simulation's namespace, so the separation of
  [0001](0001-separate-core-from-presentation.md) shows in every name.
- Macros and CMake options `CARCOSA_*` become `NETSIM_*` (`NETSIM_ASSERT`,
  `NETSIM_BUILD_RENDER`), as this repository's naming rules require.
- CMake helpers `carcosa_*` become the `netsim_*` helpers (`netsim_set_project_options`,
  `netsim_copy_assets`, `netsim_copy_notices`).
- Comments that said "game" now say "application" or "program". References to carcosa's
  ADRs read "carcosa ADR-NNNN" and point into `docs/decisions/carcosa/`.

Conventions adopted together with the code:

- The language subset and no exceptions: [0006](0006-cpp20-c-like-subset-without-exceptions.md).
- Named constants are CamelCase in the whole repository, as in the engine.
- The engine code is formatted with this repository's `.clang-format`.
- clang-tidy: the engine first kept carcosa's settings, under which it was written. Soon
  after the copy, one root `.clang-tidy` replaced both configurations: it turns off the
  checks that clash with our rules (`.at()` and `gsl::at()` need exceptions; `printf` is
  part of the C-like subset) or are only taste (literal suffix case, mandatory designated
  initializers), and the engine code was fixed to pass the rest. Each remaining exception
  is a `NOLINT` with its reason next to it.

Dependencies (amends [0002](0002-cpp20-cmake-toolchain.md)):

- Downloaded dependencies are declared in one file, `cmake/Dependencies.cmake`, pinned by
  release URL **and SHA256 hash**, so a changed download fails the build.
- Small third-party code that must be generated or adapted (glad, stb, the ImGui OpenGL
  backend shim) is kept in `third_party/`, each folder with a README saying where it came
  from.
- Every third-party component shipped with the program has its license in
  `THIRD_PARTY_NOTICES.txt`. `tools/check-notices.cmake` fails CI when a dependency,
  `third_party/` folder or font has no entry. `netsim_copy_notices(<target>)` puts the file
  next to an executable, so the program ships with it.

## Consequences

- The repository builds and tests with no access to carcosa: CI needs no deploy key, SSH
  setup or secret.
- The engine can change freely for a design tool's needs (docking, property editors, undo
  and redo, precise diagram drawing) without breaking anyone.
- The code is duplicated: a bug found in code both repositories copied must be fixed in
  each one separately. When fixing such a bug here, note it for carcosa too.
- The two copies will drift apart; after the first changes, comparing them stops being
  useful.
- Configuring now downloads SDL3, Dear ImGui and yyjson. Builds that only need the
  simulation can turn the engine modules off (`NETSIM_BUILD_PLATFORM=OFF` and the others),
  which keeps the core buildable anywhere, as 0001 requires.
- Linux builds need SDL3's development packages (listed in CI and in the README).
