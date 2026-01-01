cmake_minimum_required(VERSION 3.16...3.27)

project(obs-projection-mapping VERSION 1.0.0)

# Find required packages
find_package(Qt6 COMPONENTS Core Widgets REQUIRED)
find_package(obs-studio REQUIRED)

# Set C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Source files
set(SOURCES
    src/plugin-main.cpp
    src/obs-projection-mapping.cpp
    src/display-manager.cpp
    src/display-config.cpp
    src/logical-display.cpp
    src/config-manager.cpp
    src/projection-window-manager.cpp
    src/window-cropper.cpp
    src/platform-window-utils.cpp
    src/ui/projection-mapping-panel.cpp
    src/ui/display-mapper-widget.cpp
    src/ui/config-dialog.cpp
)

set(HEADERS
    src/obs-projection-mapping.h
    src/display-manager.h
    src/display-config.h
    src/logical-display.h
    src/config-manager.h
    src/projection-window-manager.h
    src/window-cropper.h
    src/platform-window-utils.h
    src/ui/projection-mapping-panel.h
    src/ui/display-mapper-widget.h
    src/ui/config-dialog.h
)

# Create plugin library
add_library(obs-projection-mapping MODULE ${SOURCES} ${HEADERS})

target_link_libraries(obs-projection-mapping
    Qt6::Core
    Qt6::Widgets
    obs::libobs
    obs::obs-frontend-api
)

# Platform-specific settings
if(WIN32)
    target_compile_definitions(obs-projection-mapping PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(obs-projection-mapping user32 gdi32 dwmapi psapi)
elseif(APPLE)
    find_library(COCOA_LIBRARY Cocoa)
    find_library(IOKIT_LIBRARY IOKit)
    find_library(COREGRAPHICS_LIBRARY CoreGraphics)
    target_link_libraries(obs-projection-mapping
        ${COCOA_LIBRARY}
        ${IOKIT_LIBRARY}
        ${COREGRAPHICS_LIBRARY}
    )
elseif(UNIX)
    find_package(X11 REQUIRED)
    target_link_libraries(obs-projection-mapping ${X11_LIBRARIES})
    target_include_directories(obs-projection-mapping PRIVATE ${X11_INCLUDE_DIR})
endif()

# Set output directory
set_target_properties(obs-projection-mapping PROPERTIES
    FOLDER "plugins"
    PREFIX ""
)

# Install plugin
install(TARGETS obs-projection-mapping
    LIBRARY DESTINATION ${OBS_PLUGIN_DESTINATION}
)

