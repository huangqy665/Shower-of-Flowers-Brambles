if(NOT EXISTS "${NATIVE_EXE}" OR NOT EXISTS "${CONTENT_ROOT}/country/native")
    message(FATAL_ERROR "Native world executable or content root is missing")
endif()

file(MAKE_DIRECTORY "${OUTPUT_DIR}")
set(commands "${OUTPUT_DIR}/commands.txt")
set(first_save "${OUTPUT_DIR}/first.sav")
set(second_save "${OUTPUT_DIR}/second.sav")
set(output_log "${OUTPUT_DIR}/output.log")
set(error_log "${OUTPUT_DIR}/errors.log")
file(WRITE "${commands}"
    "coverage unresolved\ncountry USA\ncountry CHI\nprovince 4530\nperson 6001\ncommander 501214\ncommander 76331\nforces JAP\nworld\n"
    "area rehe_region\narea SF_Shanghai\narea france_mondane\narea finland_etela_kannas\n"
    "clock\ntick 25\nsave \"${first_save}\"\ntick 24\nload \"${first_save}\"\nclock\narea SF_Shanghai\nsave \"${second_save}\"\ncoverage\nquit\n")
execute_process(
    COMMAND "${NATIVE_EXE}" "${CONTENT_ROOT}" "1936.1.1" "${commands}"
    WORKING_DIRECTORY "${CONTENT_ROOT}/.."
    RESULT_VARIABLE result
    OUTPUT_FILE "${output_log}"
    ERROR_FILE "${error_log}"
    TIMEOUT 540
)
if(NOT result STREQUAL "0")
    file(READ "${error_log}" diagnostics)
    message(FATAL_ERROR "Native world startup or inspection failed (${result}):\n${diagnostics}")
endif()
if(NOT EXISTS "${first_save}" OR NOT EXISTS "${second_save}")
    message(FATAL_ERROR "Native world did not produce both saves")
endif()
file(SHA256 "${first_save}" first_digest)
file(SHA256 "${second_save}" second_digest)
if(NOT first_digest STREQUAL second_digest)
    message(FATAL_ERROR "Native world save/load/save is not byte-stable")
endif()
file(READ "${output_log}" output)
if(NOT output MATCHES "clock=1936.1.1 hour=0 tick=0" OR NOT output MATCHES "clock=1936.1.3 hour=1 tick=49")
    message(FATAL_ERROR "Native clock did not advance from its declared epoch")
endif()
string(REGEX MATCHALL "clock=1936.1.2 hour=1 tick=25" reloaded_clock "${output}")
list(LENGTH reloaded_clock reloaded_clock_count)
if(NOT reloaded_clock_count EQUAL 2)
    message(FATAL_ERROR "Native clock did not restore its saved tick and epoch")
endif()
if(NOT output MATCHES "area=rehe_region members=[1-9][0-9]*"
    OR NOT output MATCHES "area=SF_Shanghai members=4([\r\n]|$)"
    OR NOT output MATCHES "area=france_mondane members=4([\r\n]|$)"
    OR NOT output MATCHES "area=finland_etela_kannas members=3([\r\n]|$)"
    OR NOT output MATCHES "\"peace\"" OR NOT output MATCHES "\"ai_prio\""
    OR NOT output MATCHES "source/region.txt")
    message(FATAL_ERROR "Full native area Definitions, post-SF-Editing membership or source provenance were not loaded")
endif()
if(NOT output MATCHES "mechanisms=2([\r\n]|$)" OR NOT output MATCHES "loaded bytes=")
    message(FATAL_ERROR "Native world instantiated undeclared mechanisms or did not reload")
endif()
if(NOT output MATCHES "world_context_programs=14([\r\n]|$)" OR NOT output MATCHES "event_modifier_definitions=696([\r\n]|$)")
    message(FATAL_ERROR "Native world did not register the declared initialization, Event and Decision programs")
endif()
if(NOT output MATCHES "attack_commist_chi: true" OR NOT output MATCHES "Xian_war_ShanXi_Commist: true"
    OR NOT output MATCHES "static static_definition:dillen.minister.6001" OR NOT output MATCHES "static static_definition:dillen.country.usa")
    message(FATAL_ERROR "Native history markers or linked static profiles were not available")
endif()
if(NOT output MATCHES "force_nodes country=JAP nodes=[1-9][0-9]*" OR NOT output MATCHES "source=units/jap_1936.txt")
    message(FATAL_ERROR "Selected native assembly was not instantiated or its source was not retained")
endif()
if(NOT output MATCHES "static static_definition:dillen.commander.profile.501214"
    OR NOT output MATCHES "record_identity: \"501214\"" OR NOT output MATCHES "rank: 4"
    OR NOT output MATCHES "relation=relation_type:dillen.commander.country"
    OR NOT output MATCHES "relation=relation_type:dillen.force.commander"
    OR NOT output MATCHES "commanders=[1-9][0-9]* force_commander_relations=[1-9][0-9]*")
    message(FATAL_ERROR "Native record history, static profile or declared country reference was not initialized")
endif()
if(NOT output MATCHES "oob unresolved target=units/afg_1936.txt"
    OR NOT output MATCHES "assembly_status: \"invalid_source\"")
    message(FATAL_ERROR "Missing or damaged native assemblies lost their explicit unresolved status")
endif()
message(STATUS "Native world startup, identity queries and save/load/save passed: ${first_digest}")
