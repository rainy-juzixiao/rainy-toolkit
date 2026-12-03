project(rainy-toolkit-networking-http)

rainy_configure_target(rainy-toolkit-networking-http)

target_include_directories(rainy-toolkit-networking-http PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

set(HTTP_SOURCES "")
rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources" ".cxx" HTTP_SOURCES)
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
