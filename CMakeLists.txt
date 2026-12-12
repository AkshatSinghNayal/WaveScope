cmake_minimum_required(VERSION 3.16)
project(wavescope VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(WAVESCOPE_BUILD_GUI "Build the Qt 6 waveform viewer" OFF)
option(WAVESCOPE_SANITIZE "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(WAVESCOPE_BUILD_TESTS "Build unit tests" ON)
option(WAVESCOPE_BUILD_BENCH "Build benchmarks" OFF)

find_package(Threads REQUIRED)

# Compiler warning and sanitizer flags for our targets
add_library(wavescope_warnings INTERFACE)
target_compile_options(wavescope_warnings INTERFACE
  -Wall
  -Wextra
  -Wpedantic
  -Wshadow
  -Wconversion
)

if(WAVESCOPE_SANITIZE)
  target_compile_options(wavescope_warnings INTERFACE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
  )
  target_link_options(wavescope_warnings INTERFACE
    -fsanitize=address,undefined
  )
endif()

# Core library sources will be added as modules are implemented
set(WAVESCOPE_CORE_SOURCES
  src/mmap_file.cpp
  src/string_pool.cpp
  src/signal_store.cpp
  src/vcd_parser.cpp
  src/query_engine.cpp
  src/thread_pool.cpp
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/mmap_file.cpp")
  add_library(wavescope STATIC ${WAVESCOPE_CORE_SOURCES})
  target_include_directories(wavescope
    PUBLIC
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
      $<INSTALL_INTERFACE:include>
  )
  target_link_libraries(wavescope
    PUBLIC Threads::Threads
    PRIVATE wavescope_warnings
  )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/wavescope_cli.cpp")
  add_executable(wavescope-cli tools/wavescope_cli.cpp)
  target_link_libraries(wavescope-cli PRIVATE wavescope wavescope_warnings)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/vcdgen.cpp")
  add_executable(vcdgen tools/vcdgen.cpp)
  target_link_libraries(vcdgen PRIVATE wavescope_warnings)
endif()

if(WAVESCOPE_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
  enable_testing()
  add_subdirectory(tests)
endif()

if(WAVESCOPE_BUILD_BENCH AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench/CMakeLists.txt")
  add_subdirectory(bench)
endif()

if(WAVESCOPE_BUILD_GUI AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/gui/CMakeLists.txt")
  add_subdirectory(gui)
endif()
