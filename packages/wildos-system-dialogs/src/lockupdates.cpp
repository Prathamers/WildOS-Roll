#include "lockupdates.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace
{
constexpr int timeout = 1000;
const QString systemd = QStringLiteral("org.freedesktop.systemd1");
const QString systemdPath = QStringLiteral("/org/freedesktop/systemd1");
const QString systemdManager = QStringLiteral("org.freedesktop.systemd1.Manager");

// Invalid when there was no answer.
QVariant property(const QString &service, const QString &path, const QString &interface, const QString &name)
{
    auto message = QDBusMessage::createMethodCall(service, path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    message << interface << name;
    message.setAutoStartService(false);
    const QDBusReply<QDBusVariant> reply = QDBusConnection::systemBus().call(message, QDBus::Block, timeout);
    return reply.isValid() ? reply.value().variant() : QVariant();
}

bool checksOn()
{
    auto message = QDBusMessage::createMethodCall(systemd, systemdPath, systemdManager, QStringLiteral("GetUnitFileState"));
    message << QStringLiteral("apt-daily.timer");
    const QDBusReply<QString> reply = QDBusConnection::systemBus().call(message, QDBus::Block, timeout);
    return reply.isValid() && reply.value() == QLatin1String("enabled");
}

bool installing()
{
    auto message = QDBusMessage::createMethodCall(systemd, systemdPath, systemdManager, QStringLiteral("GetUnit"));
    message << QStringLiteral("wildos-auto-update.service");
    const QDBusReply<QDBusObjectPath> unit = QDBusConnection::systemBus().call(message, QDBus::Block, timeout);
    return unit.isValid()
        && property(systemd, unit.value().path(), QStringLiteral("org.freedesktop.systemd1.Unit"), QStringLiteral("ActiveState")).toString()
        == QLatin1String("activating");
}

// As Settings > Power reads it: 0 is "do nothing", and a missing key means
// powerdevil's own default, which is to sleep.
bool sleepsPluggedIn()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("powerdevilrc"));
    config->reparseConfiguration();
    return config->group(QStringLiteral("AC")).group(QStringLiteral("SuspendAndShutdown")).readEntry("AutoSuspendAction", 1) != 0;
}
}

void LockUpdates::read(State *state)
{
    state->autoInstall = QFileInfo::exists(QStringLiteral("/etc/wildos/updates-auto-install"))
        && QFileInfo::exists(QStringLiteral("/usr/bin/unattended-upgrade"));
    state->sleeps = sleepsPluggedIn();
    const QVariant onBattery = property(QStringLiteral("org.freedesktop.UPower"), QStringLiteral("/org/freedesktop/UPower"),
                                        QStringLiteral("org.freedesktop.UPower"), QStringLiteral("OnBattery"));
    state->pluggedIn = onBattery.isValid() && !onBattery.toBool();
    if (!state->autoInstall) {
        return;
    }
    state->checksOn = checksOn();

    const QString manager = QStringLiteral("org.freedesktop.NetworkManager");
    const QString path = QStringLiteral("/org/freedesktop/NetworkManager");
    // 60 and 70: connected to a site, connected to the internet.
    state->online = property(manager, path, manager, QStringLiteral("State")).toUInt() >= 60;
    // 2 is no and 4 a guess at no; unattended-upgrades stops at the others
    // NetworkManager is sure or fairly sure of.
    const uint metered = property(manager, path, manager, QStringLiteral("Metered")).toUInt();
    state->unmetered = metered == 2 || metered == 4;

    state->installing = state->sleeps && installing();
}

void LockUpdates::check()
{
    auto message = QDBusMessage::createMethodCall(systemd, systemdPath, systemdManager, QStringLiteral("StartUnit"));
    message << QStringLiteral("wildos-away-update.service") << QStringLiteral("replace");
    message.setInteractiveAuthorizationAllowed(false);
    QDBusConnection::systemBus().asyncCall(message);
}

void LockUpdates::write(const QString &line)
{
    // The folder update-status and Settings share their results in.
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QStringLiteral("/wildos-updates");
    const QString path = folder + QStringLiteral("/lock-screen");
    if (line.isEmpty()) {
        QFile::remove(path);
        return;
    }
    QDir().mkpath(folder);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.write("[Updates]\nline=" + line.toLatin1() + "\ntime=" + QByteArray::number(QDateTime::currentMSecsSinceEpoch()) + '\n');
    file.commit();
}
