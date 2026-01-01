#include "display-mapper-widget.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QListWidget>
#include <QComboBox>
#include <QSpinBox>
#include <QPushButton>
#include <QLabel>
#include <QDebug>
#include <algorithm>

DisplayMapperWidget::DisplayMapperWidget(DisplayManager* displayManager, QWidget* parent)
    : QWidget(parent)
    , m_displayManager(displayManager)
{
    setupUI();
}

DisplayMapperWidget::~DisplayMapperWidget()
{
}

void DisplayMapperWidget::setupUI()
{
    QVBoxLayout* layout = new QVBoxLayout(this);
    
    QGroupBox* group = new QGroupBox("Physical Display Mappings", this);
    QVBoxLayout* groupLayout = new QVBoxLayout(group);
    
    m_physicalDisplayList = new QListWidget(this);
    connect(m_physicalDisplayList, &QListWidget::itemSelectionChanged,
            this, &DisplayMapperWidget::onPhysicalDisplaySelectionChanged);
    groupLayout->addWidget(m_physicalDisplayList);
    
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    m_addButton = new QPushButton("Add Display", this);
    m_removeButton = new QPushButton("Remove Selected", this);
    buttonLayout->addWidget(m_addButton);
    buttonLayout->addWidget(m_removeButton);
    buttonLayout->addStretch();
    groupLayout->addLayout(buttonLayout);
    
    connect(m_addButton, &QPushButton::clicked, this, &DisplayMapperWidget::onAddPhysicalDisplay);
    connect(m_removeButton, &QPushButton::clicked, this, &DisplayMapperWidget::onRemovePhysicalDisplay);
    
    // Crop region editor
    QGroupBox* cropGroup = new QGroupBox("Crop Region", this);
    QFormLayout* cropLayout = new QFormLayout(cropGroup);
    
    m_displayComboBox = new QComboBox(this);
    cropLayout->addRow("Display:", m_displayComboBox);
    
    m_cropXSpin = new QSpinBox(this);
    m_cropXSpin->setMinimum(0);
    m_cropXSpin->setMaximum(10000);
    cropLayout->addRow("X:", m_cropXSpin);
    
    m_cropYSpin = new QSpinBox(this);
    m_cropYSpin->setMinimum(0);
    m_cropYSpin->setMaximum(10000);
    cropLayout->addRow("Y:", m_cropYSpin);
    
    m_cropWidthSpin = new QSpinBox(this);
    m_cropWidthSpin->setMinimum(1);
    m_cropWidthSpin->setMaximum(10000);
    cropLayout->addRow("Width:", m_cropWidthSpin);
    
    m_cropHeightSpin = new QSpinBox(this);
    m_cropHeightSpin->setMinimum(1);
    m_cropHeightSpin->setMaximum(10000);
    cropLayout->addRow("Height:", m_cropHeightSpin);
    
    connect(m_cropXSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &DisplayMapperWidget::onCropRegionChanged);
    connect(m_cropYSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &DisplayMapperWidget::onCropRegionChanged);
    connect(m_cropWidthSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &DisplayMapperWidget::onCropRegionChanged);
    connect(m_cropHeightSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &DisplayMapperWidget::onCropRegionChanged);
    
    groupLayout->addWidget(cropGroup);
    layout->addWidget(group);
}

void DisplayMapperWidget::setLogicalDisplay(const DisplayConfiguration::LogicalDisplay& logical)
{
    m_currentLogical = logical;
    m_physicalMappings.clear();
    
    // Populate mappings
    for (const auto& physical : logical.physicalDisplays) {
        QString key = QString::number(physical.displayId);
        m_physicalMappings[key] = physical;
    }
    
    // Update display combo box
    m_displayComboBox->clear();
    const auto& displays = m_displayManager->displays();
    for (const auto& display : displays) {
        QString text = QString("Display %1: %2x%3").arg(display.id).arg(display.width).arg(display.height);
        m_displayComboBox->addItem(text, display.id);
    }
    
    updatePhysicalDisplayList();
}

std::vector<PhysicalDisplayMapping> DisplayMapperWidget::getPhysicalDisplays() const
{
    std::vector<PhysicalDisplayMapping> result;
    for (const auto& mapping : m_physicalMappings) {
        result.push_back(mapping);
    }
    return result;
}

void DisplayMapperWidget::updatePhysicalDisplayList()
{
    m_physicalDisplayList->clear();
    
    for (const auto& mapping : m_physicalMappings) {
        const auto& display = m_displayManager->getDisplay(mapping.displayId);
        QString text = QString("Display %1: Crop (%2, %3) %4x%5")
            .arg(mapping.displayId)
            .arg(mapping.cropRegion.x)
            .arg(mapping.cropRegion.y)
            .arg(mapping.cropRegion.width)
            .arg(mapping.cropRegion.height);
        
        QListWidgetItem* item = new QListWidgetItem(text, m_physicalDisplayList);
        item->setData(Qt::UserRole, mapping.displayId);
    }
}

void DisplayMapperWidget::onAddPhysicalDisplay()
{
    if (m_displayComboBox->count() == 0) {
        return;
    }
    
    int displayId = m_displayComboBox->currentData().toInt();
    QString key = QString::number(displayId);
    
    if (m_physicalMappings.contains(key)) {
        return; // Already added
    }
    
    PhysicalDisplayMapping mapping;
    mapping.displayId = displayId;
    mapping.cropRegion.x = 0;
    mapping.cropRegion.y = 0;
    
    const auto& display = m_displayManager->getDisplay(displayId);
    if (display.isValid()) {
        mapping.cropRegion.width = display.width;
        mapping.cropRegion.height = display.height;
    } else {
        mapping.cropRegion.width = 1920;
        mapping.cropRegion.height = 1080;
    }
    
    m_physicalMappings[key] = mapping;
    updatePhysicalDisplayList();
}

void DisplayMapperWidget::onRemovePhysicalDisplay()
{
    QList<QListWidgetItem*> selected = m_physicalDisplayList->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    
    int displayId = selected.first()->data(Qt::UserRole).toInt();
    QString key = QString::number(displayId);
    m_physicalMappings.remove(key);
    updatePhysicalDisplayList();
}

void DisplayMapperWidget::onCropRegionChanged()
{
    QList<QListWidgetItem*> selected = m_physicalDisplayList->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    
    int displayId = selected.first()->data(Qt::UserRole).toInt();
    QString key = QString::number(displayId);
    
    if (m_physicalMappings.contains(key)) {
        m_physicalMappings[key].cropRegion.x = m_cropXSpin->value();
        m_physicalMappings[key].cropRegion.y = m_cropYSpin->value();
        m_physicalMappings[key].cropRegion.width = m_cropWidthSpin->value();
        m_physicalMappings[key].cropRegion.height = m_cropHeightSpin->value();
        
        updatePhysicalDisplayList();
    }
}

void DisplayMapperWidget::onPhysicalDisplaySelectionChanged()
{
    QList<QListWidgetItem*> selected = m_physicalDisplayList->selectedItems();
    if (selected.isEmpty()) {
        m_cropXSpin->setEnabled(false);
        m_cropYSpin->setEnabled(false);
        m_cropWidthSpin->setEnabled(false);
        m_cropHeightSpin->setEnabled(false);
        return;
    }
    
    int displayId = selected.first()->data(Qt::UserRole).toInt();
    QString key = QString::number(displayId);
    
    if (m_physicalMappings.contains(key)) {
        const auto& mapping = m_physicalMappings[key];
        
        // Disable signals temporarily to avoid triggering onCropRegionChanged
        m_cropXSpin->blockSignals(true);
        m_cropYSpin->blockSignals(true);
        m_cropWidthSpin->blockSignals(true);
        m_cropHeightSpin->blockSignals(true);
        
        m_cropXSpin->setValue(mapping.cropRegion.x);
        m_cropYSpin->setValue(mapping.cropRegion.y);
        m_cropWidthSpin->setValue(mapping.cropRegion.width);
        m_cropHeightSpin->setValue(mapping.cropRegion.height);
        
        m_cropXSpin->setEnabled(true);
        m_cropYSpin->setEnabled(true);
        m_cropWidthSpin->setEnabled(true);
        m_cropHeightSpin->setEnabled(true);
        
        m_cropXSpin->blockSignals(false);
        m_cropYSpin->blockSignals(false);
        m_cropWidthSpin->blockSignals(false);
        m_cropHeightSpin->blockSignals(false);
    }
}

