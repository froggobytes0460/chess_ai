cmake_minimum_required(VERSION 3.28)
project(ChessAI LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

# Command-line parsing for main and tools. SYSTEM: its header must not trip
# -Werror or clang-tidy.
include(FetchContent)
FetchContent_Declare(
  argparse
  SYSTEM
  GIT_REPOSITORY https://github.com/p-ranav/argparse.git
  GIT_TAG v3.2)
FetchContent_MakeAvailable(argparse)

option(generate_tests "Builds the project tests" OFF)
option(build_tools "Builds extra tools (offline scripts)" OFF)
option(build_trainer "Builds the LibTorch NNUE trainer (needs LibTorch)" OFF)

add_library(compiler_flags INTERFACE)
target_compile_options(compiler_flags INTERFACE -Wall -Wextra -Werror)

if(APPLE)
  execute_process(
    COMMAND xcrun --show-sdk-path
    OUTPUT_VARIABLE MACOS_SDK_PATH
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  target_compile_options(compiler_flags INTERFACE -isysroot "${MACOS_SDK_PATH}")
endif()

# Engine: one library per module (PLAN.md "Module layout"), each linked only to
# the modules it includes. Programs link the smallest module set they need
# (trainer links chess_nnue only, never search/uci).
add_library(chess_core INTERFACE)
target_include_directories(chess_core
                           INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(chess_core INTERFACE compiler_flags)

# Builds static library chess_<module> from src/<module>/, publicly linked to
# the given module libraries.
function(add_engine_module module)
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS "src/${module}/*.cpp"
       "src/${module}/*.hpp" "src/${module}/*.h")
  add_library(chess_${module} STATIC ${sources})
  target_link_libraries(chess_${module} PUBLIC ${ARGN})
endfunction()

add_engine_module(board chess_core)
add_engine_module(movegen chess_board)
add_engine_module(perft chess_movegen)
add_engine_module(nnue chess_board)
add_engine_module(eval chess_board chess_nnue)
add_engine_module(search chess_eval chess_movegen)
add_engine_module(uci chess_search)
target_compile_definitions(
  chess_eval PRIVATE NET_PATH="${PROJECT_SOURCE_DIR}/nets/run3c_e18.nnue")
target_link_libraries(chess_uci PRIVATE Threads::Threads)

# Whole engine, for main, tests and tools that use most of it.
add_library(chess_engine INTERFACE)
target_link_libraries(chess_engine INTERFACE chess_perft chess_nnue chess_uci)

add_executable(main src/main.cpp)
target_link_libraries(main PRIVATE chess_engine compiler_flags
                                   argparse::argparse)

if(build_tools)
  message(STATUS "Building tool")
  add_subdirectory(tools/)
endif()

if(build_trainer)
  message(STATUS "Building trainer")
  add_subdirectory(tools/train/)
endif()

if(generate_tests)
  message(STATUS "Test suite enabled, adding tests/ directory...")
  enable_testing()
  add_subdirectory(tests/)
endif()
