# ADR-0007: Development workflow and CI

- **Status:** Proposed
- **Date:** 2026-11-26 (revised 2026-11-28: branching model, documentation-only commits skip CI;
  the branching model started at v0.1.0 without branch protection, see
  [ADR-0015](0015-releases-notices-and-consumption.md))

## Context

One developer, sometimes helped by an AI assistant, works on a private repository. We need a commit
style, a branching workflow and a CI setup that catch problems early without wasting the limited
GitHub Actions minutes of a private repository (Windows minutes count double, macOS ten times).

The project is still being bootstrapped: nothing consumes it yet, so there is no "stable" version to
protect. That changes at the first release (v0.1.0), when network-simulation starts pinning tags.

## Options considered

### Commit style

- **Conventional Commits** (`feat:`, `docs:`, ...). Pros: the history is scannable; the type tells
  at a glance whether a commit can affect the build. Cons: a little discipline per commit.
- **Free-form messages.** Pros: no rules. Cons: the history becomes hard to scan.

### Branching

- **A. Everything directly on `main`.** Pros: zero ceremony; ideal while bootstrapping alone.
  Cons: CI runs only after code is already on `main`; no place to group work by task.
- **B. Trunk-based: short feature branches merged into `main` through pull requests.** Pros:
  CI runs before merge; one long-lived branch. Cons: `main` is both "latest work" and "what games
  consume", so consumers must rely on tags alone for stability.
- **C. `dev` + `main`: issue branches merge into `dev`; `dev` merges into `main` for releases.**
  Pros: every change is tied to an issue (a written reason and a place to discuss it); `main`
  only ever holds released states; CI runs on every pull request. Cons: two long-lived branches
  to keep in sync; more steps per change; overkill before there is anything to release.
- **D. Full git-flow** (also release and hotfix branches). Pros: handles several supported versions
  at once. Cons: far more process than one developer with one supported version needs.

### CI platforms

- Linux + Windows now, macOS later (macOS minutes cost ten times as much); or all three now.

### Formatter version

clang-format output changes between LLVM major versions, so an unpinned version makes CI fail for
reasons that are hard to understand. Options: pin the LLVM major in docs and CI; pin an exact
version through Python's `clang-format` package; leave it unpinned.

### Which commits run CI

- **A. Every commit.** Pros: simplest; nothing can slip through. Cons: a typo fix in the docs
  costs about 5 minutes of four runners (the Windows/Clang job is the slowest).
- **B. Skip commits that change only documentation (`paths-ignore`).** Pros: one list in the
  workflow, no extra tools; docs-only commits are free. Cons: the list must stay accurate (a file
  that does affect the build must never be on it); a skipped workflow reports no status, which
  matters once branch protection requires checks (see Consequences).
- **C. Per-job filters with a third-party action (such as `dorny/paths-filter`).** Pros: finer
  control (for example, skip the Windows jobs when only Linux files change). Cons: another
  dependency to trust and pin; more complex workflow.
- **D. Make runs faster instead (cache LLVM and SDL3).** Pros: helps every run, not only docs.
  Cons: cache keys and invalidation to get right. Complementary to B, not a replacement.

## Decision

- **Conventional Commits.** Commit messages never contain AI attribution or `Co-Authored-By`.
- **Branching:**
  - **Until v0.1.0: option A**, commits directly to `main`. Pushing is always a deliberate,
    explicit step.
  - **From v0.1.0: option C.** Work starts as a GitHub issue; a branch named
    `<issue-number>-short-title` is created from `dev`; a pull request merges it into `dev` once CI
    passes; a release pull request merges `dev` into `main`, which is then tagged. Started at
    v0.1.0 ([ADR-0015](0015-releases-notices-and-consumption.md));
    `docs/how-to/contribute-a-change.md` has the steps.
- **CI on Linux and Windows** with GitHub Actions:
  - Linux: GCC; Clang with AddressSanitizer + UndefinedBehaviorSanitizer.
  - Windows: MSVC; Clang.
  - A lint job: clang-format check and clang-tidy.
  - Warnings are errors in CI only (local builds keep them as warnings so experimenting is easy).
- **Documentation-only commits skip CI (option B).** The workflow ignores pushes and pull
  requests that change only `docs/**`, `**/*.md`, `.vscode/**` and `.claude/**`. Caching
  (option D) stays in the roadmap's maintenance backlog.
- **macOS CI later**, before the first macOS release.
- **LLVM tools are pinned to major version 23** in CI and in the setup guide.
- CI runs exactly the commands documented in the setup guide (`cmake -P tools/check-env.cmake`
  and `cmake --workflow --preset <name>`), so a broken guide breaks CI.

## Consequences

- Updating LLVM's major version is a deliberate change: CI, the guide and `tools/check-env.cmake`
  change together, and the code is reformatted in the same commit if needed.
- macOS-specific problems are found later.
- A file that affects the build must never match the ignore list. Markdown files never do;
  if one ever must (for example, a Markdown file read by a test), the list changes in the same
  commit.
- When the `dev`/`main` workflow starts and branch protection requires CI checks, a docs-only pull
  request would wait forever for checks that never run. At that point, either drop the required
  checks for docs-only changes or replace `paths-ignore` with a job-level filter (option C) that
  reports success when it skips.
- When the branching workflow starts, the setup guide gains a "contributing" section and this ADR
  is revisited if the steps turn out different in practice.

## Revisit when

- v0.1.0 is tagged (start the `dev`/`main` workflow).
- Actions minutes run out (reduce the matrix, cache dependencies).
- A macOS build is planned.
