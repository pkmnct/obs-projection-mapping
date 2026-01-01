#pragma once

#include <QRect>
#include <QString>

// Forward declarations for platform-specific types
#ifdef _WIN32
struct HWND__;
typedef struct HWND__* HWND;
#elif defined(__APPLE__)
typedef void* NSWindowPtr;
#elif defined(__linux__)
typedef unsigned long Window;
typedef void* Display;
#endif

// Platform-agnostic window handle
struct WindowHandle {
#ifdef _WIN32
    HWND hwnd = nullptr;
#elif defined(__APPLE__)
    NSWindowPtr window = nullptr;
#elif defined(__linux__)
    Display* display = nullptr;
    Window window = 0;
#endif
    
    bool isValid() const;
};

class PlatformWindowUtils {
public:
    // Get window handle from OBS projection window
    // This is platform-specific and may require hooking into OBS internals
    static WindowHandle getProjectionWindowHandle(void* obsProjectionWindow);
    
    // Find projection window after creation (by enumerating windows)
    static WindowHandle findProjectionWindow(const QString& sceneName, int monitorIndex);
    
    // Position window on specific display
    static bool positionWindow(const WindowHandle& handle, const QRect& bounds, int displayId);
    
    // Crop window content (set viewport/clipping region)
    static bool cropWindow(const WindowHandle& handle, const QRect& cropRegion);
    
    // Make window borderless/fullscreen
    static bool makeWindowBorderless(const WindowHandle& handle);
    
    // Get window bounds
    static QRect getWindowBounds(const WindowHandle& handle);
    
    // Check if window is still valid
    static bool isWindowValid(const WindowHandle& handle);
};

