# 0014. Version 1 ships as a web editor

- Status: Superseded by 0015
- Date: 2026-12-19

## Context

0013 put the web editor after version 1, which was to be a Windows zip. The program is unsigned,
so Smart App Control would likely block it on other people's computers, as it does on the
owner's. Code signing costs money. A web page needs no installation and no signature.

## Decision

- **Version 1 reaches people as a web editor**, published from `main`. The desktop editor stays
  and is how development happens.
- A Linux build is also distributed, after the web editor works. A Windows zip is left out of
  version 1.
- The license stays "all rights reserved" for now.

## Consequences

- The graphics part of the port, unproven until now, is the first work of M5.
- Opening, saving and exporting need a second implementation for the browser.
- The portability rules of 0013 (one function per frame, no blocking calls, shaders shared with
  OpenGL ES 3.0, no threads) and its CI job stay.
