idf_component_register(SRCS "module.cpp")
target_compile_options(${COMPONENT_LIB} PRIVATE -fno-exceptions -fno-rtti)
