#include "projection-mapping-panel.h"
#include "display-mapper-widget.h"
#include "display-manager.h"
#include "config-manager.h"
#include "projection-window-manager.h"
#include <obs-frontend-api.h>
#include <obs-scene.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QMessageBox>
#include <QFileDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QDebug>
#include <algorithm>

ProjectionMappingPanel::ProjectionMappingPanel(
    DisplayManager* displayManager,
    ConfigManager* configManager,
    ProjectionWindowManager* windowManager,
    QWidget* parent)
    : QWidget(parent)
    , m_displayManager(displayManager)
    , m_configManager(configManager)
    , m_windowManager(windowManager)
{
    setupUI();
    updateDisplayList();
    updateLogicalDisplayList();
    
    connect(m_displayManager, &DisplayManager::displaysChanged,
            this, &ProjectionMappingPanel::onDisplaysChanged);
}

ProjectionMappingPanel::~ProjectionMappingPanel()
{
}

void ProjectionMappingPanel::setupUI()
{
    m_mainLayout = new QVBoxLayout(this);
    m_mainLayout->setSpacing(10);
    
    // Display list section
    m_displayGroup = new QGroupBox("Physical Displays", this);
    QVBoxLayout* displayLayout = new QVBoxLayout(m_displayGroup);
    
    m_displayList = new QListWidget(this);
    m_refreshDisplaysButton = new QPushButton("Refresh Displays", this);
    connect(m_refreshDisplaysButton, &QPushButton::clicked,
            this, &ProjectionMappingPanel::onRefreshDisplays);
    
    displayLayout->addWidget(m_displayList);
    displayLayout->addWidget(m_refreshDisplaysButton);
    m_mainLayout->addWidget(m_displayGroup);
    
    // Logical displays section
    m_logicalDisplayGroup = new QGroupBox("Logical Displays", this);
    QVBoxLayout* logicalLayout = new QVBoxLayout(m_logicalDisplayGroup);
    
    QHBoxLayout* logicalButtonsLayout = new QHBoxLayout();
    m_addLogicalDisplayButton = new QPushButton("Add Logical Display", this);
    m_removeLogicalDisplayButton = new QPushButton("Remove Selected", this);
    logicalButtonsLayout->addWidget(m_addLogicalDisplayButton);
    logicalButtonsLayout->addWidget(m_removeLogicalDisplayButton);
    logicalButtonsLayout->addStretch();
    
    m_logicalDisplayList = new QListWidget(this);
    connect(m_logicalDisplayList, &QListWidget::itemSelectionChanged,
            this, &ProjectionMappingPanel::onLogicalDisplaySelectionChanged);
    connect(m_addLogicalDisplayButton, &QPushButton::clicked,
            this, &ProjectionMappingPanel::onAddLogicalDisplay);
    connect(m_removeLogicalDisplayButton, &QPushButton::clicked,
            this, &ProjectionMappingPanel::onRemoveLogicalDisplay);
    
    logicalLayout->addLayout(logicalButtonsLayout);
    logicalLayout->addWidget(m_logicalDisplayList);
    m_mainLayout->addWidget(m_logicalDisplayGroup);
    
    // Configuration section
    m_configGroup = new QGroupBox("Current Logical Display Configuration", this);
    QFormLayout* configLayout = new QFormLayout(m_configGroup);
    
    m_logicalDisplayNameEdit = new QLineEdit(this);
    m_logicalDisplayNameEdit->setPlaceholderText("Enter display name");
    configLayout->addRow("Name:", m_logicalDisplayNameEdit);
    
    m_sceneComboBox = new QComboBox(this);
    // Populate with OBS scenes
    struct obs_frontend_source_list scenes = {};
    obs_frontend_get_scenes(&scenes);
    for (size_t i = 0; i < scenes.sources.num; i++) {
        obs_source_t* source = scenes.sources.array[i];
        const char* name = obs_source_get_name(source);
        m_sceneComboBox->addItem(QString::fromUtf8(name));
    }
    obs_frontend_source_list_free(&scenes);
    configLayout->addRow("Scene:", m_sceneComboBox);
    
    m_logicalWidthSpin = new QSpinBox(this);
    m_logicalWidthSpin->setMinimum(1);
    m_logicalWidthSpin->setMaximum(10000);
    m_logicalWidthSpin->setValue(1920);
    configLayout->addRow("Logical Width:", m_logicalWidthSpin);
    
    m_logicalHeightSpin = new QSpinBox(this);
    m_logicalHeightSpin->setMinimum(1);
    m_logicalHeightSpin->setMaximum(10000);
    m_logicalHeightSpin->setValue(1080);
    configLayout->addRow("Logical Height:", m_logicalHeightSpin);
    
    m_mainLayout->addWidget(m_configGroup);
    
    // Display mapper widget
    m_displayMapper = new DisplayMapperWidget(m_displayManager, this);
    m_mainLayout->addWidget(m_displayMapper);
    
    // Action buttons
    QHBoxLayout* actionLayout = new QHBoxLayout();
    m_applyButton = new QPushButton("Apply Mapping", this);
    m_applyButton->setStyleSheet("QPushButton { background-color: #4CAF50; color: white; font-weight: bold; padding: 8px; }");
    connect(m_applyButton, &QPushButton::clicked,
            this, &ProjectionMappingPanel::onApplyMapping);
    
    m_saveConfigButton = new QPushButton("Save Configuration", this);
    connect(m_saveConfigButton, &QPushButton::clicked,
            this, &ProjectionMappingPanel::onSaveConfiguration);
    
    m_loadConfigButton = new QPushButton("Load Configuration", this);
    connect(m_loadConfigButton, &QPushButton::clicked,
            this, &ProjectionMappingPanel::onLoadConfiguration);
    
    actionLayout->addWidget(m_applyButton);
    actionLayout->addWidget(m_saveConfigButton);
    actionLayout->addWidget(m_loadConfigButton);
    actionLayout->addStretch();
    
    m_mainLayout->addLayout(actionLayout);
    m_mainLayout->addStretch();
}

void ProjectionMappingPanel::updateDisplayList()
{
    m_displayList->clear();
    
    const auto& displays = m_displayManager->displays();
    for (const auto& display : displays) {
        QString text = QString("Display %1: %2x%3 @ (%4, %5)")
            .arg(display.id)
            .arg(display.width)
            .arg(display.height)
            .arg(display.x)
            .arg(display.y);
        
        if (display.primary == 1) {
            text += " [Primary]";
        }
        
        if (!display.name.isEmpty()) {
            text += QString(" - %1").arg(display.name);
        }
        
        QListWidgetItem* item = new QListWidgetItem(text, m_displayList);
        item->setData(Qt::UserRole, display.id);
    }
}

void ProjectionMappingPanel::updateLogicalDisplayList()
{
    m_logicalDisplayList->clear();
    
    const DisplayConfiguration& config = m_configManager->configuration();
    for (const auto& logical : config.logicalDisplays) {
        QListWidgetItem* item = new QListWidgetItem(logical.name, m_logicalDisplayList);
        item->setData(Qt::UserRole, logical.id);
    }
}

void ProjectionMappingPanel::updateCurrentLogicalDisplayConfig()
{
    if (m_currentLogicalDisplayId.isEmpty()) {
        m_configGroup->setEnabled(false);
        return;
    }
    
    m_configGroup->setEnabled(true);
    
    const DisplayConfiguration& config = m_configManager->configuration();
    for (const auto& logical : config.logicalDisplays) {
        if (logical.id == m_currentLogicalDisplayId) {
            m_logicalDisplayNameEdit->setText(logical.name);
            m_logicalWidthSpin->setValue(logical.logicalWidth);
            m_logicalHeightSpin->setValue(logical.logicalHeight);
            
            // Set scene combo box
            int index = m_sceneComboBox->findText(logical.sceneName);
            if (index >= 0) {
                m_sceneComboBox->setCurrentIndex(index);
            }
            
            // Update display mapper with physical displays
            m_displayMapper->setLogicalDisplay(logical);
            break;
        }
    }
}

void ProjectionMappingPanel::onApplyMapping()
{
    if (!m_windowManager) {
        QMessageBox::warning(this, "Error", "Window manager not available");
        return;
    }
    
    // Save current configuration first
    DisplayConfiguration config = m_configManager->configuration();
    
    // Update current logical display if selected
    if (!m_currentLogicalDisplayId.isEmpty()) {
        for (auto& logical : config.logicalDisplays) {
            if (logical.id == m_currentLogicalDisplayId) {
                logical.name = m_logicalDisplayNameEdit->text();
                logical.sceneName = m_sceneComboBox->currentText();
                logical.logicalWidth = m_logicalWidthSpin->value();
                logical.logicalHeight = m_logicalHeightSpin->value();
                
                // Get physical displays from mapper
                logical.physicalDisplays = m_displayMapper->getPhysicalDisplays();
                break;
            }
        }
    }
    
    m_configManager->setConfiguration(config);
    
    // Apply mapping
    if (m_windowManager->applyConfiguration()) {
        QMessageBox::information(this, "Success", "Projection mapping applied successfully!");
    } else {
        QMessageBox::warning(this, "Error", "Failed to apply projection mapping. Check console for details.");
    }
}

void ProjectionMappingPanel::onSaveConfiguration()
{
    QString filePath = QFileDialog::getSaveFileName(
        this,
        "Save Configuration",
        m_configManager->getDefaultConfigPath(),
        "JSON Files (*.json)"
    );
    
    if (!filePath.isEmpty()) {
        if (m_configManager->saveConfiguration(filePath)) {
            QMessageBox::information(this, "Success", "Configuration saved successfully!");
        } else {
            QMessageBox::warning(this, "Error", "Failed to save configuration.");
        }
    }
}

void ProjectionMappingPanel::onLoadConfiguration()
{
    QString filePath = QFileDialog::getOpenFileName(
        this,
        "Load Configuration",
        m_configManager->getConfigDirectory(),
        "JSON Files (*.json)"
    );
    
    if (!filePath.isEmpty()) {
        if (m_configManager->loadConfiguration(filePath)) {
            updateLogicalDisplayList();
            QMessageBox::information(this, "Success", "Configuration loaded successfully!");
        } else {
            QMessageBox::warning(this, "Error", "Failed to load configuration.");
        }
    }
}

void ProjectionMappingPanel::onRefreshDisplays()
{
    m_displayManager->refreshDisplays();
    updateDisplayList();
}

void ProjectionMappingPanel::onAddLogicalDisplay()
{
    DisplayConfiguration config = m_configManager->configuration();
    
    DisplayConfiguration::LogicalDisplay logical;
    logical.id = QString("logical_%1").arg(config.logicalDisplays.size() + 1);
    logical.name = QString("Logical Display %1").arg(config.logicalDisplays.size() + 1);
    logical.sceneName = m_sceneComboBox->count() > 0 ? m_sceneComboBox->itemText(0) : "";
    logical.logicalWidth = 1920;
    logical.logicalHeight = 1080;
    
    config.logicalDisplays.push_back(logical);
    m_configManager->setConfiguration(config);
    
    updateLogicalDisplayList();
    
    // Select the new display
    for (int i = 0; i < m_logicalDisplayList->count(); ++i) {
        QListWidgetItem* item = m_logicalDisplayList->item(i);
        if (item->data(Qt::UserRole).toString() == logical.id) {
            m_logicalDisplayList->setCurrentItem(item);
            break;
        }
    }
}

void ProjectionMappingPanel::onRemoveLogicalDisplay()
{
    QList<QListWidgetItem*> selected = m_logicalDisplayList->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    
    QString idToRemove = selected.first()->data(Qt::UserRole).toString();
    
    DisplayConfiguration config = m_configManager->configuration();
    config.logicalDisplays.erase(
        std::remove_if(config.logicalDisplays.begin(), config.logicalDisplays.end(),
            [&idToRemove](const DisplayConfiguration::LogicalDisplay& logical) {
                return logical.id == idToRemove;
            }),
        config.logicalDisplays.end()
    );
    
    m_configManager->setConfiguration(config);
    updateLogicalDisplayList();
    m_currentLogicalDisplayId.clear();
    updateCurrentLogicalDisplayConfig();
}

void ProjectionMappingPanel::onLogicalDisplaySelectionChanged()
{
    QList<QListWidgetItem*> selected = m_logicalDisplayList->selectedItems();
    if (selected.isEmpty()) {
        m_currentLogicalDisplayId.clear();
        updateCurrentLogicalDisplayConfig();
        return;
    }
    
    m_currentLogicalDisplayId = selected.first()->data(Qt::UserRole).toString();
    updateCurrentLogicalDisplayConfig();
}

void ProjectionMappingPanel::onDisplaysChanged()
{
    updateDisplayList();
}

