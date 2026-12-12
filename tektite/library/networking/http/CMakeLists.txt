project(rainy-toolkit-networking-http)

rainy_configure_target(rainy-toolkit-networking-http)

target_include_directories(rainy-toolkit-networking-http PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

set(HTTP_SOURCES "")
rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources" ".cxx" HTTP_SOURCES)
option(RAINY_ENABLE_HTTP3 "Build the optional HTTP/3 backend" OFF)
set(RAINY_HAS_HTTP3 0)
list(FILTER HTTP_SOURCES EXCLUDE REGEX "/sources/http3/")
if (RAINY_ENABLE_HTTP3)
    find_package(OpenSSL 3.5 QUIET)
    find_package(PkgConfig QUIET)
    if (OpenSSL_FOUND AND PkgConfig_FOUND)
        pkg_check_modules(HTTP3_DEPS QUIET IMPORTED_TARGET libngtcp2>=1.24 libngtcp2_crypto_ossl>=1.24 libnghttp3>=1.12)
        pkg_check_modules(HTTP3_PKG_OPENSSL QUIET openssl)
        if (HTTP3_DEPS_FOUND AND OPENSSL_VERSION VERSION_EQUAL HTTP3_PKG_OPENSSL_VERSION)
            set(RAINY_HAS_HTTP3 1)
            rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources/http3" ".cxx" HTTP3_SOURCES)
            target_sources(rainy-toolkit-networking-http PRIVATE ${HTTP3_SOURCES})
            target_link_libraries(rainy-toolkit-networking-http PRIVATE PkgConfig::HTTP3_DEPS OpenSSL::SSL OpenSSL::Crypto)
        endif ()
    endif ()
    if (NOT RAINY_HAS_HTTP3)
        message(STATUS "HTTP/3 requested but ngtcp2, nghttp3, or a matching OpenSSL QUIC library is unavailable")
    endif ()
endif ()

target_compile_definitions(rainy-toolkit-networking-http PUBLIC RAINY_HAS_HTTP3=${RAINY_HAS_HTTP3})
target_sources(rainy-toolkit-networking-http PRIVATE ${HTTP_SOURCES})
target_link_libraries(rainy-toolkit-networking-http PUBLIC rainy-toolkit-core rainy-toolkit-foundation-io-network)

if (RAINY_ENABLE_TESTING)
    set(HTTP_TEST_FILES "")
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/tests" ".cc" HTTP_TEST_FILES)
    add_executable(rainy-toolkit-networking-http-unit-test ${HTTP_TEST_FILES})
    target_link_libraries(rainy-toolkit-networking-http-unit-test PRIVATE Catch2::Catch2WithMain rainy-toolkit-networking-http)
    catch_discover_tests(rainy-toolkit-networking-http-unit-test)
    set_target_properties(rainy-toolkit-networking-http-unit-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    unset(HTTP_TEST_FILES)
endif ()

install(TARGETS rainy-toolkit-networking-http EXPORT rainy-toolkit-targets
        RUNTIME DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/bin
        LIBRARY DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib
        ARCHIVE DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib)

install(DIRECTORY include/ DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/include)

unset(HTTP_SOURCES)
