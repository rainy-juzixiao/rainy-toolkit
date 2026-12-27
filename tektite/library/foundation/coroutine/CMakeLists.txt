#                                 Apache License
#                           Version 2.0, January 2004
#                        http://www.apache.org/licenses/
#
#   Copyright 2026 rainy-juzixiao
#
#   Licensed under the Apache License, Version 2.0 (the "License");
#   you may not use this file except in compliance with the License.
#   You may obtain a copy of the License at
#
#       http://www.apache.org/licenses/LICENSE-2.0
#
#   Unless required by applicable law or agreed to in writing, software
#   distributed under the License is distributed on an "AS IS" BASIS,
#   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#   See the License for the specific language governing permissions and
#   limitations under the License.

project(rainy-toolkit-foundation-coroutine)

rainy_configure_target(rainy-toolkit-foundation-coroutine)

target_include_directories(rainy-toolkit-foundation-coroutine PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources" ".cxx" COROUTINE_SOURCES)
target_sources(rainy-toolkit-foundation-coroutine PRIVATE ${COROUTINE_SOURCES})

target_link_libraries(rainy-toolkit-foundation-coroutine PUBLIC rainy-toolkit-core rainy-toolkit-foundation-concurrency)

if (RAINY_ENABLE_TESTING)
    set(RAINY_FOUNDATION_COROUTINE_TEST_FILES "")
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/tests" ".cc" RAINY_FOUNDATION_COROUTINE_TEST_FILES)
    add_executable(rainy-toolkit-foundation-coroutine-unit-test ${RAINY_FOUNDATION_COROUTINE_TEST_FILES})
    target_link_libraries(rainy-toolkit-foundation-coroutine-unit-test PRIVATE Catch2::Catch2WithMain rainy-toolkit-foundation-coroutine rainy-toolkit-foundation-io-context)
    catch_discover_tests(rainy-toolkit-foundation-coroutine-unit-test)
    set_target_properties(rainy-toolkit-foundation-coroutine-unit-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    unset(RAINY_FOUNDATION_COROUTINE_TEST_FILES)
endif ()
unset(COROUTINE_SOURCES)

install(TARGETS rainy-toolkit-foundation-coroutine EXPORT rainy-toolkit-targets
        RUNTIME DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/bin
        LIBRARY DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib
        ARCHIVE DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib)
install(DIRECTORY include/ DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/include)
