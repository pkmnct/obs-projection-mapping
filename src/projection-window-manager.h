#pragma once

#include "display-config.h"
#include "display-manager.h"
#include "config-manager.h"
#include "platform-window-utils.h"
#include "window-cropper.h"
#include <QObject>
#include <QString>
#include <QMap>
#include <memory>

struct ProjectionWindow {
    WindowHandle handle;
    QString logicalDisplayId;
    int physicalDisplayId;
    QString sceneName;
    bool isValid() const { return handle.isValid(); }
};

class ProjectionWindowManager : public QObject {
    Q_OBJECT

public:
    explicit ProjectionWindowManager(
        DisplayManager* displayManager,
        ConfigManager* configManager,
        QObject* parent = nullptr
    );
    ~ProjectionWindowManager();

    // Apply configuration - create/update projection windows
    bool applyConfiguration();
    
    // Close all projection windows
    void closeAllWindows();
    
    // Close windows for a specific logical display
    void closeWindowsForLogicalDisplay(const QString& logicalDisplayId);
    
    // Update windows when scene changes
    void updateWindowsForScene(const QString& sceneName);

signals:
    void windowsChanged();
    void windowError(const QString& error);

private:
    DisplayManager* m_displayManager;
    ConfigManager* m_configManager;
    WindowCropper m_cropper;
    
    // Track active projection windows
    QMap<QString, ProjectionWindow> m_windows; // Key: "logicalId_physicalId"
    
    // Create projection window for a physical display
    bool createProjectionWindow(const DisplayConfiguration::LogicalDisplay& logical,
                                const PhysicalDisplayMapping& physical);
    
    // Update existing projection window
    bool updateProjectionWindow(ProjectionWindow& window,
                               const DisplayConfiguration::LogicalDisplay& logical,
                               const PhysicalDisplayMapping& physical);
    
    // Get OBS scene by name
    obs_scene_t* getSceneByName(const QString& sceneName);
    
    // Get monitor index for a display ID (for OBS API)
    int getMonitorIndex(int displayId);
};

