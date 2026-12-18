if(NOT DEFINED PROGRAM OR NOT DEFINED CASE OR NOT DEFINED VERSION)
    message(FATAL_ERROR "Missing test parameters")
endif()

set(expected_exit 0)
set(expected_out "")
set(expected_err "")
set(input_file "${CMAKE_CURRENT_BINARY_DIR}/cli-${CASE}.txt")
file(WRITE "${input_file}" "")
if(CASE STREQUAL "help")
    set(args --help)
    string(CONCAT expected_out
        "AtlasDB ${VERSION}\n"
        "Phase 4 in-memory or persistent WAL engine with loopback TCP.\n"
        "Usage: atlasdb [--batch | --serve] [--data-dir PATH [--durability sync|buffered]]\n"
        "       Server options: --port N --max-clients N --idle-ms N --request-ms N\n"
        "       atlasdb [--checkpoint | --compact | --checkpoint-get KEY] --data-dir PATH\n"
        "       atlasdb [--help | --version]\n"
        "No data directory: volatile. Persistent default: sync.\n")
elseif(CASE STREQUAL "no_args")
    set(args)
    file(WRITE "${input_file}" "PING\nQUIT\n")
    set(expected_out "AtlasDB - in-memory session (data is lost on exit).\natlasdb> PONG\natlasdb> ")
elseif(CASE STREQUAL "version")
    set(args --version)
    set(expected_out "AtlasDB ${VERSION}\n")
elseif(CASE STREQUAL "batch")
    set(args --batch)
    file(WRITE "${input_file}" "SET k v\nGET k\nSTATS\nDELETE k\nGET k\n")
    set(expected_out "OK\nVALUE \"v\"\nkeys=1 payload_bytes=2 read_ops=1 write_ops=1\nOK\nNOT_FOUND\n")
elseif(CASE STREQUAL "fresh_session")
    set(args --batch)
    file(WRITE "${input_file}" "SET k v\n")
    execute_process(COMMAND "${PROGRAM}" --batch INPUT_FILE "${input_file}"
        RESULT_VARIABLE first OUTPUT_VARIABLE first_out ERROR_VARIABLE first_err TIMEOUT 5)
    string(REPLACE "\r\n" "\n" first_out "${first_out}")
    if(NOT first STREQUAL "0" OR NOT first_out STREQUAL "OK\n" OR NOT first_err STREQUAL "")
        message(FATAL_ERROR "First session failed")
    endif()
    file(WRITE "${input_file}" "GET k\nSTATS\n")
    set(expected_out "NOT_FOUND\nkeys=0 payload_bytes=0 read_ops=1 write_ops=0\n")
elseif(CASE STREQUAL "unknown" OR CASE STREQUAL "extra_args")
    if(CASE STREQUAL "unknown")
        set(args --unknown)
    else()
        set(args --version extra)
    endif()
    set(expected_exit 2)
    set(expected_err "Invalid arguments. Run atlasdb --help.\n")
else()
    message(FATAL_ERROR "Unknown test case")
endif()

execute_process(COMMAND "${PROGRAM}" ${args} INPUT_FILE "${input_file}"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 5)
file(REMOVE "${input_file}")
string(REPLACE "\r\n" "\n" out "${out}")
string(REPLACE "\r\n" "\n" err "${err}")
if(NOT result STREQUAL "${expected_exit}" OR
   NOT out STREQUAL expected_out OR NOT err STREQUAL expected_err)
    message(FATAL_ERROR "Unexpected CLI result: exit=${result}; stdout=[${out}]; stderr=[${err}]")
endif()
