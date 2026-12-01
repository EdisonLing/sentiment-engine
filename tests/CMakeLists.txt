# SPDX-License-Identifier: GPL-2.0-or-later

find_package(GTest CONFIG REQUIRED)

include(GoogleTest)

# one test executable per engine layer, linking only that layer and what its tests call directly;
# every test is labeled with the layer, so ctest -L <layer> runs it
function(sentiment_add_layer_tests layer)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LIBRARIES")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "sentiment_add_layer_tests(${layer}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    set(target sentiment-${layer}-tests)

    add_executable(${target} ${arg_SOURCES})

    target_link_libraries(${target} PRIVATE ${arg_LIBRARIES} GTest::gtest_main)

    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

    gtest_discover_tests(${target} PROPERTIES TIMEOUT 30 LABELS ${layer})
endfunction()

sentiment_add_layer_tests(core
    SOURCES
        engine_interface_test.cpp
    LIBRARIES
        sentiment-core
)

sentiment_add_layer_tests(platform
    SOURCES
        filesystem_test.cpp
        instance_lock_test.cpp
        process_test.cpp
        secure_random_test.cpp
    LIBRARIES
        sentiment-platform
)

sentiment_add_layer_tests(ipc
    SOURCES
        discovery_test.cpp
        engine_client_test.cpp
        handshake_test.cpp
        ipc_integration_test.cpp
        json_rpc_test.cpp
        listener_test.cpp
        session_test.cpp
        translator_test.cpp
    LIBRARIES
        sentiment-ipc
        sentiment-platform
)

sentiment_add_layer_tests(ctl
    SOURCES
        control_test.cpp
    LIBRARIES
        sentiment-control
)

# every layer includes only the layers it may depend on; it guards all of them and takes
# milliseconds, so every layer label runs it
add_test(NAME LayerIncludes
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${PROJECT_SOURCE_DIR}/src
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_layer_includes.cmake
)

set_tests_properties(LayerIncludes PROPERTIES LABELS "core;platform;ipc;ctl")
