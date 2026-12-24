add_library(project_dillen_lua STATIC
    src/lapi.c
    src/lauxlib.c
    src/lbaselib.c
    src/lcode.c
    src/ldebug.c
    src/ldo.c
    src/ldump.c
    src/lfunc.c
    src/lgc.c
    src/llex.c
    src/lmathlib.c
    src/lmem.c
    src/lobject.c
    src/lopcodes.c
    src/lparser.c
    src/lstate.c
    src/lstring.c
    src/lstrlib.c
    src/ltable.c
    src/ltablib.c
    src/ltm.c
    src/lundump.c
    src/lvm.c
    src/lzio.c
)
add_library(dillen::lua ALIAS project_dillen_lua)
target_include_directories(project_dillen_lua SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(project_dillen_lua PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_definitions(project_dillen_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(UNIX)
    target_link_libraries(project_dillen_lua PRIVATE m)
endif()
