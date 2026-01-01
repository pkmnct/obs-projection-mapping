#include "logical-display.h"

LogicalDisplay::LogicalDisplay(const DisplayConfiguration::LogicalDisplay& config, QObject* parent)
    : QObject(parent)
    , m_config(config)
{
}

void LogicalDisplay::setSceneName(const QString& sceneName)
{
    if (m_config.sceneName != sceneName) {
        m_config.sceneName = sceneName;
        emit sceneChanged(sceneName);
        emit configChanged();
    }
}

void LogicalDisplay::updateConfig(const DisplayConfiguration::LogicalDisplay& config)
{
    m_config = config;
    emit configChanged();
}

