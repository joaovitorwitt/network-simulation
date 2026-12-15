# Runs the netsim CLI once and checks what it did (#29):
#
#     cmake -DNETSIM=path/to/netsim "-DARGS=run|design.json|--ping|PC-1|192.168.1.20"
#           -DEXIT=0 [-DSTDOUT=expected.txt] [-DSTDOUT_REGEX=regex]
#           [-DPCAP=written.pcap -DPCAP_EXPECTED=expected.pcap] [-DSTDERR_REGEX=regex]
#           -P tools/check-cli-run.cmake
#
# ARGS are the arguments, separated by '|' (add_test would split a CMake list at
# its ';'). Fails unless the exit status is EXIT, the standard output is exactly
# the file STDOUT (a golden file) or matches STDOUT_REGEX, the pcap file written
# is byte for byte PCAP_EXPECTED, and the standard error matches STDERR_REGEX;
# each check only when given.
#
# Line endings: on Windows, the C++ runtime writes "\r\n" for every "\n" sent
# to the standard output, as text files there expect; the golden files are kept
# with "\n" (.gitattributes). Only that difference is forgiven: "\r\n" becomes
# "\n" before comparing. The pcap is binary and compared as it is.
#
# To update a golden file after a deliberate change, run the same command by
# hand and look at the difference with git before committing it.

foreach(required IN ITEMS NETSIM ARGS EXIT)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "check-cli-run: -D${required}=... is required")
    endif()
endforeach()

string(REPLACE "|" ";" ARGS "${ARGS}")

if(DEFINED PCAP)
    file(REMOVE "${PCAP}")
endif()

execute_process(
    COMMAND "${NETSIM}" ${ARGS}
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors)
string(REPLACE "\r\n" "\n" output "${output}")
string(REPLACE "\r\n" "\n" errors "${errors}")
message(STATUS "netsim ${ARGS}\n--- stdout ---\n${output}--- stderr ---\n${errors}--- exit status ${status}")

set(failures "")
if(NOT status STREQUAL EXIT)
    string(APPEND failures "exit status ${status}, expected ${EXIT}\n")
endif()

if(DEFINED STDOUT)
    file(READ "${STDOUT}" expected)
    string(REPLACE "\r\n" "\n" expected "${expected}")
    if(NOT output STREQUAL expected)
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/cli-actual-output.txt" "${output}")
        string(APPEND failures
            "standard output differs from ${STDOUT}; it was written to "
            "${CMAKE_CURRENT_BINARY_DIR}/cli-actual-output.txt\n--- expected ---\n${expected}")
    endif()
endif()

if(DEFINED STDOUT_REGEX AND NOT output MATCHES "${STDOUT_REGEX}")
    string(APPEND failures "standard output does not match \"${STDOUT_REGEX}\"\n")
endif()

if(DEFINED STDERR_REGEX AND NOT errors MATCHES "${STDERR_REGEX}")
    string(APPEND failures "standard error does not match \"${STDERR_REGEX}\"\n")
endif()

if(DEFINED PCAP)
    if(NOT EXISTS "${PCAP}")
        string(APPEND failures "no pcap file was written at ${PCAP}\n")
    elseif(DEFINED PCAP_EXPECTED)
        file(SHA256 "${PCAP}" written_hash)
        file(SHA256 "${PCAP_EXPECTED}" expected_hash)
        if(NOT written_hash STREQUAL expected_hash)
            string(APPEND failures "${PCAP} differs from ${PCAP_EXPECTED}\n")
        endif()
    endif()
endif()

if(failures)
    message(FATAL_ERROR "${failures}")
endif()
