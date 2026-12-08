// Glue: compiles Dear ImGui's OpenGL 3 backend with glad as its OpenGL loader
// (carcosa ADR-0013), instead of the small loader the backend bundles. One loader for
// the whole program means OpenGL functions are looked up once, the same way.
//
// IMGUI_IMPL_OPENGL_LOADER_CUSTOM tells the backend not to include its own
// loader and to expect the OpenGL declarations to exist already; including
// glad first provides them. The backend's source is then compiled as part of
// this file.

#include <glad/gl.h>

#define IMGUI_IMPL_OPENGL_LOADER_CUSTOM
#include "imgui_impl_opengl3.cpp" // NOLINT(bugprone-suspicious-include)
