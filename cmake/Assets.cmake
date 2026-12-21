# Files a program ships next to its executable.
#
#   netsim_copy_assets(<target>)
#     After each build of <target>, copies the repository's assets/ folder next
#     to its executable, as <exe folder>/assets/. Code finds the files with
#     engine::platform::asset_path(). Only changed files are copied.
#
#   netsim_copy_examples(<target>)
#     Copies the repository's examples/ folder next to the executable, as <exe folder>/examples/.
#
#   netsim_copy_guide(<target>)
#     Copies docs/guide.md next to the executable, as <exe folder>/docs/guide.md.
#
#   netsim_copy_notices(<target>)
#     After each build of <target>, copies THIRD_PARTY_NOTICES.txt (the licenses
#     of the third-party code and fonts we ship) next to its executable, so a
#     packaged program includes it (ADR-0005).

set(NETSIM_ASSETS_DIR "${CMAKE_CURRENT_LIST_DIR}/../assets")
set(NETSIM_NOTICES_FILE "${CMAKE_CURRENT_LIST_DIR}/../THIRD_PARTY_NOTICES.txt")
set(NETSIM_EXAMPLES_DIR "${CMAKE_CURRENT_LIST_DIR}/../examples")
set(NETSIM_GUIDE_FILE "${CMAKE_CURRENT_LIST_DIR}/../docs/guide.md")

function(netsim_copy_assets target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
                "${NETSIM_ASSETS_DIR}" "$<TARGET_FILE_DIR:${target}>/assets"
        COMMENT "Copying assets next to ${target}"
        VERBATIM
    )
endfunction()

function(netsim_copy_notices target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${NETSIM_NOTICES_FILE}" "$<TARGET_FILE_DIR:${target}>/THIRD_PARTY_NOTICES.txt"
        COMMENT "Copying third-party notices next to ${target}"
        VERBATIM
    )
endfunction()

# The designs of File > Examples (examples/), next to the editor's executable.
function(netsim_copy_examples target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
                "${NETSIM_EXAMPLES_DIR}" "$<TARGET_FILE_DIR:${target}>/examples"
        COMMENT "Copying the example designs next to ${target}"
        VERBATIM
    )
endfunction()

# The user guide (Help > User guide), next to the executable as <exe folder>/docs/guide.md.
function(netsim_copy_guide target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${NETSIM_GUIDE_FILE}" "$<TARGET_FILE_DIR:${target}>/docs/guide.md"
        COMMENT "Copying the user guide next to ${target}"
        VERBATIM
    )
endfunction()
