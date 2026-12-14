set(log "${OUTPUT}/gpu-session.log")
file(WRITE "${log}" "")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "DILLEN_PROBE_OUTPUT=${OUTPUT}"
        "${GODOT}" --path "${HOST}" --resolution 1280x800 --script "${CMAKE_CURRENT_LIST_DIR}/map_host_smoke.gd"
        --log-file "${log}" -- --session "${SESSION}" --native "${NATIVE}"
    RESULT_VARIABLE status TIMEOUT 360)
file(READ "${log}" report)
if(NOT status STREQUAL "0" OR report MATCHES "ERROR:|SCRIPT ERROR|SHADER ERROR"
    OR NOT report MATCHES "DILLEN_MAP_READY [^\n]*gui=True"
    OR NOT report MATCHES "DILLEN_MAP_PICK [^\n]*accepted=False"
    OR NOT report MATCHES "DILLEN_MAP_PICK [^\n]*accepted=True"
    OR NOT report MATCHES "DILLEN_MAP_WORLD begun=True paused=True"
    OR NOT report MATCHES "DILLEN_TOOLTIP_MOVE_READY"
    OR NOT report MATCHES "DILLEN_MAP_INPUT_READY")
    message(FATAL_ERROR "Map/GUI smoke failed (${status}). See ${log}")
endif()
