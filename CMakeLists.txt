cmake_minimum_required(VERSION 3.24)
project(orderbook_engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)
include(FetchContent)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
option(OB_BENCHMARKS "Build Google Benchmark and the latency runner" ON)
option(OB_FUZZ "Build the Clang libFuzzer parser target" OFF)
option(OB_SANITIZE "Instrument project code with ASan and UBSan" OFF)

add_library(ob_warnings INTERFACE)
target_compile_options(ob_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
if(OB_SANITIZE)
    target_compile_options(ob_warnings INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(ob_warnings INTERFACE -fsanitize=address,undefined)
endif()

add_library(orderbook src/book.cpp src/strategy.cpp)
target_include_directories(orderbook PUBLIC include)
target_link_libraries(orderbook PUBLIC ob_warnings)

add_executable(itch_replay src/replay.cpp)
target_link_libraries(itch_replay PRIVATE orderbook Threads::Threads ZLIB::ZLIB)
add_executable(match_log src/match_log.cpp)
target_link_libraries(match_log PRIVATE orderbook)

if(BUILD_TESTING)
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    FetchContent_Declare(googletest
        URL https://codeload.github.com/google/googletest/tar.gz/refs/tags/v1.15.2
        URL_HASH SHA256=7b42b4d6ed48810c5362c265a17faebe90dc2373c885e5216439d37927f02926)
    FetchContent_MakeAvailable(googletest)
    add_executable(ob_tests tests/unit.cpp tests/book_model.cpp tests/allocation.cpp)
    target_link_libraries(ob_tests PRIVATE orderbook GTest::gtest_main Threads::Threads)
    include(GoogleTest)
    gtest_discover_tests(ob_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 30)
    foreach(case IN ITEMS replay_oracle replay_boundaries replay_failures threaded_shutdown
                          match_determinism malformed_commands output_failures day_events download_integrity)
        add_test(NAME integration.${case}
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.py
                    $<TARGET_FILE:itch_replay> $<TARGET_FILE:match_log> ${case})
        set_tests_properties(integration.${case} PROPERTIES TIMEOUT 60)
    endforeach()
endif()

if(OB_BENCHMARKS)
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(benchmark
        URL https://codeload.github.com/google/benchmark/tar.gz/refs/tags/v1.9.1
        URL_HASH SHA256=32131c08ee31eeff2c8968d7e874f3cb648034377dfc32a4c377fa8796d84981)
    FetchContent_MakeAvailable(benchmark)
    add_executable(ob_benchmark bench/benchmark.cpp)
    target_link_libraries(ob_benchmark PRIVATE orderbook benchmark::benchmark_main)
    add_executable(ob_latency bench/latency.cpp)
    target_link_libraries(ob_latency PRIVATE orderbook Threads::Threads)
    if(BUILD_TESTING)
        add_test(NAME benchmark.latency COMMAND ob_latency)
        set_tests_properties(benchmark.latency PROPERTIES TIMEOUT 30)
        if(APPLE)
            add_library(ob_fail_thread SHARED tests/fail_thread.cpp)
            target_link_libraries(ob_fail_thread PRIVATE ob_warnings Threads::Threads)
            add_test(NAME benchmark.thread_start_failure
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/benchmark_start_failure.py
                        $<TARGET_FILE:ob_latency> $<TARGET_FILE:ob_fail_thread>)
            set_tests_properties(benchmark.thread_start_failure PROPERTIES TIMEOUT 30)
        endif()
    endif()
endif()

if(OB_FUZZ)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "OB_FUZZ requires a Clang distribution with libFuzzer")
    endif()
    add_executable(fuzz_itch tests/fuzz_itch.cpp)
    target_include_directories(fuzz_itch PRIVATE include)
    target_link_libraries(fuzz_itch PRIVATE ob_warnings)
    target_compile_options(fuzz_itch PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
    target_link_options(fuzz_itch PRIVATE -fsanitize=fuzzer,address,undefined)
endif()
