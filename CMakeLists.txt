cmake_minimum_required(VERSION 3.16)
project(kvdb VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Compiler flags
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -Wpedantic")
set(CMAKE_CXX_FLAGS_DEBUG "-g -O0 -DDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Include directories
include_directories(${CMAKE_SOURCE_DIR}/include)

# Collect source files
file(GLOB_RECURSE KVDB_SOURCES
    "src/protocol/*.cpp"
    "src/threading/*.cpp"
    "src/core/*.cpp"
    "src/server/*.cpp"
)

# Main library (shared between targets)
add_library(kvdb_lib STATIC ${KVDB_SOURCES})
target_link_libraries(kvdb_lib PRIVATE pthread)

# Main executable
add_executable(kvdb src/main.cpp)
target_link_libraries(kvdb PRIVATE kvdb_lib pthread)

# Tests executable
file(GLOB TEST_SOURCES "tests/*.cpp")
if(TEST_SOURCES)
    add_executable(kvdb_tests ${TEST_SOURCES})
    target_include_directories(kvdb_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
    target_link_libraries(kvdb_tests PRIVATE kvdb_lib pthread)
endif()

# Benchmarks executable
file(GLOB BENCH_SOURCES "benchmarks/*.cpp")
if(BENCH_SOURCES)
    add_executable(kvdb_bench ${BENCH_SOURCES})
    target_link_libraries(kvdb_bench PRIVATE kvdb_lib pthread)
endif()

message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "CXX flags: ${CMAKE_CXX_FLAGS}")
