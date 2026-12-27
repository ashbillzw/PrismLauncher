// SPDX-License-Identifier: GPL-3.0-only
#include "TestInstall.h"
#include "Application.h"
#include "LaunchController.h"
#include "launch/LaunchTask.h"
#include "launch/LogModel.h"
#include <QUuid>
#include "InstanceImportTask.h"
#include "InstanceList.h"
#include "minecraft/MinecraftInstance.h"
#include "niijima/InstalledPacks.h"
#include <QDir>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTimer>

// Use only the fixed, bundled steps. A timeout sheet must never authorize new commands.
int Niijima::automationDemoSeconds(const QJsonObject& plan)
{
    static const auto smoke = QJsonDocument::fromJson(R"([
        {"op":"waitScreen","screen":"random_video","stableMs":12000},
        {"op":"clickScreen","x":0.5,"y":0.5},
        {"op":"waitScreen","screen":"random_video","stableMs":4000},
        {"op":"screenshot"},
        {"op":"createWorld","seed":42},
        {"op":"waitWorld"},
        {"op":"command","command":"setblock ~2 ~ ~ minecraft:gold_block"},
        {"op":"expectBlock","dx":2,"dy":0,"dz":0,"block":"minecraft:gold_block"},
        {"op":"screenshot"}
    ])").array();
    const auto windows = plan.value("windows").toArray();
    if (!plan.contains("windows"))
        return plan.size() == 4 && plan.value("steps").toArray() == smoke ? 600 : 0;
    if (plan.size() != 5 || windows.isEmpty() || windows.size() > 4)
        return 0;

    QJsonArray expected = QJsonDocument::fromJson(R"([
        {"op":"waitScreen","screen":"random_video","stableMs":12000},
        {"op":"c19Opening"},{"op":"screenshot"}
    ])").array();
    QSet<QString> seen;
    bool world = false;
    int total = 0;
    for (const auto& item : windows) {
        const auto sheet = item.toObject();
        const auto id = sheet.value("case").toString();
        const int seconds = sheet.value("timeoutSec").toInt();
        if (sheet.size() != 2 || seen.contains(id) || seconds < 60 || seconds > 1800)
            return 0;
        seen.insert(id);
        total += seconds;
        if (id == "smoke")
            return windows.size() == 1 && plan.value("steps").toArray() == smoke ? total : 0;
        if (id == "C19")
            continue;
        if (!world) {
            expected.append(QJsonObject{{"op", "createWorld"}, {"seed", 42}});
            expected.append(QJsonObject{{"op", "waitWorld"}});
            world = true;
        }
        if (id == "C06") {
            expected.append(QJsonObject{{"op", "c06Storage"}, {"timeout", 100}});
        } else if (id == "C13") {
            for (const auto& action : {"open", "bottom", "verify"}) {
                expected.append(QJsonObject{{"op", "c13Voice"}, {"action", action}, {"timeout", 15}});
                if (QLatin1String(action) != "verify")
                    expected.append(QJsonObject{{"op", "screenshot"}});
            }
        } else if (id == "C24") {
            expected.append(QJsonObject{{"op", "c24Door"}, {"timeout", 240}});
            expected.append(QJsonObject{{"op", "screenshot"}});
        } else {
            return 0;
        }
    }
    return total <= 5400 && plan.value("steps").toArray() == expected ? total : 0;
}

// The CLI is not an account type. Only a fresh local test install may consume
// one sequence of built-in tests. Validate the entire plan independently.
bool Niijima::prepareAutomationDemo(MinecraftInstance* instance, const QString& run)
{
#ifndef Q_OS_WIN
    return false; // Requires the Windows background agent.
#else
    const auto& local = APPLICATION->localTest();
    const QDir game(instance->gameRoot());
    const QDir tests(game.filePath(".niijima-test"));
    QFile index(QDir(local.packs).filePath("latest.json"));
    QFile marker(game.filePath("niijima-pack.json"));
    QFile lock(tests.filePath("runner.lock"));
    QFile request(tests.filePath("request.json"));
    if (!local.enabled || !local.error.isEmpty() || instance->iconKey() != "niijima-auto-test" ||
        !QFileInfo(game.filePath("mods/niijima-client-test.jar")).isFile() || !QDir(game.filePath("saves")).isEmpty() ||
        !instance->getPreLoadCommand().isEmpty() || !instance->getPreLaunchCommand().isEmpty() ||
        !instance->getPostExitCommand().isEmpty() || !instance->getWrapperCommand().isEmpty() ||
        !index.open(QIODevice::ReadOnly) || !marker.open(QIODevice::ReadOnly) || !lock.open(QIODevice::ReadOnly) ||
        lock.read(37) != run.toUtf8() || tests.exists(run) || !request.open(QIODevice::ReadOnly) || request.size() > 8192)
        return false;

    const auto pack = QJsonDocument::fromJson(marker.readAll()).object().value("pack-id").toString();
    auto release = parsePackIndex(index.readAll(), QUrl(local.root + "packs/latest.json"), pack, DefaultPackChannel, local.verifyDownloads);
    if (!release || !release->version.contains(".test") ||
        !verifyInstalledPackId(instance->instanceRoot(), instance->gameRoot(), release->id))
        return false;

    const auto age = QFileInfo(request).lastModified().secsTo(QDateTime::currentDateTime());
    const auto bytes = request.readAll();
    const auto plan = QJsonDocument::fromJson(bytes).object();
    const int seconds = automationDemoSeconds(plan);
    if (age < 0 || age > 90 || !seconds || plan.value("run").toString() != run ||
        !plan.contains("heapMiB") || plan.value("resident") != QJsonValue(false))
        return false;

    QFile consumed(tests.filePath("demo.used"));
    if (!consumed.open(QIODevice::WriteOnly | QIODevice::NewOnly) || consumed.write(run.toUtf8()) != 36)
        return false;
    instance->setProperty("niijimaAutomationDemo", bytes);
    instance->setProperty("niijimaDemoSeconds", seconds);
    return true;
#endif
}

void Niijima::observeTestLaunch(LaunchController* controller)
{
    QDir directory(QDir(controller->instance()->gameRoot()).filePath(".niijima-test"));
    QFile request(directory.filePath("request.json"));
    const auto validated = controller->instance()->property("niijimaAutomationDemo").toByteArray();
    if (validated.isEmpty() && !request.open(QIODevice::ReadOnly))
        return;
    const auto plan = QJsonDocument::fromJson(validated.isEmpty() ? request.readAll() : validated).object();
    auto id = QUuid(plan.value("run").toString());
    if (id.isNull())
        return;
    controller->instance()->setProperty("niijimaTestHeapCap", plan.value("heapMiB").toInt());
    controller->instance()->setProperty("niijimaBackground", plan.value("background").toBool(true));
    const auto session = id.toString(QUuid::WithoutBraces);
    QObject::connect(controller, &LaunchController::finished, controller, [directory, session, controller] {
        const bool demo = controller->instance()->property("niijimaAutomationDemo").isValid();
        controller->instance()->setProperty("niijimaTestHeapCap", QVariant());
        controller->instance()->setProperty("niijimaBackground", QVariant());
        controller->instance()->setProperty("niijimaAutomationDemo", QVariant());
        controller->instance()->setProperty("niijimaDemoSeconds", QVariant());
        QStringList errors;
        QStringList restrictions;
        const bool missingResult = !directory.exists(session + "/result.json");
        if (demo || missingResult) {
            if (auto* task = controller->instance()->getLaunchTask()) {
                const auto lines = task->getLogModel()->toPlainText().split('\n');
                for (const auto& line : lines) {
                    const auto marker = line.indexOf("[Niijima] ");
                    if (demo && marker >= 0 && (line.contains("[Niijima] Automation demo:") ||
                                               line.contains("[Niijima] Restricted automation:")))
                        restrictions.append(line.mid(marker));
                    if (missingResult && (line.startsWith("Caused by:") || line.startsWith("Exception in thread")))
                        errors.append(line);
                }
            }
        }
        QSaveFile file(directory.filePath(session + ".launch.json"));
        if (file.open(QIODevice::WriteOnly)) {
            QJsonObject outcome{{"error", controller->failReason()}, {"exception", errors.join('\n')}};
            if (demo)
                outcome.insert("restrictions", QJsonArray::fromStringList(restrictions));
            file.write(QJsonDocument(outcome).toJson());
            file.commit();
        }
    });
}

void Niijima::installTest(const QString& packId, const QString& directory, bool exitWhenDone)
{
    const QString output = QDir(directory).filePath("installed.json");
    auto finish = [output, exitWhenDone](QJsonObject result) {
        QSaveFile file(output);
        auto bytes = QJsonDocument(result).toJson();
        bool written = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
        if (!written)
            qWarning() << "Cannot write test installation result:" << file.errorString();
        if (exitWhenDone)
            QTimer::singleShot(0, qApp, [ok = written && !result.contains("error")] { QCoreApplication::exit(ok ? 0 : 1); });
    };
    const auto& local = APPLICATION->localTest();
    QFile index(QDir(local.packs).filePath("latest.json"));
    if (!local.enabled || !local.error.isEmpty() || !index.open(QIODevice::ReadOnly)) {
        finish({{"error", "Local test distribution unavailable"}});
        return;
    }
    auto release = parsePackIndex(index.readAll(), QUrl(local.root + "packs/latest.json"), packId, DefaultPackChannel, local.verifyDownloads);
    if (!release || !release->version.contains(".test")) {
        finish({{"error", release ? QStringLiteral("Expected a test release") : release.error()}});
        return;
    }
    const QUrl zip = local.resolve(release->packUrl);
    if (!zip.isLocalFile() || !QFileInfo(zip.toLocalFile()).isFile()) {
        finish({{"error", "Local release ZIP missing"}});
        return;
    }
    auto* importer = new InstanceImportTask(zip, false);
    importer->setCreateNewInstance(true);
    importer->setNiijimaRelease(true);
    importer->setReleaseDigest(release->sha256);
    importer->setGroup(QStringLiteral("自动测试"));
    importer->setIcon(QStringLiteral("niijima-auto-test"));
    auto* task = APPLICATION->instances()->wrapInstanceTask(importer);
    auto installed = std::make_shared<QString>();
    QObject::connect(APPLICATION->instances(), &InstanceList::instanceCommitted, task,
                     [importer, installed](const InstanceTask* source, const QString& id) {
                         if (source == importer)
                             *installed = id;
                     });
    QObject::connect(task, &Task::finished, task, [task, installed, release = *release, finish] {
        task->deleteLater();
        auto* instance = APPLICATION->instances()->getInstanceById(*installed);
        if (!task->wasSuccessful() || !instance) {
            finish({{"error", task->wasSuccessful() ? QStringLiteral("Missing committed instance") : task->failReason()}});
            return;
        }
        auto verified = verifyInstalledPackId(instance->instanceRoot(), instance->gameRoot(), release.id);
        if (!verified) {
            finish({{"error", verified.error()}});
            return;
        }
        finish({{"instance", *installed}, {"gameRoot", QFileInfo(instance->gameRoot()).absoluteFilePath()},
                {"packId", QString::number(release.id)}, {"version", release.version}});
    });
    task->start();
}
