# ADR-0014: Data files: JSON with yyjson, PNG with stb_image, and save files

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Milestone M6 lets games load their content from files instead of code: levels and tuning values
as text, sprites as images. network-simulation also needs to save progress and settings.

Reading files already exists (`core::read_file` and `platform::asset_path`, ADR-0012). The open
questions are which JSON library to use, how games reach it, how images are decoded, where this code
lives and whether writing files (save files) belongs in this milestone.

Constraints: no exceptions in engine code (ADR-0001), so a malformed file must become a
`Result` error, never a crash; games see carcosa types, not third-party APIs, where practical
(ADR-0010); `math` and `physics` never depend on `platform` or `render` (ADR-0004); dependencies are
pinned (ADR-0002).

## Options considered

### 1. JSON library

- **A. nlohmann/json.** Pros: the most popular C++ JSON library, with the most pleasant syntax
  (`j["speed"]`); can parse without throwing (`json::parse(text, nullptr, false)`). Cons: built
  around exceptions. With exceptions disabled (`JSON_NOEXCEPTION`), reading a missing field or a
  value of the wrong type calls `abort()`, so a typo in a level file crashes the game. The
  non-throwing parse reports only "discarded", without the position of the error. A single header
  of about 25,000 lines, slow to compile.
- **B. yyjson.** Pros: written in C, no exceptions, which matches the C-like subset; parse errors
  carry a message and a byte position (turned into line and column); reads and writes; optional
  comments and trailing commas for hand-edited files; very fast; small (two files); MIT license;
  has a CMake build. Cons: a C API, so documents are freed by hand (our wrapper does it); fewer
  tutorials than nlohmann.
- **C. simdjson.** Pros: the fastest parser; has an error-code API without exceptions. Cons:
  read-only, and saves need writing; complex; its speed does not matter for files of a few
  kilobytes.
- **D. RapidJSON.** Pros: no exceptions; widely used. Cons: last release in 2016; slow
  maintenance; an awkward API.
- **E. Glaze.** Pros: reads JSON straight into structs through compile-time reflection. Cons:
  requires C++23; heavy templates, against ADR-0001.
- **F. Our own parser.** Pros: no dependency; good learning material. Cons: days of work and its
  own bugs; writing would come later. Kept as a possible study exercise.
- **G. A format other than JSON** (TOML with toml++, or our own). Pros: TOML is friendlier to edit
  by hand. Cons: fewer tools; level editors and scripts produce JSON more easily.

### 2. How games use JSON

- **(a) yyjson directly.** Pros: no code of ours. Cons: games depend on a C API and repeat type
  checks and error messages by hand.
- **(b) A thin carcosa layer.** A `JsonDocument` owner frees itself; typed getters return `Result`,
  and errors name the file and the path of the value, for example
  `levels/demo.json: nodes[2].x: expected a number, found a string`. yyjson stays reachable for
  anything the layer lacks (the handles are raw yyjson pointers). Pros: good errors everywhere for
  little code. Cons: a second API to learn next to yyjson's documentation.
- **(c) A complete carcosa JSON DOM.** Pros: yyjson fully hidden. Cons: much more code that only
  restates a good library.

### 3. Reading the hand-edited extensions

- **Strict JSON.** Pros: every tool accepts the files. Cons: no way to comment a level file.
- **Comments and trailing commas allowed** (yyjson flags). Pros: notes inside level files; adding
  a line to a list does not mean fixing the comma on the line above. Cons: some strict tools reject
  such files (most editors understand them as "JSON with comments").
- **A UTF-8 byte order mark (BOM).** Some Windows editors and Windows PowerShell 5 start UTF-8
  files with three marker bytes (`EF BB BF`); strict JSON forbids them. Rejecting them: a file
  saved from such an editor fails with "byte order mark is not supported", which is confusing.
  Skipping them: no downside for reading (found while testing the sample).

### 4. Image decoding

- **stb_image.** Pros: one header, the same vendoring as stb_truetype (ADR-0012); building with
  `STBI_ONLY_PNG` keeps it small. Cons: not hardened against malicious files.
- **SDL3_image.** Pros: many formats; SDL's team. Cons: another library to build; ties image
  decoding to SDL, which `data` should not depend on.
- **lodepng.** Pros: PNG only; clean C++. Cons: a second style next to stb.
- **libpng.** Pros: the reference implementation. Cons: needs zlib; heavy to build.

### 5. Where the code lives

- **A new module `carcosa::data`, depending only on `core`.** JSON and PNG decoding produce plain
  data (a document, an `Image` with pixels in memory), unit-tested without a GPU. A game passes the
  pixels to `render::create_texture`. Pros: `render` stays independent of file formats; tools and
  tests use `data` without a window. Cons: one more module.
- **In `core`.** Pros: no new module. Cons: `core` would download yyjson and compile stb_image for
  every user of `core`, including `math`-only tools.
- **Image loading in `render`** (`load_texture_file`). Pros: one call from file to texture. Cons:
  decoding needs no GPU, and tests in CI could not cover it.

### 6. Writing files

- **In M6: `core::write_file` and `platform::user_data_directory`.** `write_file` writes to a
  temporary file next to the target and then renames it over the target, so a crash during a save
  never leaves a half-written save. `user_data_directory` asks SDL for the per-user folder
  (`%APPDATA%\<organization>\<application>` on Windows, under `~/.local/share` on Linux).
  Pros: network-simulation needs saves; the sample can demonstrate them. Cons: a larger milestone.
- **Later.** Pros: M6 stays read-only. Cons: saves are needed soon anyway.
- **Durability:** renaming protects against the program crashing. Surviving a power cut needs
  flushing to disk (`fsync`) too, which is platform-specific; deferred until a game needs it.

## Decision

- **yyjson (option B)**, pinned by FetchContent, built with its file API disabled
  (`YYJSON_DISABLE_FILE`) so that every file goes through `core` and its UTF-8 paths.
- **Thin layer (option b)** in `carcosa/data/json.hpp`: reading (`parse_json`, `load_json_file`,
  `json_field`, `json_element`, `json_as_*`, `json_get_*`) and writing (`JsonBuilder`, which
  produces indented text for `write_text_file`).
- **Comments, trailing commas and a UTF-8 byte order mark are accepted** when reading; writing
  always produces strict JSON (without a byte order mark).
- **stb_image** vendored next to stb_truetype in `third_party/stb`, compiled with `STBI_ONLY_PNG`
  and `STBI_NO_STDIO` (files are read by `core`). `decode_png` and `load_png_file` return an
  `Image` (RGBA, rows from top to bottom, matching the texture coordinates of ADR-0011).
- **New module `carcosa::data`** (depends on `core`), option `CARCOSA_BUILD_DATA` (on by default).
- **Writing in M6:** `core::write_file`, `core::write_text_file` (temporary file and rename) and
  `platform::user_data_directory(organization, application)`.

## Consequences

- A malformed level or save file produces an error message with a file name, line and column (parse
  errors) or a value path (wrong or missing values). The game decides what to do: log it, show it,
  or fall back to defaults.
- Every value read from JSON is checked; the code is longer than with nlohmann, but a typo cannot
  crash the game.
- Images are decoded on the CPU in `data` and uploaded by `render`, so a texture costs two calls.
  A helper that combines them can be added to the game or later to the engine.
- stb_image trusts its input. carcosa loads only images shipped with the game. Loading images made
  by players (Steam Workshop, mods) requires revisiting this decision.

## Revisit when

- Players can share content (Steam Workshop): replace or sandbox stb_image; consider stricter
  JSON limits (nesting depth, file size).
- A power cut corrupting a save becomes a real report: add flushing to disk in `write_file`.
- Data files grow large or many: consider a binary format for shipped data.
- Games need formats beyond PNG (for example JPEG photos): enable them in stb_image.
