// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QNetworkAccessManager>
#include <QString>
#include <QUrl>
#include <functional>

namespace Niijima {
QString distributionRoot(const QString& configured = {});

struct LocalTest {
    QString root = distributionRoot();
    bool verifyDownloads = true;
    QString indexUrl;
    void loadReleaseConfig(const QString& filename);
    bool enabled = false;
    bool forceMirror = false;
    bool testWarning = false;
    QString testWarningText;
    QString packs;
    QString mirror;
    QString error;

    static LocalTest load(const QString& filename);
    QUrl distributionUrl(const QUrl& url) const;
    QUrl resolve(const QUrl& url) const;
    QUrl upstream(const QUrl& url) const;
};

class LocalTestNetwork : public QNetworkAccessManager {
    Q_OBJECT
public:
    explicit LocalTestNetwork(const LocalTest& config) : m_config(config) {}

    QUrl fallback(const QUrl& requested);
    void whenConfirmed(QObject* context, std::function<void()> resume);
    void confirmFallback();

signals:
    void mirrorFallback();
    void fallbackConfirmed();

protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request, QIODevice* outgoingData) override;

private:
    LocalTest m_config;
    enum class Warning { Unshown, Waiting, Confirmed };
    Warning m_warning = Warning::Unshown;
};
}  // namespace Niijima
