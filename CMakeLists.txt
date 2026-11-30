cmake_minimum_required(VERSION 3.28)

project(sentiment-engine
    VERSION 0.1.0
    LANGUAGES CXX
)

option(SENTIMENT_BUILD_TESTS "Build the test suite" ON)

find_package(boost_beast CONFIG REQUIRED)

add_library(sentiment-ipc STATIC
    src/ipc/ping_server.cpp
    src/ipc/server.cpp
    src/ipc/translator.cpp
)

target_include_directories(sentiment-ipc PUBLIC src)

target_compile_features(sentiment-ipc PUBLIC cxx_std_20)

target_link_libraries(sentiment-ipc PUBLIC Boost::beast)

if(WIN32)
    target_compile_definitions(sentiment-ipc PUBLIC _WIN32_WINNT=0x0A00)
endif()

add_executable(sentiment-engine
    src/main.cpp
)

target_link_libraries(sentiment-engine PRIVATE sentiment-ipc)

if(SENTIMENT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
