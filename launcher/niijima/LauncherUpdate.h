// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "niijima/PackIndex.h"
#include "niijima/PackError.h"
#include <QTemporaryDir>

namespace Niijima {
quint64 launcherId();
QString launcherTitle();
bool confirmLauncherStartup();

class LauncherUpdate final : public Task {
public:
    explicit LauncherUpdate(PackRelease release, QObject* parent);
    bool abort() override;
private:
    void executeTask() override;
    void prepare(const QString& archive);
    PackRelease m_release;
    QTemporaryDir m_work;
    Task::Ptr m_download;
};
}
