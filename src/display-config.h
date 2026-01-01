#pragma once

#include <QString>
#include <QRect>
#include <vector>

struct CropRegion {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    
    QRect toQRect() const { return QRect(x, y, width, height); }
    bool isValid() const { return width > 0 && height > 0; }
};

struct PhysicalDisplayMapping {
    int displayId = -1;
    CropRegion cropRegion;
};

struct LogicalDisplay {
    QString id;
    QString name;
    QString sceneName;
    std::vector<PhysicalDisplayMapping> physicalDisplays;
    int logicalWidth = 0;
    int logicalHeight = 0;
    
    bool isValid() const {
        return !id.isEmpty() && !physicalDisplays.empty() && 
               logicalWidth > 0 && logicalHeight > 0;
    }
};

struct DisplayConfiguration {
    QString version = "1.0";
    std::vector<LogicalDisplay> logicalDisplays;
    
    bool isValid() const {
        for (const auto& logical : logicalDisplays) {
            if (!logical.isValid()) {
                return false;
            }
        }
        return true;
    }
};

