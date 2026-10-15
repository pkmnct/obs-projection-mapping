cmake_minimum_required(VERSION 3.28)

project(obs-projection-mapping VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PM_BUILD_PLUGIN "Build the OBS plugin (requires the libobs SDK and Qt6)" ON)

include(CTest)

if(MSVC)
  add_compile_options(/W3 /permissive- /utf-8)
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
    src/plugin/layout-store.cpp
    src/plugin/layout-store.hpp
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
target_compile_definitions(obs-projection-mapping PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(
  obs-projection-mapping
  PRIVATE projection-core OBS::libobs OBS::obs-frontend-api Qt6::Widgets
)

# Installs with the same layout as an OBS install or build rundir, so
#   cmake --install <build> --prefix <obs rundir>
# drops the plugin straight into a development OBS.
install(TARGETS obs-projection-mapping LIBRARY DESTINATION obs-plugins/64bit RUNTIME DESTINATION obs-plugins/64bit)
install(FILES $<TARGET_PDB_FILE:obs-projection-mapping> DESTINATION obs-plugins/64bit OPTIONAL)
install(DIRECTORY data/ DESTINATION data/obs-plugins/obs-projection-mapping)
