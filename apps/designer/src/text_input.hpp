#pragma once

// A text field that edits a std::string.
//
// ImGui::InputText writes into a char buffer of fixed size. With
// ImGuiInputTextFlags_CallbackResize it asks for a bigger one when the text
// grows: the std::string grows, and ImGui is given its new buffer. Dear
// ImGui's misc/cpp/imgui_stdlib does the same; this is the one function of it
// the editor needs.

#include <string>

namespace netsim::designer {

// Shows `text` in a field, with `hint` in grey while it is empty. Returns true
// when the user changed the text this frame.
bool input_text(const char* id, const char* hint, std::string& text);

} // namespace netsim::designer
