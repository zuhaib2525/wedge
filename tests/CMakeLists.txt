include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
  FIND_PACKAGE_ARGS NAMES GTest)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)
include(GoogleTest)

add_executable(wedge_tests
  bound_test.cc
  database_test.cc
  engine_test.cc
  intersect_test.cc
  property_test.cc
  query_test.cc
  task_pool_test.cc
  trie_test.cc)
target_link_libraries(wedge_tests PRIVATE wedge GTest::gtest_main)
gtest_discover_tests(wedge_tests DISCOVERY_MODE PRE_TEST)

add_test(NAME cli COMMAND ${CMAKE_COMMAND}
  -DWEDGE=$<TARGET_FILE:wedge_cli> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli
  -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_test.cmake)
