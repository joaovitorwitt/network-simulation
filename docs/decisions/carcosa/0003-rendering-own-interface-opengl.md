# ADR-0003: Rendering: own interface, OpenGL 3.3 / ES 3.0 first

- **Status:** Proposed
- **Date:** 2026-11-26

## Context

The engine needs to draw 2D (network-simulation) and later 3D (the horror game). It should run on
desktop and, ideally, in a browser. The developer is a beginner in graphics programming, so the
first graphics API should have good learning material.

## Options considered

### Option A: OpenGL 3.3 core (desktop) + OpenGL ES 3.0 (WebGL2)

- Pros: gentle learning curve with excellent material (LearnOpenGL); runs in the browser through
  Emscripten (WebGL2 is ES 3.0); available everywhere.
- Cons: old API design; deprecated on macOS (still works); no compute shaders in ES 3.0.

### Option B: SDL_GPU

- Pros: modern explicit API over Vulkan, Metal and D3D12; integrates with SDL3.
- Cons: does not run in the browser; less beginner material.

### Option C: WebGPU (Dawn / wgpu)

- Pros: modern, portable, runs in browsers and on desktop.
- Cons: harder for a beginner; younger ecosystem and tooling.

### Option D: Existing abstraction (bgfx, sokol_gfx)

- Pros: many backends for free.
- Cons: the learning goal is to understand rendering; a third-party layer hides it.

## Decision

**Option A, behind our own rendering interface** in the `render` module. Desktop uses OpenGL 3.3
core; the web uses OpenGL ES 3.0 (WebGL2). Function loading through glad.

The interface starts as a header of plain free functions. While there is only one backend, the
implementation is chosen at build time by CMake (no virtual classes, see ADR-0001). A virtual
interface is introduced only if two backends must coexist at runtime.

## Consequences

- **Write portable GL from day one.** Desktop GL 3.3 accepts things WebGL2 rejects. Shaders are
  written in the GLSL ES 3.00 subset, with the `#version` line injected per platform; we avoid
  desktop-only features. Otherwise the web port becomes a rewrite.
- RenderDoc works with OpenGL for graphics debugging.

## Revisit when

- A 3D game needs features OpenGL cannot provide (compute shaders on the web, modern GPU features).
- We decide to target WebGPU.
