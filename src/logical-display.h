#pragma once

#include "display-config.h"
#include <QObject>
#include <memory>

class LogicalDisplay : public QObject {
    Q_OBJECT

public:
    explicit LogicalDisplay(const DisplayConfiguration::LogicalDisplay& config, QObject* parent = nullptr);
    ~LogicalDisplay() = default;

    QString id() const { return m_config.id; }
    QString name() const { return m_config.name; }
    QString sceneName() const { return m_config.sceneName; }
    void setSceneName(const QString& sceneName);
    
    int logicalWidth() const { return m_config.logicalWidth; }
    int logicalHeight() const { return m_config.logicalHeight; }
    
    const std::vector<PhysicalDisplayMapping>& physicalDisplays() const {
        return m_config.physicalDisplays;
    }
    
    const DisplayConfiguration::LogicalDisplay& config() const { return m_config; }
    void updateConfig(const DisplayConfiguration::LogicalDisplay& config);

signals:
    void sceneChanged(const QString& sceneName);
    void configChanged();

private:
    DisplayConfiguration::LogicalDisplay m_config;
};

