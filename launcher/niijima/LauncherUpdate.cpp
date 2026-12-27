// SPDX-License-Identifier: GPL-3.0-only
#include "LauncherUpdate.h"
#include "Application.h"
#include "niijima/PackError.h"
#include "niijima/ReleaseDownload.h"
#include "settings/SettingsObject.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

namespace Niijima {
static QJsonObject versionInfo()
{
    static const auto info = [] {
        QFile file(":/niijima/version.json");
        if (!file.open(QIODevice::ReadOnly))
            return QJsonObject{};
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    return info;
}

quint64 launcherId()
{
    return parsePackId(versionInfo().value("id").toString()).value_or(0);
}

QString releaseText(const char* zh, const char* en, const char* ja)
{
    const auto language = APPLICATION_DYN ? APPLICATION->settings()->get("Language").toString() : QStringLiteral("zh");
    return QString::fromUtf8(language.startsWith("ja") ? ja : language.startsWith("en") ? en : zh);
}

QString launcherTitle()
{
    return releaseText("新岛启动器 v%1", "Niijima Launcher v%1", "新島ランチャー v%1").arg(versionInfo().value("version").toString());
}

bool confirmLauncherStartup()
{
    const auto state = qEnvironmentVariable("NIIJIMA_UPDATE_STATE");
    qunsetenv("NIIJIMA_UPDATE_STATE");
    if (state == "rollback")
        return false;
    if (QRegularExpression(QStringLiteral("\\A\\.niijima-update-[A-Za-z0-9]{6}\\z")).match(state).hasMatch()) {
        QSaveFile ready(QCoreApplication::applicationDirPath() + "/" + state + "/ready");
        const auto id = QByteArray::number(launcherId());
        if (!ready.open(QIODevice::WriteOnly) || ready.write(id) != id.size() || !ready.commit())
            qWarning() << "Could not confirm launcher startup" << ready.errorString();
    }
    return true;
}

LauncherUpdate::LauncherUpdate(PackRelease release, QObject* parent)
    : m_release(std::move(release)), m_work(QCoreApplication::applicationDirPath() + "/.niijima-update-XXXXXX")
{
    setParent(parent);
    setAbortable(true);
}

void LauncherUpdate::executeTask()
{
    const auto script = m_work.filePath("update.ps1");
    if (!m_work.isValid() || !QFile::copy(":/niijima/update.ps1", script) ||
        !QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        emitFailed(releaseText("无法读取或写入安装文件", "Cannot read or write installation files.", "インストールファイルを読み書きできません。"));
        return;
    }
    const auto url = APPLICATION->localTest().resolve(m_release.packUrl);
    const auto path = m_release.sha256.isEmpty() ? m_work.filePath("launcher.zip")
        : QDir::current().filePath("cache/niijima/" + QString::fromLatin1(m_release.sha256.toHex()) + ".zip");
    auto download = makeShared<ReleaseDownload>(url, m_release.sha256, path);
    connect(download.get(), &Task::progress, this, &Task::setProgress);
    connect(download.get(), &Task::aborted, this, &LauncherUpdate::emitAborted);
    connect(download.get(), &Task::failed, this, &LauncherUpdate::emitFailed);
    connect(download.get(), &Task::succeeded, this, [this, file = download.get()] { prepare(file->path()); });
    m_download = download;
    download->start();
}

bool LauncherUpdate::abort()
{
    return m_download && m_download->isRunning() ? m_download->abort() : Task::abort();
}

void LauncherUpdate::prepare(const QString& archive)
{
    setAbortable(false);
    QProcess helper;
    helper.setProgram(qEnvironmentVariable("SystemRoot") + "/System32/WindowsPowerShell/v1.0/powershell.exe");
    helper.setWorkingDirectory(QCoreApplication::applicationDirPath());
    helper.setArguments({ "-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-ExecutionPolicy", "RemoteSigned",
                          "-File", QDir::toNativeSeparators(m_work.filePath("update.ps1")),
                          "-ParentId", QString::number(QCoreApplication::applicationPid()),
                          "-Archive", archive, "-DataDir", QDir::currentPath(), "-Version", QString::number(m_release.id) });
    if (!m_release.sha256.isEmpty()) {
        auto args = helper.arguments();
        args << "-Digest" << QString::fromLatin1(m_release.sha256.toHex());
        helper.setArguments(args);
    }
    if (!helper.startDetached()) {
        emitFailed(packError(5006, helper.errorString()));
        return;
    }
    // Never exit just because the helper process started. Wait for validated staging.
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this, timer, remaining = 600]() mutable {
        if (--remaining <= 0 || QFile::exists(m_work.filePath("failed"))) {
            timer->stop();
            emitFailed(packError(5006, QStringLiteral("Launcher update preparation failed or timed out")));
        } else if (QFile::exists(m_work.filePath("prepared"))) {
            timer->stop();
            QFile apply(m_work.filePath("apply"));
            if (!APPLICATION->updatesAreAllowed() || !apply.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                emitFailed(packError(5006, QStringLiteral("Cannot hand off launcher update")));
                return;
            }
            apply.close();
            m_work.setAutoRemove(false);
            emitSucceeded();
            QCoreApplication::quit();
        }
    });
    timer->start(150);
}
}
