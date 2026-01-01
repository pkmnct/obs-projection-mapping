#include "display-manager.h"
#include <QRect>
#include <QString>
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>

// Platform-specific includes only for optional enhancements (like GPU name on Windows)
#ifdef _WIN32
#include <windows.h>
#endif

DisplayManager::DisplayManager(QObject* parent)
    : QObject(parent)
{
    refreshDisplays();
}

DisplayManager::~DisplayManager()
{
}

void DisplayManager::refreshDisplays()
{
    m_displays.clear();
    
    // Use Qt's screen enumeration on all platforms to match OBS's behavior
    // This ensures cross-platform compatibility and consistent monitor indices
    enumerateDisplaysQt();
    
    emit displaysChanged();
}

// Unified cross-platform display enumeration using Qt
// This matches OBS's behavior which uses QGuiApplication::screens() on all platforms
void DisplayManager::enumerateDisplaysQt()
{
    // Use Qt's screen enumeration to match OBS's behavior
    // OBS uses QGuiApplication::screens() for monitor indices on all platforms
    QList<QScreen*> screens = QGuiApplication::screens();
    
    for (int i = 0; i < screens.size(); ++i) {
        QScreen* screen = screens[i];
        PhysicalDisplay display;
        
        display.id = i; // Match OBS's indexing (0-based)
        
        // Get screen name (Qt handles platform differences)
        #if defined(__APPLE__) || defined(_WIN32)
        display.name = screen->name();
        #else
        // Linux: use model name
        display.name = screen->model().simplified();
        if (display.name.length() > 1 && display.name.endsWith("-")) {
            display.name.chop(1);
        }
        #endif
        display.name = display.name.simplified();
        
        if (display.name.isEmpty()) {
            display.name = QString("Display %1").arg(i + 1);
        }
        
        // Get screen geometry (Qt provides this cross-platform)
        QRect geometry = screen->geometry();
        display.x = geometry.x();
        display.y = geometry.y();
        display.width = geometry.width();
        display.height = geometry.height();
        
        // Check if primary (Qt provides this cross-platform)
        display.primary = (screen == QGuiApplication::primaryScreen()) ? 1 : 0;
        
        // Get adapter name (GPU) - optional, platform-specific enhancement
        #ifdef _WIN32
        // Windows: Try to get GPU/adapter name from Windows API
        HMONITOR hMonitor = MonitorFromPoint(QPoint(geometry.x(), geometry.y()), MONITOR_DEFAULTTONULL);
        if (hMonitor) {
            MONITORINFOEX monitorInfo;
            monitorInfo.cbSize = sizeof(MONITORINFOEX);
            if (GetMonitorInfo(hMonitor, &monitorInfo)) {
                DISPLAY_DEVICE displayDevice;
                displayDevice.cb = sizeof(DISPLAY_DEVICE);
                if (EnumDisplayDevices(monitorInfo.szDevice, 0, &displayDevice, 0)) {
                    display.adapterName = QString::fromWCharArray(displayDevice.DeviceString);
                }
            }
        }
        #endif
        // Note: macOS and Linux adapter names could be added here if needed
        // but they're not essential for functionality
        
        m_displays.push_back(display);
    }
}

PhysicalDisplay DisplayManager::getDisplay(int displayId) const
{
    for (const auto& display : m_displays) {
        if (display.id == displayId) {
            return display;
        }
    }
    return PhysicalDisplay(); // Invalid display
}

PhysicalDisplay DisplayManager::getPrimaryDisplay() const
{
    for (const auto& display : m_displays) {
        if (display.primary == 1) {
            return display;
        }
    }
    // Fallback to first display if no primary found
    if (!m_displays.empty()) {
        return m_displays[0];
    }
    return PhysicalDisplay(); // Invalid display
}

