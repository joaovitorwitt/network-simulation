#include <engine/core/result.hpp>
#include <engine/platform/input.hpp>
#include <engine/platform/platform.hpp>
#include <engine/platform/sdl_access.hpp>

#include <SDL3/SDL.h>
#include <catch2/catch_test_macros.hpp>

using engine::core::Result;
using engine::platform::Input;
using engine::platform::Key;
using engine::platform::MouseButton;
using engine::platform::Platform;

// These tests put synthetic events into SDL's queue with SDL_PushEvent, as if
// the operating system had sent them, then check what poll_events makes of
// them. Tests may use SDL directly; applications may not (carcosa ADR-0010).

namespace {

void push(SDL_Event event) {
    REQUIRE(SDL_PushEvent(&event));
}

void push_type(SDL_EventType type) {
    SDL_Event event{};
    event.type = type;
    push(event);
}

void push_key(SDL_EventType type, SDL_Scancode scancode, bool repeat = false) {
    SDL_Event event{};
    event.type = type;
    event.key.scancode = scancode;
    event.key.down = type == SDL_EVENT_KEY_DOWN;
    event.key.repeat = repeat;
    push(event);
}

void push_mouse_button(SDL_EventType type, Uint8 button) {
    SDL_Event event{};
    event.type = type;
    event.button.button = button;
    event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    push(event);
}

// Every test needs a headless platform and a fresh Input.
struct Fixture {
    Result<Platform> platform = engine::platform::init_platform({.headless = true});
    Input input{};

    void poll() {
        REQUIRE(platform.has_value());
        engine::platform::poll_events(platform.value(), input);
    }
};

} // namespace

TEST_CASE("poll_events with no events changes nothing", "[platform][input]") {
    Fixture f;

    f.poll();

    CHECK_FALSE(f.input.quit_requested);
    CHECK_FALSE(engine::platform::key_down(f.input, Key::Space));
}

TEST_CASE("a quit event sets quit_requested", "[platform][input]") {
    Fixture f;

    push_type(SDL_EVENT_QUIT);
    f.poll();

    CHECK(f.input.quit_requested);
}

TEST_CASE("a key press is down and pressed until transitions are cleared", "[platform][input]") {
    Fixture f;

    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_SPACE);
    f.poll();
    CHECK(engine::platform::key_down(f.input, Key::Space));
    CHECK(engine::platform::key_pressed(f.input, Key::Space));

    // After a step consumed it, the key is still held but no longer "pressed".
    engine::platform::clear_input_transitions(f.input);
    CHECK(engine::platform::key_down(f.input, Key::Space));
    CHECK_FALSE(engine::platform::key_pressed(f.input, Key::Space));

    push_key(SDL_EVENT_KEY_UP, SDL_SCANCODE_SPACE);
    f.poll();
    CHECK_FALSE(engine::platform::key_down(f.input, Key::Space));
    CHECK(engine::platform::key_released(f.input, Key::Space));
}

TEST_CASE("a press survives frames that run no step", "[platform][input]") {
    Fixture f;

    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_W);
    f.poll();
    // A frame with zero fixed steps: no clear. The next frame polls again.
    f.poll();

    CHECK(engine::platform::key_pressed(f.input, Key::W));
}

TEST_CASE("a tap within one frame is still seen as pressed", "[platform][input]") {
    Fixture f;

    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_A);
    push_key(SDL_EVENT_KEY_UP, SDL_SCANCODE_A);
    f.poll();

    CHECK_FALSE(engine::platform::key_down(f.input, Key::A));
    CHECK(engine::platform::key_pressed(f.input, Key::A));
    CHECK(engine::platform::key_released(f.input, Key::A));
}

TEST_CASE("operating-system key repeats are not new presses", "[platform][input]") {
    Fixture f;
    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_D);
    f.poll();
    engine::platform::clear_input_transitions(f.input);

    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_D, true);
    f.poll();

    CHECK(engine::platform::key_down(f.input, Key::D));
    CHECK_FALSE(engine::platform::key_pressed(f.input, Key::D));
}

TEST_CASE("scancodes map to keys", "[platform][input]") {
    Fixture f;

    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Z);
    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_0);
    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_9);
    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F12);
    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_ESCAPE);
    f.poll();

    CHECK(engine::platform::key_down(f.input, Key::Z));
    CHECK(engine::platform::key_down(f.input, Key::Num0));
    CHECK(engine::platform::key_down(f.input, Key::Num9));
    CHECK(engine::platform::key_down(f.input, Key::F12));
    CHECK(engine::platform::key_down(f.input, Key::Escape));
    CHECK_FALSE(engine::platform::key_down(f.input, Key::Y));
}

TEST_CASE("mouse motion, buttons and wheel are tracked", "[platform][input]") {
    Fixture f;

    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.x = 100.0f;
    motion.motion.y = 50.0f;
    push(motion);
    push_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = 1.0f;
    push(wheel);
    push(wheel);
    f.poll();

    CHECK(f.input.mouse_x == 100.0f);
    CHECK(f.input.mouse_y == 50.0f);
    CHECK(engine::platform::mouse_button_down(f.input, MouseButton::Right));
    CHECK(engine::platform::mouse_button_pressed(f.input, MouseButton::Right));
    CHECK_FALSE(engine::platform::mouse_button_down(f.input, MouseButton::Left));
    // Wheel movement adds up until cleared.
    CHECK(f.input.wheel_y == 2.0f);

    engine::platform::clear_input_transitions(f.input);
    CHECK(f.input.wheel_y == 0.0f);
    CHECK(engine::platform::mouse_button_down(f.input, MouseButton::Right));
}

TEST_CASE("losing window focus releases held keys and buttons", "[platform][input]") {
    Fixture f;
    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LSHIFT);
    push_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT);
    f.poll();
    engine::platform::clear_input_transitions(f.input);

    push_type(SDL_EVENT_WINDOW_FOCUS_LOST);
    f.poll();

    CHECK_FALSE(engine::platform::key_down(f.input, Key::LeftShift));
    CHECK(engine::platform::key_released(f.input, Key::LeftShift));
    CHECK_FALSE(engine::platform::mouse_button_down(f.input, MouseButton::Left));
}

namespace {

int hooked_events = 0;
void* hooked_user_data = nullptr;

void counting_hook(const SDL_Event& /*event*/, void* user_data) {
    ++hooked_events;
    hooked_user_data = user_data;
}

} // namespace

TEST_CASE("the SDL event hook sees every event before Input does", "[platform][input]") {
    Fixture f;
    REQUIRE(f.platform.has_value());
    int marker = 0;
    hooked_events = 0;
    engine::platform::set_sdl_event_hook(f.platform.value(), counting_hook, &marker);

    push_key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_SPACE);
    push_type(SDL_EVENT_QUIT);
    f.poll();

    CHECK(hooked_events == 2);
    CHECK(hooked_user_data == &marker);
    // Input is still updated as usual.
    CHECK(engine::platform::key_pressed(f.input, Key::Space));
    CHECK(f.input.quit_requested);

    engine::platform::set_sdl_event_hook(f.platform.value(), nullptr, nullptr);
    push_type(SDL_EVENT_QUIT);
    f.poll();
    CHECK(hooked_events == 2);
}
