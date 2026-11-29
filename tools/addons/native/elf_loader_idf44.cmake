# Espressif elf_loader 2.1.0 uses C11 atomic function pointers, which
# IDF 4.4's newlib stdatomic.h does not implement correctly. Keep the
# managed component pristine and compile a narrowly patched build copy.
function(twatch_elf_loader_idf44)
    if(NOT IDF_VERSION_MAJOR EQUAL 4 OR NOT IDF_VERSION_MINOR EQUAL 4)
        return()
    endif()

    idf_component_get_property(loader espressif__elf_loader COMPONENT_LIB)
    idf_component_get_property(loader_dir espressif__elf_loader COMPONENT_DIR)
    set(original "${loader_dir}/src/esp_elf.c")
    set(patched "${CMAKE_CURRENT_BINARY_DIR}/twatch_elf_loader_compat/esp_elf.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" source)

    # Preserve the upstream default resolver and sequentially consistent
    # atomic loads/stores using the GCC builtins (a 32-bit Xtensa pointer).
    # Fail closed if the pinned upstream source changes.
    function(twatch_replace_exact old new)
        string(FIND "${source}" "${old}" position)
        if(position EQUAL -1)
            message(FATAL_ERROR "elf_loader 2.1.0 IDF 4.4 compatibility patch no longer matches: ${old}")
        endif()
        string(REPLACE "${old}" "${new}" source "${source}")
        set(source "${source}" PARENT_SCOPE)
    endfunction()

    twatch_replace_exact("#include <stdatomic.h>" "/* IDF 4.4: use GCC atomic builtins for the resolver. */")
    twatch_replace_exact("static _Atomic(symbol_resolver) current_resolver = elf_find_sym_default;"
        "static symbol_resolver current_resolver = elf_find_sym_default;")
    twatch_replace_exact("atomic_load(&current_resolver)"
        "__atomic_load_n(&current_resolver, __ATOMIC_SEQ_CST)")
    twatch_replace_exact("atomic_store(&current_resolver, resolver)"
        "__atomic_store_n(&current_resolver, resolver, __ATOMIC_SEQ_CST)")
    twatch_replace_exact("atomic_store(&current_resolver, elf_find_sym_default)"
        "__atomic_store_n(&current_resolver, elf_find_sym_default, __ATOMIC_SEQ_CST)")

    get_target_property(sources "${loader}" SOURCES)
    list(FIND sources "${original}" source_index)
    if(source_index EQUAL -1)
        message(FATAL_ERROR "Expected elf_loader source not found in ${loader}: ${original}")
    endif()
    if(EXISTS "${patched}")
        file(READ "${patched}" existing)
    endif()
    if(NOT DEFINED existing OR NOT existing STREQUAL source)
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/twatch_elf_loader_compat")
        file(WRITE "${patched}" "${source}")
    endif()
    list(REMOVE_AT sources ${source_index})
    list(INSERT sources ${source_index} "${patched}")
    set_property(TARGET "${loader}" PROPERTY SOURCES "${sources}")
    message(STATUS "Using elf_loader 2.1.0 IDF 4.4 atomic resolver compatibility")
endfunction()
