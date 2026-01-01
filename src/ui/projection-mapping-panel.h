#pragma once

#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QListWidget>
#include <QComboBox>
#include <QSpinBox>
#include <QLabel>
#include <QGroupBox>
#include <QScrollArea>

class DisplayManager;
class ConfigManager;
class ProjectionWindowManager;
class DisplayMapperWidget;

class ProjectionMappingPanel : public QWidget {
    Q_OBJECT

public:
    explicit ProjectionMappingPanel(
        DisplayManager* displayManager,
        ConfigManager* configManager,
        ProjectionWindowManager* windowManager,
        QWidget* parent = nullptr
    );
    ~ProjectionMappingPanel();

private slots:
    void onApplyMapping();
    void onSaveConfiguration();
    void onLoadConfiguration();
    void onRefreshDisplays();
    void onAddLogicalDisplay();
    void onRemoveLogicalDisplay();
    void onLogicalDisplaySelectionChanged();
    void onDisplaysChanged();

private:
    void setupUI();
    void updateDisplayList();
    void updateLogicalDisplayList();
    void updateCurrentLogicalDisplayConfig();

    DisplayManager* m_displayManager;
    ConfigManager* m_configManager;
    ProjectionWindowManager* m_windowManager;
    
    // UI Components
    QVBoxLayout* m_mainLayout;
    QScrollArea* m_scrollArea;
    QWidget* m_scrollContent;
    
    // Display list
    QGroupBox* m_displayGroup;
    QListWidget* m_displayList;
    QPushButton* m_refreshDisplaysButton;
    
    // Logical displays
    QGroupBox* m_logicalDisplayGroup;
    QListWidget* m_logicalDisplayList;
    QPushButton* m_addLogicalDisplayButton;
    QPushButton* m_removeLogicalDisplayButton;
    
    // Current logical display config
    QGroupBox* m_configGroup;
    QLineEdit* m_logicalDisplayNameEdit;
    QComboBox* m_sceneComboBox;
    QSpinBox* m_logicalWidthSpin;
    QSpinBox* m_logicalHeightSpin;
    
    // Display mapper widget
    DisplayMapperWidget* m_displayMapper;
    
    // Actions
    QPushButton* m_applyButton;
    QPushButton* m_saveConfigButton;
    QPushButton* m_loadConfigButton;
    
    QString m_currentLogicalDisplayId;
};

