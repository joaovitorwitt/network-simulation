# assets

Files the program loads at runtime. The build copies this folder next to each executable that calls
`netsim_copy_assets(<target>)` in CMake (`cmake/Assets.cmake`); code finds the files with
`engine::platform::asset_path("fonts/...")`. Why this layout: carcosa
[ADR-0012](../docs/decisions/carcosa/0012-text-rendering-and-assets.md). The fonts came with the
engine code copied from carcosa v0.1.0
([ADR-0005](../docs/decisions/0005-one-time-copy-of-the-carcosa-engine.md)).

Every file here records where it came from and its license. They are listed in
`THIRD_PARTY_NOTICES.txt`, which ships with the program.

## fonts/

Both fonts use the SIL Open Font License 1.1 (OFL), which allows using, embedding and
redistributing them, including in commercial software; the license text travels with the font.

| File | Font | Source | SHA256 |
|---|---|---|---|
| `AtkinsonHyperlegible-Regular.ttf` | Atkinson Hyperlegible Regular, by the Braille Institute of America | google/fonts at commit `5026800714d07231937d92eb4cceabf06e05d74e`, `ofl/atkinsonhyperlegible/` | `7fb917c89019896d0b52ee84b7cbb3304c18cb90b19a62f5e32712bd23e97669` |
| `AtkinsonHyperlegible-OFL.txt` | its license | same folder, `OFL.txt` | `f32d22b3908fcad2c86a74000614ec22e6a7f66ea7e867e616026a27aebdc143` |
| `JetBrainsMono-Regular.ttf` | JetBrains Mono Regular 2.304 | JetBrains' release `v2.304`, `JetBrainsMono-2.304.zip` (SHA256 `6f6376c6ed2960ea8a963cd7387ec9d76e3f629125bc33d1fdcd7eb7012f7bbf`), file `fonts/ttf/JetBrainsMono-Regular.ttf` | `a0bf60ef0f83c5ed4d7a75d45838548b1f6873372dfac88f71804491898d138f` |
| `JetBrainsMono-OFL.txt` | its license | same zip, `OFL.txt` | `30f0c136e3c88e422d0791acd97238870f9054a9729bc34cf2ff0d4ed8cac4ad` |

JetBrains Mono comes from JetBrains' own release because google/fonts only has it as a *variable*
font (one file containing every weight), which stb_truetype does not fully support; the release
has separate static files per weight.

To check a file: `sha256sum assets/fonts/<file>` (Git Bash, Linux, macOS) or
`Get-FileHash assets/fonts/<file>` (PowerShell).
