get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)
set(SDK "${ROOT}/sdk")
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/probe.elf")
    message(FATAL_ERROR "Build and validate module/twatch_native_module.app.elf; copy to main/probe.elf")
endif()
idf_component_register(SRCS "probe.cpp" "${ROOT}/src/encryption_manager.cpp"
    "${SDK}/native_runtime/image.cpp" "${SDK}/native_runtime/engine.cpp" "${SDK}/native_runtime/esp_backend.cpp"
    "${SDK}/host/owner_registry.cpp" "${SDK}/host/events.cpp" "${SDK}/host/ui.cpp"
    "${SDK}/host/requests.cpp" "${SDK}/host/snapshots.cpp" "${SDK}/host/api_dispatch.cpp" "${SDK}/host/transport.cpp"
    INCLUDE_DIRS "${SDK}/include" "${SDK}/host" "${SDK}/native_runtime"
    REQUIRES esp_timer heap mbedtls bootloader_support)
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++17)
elf_embed_aligned_binary(${COMPONENT_LIB} "probe.elf" BINARY)
