project(rainy-toolkit-networking-http)

rainy_configure_target(rainy-toolkit-networking-http)

target_include_directories(rainy-toolkit-networking-http PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

set(HTTP_SOURCES "")
rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources" ".cxx" HTTP_SOURCES)
if (DEFINED RAINY_ENABLE_HTTP3 AND NOT RAINY_ENABLE_HTTP3)
    message(FATAL_ERROR "HTTP/3 is required. Remove the obsolete RAINY_ENABLE_HTTP3=OFF cache entry.")
endif ()
find_package(PkgConfig REQUIRED)
pkg_check_modules(HTTP3_DEPS REQUIRED IMPORTED_TARGET libngtcp2>=1.24 libngtcp2_crypto_ossl>=1.24 libnghttp3>=1.12)
pkg_check_modules(HTTP3_PKG_OPENSSL REQUIRED openssl>=3.5)
# Keep the selected QUIC headers ahead of system installations such as /usr/local/include.
set_property(TARGET rainy-toolkit-networking-http PROPERTY NO_SYSTEM_FROM_IMPORTED ON)
target_include_directories(rainy-toolkit-networking-http BEFORE PRIVATE ${HTTP3_DEPS_INCLUDE_DIRS})
if (NOT OPENSSL_VERSION VERSION_EQUAL HTTP3_PKG_OPENSSL_VERSION)
    message(FATAL_ERROR "HTTP/3 requires ngtcp2 and CMake to use the same OpenSSL version.")
endif ()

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
    if (WIN32 AND IS_ABSOLUTE "${pkgcfg_lib_HTTP3_DEPS_ngtcp2_crypto_ossl}")
        # Run the probe with the DLLs beside the selected release or debug import libraries.
        get_filename_component(HTTP3_LIBRARY_DIR "${pkgcfg_lib_HTTP3_DEPS_ngtcp2_crypto_ossl}" DIRECTORY)
        get_filename_component(HTTP3_RUNTIME_PREFIX "${HTTP3_LIBRARY_DIR}" DIRECTORY)
        if (IS_DIRECTORY "${HTTP3_RUNTIME_PREFIX}/bin")
            set(HTTP3_ORIGINAL_PATH "$ENV{PATH}")
            set(ENV{PATH} "${HTTP3_RUNTIME_PREFIX}/bin;$ENV{PATH}")
        endif ()
    endif ()
    set(HTTP3_PROBE "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/http3_probe.cxx")
    file(CONFIGURE OUTPUT "${HTTP3_PROBE}" CONTENT [=[
        #include <openssl/ssl.h>
        #include <nghttp3/nghttp3.h>
        #include <ngtcp2/ngtcp2_crypto_ossl.h>

        int main() {
            if (ngtcp2_version(0)->version_num != NGTCP2_VERSION_NUM ||
                nghttp3_version(0)->version_num != NGHTTP3_VERSION_NUM)
                return 2;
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
    ]=])
    # Use the same include precedence for the probe and the HTTP target.
    try_run(HTTP3_PROBE_RESULT HTTP3_PROBE_COMPILED
            "${CMAKE_CURRENT_BINARY_DIR}" "${HTTP3_PROBE}"
            CMAKE_FLAGS "-DCMAKE_NO_SYSTEM_FROM_IMPORTED:BOOL=ON"
                        "-DINCLUDE_DIRECTORIES:STRING=${HTTP3_DEPS_INCLUDE_DIRS}"
            LINK_LIBRARIES PkgConfig::HTTP3_DEPS OpenSSL::SSL OpenSSL::Crypto)
    if (DEFINED HTTP3_ORIGINAL_PATH)
        set(ENV{PATH} "${HTTP3_ORIGINAL_PATH}")
        unset(HTTP3_ORIGINAL_PATH)
    endif ()
    if (NOT HTTP3_PROBE_COMPILED)
        message(FATAL_ERROR "HTTP/3: could not compile and link the ngtcp2, nghttp3 and OpenSSL probe.")
    elseif (HTTP3_PROBE_RESULT STREQUAL "2")
        message(FATAL_ERROR "HTTP/3: ngtcp2 or nghttp3 headers and runtime libraries differ in version. "
                            "Check the include and library search paths for conflicting installations.")
    elseif (NOT HTTP3_PROBE_RESULT STREQUAL "0")
        message(FATAL_ERROR
                "HTTP/3: the ngtcp2 OpenSSL adapter could not configure QUIC TLS sessions. "
                "Select the OpenSSL installation used by ngtcp2 and make its runtime libraries available.")
    endif ()
elseif (NOT HTTP3_OPENSSL_ELF_VERIFIED)
    message(FATAL_ERROR
            "HTTP/3: cannot verify ngtcp2 and OpenSSL compatibility for this cross build. "
            "Configure CMAKE_CROSSCOMPILING_EMULATOR or build natively on the target platform.")
endif ()

target_link_libraries(rainy-toolkit-networking-http PRIVATE PkgConfig::HTTP3_DEPS OpenSSL::SSL OpenSSL::Crypto)

set(RAINY_HAS_COMPRESSION 0)
if (RAINY_ENABLE_COMPRESSION)
    find_package(ZLIB REQUIRED)
    set(RAINY_HAS_COMPRESSION 1)
    message(STATUS "HTTP compression enabled with ZLIB::ZLIB")
endif ()

target_compile_definitions(rainy-toolkit-networking-http PUBLIC RAINY_HAS_HTTP3=1)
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

add_library(rainy-toolkit-networking-http-json INTERFACE)
target_link_libraries(rainy-toolkit-networking-http-json INTERFACE
        rainy-toolkit-networking-http
        rainy-toolkit-foundation-willow)

if (RAINY_ENABLE_TESTING)
    set(HTTP_TEST_FILES "")
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/tests" ".cc" HTTP_TEST_FILES)
    add_executable(rainy-toolkit-networking-http-unit-test ${HTTP_TEST_FILES})
    target_link_libraries(rainy-toolkit-networking-http-unit-test PRIVATE Catch2::Catch2WithMain rainy-toolkit-networking-http)
    catch_discover_tests(rainy-toolkit-networking-http-unit-test
            PROPERTIES ENVIRONMENT "RAINY_HTTP3_DIAGNOSTICS=1")
    set_target_properties(rainy-toolkit-networking-http-unit-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    unset(HTTP_TEST_FILES)

    set(HTTP_JSON_TEST_FILES "")
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/tests-json" ".cc" HTTP_JSON_TEST_FILES)
    add_executable(rainy-toolkit-networking-http-json-unit-test ${HTTP_JSON_TEST_FILES})
    target_link_libraries(rainy-toolkit-networking-http-json-unit-test PRIVATE
            Catch2::Catch2WithMain
            rainy-toolkit-networking-http-json)
    catch_discover_tests(rainy-toolkit-networking-http-json-unit-test)
    set_target_properties(rainy-toolkit-networking-http-json-unit-test PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    unset(HTTP_JSON_TEST_FILES)
endif ()

if (RAINY_ENABLE_NETWORKING_BENCHMARKS)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../http/benchmarks/http_benchmark_support.hpp
                   ${CMAKE_CURRENT_BINARY_DIR}/benchmark-include/rainy/networking/http/benchmarks/http_benchmark_support.hpp COPYONLY)
    set(HTTP_BENCHMARK_FILES "")
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/benchmarks" ".cc" HTTP_BENCHMARK_FILES)
    if (NOT HTTP_BENCHMARK_FILES)
        message(FATAL_ERROR "RAINY_ENABLE_NETWORKING_BENCHMARKS is ON but no HTTP benchmark sources were found.")
    endif ()
    add_executable(rainy-toolkit-networking-http-benchmark ${HTTP_BENCHMARK_FILES})
    target_compile_definitions(rainy-toolkit-networking-http-benchmark PRIVATE RAINY_BENCH_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../http/tests/fixtures/")
    target_include_directories(rainy-toolkit-networking-http-benchmark PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/benchmark-include)
    target_link_libraries(rainy-toolkit-networking-http-benchmark PRIVATE benchmark::benchmark_main rainy-toolkit-networking-http)
    if (RAINY_ENABLE_COMPRESSION)
        target_link_libraries(rainy-toolkit-networking-http-benchmark PRIVATE ZLIB::ZLIB)
    endif ()
    if (WIN32)
        target_link_libraries(rainy-toolkit-networking-http-benchmark PRIVATE psapi iphlpapi)
    endif ()
    set_target_properties(rainy-toolkit-networking-http-benchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    if (RAINY_ENABLE_TESTING)
        add_executable(rainy-toolkit-networking-benchmark-unit-test benchmark-tests/statistics.cc)
        target_include_directories(rainy-toolkit-networking-benchmark-unit-test PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/benchmark-include)
        target_compile_definitions(rainy-toolkit-networking-benchmark-unit-test PRIVATE RAINY_BENCH_FIXTURES="")
        target_link_libraries(rainy-toolkit-networking-benchmark-unit-test PRIVATE
                Catch2::Catch2WithMain benchmark::benchmark rainy-toolkit-networking-http)
        if (WIN32)
            target_link_libraries(rainy-toolkit-networking-benchmark-unit-test PRIVATE psapi)
        endif ()
        set_target_properties(rainy-toolkit-networking-benchmark-unit-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
        catch_discover_tests(rainy-toolkit-networking-benchmark-unit-test)
    endif ()
    unset(HTTP_BENCHMARK_FILES)
endif ()

install(TARGETS rainy-toolkit-networking-http EXPORT rainy-toolkit-targets
        RUNTIME DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/bin
        LIBRARY DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib
        ARCHIVE DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib)

install(TARGETS rainy-toolkit-networking-http-json EXPORT rainy-toolkit-targets)

install(DIRECTORY include/ DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/include)

unset(HTTP_SOURCES)
