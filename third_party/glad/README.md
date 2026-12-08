# glad (generated OpenGL loader)

OpenGL functions are provided by the graphics driver, so a program must ask for each function's
address at runtime. These files do that for every OpenGL 3.3 core function, plus the
`GL_KHR_debug` extension (driver error messages). They are **generated code: never edit them by
hand**; regenerate instead. Why glad, and why committed: [carcosa ADR-0011](../../docs/decisions/carcosa/0011-render-module-loader-layers-math-coordinates.md).

## How these files were generated

- glad 2.0.8 (`pip install glad2==2.0.8`, in a temporary virtual environment), on 2026-11-28.
- Command:

  ```sh
  python -m glad --api="gl:core=3.3" --extensions="GL_KHR_debug" --reproducible --out-path=<out> c
  ```

- `--reproducible` uses the OpenGL specification bundled with glad (no download) and leaves out
  the generation date, so running the same command again produces identical files.
- The same configuration in glad's web generator:
  https://gen.glad.sh/#api=gl%3Acore%3D3.3&extensions=GL_KHR_debug&generator=c&options=

To regenerate (for example, to add an extension): run the command with the new options, replace
`include/` and `src/` with the output, update this file, and build all presets.

## Using it

The loader has no built-in way to find OpenGL (`LOADER = False`); the render module passes it
SDL's function lookup after creating an OpenGL context:

```c
gladLoadGL((GLADloadfunc)SDL_GL_GetProcAddress);
```

## Licenses

| File | License |
|---|---|
| `include/glad/gl.h`, `src/gl.c` | Generated code: (WTFPL or CC0-1.0, i.e. public domain) and Apache-2.0 for the parts derived from the Khronos specification. See the `SPDX-License-Identifier` line in each file. |
| `include/KHR/khrplatform.h` | Khronos Group, MIT-style license (in the file). |

All are permissive and allow commercial use. A shipped program must list them in its third-party
notices.
