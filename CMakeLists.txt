cmake_minimum_required(VERSION 3.28)

project(obs-projection-mapping VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PM_BUILD_PLUGIN "Build the OBS plugin (requires the libobs SDK and Qt6)" ON)
option(PM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (used in CI)" OFF)
option(PM_BUILD_MIDI "Build MIDI input (fetches libremidi; needs no OBS or Qt)" ON)
option(PM_PACKAGE_LAYOUT "Install as a self-contained plugin folder (bin/64bit, data) instead of the OBS rundir layout" OFF)

include(CTest)

# libremidi, pinned to v5.4.3. Fetched before our warning flags are set so
# its sources build with its own. Each platform gets its default MIDI 1
# backend (WinMM, CoreMIDI, ALSA); WinMM goes through Windows MIDI Services
# where installed, so ports are shared with other apps. The UWP and MIDI 2
# backends would download Windows SDK packages at configure time.
if(PM_BUILD_MIDI)
  include(FetchContent)
  set(LIBREMIDI_NO_WINUWP ON CACHE BOOL "" FORCE)
  set(LIBREMIDI_NO_WINMIDI ON CACHE BOOL "" FORCE)
  set(LIBREMIDI_DOWNLOAD_CPPWINRT OFF CACHE BOOL "" FORCE)
  set(LIBREMIDI_NO_NETWORK ON CACHE BOOL "" FORCE)
  set(LIBREMIDI_NO_KEYBOARD ON CACHE BOOL "" FORCE)
  set(LIBREMIDI_NO_KDMAPI ON CACHE BOOL "" FORCE)
  set(LIBREMIDI_NO_BOOST ON CACHE BOOL "" FORCE)
  set(LIBREMIDI_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(LIBREMIDI_TESTS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    libremidi
    GIT_REPOSITORY https://github.com/celtera/libremidi.git
    GIT_TAG 390707b5d18b590509e823386f03fa712ef6ac1b # v5.4.3
  )
  FetchContent_MakeAvailable(libremidi)
endif()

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

# Mapping and mixer core: geometry and data models with no OBS or Qt
# dependency.
add_library(projection-core STATIC src/core/geometry.cpp src/core/layout.cpp src/core/mixer.cpp src/core/midi.cpp)
target_include_directories(projection-core PUBLIC src)

# MIDI input: ports, hot-plug and message parsing on top of libremidi. No
# OBS or Qt, so it builds (with midi-probe) on any platform.
if(PM_BUILD_MIDI)
  add_library(midi-input STATIC src/plugin/midi/midi-input.cpp src/plugin/midi/midi-input.hpp)
  target_link_libraries(midi-input PUBLIC projection-core libremidi::libremidi)
  add_executable(midi-probe tools/midi-probe.cpp)
  target_link_libraries(midi-probe PRIVATE midi-input)
endif()

if(BUILD_TESTING)
  add_executable(core-tests tests/core-tests.cpp)
  target_link_libraries(core-tests PRIVATE projection-core)
  add_test(NAME core-tests COMMAND core-tests)
  add_executable(mixer-tests tests/mixer-tests.cpp)
  target_link_libraries(mixer-tests PRIVATE projection-core)
  add_test(NAME mixer-tests COMMAND mixer-tests)
  add_executable(midi-tests tests/midi-tests.cpp)
  target_link_libraries(midi-tests PRIVATE projection-core)
  add_test(NAME midi-tests COMMAND midi-tests)
endif()

if(NOT PM_BUILD_PLUGIN)
  return()
endif()

if(NOT WIN32)
  message(FATAL_ERROR "The plugin currently targets Windows only (set PM_BUILD_PLUGIN=OFF to build the core)")
endif()
if(NOT PM_BUILD_MIDI)
  message(FATAL_ERROR "The plugin needs MIDI input (PM_BUILD_MIDI=ON)")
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
    src/plugin/dock-layouts.cpp
    src/plugin/dock-layouts.hpp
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
    src/plugin/mixer/channel-manager.cpp
    src/plugin/mixer/channel-manager.hpp
    src/plugin/mixer/mixer-dock.cpp
    src/plugin/mixer/mixer-dock.hpp
    src/plugin/mixer/preview-atlas.cpp
    src/plugin/mixer/preview-atlas.hpp
    src/plugin/midi/midi-dialog.cpp
    src/plugin/midi/midi-dialog.hpp
    src/plugin/midi/midi-router.cpp
    src/plugin/midi/midi-router.hpp
)
set_target_properties(obs-projection-mapping PROPERTIES AUTOMOC ON PREFIX "")
target_compile_definitions(
  obs-projection-mapping
  PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN PM_VERSION="${PROJECT_VERSION}"
)

# Layout and mixer serialization only need libobs's obs_data, so they are a
# separate library that tests can link without the frontend or Qt.
add_library(
  projection-store
  STATIC
  src/plugin/layout-store.cpp
  src/plugin/layout-store.hpp
  src/plugin/mixer/mixer-store.cpp
  src/plugin/mixer/mixer-store.hpp
  src/plugin/midi/midi-store.cpp
  src/plugin/midi/midi-store.hpp
)
target_link_libraries(projection-store PUBLIC projection-core OBS::libobs)

target_link_libraries(
  obs-projection-mapping
  PRIVATE projection-core projection-store midi-input OBS::libobs OBS::obs-frontend-api Qt6::Widgets
)

if(BUILD_TESTING)
  add_executable(layout-store-tests tests/layout-store-tests.cpp)
  target_link_libraries(layout-store-tests PRIVATE projection-store)
  add_test(NAME layout-store-tests COMMAND layout-store-tests)
  add_executable(mixer-store-tests tests/mixer-store-tests.cpp)
  target_link_libraries(mixer-store-tests PRIVATE projection-store)
  add_test(NAME mixer-store-tests COMMAND mixer-store-tests)
  add_executable(midi-store-tests tests/midi-store-tests.cpp)
  target_link_libraries(midi-store-tests PRIVATE projection-store)
  add_test(NAME midi-store-tests COMMAND midi-store-tests)
  # obs.dll is in the SDK; its own dependencies (FFmpeg, zlib, ...) are in
  # the OBS prebuilt dependencies. Without them Windows shows a loader
  # dialog and the test hangs.
  set(_test_path "PATH=path_list_prepend:$<TARGET_FILE_DIR:OBS::libobs>")
  foreach(_dep IN LISTS _obs_deps)
    if(EXISTS "${_dep}/bin")
      list(APPEND _test_path "PATH=path_list_prepend:${_dep}/bin")
    endif()
  endforeach()
  set_tests_properties(layout-store-tests mixer-store-tests midi-store-tests PROPERTIES ENVIRONMENT_MODIFICATION "${_test_path}")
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
