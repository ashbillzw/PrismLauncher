// SPDX-License-Identifier: GPL-3.0-only
#include <QAbstractButton>
#include <QApplication>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QTextEdit>
#include <QTemporaryDir>
#include "settings/INISettingsObject.h"
#include "settings/Setting.h"
#include "InstanceList.h"
#include <QMessageBox>
#include <QPushButton>
#include <QSignalSpy>
#include <QPainter>
#include <QPointer>
#include <QPauseAnimation>
#include <QTimer>
#include <QTest>
#include "ui/dialogs/MigrationDialog.h"
#include "niijima/HomeLaunchState.h"
#include "niijima/TestInstall.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

class HomePanelDialogTest : public QObject {
    Q_OBJECT
    class RoundedHome : public QWidget {
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(Qt::white);
            painter.drawRoundedRect(rect(), 14, 14);
        }
    };

private slots:
    void instancePathPrompt()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto config = root.filePath("launcher.cfg");
        const auto old = root.filePath("old");
        const auto selected = root.filePath("new");
        const auto extra = root.filePath("extra");
        QVERIFY(QDir().mkpath(old + "/existing"));
        QVERIFY(QDir().mkpath(selected));
        QVERIFY(QDir().mkpath(extra));
        QFile marker(old + "/existing/instance.cfg");
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.close();

        QWidget home;
        home.resize(960, 600);
        auto registerSettings = [](INISettingsObject& settings) {
            settings.registerSetting("InstanceDir", "instances");
            settings.registerSetting("AdditionalInstanceDirs", QStringList{});
            settings.registerSetting("NiijimaInstancePathPromptShown", false);
        };
        {
            INISettingsObject settings(config);
            registerSettings(settings);
            settings.set("InstanceDir", old);
            settings.set("AdditionalInstanceDirs", QStringList{extra, selected});
            auto* prompt = InstancePathDialog::createIfNeeded(&home, &settings);
            QVERIFY(prompt);
            prompt->open();
            QCOMPARE(prompt->windowTitle(), QStringLiteral("请设定实例下载路径"));
            prompt->selectDirectory(selected);
            prompt->selectDirectory({});  // Native picker cancelled; keep the last selection.
            QCOMPARE(settings.get("InstanceDir").toString(), old);
            QTest::keyClick(prompt, Qt::Key_Escape);
            QCOMPARE(prompt->result(), int(QDialog::Rejected));
            QCOMPARE(settings.get("InstanceDir").toString(), old);
            QVERIFY(!InstancePathDialog::createIfNeeded(&home, &settings));
        }
        {
            INISettingsObject settings(config);
            registerSettings(settings);
            QVERIFY(!InstancePathDialog::createIfNeeded(&home, &settings));
            settings.set("NiijimaInstancePathPromptShown", false);
            InstanceList instances(&settings, {old, extra, selected});
            // Exercise the real directory watchers and staging without loading Minecraft or an account.
            disconnect(&instances, &InstanceList::instancesChanged, &instances, &InstanceList::loadList);
            for (const auto* key : {"InstanceDir", "AdditionalInstanceDirs"})
                connect(settings.getSetting(key).get(), &Setting::SettingChanged, &instances, &InstanceList::on_InstFolderChanged);
            QSignalSpy changed(&instances, &InstanceList::instancesChanged);
            QSignalSpy removed(&instances, &QAbstractItemModel::rowsRemoved);
            auto* prompt = InstancePathDialog::createIfNeeded(&home, &settings);
            QVERIFY(prompt);
            prompt->open();
            prompt->selectDirectory(selected);
            prompt->selectDirectory({});
            QTest::keyClick(prompt, Qt::Key_Return);
            QCOMPARE(prompt->result(), int(QDialog::Accepted));
            QCOMPARE(changed.count(), 1);
            QCOMPARE(removed.count(), 0);
            QCOMPARE(instances.instanceDirs(), (QStringList{QDir(selected).canonicalPath(), QDir(old).canonicalPath(), QDir(extra).canonicalPath()}));
            const auto staging = instances.getStagedInstancePath({});
            QVERIFY(staging.startsWith(QDir(selected).canonicalPath() + "/.tmp/"));
        }
        INISettingsObject saved(config);
        registerSettings(saved);
        QCOMPARE(saved.get("InstanceDir").toString(), selected);
        QCOMPARE(saved.get("AdditionalInstanceDirs").toStringList(), (QStringList{old, extra}));
        QVERIFY(!InstancePathDialog::createIfNeeded(&home, &saved));
        QVERIFY(marker.exists());
        QVERIFY(!QFile::exists(selected + "/existing/instance.cfg"));
    }

    void keepDefaultInstancePath()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        INISettingsObject settings(root.filePath("launcher.cfg"));
        settings.registerSetting("InstanceDir", "instances");
        settings.registerSetting("AdditionalInstanceDirs", QStringList{});
        settings.registerSetting("NiijimaInstancePathPromptShown", false);
        QWidget home;
        home.resize(960, 600);
        auto* prompt = InstancePathDialog::createIfNeeded(&home, &settings);
        QVERIFY(prompt);
        prompt->open();
        auto* path = prompt->findChild<QTextEdit*>("instancePath");
        QVERIFY(path);
        QVERIFY(path->toPlainText().contains(QDir::toNativeSeparators(QDir("instances").absolutePath())));
        const auto initialHeight = path->height();
        prompt->selectDirectory(root.filePath(QString(180, 'a')));
        QTRY_VERIFY(path->height() > initialHeight);
        prompt->selectDirectory("instances");
        prompt->accept();
        QCOMPARE(settings.get("InstanceDir").toString(), QStringLiteral("instances"));
        QVERIFY(settings.get("AdditionalInstanceDirs").toStringList().isEmpty());
        QVERIFY(!InstancePathDialog::createIfNeeded(&home, &settings));
    }

    void unattendedWindows()
    {
        auto steps = QJsonDocument::fromJson(R"([
            {"op":"waitScreen","screen":"random_video","stableMs":12000},
            {"op":"c19Opening"},{"op":"screenshot"},
            {"op":"createWorld","seed":42},{"op":"waitWorld"},
            {"op":"c06Storage","timeout":100}
        ])").array();
        QJsonObject plan{{"run","fixture"},{"resident",false},{"heapMiB",6144},{"steps",steps}};
        const auto check = [&](const QJsonArray& sheets, int expected) {
            plan.insert("windows", sheets);
            QCOMPARE(Niijima::automationDemoSeconds(plan), expected);
        };
        QJsonObject keys{{"case","C06"},{"timeoutSec",60}};
        QJsonObject opening{{"case","C19"},{"timeoutSec",1800}};
        check({keys}, 60);
        check({opening, keys}, 1860);
        check({keys, keys}, 0);
        check({opening}, 0);
        for (const int invalid : {59, 1801}) {
            keys.insert("timeoutSec", invalid);
            check({keys}, 0);
        }
        keys.insert("timeoutSec", 1800);
        check({keys}, 1800);
        auto combined = steps;
        combined.append(QJsonObject{{"op","c24Door"},{"timeout",240}});
        combined.append(QJsonObject{{"op","screenshot"}});
        plan.insert("steps", combined);
        QJsonObject doors{{"case","C24"},{"timeoutSec",1800}};
        check({opening, keys, doors}, 5400);
        check({doors, keys, opening}, 0); // The order must agree with the steps.
        for (const auto& action : {"open", "bottom", "verify"}) {
            combined.append(QJsonObject{{"op","c13Voice"},{"action",action},{"timeout",15}});
            if (QLatin1String(action) != "verify")
                combined.append(QJsonObject{{"op","screenshot"}});
        }
        plan.insert("steps", combined);
        QJsonObject voices{{"case","C13"},{"timeoutSec",60}};
        check({opening, keys, doors, voices}, 0); // 5460 s total
        voices.insert("timeoutSec", 60.5);
        doors.insert("timeoutSec", 60);
        check({opening, keys, doors, voices}, 0);
        voices.insert("timeoutSec", 60);
        check({opening, keys, doors, voices}, 3720);
        steps.append(QJsonObject{{"op","command"},{"command","unexpected"}});
        plan.insert("steps", steps);
        check({keys}, 0);
    }

    void homeLaunchLifecycle()
    {
        QWidget home;
        auto* button = Niijima::makeHomePrimary(&home);
        Niijima::HomeLaunchState state;
        state.installed = true;
        Niijima::refreshHomePrimary(button, state);
        const int width = button->sizeHint().width();
        QVERIFY(width > 0);
        auto check = [&](const QString& label, bool enabled, bool console) {
            Niijima::refreshHomePrimary(button, state);
            QCOMPARE(button->text(), label);
            QCOMPARE(button->isEnabled(), enabled);
            QCOMPARE(button->property("running").toBool(), console);
            QCOMPARE(button->sizeHint().width(), width);
            QCOMPARE(button->minimumSizeHint().width(), width);
        };
        check(QStringLiteral("启动游戏"), true, false);
        state.loggingIn = true;
        check(QStringLiteral("正在启动"), false, false);
        state.loggingIn = false; // Login cancelled
        check(QStringLiteral("启动游戏"), true, false);
        state.controllerActive = true;
        check(QStringLiteral("正在启动"), false, false);
        state.controllerActive = false; // Java setup failed
        check(QStringLiteral("启动游戏"), true, false);
        state.controllerActive = state.running = true;
        state.pid = -1;
        check(QStringLiteral("正在启动"), false, false);
        state.pid = 123;
        check(QStringLiteral("打开控制台"), true, true);
        state.loading = true;
        check(QStringLiteral("加载中"), false, false);
        state.loading = false;
        state.update = true;
        check(QStringLiteral("更新游戏"), true, false);
        state.update = false;
        state.running = state.controllerActive = false;
        check(QStringLiteral("启动游戏"), true, false);
        state.installed = false;
        check(QStringLiteral("下载游戏"), true, false);
    }

    void homeRetryAndExitWhileMinimized()
    {
        if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
            QSKIP("Requires offscreen Qt. No desktop focus or real account is needed.");
        QWidget home;
        auto* button = Niijima::makeHomePrimary(&home);
        QSignalSpy clicks(button, &QPushButton::clicked);
        Niijima::HomeLaunchState state;
        state.installed = true;
        Niijima::refreshHomePrimary(button, state);
        home.show();
        const auto width = button->sizeHint().width();
        const auto press = [&](const QString& text, int expectedClicks) {
            Niijima::refreshHomePrimary(button, state);
            QCOMPARE(button->text(), text);
            QCOMPARE(button->sizeHint().width(), width);
            button->click();
            QCOMPARE(clicks.count(), expectedClicks);
        };

        // No real launch slot is connected. Count accepted actions across cancellation and retry.
        press(QStringLiteral("启动游戏"), 1);
        state.loggingIn = true;
        press(QStringLiteral("正在启动"), 1);
        state.loggingIn = false;
        press(QStringLiteral("启动游戏"), 2);
        state.controllerActive = true;
        state.running = true;
        press(QStringLiteral("正在启动"), 2); // No JVM PID yet.
        state.pid = 321;
        Niijima::finishHomeHandoff(&home, false);
        QVERIFY(!home.isMinimized());
        press(QStringLiteral("打开控制台"), 3);
        Niijima::finishHomeHandoff(&home, true);
        QVERIFY(home.isMinimized());

        // A process can exit before its launch controller and PID are cleared.
        state.running = false;
        Niijima::refreshHomePrimary(button, state);
        QVERIFY(!button->isEnabled() && !button->property("running").toBool());
        state.controllerActive = false;
        Niijima::refreshHomePrimary(button, state);
        QVERIFY(home.isMinimized()); // Refreshing the action must not steal focus.
        QVERIFY(!button->property("running").toBool());
        home.showNormal();
        press(QStringLiteral("启动游戏"), 4);
    }

    void minimizeOnlyAfterHandoff()
    {
        if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
            QSKIP("Offscreen only. Do not activate or minimize desktop windows.");
        QWidget home;
        Niijima::finishHomeHandoff(&home, true);
        QVERIFY(home.isHidden() && !home.isMinimized());
        home.show();
        Niijima::finishHomeHandoff(&home, false);
        QVERIFY(!home.isMinimized());
        Niijima::finishHomeHandoff(&home, true);
        QVERIFY(home.isMinimized());
    }

    void migrationOfferIdleTimeout()
    {
        QWidget home;
        home.resize(640, 400);
        QPushButton outside(&home);
        outside.move(400, 300);
        home.show();
        home.activateWindow();
        outside.setFocus();
        bool confirmed = false;
        QPointer<QFrame> offer = migrationOffer(&home, 47, [&] { confirmed = true; });
        QTest::mouseMove(&outside);
        auto* delay = offer->findChild<QPauseAnimation*>();
        QVERIFY(delay);
        QCOMPARE(delay->duration(), 10000);
        QTRY_COMPARE(delay->state(), QAbstractAnimation::Running);

        QTest::mouseMove(offer, QPoint(3, 3));
        QTRY_COMPARE(delay->state(), QAbstractAnimation::Paused);
        auto* cancel = offer->findChild<QPushButton*>("dismiss");
        QVERIFY(cancel);
        cancel->setFocus();
        QTest::mouseMove(&outside);
        QTRY_VERIFY(!offer->underMouse());
        QCOMPARE(delay->state(), QAbstractAnimation::Paused);
        delay->setCurrentTime(9600);
        outside.setFocus();
        QTRY_COMPARE(delay->state(), QAbstractAnimation::Running);
        QVERIFY(delay->currentTime() >= 9600);
        QTRY_VERIFY_WITH_TIMEOUT(offer.isNull(), 1500);
        QVERIFY(!confirmed);
    }

    void confirmInstallExit()
    {
        QWidget home;
        auto* prompt = makeInstallExitPrompt(&home);
        QCOMPARE(prompt->windowTitle(), QStringLiteral("正在安装整合包"));
        QCOMPARE(prompt->text(), QStringLiteral("是否中止安装并退出启动器"));
        QCOMPARE(prompt->defaultButton()->text(), QStringLiteral("否"));
        QCOMPARE(prompt->escapeButton(), prompt->button(QMessageBox::No));
        QCOMPARE(prompt->button(QMessageBox::Yes)->text(), QStringLiteral("中止安装并退出启动器"));

        prompt->open();
        QTest::keyClick(prompt, Qt::Key_Return);
        QCOMPARE(prompt->result(), int(QMessageBox::No));
        prompt->open();
        QTest::keyClick(prompt, Qt::Key_Escape);
        QCOMPARE(prompt->result(), int(QMessageBox::No));
        prompt->open();
        prompt->button(QMessageBox::Yes)->click();
        QCOMPARE(prompt->result(), int(QMessageBox::Yes));
    }

    void channelCodeRequiresNonblankInput()
    {
        QWidget home;
        bool emptyDisabled = false, spacesDisabled = false, stayedOpen = false, clearedDisabled = false;
        QTimer::singleShot(0, &home, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto* input = dialog->findChild<QLineEdit*>();
            auto* box = dialog->findChild<QDialogButtonBox*>();
            if (input && box) {
                for (auto* button : box->buttons()) {
                    if (box->buttonRole(button) != QDialogButtonBox::AcceptRole)
                        continue;
                    emptyDisabled = !button->isEnabled();
                    input->setText("  ");
                    spacesDisabled = !button->isEnabled();
                    QTest::keyClick(input, Qt::Key_Return);
                    stayedOpen = dialog->isVisible();
                    input->setText("x");
                    input->clear();
                    clearedDisabled = !button->isEnabled();
                    input->setText(" abc ");
                    if (button->isEnabled()) {
                        button->click();
                        return;
                    }
                }
            }
            dialog->reject();
        });
        auto result = requestHomeChannelCode(&home);
        QVERIFY(emptyDisabled && spacesDisabled && stayedOpen && clearedDisabled);
        QCOMPARE(result.value_or(QString{}), QStringLiteral("abc"));
    }

    void backdropPreservesHomeCorners()
    {
        RoundedHome home;
        home.setAttribute(Qt::WA_TranslucentBackground);
        home.resize(480, 300);
        const auto original = home.grab().toImage();
        HomePanelDialog dialog(&home, {}, 200);
        QVERIFY(dialog.testAttribute(Qt::WA_TranslucentBackground));
        const auto modal = dialog.grab().toImage();
        QCOMPARE(modal.size(), original.size());
        QCOMPARE(original.pixelColor(0, 0).alpha(), 0);
        const int radius = qRound(14 * modal.devicePixelRatio());
        for (int y = 0; y < radius; ++y) {
            for (int x = 0; x < radius; ++x) {
                for (const int px : {x, modal.width() - 1 - x}) {
                    for (const int py : {y, modal.height() - 1 - y}) {
                        const auto alpha = original.pixelColor(px, py).alpha();
                        QVERIFY(modal.pixelColor(px, py).alpha() <= alpha + 1);
                    }
                }
            }
        }
        const auto interior = modal.pixelColor(modal.width() / 2, 2 * radius);
        QVERIFY(interior.alpha() >= 254); // The eight-bit blur can round a solid pixel down by one.
        QVERIFY(interior.red() < 240);
    }
};

QTEST_MAIN(HomePanelDialogTest)
#include "HomePanelDialog_test.moc"
