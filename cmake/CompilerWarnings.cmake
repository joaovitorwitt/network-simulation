# netsim_set_project_options(<target>)
#
# Applies the project's warning set and standard-conformance flags to one of
# *our* targets. Third-party targets are left alone on purpose: we do not
# control their code, so their warnings are not actionable.
function(netsim_set_project_options target)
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
                    -Wimplicit-fallthrough)
    endif()

    # CMake's built-in switch (-Werror or /WX), enabled only in CI.
    set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR ${NETSIM_WARNINGS_AS_ERRORS})
endfunction()
