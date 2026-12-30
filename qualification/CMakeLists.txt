cmake_minimum_required(VERSION 4.0)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "Choose a build directory, for example: cmake -S qualification -B qualification/build/release")
endif()

# A standalone build cannot inherit the root presets. Every value is a cache default, so -D replaces it.
set(UARCH_TOOLCHAIN_NAME "clang-glibc" CACHE STRING "Toolchain SDK: clang-glibc, clang-musl, gcc-glibc, or gcc-musl")
set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/toolchain/${UARCH_TOOLCHAIN_NAME}.cmake" CACHE FILEPATH "")
set(CMAKE_BUILD_TYPE "Release" CACHE STRING "")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "")
set(CMAKE_CXX_SCAN_FOR_MODULES OFF CACHE BOOL "")

project(uarch_qualification DESCRIPTION "Qualification programs for uarch" LANGUAGES CXX)

option(UARCH_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(UARCH_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
if(UARCH_ENABLE_SANITIZERS AND UARCH_ENABLE_TSAN)
  message(FATAL_ERROR "ThreadSanitizer cannot be combined with AddressSanitizer")
endif()

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(UARCH_ENABLE_TSAN)
  # ThreadSanitizer misses accesses in uninstrumented code, so these options also apply to the parent libraries.
  add_compile_options(-fsanitize=thread -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

foreach(option IN ITEMS UARCH_BUILD_TESTS UARCH_BUILD_EXAMPLES UARCH_BUILD_BENCHES UARCH_BUILD_TOOLS UARCH_INSTALL_PACKAGE)
  set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
# The parent downloads toolchains when it is the top-level project. This value is inherited from project() above.
set(PROJECT_IS_TOP_LEVEL OFF)
add_subdirectory(.. uarch_core EXCLUDE_FROM_ALL)

find_package(Threads REQUIRED)

# The parent builds these probes only together with its tools, which need vcpkg packages.
file(GLOB probe_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../src/probes/*.cc")
uarch_add_codegen_probes(uarch_qualification_probes ${probe_sources})
set_target_properties(uarch_qualification_probes PROPERTIES EXCLUDE_FROM_ALL ON)

# This glob only makes a build configure again after a driver appears.
file(GLOB driver_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/bins/*_driver.cc")

function(uarch_add_qualification_driver name)
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/bins/${name}.cc")
  if(NOT EXISTS "${source}")
    message(STATUS "Qualification driver ${name} has no source yet")
    return()
  endif()
  add_executable(${name} "${source}")
  uarch_configure_internal(${name})
  target_include_directories(${name} PRIVATE bins)
  target_link_libraries(${name} PRIVATE Threads::Threads)
endfunction()

uarch_add_qualification_driver(oracle_driver)
uarch_add_qualification_driver(domain_driver)
uarch_add_qualification_driver(c2c_tma_driver)
if(TARGET c2c_tma_driver)
  # Hardware counters must describe optimized code in every build type.
  target_compile_options(c2c_tma_driver PRIVATE -O3 -fno-lto)
  set_target_properties(c2c_tma_driver PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
  target_link_libraries(c2c_tma_driver PRIVATE uarch_qualification_probes)
endif()
