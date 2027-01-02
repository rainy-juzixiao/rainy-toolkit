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

project(rainy-toolkit-core)

if (RAINY_ENABLE_TESTING)
    include(Catch)
endif ()

rainy_configure_target(rainy-toolkit-core)

target_include_directories(rainy-toolkit-core PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources" ".cxx" SUBDIR_SOURCES)
target_sources(rainy-toolkit-core PRIVATE ${SUBDIR_SOURCES})

if (RAINY_ENABLE_TESTING)
    set(RAINY_TOOLKIT_CORE_TEST_FILES "")

    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/tests" ".cc" RAINY_TOOLKIT_CORE_TEST_FILES)

    add_executable(rainy-toolkit-core-unit-test ${RAINY_TOOLKIT_CORE_TEST_FILES})

    # Workaround: MSVC 14.51 (VS 2026) crashes with an internal compiler error
    # (C1001, compiler file 'src/vctools/Compiler/Utc/src/p2/main.cpp') while
    # optimizing tests/simd/reduce.cc with /O2 for ARM64. It is a toolset defect -
    # the same translation unit compiles fine with MSVC 14.44 - so build it
    # unoptimized on that target only. Drop this once the toolset is fixed.
    # MSVC_CXX_ARCHITECTURE_ID casing differs between targets
    string(TOUPPER "${MSVC_CXX_ARCHITECTURE_ID}" RAINY_MSVC_ARCH_ID)
    if (MSVC AND RAINY_MSVC_ARCH_ID STREQUAL "ARM64")
        set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/tests/simd/reduce.cc"
                PROPERTIES COMPILE_OPTIONS "/Od")
    endif ()

    target_include_directories(rainy-toolkit-core-unit-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(rainy-toolkit-core-unit-test PRIVATE Catch2::Catch2WithMain rainy-toolkit-core)

    catch_discover_tests(rainy-toolkit-core-unit-test)

    set_target_properties(rainy-toolkit-core-unit-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

    unset(RAINY_TOOLKIT_CORE_TEST_FILES)
endif ()

set(RAINY_TOOLKIT_CORE_BENCHMARK_FILES "")

rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/benchmarks" ".cc" RAINY_TOOLKIT_CORE_BENCHMARK_FILES)

add_executable(rainy-toolkit-core-benchmark ${RAINY_TOOLKIT_CORE_BENCHMARK_FILES})

target_link_libraries(rainy-toolkit-core-benchmark PRIVATE benchmark::benchmark_main rainy-toolkit-core)

set_target_properties(rainy-toolkit-core-benchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

unset(RAINY_TOOLKIT_CORE_BENCHMARK_FILES)

if (CMAKE_CXX_STANDARD GREATER_EQUAL 26)
    check_cxx26_static_reflection()
else ()
    set(RAINY_TOOLKIT_HAVE_CXX26_STATIC_REFLECTION FALSE)
endif ()

if (RAINY_TOOLKIT_HAVE_CXX26_STATIC_REFLECTION)
    target_compile_options(rainy-toolkit-core PUBLIC -std=c++26 -freflection)
endif()

install(TARGETS rainy-toolkit-core EXPORT rainy-toolkit-targets
        RUNTIME DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/bin
        LIBRARY DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib
        ARCHIVE DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib)

install(DIRECTORY include/ DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/include)
