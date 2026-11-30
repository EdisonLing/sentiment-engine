find_package(GTest CONFIG REQUIRED)

add_executable(sentiment-tests
    ping_test.cpp
    translator_test.cpp
)

target_link_libraries(sentiment-tests PRIVATE sentiment-ipc GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(sentiment-tests)
