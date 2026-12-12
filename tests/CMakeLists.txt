include(FetchContent)

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.14.0
)
# Don't override parent compiler/linker flags on Windows (good practice anyway)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
# Keep GTest from installing alongside our project
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

set(TEST_SOURCES
  test_parser.cpp
  test_queries.cpp
  test_oracle.cpp
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_parallel.cpp")
  list(APPEND TEST_SOURCES test_parallel.cpp)
endif()

add_executable(wavescope_tests ${TEST_SOURCES})
target_link_libraries(wavescope_tests
  PRIVATE
    wavescope
    GTest::gtest_main
    wavescope_warnings
)
target_compile_definitions(wavescope_tests
  PRIVATE WAVESCOPE_EXAMPLES_DIR="${CMAKE_SOURCE_DIR}/examples"
)

gtest_discover_tests(wavescope_tests)
