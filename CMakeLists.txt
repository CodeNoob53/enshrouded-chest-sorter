cmake_minimum_required(VERSION 3.21)
project(EnshroudedChestSorter VERSION 0.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static CRT: players do not need the VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/W4 /WX /utf-8 /permissive-)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Enshrouded is 64-bit only, configure with -A x64")
endif()

execute_process(COMMAND git rev-parse --short HEAD
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  OUTPUT_VARIABLE GIT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT GIT_COMMIT)
  set(GIT_COMMIT "unknown")
endif()
configure_file(src/version.h.in generated/version.h @ONLY)

add_library(sorter STATIC
  src/rules.cpp
  src/sorter.cpp
  src/hook.cpp
  src/scan.cpp
  src/base_chests.cpp
  src/chest_names.cpp
  src/game_text.cpp
  src/balance.cpp
  src/plan.cpp)
target_include_directories(sorter PUBLIC src ${CMAKE_BINARY_DIR}/generated)

add_library(dinput8 SHARED src/dllmain.cpp src/proxy.cpp src/dinput8.def src/version.rc)
target_link_libraries(dinput8 PRIVATE sorter)

enable_testing()
add_executable(sorter_tests tests/tests.cpp)
target_link_libraries(sorter_tests PRIVATE sorter)
add_test(NAME sorter_tests COMMAND sorter_tests ${CMAKE_SOURCE_DIR}/config/chest-sorter.ini)
