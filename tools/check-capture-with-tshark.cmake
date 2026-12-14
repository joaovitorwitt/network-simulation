# Opens a pcap file with tshark (Wireshark's command-line version) and checks
# that it decodes cleanly: the strongest proof that our bytes are real.
#
#     cmake -DTSHARK=/usr/bin/tshark -DCAPTURE=ping.pcap -DFRAMES=10 [-DPROBLEMS=0]
#           -P tools/check-capture-with-tshark.cmake
#
# Fails unless the file has exactly FRAMES frames, and exactly PROBLEMS of them
# (0 by default) have a problem: a malformed packet, a wrong IPv4, ICMP, UDP or
# TCP checksum, or any other expert message of severity "error". Wireshark only
# verifies the IPv4, UDP and TCP checksums when asked to, so we ask.
#
# Prints "SKIPPED: tshark not found" and succeeds when TSHARK is empty or not
# found; the CTest test turns that line into a skip (SKIP_REGULAR_EXPRESSION).
# Tests are added with netsim_add_tshark_test() in tests/CMakeLists.txt.

foreach(required IN ITEMS CAPTURE FRAMES)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "check-capture-with-tshark: -D${required}=... is required")
    endif()
endforeach()
if(NOT DEFINED PROBLEMS)
    set(PROBLEMS 0)
endif()

if(NOT TSHARK OR NOT EXISTS "${TSHARK}")
    message(STATUS "SKIPPED: tshark not found")
    return()
endif()

set(preferences
    -o ip.check_checksum:TRUE
    -o udp.check_checksum:TRUE
    -o tcp.check_checksum:TRUE)

# Expert severity "error" is 0x00800000 (Wireshark's PI_ERROR). Checksum status
# 0 means bad (1 good, 2 not checked).
set(problem_filter
    "_ws.malformed || _ws.expert.severity >= 0x00800000 || ip.checksum.status == 0 || icmp.checksum.status == 0 || udp.checksum.status == 0 || tcp.checksum.status == 0")

# Every frame, one line each, as Wireshark's packet list shows them: useful in
# the log when something fails.
execute_process(
    COMMAND "${TSHARK}" -n -r "${CAPTURE}" ${preferences}
    RESULT_VARIABLE status
    OUTPUT_VARIABLE summary
    ERROR_VARIABLE errors)
message(STATUS "tshark -r ${CAPTURE}:\n${summary}${errors}")
if(NOT status EQUAL 0)
    message(FATAL_ERROR "tshark could not read ${CAPTURE} (exit status ${status})")
endif()

# Counts the lines tshark prints for a display filter: one per frame.
function(count_frames filter out_var)
    execute_process(
        COMMAND "${TSHARK}" -n -r "${CAPTURE}" ${preferences} -Y "${filter}"
                -T fields -e frame.number
        RESULT_VARIABLE status
        OUTPUT_VARIABLE numbers
        ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "tshark failed with filter \"${filter}\": ${errors}")
    endif()
    string(STRIP "${numbers}" numbers)
    if(numbers STREQUAL "")
        set(${out_var} 0 PARENT_SCOPE)
        set(${out_var}_list "" PARENT_SCOPE)
    else()
        string(REPLACE "\n" ";" numbers "${numbers}")
        list(LENGTH numbers count)
        set(${out_var} ${count} PARENT_SCOPE)
        set(${out_var}_list "${numbers}" PARENT_SCOPE)
    endif()
endfunction()

count_frames("frame" frame_count)
count_frames("${problem_filter}" problem_count)
message(STATUS "${frame_count} frames, ${problem_count} with problems: ${problem_count_list}")

if(NOT frame_count EQUAL FRAMES)
    message(FATAL_ERROR "expected ${FRAMES} frames in ${CAPTURE}, tshark read ${frame_count}")
endif()
if(NOT problem_count EQUAL PROBLEMS)
    message(FATAL_ERROR
        "expected ${PROBLEMS} frames with problems in ${CAPTURE}, tshark found "
        "${problem_count} (frames: ${problem_count_list})")
endif()
