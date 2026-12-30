// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QDialog>
#include <QString>
#include <functional>
#include <optional>
#include "niijima/OptionsMigration.h"
class QMessageBox;
class QLabel;
class QComboBox;
class QCheckBox;
class QPushButton;
class QFrame;

class QVBoxLayout;
class HomePanelDialog : public QDialog {
public:
    HomePanelDialog(QWidget* home, const QString& title, int width);
    QVBoxLayout* form;
protected:
    QLabel* m_title;
};
QMessageBox* makeInstallExitPrompt(QWidget* home);
std::optional<QString> requestHomeChannelCode(QWidget* home);
void showHomeChannelError(QWidget* home, const QString& reason);

class SettingsObject;
class QTextEdit;
class InstancePathDialog final : public HomePanelDialog {
public:
    static InstancePathDialog* createIfNeeded(QWidget* home, SettingsObject* settings);
    void selectDirectory(const QString& path);
    void accept() override;

private:
    InstancePathDialog(QWidget* home, SettingsObject* settings);
    SettingsObject* m_settings;
    QTextEdit* m_path;
    QString m_directory;
};

class MigrationDialog final : public HomePanelDialog {
public:
    MigrationDialog(QWidget* home, QString targetGameDir, Niijima::MigrationSource automatic, QString version, std::function<bool()> busy);
private:
    void chooseItems(const Niijima::MigrationSource& source);
    void updateSelection();
    void apply();
    void finishMigration(const QSet<QString>& selected, const QByteArray& baseline);
    void selectFolder();
    QString m_target;
    Niijima::MigrationSource m_source;
    QJsonArray m_files;
    QList<QCheckBox*> m_items;
    std::function<bool()> m_busy;
    QLabel* m_error;
    QLabel* m_autoVersion;
    QComboBox* m_versions;
    QPushButton *m_manualButton, *m_autoButton, *m_confirm;
};

QFrame* migrationOffer(QWidget* home, int top, std::function<void()> confirmed);
