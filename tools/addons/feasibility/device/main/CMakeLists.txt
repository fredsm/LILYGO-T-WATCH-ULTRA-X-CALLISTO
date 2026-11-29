# Local official Lua 5.4.9 source tree, with its checksum verified by the developer.
if(NOT EXISTS "${LUA_SOURCE_DIR}/lua.h")
    message(FATAL_ERROR "Set -DLUA_SOURCE_DIR=/path/to/lua-5.4.9/src")
endif()
file(GLOB lua_sources "${LUA_SOURCE_DIR}/l*.c")
list(FILTER lua_sources EXCLUDE REGEX "/(lua|luac)\\.c$")
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/probe.elf")
    message(FATAL_ERROR "Build module/ and copy its .app.elf to main/probe.elf")
endif()
idf_component_register(SRCS "probe.c" ${lua_sources}
    INCLUDE_DIRS "${LUA_SOURCE_DIR}" REQUIRES esp_timer heap)
elf_embed_aligned_binary(${COMPONENT_LIB} "probe.elf" BINARY)
