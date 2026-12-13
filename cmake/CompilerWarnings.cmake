# Compile options for the targets we own. They are applied per target, never
# globally, so third-party code built alongside ours is not affected by our
# strictness. Our own code is built without C++ exceptions (ADR-0006); the
# tests turn them back on because Catch2 needs them.
#
#   netsim_set_project_options(<target>)  libraries and apps: warnings, C++20, no exceptions
#   netsim_set_test_options(<target>)     test executables: warnings, C++20, exceptions on
#   netsim_set_warnings(<target>)         only the warning set
#   netsim_disable_exceptions(<target>)   compile <target> without C++ exceptions
#   netsim_enable_exceptions(<target>)    compile <target> with C++ exceptions (MSVC: /EHsc, Emscripten: -fexceptions)
#
# With MSVC-style compilers, CMake adds /EHsc (exceptions on) to every C++
# target. The root CMakeLists.txt removes that default before any target is
# created, so each target decides with the functions above; otherwise MSVC
# warns (D9025) that our /EHs-c- overrides /EHsc.

# netsim_set_warnings(<target>)
#
# The project's warning set and standard-conformance flags. Warnings become
# errors only when NETSIM_WARNINGS_AS_ERRORS is ON (the ci preset).
function(netsim_set_warnings target)
    if(MSVC)
        target_compile_options(
            ${target}
            PRIVATE /W4             # high warning level (includes conversion warnings)
                    /permissive-    # strict standard conformance
                    /Zc:__cplusplus # report the real __cplusplus value
                    /Zc:preprocessor # standard-conforming preprocessor
                    /utf-8          # source and execution charset are UTF-8
                    /w14062         # enum value not handled in switch
                    /w14265         # class has virtual functions but non-virtual destructor
                    /w14826)        # sign-extending conversion
    else()
        target_compile_options(
            ${target}
            PRIVATE -Wall
                    -Wextra
                    -Wpedantic
                    -Wshadow
                    -Wconversion      # implicit narrowing: important when packing protocol fields
                    -Wsign-conversion
                    -Wnon-virtual-dtor
                    -Wold-style-cast
                    -Woverloaded-virtual
                    -Wnull-dereference
                    -Wdouble-promotion
                    -Wformat=2
                    -Wimplicit-fallthrough
                    -Wcast-align)     # cast that increases the required alignment
    endif()

    # CMake's built-in switch (-Werror or /WX), enabled only in CI.
    set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR ${NETSIM_WARNINGS_AS_ERRORS})
endfunction()

# netsim_disable_exceptions(<target>)
#
# Makes the compiler reject throw/try in <target>. Operations that would throw
# (for example running out of memory in std::vector) terminate the program.
function(netsim_disable_exceptions target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /EHs-c-) # no C++ exception handling
    else()
        target_compile_options(${target} PRIVATE -fno-exceptions)
    endif()

    # Microsoft's standard library (used by MSVC and by Clang on Windows) must
    # be told too, or its headers still contain try/catch blocks.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        target_compile_definitions(${target} PRIVATE _HAS_EXCEPTIONS=0)
    endif()
endfunction()

# netsim_enable_exceptions(<target>)
#
# GCC and Clang enable exceptions by default. MSVC-style compilers need the
# flag back, because the root CMakeLists.txt removed CMake's /EHsc.
# Emscripten compiles `throw` but by default cannot catch: it needs
# -fexceptions both when compiling every object that throws or catches and
# when linking the final program (it adds the JavaScript support code then).
# For a library, the link option is passed on to the programs that link it.
function(netsim_enable_exceptions target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /EHsc)
    elseif(EMSCRIPTEN)
        target_compile_options(${target} PRIVATE -fexceptions)
        target_link_options(${target} PUBLIC -fexceptions)
    endif()
endfunction()

# netsim_set_project_options(<target>)
#
# Everything a library or application of ours needs: C++20 (PUBLIC, because our
# headers use C++20 features), the warning set and no exceptions.
function(netsim_set_project_options target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    netsim_set_warnings(${target})
    netsim_disable_exceptions(${target})
endfunction()

# netsim_set_test_options(<target>)
#
# For test executables: the same warnings, with exceptions on for Catch2.
function(netsim_set_test_options target)
    target_compile_features(${target} PRIVATE cxx_std_20)
    netsim_set_warnings(${target})
    netsim_enable_exceptions(${target})
endfunction()
