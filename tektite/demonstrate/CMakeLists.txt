add_executable(rainy-toolkit-demo-tekkitte "main.cpp")

set_target_properties(rainy-toolkit-demo-tekkitte PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
target_link_libraries(rainy-toolkit-demo-tekkitte PRIVATE
        rainy-toolkit-core
        rainy-toolkit-networking-http
)

if (RAINY_USE_CROSSCOMPILE)
    set_target_properties(rainy-toolkit-demo-tekkitte PROPERTIES LINK_FLAGS "-static")
    if (CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
        target_compile_options(rainy-toolkit-demo-tekkitte PRIVATE /source-charset:utf-8)
        target_compile_options(rainy-toolkit-demo-tekkitte PRIVATE /execution-charset:utf-8)
    endif ()
else ()
    if (MSVC)
        target_compile_options(rainy-toolkit-demo-tekkitte PRIVATE /source-charset:utf-8)
        target_compile_options(rainy-toolkit-demo-tekkitte PRIVATE /execution-charset:utf-8)
    endif ()
endif ()

if (RAINY_TOOLKIT_HAVE_CXX26_STATIC_REFLECTION)
    target_compile_features(rainy-toolkit-demo-tekkitte PUBLIC cxx_std_26)
    if (COMPILER_ID MATCHES "GCC")
        target_compile_options(rainy-toolkit-demo-tekkitte PUBLIC -freflection)
    endif ()
endif ()

#set_target_properties(rttr_core PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if (CMAKE_CXX_STANDARD GREATER_EQUAL 20)
    add_executable(rainy-coroutine-demo coroutine_demo.cpp)
    target_link_libraries(rainy-coroutine-demo PRIVATE rainy-toolkit-foundation-coroutine)
    set_target_properties(rainy-coroutine-demo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif ()

if (RAINY_ENABLE_TESTING)
    add_executable(rainy-echo-test echo_test.cc)
    target_link_libraries(rainy-echo-test PRIVATE Catch2::Catch2WithMain rainy-toolkit-networking-http)
    set_target_properties(rainy-echo-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    catch_discover_tests(rainy-echo-test)
endif ()
