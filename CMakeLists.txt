cmake_minimum_required(VERSION 3.28)

project(obs-projection-mapping VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PM_BUILD_PLUGIN "Build the OBS plugin (requires the libobs SDK and Qt6)" ON)
option(PM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (used in CI)" OFF)
option(PM_PACKAGE_LAYOUT "Install as a self-contained plugin folder (bin/64bit, data) instead of the OBS rundir layout" OFF)

include(CTest)

if(MSVC)
  # Third-party headers (<obs.h>, Qt, Windows SDK) are external and not
  # held to our warning level.
  add_compile_options(/W4 /permissive- /utf-8 /external:anglebrackets /external:W0)
  if(PM_WARNINGS_AS_ERRORS)
    add_compile_options(/WX)
  endif()
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
  if(PM_WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
  endif()
endif()

# Mapping core: geometry and data model with no OBS or Qt dependency.
add_library(projection-core STATIC src/core/geometry.cpp src/core/layout.cpp)
target_include_directories(projection-core PUBLIC src)

if(BUILD_TESTING)
  add_executable(core-tests tests/core-tests.cpp)
  target_link_libraries(core-tests PRIVATE projection-core)
  add_test(NAME core-tests COMMAND core-tests)
endif()

if(NOT PM_BUILD_PLUGIN)
  return()
endif()

if(NOT WIN32)
  message(FATAL_ERROR "The plugin currently targets Windows only (set PM_BUILD_PLUGIN=OFF to build the core)")
endif()

# Building against an OBS source checkout: find its installed SDK and the
# prebuilt dependencies (including Qt) it downloaded, whatever their date.
set(OBS_SOURCE_DIR "$ENV{OBS_SOURCE_DIR}" CACHE PATH "OBS source checkout (built, SDK installed to build_x64/sdk)")
if(OBS_SOURCE_DIR)
  file(GLOB _obs_deps LIST_DIRECTORIES true "${OBS_SOURCE_DIR}/.deps/obs-deps-*-x64")
  list(APPEND CMAKE_PREFIX_PATH "${OBS_SOURCE_DIR}/build_x64/sdk" ${_obs_deps})
endif()

# Or the SDK from scripts/setup-obs-sdk.ps1, which records where it put the
# SDK and its prebuilt dependencies.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.deps/prefix-path.txt")
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/.deps/prefix-path.txt" _pm_sdk_prefix)
  list(APPEND CMAKE_PREFIX_PATH ${_pm_sdk_prefix})
  list(FILTER _pm_sdk_prefix INCLUDE REGEX "/obs-deps-[^/]*$")
  list(APPEND _obs_deps ${_pm_sdk_prefix})
endif()

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_library(obs-projection-mapping MODULE)
target_sources(
  obs-projection-mapping
  PRIVATE
    src/plugin/plugin-main.cpp
    src/plugin/canvas-snapshot.cpp
    src/plugin/canvas-snapshot.hpp
    src/plugin/control-dock.cpp
    src/plugin/control-dock.hpp
    src/plugin/identify-overlay.cpp
    src/plugin/identify-overlay.hpp
    src/plugin/mapping-controller.cpp
    src/plugin/mapping-controller.hpp
    src/plugin/mapping-editor.cpp
    src/plugin/mapping-editor.hpp
    src/plugin/monitors.cpp
    src/plugin/monitors.hpp
    src/plugin/output-window.cpp
    src/plugin/output-window.hpp
    src/plugin/renderer.cpp
    src/plugin/renderer.hpp
    src/plugin/surface-editor.cpp
    src/plugin/surface-editor.hpp
)
set_target_properties(obs-projection-mapping PROPERTIES AUTOMOC ON PREFIX "")
target_compile_definitions(
  obs-projection-mapping
  PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN PM_VERSION="${PROJECT_VERSION}"
)

# Layout serialization only needs libobs's obs_data, so it is a separate
# library that tests can link without the frontend or Qt.
add_library(projection-store STATIC src/plugin/layout-store.cpp src/plugin/layout-store.hpp)
target_link_libraries(projection-store PUBLIC projection-core OBS::libobs)

target_link_libraries(
  obs-projection-mapping
  PRIVATE projection-core projection-store OBS::libobs OBS::obs-frontend-api Qt6::Widgets
)

if(BUILD_TESTING)
  add_executable(layout-store-tests tests/layout-store-tests.cpp)
  target_link_libraries(layout-store-tests PRIVATE projection-store)
  add_test(NAME layout-store-tests COMMAND layout-store-tests)
  # obs.dll is in the SDK; its own dependencies (FFmpeg, zlib, ...) are in
  # the OBS prebuilt dependencies. Without them Windows shows a loader
  # dialog and the test hangs.
  set(_test_path "PATH=path_list_prepend:$<TARGET_FILE_DIR:OBS::libobs>")
  foreach(_dep IN LISTS _obs_deps)
    if(EXISTS "${_dep}/bin")
      list(APPEND _test_path "PATH=path_list_prepend:${_dep}/bin")
    endif()
  endforeach()
  set_tests_properties(layout-store-tests PROPERTIES ENVIRONMENT_MODIFICATION "${_test_path}")
endif()

if(PM_PACKAGE_LAYOUT)
  # Release layout: the install prefix is the plugin folder OBS loads from
  # %ProgramData%/obs-studio/plugins/obs-projection-mapping.
  install(TARGETS obs-projection-mapping LIBRARY DESTINATION bin/64bit RUNTIME DESTINATION bin/64bit)
  install(DIRECTORY data/ DESTINATION data)
else()
  # Installs with the same layout as an OBS install or build rundir, so
  #   cmake --install <build> --prefix <obs rundir>
  # drops the plugin straight into a development OBS.
  install(TARGETS obs-projection-mapping LIBRARY DESTINATION obs-plugins/64bit RUNTIME DESTINATION obs-plugins/64bit)
  install(FILES $<TARGET_PDB_FILE:obs-projection-mapping> DESTINATION obs-plugins/64bit OPTIONAL)
  install(DIRECTORY data/ DESTINATION data/obs-plugins/obs-projection-mapping)
endif()
