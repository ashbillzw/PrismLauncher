// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tasks/Task.h"
#include <QUrl>

namespace Niijima {
class ReleaseDownload final : public Task {
public:
    ReleaseDownload(QUrl url, QByteArray sha256, QString destination);
    bool abort() override;
    QString path() const { return m_path; }

private:
    void executeTask() override;
    void verify(bool cached);
    void download();
    QUrl m_url;
    QByteArray m_digest;
    QString m_path;
    Task::Ptr m_job;
};
}
