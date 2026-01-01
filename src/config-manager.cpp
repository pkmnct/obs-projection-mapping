#include "config-manager.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDir>
#include <QStandardPaths>
#include <QDebug>

ConfigManager::ConfigManager(QObject* parent)
    : QObject(parent)
{
}

ConfigManager::~ConfigManager()
{
}

QString ConfigManager::getConfigDirectory()
{
    QString configDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    configDir += "/obs-projection-mapping";
    
    QDir dir;
    if (!dir.exists(configDir)) {
        dir.mkpath(configDir);
    }
    
    return configDir;
}

QString ConfigManager::getDefaultConfigPath() const
{
    return getConfigDirectory() + "/default.json";
}

bool ConfigManager::loadConfiguration(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "Failed to open configuration file:" << filePath;
        return false;
    }
    
    QByteArray data = file.readAll();
    file.close();
    
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(data, &error);
    
    if (error.error != QJsonParseError::NoError) {
        qWarning() << "JSON parse error:" << error.errorString();
        return false;
    }
    
    if (!doc.isObject()) {
        qWarning() << "Configuration file is not a valid JSON object";
        return false;
    }
    
    if (!jsonToConfiguration(doc.object())) {
        qWarning() << "Failed to parse configuration";
        return false;
    }
    
    if (!validateConfiguration(m_config)) {
        qWarning() << "Configuration validation failed";
        return false;
    }
    
    emit configurationChanged();
    return true;
}

bool ConfigManager::saveConfiguration(const QString& filePath) const
{
    if (!validateConfiguration(m_config)) {
        qWarning() << "Cannot save invalid configuration";
        return false;
    }
    
    QJsonObject json = configurationToJson();
    QJsonDocument doc(json);
    
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "Failed to open configuration file for writing:" << filePath;
        return false;
    }
    
    file.write(doc.toJson(QJsonDocument::Indented));
    file.close();
    
    return true;
}

void ConfigManager::setConfiguration(const DisplayConfiguration& config)
{
    if (!validateConfiguration(config)) {
        qWarning() << "Invalid configuration, not setting";
        return;
    }
    
    m_config = config;
    emit configurationChanged();
}

QJsonObject ConfigManager::configurationToJson() const
{
    QJsonObject root;
    root["version"] = m_config.version;
    
    QJsonArray logicalDisplaysArray;
    for (const auto& logical : m_config.logicalDisplays) {
        QJsonObject logicalObj;
        logicalObj["id"] = logical.id;
        logicalObj["name"] = logical.name;
        logicalObj["scene"] = logical.sceneName;
        logicalObj["logicalResolution"] = QJsonObject{
            {"width", logical.logicalWidth},
            {"height", logical.logicalHeight}
        };
        
        QJsonArray physicalDisplaysArray;
        for (const auto& physical : logical.physicalDisplays) {
            QJsonObject physicalObj;
            physicalObj["displayId"] = physical.displayId;
            physicalObj["cropRegion"] = QJsonObject{
                {"x", physical.cropRegion.x},
                {"y", physical.cropRegion.y},
                {"width", physical.cropRegion.width},
                {"height", physical.cropRegion.height}
            };
            physicalDisplaysArray.append(physicalObj);
        }
        logicalObj["physicalDisplays"] = physicalDisplaysArray;
        logicalDisplaysArray.append(logicalObj);
    }
    
    root["logicalDisplays"] = logicalDisplaysArray;
    return root;
}

bool ConfigManager::jsonToConfiguration(const QJsonObject& json)
{
    DisplayConfiguration config;
    
    if (json.contains("version") && json["version"].isString()) {
        config.version = json["version"].toString();
    }
    
    if (!json.contains("logicalDisplays") || !json["logicalDisplays"].isArray()) {
        return false;
    }
    
    QJsonArray logicalDisplaysArray = json["logicalDisplays"].toArray();
    for (const QJsonValue& value : logicalDisplaysArray) {
        if (!value.isObject()) {
            continue;
        }
        
        QJsonObject logicalObj = value.toObject();
        DisplayConfiguration::LogicalDisplay logical;
        
        if (logicalObj.contains("id") && logicalObj["id"].isString()) {
            logical.id = logicalObj["id"].toString();
        }
        if (logicalObj.contains("name") && logicalObj["name"].isString()) {
            logical.name = logicalObj["name"].toString();
        }
        if (logicalObj.contains("scene") && logicalObj["scene"].isString()) {
            logical.sceneName = logicalObj["scene"].toString();
        }
        
        if (logicalObj.contains("logicalResolution") && logicalObj["logicalResolution"].isObject()) {
            QJsonObject resObj = logicalObj["logicalResolution"].toObject();
            logical.logicalWidth = resObj["width"].toInt();
            logical.logicalHeight = resObj["height"].toInt();
        }
        
        if (logicalObj.contains("physicalDisplays") && logicalObj["physicalDisplays"].isArray()) {
            QJsonArray physicalArray = logicalObj["physicalDisplays"].toArray();
            for (const QJsonValue& physValue : physicalArray) {
                if (!physValue.isObject()) {
                    continue;
                }
                
                QJsonObject physObj = physValue.toObject();
                PhysicalDisplayMapping mapping;
                
                if (physObj.contains("displayId") && physObj["displayId"].isDouble()) {
                    mapping.displayId = physObj["displayId"].toInt();
                }
                
                if (physObj.contains("cropRegion") && physObj["cropRegion"].isObject()) {
                    QJsonObject cropObj = physObj["cropRegion"].toObject();
                    mapping.cropRegion.x = cropObj["x"].toInt();
                    mapping.cropRegion.y = cropObj["y"].toInt();
                    mapping.cropRegion.width = cropObj["width"].toInt();
                    mapping.cropRegion.height = cropObj["height"].toInt();
                }
                
                logical.physicalDisplays.push_back(mapping);
            }
        }
        
        config.logicalDisplays.push_back(logical);
    }
    
    m_config = config;
    return true;
}

bool ConfigManager::validateConfiguration(const DisplayConfiguration& config) const
{
    if (config.version.isEmpty()) {
        return false;
    }
    
    for (const auto& logical : config.logicalDisplays) {
        if (!logical.isValid()) {
            return false;
        }
        
        // Check that all physical display IDs are unique within this logical display
        std::vector<int> displayIds;
        for (const auto& physical : logical.physicalDisplays) {
            if (physical.displayId < 0) {
                return false;
            }
            if (std::find(displayIds.begin(), displayIds.end(), physical.displayId) != displayIds.end()) {
                return false; // Duplicate display ID
            }
            displayIds.push_back(physical.displayId);
            
            if (!physical.cropRegion.isValid()) {
                return false;
            }
        }
    }
    
    return true;
}

