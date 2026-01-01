#pragma once

#include "display-config.h"
#include "display-manager.h"
#include <QWidget>
#include <QList>
#include <QMap>

class DisplayMapperWidget : public QWidget {
    Q_OBJECT

public:
    explicit DisplayMapperWidget(DisplayManager* displayManager, QWidget* parent = nullptr);
    ~DisplayMapperWidget();

    void setLogicalDisplay(const DisplayConfiguration::LogicalDisplay& logical);
    std::vector<PhysicalDisplayMapping> getPhysicalDisplays() const;

private slots:
    void onAddPhysicalDisplay();
    void onRemovePhysicalDisplay();
    void onCropRegionChanged();
    void onPhysicalDisplaySelectionChanged();

private:
    void setupUI();
    void updatePhysicalDisplayList();

    DisplayManager* m_displayManager;
    DisplayConfiguration::LogicalDisplay m_currentLogical;
    
    QListWidget* m_physicalDisplayList;
    QComboBox* m_displayComboBox;
    QSpinBox* m_cropXSpin;
    QSpinBox* m_cropYSpin;
    QSpinBox* m_cropWidthSpin;
    QSpinBox* m_cropHeightSpin;
    QPushButton* m_addButton;
    QPushButton* m_removeButton;
    
    QMap<QString, PhysicalDisplayMapping> m_physicalMappings;
};

