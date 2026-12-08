# ADR-0005: Documentation: Diátaxis, ADRs and understanding debt

- **Status:** Proposed
- **Date:** 2026-11-26

## Context

The project's main goal, besides the games, is that its owner understands all of it. The
documentation must let someone who has never seen the project understand it **without AI help**,
and must stay next to the code so it is updated together with it.

## Options considered

- **Markdown in the repository:** versioned with the code, reviewed in the same commits, readable on
  GitHub and in any editor. Cons: no search beyond the editor's; diagrams need a text format.
- **External wiki (GitHub Wiki, Notion):** nicer editing. Cons: drifts away from the code; not part
  of commits; not available offline in the repository.
- **Generated site (MkDocs, Doxygen):** good navigation. Cons: another tool to learn and maintain;
  can be added later on top of the same Markdown.

## Decision

- Markdown in `docs/`, organized with **Diátaxis**: `tutorials/`, `how-to/`, `reference/`,
  `explanation/`.
- `decisions/`: ADRs (this file and its siblings).
- `glossary.md`: short definitions with links to learn more.
- `understanding-debt.md`: every piece implemented before the owner studied it, with concepts and
  references; the owner marks entries as understood.
- Diagrams in **Mermaid**, inside the Markdown files.
- Target reader: someone who has never seen the project and must understand it without AI.
- The same commit that changes code updates the affected documentation.

## Consequences

- Every implementation commit by an assistant adds an understanding-debt entry.
- Documentation quality is reviewed like code.
- A site generator can be added later without rewriting content.

## Revisit when

- The docs become hard to navigate (consider MkDocs on top of the same files).
