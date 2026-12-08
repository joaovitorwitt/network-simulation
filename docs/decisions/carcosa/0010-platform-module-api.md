# ADR-0010: Platform module API: SDL3 hidden, RAII owners, polled input

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

`carcosa::platform` (milestone M2) gives games a window, operating-system events and keyboard and
mouse input. Underneath it uses SDL3 (ADR-0004 lists `platform` as the only module allowed to
talk to the operating system). Games call these building blocks from their own loop (ADR-0009),
which advances the world in fixed steps: a frame can run zero, one or several steps.

Three questions shape the whole API:

1. Do games see SDL types, or only carcosa types?
2. How are the SDL library itself and each window created and released?
3. How does input reach the game, given that a frame may run zero or several steps?

Later modules also matter: Dear ImGui (M5) needs the raw SDL window and SDL events, and the
render module (M3) needs to create an OpenGL context on the window.

## Options considered

### 1. Do games see SDL?

#### Option 1A: hide SDL completely

Games see only carcosa types (`Window`, `Key::Space`). SDL headers are included only in
`engine/platform/src/`.

- Pros: games never include SDL, so SDL could be replaced (for example by a native web backend)
  without changing them; consistent carcosa naming everywhere; faster compilation of game code.
- Cons: every SDL feature a game needs must be wrapped first (keys must be mapped to our own
  enum); modules that genuinely need SDL (ImGui integration) have no way in.

#### Option 1B: expose SDL types

`Window` holds an `SDL_Window*` that games use directly; games read `SDL_Event`s.

- Pros: no wrapping work; all of SDL is available at once.
- Cons: SDL spreads into every game, so it can never be replaced; two naming styles mixed; the
  `platform` module adds little over using SDL directly.

#### Option 1C: hide SDL, with a separate escape-hatch header

As 1A, plus `carcosa/platform/sdl_access.hpp`, which returns the underlying `SDL_Window*` and
lets other engine modules see raw events. Only engine modules that integrate SDL-based libraries
include it; games are not meant to.

- Pros: games stay SDL-free; ImGui and the OpenGL context can still be wired up; the escape hatch
  is one clearly named file, easy to audit.
- Cons: a discipline rule ("games do not include `sdl_access.hpp`") enforced in review only.

### 2. Creating and releasing SDL and windows

#### Option 2A: RAII owners

`init_platform()` returns a `Platform` object that calls `SDL_Init` and, when it goes out of scope,
`SDL_Quit`. `create_window()` returns a `Window` that closes itself when it goes out of scope.
Both are move-only (they cannot be copied, because two copies would close the same window twice).
Internally a `Window` holds a `std::unique_ptr` with a custom deleter, so no hand-written
destructor or move operations are needed (the "rule of zero").

- Pros: impossible to forget to release, including on early returns; follows ADR-0001's "use
  RAII owners"; `unique_ptr` handles the tricky parts.
- Cons: the owner must learn move semantics and custom deleters; destruction order matters
  (windows must be destroyed before `Platform`; declaring them in that order does it).

#### Option 2B: C-style handles with explicit create and destroy

`WindowId w = create_window(...); ... destroy_window(w);`

- Pros: explicit and familiar from C and SDL; no move semantics.
- Cons: forgetting `destroy_window` leaks; calling it twice, or using a window after destroying
  it, is undefined behavior; every early return needs cleanup code.

#### Option 2C: implicit global initialization

SDL is initialized automatically on the first `create_window` and shut down at program exit.

- Pros: one less step for games.
- Cons: hidden global state; shutdown order at program exit is hard to control; errors from
  initialization appear in an unexpected place.

### 3. How input reaches the game

#### Option 3A: polled state

`poll_events()` updates an `Input` struct; the game asks questions about it:
`key_down(input, Key::Space)` (held now), `key_pressed` (went down), `key_released`, plus mouse
position, buttons and wheel.

- Pros: simple queries that fit a fixed-step update; no event-handling `switch` in every game;
  easy to test (fill an `Input` by hand and call the update function).
- Cons: the order of events within one frame is lost; typing text (a player name) needs
  events and comes later.

#### Option 3B: an event queue

The game loops over a list of events (`KeyDown`, `MouseMove`, ...) each frame.

- Pros: complete information, including order and text input.
- Cons: every game writes the same event `switch`; events arrive once per frame, but steps run
  zero or several times per frame, so the game must buffer them itself.

#### Option 3C: both

Polled state for gameplay, plus an event list for text input and other cases.

- Pros: each kind of input uses the fitting form.
- Cons: two systems to build and test before either is needed.

### 3b. Which key code identifies a key

- **Scancodes** (physical position on the keyboard): `W` is "the key above `S`" on any layout,
  so WASD controls work on AZERTY and Dvorak keyboards. Right for game controls.
- **Keycodes** (the symbol printed on the key): right for shortcuts such as Ctrl+Z, wrong for
  movement controls.

## Decision

- **SDL visibility: option 1C.** Public headers contain only carcosa types (plus forward
  declarations such as `struct SDL_Window;`, which do not include SDL). SDL is linked to
  `carcosa_platform` privately. `carcosa/platform/sdl_access.hpp` gives other engine modules
  (render, debug UI) the raw `SDL_Window*`; games do not include it.
- **Ownership: option 2A.** `Result<Platform> init_platform()` and
  `Result<Window> create_window(const WindowDesc&)`, both move-only RAII owners built on
  `std::unique_ptr` with custom deleters. Failures are returned as `Result` (ADR-0008) with SDL's
  error message.
- **Input: option 3A, with transitions kept until consumed.** `poll_events(platform, input)`
  updates an `Input` struct:
  - **Held state** (`key_down`, mouse buttons, mouse position) always reflects the latest events.
  - **Transitions** (`key_pressed`, `key_released`, mouse wheel movement) accumulate across
    frames until the game calls `clear_input_transitions(input)` after running a step.

  This is what makes polled input correct with a fixed timestep. A frame that runs no steps
  keeps a key press for the next step instead of losing it. A frame that runs several steps
  clears the press after the first step, so it is handled once, not once per step.
  - Window events are part of `Input` too: `quit_requested` (the close button) and the current
    window size.
- **Keys: scancodes**, mapped to our own `enum class Key` (letters, digits, arrows, function
  keys, modifiers, Space, Enter, Escape, Tab, Backspace). Keys are added to the enum as needed.
- **Testing:** platform tests use SDL's `dummy` video driver, which creates windows only in
  memory, so they run on CI machines without a screen. Input mapping is tested by pushing
  synthetic SDL events (`SDL_PushEvent`) and polling them.

## Consequences

- Game code includes only carcosa headers, and SDL can be replaced later without changing games.
- Every new kind of input or window feature a game needs (gamepads, text input, fullscreen,
  clipboard) has to be wrapped first. It is added when a game needs it.
- `Platform` must outlive every `Window`; in `main()` that means declaring the platform first.
- Games must call `clear_input_transitions` after each step. Forgetting it makes a key press
  look pressed forever; calling it once per frame instead of once per step brings back the double
  handling described above. The future `carcosa::run()` will do this automatically.
- `sdl_access.hpp` must not appear in game code; this is checked in review.

## Revisit when

- A game needs text input or event order (add an event list, option 3C).
- A second backend is planned (web without SDL, consoles): check that nothing SDL-specific leaked
  into public headers.
- Gamepads are needed (add a gamepad state next to keyboard and mouse).
