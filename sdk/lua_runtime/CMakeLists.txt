# Lua source release is verified before extraction. Local source override is
# for offline developer builds only; CI uses the pinned archive.
set(TWATCH_LUA_SOURCE_DIR "" CACHE PATH "Verified Lua 5.4.9 src directory")
if(NOT TWATCH_LUA_SOURCE_DIR)
    include(FetchContent)
    FetchContent_Declare(twatch_lua_source
        URL https://www.lua.org/ftp/lua-5.4.9.tar.gz
        URL_HASH SHA256=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6)
    FetchContent_GetProperties(twatch_lua_source)
    if(NOT twatch_lua_source_POPULATED)
        FetchContent_Populate(twatch_lua_source)
    endif()
    set(TWATCH_LUA_SOURCE_DIR "${twatch_lua_source_SOURCE_DIR}/src")
endif()
set(lua_core lapi lauxlib lbaselib lcode lctype ldebug ldo ldump lfunc lgc llex
    lmathlib lmem lobject lopcodes lparser lstate lstring ltable ltm lundump lvm lzio)
list(TRANSFORM lua_core PREPEND "${TWATCH_LUA_SOURCE_DIR}/")
list(TRANSFORM lua_core APPEND ".c")
add_library(twatch_lua STATIC ${lua_core})
target_include_directories(twatch_lua PUBLIC "${TWATCH_LUA_SOURCE_DIR}")
target_compile_definitions(twatch_lua PRIVATE LUAI_MAXCCALLS=40)
if(UNIX)
    target_link_libraries(twatch_lua PUBLIC m)
endif()
