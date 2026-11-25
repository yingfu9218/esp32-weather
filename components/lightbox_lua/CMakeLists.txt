# Lua 5.5.0 upstream source archive from https://www.lua.org/ftp/.
if(CMAKE_BUILD_EARLY_EXPANSION)
    idf_component_register()
    return()
endif()

set(lua_archive "${CMAKE_CURRENT_LIST_DIR}/lua-5.5.0.tar.gz")
set(lua_dir "${CMAKE_CURRENT_BINARY_DIR}/lua-5.5.0/src")
if(NOT EXISTS "${lua_dir}/lua.h")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xzf "${lua_archive}"
                    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Failed to extract Lua 5.5.0")
    endif()
endif()

set(lua_sources lapi lauxlib lbaselib lcode lctype ldebug ldo ldump lfunc lgc
                llex lmathlib lmem lobject lopcodes lparser lstate lstring
                lstrlib ltable ltablib ltm lundump lvm lzio)
list(TRANSFORM lua_sources PREPEND "${lua_dir}/")
list(TRANSFORM lua_sources APPEND ".c")
idf_component_register(SRCS ${lua_sources} INCLUDE_DIRS "${lua_dir}")
