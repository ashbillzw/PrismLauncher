// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>

class LaunchController;
class MinecraftInstance;
class QJsonObject;
namespace Niijima {
int automationDemoSeconds(const QJsonObject& plan);
bool prepareAutomationDemo(MinecraftInstance* instance, const QString& run);
void observeTestLaunch(LaunchController* controller);
void installTest(const QString& packId, const QString& directory, bool exitWhenDone);
}
