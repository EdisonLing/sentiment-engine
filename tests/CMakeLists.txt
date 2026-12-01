find_package(GTest CONFIG REQUIRED)

add_executable(sentiment-tests
    control_test.cpp
    discovery_test.cpp
    engine_client_test.cpp
    engine_interface_test.cpp
    filesystem_test.cpp
    handshake_test.cpp
    instance_lock_test.cpp
    ipc_integration_test.cpp
    json_rpc_test.cpp
    listener_test.cpp
    process_test.cpp
    secure_random_test.cpp
    session_test.cpp
    translator_test.cpp
)

target_link_libraries(sentiment-tests PRIVATE sentiment-control sentiment-core sentiment-ipc sentiment-platform GTest::gtest_main)

target_compile_definitions(sentiment-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

include(GoogleTest)
gtest_discover_tests(sentiment-tests PROPERTIES TIMEOUT 30)
