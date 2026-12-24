cmake_minimum_required(VERSION 3.16)
project(hedgestream VERSION 1.0.0 LANGUAGES CXX
        DESCRIPTION "Balanced hypergraph partitioning in the hyperedge-stream model")

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(HEDGESTREAM_IS_TOP_LEVEL ON)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
  endif()
else()
  set(HEDGESTREAM_IS_TOP_LEVEL OFF)
endif()

option(HEDGESTREAM_NATIVE "Optimize for the CPU of the build machine" ${HEDGESTREAM_IS_TOP_LEVEL})
option(HEDGESTREAM_PROFILE "Collect and print work counters" OFF)
option(HEDGESTREAM_BUILD_APP "Build the command line program" ${HEDGESTREAM_IS_TOP_LEVEL})
option(HEDGESTREAM_BUILD_TESTS "Build the tests" ${HEDGESTREAM_IS_TOP_LEVEL})
set(HEDGESTREAM_MAX_SKETCH_SLOTS 5 CACHE STRING "Slots reserved per affinity sketch (1 to 16)")
set(HEDGESTREAM_SANITIZE "" CACHE STRING "Sanitizers to enable, e.g. address,undefined")

# ─── Library: header-only partitioner core plus file formats ──────────────────

add_library(hedgestream_lib STATIC
  src/hmetis_reader.cpp
  src/partition_io.cpp)
add_library(hedgestream::hedgestream ALIAS hedgestream_lib)
set_target_properties(hedgestream_lib PROPERTIES OUTPUT_NAME hedgestream)
target_include_directories(hedgestream_lib PUBLIC include)
target_compile_features(hedgestream_lib PUBLIC cxx_std_17)
target_compile_definitions(hedgestream_lib PUBLIC
  HEDGESTREAM_MAX_SKETCH_SLOTS=${HEDGESTREAM_MAX_SKETCH_SLOTS}
  $<$<BOOL:${HEDGESTREAM_PROFILE}>:HEDGESTREAM_PROFILE>)

# Flags of our own targets; projects that link the library choose their own.
add_library(hedgestream_flags INTERFACE)
target_compile_options(hedgestream_flags INTERFACE
  # Fused multiply-adds round differently: without this flag, partitions would
  # depend on the compiler and the CPU.
  -ffp-contract=off
  -Wall -Wextra -fno-signed-zeros -fno-trapping-math -ffinite-math-only
  $<$<BOOL:${HEDGESTREAM_NATIVE}>:-march=native>)
if(HEDGESTREAM_NATIVE)
  # Intel CPUs up to Cascade Lake do not cache decoded jumps that cross a 32-byte
  # boundary (JCC erratum). Without this flag, the speed of the kernel varies by
  # up to 10% with the accidental placement of its code.
  include(CheckCXXCompilerFlag)
  foreach(flag IN ITEMS -Wa,-mbranches-within-32B-boundaries -mbranches-within-32B-boundaries)
    string(MAKE_C_IDENTIFIER "HEDGESTREAM_HAS${flag}" has_flag)
    check_cxx_compiler_flag(${flag} ${has_flag})
    if(${has_flag})
      target_compile_options(hedgestream_flags INTERFACE ${flag})
      break()
    endif()
  endforeach()
endif()
if(HEDGESTREAM_SANITIZE)
  target_compile_options(hedgestream_flags INTERFACE
    -fsanitize=${HEDGESTREAM_SANITIZE} -fno-sanitize-recover=all)
  target_link_options(hedgestream_flags INTERFACE -fsanitize=${HEDGESTREAM_SANITIZE})
endif()
target_link_libraries(hedgestream_lib PRIVATE hedgestream_flags)

# ─── Command line program ─────────────────────────────────────────────────────

if(HEDGESTREAM_BUILD_APP)
  add_executable(hedgestream
    app/main.cpp
    app/options.cpp
    app/partition_command.cpp)
  target_link_libraries(hedgestream PRIVATE hedgestream_lib hedgestream_flags)

  include(GNUInstallDirs)
  install(TARGETS hedgestream RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(HEDGESTREAM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
