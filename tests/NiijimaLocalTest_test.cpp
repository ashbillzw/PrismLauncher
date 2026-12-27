// SPDX-License-Identifier: GPL-3.0-only
#include <utility>
#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "niijima/LocalTest.h"
#include "niijima/PackIndex.h"
#include "niijima/MemoryPolicy.h"
#include "net/ChecksumValidator.h"
#include "net/FileSink.h"

class NiijimaLocalTestTest : public QObject {
    Q_OBJECT

private slots:
    void releaseConfig()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("niijima-release.json"));
        Niijima::LocalTest cfg;
        cfg.loadReleaseConfig(file.fileName());
        QVERIFY(cfg.verifyDownloads);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonObject{ { "verifyDownloads", false }, { "indexUrl", "https://example.org/releases.json" } }).toJson());
        file.close();
        cfg.loadReleaseConfig(file.fileName());
        QVERIFY(!cfg.enabled);
        QVERIFY(!cfg.verifyDownloads);
        QCOMPARE(cfg.indexUrl, QString("https://example.org/releases.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"verifyDownloads":"false"})");
        file.close();
        cfg.loadReleaseConfig(file.fileName());
        QVERIFY(cfg.verifyDownloads);
    }

    void memoryPolicy()
    {
        using Niijima::defaultMaxMemoryMiB;
        QCOMPARE(defaultMaxMemoryMiB(0), 4096);
        for (const auto [ram, heap] : {std::pair{3, 2}, {6, 4}, {11, 6}, {16, 8}, {24, 12},
                                       {32, 16}, {48, 20}, {64, 24}, {96, 28}, {128, 32}, {256, 32}})
            QCOMPARE(defaultMaxMemoryMiB(ram * 1024), heap * 1024);
        int previous = 0;
        for (uint64_t ram = 1024; ram <= 256 * 1024; ++ram) {
            const auto heap = defaultMaxMemoryMiB(ram);
            QVERIFY(heap >= previous);
            QVERIFY(heap <= 32 * 1024);
            QVERIFY(static_cast<uint64_t>(heap) <= ram);
            previous = heap;
        }
        QVERIFY(!Niijima::isLowMemory(16 * 1024, 14 * 1024));
        QVERIFY(Niijima::isLowMemory(12 * 1024, 12 * 1024));
        QVERIFY(Niijima::isLowMemory(16 * 1024 - 1, 15 * 1024));
        QVERIFY(!Niijima::isLowMemory(0, 15 * 1024));
        QVERIFY(Niijima::isLowMemory(0, 15 * 1024 - 1));
        QVERIFY(!Niijima::isLowMemory(0, 0));
    }

    void automaticAndManualMemory()
    {
        // An old persisted 4 GiB limit must not defeat the default automatic mode.
        for (const auto [ram, heap] : {std::pair{16, 8}, {64, 24}, {128, 32}, {256, 32}}) {
            const auto automatic = Niijima::heapMemory(true, Niijima::defaultMaxMemoryMiB(ram * 1024), 2048, 4096);
            QCOMPARE(automatic.minimumMiB, 512);
            QCOMPARE(automatic.maximumMiB, heap * 1024);
            const auto manual = Niijima::heapMemory(false, Niijima::defaultMaxMemoryMiB(ram * 1024), 2048, 4096);
            QCOMPARE(manual.minimumMiB, 2048);
            QCOMPARE(manual.maximumMiB, 4096);
        }
        const auto reversedManual = Niijima::heapMemory(false, 32768, 8192, 1024);
        QCOMPARE(reversedManual.minimumMiB, 1024);
        QCOMPARE(reversedManual.maximumMiB, 8192);
        const auto unknown = Niijima::heapMemory(true, Niijima::defaultMaxMemoryMiB(0), 8192, 16384);
        QCOMPARE(unknown.minimumMiB, 512);
        QCOMPARE(unknown.maximumMiB, 4096);
    }

    void warningKeyPresence()
    {
        QTemporaryDir temporary;
        const auto path = temporary.filePath("config.json");
        for (const auto& json : {QByteArray("{}"), QByteArray("{\"testWarning\":true}"),
                                 QByteArray("{\"testWarning\":false}"), QByteArray("{\"testWarning\":null}")}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(json);
            file.close();
            const auto config = Niijima::LocalTest::load(path);
            QCOMPARE(config.testWarning, json.contains("testWarning"));
            QVERIFY(config.testWarningText.isEmpty());
        }
    }

    void warningEmptyTextIsDisabled()
    {
        QTemporaryDir temporary;
        const auto path = temporary.filePath("config.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"testWarning\":\"\"}");
        file.close();
        const auto config = Niijima::LocalTest::load(path);
        QVERIFY(!config.testWarning);
        QVERIFY(config.testWarningText.isEmpty());
    }
    void warningCustomText()
    {
        QTemporaryDir temporary;
        const auto path = temporary.filePath("config.json");
        const QString text = QStringLiteral("这是一条测试警告。\n第二行");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonObject{{"testWarning", text}}).toJson());
        file.close();
        const auto config = Niijima::LocalTest::load(path);
        QVERIFY(config.testWarning);
        QCOMPARE(config.testWarningText, text);
    }

    void configurableDistributionRoot()
    {
        Niijima::LocalTest config;
        config.root = Niijima::distributionRoot("https://mirror.example/custom");
        QCOMPARE(config.root, QString("https://mirror.example/custom/"));
        QCOMPARE(Niijima::distributionRoot("file:///tmp"), Niijima::distributionRoot());
        const QUrl payload("https://mc.ashbill.com/launcher/niijima-mirror/files/game.jar");
        const QUrl rebased(config.root + "niijima-mirror/files/game.jar");
        QCOMPARE(config.resolve(payload), rebased);
        QCOMPARE(config.resolve(QUrl("https://mc1.ashbill.com:25572/synology-root/minecraft/niijima-launcher/niijima-mirror/files/game.jar")), rebased);
        const QUrl outside("https://mc.ashbill.com/v3/index.html");
        QCOMPARE(config.resolve(outside), outside);
        auto nested = config;
        nested.root = Niijima::distributionRoot("https://mc.ashbill.com/launcher/testing/");
        QCOMPARE(nested.resolve(nested.resolve(payload)), nested.resolve(payload));
        config.enabled = true;
        config.mirror = QDir::tempPath();
        QCOMPARE(config.resolve(payload), QUrl::fromLocalFile(QDir(config.mirror).filePath("files/game.jar")));
    }

    void missingAndInvalidConfig()
    {
        QTemporaryDir temporary;
        const auto path = temporary.filePath("config.json");
        QVERIFY(!Niijima::LocalTest::load(path).enabled);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{}");
        file.close();
        const auto config = Niijima::LocalTest::load(path);
        QVERIFY(config.enabled);
        QVERIFY(!config.error.isEmpty());
    }

    void mirrorFallbackPolicy()
    {
        QTemporaryDir root;
        QVERIFY(QDir(root.path()).mkpath("packs"));
        QFile index(root.filePath("packs/latest.json"));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.close();
        QFile file(root.filePath("test.json"));
        auto load = [&](QJsonValue force) {
            QJsonObject json{{"packs", "packs"}, {"mirror", "missing"}, {"force-mirror", force}};
            if (!file.open(QIODevice::WriteOnly))
                qFatal("Cannot write fixture");
            file.write(QJsonDocument(json).toJson());
            file.close();
            return Niijima::LocalTest::load(file.fileName());
        };
        const QUrl mirror(Niijima::distributionRoot() + "niijima-mirror/");
        const auto fabric = mirror.resolved(QUrl("meta/v1/net.fabricmc.fabric-loader/index.json"));
        for (const auto& value : { QJsonValue(QJsonValue::Undefined), QJsonValue(false) }) {
            auto config = load(value);
            QVERIFY(config.error.isEmpty());
            QVERIFY(!config.forceMirror);
            QCOMPARE(config.upstream(fabric), QUrl("https://meta.prismlauncher.org/v1/net.fabricmc.fabric-loader/index.json"));
            QCOMPARE(config.upstream(mirror.resolved(QUrl("meta/v1/net.minecraft/1.21.1.json"))),
                     QUrl("https://meta.prismlauncher.org/v1/net.minecraft/1.21.1.json"));
            QCOMPARE(config.upstream(mirror.resolved(QUrl("assets/ab/abc"))), QUrl("https://resources.download.minecraft.net/ab/abc"));
            QCOMPARE(config.upstream(mirror.resolved(QUrl("files/libraries.minecraft.net/a.jar"))), QUrl("https://libraries.minecraft.net/a.jar"));
            QVERIFY(config.upstream(mirror.resolved(QUrl("files/unknown.example/a.jar"))).isEmpty());
            QVERIFY(config.upstream(QUrl(config.root + "packs/latest.json")).isEmpty());
            QVERIFY(config.upstream(QUrl("https://example.org/niijima-mirror/meta/v1/index.json")).isEmpty());
            Niijima::LocalTestNetwork network(config);
            int warnings = 0;
            connect(&network, &Niijima::LocalTestNetwork::mirrorFallback, this, [&] { ++warnings; });
            QVERIFY(network.fallback(QUrl(config.root + "packs/latest.json")).isEmpty());
            QCOMPARE(warnings, 0);
            int downloads = 0;
            QVERIFY(!network.fallback(fabric).isEmpty());
            network.whenConfirmed(this, [&] { ++downloads; });
            QVERIFY(!network.fallback(mirror.resolved(QUrl("assets/ab/abc"))).isEmpty());
            network.whenConfirmed(this, [&] { ++downloads; });
            {
                QObject cancelled;
                network.whenConfirmed(&cancelled, [&] { ++downloads; });
            }
            QCOMPARE(warnings, 1);
            QCOMPARE(downloads, 0);
            network.confirmFallback();
            QCOMPARE(downloads, 2);
            QVERIFY(!network.fallback(fabric).isEmpty());
            network.whenConfirmed(this, [&] { ++downloads; });
            QCOMPARE(downloads, 3);
            QCOMPARE(warnings, 1);
        }
        auto strict = load(true);
        QVERIFY(strict.forceMirror);
        QVERIFY(!strict.error.isEmpty());
        strict.error.clear();
        QVERIFY(strict.upstream(fabric).isEmpty());
        QVERIFY(!load(QStringLiteral("false")).error.isEmpty());
        QVERIFY(Niijima::LocalTest().upstream(fabric).isEmpty());
    }

    void localRequestsKeepChecksumValidation()
    {
        QTemporaryDir temporary;
        QDir root(temporary.path());
        QVERIFY(root.mkpath("mirror/meta/v1"));
        QVERIFY(root.mkpath("mirror/assets"));
        QVERIFY(root.mkpath("mirror/files"));
        QVERIFY(root.mkpath("packs"));
        for (const auto& name : { "packs/pack.zip", "packs/latest.json", "mirror/meta/v1/index.json", "mirror/files/test.bin" }) {
            QFile file(root.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("test payload");
        }
        QFile configFile(root.filePath("config.json"));
        QVERIFY(configFile.open(QIODevice::WriteOnly));
        configFile.write(QJsonDocument(QJsonObject{ { "packs", "packs" }, { "mirror", "mirror" } }).toJson());
        configFile.close();
        const auto config = Niijima::LocalTest::load(configFile.fileName());
        QVERIFY2(config.error.isEmpty(), qPrintable(config.error));
        QCOMPARE(config.packs, root.filePath("packs"));
        const QUrl url(Niijima::distributionRoot() + "niijima-mirror/files/test.bin");
        QVERIFY(config.resolve(url).isLocalFile());
        const QUrl unrelated("https://example.org/file");
        QCOMPARE(config.resolve(unrelated), unrelated);
        QCOMPARE(Niijima::LocalTest().resolve(url), url);

        Niijima::LocalTestNetwork network(config);
        const QUrl indexUrl(Niijima::distributionRoot() + "packs/latest.json");
        QFile index(root.filePath("packs/latest.json"));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(R"({"21":{"version":"1.6.test0003","file":"pack.zip"}})");
        index.close();
        const std::unique_ptr<QNetworkReply> indexReply(network.get(QNetworkRequest(indexUrl)));
        QTRY_VERIFY_WITH_TIMEOUT(indexReply->isFinished(), 5000);
        QCOMPARE(indexReply->error(), QNetworkReply::NoError);
        // Exactly the production parser, with the production URL for relative ZIP resolution.
        const auto release = Niijima::parsePackIndex(indexReply->readAll(), indexUrl);
        QVERIFY(release.has_value());
        QCOMPARE(release->id, quint64(21));
        QCOMPARE(release->packUrl, QUrl(Niijima::distributionRoot() + "packs/pack.zip"));
        const std::unique_ptr<QNetworkReply> packReply(network.get(QNetworkRequest(release->packUrl)));
        QTRY_VERIFY_WITH_TIMEOUT(packReply->isFinished(), 5000);
        QCOMPARE(packReply->error(), QNetworkReply::NoError);
        QCOMPARE(packReply->readAll(), QByteArray("test payload"));
        for (const bool validHash : { true, false }) {
            const auto target = root.filePath(validHash ? "good.bin" : "bad.bin");
            QNetworkRequest request(url);
            Net::FileSink sink(target);
            sink.addValidator(new Net::ChecksumValidator(
                QCryptographicHash::Sha256, QCryptographicHash::hash(validHash ? "test payload" : "wrong", QCryptographicHash::Sha256)));
            QVERIFY(sink.init(request).has_value());
            const std::unique_ptr<QNetworkReply> reply(network.get(request));
            QTRY_VERIFY_WITH_TIMEOUT(reply->isFinished(), 5000);
            QCOMPARE(reply->error(), QNetworkReply::NoError);
            QVERIFY(reply->url().isLocalFile());
            QVERIFY(sink.write(reply->readAll()).has_value());
            QCOMPARE(sink.finalize(*reply).has_value(), validHash);
            if (!validHash)
                sink.abort();
            QCOMPARE(QFile::exists(target), validHash);
        }
        const std::unique_ptr<QNetworkReply> missing(network.get(QNetworkRequest(QUrl(Niijima::distributionRoot() + "niijima-mirror/files/missing.bin"))));
        QTRY_VERIFY_WITH_TIMEOUT(missing->isFinished(), 5000);
        QVERIFY(missing->error() != QNetworkReply::NoError);
        QVERIFY(missing->url().isLocalFile());
        const std::unique_ptr<QNetworkReply> missingPack(network.get(QNetworkRequest(QUrl(Niijima::distributionRoot() + "packs/missing.zip"))));
        QTRY_VERIFY_WITH_TIMEOUT(missingPack->isFinished(), 5000);
        QVERIFY(missingPack->error() != QNetworkReply::NoError);
        QVERIFY(missingPack->url().isLocalFile());
        auto invalid = config;
        invalid.error = "invalid local configuration";
        QVERIFY(invalid.resolve(indexUrl).isLocalFile());
    }
};

QTEST_GUILESS_MAIN(NiijimaLocalTestTest)
#include "NiijimaLocalTest_test.moc"
