#include <QTest>

#include <modplatform/modrinth/ModrinthAPI.h>

class ModrinthUrlTest : public QObject {
    Q_OBJECT

   private slots:
    void trustedPackDownloads()
    {
        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://cdn.modrinth.com/file")));
        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://mediafilez.forgecdn.net/file")));
        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://edge.forgecdn.net/file")));
        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://mc.ashbill.com/file")));
        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://mc1.ashbill.com:25572/file")));

        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://other.ashbill.com/file")));
        QVERIFY(ModrinthAPI::isTrustedPackDownload(QUrl("https://cdn.test.ashbill.com/file")));

        QVERIFY(!ModrinthAPI::isTrustedPackDownload(QUrl("http://edge.forgecdn.net/file")));
        QVERIFY(!ModrinthAPI::isTrustedPackDownload(QUrl("http://mc.ashbill.com/file")));
        QVERIFY(!ModrinthAPI::isTrustedPackDownload(QUrl("https://ashbill.com/file")));
        QVERIFY(!ModrinthAPI::isTrustedPackDownload(QUrl("https://fakeashbill.com/file")));
        QVERIFY(!ModrinthAPI::isTrustedPackDownload(QUrl("https://mc1.ashbill.com.example.org/file")));
        QVERIFY(!ModrinthAPI::isTrustedPackDownload(QUrl("https://cdn.modrinth.com@example.org/file")));
    }

    void parseModpackLink_data()
    {
        QTest::addColumn<QString>("link");
        QTest::addColumn<QString>("slug");

        QTest::newRow("official") << "modrinth://modpack/fabulously-optimized"
                                  << "fabulously-optimized";
        QTest::newRow("trailing slash") << "modrinth://modpack/fabulously-optimized/"
                                        << "fabulously-optimized";
        QTest::newRow("case insensitive host") << "modrinth://MODPACK/fo"
                                               << "fo";
    }

    void parseModpackLink()
    {
        QFETCH(QString, link);
        QFETCH(QString, slug);

        QCOMPARE(ModrinthAPI::getModpackIdFromUrl(QUrl(link)), slug);
    }

    void rejectInvalidLinks_data()
    {
        QTest::addColumn<QString>("link");

        QTest::newRow("wrong scheme") << "https://modrinth.com/modpack/fabulously-optimized";
        QTest::newRow("missing slug") << "modrinth://modpack/";
        QTest::newRow("unsupported resource") << "modrinth://mod/sodium";
        QTest::newRow("extra path") << "modrinth://modpack/fabulously-optimized/version/latest";
    }

    void rejectInvalidLinks()
    {
        QFETCH(QString, link);

        QVERIFY(ModrinthAPI::getModpackIdFromUrl(QUrl(link)).isEmpty());
    }
};

QTEST_GUILESS_MAIN(ModrinthUrlTest)

#include "ModrinthUrl_test.moc"
