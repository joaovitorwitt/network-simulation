# 0015. Version 1 ships as downloads; the web editor comes after

- Status: Accepted
- Date: 2026-12-20

## Context

0014 chose a web editor for version 1 because an unsigned Windows program might be blocked.
That was the worst case: Smart App Control blocks it on a fresh Windows install, but most
computers only show a SmartScreen warning that can be dismissed. The web port is also the
riskiest work left (WebGL2, the browser's main loop, files without system dialogs), and the
goal now is the simplest first version that works, to show people and learn from them.

## Decision

- **Version 1 is a download**: a zip for Windows and a tar for Linux, built by CI from the
  `release` preset and attached to a GitHub release. The programs are not signed; the README
  says what Windows shows and how to proceed.
- The first release (0.1.0) is made as soon as the archives exist, before the examples, the
  guide and the figures.
- **The web editor comes after version 1**, as 0013 said, and stays one of the next steps. Its
  portability rules and CI job stay.
- The license stays "all rights reserved" for now.

## Consequences

- No new graphics code before the first release: the desktop editor already exists.
- Windows users meet a warning on first run until the program is signed.
- The web issues (#108 to #110) wait for after version 1.
