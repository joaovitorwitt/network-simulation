#include "engine/platform/input.hpp"

#include <SDL3/SDL.h>

#include <cstddef>

#include "engine/core/assert.hpp"
#include "engine/core/types.hpp"
#include "engine/platform/platform.hpp"
#include "platform_state.hpp"

namespace engine::platform {

namespace {

// Translates SDL's scancode to our Key. SDL numbers letters, digits and function
// keys consecutively, so those are computed from an offset; the rest are listed.
Key key_from_scancode(SDL_Scancode scancode) {
    const int code = static_cast<int>(scancode);
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
        return static_cast<Key>(static_cast<int>(Key::A) + (code - SDL_SCANCODE_A));
    }
    // SDL orders the digit row 1, 2, ..., 9, 0, as on the keyboard.
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) {
        return static_cast<Key>(static_cast<int>(Key::Num1) + (code - SDL_SCANCODE_1));
    }
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) {
        return static_cast<Key>(static_cast<int>(Key::F1) + (code - SDL_SCANCODE_F1));
    }
    switch (scancode) {
        case SDL_SCANCODE_0:
            return Key::Num0;
        case SDL_SCANCODE_SPACE:
            return Key::Space;
        case SDL_SCANCODE_RETURN:
            return Key::Enter;
        case SDL_SCANCODE_ESCAPE:
            return Key::Escape;
        case SDL_SCANCODE_TAB:
            return Key::Tab;
        case SDL_SCANCODE_BACKSPACE:
            return Key::Backspace;
        case SDL_SCANCODE_DELETE:
            return Key::Delete;
        case SDL_SCANCODE_LEFT:
            return Key::Left;
        case SDL_SCANCODE_RIGHT:
            return Key::Right;
        case SDL_SCANCODE_UP:
            return Key::Up;
        case SDL_SCANCODE_DOWN:
            return Key::Down;
        case SDL_SCANCODE_LSHIFT:
            return Key::LeftShift;
        case SDL_SCANCODE_RSHIFT:
            return Key::RightShift;
        case SDL_SCANCODE_LCTRL:
            return Key::LeftCtrl;
        case SDL_SCANCODE_RCTRL:
            return Key::RightCtrl;
        case SDL_SCANCODE_LALT:
            return Key::LeftAlt;
        case SDL_SCANCODE_RALT:
            return Key::RightAlt;
        default:
            return Key::Unknown;
    }
}

// SDL numbers mouse buttons from 1 (SDL_BUTTON_LEFT) to 5 (SDL_BUTTON_X2), in
// the same order as our MouseButton. Returns false for buttons we do not track.
bool mouse_button_from_sdl(Uint8 sdl_button, MouseButton& button) {
    if (sdl_button < SDL_BUTTON_LEFT || sdl_button > SDL_BUTTON_X2) {
        return false;
    }
    button = static_cast<MouseButton>(sdl_button - SDL_BUTTON_LEFT);
    return true;
}

void press(ButtonState& state) {
    state.down = true;
    state.pressed = true;
}

void release(ButtonState& state) {
    state.down = false;
    state.released = true;
}

ButtonState& key_state(Input& input, Key key) {
    return input.keys[static_cast<std::size_t>(key)];
}

const ButtonState& key_state(const Input& input, Key key) {
    NETSIM_ASSERT(key < Key::Count, "invalid key");
    return input.keys[static_cast<std::size_t>(key)];
}

ButtonState& button_state(Input& input, MouseButton button) {
    return input.mouse_buttons[static_cast<std::size_t>(button)];
}

const ButtonState& button_state(const Input& input, MouseButton button) {
    NETSIM_ASSERT(button < MouseButton::Count, "invalid mouse button");
    return input.mouse_buttons[static_cast<std::size_t>(button)];
}

void handle_event(const SDL_Event& event, Input& input) {
    switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            input.quit_requested = true;
            break;

        case SDL_EVENT_KEY_DOWN:
            // Holding a key makes the operating system repeat KEY_DOWN events (for
            // typing). For a key binding, only the first one is a press.
            if (!event.key.repeat) {
                press(key_state(input, key_from_scancode(event.key.scancode)));
            }
            break;
        case SDL_EVENT_KEY_UP:
            release(key_state(input, key_from_scancode(event.key.scancode)));
            break;

        case SDL_EVENT_MOUSE_MOTION:
            input.mouse_x = event.motion.x;
            input.mouse_y = event.motion.y;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            MouseButton button = MouseButton::Left;
            if (mouse_button_from_sdl(event.button.button, button)) {
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    press(button_state(input, button));
                } else {
                    release(button_state(input, button));
                }
            }
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            // Some systems ("natural scrolling") report the wheel inverted and say
            // so in `direction`; undo it so positive y always means "scroll up".
            const f32 sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
            input.wheel_x += sign * event.wheel.x;
            input.wheel_y += sign * event.wheel.y;
            break;
        }

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            // While another program has focus, key releases go to that program. Release
            // everything now so no key stays "down" forever after Alt+Tab.
            for (ButtonState& state : input.keys) {
                if (state.down) {
                    release(state);
                }
            }
            for (ButtonState& state : input.mouse_buttons) {
                if (state.down) {
                    release(state);
                }
            }
            break;

        default:
            // Events we do not use yet.
            break;
    }
}

} // namespace

// Platform is taken by non-const reference on purpose: polling consumes the
// platform's event queue, a change C++ cannot see because it happens inside SDL.
void poll_events(Platform& platform, Input& input) {
    NETSIM_ASSERT(platform.state != nullptr, "poll_events needs an initialized Platform");

    SDL_Event event;
    // SDL_PollEvent takes the next event out of SDL's queue; it returns false
    // when the queue is empty.
    while (SDL_PollEvent(&event)) {
        // Engine modules (the debug UI) see every event first, unchanged.
        if (platform.state->event_hook != nullptr) {
            platform.state->event_hook(event, platform.state->event_hook_user_data);
        }
        handle_event(event, input);
    }
    // Key::Unknown collects every key we do not track; it is never meaningful.
    key_state(input, Key::Unknown) = ButtonState{};
}

void clear_input_transitions(Input& input) {
    for (ButtonState& state : input.keys) {
        state.pressed = false;
        state.released = false;
    }
    for (ButtonState& state : input.mouse_buttons) {
        state.pressed = false;
        state.released = false;
    }
    input.wheel_x = 0.0f;
    input.wheel_y = 0.0f;
}

bool key_down(const Input& input, Key key) {
    return key_state(input, key).down;
}

bool key_pressed(const Input& input, Key key) {
    return key_state(input, key).pressed;
}

bool key_released(const Input& input, Key key) {
    return key_state(input, key).released;
}

bool mouse_button_down(const Input& input, MouseButton button) {
    return button_state(input, button).down;
}

bool mouse_button_pressed(const Input& input, MouseButton button) {
    return button_state(input, button).pressed;
}

bool mouse_button_released(const Input& input, MouseButton button) {
    return button_state(input, button).released;
}

} // namespace engine::platform
