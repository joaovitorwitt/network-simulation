# netsim_enable_sanitizers()
#
# Turns on runtime error detectors for everything defined after this call:
#   - AddressSanitizer (ASan): out-of-bounds access, use-after-free, leaks.
#   - UndefinedBehaviorSanitizer (UBSan): signed overflow, misaligned access,
#     invalid shifts, ... (GCC/Clang only; MSVC does not implement UBSan).
#
# It uses directory-wide flags on purpose: mixing instrumented and
# non-instrumented code (e.g. our code vs. Catch2) causes false positives
# and, on MSVC, link errors.
macro(netsim_enable_sanitizers)
    if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        message(STATUS "netsim: enabling AddressSanitizer (MSVC has no UBSan)")
        add_compile_options(/fsanitize=address)
        # ASan is incompatible with run-time checks (/RTC1, a Debug default)
        # and with incremental linking.
        # Both languages: SDL3, yyjson, glad and stb are compiled as C.
        string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
        string(REPLACE "/RTC1" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
        add_link_options(/INCREMENTAL:NO)

        # Executables need the ASan runtime DLL at run time. Copy it next to
        # them so they also start outside a Developer Command Prompt (for
        # example from the VS Code debugger).
        cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH _netsim_msvc_bin)
        set(_netsim_asan_dll "${_netsim_msvc_bin}/clang_rt.asan_dynamic-x86_64.dll")
        if(EXISTS "${_netsim_asan_dll}")
            file(COPY "${_netsim_asan_dll}" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
        else()
            message(WARNING "netsim: ASan runtime not found at ${_netsim_asan_dll}")
        endif()
    elseif(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
        message(STATUS "netsim: enabling AddressSanitizer + UndefinedBehaviorSanitizer")
        add_compile_options(-fsanitize=address,undefined
                            -fno-sanitize-recover=undefined # make UB abort, so tests fail
                            -fno-omit-frame-pointer)        # readable stack traces
        add_link_options(-fsanitize=address,undefined)
    else()
        message(WARNING "netsim: sanitizers not configured for ${CMAKE_CXX_COMPILER_ID}; skipping")
    endif()
endmacro()
