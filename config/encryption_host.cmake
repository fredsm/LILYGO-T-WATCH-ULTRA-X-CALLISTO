# Use a single host crypto library in combined simulator/SDK builds.
if(NOT TARGET twatch_crypto)
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
    add_library(twatch_crypto STATIC "${CMAKE_CURRENT_LIST_DIR}/../src/encryption_manager.cpp")
    target_link_libraries(twatch_crypto PUBLIC OpenSSL::Crypto)
    if(MINGW AND OPENSSL_USE_STATIC_LIBS)
        target_link_libraries(twatch_crypto PUBLIC ws2_32 crypt32 bcrypt)
    endif()
endif()
