#pragma once

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QObject>
#include <memory>

class DisplayManager;
class ConfigManager;
class ProjectionWindowManager;
class ProjectionMappingPanel;

class ObsProjectionMapping : public QObject {
    Q_OBJECT

public:
    ObsProjectionMapping();
    ~ObsProjectionMapping();

    static ObsProjectionMapping* instance();

    DisplayManager* displayManager() const { return m_displayManager.get(); }
    ConfigManager* configManager() const { return m_configManager.get(); }
    ProjectionWindowManager* windowManager() const { return m_windowManager.get(); }

    void initialize();
    void shutdown();

private:
    static ObsProjectionMapping* s_instance;

    std::unique_ptr<DisplayManager> m_displayManager;
    std::unique_ptr<ConfigManager> m_configManager;
    std::unique_ptr<ProjectionWindowManager> m_windowManager;
    ProjectionMappingPanel* m_panel = nullptr;
};

