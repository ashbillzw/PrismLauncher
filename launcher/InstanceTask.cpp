#include "InstanceTask.h"
#include "niijima/PackError.h"
#include <QApplication>
#include <QDir>

#include "Application.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/MinecraftLoadAndCheck.h"
#include "minecraft/update/AssetUpdateTask.h"
#include "minecraft/update/FoldersTask.h"
#include "minecraft/update/LibrariesTask.h"
#include "settings/SettingsObject.h"
#include "tasks/SequentialTask.h"
#include "ui/dialogs/CustomMessageBox.h"

#include <QPushButton>

InstanceNameChange askForChangingInstanceName(QWidget* parent, const QString& oldName, const QString& newName)
{
    auto* dialog =
        CustomMessageBox::selectable(parent, QObject::tr("Change instance name"),
                                     QObject::tr("The instance's name seems to include the old version. Would you like to update it?\n\n"
                                                 "Old name: %1\n"
                                                 "New name: %2")
                                         .arg(oldName, newName),
                                     QMessageBox::Question, QMessageBox::No | QMessageBox::Yes);
    auto result = dialog->exec();

    if (result == QMessageBox::Yes) {
        return InstanceNameChange::ShouldChange;
    }
    return InstanceNameChange::ShouldKeep;
}

ShouldUpdate askIfShouldUpdate(QWidget* parent, const QString& originalVersionName)
{
    if (APPLICATION->settings()->get("SkipModpackUpdatePrompt").toBool()) {
        return ShouldUpdate::SkipUpdating;
    }

    auto* info = CustomMessageBox::selectable(
        parent, QObject::tr("Similar modpack was found!"),
        QObject::tr(
            "One or more of your instances are from this same modpack%1. Do you want to create a "
            "separate instance, or update the existing one?\n\nNOTE: Make sure you made a backup of your important instance data before "
            "updating, as worlds can be corrupted and some configuration may be lost (due to pack overrides).")
            .arg(originalVersionName),
        QMessageBox::Information, QMessageBox::Cancel);
    QAbstractButton* update = info->addButton(QObject::tr("Update existing instance"), QMessageBox::AcceptRole);
    QAbstractButton* skip = info->addButton(QObject::tr("Create new instance"), QMessageBox::ResetRole);

    info->exec();

    if (info->clickedButton() == update) {
        return ShouldUpdate::Update;
    }
    if (info->clickedButton() == skip) {
        return ShouldUpdate::SkipUpdating;
    }
    return ShouldUpdate::Cancel;
}

QString InstanceTask::name() const
{
    if (!m_modifiedName.isEmpty()) {
        return modifiedName();
    }
    if (!m_originalVersion.isEmpty()) {
        return QString("%1 %2").arg(m_originalName, m_originalVersion);
    }

    return m_originalName;
}

QString InstanceTask::originalName() const
{
    return m_originalName;
}

QString InstanceTask::modifiedName() const
{
    if (!m_modifiedName.isEmpty()) {
        return m_modifiedName;
    }
    return m_originalName;
}

QString InstanceTask::version() const
{
    return m_originalVersion;
}

void InstanceTask::setOriginalName(const QString& name, const QString& version)
{
    m_originalName = name;
    m_originalVersion = version;
}
void InstanceTask::setOverride(bool override, const QString& instanceIdToOverride)
{
    m_overrideExisting = override;
    if (!instanceIdToOverride.isEmpty()) {
        m_originalInstanceId = instanceIdToOverride;
    }
}

ShouldDeleteSaves askIfShouldDeleteSaves(QWidget* parent)
{
    auto* dialog = CustomMessageBox::selectable(parent, QObject::tr("Delete Existing Save Files"),
                                                QObject::tr("An earlier version of this mod pack installed save files.\n"
                                                            "Would you like to remove those existing saves as part of this update?"),
                                                QMessageBox::Question, QMessageBox::No | QMessageBox::Yes);
    auto result = dialog->exec();
    return result == QMessageBox::Yes ? ShouldDeleteSaves::Yes : ShouldDeleteSaves::No;
}

void InstanceTask::scheduleToDelete(QWidget* parent, const QDir& dir, const QString& path, bool checkDisabled)
{
    if (path.isEmpty()) {
        return;
    }
    if (path.startsWith("saves/")) {
        if (m_shouldDeleteSaves == ShouldDeleteSaves::NotAsked) {
            m_shouldDeleteSaves = askIfShouldDeleteSaves(parent);
        }
        if (m_shouldDeleteSaves == ShouldDeleteSaves::No) {
            return;
        }
    }
    qDebug() << "Scheduling" << path << "for removal";
    m_filesToRemove.append(dir.absoluteFilePath(path));
    if (checkDisabled) {
        if (path.endsWith(".disabled")) {  // remove it if it was enabled/disabled by user
            m_filesToRemove.append(dir.absoluteFilePath(path.chopped(9)));
        } else {
            m_filesToRemove.append(dir.absoluteFilePath(path + ".disabled"));
        }
    }
}

QString InstanceTask::installFailure(InstallFailure kind, const QString& detail) const
{
    if (!m_niijimaRelease)
        return detail;
    switch (kind) {
        case InstallFailure::Archive: return Niijima::packError(5001, detail);
        case InstallFailure::Manifest: return Niijima::packError(5002, detail);
        case InstallFailure::ReleaseUrl: return Niijima::packError(5003, detail);
        case InstallFailure::Network:
            qWarning().noquote() << "Niijima install:" << detail;
            return QStringLiteral("下载失败，请检查网络后重试");
        case InstallFailure::Disk:
            qWarning().noquote() << "Niijima install:" << detail;
            return QStringLiteral("无法读取或写入安装文件");
        case InstallFailure::Other: break;
    }
    return Niijima::packError(5004, detail);
}

void InstanceTask::downloadFiles(MinecraftInstance* inst, bool weightedProgress)
{
    if (!APPLICATION->settings()->get("DownloadGameFilesDuringInstanceCreation").toBool()) {
        emitSucceeded();
        return;
    }
    setAbortable(true);
    setAbortButtonText(tr("Skip"));
    qDebug() << "Downloading game files";

    auto updateTasks = inst->createUpdateTask();
    if (updateTasks.isEmpty()) {
        emitSucceeded();
        return;
    }
    auto task = makeShared<SequentialTask>();
    auto versionCheck = makeShared<MinecraftLoadAndCheck>(inst, Net::Mode::Online);
    task->addTask(versionCheck, weightedProgress ? 0 : 1);
    for (const auto& t : updateTasks) {
        double weight = 1;
        if (weightedProgress) {
            weight = 0;
            if (qobject_cast<LibrariesTask*>(t.get())) {
                weight = 1;
            } else if (qobject_cast<AssetUpdateTask*>(t.get())) {
                weight = 2;
            }
        }
        task->addTask(t, weight);
    }
    connect(task.get(), &Task::finished, this, [this, task] {
        if (!isRunning()) {
            return;
        }
        if (!task->wasSuccessful() && !(m_niijimaRelease && (m_skippingGameFiles || task->getState() == Task::State::AbortedByUser))) {
            CustomMessageBox::selectable(QApplication::activeWindow(), tr("Error"),
                                         installFailure(InstallFailure::Other, tr("Could not download game files: %1").arg(task->failReason())), QMessageBox::Warning)
                ->show();
        }
        emitSucceeded();
    });
    propagateFromOther(task.get());
    if (m_niijimaRelease) {
        // Keep progress and cancellation intact. The home page omits the legacy FML check.
        disconnect(task.get(), &Task::status, this, &Task::setStatus);
        auto report = [this](Task* step, const QString& text) {
            connect(step, &Task::started, this, [this, text] { setStatus(text); });
        };
        using Niijima::releaseText;
        report(versionCheck.get(), releaseText("[1/4] 检查游戏版本", "[1/4] Checking game version", "[1/4] ゲームのバージョンを確認"));
        for (const auto& step : updateTasks) {
            if (qobject_cast<FoldersTask*>(step.get()))
                report(step.get(), releaseText("[2/4] 创建游戏目录", "[2/4] Creating game folder", "[2/4] ゲームフォルダーを作成"));
            else if (qobject_cast<LibrariesTask*>(step.get()))
                report(step.get(), releaseText("[3/4] 准备游戏依赖", "[3/4] Preparing game libraries", "[3/4] ライブラリを準備"));
            else if (qobject_cast<AssetUpdateTask*>(step.get()))
                report(step.get(), releaseText("[4/4] 准备游戏资源", "[4/4] Preparing game assets", "[4/4] ゲームアセットを準備"));
        }
    }
    setDetails(tr("Downloading game files"));

    m_gameFilesTask = task;
    m_gameFilesTask->start();
}

void InstanceTask::discard()
{
    m_discarded = true;
    // Some import stages only become abortable after their worker has started.
    connect(this, &Task::abortStatusChanged, this, [this](bool available) {
        if (available && isRunning() && canAbort())
            abort();
    }, Qt::QueuedConnection);
    if (isRunning() && canAbort())
        abort();
}

bool InstanceTask::abort()
{
    if (!canAbort()) {
        return false;
    }

    if (m_gameFilesTask) {
        m_skippingGameFiles = true;
        return m_gameFilesTask->abort();
    }

    return Task::abort();
}
