# OBS Projection Mapping Extension

An OBS Studio plugin that enables advanced projection mapping by automatically managing projection output windows across multiple displays.

## Features

- Automatically open projection windows on configured physical displays
- Crop each window to show only the relevant portion of the logical display
- Position windows correctly on target displays
- Support for different scenes per logical display
- Save/load display mapping configurations
- Intuitive GUI for managing display mappings
- Cross-platform support (Windows, macOS, Linux)

## Requirements

- OBS Studio (latest version)
- CMake 3.16 or higher
- Qt6 (Core, Widgets)
- C++17 compatible compiler

## Building

### Windows

```bash
mkdir build
cd build
cmake .. -DCMAKE_PREFIX_PATH="path/to/obs-studio" -DQt6_DIR="path/to/qt6"
cmake --build . --config Release
```

### macOS

```bash
mkdir build
cd build
cmake .. -DCMAKE_PREFIX_PATH="path/to/obs-studio" -DQt6_DIR="path/to/qt6"
cmake --build . --config Release
```

### Linux

```bash
mkdir build
cd build
cmake .. -DCMAKE_PREFIX_PATH="path/to/obs-studio" -DQt6_DIR="path/to/qt6"
cmake --build . --config Release
```

## Installation

Copy the built plugin library to your OBS Studio plugins directory:
- Windows: `%APPDATA%\obs-studio\plugins\obs-projection-mapping\`
- macOS: `~/Library/Application Support/obs-studio/plugins/obs-projection-mapping/`
- Linux: `~/.config/obs-studio/plugins/obs-projection-mapping/`

## Usage

1. Open OBS Studio
2. Access the Projection Mapping panel from the Tools menu
3. Configure your logical displays by mapping physical displays
4. Assign scenes to each logical display
5. Set crop regions for each physical display in a logical display group
6. Click "Apply Mapping" to automatically open projection windows

## Configuration

Display mappings are saved as JSON files in the plugin's data directory. Each configuration includes:
- Logical display definitions
- Physical display mappings with crop regions
- Scene assignments
- Display layout information

## Implementation Status

### Completed
- ✅ Core plugin infrastructure
- ✅ Display detection (Windows, macOS, Linux)
- ✅ Configuration system (JSON save/load)
- ✅ GUI panel for display mapping
- ✅ Projection window manager framework

### Platform-Specific Notes

**Windows:**
- Full implementation of display detection using Win32 APIs
- Window positioning and cropping using `SetWindowPos` and `SetWindowRgn`
- DPI scaling considerations included

**macOS:**
- Display detection implemented using Core Graphics
- Window management code structure in place (may need refinement with actual OBS window handles)
- Objective-C bridging may need adjustment based on OBS's actual window structure

**Linux:**
- Display detection using XRandR
- Window management using X11 APIs
- May need adjustments for Wayland support

### Known Limitations

1. **Window Handle Retrieval**: Getting the actual window handle from OBS projection windows may require platform-specific window enumeration or OBS API extensions. The current implementation provides the framework but may need refinement.

2. **macOS Objective-C Integration**: The macOS window management code uses placeholders for Objective-C runtime calls. These will need to be tested and refined with actual OBS projection windows.

3. **Window Cropping**: The cropping implementation uses platform-specific APIs (`SetWindowRgn` on Windows, viewport clipping on macOS/Linux). This may need adjustment based on how OBS renders projection windows.

4. **Scene Updates**: The plugin tracks scene changes, but OBS may handle scene updates automatically in projection windows. This behavior should be verified.

## Development Notes

- The plugin uses OBS's `obs_frontend_open_projector()` API to create projection windows
- Window handles are tracked but retrieval from OBS may need platform-specific implementation
- Configuration is saved in JSON format in the plugin's data directory
- The GUI provides visual feedback for display mapping configuration

## License

This project is licensed under the GNU General Public License v3.0 - see the [LICENSE](LICENSE) file for details.

