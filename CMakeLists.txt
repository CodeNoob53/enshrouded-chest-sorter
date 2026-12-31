cmake_minimum_required(VERSION 3.21)

# Exact tags include the preview suffix. Windows numeric fields use the core.
execute_process(COMMAND git describe --first-parent --tags --long --dirty --match "v[0-9]*"
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  OUTPUT_VARIABLE GIT_DESCRIBE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(DEFINED DEV_BUILD)
  if(NOT DEV_BUILD MATCHES "^([0-9]+[.][0-9]+[.][0-9]+)-dev[.][0-9]+[+][0-9a-f]+$")
    message(FATAL_ERROR "Invalid DEV_BUILD")
  endif()
  set(MOD_VERSION "${CMAKE_MATCH_1}")
  set(MOD_FULL_VERSION "${DEV_BUILD}")
elseif(GIT_DESCRIBE MATCHES "^v([0-9]+[.][0-9]+)[.]([0-9]+)(-(alpha|beta|rc)[.][0-9]+)?-([0-9]+)-g([0-9a-f]+(-dirty)?)$")
  set(MOD_VERSION "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
  set(MOD_FULL_VERSION "${MOD_VERSION}${CMAKE_MATCH_3}")
  if(NOT CMAKE_MATCH_5 EQUAL 0 OR CMAKE_MATCH_7)
    if(NOT CMAKE_MATCH_3)
      math(EXPR NEXT_PATCH "${CMAKE_MATCH_2} + 1")
      set(MOD_VERSION "${CMAKE_MATCH_1}.${NEXT_PATCH}")
    endif()
    set(MOD_FULL_VERSION "${MOD_VERSION}-dev.${CMAKE_MATCH_5}+${CMAKE_MATCH_6}")
  endif()
else()
  set(MOD_VERSION "0.0.0")
  set(MOD_FULL_VERSION "0.0.0-dev")
endif()
# Both development and public packages use the Release compiler configuration.
set(MOD_DEV_BUILD 0)
if(MOD_FULL_VERSION MATCHES "-dev([.]|$)")
  set(MOD_DEV_BUILD 1)
endif()
message(STATUS "Version ${MOD_FULL_VERSION}")
project(EnshroudedChestSorter VERSION ${MOD_VERSION} LANGUAGES CXX RC)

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

# Configure again after every commit.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS .git/logs/HEAD)
configure_file(src/version.h.in generated/version.h @ONLY)

add_library(sorter STATIC
  src/rules.cpp src/sorter.cpp src/hook.cpp src/scan.cpp src/chest_names.cpp src/plan.cpp src/layout_store.cpp src/base_chests.cpp
  src/game_text.cpp src/balance.cpp src/transfer.cpp src/report.cpp src/base_plan.cpp src/rename.cpp)
target_include_directories(sorter PUBLIC src ${CMAKE_BINARY_DIR}/generated)

add_library(plugin MODULE src/plugin.cpp src/version.rc)
target_link_libraries(plugin PRIVATE sorter)
set_target_properties(plugin PROPERTIES OUTPUT_NAME chest-sorter SUFFIX .asi)

enable_testing()
add_executable(sorter_tests tests/tests.cpp)
target_link_libraries(sorter_tests PRIVATE sorter)
add_executable(sorter_bench tests/bench/bench.cpp)
target_include_directories(sorter_bench PRIVATE tests)
target_link_libraries(sorter_bench PRIVATE sorter)
add_test(NAME sorter_tests COMMAND sorter_tests ${CMAKE_SOURCE_DIR}/config/chest-sorter.ini)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME release_tests COMMAND ${Python3_EXECUTABLE} -m unittest discover ${CMAKE_SOURCE_DIR}/tests)
endif()
