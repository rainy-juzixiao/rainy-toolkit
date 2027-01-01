# Copyright 2026 rainy-juzixiao
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

project(rainy-toolkit-networking-websocket)
rainy_configure_target(rainy-toolkit-networking-websocket)

target_include_directories(rainy-toolkit-networking-websocket
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/sources" ".cxx" WEBSOCKET_SOURCES)
target_sources(rainy-toolkit-networking-websocket PRIVATE ${WEBSOCKET_SOURCES})
target_link_libraries(rainy-toolkit-networking-websocket
        PUBLIC rainy-toolkit-networking-http rainy-toolkit-core
        PRIVATE rainy-toolkit-foundation-io-network
)

if (RAINY_ENABLE_TESTING)
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/tests" ".cc" WEBSOCKET_TESTS)
    add_executable(rainy-toolkit-networking-websocket-unit-test ${WEBSOCKET_TESTS})
    target_link_libraries(rainy-toolkit-networking-websocket-unit-test
            PRIVATE Catch2::Catch2WithMain rainy-toolkit-networking-websocket)
    if (RAINY_ENABLE_COMPRESSION)
        find_package(ZLIB REQUIRED)
        target_link_libraries(rainy-toolkit-networking-websocket-unit-test PRIVATE ZLIB::ZLIB)
    endif ()
    set_target_properties(rainy-toolkit-networking-websocket-unit-test
            PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    catch_discover_tests(rainy-toolkit-networking-websocket-unit-test)
endif ()

if (RAINY_ENABLE_NETWORKING_BENCHMARKS)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../http/benchmarks/http_benchmark_support.hpp
                   ${CMAKE_CURRENT_BINARY_DIR}/benchmark-include/rainy/networking/http/benchmarks/http_benchmark_support.hpp COPYONLY)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../websocket/benchmarks/websocket_benchmark_support.hpp
                   ${CMAKE_CURRENT_BINARY_DIR}/benchmark-include/rainy/networking/websocket/benchmarks/websocket_benchmark_support.hpp COPYONLY)
    set(WEBSOCKET_BENCHMARK_FILES "")
    rainy_load_flodar_files("${CMAKE_CURRENT_SOURCE_DIR}/benchmarks" ".cc" WEBSOCKET_BENCHMARK_FILES)
    if (NOT WEBSOCKET_BENCHMARK_FILES)
        message(FATAL_ERROR "RAINY_ENABLE_NETWORKING_BENCHMARKS is ON but no WebSocket benchmark sources were found.")
    endif ()
    add_executable(rainy-toolkit-networking-websocket-benchmark ${WEBSOCKET_BENCHMARK_FILES})
    target_compile_definitions(rainy-toolkit-networking-websocket-benchmark PRIVATE RAINY_BENCH_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../http/tests/fixtures/")
    target_include_directories(rainy-toolkit-networking-websocket-benchmark PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/benchmark-include)
    target_link_libraries(rainy-toolkit-networking-websocket-benchmark
            PRIVATE benchmark::benchmark_main rainy-toolkit-networking-websocket)
    if (RAINY_ENABLE_COMPRESSION)
        find_package(ZLIB REQUIRED)
        target_link_libraries(rainy-toolkit-networking-websocket-benchmark PRIVATE ZLIB::ZLIB)
    endif ()
    if (WIN32)
        target_link_libraries(rainy-toolkit-networking-websocket-benchmark PRIVATE psapi)
    endif ()
    set_target_properties(rainy-toolkit-networking-websocket-benchmark
            PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    unset(WEBSOCKET_BENCHMARK_FILES)
endif ()

install(TARGETS rainy-toolkit-networking-websocket EXPORT rainy-toolkit-targets
        RUNTIME DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/bin
        LIBRARY DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib
        ARCHIVE DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/lib)
install(DIRECTORY include/ DESTINATION ${RAINY_TOOLKIT_INSTALL_DIR}/include)
