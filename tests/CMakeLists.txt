find_package(GTest CONFIG REQUIRED)

add_executable(sentiment-tests
    ipc_integration_test.cpp
    listener_test.cpp
    session_test.cpp
    translator_test.cpp
)

target_link_libraries(sentiment-tests PRIVATE sentiment-ipc GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(sentiment-tests PROPERTIES TIMEOUT 30)
