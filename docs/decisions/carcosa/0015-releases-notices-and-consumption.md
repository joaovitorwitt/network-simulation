# ADR-0015: Releases, third-party notices, and how games consume carcosa

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Milestone M7 is the first release, v0.1.0: the point where network-simulation starts depending on
carcosa. Until now carcosa had no consumers, so nothing could break for anyone else. From the
first tag on:

- A version number must tell a game whether updating can break it.
- Every game that ships carcosa ships its dependencies (SDL3, Dear ImGui, yyjson, stb, glad, the
  fonts), and their licenses ask that the license text travels with every copy.
- carcosa must work as a *dependency* (pulled into another project's build), not only as the
  top-level project its tests and samples use. Nothing checks that today.
- The repository is private, so a consumer's CI cannot download it without credentials.
- ADR-0007 planned a `dev` + `main` workflow from v0.1.0. GitHub's branch protection and rulesets
  are not available for private repositories on the free plan (GitHub answers "Upgrade to GitHub
  Pro or make this repository public"), and the owner prefers not to change plans for now.

## Options considered

### 1. Versioning and release notes

- **A. Semantic Versioning, with its pre-1.0 meaning.** `MAJOR.MINOR.PATCH`; while the major
  version is 0, a `MINOR` increase may break the API and a `PATCH` increase only fixes bugs. A
  hand-written `CHANGELOG.md` in the "Keep a Changelog" layout. A release is an annotated git tag
  plus a GitHub Release page with the changelog section. Pros: the most widely understood scheme;
  notes written for people. Cons: a few minutes of writing per release.
- **B. Semantic Versioning with a changelog generated from Conventional Commits** (git-cliff,
  release-please). Pros: no manual writing. Cons: another tool; notes become lists of commit
  subjects rather than explanations of what changed for a game.
- **C. Calendar versions** (`2026.11`). Pros: says when. Cons: says nothing about whether a game
  will break.

### 2. Third-party notices

- **A. One file with every license text in full**, `THIRD_PARTY_NOTICES.txt`, a CMake helper
  that copies it next to an executable, and a CI check that fails when a dependency has no
  entry. Pros: a game ships one file; the check keeps it from going stale. Cons: a long file.
- **B. A list of names and links.** Pros: short. Cons: does not satisfy licenses that require the
  license text itself (MIT, BSD-style, OFL).
- **C. One file per license in a `licenses/` folder.** Pros: tidy in the repository. Cons: more
  files to ship and to keep track of.

### 3. How a game obtains a private carcosa

The game pulls carcosa with CMake's FetchContent from the git repository, pinned to a release tag.
On a developer's machine this works with their usual git login. The game's CI needs a credential,
because GitHub's built-in CI token only reads the repository it runs in.

- **A. A deploy key:** an SSH key pair; the public half is added to carcosa as a read-only deploy
  key, the private half is a secret in the game's repository. Pros: read-only; limited to
  carcosa; does not expire; not tied to the owner's account permissions. Cons: a few setup steps;
  CI fetches over SSH.
- **B. A fine-grained personal access token** with read access to carcosa. Pros: simplest setup.
  Cons: expires (at most a year); belongs to the owner's account.
- **C. Make carcosa public.** Pros: no credentials at all. Cons: the owner wants it private, and
  there is no license decision yet.
- **D. Copy carcosa into the game** (vendored copy or git submodule). Pros: no download step.
  Cons: copies drift and are updated by hand; a submodule has the same credential problem.

Pinning: **a tag name** (`v0.1.0`) is readable but a tag can be moved; **a commit hash** cannot
move but says nothing to a reader. carcosa's tags are created once and never moved (see
Decision), so tag names are enough.

### 4. Rules for game code, and testing carcosa as a dependency

Game code compiled with exceptions linked to carcosa compiled without them:

- **A. Games follow ADR-0001 too (no exceptions)**, with a helper,
  `carcosa_configure_game_target()`, that applies the same settings carcosa uses (C++20, warnings,
  exceptions off). Pros: one configuration for the whole program. Cons: network-simulation changes
  an existing decision and its command-line tool's `try/catch`.
- **B. Games keep exceptions.** Pros: no change in the game. Cons: with MSVC, carcosa builds the
  standard library with `_HAS_EXCEPTIONS=0` and the game with `_HAS_EXCEPTIONS=1`: the same
  standard library headers compiled two ways in one program, a source of subtle bugs.

Testing carcosa as a dependency:

- **A consumer test in CI:** a tiny game project in `tests/consumer/` that pulls carcosa in as a
  subproject and builds a program using several modules and the CMake helpers. Pros: catches
  broken option defaults, include paths, helper functions and assets before a tag. Cons: one more
  CI job (about two minutes).
- **No test; rely on network-simulation.** Pros: nothing to maintain. Cons: problems appear in the
  other repository, after the release.

### 5. Starting the `dev` / `main` workflow (ADR-0007)

- **A. Start after the tag, with branch protection** requiring CI on `main` and `dev`. Needs
  GitHub Pro for a private repository (free with the GitHub Student Developer Pack). The
  documentation-only skip would then need a job-level filter so required checks always report.
- **B. Start after the tag, without branch protection.** Pull requests and CI as in ADR-0007;
  merging only after CI passes is a habit, not enforced. The documentation-only skip stays as it
  is.
- **C. Postpone the workflow** until network-simulation actually depends on carcosa. Pros: less
  ceremony longer. Cons: the first consumer arrives in this milestone anyway.

## Decision

- **Versioning: option 1A.** Semantic Versioning; while at `0.y.z`, `y` increases for breaking
  changes and new features, `z` for fixes only. The version lives in one place,
  `project(VERSION ...)` in the root `CMakeLists.txt`. `CHANGELOG.md` is written by hand. A release
  is an annotated tag `vX.Y.Z` on `main` and a GitHub Release with that version's changelog
  section. **Tags are never moved or deleted**; a bad release is fixed by a new patch release. The
  steps are in `docs/how-to/make-a-release.md`.
- **Notices: option 2A.** `THIRD_PARTY_NOTICES.txt` at the repository root holds every shipped
  dependency's license text in full, and lists test-only dependencies (Catch2) as not shipped.
  `carcosa_copy_notices(<target>)` copies it next to an executable. A CI check
  (`tools/check-notices.cmake`) fails if a dependency declared in
  `cmake/CarcosaDependencies.cmake`, a folder in `third_party/` or a font in `assets/fonts/` has no
  entry.
- **Consumption: option 3A.** Games use FetchContent with
  `GIT_REPOSITORY https://github.com/joaovitorwitt/carcosa.git` and `GIT_TAG vX.Y.Z`; their CI
  reads carcosa with a read-only deploy key.
- **Game code: option 4A**, `carcosa_configure_game_target()`; and **a consumer test** in CI.
- **Workflow: option 5B.** After v0.1.0 is tagged, a `dev` branch is created and work follows
  ADR-0007's issue → branch → pull request into `dev` → release pull request into `main` flow,
  without branch protection. CI also runs on pushes to `dev`.

## Consequences

- Every release costs a changelog entry and the release checklist; in return a game can read
  what changed before updating its tag.
- Adding a dependency now also means adding its license text to `THIRD_PARTY_NOTICES.txt`, or CI
  fails.
- carcosa's CMake helpers (`carcosa_configure_game_target`, `carcosa_copy_assets`,
  `carcosa_copy_notices`) are part of its public interface: renaming one is a breaking change.
- Setting up the deploy key changes settings in two GitHub repositories, done once by the owner
  (or with the owner's approval).
- Without branch protection, a broken commit can still reach `main` or `dev` if CI is ignored.

## Revisit when

- The owner gets GitHub Pro or makes the repository public: add branch protection (option 5A).
- carcosa gets a license and could be public (option 3C).
- A second game consumes carcosa: check that the helpers fit both.
- carcosa reaches 1.0, where Semantic Versioning's usual rules (major version for breaking changes)
  apply.
