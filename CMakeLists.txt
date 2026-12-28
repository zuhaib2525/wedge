cmake_minimum_required(VERSION 3.24)
project(wedge VERSION 0.1.0 LANGUAGES CXX)

option(WEDGE_BUILD_TESTS "Build the unit and property tests" ${PROJECT_IS_TOP_LEVEL})
option(WEDGE_BUILD_BENCH "Build the kernel microbenchmark" OFF)
option(WEDGE_BUILD_FUZZERS "Build the libFuzzer targets (Clang only)" OFF)
option(WEDGE_WERROR "Treat warnings as errors" OFF)
set(WEDGE_SANITIZE "" CACHE STRING "Sanitizers to enable, such as 'address,undefined' or 'thread'")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(WEDGE_SANITIZE)
  add_compile_options(-fsanitize=${WEDGE_SANITIZE} -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${WEDGE_SANITIZE})
endif()

find_package(Threads REQUIRED)

add_library(wedge
  src/wedge/atoms.cc
  src/wedge/bound.cc
  src/wedge/database.cc
  src/wedge/engine.cc
  src/wedge/hash_join.cc
  src/wedge/intersect.cc
  src/wedge/multiway_join.cc
  src/wedge/planner.cc
  src/wedge/query.cc
  src/wedge/trie.cc)
target_include_directories(wedge PUBLIC src)
target_link_libraries(wedge PUBLIC Threads::Threads)
target_compile_options(wedge PRIVATE -Wall -Wextra -Wpedantic -Wshadow
  $<$<BOOL:${WEDGE_WERROR}>:-Werror>)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  # SSE4.1 has been in every x86-64 processor since 2008. AArch64 always has NEON.
  target_compile_options(wedge PUBLIC -msse4.1 -mpopcnt)
endif()

add_executable(wedge_cli tools/wedge.cc)
set_target_properties(wedge_cli PROPERTIES OUTPUT_NAME wedge)
target_link_libraries(wedge_cli PRIVATE wedge)

if(WEDGE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
if(WEDGE_BUILD_BENCH)
  add_executable(wedge_kernels bench/kernels.cc)
  target_link_libraries(wedge_kernels PRIVATE wedge)
endif()
if(WEDGE_BUILD_FUZZERS)
  add_subdirectory(fuzz)
endif()
