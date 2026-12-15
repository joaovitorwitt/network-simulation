#include "text_input.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>

namespace netsim::designer {

namespace {

int resize_text(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* text = static_cast<std::string*>(data->UserData);
        text->resize(static_cast<std::size_t>(data->BufTextLen));
        data->Buf = text->data();
    }
    return 0;
}

} // namespace

bool input_text(const char* id, const char* hint, std::string& text) {
    // A std::string always has room for capacity() characters plus the '\0'.
    return ImGui::InputTextWithHint(id, hint, text.data(), text.capacity() + 1,
                                    ImGuiInputTextFlags_CallbackResize, resize_text, &text);
}

} // namespace netsim::designer
