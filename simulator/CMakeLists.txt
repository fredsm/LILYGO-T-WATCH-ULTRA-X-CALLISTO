cmake_minimum_required(VERSION 3.16)
project(twatch_simulator LANGUAGES C CXX)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(RG2_FIXTURES "${CMAKE_CURRENT_BINARY_DIR}/rg2_fixtures.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    tests/rg2_fixtures.py ../scripts/build_routing_graph.py)
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/rg2_fixtures.py"
    "${RG2_FIXTURES}" RESULT_VARIABLE RG2_RESULT)
if(NOT RG2_RESULT EQUAL 0)
    message(FATAL_ERROR "Could not build RG2 simulator fixtures")
endif()
set(CLOCK_INCLUDE "${CMAKE_CURRENT_BINARY_DIR}/original_clock.inc")
add_custom_command(OUTPUT "${CLOCK_INCLUDE}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/extract_clock.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/../src/main.cpp" "${CLOCK_INCLUDE}"
    DEPENDS extract_clock.py english_ui.py english_ui.json ../src/main.cpp VERBATIM)
set(LAYOUT_DEFAULT "${CMAKE_CURRENT_SOURCE_DIR}/../config/layout_default.txt")
set(LAYOUT_EMBEDDED "${CMAKE_CURRENT_BINARY_DIR}/layout_default_embedded.h")
add_custom_command(OUTPUT "${LAYOUT_EMBEDDED}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/generate_layout_default.py"
            "${LAYOUT_DEFAULT}" "${LAYOUT_EMBEDDED}"
    DEPENDS "${LAYOUT_DEFAULT}" ../scripts/generate_layout_default.py VERBATIM)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)
set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE FILEPATH "" FORCE)
set(LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.5.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(lvgl)
add_executable(twatch_sim ../src/sim/main.cpp)
target_link_libraries(twatch_sim PRIVATE lvgl)
enable_testing()
add_test(NAME gps_tool_icon_masks COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/../tools/gen_gps_tool_icons.py" --check)
include("${CMAKE_CURRENT_SOURCE_DIR}/../config/encryption_host.cmake")
add_test(NAME lvgl_headless_smoke COMMAND twatch_sim)

add_executable(watch_mock_test tests/watch_test.cpp)
target_include_directories(watch_mock_test PRIVATE ../src/sim)
add_test(NAME watch_mock_state COMMAND watch_mock_test)

add_executable(storage_mock_test tests/storage_test.cpp)
target_include_directories(storage_mock_test PRIVATE ../src/sim)
add_test(NAME storage_mock_state COMMAND storage_mock_test)

add_executable(ble_host_manager_test tests/ble_host_manager_test.cpp
    ../src/bluetooth_manager.cpp ../src/ble_nimble_host.cpp ../src/ble_gatt_inspector.cpp ../src/ble_smart_link_gatt.cpp ../src/ble_smart_link_coc.cpp ../src/ble_smart_link_manager.cpp ../src/connectivity_manager.cpp ../src/phone_relay.cpp ../src/ble_link_power.cpp ../src/mouse_hid.cpp ../src/radio_manager.cpp)
target_compile_definitions(ble_host_manager_test PRIVATE TWATCH_SIMULATOR)
target_include_directories(ble_host_manager_test PRIVATE ../src/sim/mock)
target_link_libraries(ble_host_manager_test PRIVATE lvgl)
add_test(NAME ble_nimble_host_manager COMMAND ble_host_manager_test)

option(TWATCH_DESKTOP "Build SDL desktop preview" OFF)
if(TWATCH_DESKTOP)
    find_package(SDL2 CONFIG REQUIRED)
    add_executable(twatch_desktop ../src/sim/desktop.cpp ../src/sim/panel.cpp)
    target_link_libraries(twatch_desktop PRIVATE lvgl SDL2::SDL2)
endif()

add_library(shared_stopwatch STATIC ../src/stopwatch_screen.cpp tests/screen_owner_stub.cpp)
target_include_directories(shared_stopwatch PRIVATE ../src/sim/mock)
target_link_libraries(shared_stopwatch PUBLIC lvgl)
add_executable(stopwatch_ui_test tests/stopwatch_ui_test.cpp)
target_link_libraries(stopwatch_ui_test PRIVATE shared_stopwatch)
add_test(NAME original_stopwatch_ui COMMAND stopwatch_ui_test)

add_library(shared_calendar STATIC ../src/calendar_screen.cpp tests/screen_owner_stub.cpp)
target_include_directories(shared_calendar PRIVATE ../src/sim/mock)
target_link_libraries(shared_calendar PUBLIC lvgl)
add_executable(calendar_ui_test tests/calendar_ui_test.cpp)
target_link_libraries(calendar_ui_test PRIVATE shared_calendar)
add_test(NAME original_calendar_ui COMMAND calendar_ui_test)


# screens.inc is the single source of truth for native source selection and UI tests.
# English UI now lives in the firmware sources. Compile those exact files so
# host rendering tests cannot hide untranslated firmware text.
function(english_source original result)
    get_filename_component(source "${original}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    set(${result} "${source}" PARENT_SCOPE)
endfunction()
english_source("../src/onboarding.cpp" ENGLISH_ONBOARDING)
english_source("../src/task_manager.cpp" ENGLISH_TASK_MANAGER)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../src/sim/screens.inc" SCREEN_ROWS REGEX "^SIM_SCREEN")
set(SCREEN_SOURCES)
foreach(row IN LISTS SCREEN_ROWS)
    string(REGEX REPLACE "^SIM_SCREEN\\(([a-z0-9_]+),.*" "\\1" screen "${row}")
    english_source("../src/${screen}_screen.cpp" translated_source)
    list(APPEND SCREEN_SOURCES "${translated_source}")
    list(APPEND SCREEN_NAMES "${screen}")
endforeach()
add_library(simulator_ui STATIC ${SCREEN_SOURCES}
    "${CLOCK_INCLUDE}" "${LAYOUT_EMBEDDED}" ../src/sim/startup.cpp "${ENGLISH_ONBOARDING}" ../src/tech_art.cpp ../src/sim/clock.cpp ../src/sim/keyboard.cpp
    "${ENGLISH_TASK_MANAGER}" ../src/tile_icons.cpp ../src/gps_tool_icons.cpp ../src/lv_font_montserrat_clock_96.c ../src/calmati_icon.c
    ../src/sim/screens.cpp ../src/sim/navigation.cpp ../src/edge_navigation.cpp ../src/quick_controls_screen.cpp ../src/power_manager.cpp ../src/motion_wake.cpp ../src/power_lifecycle.cpp ../src/layout_config.cpp ../src/shortcut_registry.cpp ../src/tool_policy.cpp ../src/layout_runtime.cpp ../src/layout_remote.cpp ../src/keyboard_manager.cpp ../src/pin_lock_screen.cpp ../src/diagnostic_log.cpp ../src/diagnostics_manager.cpp ../src/crash_history.cpp ../src/startup_trace.cpp ../src/fault_recovery.cpp ../src/screen_owner.cpp ../src/diagnostics_screen.cpp ../src/event_manager.cpp ../src/status_cache.cpp ../src/gps_service.cpp ../src/gps_manager.cpp ../src/gps_aga.cpp ../src/gps_dbd.cpp ../src/gps_external.cpp ../src/track_logger.cpp ../src/location_manager.cpp ../src/gps_history.cpp ../src/map_provider.cpp ../src/pmtiles_reader.cpp ../src/map_pmtiles_provider.cpp ../src/map_archive.cpp ../src/map_catalog.cpp ../src/map_scope.cpp ../src/map_route.cpp ../src/map_routing.cpp ../src/map_valhalla.cpp ../src/map_routing_graph.cpp ../src/map_native_route.cpp ../src/map_native_maneuvers.cpp ../src/map_route_job.cpp ../src/map_route_store.cpp ../src/map_service.cpp ../src/map_service_data.cpp ../src/map_calculated_guidance.cpp ../src/map_delegated_route.cpp ../src/map_saved_places.cpp ../src/map_search_index.cpp ../src/map_search_builder.cpp ../src/map_search_extract.cpp ../src/map_search.cpp ../src/map_remote_search.cpp ../src/map_search_screen.cpp ../src/map_saved_places_screen.cpp ../src/map_places_io.cpp ../src/map_guidance.cpp ../src/map_gpx.cpp ../src/map_overlay.cpp ../src/map_overlay_loader.cpp ../src/map_overlay_view.cpp ../src/map_online_config.cpp ../src/map_auth.cpp ../src/map_online_worker.cpp ../src/map_remote_archive.cpp ../src/map_download.cpp ../src/map_online_cache.cpp ../src/map_source_loader.cpp ../src/map_pack_manager.cpp ../src/map_spatial_index.cpp ../src/map_library_index.cpp ../src/map_active_index.cpp ../src/map_manager_screen.cpp ../src/map_attribution.cpp ../src/map_vector_tile.cpp ../src/map_vector_renderer.cpp ../src/map_png_decoder.cpp ../src/map_tile_loader.cpp ../src/storage_manager.cpp ../src/record_mirror.cpp ../src/sd_manager.cpp ../src/encryption_sd.cpp ../src/vault_manager.cpp ../src/idwallet.cpp ../src/idwallet_barcode.cpp ../src/idwallet_pdf417.cpp ../src/idwallet_matrix.cpp ../src/panel_screen_share.cpp ../src/panel_api.cpp ../src/panel_maps.cpp ../src/panel_data.cpp ../src/config_backup.cpp ../src/config_backup_screen.cpp ../src/api_client.cpp ../src/secure_storage.cpp ../src/car_history.cpp ../src/car_finder.cpp ../src/waypoint_groups.cpp ../src/wifi_creds.cpp ../src/spi_bus_manager.cpp ../src/i2c_bus_manager.cpp ../src/qspi_display.cpp ../src/radio_manager.cpp ../src/radio_power.cpp ../src/ble_link_power.cpp ../src/ble_nimble_host.cpp ../src/ble_gatt_inspector.cpp ../src/ble_smart_link_gatt.cpp ../src/ble_smart_link_coc.cpp ../src/ble_smart_link_manager.cpp ../src/connectivity_manager.cpp ../src/phone_relay.cpp ../src/mouse_hid.cpp ../src/phone_link.cpp ../src/bluetooth_manager.cpp ../src/radio_control.cpp ../src/wifi_manager.cpp ../src/network_access.cpp ../src/weather_forecast.cpp ../src/mesh_privacy.cpp ../src/wifi_audit.cpp ../src/scan_radio.cpp ../src/nfc_reader_manager.cpp ../src/nfc_ndef.cpp ../src/nfc_profiles.cpp ../src/nfc_type4.cpp ../src/nfc_emulator.cpp ../src/subghz_manager.cpp ../src/radio_tool_ui.cpp ../src/audio_manager.cpp ../src/assist_manager.cpp ../src/gps_snapshot.cpp ../src/threat_radar.cpp ../src/timezone.cpp
    ../src/sim/mock/alarm.cpp ../src/sim/mock/usb_sd.cpp
    ../src/sim/mock/connectivity.cpp ../src/sim/mock/radio_ui.cpp
    ../src/sim/mock/mesh_ui.cpp ../src/sim/mock/network_ui.cpp
    ../src/ble_signatures.cpp ../src/ble_builtin_signatures.cpp ../src/ble_signature_files.cpp ../src/ble_test_profiles.cpp ../src/sim/mock/device_ui.cpp ../src/sim/mock/analysis_ui.cpp ../src/sim/mock/security_ui.cpp ../src/sim/mock/observation_ui.cpp ../src/sim/mock/filesystem.cpp)
target_sources(simulator_ui PRIVATE ../src/gps_aga_settings.cpp ../src/flash_preferences.cpp ../src/nvs_usage.cpp)
target_sources(simulator_ui PRIVATE ../src/track_export.cpp)
target_include_directories(simulator_ui PUBLIC ../src/sim/mock "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(simulator_ui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" ../src)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/firmware_build_id.py" OUTPUT_VARIABLE FW_BUILD_ID OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE FW_BUILD_RESULT)
if(NOT FW_BUILD_RESULT EQUAL 0 OR NOT FW_BUILD_ID MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "Unable to fingerprint firmware source")
endif()
target_compile_definitions(simulator_ui PUBLIC TWATCH_SIMULATOR=1 PRIVATE TWATCH_BUILD_ID="${FW_BUILD_ID}")
target_link_libraries(simulator_ui PUBLIC lvgl twatch_crypto)
# Opt-in real firmware adapters, using simulator's existing LVGL and FFat mocks.
option(TWATCH_ADDON_SDK "Compile the add-on SDK platform adapters" OFF)
if(TWATCH_ADDON_SDK)
    add_subdirectory(../sdk ${CMAKE_CURRENT_BINARY_DIR}/sdk)
    target_sources(simulator_ui PRIVATE
        ../sdk/firmware/cache_adapter.cpp
        ../sdk/firmware/lvgl_renderer.cpp
        ../sdk/firmware/io_backend.cpp
        ../sdk/firmware/platform_hooks.cpp
        ../sdk/firmware/flash_store.cpp
        ../sdk/firmware/addon_fetch.cpp
        ../sdk/firmware/manager_service.cpp
        ../sdk/firmware/manager_screen.cpp
        ../sdk/firmware/json_session.cpp)
    target_include_directories(simulator_ui PUBLIC ../sdk/firmware)
    target_compile_definitions(simulator_ui PUBLIC TWATCH_ADDON_SDK=1)
    target_link_libraries(simulator_ui PUBLIC twatch_sdk_services twatch_addon_manager twatch_json_ui)
    add_executable(addon_adapter_test tests/addon_adapter_test.cpp)
    target_include_directories(addon_adapter_test PRIVATE ../src)
    target_link_libraries(addon_adapter_test PRIVATE simulator_ui)
    add_test(NAME addon_firmware_adapters COMMAND addon_adapter_test)
    add_executable(addon_storage_test tests/addon_storage_test.cpp)
    target_include_directories(addon_storage_test PRIVATE ../src)
    target_link_libraries(addon_storage_test PRIVATE simulator_ui)
    add_test(NAME addon_private_storage COMMAND addon_storage_test)
    add_executable(addon_manager_storage_test tests/addon_manager_storage_test.cpp)
    target_include_directories(addon_manager_storage_test PRIVATE ../src)
    target_link_libraries(addon_manager_storage_test PRIVATE simulator_ui)
    add_test(NAME addon_manager_storage COMMAND addon_manager_storage_test)
    add_executable(addon_json_ui_test tests/addon_json_ui_test.cpp)
    target_include_directories(addon_json_ui_test PRIVATE ../src)
    target_link_libraries(addon_json_ui_test PRIVATE simulator_ui)
    add_test(NAME addon_json_ui COMMAND addon_json_ui_test)
endif()

add_executable(scroll_momentum_test tests/scroll_momentum_test.cpp)
target_link_libraries(scroll_momentum_test PRIVATE lvgl)
add_test(NAME scroll_momentum_tuning COMMAND scroll_momentum_test)

add_executable(lvgl_profile_test tests/lvgl_profile_test.cpp)
add_test(NAME lvgl_profile_bounds COMMAND lvgl_profile_test)
add_executable(tool_art_cache_test tests/tool_art_cache_test.cpp)
target_link_libraries(tool_art_cache_test PRIVATE simulator_ui)
add_test(NAME tool_art_cache COMMAND tool_art_cache_test)

add_executable(screen_ui_test tests/screen_ui_test.cpp)
target_link_libraries(screen_ui_test PRIVATE simulator_ui)
foreach(screen IN LISTS SCREEN_NAMES)
    add_test(NAME ui_${screen} COMMAND screen_ui_test ${screen})
    set_tests_properties(ui_${screen} PROPERTIES TIMEOUT 30)
endforeach()
add_test(NAME ui_navigation_cycle COMMAND screen_ui_test --all)
set_tests_properties(ui_navigation_cycle PROPERTIES TIMEOUT 90)
if(TWATCH_DESKTOP)
    target_link_libraries(twatch_desktop PRIVATE simulator_ui)
    add_test(NAME sdl_all_screens COMMAND twatch_desktop --smoke)
    add_test(NAME sdl_layout_file COMMAND twatch_desktop --smoke --layout "${LAYOUT_DEFAULT}")
    set_tests_properties(sdl_layout_file PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy" TIMEOUT 60)
    set_tests_properties(sdl_all_screens PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy" TIMEOUT 60)
endif()

add_test(NAME ui_task_manager COMMAND screen_ui_test task_manager)
add_test(NAME ui_diagnostics COMMAND screen_ui_test diagnostics)
add_test(NAME ui_memory_details COMMAND screen_ui_test memory_details)
add_test(NAME ui_quick_controls COMMAND screen_ui_test quick_controls)

add_executable(screen_interaction_test tests/screen_interaction_test.cpp)
target_link_libraries(screen_interaction_test PRIVATE simulator_ui)
add_test(NAME original_ui_interactions COMMAND screen_interaction_test)
set_tests_properties(original_ui_interactions PROPERTIES TIMEOUT 90)

add_executable(clock_ui_test tests/clock_ui_test.cpp)
target_link_libraries(clock_ui_test PRIVATE simulator_ui)
add_test(NAME original_clock_home COMMAND clock_ui_test)
set_tests_properties(original_clock_home PROPERTIES TIMEOUT 30)
add_test(NAME original_clock_extraction
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_extract_clock.py")

add_executable(navigation_ui_test tests/navigation_ui_test.cpp)
target_link_libraries(navigation_ui_test PRIVATE simulator_ui)
add_test(NAME original_swipe_navigation COMMAND navigation_ui_test)
set_tests_properties(original_swipe_navigation PROPERTIES TIMEOUT 30)

add_executable(keyboard_buttons_test tests/keyboard_buttons_test.cpp)
target_link_libraries(keyboard_buttons_test PRIVATE simulator_ui)
add_test(NAME original_keyboard_and_buttons COMMAND keyboard_buttons_test)
set_tests_properties(original_keyboard_and_buttons PROPERTIES TIMEOUT 30)

add_executable(startup_hardware_test tests/startup_hardware_test.cpp)
target_link_libraries(startup_hardware_test PRIVATE simulator_ui)
add_test(NAME original_startup_and_hardware COMMAND startup_hardware_test)
add_test(NAME simulator_english_catalogue COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_english_ui.py")
add_executable(english_ui_test tests/english_ui_test.cpp)
target_link_libraries(english_ui_test PRIVATE simulator_ui)
add_test(NAME simulator_english_screens COMMAND english_ui_test)
set_tests_properties(original_startup_and_hardware PROPERTIES TIMEOUT 30)
if(TWATCH_DESKTOP)
    add_test(NAME sdl_end_to_end COMMAND twatch_desktop --self-test)
    set_tests_properties(sdl_end_to_end PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy" TIMEOUT 60)
endif()

add_executable(power_hold_test tests/power_hold_test.cpp)
add_test(NAME power_button_hold COMMAND power_hold_test)
add_executable(power_manager_test tests/power_manager_test.cpp)
target_link_libraries(power_manager_test PRIVATE simulator_ui)
add_test(NAME power_manager_shutdown COMMAND power_manager_test)
add_executable(pin_lock_test tests/pin_lock_test.cpp)
target_link_libraries(pin_lock_test PRIVATE simulator_ui)
add_test(NAME pin_lock_authentication COMMAND pin_lock_test)
add_executable(cpu_frequency_test tests/cpu_frequency_test.cpp)
target_link_libraries(cpu_frequency_test PRIVATE simulator_ui)
add_test(NAME cpu_frequency_manual COMMAND cpu_frequency_test)
add_executable(cpu_auto_test tests/cpu_auto_test.cpp)
target_link_libraries(cpu_auto_test PRIVATE simulator_ui)
add_test(NAME cpu_frequency_auto COMMAND cpu_auto_test)

find_package(Threads REQUIRED)
add_executable(diagnostics_test tests/diagnostics_test.cpp)
target_link_libraries(diagnostics_test PRIVATE simulator_ui Threads::Threads)
find_program(CALLISTO_NODE node)
if(CALLISTO_NODE)
    add_test(NAME panel_logging_ui COMMAND "${CALLISTO_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/panel_logging_test.cjs")
endif()
add_test(NAME diagnostics_monitor COMMAND diagnostics_test)

add_executable(event_manager_test tests/event_manager_test.cpp ../src/event_manager.cpp)
target_compile_definitions(event_manager_test PRIVATE TWATCH_SIMULATOR=1)
target_link_libraries(event_manager_test PRIVATE Threads::Threads)
add_test(NAME event_manager_mailboxes COMMAND event_manager_test)

add_executable(storage_manager_test tests/storage_manager_test.cpp)
target_include_directories(storage_manager_test PRIVATE ../src/sim)
target_link_libraries(storage_manager_test PRIVATE simulator_ui)
add_test(NAME storage_manager_queue COMMAND storage_manager_test)

add_executable(spi_bus_manager_test tests/spi_bus_manager_test.cpp ../src/spi_bus_manager.cpp)
target_compile_definitions(spi_bus_manager_test PRIVATE TWATCH_SIMULATOR=1)
target_link_libraries(spi_bus_manager_test PRIVATE Threads::Threads)
add_test(NAME shared_spi_arbitration COMMAND spi_bus_manager_test)
set_tests_properties(shared_spi_arbitration PROPERTIES TIMEOUT 10)
add_test(NAME spi_vendor_patch COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_spi_patch.py")

add_executable(i2c_bus_manager_test tests/i2c_bus_manager_test.cpp ../src/i2c_bus_manager.cpp)
target_compile_definitions(i2c_bus_manager_test PRIVATE TWATCH_SIMULATOR=1)
target_link_libraries(i2c_bus_manager_test PRIVATE Threads::Threads)
add_test(NAME shared_i2c_arbitration COMMAND i2c_bus_manager_test)
set_tests_properties(shared_i2c_arbitration PROPERTIES TIMEOUT 10)

add_executable(qspi_display_pipeline_test tests/qspi_display_pipeline_test.cpp ../src/qspi_display_pipeline.cpp)
add_test(NAME display_qspi_pipeline COMMAND qspi_display_pipeline_test)
set_tests_properties(display_qspi_pipeline PROPERTIES TIMEOUT 10)

add_executable(radio_manager_test tests/radio_manager_test.cpp ../src/radio_manager.cpp)
target_compile_definitions(radio_manager_test PRIVATE TWATCH_SIMULATOR=1)
target_link_libraries(radio_manager_test PRIVATE Threads::Threads)
add_test(NAME radio_lifecycle_coordination COMMAND radio_manager_test)
set_tests_properties(radio_lifecycle_coordination PROPERTIES TIMEOUT 10)

add_executable(audio_gps_service_test tests/audio_gps_service_test.cpp ../src/audio_manager.cpp ../src/gps_snapshot.cpp)
target_compile_definitions(audio_gps_service_test PRIVATE TWATCH_SIMULATOR=1)
target_link_libraries(audio_gps_service_test PRIVATE Threads::Threads)
add_test(NAME audio_gps_ownership COMMAND audio_gps_service_test)
set_tests_properties(audio_gps_ownership PROPERTIES TIMEOUT 10)

add_executable(track_logger_test tests/track_logger_test.cpp ../src/track_logger.cpp ../src/map_route.cpp)
target_include_directories(track_logger_test PRIVATE ../src/sim/mock ../src)
target_compile_definitions(track_logger_test PRIVATE TWATCH_SIMULATOR=1)
target_link_libraries(track_logger_test PRIVATE lvgl)
add_test(NAME gps_track_ram_checkpoints COMMAND track_logger_test)
set_tests_properties(gps_track_ram_checkpoints PROPERTIES TIMEOUT 20)

add_executable(power_lifecycle_test tests/power_lifecycle_test.cpp ../src/power_lifecycle.cpp)
add_test(NAME peripheral_power_lifecycle COMMAND power_lifecycle_test)
add_executable(cpu_policy_test tests/cpu_policy_test.cpp)
add_test(NAME cpu_governor_window_and_stability COMMAND cpu_policy_test)
add_executable(task_policy_test tests/task_policy_test.cpp)
target_compile_definitions(task_policy_test PRIVATE TWATCH_SIMULATOR=1)
target_include_directories(task_policy_test PRIVATE ../src/sim/mock)
add_test(NAME cpu_task_affinity_policy COMMAND task_policy_test)

add_executable(layout_config_test tests/layout_config_test.cpp)
target_link_libraries(layout_config_test PRIVATE simulator_ui)
add_test(NAME boot_layout_configuration COMMAND layout_config_test)
add_executable(date_time_test tests/date_time_test.cpp)
target_link_libraries(date_time_test PRIVATE simulator_ui)
add_test(NAME date_time_configuration COMMAND date_time_test)
set_tests_properties(boot_layout_configuration PROPERTIES TIMEOUT 30)
add_test(NAME layout_screen_inventory COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_layout_inventory.py")

add_executable(keyboard_geometry_test tests/keyboard_geometry_test.cpp)
target_link_libraries(keyboard_geometry_test PRIVATE simulator_ui)
add_test(NAME rounded_keyboard_geometry COMMAND keyboard_geometry_test)
set_tests_properties(rounded_keyboard_geometry PROPERTIES TIMEOUT 30)

add_executable(sd_manager_test tests/sd_manager_test.cpp)
target_link_libraries(sd_manager_test PRIVATE simulator_ui)
add_test(NAME sd_manager_maintenance COMMAND sd_manager_test)

add_executable(usb_sd_transfer_test tests/usb_sd_transfer_test.cpp)
add_test(NAME usb_sd_transfer_geometry COMMAND usb_sd_transfer_test)

add_executable(edge_gesture_test tests/edge_gesture_test.cpp)
add_test(NAME edge_gesture_classification COMMAND edge_gesture_test)

add_executable(psram_table_test tests/psram_table_test.cpp)
target_include_directories(psram_table_test PRIVATE ../src/sim/mock)
target_compile_definitions(psram_table_test PRIVATE TWATCH_SIMULATOR)
add_test(NAME psram_result_table_allocation COMMAND psram_table_test)

add_executable(mouse_recovery_test tests/mouse_recovery_test.cpp)
target_compile_definitions(mouse_recovery_test PRIVATE TWATCH_SIMULATOR=1)
add_test(NAME mouse_startup_and_boot_recovery COMMAND mouse_recovery_test)

add_executable(subghz_radio_test tests/subghz_radio_test.cpp)
target_link_libraries(subghz_radio_test PRIVATE simulator_ui)
add_test(NAME subghz_radio_ownership COMMAND subghz_radio_test)

add_executable(ble_signatures_test tests/ble_signatures_test.cpp)
target_link_libraries(ble_signatures_test PRIVATE simulator_ui)
add_test(NAME ble_signature_matching COMMAND ble_signatures_test)

add_executable(nfc_ndef_test tests/nfc_ndef_test.cpp ../src/nfc_ndef.cpp)
add_test(NAME bounded_nfc_ndef COMMAND nfc_ndef_test)
add_executable(nfc_reader_manager_test tests/nfc_reader_manager_test.cpp)
target_link_libraries(nfc_reader_manager_test PRIVATE simulator_ui)
add_test(NAME shared_nfc_reader_manager COMMAND nfc_reader_manager_test)
add_executable(nfc_emulator_test tests/nfc_emulator_test.cpp)
target_link_libraries(nfc_emulator_test PRIVATE simulator_ui)
add_test(NAME nfc_emulator_profiles COMMAND nfc_emulator_test)

add_executable(map_geometry_test tests/map_geometry_test.cpp)
add_test(NAME map_geometry_and_direction COMMAND map_geometry_test)
add_executable(pmtiles_reader_test tests/pmtiles_reader_test.cpp ../src/pmtiles_reader.cpp)
add_test(NAME pmtiles_v3_reader COMMAND pmtiles_reader_test)
add_executable(map_vector_tile_test tests/map_vector_tile_test.cpp ../src/map_vector_tile.cpp)
add_test(NAME map_vector_tile_parser COMMAND map_vector_tile_test)
add_executable(pmtiles_provider_test tests/pmtiles_provider_test.cpp)
target_link_libraries(pmtiles_provider_test PRIVATE simulator_ui)
add_test(NAME pmtiles_raster_provider COMMAND pmtiles_provider_test)
add_executable(map_scope_test tests/map_scope_test.cpp)
target_link_libraries(map_scope_test PRIVATE simulator_ui)
add_test(NAME map_folder_scope COMMAND map_scope_test)
add_executable(car_history_test tests/car_history_test.cpp)
target_link_libraries(car_history_test PRIVATE simulator_ui)
add_test(NAME car_location_history COMMAND car_history_test)
add_executable(map_raster_test tests/map_raster_test.cpp)
target_link_libraries(map_raster_test PRIVATE simulator_ui)
add_test(NAME map_raster_decode_and_cancellation COMMAND map_raster_test)
add_test(NAME offline_map_import COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_offline_map.py")

add_executable(wifi_discovery_test tests/wifi_discovery_test.cpp)
target_link_libraries(wifi_discovery_test PRIVATE simulator_ui Threads::Threads)
add_test(NAME wifi_discovery_lifecycle COMMAND wifi_discovery_test)

add_executable(encryption_test tests/encryption_test.cpp)
target_link_libraries(encryption_test PRIVATE twatch_crypto)
add_test(NAME encryption_core COMMAND encryption_test)
add_executable(encryption_sd_test tests/encryption_sd_test.cpp)
target_include_directories(encryption_sd_test PRIVATE ../src)
target_link_libraries(encryption_sd_test PRIVATE simulator_ui)
add_test(NAME encryption_sd COMMAND encryption_sd_test)

add_executable(vault_test tests/vault_test.cpp)
target_include_directories(vault_test PRIVATE ../src)
target_link_libraries(vault_test PRIVATE simulator_ui)
add_test(NAME vault_policy_storage COMMAND vault_test)
add_executable(vault_ui_test tests/vault_ui_test.cpp)
target_link_libraries(vault_ui_test PRIVATE simulator_ui)
add_test(NAME vault_ui_lock_lifecycle COMMAND vault_ui_test)
add_executable(vault_requirements_test tests/vault_requirements_test.cpp)
target_include_directories(vault_requirements_test PRIVATE ../src)
target_link_libraries(vault_requirements_test PRIVATE simulator_ui)
add_test(NAME vault_credential_requirements COMMAND vault_requirements_test)
add_test(NAME static_memory_regression_report COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_memory_report.py")

add_executable(radio_control_test tests/radio_control_test.cpp)
target_link_libraries(radio_control_test PRIVATE simulator_ui)
add_test(NAME radio_mode_integration COMMAND radio_control_test)

add_executable(secure_storage_test tests/secure_storage_test.cpp)
target_include_directories(secure_storage_test PRIVATE ../src)
target_link_libraries(secure_storage_test PRIVATE simulator_ui)
add_test(NAME selective_secure_storage COMMAND secure_storage_test)

add_executable(weather_forecast_test tests/weather_forecast_test.cpp ../src/weather_forecast.cpp)
add_test(NAME weather_forecast_insights COMMAND weather_forecast_test)

# Exercise fail-closed TLS configuration both with and without the trust bundle.
foreach(bundle IN ITEMS 0 1)
    add_executable(tls_policy_test_${bundle} tests/tls_policy_test.cpp)
    target_include_directories(tls_policy_test_${bundle} PRIVATE tests/fixtures/tls)
    target_compile_definitions(tls_policy_test_${bundle} PRIVATE CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=${bundle})
    add_test(NAME tls_policy_bundle_${bundle} COMMAND tls_policy_test_${bundle})
endforeach()
add_executable(record_mirror_test tests/record_mirror_test.cpp)
target_link_libraries(record_mirror_test PRIVATE simulator_ui)
add_test(NAME record_mirror_storage COMMAND record_mirror_test)

add_executable(idwallet_test tests/idwallet_test.cpp)
target_link_libraries(idwallet_test PRIVATE simulator_ui)
add_test(NAME idwallet_storage_pin_barcode COMMAND idwallet_test)

add_executable(idwallet_barcode_test tests/idwallet_barcode_test.cpp ../src/idwallet_barcode.cpp)
set_property(TARGET idwallet_barcode_test PROPERTY CXX_STANDARD 11)
add_test(NAME idwallet_barcode_vectors COMMAND idwallet_barcode_test)

add_executable(idwallet_pdf417_test tests/idwallet_pdf417_test.cpp ../src/idwallet_pdf417.cpp)
set_property(TARGET idwallet_pdf417_test PROPERTY CXX_STANDARD 11)
add_test(NAME idwallet_pdf417_vectors COMMAND idwallet_pdf417_test)

add_executable(idwallet_matrix_test tests/idwallet_matrix_test.cpp ../src/idwallet_matrix.cpp)
set_property(TARGET idwallet_matrix_test PROPERTY CXX_STANDARD 11)
add_test(NAME idwallet_matrix_vectors COMMAND idwallet_matrix_test)

add_executable(panel_api_test tests/panel_api_test.cpp)
target_link_libraries(panel_api_test PRIVATE simulator_ui)
add_test(NAME panel_management_policy COMMAND panel_api_test)


add_executable(map_online_config_test tests/map_online_config_test.cpp)
target_link_libraries(map_online_config_test PRIVATE simulator_ui)
add_test(NAME map_online_configuration COMMAND map_online_config_test)
add_executable(gps_aga_settings_test tests/gps_aga_settings_test.cpp)
target_link_libraries(gps_aga_settings_test PRIVATE simulator_ui)
add_test(NAME gps_aga_settings_migration COMMAND gps_aga_settings_test)
add_executable(flash_preferences_test tests/flash_preferences_test.cpp)
target_link_libraries(flash_preferences_test PRIVATE simulator_ui)
add_test(NAME internal_flash_preferences COMMAND flash_preferences_test)
add_executable(gps_checkpoint_migration_test tests/gps_checkpoint_migration_test.cpp)
target_link_libraries(gps_checkpoint_migration_test PRIVATE simulator_ui)
add_test(NAME gps_checkpoint_migration COMMAND gps_checkpoint_migration_test)

add_executable(map_route_test tests/map_route_test.cpp)
target_link_libraries(map_route_test PRIVATE simulator_ui)
add_test(NAME map_route_geometry COMMAND map_route_test)

add_executable(map_gpx_test tests/map_gpx_test.cpp)
target_link_libraries(map_gpx_test PRIVATE simulator_ui)
add_test(NAME map_gpx_import COMMAND map_gpx_test)

add_executable(map_overlay_test tests/map_overlay_test.cpp)
target_link_libraries(map_overlay_test PRIVATE simulator_ui)
add_test(NAME map_overlay_formats COMMAND map_overlay_test)

add_executable(map_sampling_test tests/map_sampling_test.cpp)
add_test(NAME map_adaptive_sampling COMMAND map_sampling_test)

add_executable(waypoint_timestamp_test tests/waypoint_timestamp_test.cpp)
target_link_libraries(waypoint_timestamp_test PRIVATE simulator_ui)
add_test(NAME waypoint_utc_compatibility COMMAND waypoint_timestamp_test)

add_executable(map_overlay_scene_test tests/map_overlay_scene_test.cpp)
target_link_libraries(map_overlay_scene_test PRIVATE simulator_ui)
add_test(NAME map_overlay_scene_and_guidance COMMAND map_overlay_scene_test)

add_executable(map_index_test tests/map_index_test.cpp)
target_link_libraries(map_index_test PRIVATE simulator_ui)
add_test(NAME map_persistent_indexes COMMAND map_index_test)

add_executable(map_saved_places_test tests/map_saved_places_test.cpp)
target_link_libraries(map_saved_places_test PRIVATE simulator_ui)
add_test(NAME map_saved_places_storage COMMAND map_saved_places_test)

set(GSI2_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/gsi2_fixture.hpp")
add_custom_command(OUTPUT "${GSI2_FIXTURE}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/gsi2_fixture.py" "${GSI2_FIXTURE}"
    DEPENDS tests/gsi2_fixture.py ../scripts/build_map_search_index.py VERBATIM)
set(OSM_GSI2_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/osm_gsi2_fixture.hpp")
add_custom_command(OUTPUT "${OSM_GSI2_FIXTURE}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_osm_pbf_search.py" "${OSM_GSI2_FIXTURE}"
    DEPENDS tests/test_osm_pbf_search.py tests/test_pmtiles_search.py ../scripts/osm_pbf_search.py ../scripts/build_map_search_index.py ../scripts/pmtiles_search.py ../scripts/split_pmtiles.py VERBATIM)
add_executable(map_search_index_test tests/map_search_index_test.cpp "${GSI2_FIXTURE}" "${OSM_GSI2_FIXTURE}")
target_include_directories(map_search_index_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(map_search_index_test PRIVATE simulator_ui)
add_test(NAME map_offline_search_index COMMAND map_search_index_test)
add_test(NAME map_pmtiles_search_builder COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_pmtiles_search.py")
add_test(NAME map_osm_pbf_search_builder COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_osm_pbf_search.py")
set(WATCH_GSI2_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/watch_gsi2_fixture.hpp")
add_custom_command(OUTPUT "${WATCH_GSI2_FIXTURE}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/watch_gsi2_fixture.py" "${WATCH_GSI2_FIXTURE}"
    DEPENDS tests/watch_gsi2_fixture.py tests/test_pmtiles_search.py VERBATIM)
add_custom_target(watch_gsi2_fixture DEPENDS "${WATCH_GSI2_FIXTURE}")
add_executable(map_search_builder_test tests/map_search_builder_test.cpp)
add_dependencies(map_search_builder_test watch_gsi2_fixture)
target_include_directories(map_search_builder_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(map_search_builder_test PRIVATE simulator_ui)
add_test(NAME map_onwatch_search_builder COMMAND map_search_builder_test)

add_executable(map_routing_test tests/map_routing_test.cpp)
target_link_libraries(map_routing_test PRIVATE simulator_ui)
add_test(NAME map_routing_contract COMMAND map_routing_test)

add_executable(map_provider_contract_test tests/map_provider_contract_test.cpp)
target_link_libraries(map_provider_contract_test PRIVATE simulator_ui)
add_test(NAME map_remote_provider_contract COMMAND map_provider_contract_test)

add_executable(map_routing_graph_test tests/map_routing_graph_test.cpp)
target_link_libraries(map_routing_graph_test PRIVATE simulator_ui)
add_test(NAME map_rg2_builder COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_rg2.py")
add_test(NAME map_routing_graph_storage COMMAND map_routing_graph_test)

add_executable(map_calculated_guidance_test tests/map_calculated_guidance_test.cpp)
target_link_libraries(map_calculated_guidance_test PRIVATE simulator_ui)
add_test(NAME map_calculated_guidance COMMAND map_calculated_guidance_test)

add_executable(map_service_test tests/map_service_test.cpp)
target_link_libraries(map_service_test PRIVATE simulator_ui)
add_test(NAME map_service_contract COMMAND map_service_test)

add_executable(map_service_data_test tests/map_service_data_test.cpp)
target_link_libraries(map_service_data_test PRIVATE simulator_ui)
add_test(NAME map_service_data_contract COMMAND map_service_data_test)

add_executable(map_native_maneuvers_test tests/map_native_maneuvers_test.cpp)
target_link_libraries(map_native_maneuvers_test PRIVATE simulator_ui)
add_test(NAME map_native_maneuvers COMMAND map_native_maneuvers_test)

add_executable(map_named_route_regression_test tests/map_named_route_regression_test.cpp)
target_link_libraries(map_named_route_regression_test PRIVATE simulator_ui)
add_test(NAME map_named_route_regression COMMAND map_named_route_regression_test)

add_executable(map_host_sd_test tests/map_host_sd_test.cpp)
target_link_libraries(map_host_sd_test PRIVATE simulator_ui)
add_test(NAME map_host_sd_structure COMMAND map_host_sd_test)

add_executable(map_simulation_test tests/map_simulation_test.cpp)
target_link_libraries(map_simulation_test PRIVATE simulator_ui)
add_test(NAME map_simulation_navigation COMMAND map_simulation_test)
if(TWATCH_DESKTOP)
    add_test(NAME sdl_maps_demo COMMAND twatch_desktop --smoke --maps-demo)
    set_tests_properties(sdl_maps_demo PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy" TIMEOUT 90)
endif()

add_executable(map_ui_navigation_test tests/map_ui_navigation_test.cpp)
add_dependencies(map_ui_navigation_test watch_gsi2_fixture)
target_include_directories(map_ui_navigation_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(map_ui_navigation_test PRIVATE simulator_ui)
add_test(NAME map_ui_navigation COMMAND map_ui_navigation_test)
add_executable(map_playback_test tests/map_playback_test.cpp)
add_test(NAME map_saved_playback COMMAND map_playback_test)
