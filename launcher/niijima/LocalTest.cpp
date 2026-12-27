// SPDX-License-Identifier: GPL-3.0-only
#include "niijima/PackError.h"
#include "LocalTest.h"
#include "BuildConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>

namespace Niijima {
QString distributionRoot(const QString& configured)
{
    const QUrl url(configured.trimmed(), QUrl::StrictMode);
    if (url.scheme() != "https" || !url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return QStringLiteral("https://mc.ashbill.com/launcher/");
    return url.toString(QUrl::StripTrailingSlash | QUrl::FullyEncoded) + '/';
}

QUrl LocalTest::distributionUrl(const QUrl& url) const
{
    // Published component metadata and older caches contain absolute download URLs.
    static const QByteArray official = distributionRoot().toLatin1();
    static const QByteArray previous = "https://mc1.ashbill.com:25572/synology-root/minecraft/niijima-launcher/";
    const QByteArray encoded = url.toEncoded();
    const QByteArray target = root.toLatin1();
    for (const auto* prefix : { &official, &previous }) {
        if (encoded.startsWith(*prefix)) {
            if (target.size() >= prefix->size() && encoded.startsWith(target))
                return url;
            return QUrl::fromEncoded(target + encoded.mid(prefix->size()));
        }
    }
    return url;
}

void LocalTest::loadReleaseConfig(const QString& filename)
{
    QFile file(filename);
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "Cannot read release configuration:" << filename;
        return;
    }
    const auto object = QJsonDocument::fromJson(file.readAll()).object();
    if (object.contains("verifyDownloads") && !object.value("verifyDownloads").isBool())
        qWarning() << "Invalid verifyDownloads, keeping verification enabled";
    verifyDownloads = object.value("verifyDownloads").toBool(true);
    indexUrl = object.value("indexUrl").toString().trimmed();
}

LocalTest LocalTest::load(const QString& filename)
{
    LocalTest config;
    if (!QFileInfo::exists(filename))
        return config;
    config.enabled = true;
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "Cannot open local test config:" << filename << file.errorString();
        config.error = QStringLiteral("无法读取本地测试配置，或配置不正确。");
        return config;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject()) {
        config.error = packError(2002, QStringLiteral("Invalid local test JSON object in %1: %2").arg(filename, parseError.errorString()));
        return config;
    }
    const auto object = document.object();
    const auto force = object.value("force-mirror");
    if (!force.isUndefined() && !force.isBool()) {
        config.error = packError(2002, QStringLiteral("Invalid force-mirror in %1").arg(filename));
        return config;
    }
    config.forceMirror = force.toBool(false);
    const auto warning = object.value("testWarning");
    config.testWarningText = warning.toString();
    config.testWarning = object.contains("testWarning") && (!warning.isString() || !config.testWarningText.isEmpty());
    const QDir directory = QFileInfo(filename).absoluteDir();
    config.packs = directory.absoluteFilePath(object.value("packs").toString());
    if (!object.value("mirror").toString().isEmpty())
        config.mirror = directory.absoluteFilePath(object.value("mirror").toString());
    if (object.value("packs").toString().isEmpty() || (config.forceMirror && config.mirror.isEmpty()) ||
        !QFileInfo(QDir(config.packs).filePath("latest.json")).isFile() ||
        (config.forceMirror && (!QFileInfo(QDir(config.mirror).filePath("meta/v1/index.json")).isFile() ||
                                !QDir(config.mirror).exists("assets") || !QDir(config.mirror).exists("files")))) {
        qWarning() << "Invalid local test paths in" << filename << "packs:" << config.packs << "mirror:" << config.mirror;
        config.error = QStringLiteral("无法读取本地测试配置，或配置不正确。");
    }
    return config;
}

QUrl LocalTest::resolve(const QUrl& requested) const
{
    const QUrl url = distributionUrl(requested);
    if (!enabled)
        return url;
    const QUrl base(root);
    if (url.scheme() != base.scheme() || url.authority() != base.authority() || !url.path().startsWith(base.path()))
        return url;
    // An invalid local setup must fail locally, not silently contact the production distribution.
    if (!error.isEmpty())
        return QUrl(QStringLiteral("file:"));
    const QString relative = url.path().mid(base.path().size());
    if (QDir::isAbsolutePath(relative) || relative.contains('\\') || relative.split('/').contains(".."))
        return QUrl(QStringLiteral("file:"));
    if (relative.startsWith("packs/"))
        return QUrl::fromLocalFile(QDir(packs).absoluteFilePath(relative.mid(6)));
    if (!mirror.isEmpty() && relative.startsWith("niijima-mirror/"))
        return QUrl::fromLocalFile(QDir(mirror).absoluteFilePath(relative.mid(15)));
    return url;
}

QUrl LocalTest::upstream(const QUrl& requested) const
{
    if (!enabled || forceMirror || !error.isEmpty() || requested.hasQuery() || requested.hasFragment())
        return {};
    const auto url = distributionUrl(requested);
    const QUrl base(root + "niijima-mirror/");
    if (!base.isParentOf(url) || !resolve(url).isLocalFile())
        return {};
    const auto path = url.path().mid(base.path().size());
    if (path.startsWith("meta/v1/") || path.startsWith("assets/")) {
        const bool meta = path.startsWith("meta/v1/");
        QUrl source(meta ? BuildConfig.META_URL : BuildConfig.DEFAULT_RESOURCE_BASE);
        source.setPath(source.path() + path.mid(meta ? 8 : 7));
        return source;
    }
    // The mirror builder preserves the HTTPS host and path, except for the pinned Temurin archive.
    if (path == "files/adoptium/temurin17/OpenJDK17U-jdk_x64_windows_hotspot_17.0.20.1_1.zip")
        return QUrl("https://github.com/adoptium/temurin17-binaries/releases/download/jdk-17.0.20.1%2B1/" + path.section('/', -1));
    if (!path.startsWith("files/"))
        return {};
    static const QStringList hosts{ "build.lwjgl.org", "files.prismlauncher.org", "github.com", "libraries.minecraft.net",
                                    "maven.minecraftforge.net", "piston-data.mojang.com", "piston-meta.mojang.com" };
    const auto host = path.section('/', 1, 1);
    if (!hosts.contains(host))
        return {};
    QUrl source("https://" + host);
    source.setPath("/" + path.section('/', 2));
    return source;
}

QUrl LocalTestNetwork::fallback(const QUrl& requested)
{
    auto source = m_config.upstream(requested);
    if (!source.isEmpty()) {
        qWarning() << "Using upstream for unavailable local mirror resource:" << source;
        if (m_warning == Warning::Unshown) {
            m_warning = Warning::Waiting;
            emit mirrorFallback();
        }
    }
    return source;
}

void LocalTestNetwork::whenConfirmed(QObject* context, std::function<void()> resume)
{
    if (m_warning == Warning::Confirmed)
        resume();
    else
        connect(this, &LocalTestNetwork::fallbackConfirmed, context, std::move(resume), Qt::SingleShotConnection);
}

void LocalTestNetwork::confirmFallback()
{
    if (m_warning != Warning::Waiting)
        return;
    m_warning = Warning::Confirmed;
    emit fallbackConfirmed();
}

QNetworkReply* LocalTestNetwork::createRequest(Operation operation, const QNetworkRequest& request, QIODevice* outgoingData)
{
    auto local = request;
    if (operation == GetOperation || operation == HeadOperation)
        local.setUrl(m_config.resolve(request.url()));
    return QNetworkAccessManager::createRequest(operation, local, outgoingData);
}
}  // namespace Niijima
