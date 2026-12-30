cmake_minimum_required(VERSION 4.0)

# A standalone build cannot inherit the root presets. Every value is a cache default, so -D replaces it.
set(UARCH_TOOLCHAIN_NAME "clang-glibc" CACHE STRING "Toolchain SDK. libFuzzer needs a Clang toolchain")
set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/toolchain/${UARCH_TOOLCHAIN_NAME}.cmake" CACHE FILEPATH "")
set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "")

project(uarch_fuzz DESCRIPTION "Fuzz targets for uarch" LANGUAGES CXX)
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "libFuzzer needs Clang")
endif()

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

foreach(option IN ITEMS UARCH_BUILD_TESTS UARCH_BUILD_EXAMPLES UARCH_BUILD_BENCHES UARCH_BUILD_TOOLS UARCH_INSTALL_PACKAGE)
  set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
# The parent applies AddressSanitizer and UndefinedBehaviorSanitizer to its library and to every target below.
set(UARCH_ENABLE_SANITIZERS ON CACHE BOOL "" FORCE)
# The parent downloads toolchains when it is the top-level project. This value is inherited from project() above.
set(PROJECT_IS_TOP_LEVEL OFF)
add_subdirectory(../.. uarch_core EXCLUDE_FROM_ALL)
# The parsers live in this library. Without coverage counters the fuzzer cannot see their branches.
target_compile_options(uarch_detect PRIVATE -fsanitize=fuzzer-no-link)

foreach(name IN ITEMS host_parsers cpuid_policy fast_divisor bit_algebra container_text)
  add_executable(fuzz_${name} fuzz_${name}.cc)
  uarch_configure_internal(fuzz_${name})
  target_include_directories(fuzz_${name} PRIVATE ../bins)
  target_compile_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
  target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
endforeach()

# These binaries execute the vector paths that depend on the macros of the translation unit.
foreach(level IN ITEMS v3 v4)
  add_executable(vector_oracle_${level} vector_oracle.cc)
  uarch_configure_internal(vector_oracle_${level})
  target_include_directories(vector_oracle_${level} PRIVATE ../bins)
  target_compile_options(vector_oracle_${level} PRIVATE -march=x86-64-${level})
endforeach()
