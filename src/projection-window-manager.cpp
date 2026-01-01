#include "projection-window-manager.h"
#include <obs-frontend-api.h>
#include <obs-scene.h>
#include <QDebug>
#include <QApplication>
#include <QScreen>
#include <QGuiApplication>
#include <QString>
#include <QThread>
#include <QWidget>
#include <QWindow>

ProjectionWindowManager::ProjectionWindowManager(
    DisplayManager* displayManager,
    ConfigManager* configManager,
    QObject* parent)
    : QObject(parent)
    , m_displayManager(displayManager)
    , m_configManager(configManager)
{
}

ProjectionWindowManager::~ProjectionWindowManager()
{
    closeAllWindows();
}

bool ProjectionWindowManager::applyConfiguration()
{
    closeAllWindows();
    
    const DisplayConfiguration& config = m_configManager->configuration();
    
    for (const auto& logical : config.logicalDisplays) {
        obs_scene_t* scene = getSceneByName(logical.sceneName);
        if (!scene) {
            qWarning() << "Scene not found:" << logical.sceneName;
            emit windowError(QString("Scene '%1' not found").arg(logical.sceneName));
            continue;
        }
        
        for (const auto& physical : logical.physicalDisplays) {
            if (!createProjectionWindow(logical, physical)) {
                qWarning() << "Failed to create projection window for display" << physical.displayId;
                emit windowError(QString("Failed to create window for display %1").arg(physical.displayId));
            }
        }
    }
    
    emit windowsChanged();
    return true;
}

void ProjectionWindowManager::closeAllWindows()
{
    // Note: OBS projection windows are managed by OBS itself
    // We can't directly close them, but we can track them and
    // they will be closed when OBS closes or when scenes are removed
    
    m_windows.clear();
    emit windowsChanged();
}

void ProjectionWindowManager::closeWindowsForLogicalDisplay(const QString& logicalDisplayId)
{
    auto it = m_windows.begin();
    while (it != m_windows.end()) {
        if (it.value().logicalDisplayId == logicalDisplayId) {
            it = m_windows.erase(it);
        } else {
            ++it;
        }
    }
    emit windowsChanged();
}

void ProjectionWindowManager::updateWindowsForScene(const QString& sceneName)
{
    // Update all windows that use this scene
    for (auto it = m_windows.begin(); it != m_windows.end(); ++it) {
        if (it.value().sceneName == sceneName) {
            // Scene changed - may need to recreate window
            // For now, OBS handles scene updates automatically
        }
    }
}

bool ProjectionWindowManager::createProjectionWindow(
    const DisplayConfiguration::LogicalDisplay& logical,
    const PhysicalDisplayMapping& physical)
{
    // Get physical display info
    PhysicalDisplay display = m_displayManager->getDisplay(physical.displayId);
    if (!display.isValid()) {
        qWarning() << "Invalid display ID:" << physical.displayId;
        return false;
    }
    
    // Get OBS scene
    obs_scene_t* scene = getSceneByName(logical.sceneName);
    if (!scene) {
        qWarning() << "Scene not found:" << logical.sceneName;
        return false;
    }
    
    // Get monitor index for OBS API
    // OBS uses QGuiApplication::screens() indices, which should match our display IDs
    int monitorIndex = physical.displayId;
    
    // Validate monitor index (OBS limits to 9 and must be < screen count)
    QList<QScreen*> screens = QGuiApplication::screens();
    if (monitorIndex < 0 || monitorIndex > 9 || monitorIndex >= screens.size()) {
        qWarning() << "Invalid monitor index:" << monitorIndex << "(max:" << (screens.size() - 1) << ")";
        return false;
    }
    
    // Open projection window using OBS API
    // Signature: void obs_frontend_open_projector(const char *type, int monitor, const char *geometry, const char *name)
    // type: "Scene", "Source", "StudioProgram", or "Multiview" (string, not enum)
    // monitor: monitor index (0-based)
    // geometry: base64-encoded geometry string (can be nullptr)
    // name: scene/source name (required for Scene/Source types)
    obs_source_t* sceneSource = obs_scene_get_source(scene);
    if (!sceneSource) {
        qWarning() << "Could not get scene source";
        return false;
    }
    
    const char* sceneName = obs_source_get_name(sceneSource);
    if (!sceneName) {
        qWarning() << "Could not get scene name";
        return false;
    }
    
    // Call OBS API to open projector window
    // Type is "Scene" (string), monitor is monitor index, geometry is nullptr (let OBS position it), name is scene name
    obs_frontend_open_projector(
        "Scene",        // type: Scene projector
        monitorIndex,   // monitor index
        nullptr,        // geometry: nullptr = use default positioning
        sceneName       // name: scene name
    );
    
    // After opening, we need to get the window handle
    // OBS doesn't directly return the window handle, so we need to find it
    // Give OBS a moment to create the window, then search for it
    QApplication::processEvents();
    QThread::msleep(100); // Small delay to ensure window is created
    
    // Find the projection window we just created
    WindowHandle handle = PlatformWindowUtils::findProjectionWindow(
        logical.sceneName,
        monitorIndex
    );
    
    if (!handle.isValid()) {
        qWarning() << "Could not find projection window after creation";
        // Continue anyway - window was created, we just can't manipulate it yet
    }
    
    ProjectionWindow window;
    window.handle = handle;
    window.logicalDisplayId = logical.id;
    window.physicalDisplayId = physical.displayId;
    window.sceneName = logical.sceneName;
    
    QString key = QString("%1_%2").arg(logical.id).arg(physical.displayId);
    m_windows[key] = window;
    
    // Position and crop the window (only if we have a valid handle)
    if (handle.isValid()) {
        // OBS sets windows to fullscreen, so we need to exit fullscreen first
        // Find the QWidget and exit fullscreen mode
        QWidgetList widgets = QApplication::allWidgets();
        for (QWidget* widget : widgets) {
            if (widget->isWindow() && widget->windowHandle()) {
                QWindow* windowHandle = widget->windowHandle();
                if (windowHandle->property("isOBSProjectorWindow").toBool()) {
                    QString title = widget->windowTitle();
                    if (title.contains(sceneName, Qt::CaseInsensitive)) {
                        // Found our window - exit fullscreen and apply our positioning
                        widget->showNormal(); // Exit fullscreen
                        QApplication::processEvents(); // Process the state change
                        
                        QRect displayBounds = display.bounds();
                        PlatformWindowUtils::positionWindow(handle, displayBounds, physical.displayId);
                        PlatformWindowUtils::makeWindowBorderless(handle);
                        
                        // Apply cropping
                        m_cropper.applyCropping(handle, physical.cropRegion, displayBounds);
                        break;
                    }
                }
            }
        }
    }
    
    return true;
}

bool ProjectionWindowManager::updateProjectionWindow(
    ProjectionWindow& window,
    const DisplayConfiguration::LogicalDisplay& logical,
    const PhysicalDisplayMapping& physical)
{
    if (!window.isValid()) {
        return createProjectionWindow(logical, physical);
    }
    
    // Update window position and cropping
    PhysicalDisplay display = m_displayManager->getDisplay(physical.displayId);
    if (!display.isValid()) {
        return false;
    }
    
    QRect displayBounds = display.bounds();
    PlatformWindowUtils::positionWindow(window.handle, displayBounds, physical.displayId);
    m_cropper.applyCropping(window.handle, physical.cropRegion, displayBounds);
    
    return true;
}

obs_scene_t* ProjectionWindowManager::getSceneByName(const QString& sceneName)
{
    // Get scene list from OBS
    struct obs_frontend_source_list scenes = {};
    obs_frontend_get_scenes(&scenes);
    
    obs_scene_t* foundScene = nullptr;
    
    for (size_t i = 0; i < scenes.sources.num; i++) {
        obs_source_t* source = scenes.sources.array[i];
        const char* name = obs_source_get_name(source);
        
        if (QString::fromUtf8(name) == sceneName) {
            foundScene = obs_scene_from_source(source);
            break;
        }
    }
    
    obs_frontend_source_list_free(&scenes);
    return foundScene;
}

int ProjectionWindowManager::getMonitorIndex(int displayId)
{
    // Since we now use Qt's screen enumeration (matching OBS),
    // display IDs directly correspond to monitor indices
    // Just validate and return the displayId
    QList<QScreen*> screens = QGuiApplication::screens();
    if (displayId >= 0 && displayId < screens.size()) {
        return displayId;
    }
    return -1;
}

