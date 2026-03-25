cmake_minimum_required(VERSION 3.20)
project(itch_replay VERSION 1.0.0 LANGUAGES CXX)

# ---------------------------------------------------------------------------
# C++20, aggressive optimization
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to Release if not specified
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler flags
set(CMAKE_CXX_FLAGS_RELEASE  "-O3 -march=native -DNDEBUG")
set(CMAKE_CXX_FLAGS_DEBUG    "-O0 -g3 -DDEBUG")
set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O2 -g -march=native")

# Common warning flags
add_compile_options(
    -Wall -Wextra -Wshadow -Wnon-virtual-dtor
    -Wcast-align -Wunused -Woverloaded-virtual
    -Wpedantic -Wno-unused-parameter
)

# ---------------------------------------------------------------------------
# Sanitizer build type
# ---------------------------------------------------------------------------
set(CMAKE_CXX_FLAGS_SANITIZE
    "-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
    CACHE STRING "Sanitizer build flags")
set(CMAKE_EXE_LINKER_FLAGS_SANITIZE
    "-fsanitize=address,undefined"
    CACHE STRING "Sanitizer linker flags")

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------

# zlib for gzip decompression
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    message(STATUS "zlib found: ${ZLIB_LIBRARIES}")
    add_compile_definitions(ITCH_HAS_ZLIB=1)
else()
    message(STATUS "zlib not found — will use popen(gunzip) fallback")
endif()

# Google Test (fetched automatically if not installed)
include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
)
FetchContent_MakeAvailable(googletest)

# ---------------------------------------------------------------------------
# Core library: itch_core
# ---------------------------------------------------------------------------
add_library(itch_core STATIC
    # ITCH protocol layer
    src/itch/parser.cpp
    src/itch/moldudp64.cpp

    # Replay engine
    src/replay/file_reader.cpp
    src/replay/replay_engine.cpp
    src/replay/message_store.cpp

    # Order book
    src/book/book_builder.cpp
    src/book/book_snapshot.cpp
    src/book/multi_book.cpp

    # Analytics
    src/analytics/spread_tracker.cpp
    src/analytics/depth_tracker.cpp
    src/analytics/trade_stats.cpp
    src/analytics/order_flow.cpp
    src/analytics/microstructure.cpp

    # Utilities
    src/util/symbol_directory.cpp
)

target_include_directories(itch_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(ZLIB_FOUND)
    target_link_libraries(itch_core PUBLIC ${ZLIB_LIBRARIES})
    target_include_directories(itch_core PUBLIC ${ZLIB_INCLUDE_DIRS})
endif()

# ---------------------------------------------------------------------------
# Tools
# ---------------------------------------------------------------------------

# replay: main CLI tool
add_executable(replay tools/replay.cpp)
target_link_libraries(replay PRIVATE itch_core)

# decode: pretty-print raw ITCH messages
add_executable(decode tools/decode.cpp)
target_link_libraries(decode PRIVATE itch_core)

# book_snapshot: print book state at a timestamp
add_executable(book_snapshot tools/book_snapshot.cpp)
target_link_libraries(book_snapshot PRIVATE itch_core)

# stats: microstructure statistics for a symbol
add_executable(stats tools/stats.cpp)
target_link_libraries(stats PRIVATE itch_core)

# ---------------------------------------------------------------------------
# Test fixture generator (not installed, only for development)
# ---------------------------------------------------------------------------
add_executable(gen_synthetic test/fixtures/gen_synthetic.cpp)
target_include_directories(gen_synthetic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Generate synthetic.itch at configure time if not present
set(SYNTHETIC_ITCH "${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures/synthetic.itch")
if(NOT EXISTS "${SYNTHETIC_ITCH}")
    message(STATUS "Generating test/fixtures/synthetic.itch...")
    # Note: This would ideally be a custom command, but since gen_synthetic
    # must be compiled first, we require 'make gen_synthetic && ./gen_synthetic >...'
    # The file is committed to the repository for CI convenience.
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
enable_testing()

# test_parser
add_executable(test_parser test/test_parser.cpp)
target_link_libraries(test_parser PRIVATE itch_core GTest::gtest_main)
add_test(NAME test_parser COMMAND test_parser)

# test_book_builder
add_executable(test_book_builder test/test_book_builder.cpp)
target_link_libraries(test_book_builder PRIVATE itch_core GTest::gtest_main)
add_test(NAME test_book_builder COMMAND test_book_builder)

# test_moldudp64
add_executable(test_moldudp64 test/test_moldudp64.cpp)
target_link_libraries(test_moldudp64 PRIVATE itch_core GTest::gtest_main)
add_test(NAME test_moldudp64 COMMAND test_moldudp64)

# ---------------------------------------------------------------------------
# Install targets
# ---------------------------------------------------------------------------
install(TARGETS replay decode book_snapshot stats
        RUNTIME DESTINATION bin)

# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------
message(STATUS "")
message(STATUS "=== ITCH 5.0 Parser & Replay Build Configuration ===")
message(STATUS "  Build type:  ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ std:     C++${CMAKE_CXX_STANDARD}")
message(STATUS "  zlib:        ${ZLIB_FOUND}")
message(STATUS "  Install:     ${CMAKE_INSTALL_PREFIX}")
message(STATUS "")
message(STATUS "  Targets: itch_core, replay, decode, book_snapshot, stats")
message(STATUS "  Tests:   test_parser, test_book_builder, test_moldudp64")
message(STATUS "")
message(STATUS "  Build commands:")
message(STATUS "    cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j")
message(STATUS "    cmake --build build --target test  (or: cd build && ctest)")
message(STATUS "")
message(STATUS "  Sanitizer build:")
message(STATUS "    cmake -B build-san -DCMAKE_BUILD_TYPE=Sanitize && cmake --build build-san")
message(STATUS "")
