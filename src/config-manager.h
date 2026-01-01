#pragma once

#include "display-config.h"
#include <QObject>
#include <QString>
#include <QJsonObject>
#include <memory>

class ConfigManager : public QObject {
    Q_OBJECT

public:
    explicit ConfigManager(QObject* parent = nullptr);
    ~ConfigManager();

    // Load configuration from file
    bool loadConfiguration(const QString& filePath);
    
    // Save configuration to file
    bool saveConfiguration(const QString& filePath) const;
    
    // Get current configuration
    const DisplayConfiguration& configuration() const { return m_config; }
    
    // Set configuration
    void setConfiguration(const DisplayConfiguration& config);
    
    // Get configuration directory
    static QString getConfigDirectory();
    
    // Get default configuration file path
    QString getDefaultConfigPath() const;

signals:
    void configurationChanged();

private:
    DisplayConfiguration m_config;
    
    // JSON serialization
    QJsonObject configurationToJson() const;
    bool jsonToConfiguration(const QJsonObject& json);
    
    // Validation
    bool validateConfiguration(const DisplayConfiguration& config) const;
};

