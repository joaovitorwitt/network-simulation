# stb

Two single-header libraries by Sean Barrett:

- **stb_truetype** reads TrueType fonts (`.ttf`) and rasterizes glyphs into bitmaps; the render
  module uses it to build font atlases. Why: [carcosa ADR-0012](../../docs/decisions/carcosa/0012-text-rendering-and-assets.md).
- **stb_image** decodes images; the data module uses it for PNG files only. Why:
  [carcosa ADR-0014](../../docs/decisions/carcosa/0014-data-files-json-images-saves.md).

## Origin

Both files are unmodified except line endings (LF), from https://github.com/nothings/stb at commit
`6b5799bae8a1fe3792691ef4b72ae26434c3e799` (2026-11-19):

| File | Version | SHA256 (with LF line endings) |
|---|---|---|
| `include/stb_truetype.h` | 1.28 | `428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f` |
| `include/stb_image.h` | 2.34 | `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020` |

Download URL pattern:
`https://raw.githubusercontent.com/nothings/stb/<commit>/<file name>`

`stb_truetype.c` and `stb_image.c` are ours: each compiles one implementation (see
`CMakeLists.txt`, which also sets stb_image's options, `STBI_ONLY_PNG` and `STBI_NO_STDIO`).

To update: download the files from a newer commit, convert to LF, update the commit, versions and
hashes above, rebuild, run the tests and run `hello_text` and `hello_quads`.

## License

Dual-licensed: public domain (Unlicense) or MIT, at our choice. The text is at the end of each
header. Commercial use is allowed; a shipped program lists them in its third-party notices.

## Security note

Both libraries trust their input: a malformed or malicious font or image can make them read out
of bounds. The engine only loads fonts and images shipped with the program, never files from users or
the network. Loading user-provided images (for example icons in a network design) requires
revisiting carcosa ADR-0014 first.
