// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtGlobal>

class QPushButton;
class QWidget;
namespace Niijima {
struct HomeLaunchState {
    bool loading = false;
    bool update = false;
    bool installed = false;
    bool loggingIn = false;
    bool controllerActive = false;
    bool running = false;
    qint64 pid = 0;
};

QPushButton* makeHomePrimary(QWidget* parent);
void refreshHomePrimary(QPushButton* button, const HomeLaunchState& state);
void finishHomeHandoff(QWidget* home, bool focusTransferred);
} // namespace Niijima
