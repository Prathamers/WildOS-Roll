/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "middleclicks.h"

#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>

namespace WildOS
{

namespace
{
const QString service = QStringLiteral("org.wildos.Autoscroll");
const QString path = QStringLiteral("/org/wildos/Autoscroll");
}

MiddleClicks::MiddleClicks(const QDBusConnection &bus, QObject *parent)
    : QObject(parent)
    , m_bus(bus)
    , m_watcher(new QDBusServiceWatcher(this))
{
    m_watcher->setConnection(m_bus);
    m_watcher->setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
    connect(m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this](const QString &name) {
        m_watcher->removeWatchedService(name);
        m_apps.removeIf([&name](const auto &app) {
            return app.value() == name;
        });
    });
    // The object first: the name appearing is what apps wait for.
    m_bus.registerObject(path, this, QDBusConnection::ExportAllSlots);
    m_bus.registerService(service);
}

MiddleClicks::~MiddleClicks()
{
    m_bus.unregisterService(service);
    m_bus.unregisterObject(path);
}

void MiddleClicks::AskApp(uint pid)
{
    const QString name = message().service();
    m_apps.insert(pid, name);
    m_watcher->addWatchedService(name);
}

bool MiddleClicks::knows(qint64 pid) const
{
    return m_apps.contains(pid);
}

void MiddleClicks::ask(qint64 pid, const QPointF &position, const std::function<void(Answer)> &answered)
{
    QDBusMessage call = QDBusMessage::createMethodCall(m_apps.value(pid), path, QStringLiteral("org.wildos.AutoscrollApp"), QStringLiteral("WantsMiddleClick"));
    call.setArguments({position.x(), position.y()});
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, answerTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, answered] {
        watcher->deleteLater();
        const QDBusPendingReply<int> reply = *watcher;
        const int value = reply.isError() ? int(Scroll) : reply.value();
        answered(value == Click || value == Button ? Answer(value) : Scroll);
    });
}

}
