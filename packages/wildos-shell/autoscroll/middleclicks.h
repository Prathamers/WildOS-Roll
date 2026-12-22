/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QDBusConnection>
#include <QDBusContext>
#include <QHash>
#include <QObject>
#include <QPointF>

#include <functional>

class QDBusServiceWatcher;

namespace WildOS
{

// The apps that say what a middle click in them is for. KWin cannot see
// inside a window, so each Wild OS app (WildOS.UI's middleclick.cpp) calls
// AskApp as it starts, and is asked about the place clicked before
// autoscroll takes the click: a tab closes, a folder opens in a new tab,
// and anywhere else scrolls.
class MiddleClicks : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.Autoscroll")

public:
    // Shared with wildos-ui's middleclick.h.
    enum Answer {
        Scroll = 0,
        // Something there takes a click. Pressing and moving still scrolls.
        Click = 1,
        // Something there needs the button itself.
        Button = 2,
    };

    explicit MiddleClicks(const QDBusConnection &bus, QObject *parent = nullptr);
    ~MiddleClicks() override;

    bool knows(qint64 pid) const;
    // Asks the app about a place in its window. The answer always comes, and
    // later than this call: Scroll if the app fails to give one in time.
    void ask(qint64 pid, const QPointF &position, const std::function<void(Answer)> &answered);

    static constexpr int answerTimeoutMs = 400;

public Q_SLOTS:
    void AskApp(uint pid);

private:
    QDBusConnection m_bus;
    QDBusServiceWatcher *m_watcher;
    // Process to its name on the bus.
    QHash<qint64, QString> m_apps;
};

}
