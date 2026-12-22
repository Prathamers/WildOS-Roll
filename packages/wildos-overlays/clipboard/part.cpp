// wildos-session's clipboard part: the same panel as wildos-clipboard,
// answering on org.wildos.clipboard as KDBusService did, so Win+V, Win+full
// stop and `wildos-clipboard --clear` reach it unchanged.

#include "clipboardcore.h"
#include "linkedclipboard.h"
#include "panelapp.h"

#include <QDBusConnection>
#include <QDBusAbstractAdaptor>
#include <QDBusVariant>
#include <QPointer>
#include <QVariantMap>

namespace
{
const QString busName = QStringLiteral("org.wildos.clipboard");
// Its own connection: /MainApplication is per connection, and every
// part answering as an application needs one.
const QString connectionName = QStringLiteral("wildos-part-clipboard");

QQmlEngine *sharedEngine = nullptr;
QPointer<ClipboardCore> core;

// The two interfaces KDBusService served, both on one object: D-Bus paths
// take one object each. A second `wildos-clipboard` passes its command line
// through org.kde.KDBusService; the shortcuts' desktop file starts a running
// unique app through org.freedesktop.Application.
class KDBusServiceAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.KDBusService")

public:
    explicit KDBusServiceAdaptor(QObject *parent)
        : QDBusAbstractAdaptor(parent)
    {
    }

public Q_SLOTS:
    int CommandLine(const QStringList &arguments, const QString &, const QVariantMap &)
    {
        if (core) {
            core->panel()->handle(arguments);
        }
        return 0;
    }
};

class ApplicationAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Application")

public:
    explicit ApplicationAdaptor(QObject *parent)
        : QDBusAbstractAdaptor(parent)
    {
    }

public Q_SLOTS:
    void Activate(const QVariantMap &)
    {
        if (core) {
            core->panel()->handle({});
        }
    }
    void Open(const QStringList &, const QVariantMap &)
    {
        Activate({});
    }
    void ActivateAction(const QString &action, const QVariantList &, const QVariantMap &)
    {
        if (core) {
            core->panel()->handle(action == QLatin1String("Emoji") ? QStringList{QStringLiteral("--emoji")} : QStringList{});
        }
    }
};

QObject *service = nullptr;
}

extern "C" __attribute__((visibility("default"))) bool wildos_part_start()
{
    if (core) {
        return true;
    }
    QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, connectionName);
    // A wildos-clipboard of its own already holds the name (started before
    // the host); that one keeps working.
    if (!bus.isConnected() || !bus.registerService(busName)) {
        QDBusConnection::disconnectFromBus(connectionName);
        return false;
    }
    core = new ClipboardCore;
    if (!core->load(sharedEngine)) {
        delete core;
        bus.unregisterService(busName);
        QDBusConnection::disconnectFromBus(connectionName);
        return false;
    }
    service = new QObject;
    new KDBusServiceAdaptor(service);
    new ApplicationAdaptor(service);
    // KDBusService answered on /MainApplication and on the application's
    // own path, named after the bus name; a second wildos-clipboard calls
    // the latter.
    bus.registerObject(QStringLiteral("/MainApplication"), service, QDBusConnection::ExportAdaptors);
    bus.registerObject(QStringLiteral("/org/wildos/clipboard"), service, QDBusConnection::ExportAdaptors);
    core->linked()->exportOn(bus);
    return true;
}

extern "C" __attribute__((visibility("default"))) void wildos_part_stop()
{
    if (!core) {
        return;
    }
    QDBusConnection bus(connectionName);
    bus.unregisterObject(QStringLiteral("/MainApplication"));
    bus.unregisterObject(QStringLiteral("/org/wildos/clipboard"));
    bus.unregisterObject(QStringLiteral("/org/wildos/clipboard/Linked"));
    bus.unregisterService(busName);
    QDBusConnection::disconnectFromBus(connectionName);
    delete service;
    service = nullptr;
    delete core;
}

extern "C" __attribute__((visibility("default"))) void wildos_part_load(QQmlEngine *engine)
{
    sharedEngine = engine;
    wildos_part_start();
}

#include "part.moc"
