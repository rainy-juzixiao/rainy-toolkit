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
    find_package(PkgConfig QUIET)
    if (OpenSSL_FOUND AND OPENSSL_VERSION VERSION_GREATER_EQUAL 3.5 AND PkgConfig_FOUND)
        pkg_check_modules(HTTP3_DEPS QUIET IMPORTED_TARGET libngtcp2>=1.24 libngtcp2_crypto_ossl>=1.24 libnghttp3>=1.12)
        pkg_check_modules(HTTP3_PKG_OPENSSL QUIET openssl)
        if (HTTP3_DEPS_FOUND AND OPENSSL_VERSION VERSION_EQUAL HTTP3_PKG_OPENSSL_VERSION)
            set(HTTP3_OPENSSL_ELF_VERIFIED FALSE)
            # pkg-config can resolve a different OpenSSL than the shared QUIC adapter uses.
            if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_READELF AND
                pkgcfg_lib_HTTP3_DEPS_ngtcp2_crypto_ossl MATCHES "\\.so(\\.|$)")
                execute_process(
                        COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C "${CMAKE_READELF}" -d "${pkgcfg_lib_HTTP3_DEPS_ngtcp2_crypto_ossl}"
                        OUTPUT_VARIABLE HTTP3_CRYPTO_DYNAMIC
                        COMMAND_ERROR_IS_FATAL ANY
                )
                set(HTTP3_OPENSSL_ELF_VERIFIED TRUE)
                foreach (component IN ITEMS ssl crypto)
                    string(REGEX MATCH "Shared library: \\[(lib${component}\\.so[^]]*)\\]" needed "${HTTP3_CRYPTO_DYNAMIC}")
                    if (needed)
                        set(required_soname "${CMAKE_MATCH_1}")
                        string(TOUPPER "${component}" component_upper)
                        set(selected "${OPENSSL_${component_upper}_LIBRARY}")
                        unset(selected_soname)
                        if (selected MATCHES "\\.so(\\.|$)")
                            execute_process(
                                    COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C "${CMAKE_READELF}" -d "${selected}"
                                    OUTPUT_VARIABLE selected_dynamic
                                    COMMAND_ERROR_IS_FATAL ANY
                            )
                            string(REGEX MATCH "Library soname: \\[([^]]+)\\]" soname_entry "${selected_dynamic}")
                            set(selected_soname "${CMAKE_MATCH_1}")
                        endif ()
                        if (NOT selected_soname STREQUAL required_soname)
                            message(FATAL_ERROR
                                    "HTTP/3: libngtcp2_crypto_ossl requires ${required_soname}, but CMake selected ${selected}. "
                                    "Use a clean build directory with the shared OpenSSL used by ngtcp2 "
                                    "(for system ngtcp2, configure without the vcpkg OpenSSL).")
                        endif ()
                    else ()
                        set(HTTP3_OPENSSL_ELF_VERIFIED FALSE)
                    endif ()
                endforeach ()
            endif ()
            if (NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
                include(CheckCXXSourceRuns)
                include(CMakePushCheckState)
                cmake_push_check_state(RESET)
                set(CMAKE_REQUIRED_LIBRARIES PkgConfig::HTTP3_DEPS OpenSSL::SSL OpenSSL::Crypto)
                unset(HTTP3_OPENSSL_SESSION_WORKS CACHE)
                check_cxx_source_runs([=[
                    #include <openssl/ssl.h>
                    #include <ngtcp2/ngtcp2_crypto_ossl.h>

                    int main() {
                        if (ngtcp2_crypto_ossl_init() != 0)
                            return 1;
                        SSL_CTX *context = SSL_CTX_new(TLS_method());
                        if (!context)
                            return 1;
                        const bool roles[] = {true, false};
                        for (bool client : roles) {
                            SSL *session = SSL_new(context);
                            ngtcp2_crypto_ossl_ctx *crypto = nullptr;
                            if (!session || ngtcp2_crypto_ossl_ctx_new(&crypto, session) != 0)
                                return 1;
                            if (client)
                                SSL_set_connect_state(session);
                            else
                                SSL_set_accept_state(session);
                            const int result = client ? ngtcp2_crypto_ossl_configure_client_session(session)
                                                      : ngtcp2_crypto_ossl_configure_server_session(session);
                            SSL_free(session);
                            ngtcp2_crypto_ossl_ctx_del(crypto);
                            if (result != 0)
                                return 1;
                        }
                        SSL_CTX_free(context);
                        return 0;
                    }
                ]=] HTTP3_OPENSSL_SESSION_WORKS)
                cmake_pop_check_state()
                if (NOT HTTP3_OPENSSL_SESSION_WORKS)
                    message(FATAL_ERROR
                            "HTTP/3: the ngtcp2 OpenSSL adapter could not configure QUIC TLS sessions. "
                            "Select the OpenSSL installation used by ngtcp2 and make its runtime libraries available.")
                endif ()
            elseif (NOT HTTP3_OPENSSL_ELF_VERIFIED)
                message(FATAL_ERROR
                        "HTTP/3: cannot verify ngtcp2 and OpenSSL compatibility for this cross build. "
                        "Configure CMAKE_CROSSCOMPILING_EMULATOR or build natively on the target platform.")
            endif ()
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

set(RAINY_HAS_COMPRESSION 0)
if (RAINY_ENABLE_COMPRESSION)
    find_package(ZLIB REQUIRED)
    set(RAINY_HAS_COMPRESSION 1)
    message(STATUS "HTTP compression enabled with ZLIB::ZLIB")
endif ()

target_compile_definitions(rainy-toolkit-networking-http PUBLIC RAINY_HAS_HTTP3=${RAINY_HAS_HTTP3})
target_compile_definitions(rainy-toolkit-networking-http PUBLIC RAINY_HAS_COMPRESSION=${RAINY_HAS_COMPRESSION})
target_sources(rainy-toolkit-networking-http PRIVATE ${HTTP_SOURCES})
target_link_libraries(rainy-toolkit-networking-http PUBLIC rainy-toolkit-core rainy-toolkit-foundation-io-network)
if (RAINY_ENABLE_COMPRESSION)
    target_link_libraries(rainy-toolkit-networking-http PRIVATE ZLIB::ZLIB)
endif ()
if (TARGET rainy-toolkit-foundation-coroutine)
    target_link_libraries(rainy-toolkit-networking-http PUBLIC rainy-toolkit-foundation-coroutine)
endif ()
if (WIN32)
    target_link_libraries(rainy-toolkit-networking-http PRIVATE ws2_32)
endif ()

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
