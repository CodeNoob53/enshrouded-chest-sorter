cmake_minimum_required(VERSION 3.21)
project(EnshroudedChestSorter VERSION 0.2.0 LANGUAGES CXX RC)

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

# A build of the tag vX.Y.Z is "X.Y.Z". Any other build is "X.Y.Z-dev.N+commit",
# where N counts commits since the last tag, so every commit has its own version.
execute_process(COMMAND git describe --tags --long --dirty --match "v[0-9]*"
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  OUTPUT_VARIABLE GIT_DESCRIBE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(GIT_DESCRIBE STREQUAL "")
  set(MOD_FULL_VERSION "${PROJECT_VERSION}-dev")
elseif(GIT_DESCRIBE MATCHES "^v${PROJECT_VERSION}-0-g[0-9a-f]+$")
  set(MOD_FULL_VERSION "${PROJECT_VERSION}")
elseif(GIT_DESCRIBE MATCHES "-([0-9]+)-g([0-9a-f]+(-dirty)?)$")
  set(MOD_FULL_VERSION "${PROJECT_VERSION}-dev.${CMAKE_MATCH_1}+${CMAKE_MATCH_2}")
endif()
message(STATUS "Version ${MOD_FULL_VERSION}")
# Configure again after every commit.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS .git/logs/HEAD)
configure_file(src/version.h.in generated/version.h @ONLY)

add_library(sorter STATIC
  src/rules.cpp src/sorter.cpp src/hook.cpp src/scan.cpp src/chest_names.cpp src/plan.cpp src/base_chests.cpp
  src/game_text.cpp src/balance.cpp)
target_include_directories(sorter PUBLIC src ${CMAKE_BINARY_DIR}/generated)

add_library(plugin MODULE src/plugin.cpp src/version.rc)
target_link_libraries(plugin PRIVATE sorter)
set_target_properties(plugin PROPERTIES OUTPUT_NAME chest-sorter SUFFIX .asi)

enable_testing()
add_executable(sorter_tests tests/tests.cpp)
target_link_libraries(sorter_tests PRIVATE sorter)
add_test(NAME sorter_tests COMMAND sorter_tests ${CMAKE_SOURCE_DIR}/config/chest-sorter.ini)
