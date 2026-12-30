include(CMakePackageConfigHelpers)
set(RAINY_TOOLKIT_INSTALL_DIR "${CMAKE_BINARY_DIR}/install")

function(rainy_configure_compression_dependency)
    set(RAINY_TOOLKIT_COMPRESSION_DEPENDENCY "# HTTP compression has no exported ZLIB dependency in this build.")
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

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL rainy_configure_compression_dependency)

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
