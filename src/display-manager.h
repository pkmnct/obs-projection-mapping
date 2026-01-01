#pragma once

#include <QObject>
#include <QRect>
#include <QString>
#include <vector>
#include <memory>

struct PhysicalDisplay {
    int id = -1;
    QString name;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int primary = 0; // 0 = not primary, 1 = primary
    QString adapterName; // GPU/adapter name
    
    bool isValid() const { return id >= 0 && width > 0 && height > 0; }
    
    // Get display bounds as QRect
    QRect bounds() const { return QRect(x, y, width, height); }
};

Q_DECLARE_METATYPE(PhysicalDisplay)

class DisplayManager : public QObject {
    Q_OBJECT

public:
    explicit DisplayManager(QObject* parent = nullptr);
    ~DisplayManager();

    // Enumerate all physical displays
    void refreshDisplays();
    
    // Get list of all displays
    const std::vector<PhysicalDisplay>& displays() const { return m_displays; }
    
    // Get display by ID
    PhysicalDisplay getDisplay(int displayId) const;
    
    // Get primary display
    PhysicalDisplay getPrimaryDisplay() const;
    
    // Get display count
    int displayCount() const { return static_cast<int>(m_displays.size()); }

signals:
    void displaysChanged();

private:
    std::vector<PhysicalDisplay> m_displays;
    
    // Cross-platform implementation using Qt (matches OBS behavior)
    void enumerateDisplaysQt();
};

