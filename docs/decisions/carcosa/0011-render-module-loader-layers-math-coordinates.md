# ADR-0011: Render module: glad, layered API, own math, top-left 2D coordinates

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Milestone M3 adds the `render` module on OpenGL 3.3 core (desktop) and OpenGL ES 3.0 (web), behind
our own interface ([ADR-0003](0003-rendering-own-interface-opengl.md)). Four questions remain:

1. OpenGL functions are not linked like normal functions: the program asks the graphics driver for
   each function's address at runtime. Something must do that (a *loader*).
2. What games call: a ready-made 2D drawing API, thin wrappers over OpenGL objects, or both.
3. Rendering needs 3D/4D vectors and 4x4 matrices (projection, camera). Where do they come from?
4. Where the origin of 2D coordinates is, and which way y grows.

Constraints: the owner learns graphics from LearnOpenGL (which uses glad and GLM); network-simulation
is a 2D game driven by the mouse; the horror game will need 3D later; CI machines have no GPU.

## Options considered

### 1. OpenGL loader

#### Option 1A: glad 2, generated once, files committed

- Pros: what LearnOpenGL uses, so the study material matches the code; no tools needed to build;
  the generated files never change unexpectedly; covers extensions and debug output.
- Cons: about 10,000 generated lines in the repository; regenerating (to add an extension) needs
  Python's `glad2` package.

#### Option 1B: glad 2 through FetchContent, generated at configure time

- Pros: no generated code in the repository.
- Cons: every machine, including CI, needs Python and glad's dependencies just to build.

#### Option 1C: our own loader for the functions we use, with SDL's GL headers

- Pros: no dependency; shows exactly what a loader does.
- Cons: a list to maintain that grows with every GL function used; a mistake in it crashes at
  runtime; does not match tutorials.

#### Option 1D: another loader library (GLEW, gl3w)

- Pros: mature.
- Cons: GLEW is large and dated; neither matches LearnOpenGL; no advantage over glad.

### 2. API shape

#### Option 2A: a 2D batch renderer only

`draw_quad(renderer, {.position, .size, .color})`, collected into large batches.

- Pros: the easiest API for 2D games; efficient (few draw calls).
- Cons: the 3D game would need a new foundation; anything unusual (a custom shader) is impossible.

#### Option 2B: thin wrappers over OpenGL objects only

`create_shader`, `create_buffer`, `create_texture`, `draw`.

- Pros: flexible; the foundation for anything, including 3D.
- Cons: every game writes its own 2D drawing and batching.

#### Option 2C: both, in layers

A low layer of wrappers (shaders, buffers, vertex layouts, textures), and a 2D batch renderer built
only on that low layer.

- Pros: games get easy 2D drawing; 3D later reuses the low layer; the batcher is an example of how
  to use the low layer. Same "building blocks plus convenience" pattern as ADR-0009.
- Cons: two layers to build, document and test.

#### Owning OpenGL objects

OpenGL identifies objects by numbers (`GLuint`), not pointers, so `std::unique_ptr` (used for
`Window`) does not fit.

- **A small move-only `GlHandle` type** that deletes its object when destroyed. Pros: same RAII
  rule as the rest of the engine (ADR-0010); objects cannot leak. Cons: one more small type with
  hand-written move operations (the "rule of five").
- **Plain `GLuint`s with explicit `destroy_*` calls.** Pros: no new type. Cons: the leaks and
  double-deletes ADR-0010 avoided for windows.

### 3. Math types

#### Option 3A: our own `Vec3`, `Vec4`, `Mat4` in `carcosa::math`

- Pros: written like `Vec2` (plain structs, free functions), about 300 lines that the owner can read
  completely; building the projection matrix by hand is exactly what graphics study needs.
- Cons: our code to test and maintain; risk of subtle mistakes (row vs column order), mitigated
  by tests.

#### Option 3B: GLM

- Pros: complete, battle-tested, used by LearnOpenGL.
- Cons: template-heavy (against ADR-0001's spirit); hides the math the owner wants to learn; a
  second vector type next to `Vec2`.

### 4. 2D coordinate system

#### Option 4A: origin at the top-left, y grows downward, units are screen coordinates

- Pros: matches the mouse position from `Input` (ADR-0010), so clicking on things needs no
  conversion; matches UI layout, image files and most 2D tools.
- Cons: differs from the mathematical and OpenGL convention (y up), so the projection matrix
  flips y, and textures must be uploaded with that in mind.

#### Option 4B: origin at the bottom-left, y grows upward

- Pros: the convention of math textbooks and OpenGL.
- Cons: every mouse position must be flipped before use; UI layout reads upside down.

### 5. Testing without a GPU

- **CPU-side logic tested everywhere, OpenGL verified by running samples.** The batcher builds its
  vertex data in plain memory, so that part is unit-tested on CI; the math is unit-tested. Calls
  into OpenGL are checked by running the samples locally.
- **A software OpenGL on CI** (Mesa's llvmpipe on Linux). Pros: GL code tested automatically. Cons:
  headless GL setup on CI is fiddly; Windows runners have no GL 3.3 at all.

## Decision

- **Loader: option 1A.** glad 2 generates an OpenGL 3.3 core loader once; the files live in
  `third_party/glad/` with the exact generator command recorded next to them. ADR-0003's "loading
  through glad" stands.
- **API: option 2C.** The low layer wraps shaders, buffers, vertex layouts and textures as
  move-only owners built on `GlHandle`. The 2D batch renderer (quads with a color or a texture, a
  2D camera with position and zoom) uses only the low layer.
- **Context:** `render` creates the OpenGL context on a `Window`, reaching the SDL window through
  `carcosa/platform/sdl_access.hpp` (ADR-0010's escape hatch, added now), and turns vertical sync
  on, which paces the loop to the display's refresh rate.
- **Math: option 3A.** `Vec3`, `Vec4` and `Mat4` in `carcosa::math`, column-major like OpenGL (so a
  `Mat4` can be passed to a shader without transposing), with an orthographic projection.
- **Coordinates: option 4A.** World units equal screen coordinates at zoom 1, origin at the top-left,
  y grows downward.
- **Testing:** CPU-side logic tested everywhere; GL calls verified by running samples. A GL smoke
  test on CI goes to the roadmap's maintenance backlog.

## Consequences

- LearnOpenGL's code maps almost directly onto ours, except for GLM (our math) and their y-up 2D
  examples (we flip y in the projection).
- Generated glad code is excluded from formatting and clang-tidy.
- A broken GL call can pass CI. Running `hello_quads` locally is part of verifying render changes.
- Column-major matrices are indexed `m.columns[c][r]`, which reads transposed compared to math
  textbooks; the `Mat4` header explains it.
- Shaders are written in the GLSL ES 3.00 subset (ADR-0003), with the `#version` line chosen per
  platform at load time.

## Revisit when

- The horror game starts 3D work (add perspective projection, depth buffer, meshes to the low layer).
- The web build starts (ES 3.0 context, `#version 300 es`).
- A GL bug reaches `main` because CI could not see it (add the software-GL smoke test).
