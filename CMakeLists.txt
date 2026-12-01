# SPDX-License-Identifier: GPL-2.0-or-later

cmake_minimum_required(VERSION 3.28)

project(sentiment-engine
    VERSION 0.1.0
    LANGUAGES CXX
)

if(NOT WIN32)
    message(FATAL_ERROR "sentiment-engine currently supports Windows only")
endif()

option(SENTIMENT_BUILD_TESTS "Build the test suite" ON)

find_package(boost_beast CONFIG REQUIRED)
find_package(boost_json CONFIG REQUIRED)

add_library(sentiment-core INTERFACE)

target_include_directories(sentiment-core INTERFACE src)

target_compile_features(sentiment-core INTERFACE cxx_std_20)

add_library(sentiment-platform STATIC
    src/platform/filesystem_windows.cpp
    src/platform/instance_lock_windows.cpp
    src/platform/process_windows.cpp
    src/platform/secure_random_windows.cpp
)

target_include_directories(sentiment-platform PUBLIC src)

target_compile_features(sentiment-platform PUBLIC cxx_std_20)

target_compile_definitions(sentiment-platform PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

target_link_libraries(sentiment-platform PRIVATE bcrypt ole32 shell32)

add_library(sentiment-ipc STATIC
    src/ipc/discovery.cpp
    src/ipc/engine_client.cpp
    src/ipc/handshake.cpp
    src/ipc/json_rpc.cpp
    src/ipc/server.cpp
    src/ipc/translator.cpp
)

target_include_directories(sentiment-ipc PUBLIC src)

target_compile_features(sentiment-ipc PUBLIC cxx_std_20)

target_link_libraries(sentiment-ipc PUBLIC Boost::beast Boost::json PRIVATE sentiment-platform)

target_compile_definitions(sentiment-ipc PUBLIC $<$<CONFIG:Debug>:SENTIMENT_DEV_BUILD>)

if(WIN32)
    target_compile_definitions(sentiment-ipc PUBLIC _WIN32_WINNT=0x0A00)
endif()

add_executable(sentiment-engine
    src/main.cpp
)

target_link_libraries(sentiment-engine PRIVATE sentiment-ipc sentiment-platform)

add_library(sentiment-control STATIC
    src/ctl/control.cpp
)

target_link_libraries(sentiment-control PUBLIC sentiment-ipc PRIVATE sentiment-platform)

add_executable(sentiment-ctl
    src/ctl/main.cpp
)

target_link_libraries(sentiment-ctl PRIVATE sentiment-control)

if(SENTIMENT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
