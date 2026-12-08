# ADR-0012: Text rendering (bitmap atlas, stb_truetype) and asset files

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Milestone M4 adds text: labels, menus, numbers. The GPU cannot draw a font file directly. Each
character's shape (a *glyph*) is first rasterized into an image, the glyphs are packed into one
texture (the *atlas*), and text is drawn as one textured quad per character with the 2D renderer
(ADR-0011).

Five questions: what kind of atlas, where the rasterizer comes from, which characters, which
fonts, and how programs find font files (the first *assets* carcosa loads from disk).

Constraints: network-simulation is a 2D game with UI and node labels on a zoomable world; it may be
translated (the owner is Portuguese-speaking); fonts shipped in a commercial game need a license
that allows it; programs are started from different working directories (terminal, VS Code,
Steam).

## Options considered

### 1. Atlas type

#### Option 1A: bitmap atlas at a fixed pixel size (stb_truetype)

- Pros: simplest; crisp at its size; drawn by the existing `Renderer2D` with no changes.
- Cons: blurry when scaled up, and blocky down; each size needs its own atlas.

#### Option 1B: signed distance field (SDF) atlas (stb_truetype)

Each pixel stores the distance to the glyph's edge; a special shader turns that into sharp edges
at any scale.

- Pros: one atlas looks sharp at any zoom; outlines and glows are cheap.
- Cons: a second shader mode in the renderer; slightly rounded corners at small sizes; harder to
  understand first.

#### Option 1C: FreeType + HarfBuzz

- Pros: the best rasterization quality and hinting; HarfBuzz shapes complex scripts (Arabic, Indic).
- Cons: two large C libraries; complex-script support is not needed by the planned games.

### 2. Source of stb_truetype

- **Vendor the single header** in `third_party/stb/`. Pros: one readable file; same approach as
  glad (ADR-0011). Cons: updating means replacing the file by hand.
- **FetchContent the stb repository.** Pros: consistent with Catch2 and SDL. Cons: downloads about
  60 libraries to use one.

### 3. Character set

- **ASCII + Latin-1 Supplement (U+0020–U+00FF)**, strings in UTF-8. Pros: English plus accented
  Latin letters (Portuguese, Spanish, French, German); small atlas. Cons: no other scripts.
- **ASCII only.** Pros: smallest. Cons: no accents, so no translations into most Latin languages.
- **Any Unicode, glyphs added on demand (a dynamic atlas).** Pros: Chinese, Japanese, anything.
  Cons: far more work (atlas packing at runtime, fallback fonts); not needed yet.

### 4. Fonts

Fonts must allow redistribution in a commercial game; the SIL Open Font License (OFL) does.

- **Atkinson Hyperlegible** (proportional, OFL): designed for legibility, for UI and labels.
- **JetBrains Mono** (monospaced, OFL): a terminal look that suits a networking game; aligned
  columns for numbers.
- System fonts: not redistributable and different on each machine; rejected.

### 5. Finding asset files

- **Copy `assets/` next to each executable at build time, locate it from the executable's folder
  at runtime.** Pros: works from any working directory; how shipped games are laid out; assets can
  change without recompiling. Cons: needs file reading and the executable's folder (pulled forward
  from M6).
- **Embed assets into the executable at build time** (generated C++ arrays). Pros: nothing to
  find at runtime. Cons: every asset change needs a rebuild; executables grow; not how a game
  ships its content.
- **Paths relative to the working directory.** Pros: no code. Cons: breaks as soon as the program
  is started from another folder; rejected.

## Decision

- **Atlas: option 1A.** `load_font(context, bytes, pixel_height)` rasterizes the font at one pixel
  height into an RGBA texture (white, with the glyph coverage in alpha), so text is drawn by
  `Renderer2D` like any textured quad, and tinted by the quad color. Text that must stay crisp on
  a zoomable world is drawn in screen space at `world_to_screen` positions. SDF (1B) can be added
  later behind the same API if needed.
- **stb_truetype is vendored** in `third_party/stb/` with a README (version, license).
- **Characters: U+0020–U+00FF**, text given as UTF-8. Characters outside the atlas draw as `?`.
- **Fonts: both** Atkinson Hyperlegible and JetBrains Mono, in `assets/fonts/` with their OFL
  license files and SHA256 hashes recorded in `assets/README.md`. Atkinson Hyperlegible comes
  from the google/fonts repository at a pinned commit; JetBrains Mono from JetBrains' official
  release, because google/fonts only has it as a variable font, which stb_truetype does not fully
  support.
- **Assets: copied next to executables** by a CMake helper (`carcosa_copy_assets(target)`), found
  at runtime through `platform::executable_directory()` (SDL's base path), read with
  `core::read_file()`, which returns `Result<std::vector<u8>>`.
- **Layout:** `draw_text` places text by its top-left corner, handles `\n`, and applies the font's
  kerning; `measure_text` returns the size for centering and alignment.

## Consequences

- Each font size used is a separate `Font` (one atlas each). A few sizes per game is cheap.
- Scaled text (zoomed world) blurs; labels on the world are drawn in screen space instead.
- Asset files live outside the executable; a shipped game must ship its `assets/` folder, and the
  third-party notices list the fonts' OFL licenses.
- `core` gains file reading earlier than planned; M6 builds on it (asset paths, JSON, images).

## Revisit when

- Large or animated text scaling is needed (add SDF, option 1B).
- A translation needs a script outside Latin-1 (dynamic atlas or fallback fonts, option 3C).
- Text shaping quality becomes a problem (FreeType/HarfBuzz, option 1C).
