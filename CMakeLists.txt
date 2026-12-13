# ddr5ramtest - DDR5 memory tester.
cmake_minimum_required(VERSION 3.20)
project(ddr5ramtest CXX)

set(DDR5_OUTPUT_DIR "${CMAKE_SOURCE_DIR}/build" CACHE PATH "Where the executables are placed")
# Sanitizers for every target (Clang): thread, or address,undefined.
set(DDR5_SANITIZE "" CACHE STRING "Value for -fsanitize= (thread | address,undefined); empty for none")
# Debug check of the barrier protocol (every worker must make the same number of Run::sync() calls
option(DDR5_CHECK_SYNC "Check that all workers make the same number of sync() calls" OFF)
# MSVC only: treat warnings as errors (off by default
option(DDR5_WARNINGS_AS_ERRORS "Build with /WX on MSVC" OFF)
# Version text shown in the run header, `ddr5test_cli --version` and the exe's version resource.
set(DDR5_VERSION "" CACHE STRING "Version string (default: git describe --tags --always --dirty, or 'unknown')")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Supported compilers: MSVC on Windows, Clang on Linux (and other non-Windows systems). Nothing else is built or tested.
if(WIN32)
  if(NOT MSVC)
    message(FATAL_ERROR "On Windows ddr5ramtest is built with MSVC (cl.exe); found ${CMAKE_CXX_COMPILER_ID}. Run build.bat from an x64 Native Tools Command Prompt.")
  endif()
elseif(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "On Linux ddr5ramtest is built with Clang; found ${CMAKE_CXX_COMPILER_ID}. Configure with -DCMAKE_CXX_COMPILER=clang++.")
endif()

# Version: generated header in the build directory (see src/engine/build_version.h.in).
set(DDR5_BUILD_NUMBER 0)
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
  if(NOT DDR5_VERSION)
    execute_process(COMMAND "${GIT_EXECUTABLE}" describe --tags --always --dirty
                    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE ddr5_git_describe
                    RESULT_VARIABLE ddr5_git_rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(ddr5_git_rc EQUAL 0 AND ddr5_git_describe)
      set(DDR5_VERSION "${ddr5_git_describe}")
    endif()
  endif()
  execute_process(COMMAND "${GIT_EXECUTABLE}" rev-list --count HEAD
                  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE ddr5_git_count
                  RESULT_VARIABLE ddr5_git_rc2 OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(ddr5_git_rc2 EQUAL 0 AND ddr5_git_count MATCHES "^[0-9]+$" AND ddr5_git_count LESS 65536)
    set(DDR5_BUILD_NUMBER "${ddr5_git_count}")
  endif()
endif()
if(NOT DDR5_VERSION)
  set(DDR5_VERSION "unknown")
endif()
set(DDR5_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
configure_file(src/engine/build_version.h.in "${DDR5_GENERATED_DIR}/build_version.h" @ONLY)
message(STATUS "ddr5ramtest version: ${DDR5_VERSION} (build ${DDR5_BUILD_NUMBER})")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Warning set for Clang. Conversions and shadowing are on so that a value-changing conversion cannot hide
# among harmless ones; the tree is kept free of these warnings.
set(DDR5_WARN_FLAGS -Wall -Wextra -Wconversion -Wsign-conversion -Wshadow)

# One place for the compiler flags every target shares (engine, front-ends, tests).
add_library(ddr5_flags INTERFACE)
if(DDR5_CHECK_SYNC)
  target_compile_definitions(ddr5_flags INTERFACE DDR5_CHECK_SYNC=1)
endif()
if(MSVC)
  # C4324 (structure padded because of alignas) is the intent of the cache-line aligned counters.
  # C4244/C4267 (narrowing and size_t conversions) and C4365 (signed/unsigned) are the MSVC counterparts of
  # -Wconversion -Wsign-conversion; C4456/C4457/C4458 (shadowing) match -Wshadow. All are on at /W4 except C4365,
  # which /w44365 adds. /external:anglebrackets /external:W0 keeps it quiet inside <...> (system) headers.
  target_compile_options(ddr5_flags INTERFACE /O2 /arch:AVX2 /EHsc /utf-8 /W4 /w44365 /wd4324
                                              /external:anglebrackets /external:W0)
  target_compile_definitions(ddr5_flags INTERFACE _CRT_SECURE_NO_WARNINGS)
  if(DDR5_WARNINGS_AS_ERRORS)
    target_compile_options(ddr5_flags INTERFACE /WX)
  endif()
  target_compile_definitions(ddr5_flags INTERFACE NDEBUG)
else()
  if(DDR5_SANITIZE)
    # -O1 -g keeps the reports readable and the run fast enough; undefined behaviour must fail the run
    target_compile_options(ddr5_flags INTERFACE -O1 -g -fno-omit-frame-pointer -fsanitize=${DDR5_SANITIZE} -mavx2 ${DDR5_WARN_FLAGS})
    target_link_options(ddr5_flags INTERFACE -fsanitize=${DDR5_SANITIZE})
    if(DDR5_SANITIZE MATCHES "undefined")
      target_compile_options(ddr5_flags INTERFACE -fno-sanitize-recover=undefined)
      target_link_options(ddr5_flags INTERFACE -fno-sanitize-recover=undefined)
    endif()
  else()
    target_compile_options(ddr5_flags INTERFACE -O2 -mavx2 ${DDR5_WARN_FLAGS})
  endif()
  set(THREADS_PREFER_PTHREAD_FLAG ON)
  find_package(Threads REQUIRED)
  target_link_libraries(ddr5_flags INTERFACE Threads::Threads)
endif()

set(ENGINE_SOURCES
  src/algos/algo.cpp
  src/algos/algo_chase.cpp
  src/algos/algo_coherency.cpp
  src/algos/algo_copy.cpp
  src/algos/algo_evolve.cpp
  src/algos/algo_fill.cpp
  src/algos/algo_hammer.cpp
  src/algos/algo_march.cpp
  src/algos/algo_pagemix.cpp
  src/algos/algo_probe.cpp
  src/algos/algo_rwstorm.cpp
  src/engine/flush.cpp
  src/engine/fpu.cpp
  src/engine/gen.cpp
  src/engine/log.cpp
  src/engine/order.cpp
  src/engine/params.cpp
  src/engine/run.cpp
  src/engine/seed.cpp
  src/engine/suite.cpp
  src/engine/suite_summary.cpp
  src/engine/suite_data.cpp)
if(WIN32)
  list(APPEND ENGINE_SOURCES src/engine/platform_win.cpp)
else()
  list(APPEND ENGINE_SOURCES src/engine/platform_posix.cpp)
endif()

# The run-time AVX2 check (src/engine/cpu_check.cpp) must run on a CPU that has no AVX2
foreach(lib ddr5_cpucheck ddr5_cpucheck_inject)
  add_library(${lib} STATIC src/engine/cpu_check.cpp)
  target_include_directories(${lib} PUBLIC src)
  if(MSVC)
    target_compile_options(${lib} PRIVATE /O2 /EHsc /utf-8 /W4 /wd4324)
    target_compile_definitions(${lib} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(DDR5_WARNINGS_AS_ERRORS)
      target_compile_options(${lib} PRIVATE /WX)
    endif()
    target_compile_definitions(${lib} PRIVATE NDEBUG)
  else()
    target_compile_options(${lib} PRIVATE -O2 ${DDR5_WARN_FLAGS})
    if(DDR5_SANITIZE)
      target_compile_options(${lib} PRIVATE -O1 -g -fno-omit-frame-pointer -fsanitize=${DDR5_SANITIZE})
    endif()
  endif()
endforeach()
# DDR5TEST_INJECT changes the body of inline functions in headers (src/engine/lineio.h, src/engine/audit.h, src/engine/inject.h). Every
# translation unit that includes such a header and ends up in one program must see the same value, or the same inline
# function has two definitions (an ODR violation). So the define is PUBLIC on the inject libraries: any target that
# links one of them (ddr5test_cli_inject, ...) compiles its own sources with it as well. The rule, checked below:
#   a program links either the normal engine or the inject engine, never both.
target_compile_definitions(ddr5_cpucheck_inject PUBLIC DDR5TEST_INJECT)

add_library(ddr5engine STATIC ${ENGINE_SOURCES})
target_include_directories(ddr5engine PUBLIC src "${DDR5_GENERATED_DIR}")
target_link_libraries(ddr5engine PUBLIC ddr5_flags ddr5_cpucheck)

add_library(ddr5engine_inject STATIC ${ENGINE_SOURCES} src/engine/inject.cpp)
target_include_directories(ddr5engine_inject PUBLIC src "${DDR5_GENERATED_DIR}")
target_link_libraries(ddr5engine_inject PUBLIC ddr5_flags ddr5_cpucheck_inject)
if(WIN32)
  # platform_win.cpp: the lock-pages privilege (OpenProcessToken and friends)
  target_link_libraries(ddr5engine PUBLIC advapi32)
  target_link_libraries(ddr5engine_inject PUBLIC advapi32)
endif()
target_compile_definitions(ddr5engine_inject PUBLIC DDR5TEST_INJECT) # PUBLIC on purpose, see the rule above

add_executable(ddr5test_cli src/cli/main_cli.cpp)
target_link_libraries(ddr5test_cli PRIVATE ddr5engine)

add_executable(ddr5test_cli_inject src/cli/main_cli.cpp)
target_link_libraries(ddr5test_cli_inject PRIVATE ddr5engine_inject)

# One tests/<module>_tests.cpp per source module; tests/main.cpp calls their run_*_tests().
set(UNIT_TEST_SOURCES
  tests/main.cpp
  tests/algo_opts_tests.cpp
  tests/algo_tests.cpp
  tests/coverage_tests.cpp
  tests/cpu_check_tests.cpp
  tests/cpu_set_tests.cpp
  tests/flush_tests.cpp
  tests/fpu_tests.cpp
  tests/gen_tests.cpp
  tests/gui_dpi_tests.cpp
  tests/gui_layout_tests.cpp
  tests/gui_log_tests.cpp
  tests/gui_model_tests.cpp
  tests/gui_run_tests.cpp
  tests/gui_text_tests.cpp
  tests/line_diff_tests.cpp
  tests/order_tests.cpp
  tests/platform_tests.cpp
  tests/run_loops_tests.cpp
  tests/run_parallel_tests.cpp
  tests/run_status_tests.cpp
  tests/run_tests.cpp
  tests/seed_tests.cpp
  tests/sizing_tests.cpp
  tests/start_guard_tests.cpp
  tests/stop_gate_tests.cpp
  tests/suite_tests.cpp)
add_executable(unit_tests ${UNIT_TEST_SOURCES})
target_link_libraries(unit_tests PRIVATE ddr5engine)
# doctest is vendored (third_party/doctest, unmodified); SYSTEM keeps its warnings out of the 0-warning rule.
target_include_directories(unit_tests SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party")

set(EXES ddr5test_cli ddr5test_cli_inject unit_tests)

# Hardware measurement for docs/fix-list.md #6 (not part of the default build): cmake --build <dir> --target flush_order_bench
add_executable(flush_order_bench EXCLUDE_FROM_ALL tools/flush_order_bench.cpp)
target_link_libraries(flush_order_bench PRIVATE ddr5engine)

# The GUI's run control, log writer and rules (src/gui/gui_run.cpp, src/gui/gui_model.h): no Win32 calls, so it is built on every
# platform (Clang on Linux, MSVC on Windows) and the Linux CI job compiles it even though the window is Windows only.
add_library(ddr5gui_logic STATIC src/gui/gui_run.cpp src/gui/gui_log.cpp)
target_include_directories(ddr5gui_logic PUBLIC src)
target_link_libraries(ddr5gui_logic PUBLIC ddr5engine)
target_link_libraries(unit_tests PRIVATE ddr5gui_logic) # tests/gui_run_tests.cpp

if(WIN32)
  enable_language(RC)
  # Entry point, window, DPI helpers and text conversion: the only files that include <windows.h> (via src/gui/gui_win.h).
  add_executable(ddr5ramtest WIN32 src/gui/gui_main.cpp src/gui/gui_window.cpp src/gui/gui_text.cpp src/gui/gui_dpi.cpp src/gui/app.rc)
  target_link_libraries(ddr5ramtest PRIVATE ddr5gui_logic ddr5engine)
  target_include_directories(ddr5ramtest PRIVATE "${DDR5_GENERATED_DIR}") # app.rc includes build_version.h
  target_link_options(ddr5ramtest PRIVATE /SUBSYSTEM:WINDOWS /MANIFEST:NO)   # the manifest is embedded by app.rc
  target_link_libraries(ddr5ramtest PRIVATE comctl32 user32 gdi32 advapi32 shell32) # shell32: ShellExecuteExW (Open log)
  list(APPEND EXES ddr5ramtest)
  target_sources(unit_tests PRIVATE src/gui/gui_text.cpp) # tests/gui_text_tests.cpp
endif()

# The inject rule (see ddr5_cpucheck_inject above): fail the configure step if a program links both engines.
foreach(t IN LISTS EXES flush_order_bench)
  get_target_property(t_libs ${t} LINK_LIBRARIES)
  if("ddr5engine" IN_LIST t_libs AND "ddr5engine_inject" IN_LIST t_libs)
    message(FATAL_ERROR "${t} links both ddr5engine and ddr5engine_inject: DDR5TEST_INJECT would differ between "
                        "its translation units (ODR violation). Link only one of them.")
  endif()
endforeach()

# Tests: `ctest --output-on-failure` (from the build directory); every unit test case is one ctest test.
enable_testing()
include("${CMAKE_SOURCE_DIR}/third_party/doctest/doctest.cmake")
doctest_discover_tests(unit_tests)
if(NOT WIN32)
  # tools/selftest.sh, one ctest test per section (the build step runs in each; ctest runs them one after another).
  foreach(sec IN ITEMS 1 2 2b 2c 2d 2e 2f 2g 3 3b 4 4b)
    add_test(NAME selftest.${sec}
             COMMAND ${CMAKE_COMMAND} -E env ONLY=${sec} OUT=${CMAKE_BINARY_DIR}/selftest
                     bash "${CMAKE_SOURCE_DIR}/tools/selftest.sh")
    set_tests_properties(selftest.${sec} PROPERTIES TIMEOUT 1800 LABELS "slow")
  endforeach()
endif()

foreach(t IN LISTS EXES)
  set_target_properties(${t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${DDR5_OUTPUT_DIR}")
  foreach(cfg IN ITEMS DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(${t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${cfg} "${DDR5_OUTPUT_DIR}")
  endforeach()
endforeach()
