// SPDX-License-Identifier: GPL-3.0-only
#include "ReleaseDownload.h"
#include "Application.h"
#include "net/NetJob.h"
#include "niijima/PackError.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>

namespace Niijima {
ReleaseDownload::ReleaseDownload(QUrl url, QByteArray sha256, QString destination)
    : m_url(std::move(url)), m_digest(std::move(sha256)), m_path(std::move(destination))
{
    setAbortable(true);
}

void ReleaseDownload::executeTask()
{
    if (m_url.isLocalFile()) {
        m_path = m_url.toLocalFile();
        verify(false);
    } else if (!m_digest.isEmpty() && QFileInfo(m_path).isFile()) {
        verify(true);
    } else {
        download();
    }
}

void ReleaseDownload::verify(bool cached)
{
    if (m_digest.isEmpty()) {
        emitSucceeded();
        return;
    }
    auto* watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cached] {
        watcher->deleteLater();
        if (!isRunning())
            return;
        const auto actual = watcher->result();
        if (actual == m_digest) {
            emitSucceeded();
        } else if (cached) {
            // Do not send conditional headers for a corrupt cache entry.
            download();
        } else if (actual.isEmpty()) {
            emitFailed(releaseText("无法读取或写入安装文件", "Cannot read or write installation files.", "インストールファイルを読み書きできません。"));
        } else {
            emitFailed(packError(5005, QStringLiteral("SHA-256 mismatch: %1").arg(m_path)));
        }
    });
    watcher->setFuture(QtConcurrent::run([path = m_path] {
        QFile file(path);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result() : QByteArray{};
    }));
}

void ReleaseDownload::download()
{
    auto job = makeShared<NetJob>(QStringLiteral("Niijima::ReleaseDownload"), APPLICATION->network());
    job->setAskRetry(false);
    auto request = Net::Request::makeFile(m_url, m_path);
    job->addNetAction(request);
    connect(job.get(), &Task::progress, this, &Task::setProgress);
    connect(job.get(), &Task::progressFraction, this, &Task::setProgressFraction);
    connect(job.get(), &Task::stepProgress, this, &ReleaseDownload::propagateStepProgress);
    connect(job.get(), &Task::succeeded, this, [this] { verify(false); });
    connect(job.get(), &Task::aborted, this, &ReleaseDownload::emitAborted);
    connect(job.get(), &Task::failed, this, [this, request](const QString& reason) {
        qWarning() << "Release download:" << reason;
        if (releaseHttpError(request->replyStatusCode()))
            emitFailed(packError(5003, reason));
        else if (request->error() == QNetworkReply::NoError)
            emitFailed(releaseText("无法读取或写入安装文件", "Cannot read or write installation files.", "インストールファイルを読み書きできません。"));
        else
            emitFailed(releaseText("下载失败，请检查网络后重试", "Download failed. Check your connection and try again.", "ダウンロードできませんでした。接続を確認して再試行してください。"));
    });
    m_job = job;
    job->start();
}

bool ReleaseDownload::abort()
{
    return m_job && m_job->isRunning() ? m_job->abort() : Task::abort();
}
}
