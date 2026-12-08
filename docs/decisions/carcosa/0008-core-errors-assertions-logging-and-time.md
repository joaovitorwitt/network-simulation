# ADR-0008: Core utilities: error values, assertions, logging and time

- **Status:** Proposed
- **Date:** 2026-11-28

## Context

Every later module (platform, render, file loading) needs to:

- report errors to its caller, but ADR-0001 rules out exceptions;
- check assumptions while developing ("this index is in range"), and stop loudly when one is false;
- tell the developer what is happening (log messages);
- measure time (frame duration, profiling).

These belong in `carcosa::core`, which depends on nothing (ADR-0004), so they cannot use SDL or
any other library. They must also be testable: a test has to verify that a failed assertion was
detected and that a log message was written, without exceptions and without the program stopping.

The difference between an *error* and an *assertion* matters for everything below:

- An **error** is something that can happen in a correct program: a missing file, a GPU that does
  not support a feature. The caller must handle it.
- A **failed assertion** is a bug: the program reached a state the code says is impossible. There
  is nothing sensible to do except report it and stop.

## Options considered

### 1. How functions report errors

Example: `load_file("level.json")`, which can fail.

#### Option 1A: our own `Result<T>` type

```cpp
Result<Bytes> result = load_file(path);
if (!result) {
    log_error("Could not load {}: {}", path, result.error().message);
}
```

- Pros: the value and the error travel together, so it is impossible to read the value without
  having had the chance to check; `[[nodiscard]]` makes ignoring a result a compiler warning;
  about 100 lines we fully understand and control; same shape as C++23 `std::expected`, so
  switching later is mechanical.
- Cons: one small class template to learn; a little code to maintain.

#### Option 1B: `bool` return, out-parameter, and a "last error" string (the SDL style)

```cpp
Bytes bytes;
if (!load_file(path, &bytes)) {
    log_error("Could not load {}: {}", path, last_error());
}
```

- Pros: plain C style, no templates; familiar from SDL and the C standard library (`errno`).
- Cons: easy to forget the check; the error lives in global state, separated from the call that
  failed, and is overwritten by the next failure (and is a problem with threads); out-parameters
  need a default-constructible type.

#### Option 1C: switch to C++23 and use `std::expected<T, E>`

- Pros: standard, documented everywhere, no code of our own.
- Cons: changes ADR-0001's language version for one feature; compiler and standard library
  support for C++23 is less mature on the three toolchains we use; a much larger API (monadic
  operations such as `and_then`) than we need.

#### Option 1D: error codes (an `enum`) returned directly

- Pros: smallest and fastest; no allocation.
- Cons: no room for context ("which file?"); the value still needs an out-parameter.

### 2. Logging style

#### Option 2A: function templates using `std::format` and `std::source_location`

```cpp
log_info("Loaded {} levels in {:.2f} s", count, seconds);
```

- Pros: no macros; the format string is checked at compile time (a wrong `{}` count is a compile
  error); file and line are captured automatically with `std::source_location`.
- Cons: arguments are always evaluated, even when the level is filtered out, and debug logs cannot
  be removed from release builds completely; `<format>` makes compilation of files that log a
  bit slower; capturing the location requires a small helper type (see below), which is one of
  the trickier pieces of C++ in the engine.

#### Option 2B: macros (`CARCOSA_LOG_INFO("...", ...)`)

- Pros: debug logs can be compiled out entirely; arguments are not evaluated when filtered;
  `__FILE__`/`__LINE__` work without a helper type.
- Cons: macros ignore namespaces and scope; errors inside them are hard to read; harder to step
  through in a debugger.

#### Option 2C: a third-party library (spdlog)

- Pros: mature, fast, many features (files, rotation, async).
- Cons: a dependency for something small; far more features than we need; less to learn from.

### 3. Assertions in release builds

#### Option 3A: enabled in debug builds only, plus a CMake option to keep them in release

- Pros: zero cost in shipped builds, so assertions can be used freely, even in hot math code;
  the option (`CARCOSA_FORCE_ASSERTS`) lets us turn them back on to chase a release-only bug.
- Cons: a bug that only happens in release is not caught by default; code inside an assertion
  must never have side effects, because it disappears in release.

#### Option 3B: always enabled

- Pros: bugs are caught in shipped builds too.
- Cons: a small cost on every check, everywhere, including inner loops; tempts people to avoid
  assertions in performance-sensitive code, which is where they help most.

#### Option 3C: two macros, one debug-only and one always on

- Pros: the author chooses per check.
- Cons: two names to learn and to choose between on every use; premature before we know we need it.

### 4. Time measurement

#### Option 4A: `std::chrono::steady_clock`, exposed as plain integer nanoseconds

```cpp
Stopwatch frame = stopwatch_start();
// ...
f64 dt = to_seconds(stopwatch_lap(frame));
```

- Pros: standard and portable, so `core` stays free of SDL; `steady_clock` never goes backwards
  (unlike the wall clock, which jumps when the system time changes); plain `i64` values and a
  plain struct match the C-like style and are easy to print and store.
- Cons: plain integers lose `std::chrono`'s unit safety (nothing stops adding nanoseconds to
  milliseconds by mistake), so every name says its unit.

#### Option 4B: expose `std::chrono` types directly

- Pros: full unit safety, checked by the compiler.
- Cons: `std::chrono` has a large, template-heavy interface (`duration_cast`, ratios) that would
  spread into every module that measures time.

#### Option 4C: `SDL_GetTicksNS()` from SDL

- Pros: one less abstraction; SDL already uses the best clock on each platform.
- Cons: `core` would depend on SDL, breaking ADR-0004. Belongs in `platform`, if anywhere.

## Decision

- **Errors: option 1A.** `carcosa::core::Result<T>` holds either a `T` or an `Error`;
  `Result<void>` is for operations that return nothing on success. `Error` holds a human-readable
  `message`; fields such as an error code can be added when a caller needs to react to specific
  errors. Results are `[[nodiscard]]`. Reading the value of a failed result (or the error of a
  successful one) is a bug and triggers an assertion.
- **Logging: option 2A.** `log_debug`, `log_info`, `log_warning` and `log_error`, with
  `std::format` syntax. Messages below a minimum level (`set_min_log_level`) are dropped before
  formatting.
- **Assertions: option 3A.** `CARCOSA_ASSERT(condition, message)` is active unless `NDEBUG` is
  defined (CMake defines it in Release builds); `CARCOSA_FORCE_ASSERTS=ON` keeps assertions in
  every build. It is a macro because it must turn the condition into text (`#condition`) and must
  disappear completely when disabled; macros are otherwise avoided.
- **Time: option 4A.** `monotonic_now()` returns nanoseconds as `i64`; `Stopwatch` measures
  elapsed time; `to_seconds()` converts for game code.
- **Testability:** assertion failures and log messages go through a **handler**, a plain function
  pointer that can be replaced (`set_assert_handler`, `set_log_handler`). The default assertion
  handler prints the failure and calls `std::abort()`; the default log handler prints to `stderr`.
  Tests install handlers that record what they receive. Because a test handler returns instead of
  aborting, code after a failed assertion keeps running in tests, so tests only trigger assertions
  whose failure path is safe to continue from.
- **Class vs struct:** `Result` is a class with private data, an exception to the "plain structs"
  default of ADR-0001, because it has an invariant (exactly one of value or error) that public
  fields could break.

## Consequences

- Every fallible engine function returns `Result<T>` or `Result<void>`. Code reads as
  "call, check, use", and ignoring a result produces a warning (an error in CI).
- Assertions must not contain side effects (`CARCOSA_ASSERT(pop(), "...")` would remove the
  `pop()` call in release builds). This is checked in review.
- The handlers and the minimum log level are global state, set once at startup or in tests. They
  are not thread-safe; when the engine uses threads, logging needs a lock or a queue.
- Formatting a log message allocates memory. Fine for occasional messages; logging every frame in
  a hot loop should be avoided.
- `std::format` requires GCC 13+, Clang 17+ with libc++ or libstdc++ 13+, or MSVC 19.29+, which
  our toolchain minimums already guarantee.

## Revisit when

- A caller needs to react differently to different errors (add an error code to `Error`).
- The engine becomes multi-threaded (make logging thread-safe).
- Profiling shows logging or assertions are expensive (consider macros, option 2B, for debug logs).
- The project moves to C++23 (consider replacing `Result` with `std::expected`, option 1C).
