#pragma once

// Events and input, as polled state. See carcosa ADR-0010.
//
//     Input input{};
//     while (!input.quit_requested) {
//         poll_events(platform.value(), input);
//         const u32 steps = fixed_timestep_advance(timestep, stopwatch_lap(frame));
//         for (u32 i = 0; i < steps; ++i) {
//             if (key_pressed(input, Key::Space)) { jump(); }
//             update(world, input, to_seconds(timestep.step));
//             clear_input_transitions(input); // this step has seen the presses
//         }
//         draw(world);
//     }
//
// poll_events() reads every event the operating system queued since the last
// call and updates `input`. The application then asks questions about `input`.
//
// Two kinds of information:
// - Held state (key_down, mouse position) always reflects the latest events.
// - Transitions (key_pressed, key_released, wheel movement) accumulate until the
//   application calls clear_input_transitions() after running a step. A frame that runs
//   no step keeps them for the next one, and a frame that runs several steps
//   clears them after the first, so each press is handled exactly once.

#include <array>
#include <cstddef>

#include "engine/core/types.hpp"
#include "engine/platform/platform.hpp"

namespace engine::platform {

// Keys, identified by their physical position (scancode), not by the symbol
// printed on them: Key::W is "the key above S" on every keyboard layout, so WASD
// controls work on AZERTY and Dvorak keyboards too. Names follow a US layout.
// Keys are added here as applications need them.
enum class Key : u8 {
    Unknown,
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Num0,
    Num1,
    Num2,
    Num3,
    Num4,
    Num5,
    Num6,
    Num7,
    Num8,
    Num9,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    Space,
    Enter,
    Escape,
    Tab,
    Backspace,
    Delete,
    Left,
    Right,
    Up,
    Down,
    LeftShift,
    RightShift,
    LeftCtrl,
    RightCtrl,
    LeftAlt,
    RightAlt,
    Count, // number of keys above; not a key
};

enum class MouseButton : u8 {
    Left,
    Middle,
    Right,
    X1,    // the "back" side button
    X2,    // the "forward" side button
    Count, // number of buttons above; not a button
};

inline constexpr std::size_t KeyCount = static_cast<std::size_t>(Key::Count);
inline constexpr std::size_t MouseButtonCount = static_cast<std::size_t>(MouseButton::Count);

// The state of one key or button.
struct ButtonState {
    bool down = false;     // held right now
    bool pressed = false;  // went down since the last clear_input_transitions()
    bool released = false; // went up since the last clear_input_transitions()
};

struct Input {
    // The user asked to close the program: the window's close button, Alt+F4,
    // or Cmd+Q on macOS. It stays true; the application decides when to stop.
    bool quit_requested = false;

    std::array<ButtonState, KeyCount> keys{};
    std::array<ButtonState, MouseButtonCount> mouse_buttons{};

    // Mouse position inside the window, in screen coordinates, from the
    // top-left corner (y grows downward).
    f32 mouse_x = 0.0f;
    f32 mouse_y = 0.0f;

    // Wheel movement since the last clear_input_transitions(). Positive y is
    // away from the user ("scroll up"), positive x is to the right.
    f32 wheel_x = 0.0f;
    f32 wheel_y = 0.0f;
};

// Processes all pending operating-system events and updates `input`.
// Call it once per frame, before running the frame's fixed steps.
void poll_events(Platform& platform, Input& input);

// Clears pressed/released flags and wheel movement. Call it after each fixed
// step that has had the chance to react to them.
void clear_input_transitions(Input& input);

[[nodiscard]] bool key_down(const Input& input, Key key);
[[nodiscard]] bool key_pressed(const Input& input, Key key);
[[nodiscard]] bool key_released(const Input& input, Key key);

[[nodiscard]] bool mouse_button_down(const Input& input, MouseButton button);
[[nodiscard]] bool mouse_button_pressed(const Input& input, MouseButton button);
[[nodiscard]] bool mouse_button_released(const Input& input, MouseButton button);

} // namespace engine::platform
