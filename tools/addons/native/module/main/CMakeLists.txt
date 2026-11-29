get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)
idf_component_register(SRCS "module.cpp" "${ROOT}/addons/examples/hello-native/source/hello.cpp"
    INCLUDE_DIRS "${ROOT}/sdk/include")
target_compile_options(${COMPONENT_LIB} PRIVATE -fno-exceptions -fno-rtti
    -fno-stack-protector -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables)
