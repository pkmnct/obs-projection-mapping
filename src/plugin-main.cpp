#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include "obs-projection-mapping.h"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-projection-mapping", "en-US")

MODULE_EXPORT const char* obs_module_name(void)
{
    return "Projection Mapping";
}

MODULE_EXPORT const char* obs_module_description(void)
{
    return "Advanced projection mapping with automatic window management";
}

MODULE_EXPORT const char* obs_module_author(void)
{
    return "Your Name";
}

bool obs_module_load(void)
{
    blog(LOG_INFO, "[Projection Mapping] Loading plugin...");
    
    // Ensure QApplication exists (OBS should have one, but check)
    if (!qApp) {
        blog(LOG_ERROR, "[Projection Mapping] QApplication not found!");
        return false;
    }
    
    // Create and initialize the main plugin instance
    auto* plugin = new ObsProjectionMapping();
    plugin->initialize();
    
    blog(LOG_INFO, "[Projection Mapping] Plugin loaded successfully");
    return true;
}

void obs_module_unload(void)
{
    blog(LOG_INFO, "[Projection Mapping] Unloading plugin...");
    
    auto* plugin = ObsProjectionMapping::instance();
    if (plugin) {
        plugin->shutdown();
        delete plugin;
    }
    
    blog(LOG_INFO, "[Projection Mapping] Plugin unloaded");
}

