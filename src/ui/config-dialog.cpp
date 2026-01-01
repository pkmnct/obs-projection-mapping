#include "config-dialog.h"
#include <QDir>
#include <QFileInfo>
#include <QFileInfoList>
#include <QHBoxLayout>
#include <QVBoxLayout>

ConfigDialog::ConfigDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle("Load Configuration");
    setModal(true);
    
    QVBoxLayout* layout = new QVBoxLayout(this);
    
    m_configList = new QListWidget(this);
    layout->addWidget(m_configList);
    
    // Populate with available config files
    // This is a simplified implementation
    // In a real scenario, you'd scan a config directory
    
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    m_loadButton = new QPushButton("Load", this);
    m_cancelButton = new QPushButton("Cancel", this);
    buttonLayout->addStretch();
    buttonLayout->addWidget(m_loadButton);
    buttonLayout->addWidget(m_cancelButton);
    layout->addLayout(buttonLayout);
    
    connect(m_loadButton, &QPushButton::clicked, this, &ConfigDialog::onLoad);
    connect(m_cancelButton, &QPushButton::clicked, this, &ConfigDialog::onCancel);
}

ConfigDialog::~ConfigDialog()
{
}

QString ConfigDialog::selectedConfig() const
{
    return m_selectedConfig;
}

void ConfigDialog::onLoad()
{
    QListWidgetItem* item = m_configList->currentItem();
    if (item) {
        m_selectedConfig = item->data(Qt::UserRole).toString();
        accept();
    }
}

void ConfigDialog::onCancel()
{
    reject();
}

