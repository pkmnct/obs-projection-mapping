#include "platform-window-utils.h"
#include <QDebug>
#include <QApplication>
#include <QWindow>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
// Note: dwmapi.lib is linked via CMakeLists.txt, not via pragma comment
#include <psapi.h>
#elif defined(__APPLE__)
#include <objc/runtime.h>
#include <objc/message.h>
#include <CoreGraphics/CoreGraphics.h>
#elif defined(__linux__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

bool WindowHandle::isValid() const
{
#ifdef _WIN32
    return hwnd != nullptr && IsWindow(hwnd);
#elif defined(__APPLE__)
    return window != nullptr;
#elif defined(__linux__)
    return display != nullptr && window != 0;
#else
    return false;
#endif
}

WindowHandle PlatformWindowUtils::getProjectionWindowHandle(void* obsProjectionWindow)
{
    WindowHandle handle;
    
    // This is a placeholder - actual implementation depends on OBS internals
    // May need to use platform-specific APIs to find the window
    // For now, we'll need to get the window handle through OBS API or platform calls
    
#ifdef _WIN32
    // On Windows, we might need to enumerate windows to find the projection window
    // Or OBS might provide a way to get the HWND
    // This is a simplified approach - may need refinement
    handle.hwnd = reinterpret_cast<HWND>(obsProjectionWindow);
#elif defined(__APPLE__)
    handle.window = obsProjectionWindow;
#elif defined(__linux__)
    // Linux implementation would need X11 display connection
    // This is a placeholder
#endif
    
    return handle;
}

#ifdef _WIN32
// Helper function to find OBS projection window by enumerating windows
// OBS projector windows have the property "isOBSProjectorWindow" set on their windowHandle
// We'll search for windows that are QWidgets and check for this property
static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam)
{
    struct EnumData {
        QString sceneName;
        int monitorIndex;
        HWND* foundWindow;
    };
    
    EnumData* data = reinterpret_cast<EnumData*>(lParam);
    
    // Check if window is visible
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    
    // Get window title (for additional verification)
    wchar_t windowTitle[256];
    GetWindowText(hwnd, windowTitle, 256);
    QString title = QString::fromWCharArray(windowTitle);
    
    // OBS projection windows have titles that contain the scene name
    // The exact format is localized, but should contain the scene name
    // Check if title contains the scene name
    if (title.contains(data->sceneName, Qt::CaseInsensitive)) {
        // Additional checks: verify it's on the correct monitor
        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
        if (monitor) {
            MONITORINFO monitorInfo;
            monitorInfo.cbSize = sizeof(MONITORINFO);
            if (GetMonitorInfo(monitor, &monitorInfo)) {
                // For now, we found a window with the scene name on a monitor
                // We could refine this by checking which specific monitor, but
                // since we just created it, the first match is likely correct
                *data->foundWindow = hwnd;
                return FALSE; // Stop enumeration
            }
        }
    }
    
    return TRUE; // Continue enumeration
}
#endif

// Find projection window after it's created
// OBS projector windows are QWidgets with property "isOBSProjectorWindow" on windowHandle
// We try Qt widget enumeration first (more reliable), then fall back to Windows enumeration
WindowHandle PlatformWindowUtils::findProjectionWindow(const QString& sceneName, int monitorIndex)
{
    WindowHandle handle;
    
    // Method 1: Use Qt to find widgets with the isOBSProjectorWindow property
    // This is more reliable than window enumeration
    QWidgetList widgets = QApplication::allWidgets();
    for (QWidget* widget : widgets) {
        if (!widget->isWindow()) {
            continue; // Only check top-level windows
        }
        
        QWindow* window = widget->windowHandle();
        if (!window) {
            continue;
        }
        
        // Check if this is an OBS projector window
        if (window->property("isOBSProjectorWindow").toBool()) {
            // Verify it's the right window by checking title contains scene name
            QString title = widget->windowTitle();
            if (title.contains(sceneName, Qt::CaseInsensitive)) {
                // Found it! Get the window handle
#ifdef _WIN32
                handle.hwnd = (HWND)widget->winId();
#elif defined(__APPLE__)
                handle.window = (__bridge void*)widget->winId();
#elif defined(__linux__)
                // For Linux, we'd need the X11 display
                // This is a simplified approach
                handle.window = widget->winId();
#endif
                return handle;
            }
        }
    }
    
    // Method 2: Fallback to Windows API enumeration (Windows only)
#ifdef _WIN32
    struct EnumData {
        QString sceneName;
        int monitorIndex;
        HWND foundWindow = nullptr;
    } enumData;
    
    enumData.sceneName = sceneName;
    enumData.monitorIndex = monitorIndex;
    
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&enumData));
    
    if (enumData.foundWindow) {
        handle.hwnd = enumData.foundWindow;
    }
#elif defined(__APPLE__)
    // macOS: Could use NSApplication to enumerate windows
    // Placeholder - needs implementation
#elif defined(__linux__)
    // Linux: Could use X11 to find windows
    // Placeholder - needs implementation
#endif
    
    return handle;
}

bool PlatformWindowUtils::positionWindow(const WindowHandle& handle, const QRect& bounds, int displayId)
{
    if (!handle.isValid()) {
        return false;
    }
    
#ifdef _WIN32
    if (!handle.hwnd) {
        return false;
    }
    
    // Remove window borders and set position
    LONG_PTR style = GetWindowLongPtr(handle.hwnd, GWL_STYLE);
    style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    SetWindowLongPtr(handle.hwnd, GWL_STYLE, style);
    
    // Set window position
    SetWindowPos(
        handle.hwnd,
        HWND_TOP,
        bounds.x(),
        bounds.y(),
        bounds.width(),
        bounds.height(),
        SWP_NOZORDER | SWP_FRAMECHANGED
    );
    
    return true;
    
#elif defined(__APPLE__)
    if (!handle.window) {
        return false;
    }
    // Use Objective-C runtime to manipulate NSWindow
    id nsWindow = (id)handle.window;
    
    // Set window style mask to borderless
    SEL setStyleMask = sel_registerName("setStyleMask:");
    NSUInteger styleMask = 2; // NSWindowStyleMaskBorderless
    ((void (*)(id, SEL, NSUInteger))objc_msgSend)(nsWindow, setStyleMask, styleMask);
    
    // Set window frame
    SEL setFrameDisplay = sel_registerName("setFrame:display:");
    CGRect cgRect = CGRectMake(bounds.x(), bounds.y(), bounds.width(), bounds.height());
    ((void (*)(id, SEL, CGRect, BOOL))objc_msgSend)(nsWindow, setFrameDisplay, cgRect, YES);
    
    // Optionally bring window to front
    SEL orderFront = sel_registerName("orderFront:");
    ((void (*)(id, SEL, id))objc_msgSend)(nsWindow, orderFront, nsWindow);
    return true;
    
#elif defined(__linux__)
    if (!handle.display || !handle.window) {
        return false;
    }
    
    // X11 implementation
    XMoveResizeWindow(
        handle.display,
        handle.window,
        bounds.x(),
        bounds.y(),
        bounds.width(),
        bounds.height()
    );
    
    // Remove window decorations (requires window manager support)
    Atom motif_hints = XInternAtom(handle.display, "_MOTIF_WM_HINTS", False);
    if (motif_hints) {
        struct {
            unsigned long flags;
            unsigned long functions;
            unsigned long decorations;
            long input_mode;
            unsigned long status;
        } hints = {2, 0, 0, 0, 0};
        
        XChangeProperty(
            handle.display,
            handle.window,
            motif_hints,
            motif_hints,
            32,
            PropModeReplace,
            (unsigned char*)&hints,
            5
        );
    }
    
    XFlush(handle.display);
    return true;
    
#else
    return false;
#endif
}

bool PlatformWindowUtils::cropWindow(const WindowHandle& handle, const QRect& cropRegion)
{
    if (!handle.isValid()) {
        return false;
    }
    
#ifdef _WIN32
    if (!handle.hwnd) {
        return false;
    }
    
    // Use SetWindowRgn to crop window content
    HRGN region = CreateRectRgn(
        cropRegion.x(),
        cropRegion.y(),
        cropRegion.x() + cropRegion.width(),
        cropRegion.y() + cropRegion.height()
    );
    
    if (region) {
        SetWindowRgn(handle.hwnd, region, TRUE);
        return true;
    }
    return false;
    
#elif defined(__APPLE__)
    if (!handle.window) {
        return false;
    }
    // Crop by setting CALayer mask on contentView
    id nsWindow = (id)handle.window;
    SEL contentViewSel = sel_registerName("contentView");
    id contentView = ((id (*)(id, SEL))objc_msgSend)(nsWindow, contentViewSel);
    if (!contentView) return false;
    SEL layerSel = sel_registerName("layer");
    id layer = ((id (*)(id, SEL))objc_msgSend)(contentView, layerSel);
    if (!layer) {
        // Ensure layer exists
        SEL setWantsLayer = sel_registerName("setWantsLayer:");
        ((void (*)(id, SEL, BOOL))objc_msgSend)(contentView, setWantsLayer, YES);
        layer = ((id (*)(id, SEL))objc_msgSend)(contentView, layerSel);
    }
    if (!layer) return false;
    // Create a CGPath as mask
    SEL setMaskSel = sel_registerName("setMask:");
    Class CALayerClass = objc_getClass("CALayer");
    id maskLayer = ((id (*)(Class, SEL))objc_msgSend)(CALayerClass, sel_registerName("layer"));
    SEL setFrameSel = sel_registerName("setFrame:");
    CGRect r = CGRectMake(cropRegion.x(), cropRegion.y(), cropRegion.width(), cropRegion.height());
    ((void (*)(id, SEL, CGRect))objc_msgSend)(maskLayer, setFrameSel, r);
    ((void (*)(id, SEL, id))objc_msgSend)(layer, setMaskSel, maskLayer);
    return true;
    
#elif defined(__linux__)
    if (!handle.display || !handle.window) {
        return false;
    }
    
    // X11: Use shape extension for window cropping
    // This requires XShape extension
    // Simplified implementation
    XRectangle rect;
    rect.x = cropRegion.x();
    rect.y = cropRegion.y();
    rect.width = cropRegion.width();
    rect.height = cropRegion.height();
    
    // Note: XShape requires extension - this is a placeholder
    // Would need to check for extension and use XShapeCombineRectangles
    return true;
    
#else
    return false;
#endif
}

bool PlatformWindowUtils::makeWindowBorderless(const WindowHandle& handle)
{
    if (!handle.isValid()) {
        return false;
    }
    
#ifdef _WIN32
    if (!handle.hwnd) {
        return false;
    }
    
    LONG_PTR style = GetWindowLongPtr(handle.hwnd, GWL_STYLE);
    style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    SetWindowLongPtr(handle.hwnd, GWL_STYLE, style);
    
    // Extend frame into client area
    MARGINS margins = {0, 0, 0, 0};
    DwmExtendFrameIntoClientArea(handle.hwnd, &margins);
    
    return true;
    
#elif defined(__APPLE__)
    if (!handle.window) {
        return false;
    }
    // Set NSWindow style mask to borderless
    id nsWindow = (id)handle.window;
    SEL setStyleMask = sel_registerName("setStyleMask:");
    NSUInteger styleMask = 2; // NSWindowStyleMaskBorderless
    ((void (*)(id, SEL, NSUInteger))objc_msgSend)(nsWindow, setStyleMask, styleMask);
    return true;
    
#elif defined(__linux__)
    // Borderless is handled in positionWindow for Linux
    return true;
    
#else
    return false;
#endif
}

QRect PlatformWindowUtils::getWindowBounds(const WindowHandle& handle)
{
    if (!handle.isValid()) {
        return QRect();
    }
    
#ifdef _WIN32
    if (!handle.hwnd) {
        return QRect();
    }
    
    RECT rect;
    if (GetWindowRect(handle.hwnd, &rect)) {
        return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    }
    return QRect();
    
#elif defined(__APPLE__)
    if (!handle.window) {
        return QRect();
    }
    // Use Objective-C bridge to get window frame
    id nsWindow = (id)handle.window;
    SEL frameSel = sel_registerName("frame");
    NSRect nsFrame = ((NSRect (*)(id, SEL))objc_msgSend_stret)(nsWindow, frameSel);
    return QRect(nsFrame.origin.x, nsFrame.origin.y, nsFrame.size.width, nsFrame.size.height);
    
#elif defined(__linux__)
    if (!handle.display || !handle.window) {
        return QRect();
    }
    
    XWindowAttributes attrs;
    if (XGetWindowAttributes(handle.display, handle.window, &attrs)) {
        int x, y;
        Window child;
        XTranslateCoordinates(handle.display, handle.window, DefaultRootWindow(handle.display),
                            0, 0, &x, &y, &child);
        return QRect(x, y, attrs.width, attrs.height);
    }
    return QRect();
    
#else
    return QRect();
#endif
}

bool PlatformWindowUtils::isWindowValid(const WindowHandle& handle)
{
    return handle.isValid();
}
