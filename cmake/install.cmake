include(CMakePackageConfigHelpers)
set(RAINY_TOOLKIT_INSTALL_DIR "${CMAKE_BINARY_DIR}/install")

function(rainy_configure_package_dependencies)
    set(RAINY_TOOLKIT_COMPRESSION_DEPENDENCY "# HTTP compression has no exported ZLIB dependency in this build.")
    set(RAINY_TOOLKIT_HTTP3_DEPENDENCY "# The shared HTTP library has no exported HTTP/3 development dependencies.")
    if (TARGET rainy-toolkit-networking-http)
        get_target_property(rainy_http_type rainy-toolkit-networking-http TYPE)
        if (rainy_http_type STREQUAL "STATIC_LIBRARY")
            set(RAINY_TOOLKIT_HTTP3_DEPENDENCY [=[include(CMakeFindDependencyMacro)
find_dependency(OpenSSL 3.5)
find_dependency(PkgConfig)
pkg_check_modules(HTTP3_DEPS REQUIRED IMPORTED_TARGET libngtcp2>=1.24 libngtcp2_crypto_ossl>=1.24 libnghttp3>=1.12)
pkg_check_modules(HTTP3_PKG_OPENSSL REQUIRED openssl>=3.5)
if (NOT OPENSSL_VERSION VERSION_EQUAL HTTP3_PKG_OPENSSL_VERSION)
    message(FATAL_ERROR "HTTP/3 requires ngtcp2 and CMake to use the same OpenSSL version.")
endif ()]=])
        endif ()
    endif ()
    if (RAINY_ENABLE_COMPRESSION AND TARGET rainy-toolkit-networking-http)
        get_target_property(rainy_http_links rainy-toolkit-networking-http INTERFACE_LINK_LIBRARIES)
        if (rainy_http_links)
            foreach (rainy_link IN LISTS rainy_http_links)
                if (rainy_link STREQUAL "ZLIB::ZLIB" OR rainy_link STREQUAL "$<LINK_ONLY:ZLIB::ZLIB>")
                    set(RAINY_TOOLKIT_COMPRESSION_DEPENDENCY "include(CMakeFindDependencyMacro)\nfind_dependency(ZLIB)")
                endif ()
            endforeach ()
        endif ()
    endif ()
    configure_file(
            "${PROJECT_SOURCE_DIR}/cmake/rainy-toolkitDependencies.cmake.in"
            "${CMAKE_BINARY_DIR}/rainy-toolkitDependencies.cmake"
            @ONLY
    )
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL rainy_configure_package_dependencies)

write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/rainy-toolkitConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY AnyNewerVersion
)

install(
        DIRECTORY ${PROJECT_SOURCE_DIR}/cmake/
        DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib/cmake/rainy-toolkit
)

install(
        EXPORT rainy-toolkit-targets
        FILE rainy-toolkitTargets.cmake
        NAMESPACE rainy::
        DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib/cmake/rainy-toolkit
)

install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/rainy-toolkitConfigVersion.cmake
        DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib/cmake/rainy-toolkit
)

install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/rainy-toolkitDependencies.cmake
        DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib/cmake/rainy-toolkit
)
