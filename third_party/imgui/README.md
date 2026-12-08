# Dear ImGui glue

Dear ImGui itself is downloaded by FetchContent (`cmake/Dependencies.cmake`, version
1.93.1, pinned by SHA256) and built by the `engine_imgui` target in
`engine/debug_ui/CMakeLists.txt`. Why ImGui and its official backends:
[carcosa ADR-0013](../../docs/decisions/carcosa/0013-debug-ui-dear-imgui.md).

This folder only holds `imgui_impl_opengl3_glad.cpp`, which compiles ImGui's OpenGL 3 backend with
glad as its OpenGL loader (see the comment in the file).

## License

Dear ImGui is MIT-licensed (Copyright (c) 2014-2026 Omar Cornut); the text is `LICENSE.txt` in the
downloaded source (`build/<preset>/_deps/imgui-src/`). A shipped program lists it in its third-party
notices.
