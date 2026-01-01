#pragma once

#include <QDialog>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

class ConfigDialog : public QDialog {
    Q_OBJECT

public:
    explicit ConfigDialog(QWidget* parent = nullptr);
    ~ConfigDialog();

    QString selectedConfig() const;

private slots:
    void onLoad();
    void onCancel();

private:
    QListWidget* m_configList;
    QPushButton* m_loadButton;
    QPushButton* m_cancelButton;
    QString m_selectedConfig;
};

