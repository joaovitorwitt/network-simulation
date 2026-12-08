# Files a program ships next to its executable.
#
#   netsim_copy_assets(<target>)
#     After each build of <target>, copies the repository's assets/ folder next
#     to its executable, as <exe folder>/assets/. Code finds the files with
#     engine::platform::asset_path(). Only changed files are copied.
#
#   netsim_copy_notices(<target>)
#     After each build of <target>, copies THIRD_PARTY_NOTICES.txt (the licenses
#     of the third-party code and fonts we ship) next to its executable, so a
#     packaged program includes it (ADR-0005).

set(NETSIM_ASSETS_DIR "${CMAKE_CURRENT_LIST_DIR}/../assets")
set(NETSIM_NOTICES_FILE "${CMAKE_CURRENT_LIST_DIR}/../THIRD_PARTY_NOTICES.txt")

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
