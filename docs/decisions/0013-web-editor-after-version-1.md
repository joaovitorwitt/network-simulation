# 0013. The web editor comes after version 1

- Status: Accepted (0014 replaced it for a day; 0015 restored it)
- Date: 2026-12-12

## Context

A browser build is a goal (0004), but nothing in the repository builds with Emscripten today: no
preset, no OpenGL ES shader header, no WebGL2 context. Options: the full editor on the web in
version 1; nothing until later; or only the core now.

## Decision

- **Version 1 is a desktop program.** The web editor is the first milestone after it.
- **CI builds the core and its tests with Emscripten and runs them in Node.js**, from milestone M1.
- The editor is written so the port stays small: one function per frame, no blocking calls inside
  it, shaders in the subset shared with OpenGL ES 3.0, and no threads.

## Consequences

- Determinism (0003) is checked on a fourth platform, with 32-bit pointers, where mistakes such as
  depending on the size of `size_t` show up.
- The graphics part of the port is unproven until after version 1. That risk is accepted.
- CI has one more job.
