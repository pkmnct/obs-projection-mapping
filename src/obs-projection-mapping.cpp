#include "obs-projection-mapping.h"
#include "display-manager.h"
#include "config-manager.h"
#include "projection-window-manager.h"
#include "ui/projection-mapping-panel.h"

ObsProjectionMapping* ObsProjectionMapping::s_instance = nullptr;

ObsProjectionMapping::ObsProjectionMapping()
{
    s_instance = this;
}

ObsProjectionMapping::~ObsProjectionMapping()
{
    shutdown();
    s_instance = nullptr;
}

ObsProjectionMapping* ObsProjectionMapping::instance()
{
    return s_instance;
}

void ObsProjectionMapping::initialize()
{
    // Initialize managers
    m_displayManager = std::make_unique<DisplayManager>();
    m_configManager = std::make_unique<ConfigManager>();
    m_windowManager = std::make_unique<ProjectionWindowManager>(
        m_displayManager.get(),
        m_configManager.get()
    );

    // Create and register GUI panel
    m_panel = new ProjectionMappingPanel(
        m_displayManager.get(),
        m_configManager.get(),
        m_windowManager.get()
    );
    
    obs_frontend_add_dock(m_panel);
}

void ObsProjectionMapping::shutdown()
{
    if (m_windowManager) {
        m_windowManager->closeAllWindows();
    }
    
    if (m_panel) {
        delete m_panel;
        m_panel = nullptr;
    }
    
    m_windowManager.reset();
    m_configManager.reset();
    m_displayManager.reset();
}

