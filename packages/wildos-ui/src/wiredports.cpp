#include "wiredports.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace
{
const QString service = QStringLiteral("org.freedesktop.NetworkManager");
const QString managerPath = QStringLiteral("/org/freedesktop/NetworkManager");
const QString deviceInterface = QStringLiteral("org.freedesktop.NetworkManager.Device");
const QString wiredInterface = QStringLiteral("org.freedesktop.NetworkManager.Device.Wired");
const QString vethInterface = QStringLiteral("org.freedesktop.NetworkManager.Device.Veth");
const QString activeInterface = QStringLiteral("org.freedesktop.NetworkManager.Connection.Active");
const QString profileInterface = QStringLiteral("org.freedesktop.NetworkManager.Settings.Connection");
const QString ip4Interface = QStringLiteral("org.freedesktop.NetworkManager.IP4Config");
const QString ip6Interface = QStringLiteral("org.freedesktop.NetworkManager.IP6Config");
const QString propertiesInterface = QStringLiteral("org.freedesktop.DBus.Properties");
const QString wiredType = QStringLiteral("802-3-ethernet");

// NMDeviceState
constexpr uint preparing = 40;
constexpr uint activated = 100;
// NM_SETTINGS_CONNECTION_FLAG_EXTERNAL: made up for an interface something
// else runs.
constexpr uint externalFlag = 0x8;

// Ahead of every cable NetworkManager numbers itself (100 and up) and of
// Wi-Fi (600), and behind VPNs (50): one that is on must keep the internet
// whichever port is first.
constexpr int firstMetric = 90;

// The cable to a Wild OS Mobile phone (wildos-link's "Phone link (USB)"),
// which is never a way to the internet.
const QString phoneLinkMac = QStringLiteral("02:77:4C:00:00:02");

QString readText(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

QString pathOf(const QVariant &value)
{
    return value.value<QDBusObjectPath>().path();
}

template<typename T>
T unpack(const QVariant &value)
{
    return value.canConvert<QDBusArgument>() ? qdbus_cast<T>(value.value<QDBusArgument>()) : value.value<T>();
}

QString macText(const QVariant &value)
{
    return QString::fromLatin1(value.toByteArray().toHex(':')).toUpper();
}

// The metric of the default route in an IP4Config or IP6Config, or -1.
qint64 defaultMetric(const QVariantMap &config)
{
    qint64 best = -1;
    for (const QVariantMap &route : unpack<QList<QVariantMap>>(config.value(QStringLiteral("RouteData")))) {
        if (route.value(QStringLiteral("prefix")).toUInt() != 0 || route.contains(QStringLiteral("table"))) {
            continue;
        }
        const qint64 metric = route.value(QStringLiteral("metric")).toLongLong();
        best = best < 0 ? metric : std::min(best, metric);
    }
    return best;
}
}

WiredPorts::WiredPorts(QObject *parent)
    : QObject(parent)
{
    m_soon.setSingleShot(true);
    m_soon.setInterval(150);
    connect(&m_soon, &QTimer::timeout, this, &WiredPorts::refresh);

    // Only what can change a cable's state: Wi-Fi signal levels would keep
    // this busy all day.
    QDBusConnection bus = QDBusConnection::systemBus();
    const QString changed = QStringLiteral("PropertiesChanged");
    for (const QString &interface : {wiredInterface, ip4Interface, ip6Interface, activeInterface}) {
        bus.connect(service, QString(), propertiesInterface, changed, QStringList{interface}, QString(), this, SLOT(schedule()));
    }
    bus.connect(service, QString(), deviceInterface, QStringLiteral("StateChanged"), this, SLOT(schedule()));
    bus.connect(service, managerPath, service, QStringLiteral("DeviceAdded"), this, SLOT(schedule()));
    bus.connect(service, managerPath, service, QStringLiteral("DeviceRemoved"), this, SLOT(schedule()));
    bus.connect(service, managerPath, service, QStringLiteral("CheckPermissions"), this, SLOT(readPermissions()));
    const QString settings = QStringLiteral("/org/freedesktop/NetworkManager/Settings");
    bus.connect(service, settings, QStringLiteral("org.freedesktop.NetworkManager.Settings"), QStringLiteral("NewConnection"), this, SLOT(schedule()));
    bus.connect(service, settings, QStringLiteral("org.freedesktop.NetworkManager.Settings"), QStringLiteral("ConnectionRemoved"), this, SLOT(schedule()));
    bus.connect(service, QString(), profileInterface, QStringLiteral("Updated"), this, SLOT(profileChanged(QDBusMessage)));

    auto watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
        m_settings.clear();
        readPermissions();
        schedule();
    });
    readPermissions();
    refresh();
}

void WiredPorts::schedule()
{
    m_soon.start();
}

void WiredPorts::profileChanged(const QDBusMessage &message)
{
    m_settings.remove(message.path());
    schedule();
}

// Asks, never prompts: NetworkManager answers "auth" where changing a saved
// connection would bring up a password dialog.
void WiredPorts::readPermissions()
{
    const QDBusMessage call = QDBusMessage::createMethodCall(service, managerPath, service, QStringLiteral("GetPermissions"));
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusMessage reply = watcher->reply();
        const auto permissions = reply.type() == QDBusMessage::ReplyMessage ? unpack<QMap<QString, QString>>(reply.arguments().value(0))
                                                                             : QMap<QString, QString>();
        const bool may = permissions.value(QStringLiteral("org.freedesktop.NetworkManager.settings.modify.system")) == QLatin1String("yes");
        if (may != m_mayEdit) {
            m_mayEdit = may;
            schedule();
        }
    });
}

void WiredPorts::refresh()
{
    if (m_waiting > 0) {
        m_again = true;
        return;
    }
    m_again = false;
    m_waiting = 1;
    const QDBusMessage call = QDBusMessage::createMethodCall(service, QStringLiteral("/org/freedesktop"), QStringLiteral("org.freedesktop.DBus.ObjectManager"),
                                                             QStringLiteral("GetManagedObjects"));
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusMessage reply = watcher->reply();
        QMap<QString, Interfaces> objects;
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
            const auto all = unpack<QMap<QDBusObjectPath, Interfaces>>(reply.arguments().constFirst());
            for (auto it = all.cbegin(); it != all.cend(); ++it) {
                objects.insert(it.key().path(), it.value());
            }
        }
        gotObjects(objects);
    });
}

void WiredPorts::gotObjects(const QMap<QString, Interfaces> &objects)
{
    m_objects = objects;
    m_settings.removeIf([this](const auto &it) { return !m_objects.contains(it.key()); });
    for (auto it = m_objects.cbegin(); it != m_objects.cend(); ++it) {
        if (!it.value().contains(profileInterface) || m_settings.contains(it.key())) {
            continue;
        }
        const QString path = it.key();
        ++m_waiting;
        const QDBusMessage call = QDBusMessage::createMethodCall(service, path, profileInterface, QStringLiteral("GetSettings"));
        auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, path] {
            watcher->deleteLater();
            const QDBusMessage reply = watcher->reply();
            // Another account's own connection is refused; it is not used
            // here either.
            m_settings.insert(path, reply.type() == QDBusMessage::ReplyMessage ? unpack<Settings>(reply.arguments().value(0)) : Settings());
            if (--m_waiting == 0) {
                build();
            }
        });
    }
    if (--m_waiting == 0) {
        build();
    }
}

void WiredPorts::build()
{
    m_profiles.clear();
    for (auto it = m_settings.cbegin(); it != m_settings.cend(); ++it) {
        const QVariantMap c = it.value().value(QStringLiteral("connection"));
        const QString type = c.value(QStringLiteral("type")).toString();
        const QVariantMap properties = m_objects.value(it.key()).value(profileInterface);
        if ((type != wiredType && type != QLatin1String("pppoe")) || (properties.value(QStringLiteral("Flags")).toUInt() & externalFlag)
            || !it.value().value(QStringLiteral("match")).isEmpty()) {
            continue;
        }
        const QVariantMap wired = it.value().value(wiredType);
        Profile p;
        p.uuid = c.value(QStringLiteral("uuid")).toString();
        p.interface = c.value(QStringLiteral("interface-name")).toString();
        p.mac = macText(wired.value(QStringLiteral("mac-address")));
        for (const QString &mac : unpack<QStringList>(wired.value(QStringLiteral("mac-address-blacklist")))) {
            p.denied.append(mac.toUpper());
        }
        p.autoconnect = c.value(QStringLiteral("autoconnect"), true).toBool();
        p.timestamp = c.value(QStringLiteral("timestamp")).toLongLong();
        p.metric4 = it.value().value(QStringLiteral("ipv4")).value(QStringLiteral("route-metric"), -1).toLongLong();
        p.metric6 = it.value().value(QStringLiteral("ipv6")).value(QStringLiteral("route-metric"), -1).toLongLong();
        m_profiles.append(p);
    }

    m_ports.clear();
    for (const Interfaces &object : std::as_const(m_objects)) {
        const QVariantMap device = object.value(deviceInterface);
        bool cablePort = device.value(QStringLiteral("DeviceType")).toUInt() == 1;
#ifdef WILDOS_WATCH_VETH
        // The only kind of cable a test container has.
        cablePort = cablePort || object.contains(vethInterface);
#endif
        if (!cablePort || !device.value(QStringLiteral("Managed")).toBool()) {
            continue;
        }
        const QVariantMap wired = object.value(wiredInterface);
        Port port;
        port.interface = device.value(QStringLiteral("Interface")).toString();
        port.mac = wired.value(QStringLiteral("PermHwAddress")).toString().toUpper();
        if (port.mac.isEmpty()) {
            port.mac = device.value(QStringLiteral("HwAddress")).toString().toUpper();
        }
        if (port.mac == phoneLinkMac) {
            continue;
        }
        const QString sysfs = device.value(QStringLiteral("Udi")).toString();
        port.place = placeOf(sysfs);
        port.model = modelOf(sysfs);
        port.title = port.place == QLatin1String("dock") ? tr("Ethernet on a dock or hub")
            : port.place == QLatin1String("usb")         ? tr("USB Ethernet")
                                                         : tr("Built-in Ethernet");
        port.state = device.value(QStringLiteral("State")).toUInt();
        // NM_DEVICE_INTERFACE_FLAG_CARRIER
        port.cable = wired.contains(QStringLiteral("Carrier")) ? wired.value(QStringLiteral("Carrier")).toBool()
                                                               : (device.value(QStringLiteral("InterfaceFlags")).toUInt() & 0x10000);
        port.active = m_objects.value(pathOf(device.value(QStringLiteral("ActiveConnection")))).value(activeInterface).value(QStringLiteral("Uuid")).toString();
        if (port.state == activated) {
            port.metric = defaultMetric(m_objects.value(pathOf(device.value(QStringLiteral("Ip4Config")))).value(ip4Interface));
            if (port.metric < 0) {
                port.metric = defaultMetric(m_objects.value(pathOf(device.value(QStringLiteral("Ip6Config")))).value(ip6Interface));
            }
        }
        m_ports.append(port);
    }
    const auto rank = [](const Port &p) { return p.place == QLatin1String("builtin") ? 0 : p.place == QLatin1String("dock") ? 1 : 2; };
    std::sort(m_ports.begin(), m_ports.end(), [rank](const Port &a, const Port &b) {
        return std::pair(rank(a), a.interface) < std::pair(rank(b), b.interface);
    });

    int online = 0;
    QString first;
    qint64 lowest = -1;
    for (const Port &port : std::as_const(m_ports)) {
        if (port.metric >= 0) {
            ++online;
            if (lowest < 0 || port.metric < lowest) {
                lowest = port.metric;
                first = port.interface;
            }
        }
    }
    QVariantList shown;
    for (const Port &port : std::as_const(m_ports)) {
        const bool twin = std::count_if(m_ports.cbegin(), m_ports.cend(), [&](const Port &other) {
                              return other.title == port.title && other.model == port.model;
                          }) > 1;
        const bool leads = online > 1 && port.interface == first;
        QString state;
        QString text;
        if (port.state == activated) {
            state = QStringLiteral("connected");
            text = leads ? tr("Connected, used first for the internet") : tr("Connected");
        } else if (port.state >= preparing && port.state < activated) {
            state = QStringLiteral("connecting");
            text = tr("Connecting");
        } else if (isOff(port)) {
            state = QStringLiteral("off");
            text = tr("Disconnected until you connect it again, even after a restart");
        } else if (!port.cable) {
            state = QStringLiteral("nocable");
            text = tr("No cable plugged in");
        } else {
            state = QStringLiteral("ready");
            text = tr("Not connected");
        }
        const bool active = state == QLatin1String("connected") || state == QLatin1String("connecting");
        shown.append(QVariantMap{
            {QStringLiteral("interface"), port.interface},
            {QStringLiteral("title"), port.title},
            // Two of the same card: the name Linux gives each is all that
            // tells them apart.
            {QStringLiteral("model"), !twin ? port.model : port.model.isEmpty() ? port.interface : port.model + QStringLiteral(" (") + port.interface + QLatin1Char(')')},
            {QStringLiteral("text"), text},
            {QStringLiteral("state"), state},
            {QStringLiteral("canConnect"), state == QLatin1String("off") || state == QLatin1String("ready")},
            {QStringLiteral("canDisconnect"), active},
            {QStringLiteral("first"), leads},
            {QStringLiteral("canPrefer"), m_mayEdit && online > 1 && port.metric >= 0 && !leads},
        });
    }
    if (shown != m_shown) {
        m_shown = shown;
        Q_EMIT changed();
    }
    if (m_again) {
        refresh();
    }
}

// "builtin", "usb" or "dock", from where in /sys the card hangs: a card
// behind a USB hub or on a Thunderbolt link is in a dock.
QString WiredPorts::placeOf(const QString &sysfs)
{
    const auto removable = [](const QString &dir) { return readText(dir + QStringLiteral("/removable")); };
    QString card;
    for (QString dir = sysfs; dir.count(QLatin1Char('/')) > 2; dir = dir.section(QLatin1Char('/'), 0, -2)) {
        if (QFile::exists(dir + QStringLiteral("/idVendor"))) {
            if (dir.section(QLatin1Char('/'), -1).startsWith(QLatin1String("usb"))) {
                break;
            }
            if (card.isEmpty()) {
                card = dir;
                if (removable(card) == QLatin1String("fixed")) {
                    return QStringLiteral("builtin");
                }
            } else if (removable(dir) != QLatin1String("fixed")) {
                return QStringLiteral("dock");
            }
        } else if (card.isEmpty() && removable(dir) == QLatin1String("removable")) {
            return QStringLiteral("dock");
        }
    }
    return card.isEmpty() ? QStringLiteral("builtin") : QStringLiteral("usb");
}

// "Realtek RTL8125 2.5GbE Controller", from what udev has looked up.
QString WiredPorts::modelOf(const QString &sysfs)
{
    const QString index = readText(sysfs + QStringLiteral("/ifindex"));
    QHash<QString, QString> found;
    for (const QString &line : readText(QStringLiteral("/run/udev/data/n") + index).split(QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1String("E:"))) {
            found.insert(line.section(QLatin1Char('='), 0, 0).mid(2), line.section(QLatin1Char('='), 1));
        }
    }
    const auto either = [&found](const char *known, const char *own) {
        // What a USB device calls itself has _ for spaces.
        const QString name = found.value(QString::fromLatin1(known));
        return (name.isEmpty() ? found.value(QString::fromLatin1(own)).replace(QLatin1Char('_'), QLatin1Char(' ')) : name).simplified();
    };
    const QString model = either("ID_MODEL_FROM_DATABASE", "ID_MODEL");
    // PCI cards have only numbers of their own.
    static const QRegularExpression number(QStringLiteral("^(0x)?[0-9a-fA-F]{4}$"));
    if (model.isEmpty() || number.match(model).hasMatch()) {
        return QString();
    }
    QString maker = either("ID_VENDOR_FROM_DATABASE", "ID_VENDOR").section(QLatin1Char(' '), 0, 0);
    while (maker.endsWith(QLatin1Char(','))) {
        maker.chop(1);
    }
    return maker.isEmpty() || number.match(maker).hasMatch() || model.startsWith(maker, Qt::CaseInsensitive) ? model : maker + QLatin1Char(' ') + model;
}

bool WiredPorts::fits(const Profile &profile, const Port &port)
{
    return (profile.interface.isEmpty() || profile.interface == port.interface) && (profile.mac.isEmpty() || profile.mac == port.mac)
        && !profile.denied.contains(port.mac);
}

QList<WiredPorts::Profile> WiredPorts::usable(const Port &port) const
{
    QList<Profile> list;
    std::copy_if(m_profiles.cbegin(), m_profiles.cend(), std::back_inserter(list), [&port](const Profile &p) { return fits(p, port); });
    return list;
}

bool WiredPorts::isOff(const Port &port) const
{
    const QList<Profile> own = usable(port);
    return !own.isEmpty() && std::none_of(own.cbegin(), own.cend(), [](const Profile &p) { return p.autoconnect; });
}

const WiredPorts::Port *WiredPorts::find(const QString &interface) const
{
    const auto it = std::find_if(m_ports.cbegin(), m_ports.cend(), [&interface](const Port &p) { return p.interface == interface; });
    return it == m_ports.cend() ? nullptr : &*it;
}

QString WiredPorts::inUseOn(const QString &uuid) const
{
    for (const Port &port : m_ports) {
        if (port.active == uuid) {
            return port.interface;
        }
    }
    return QString();
}

QStringList WiredPorts::newProfile(const Port &port, bool autoconnect) const
{
    return {QStringLiteral("connection"), QStringLiteral("add"),  QStringLiteral("type"),
            QStringLiteral("ethernet"),   QStringLiteral("ifname"), port.interface,
            QStringLiteral("con-name"),   port.title,             QStringLiteral("connection.autoconnect"),
            autoconnect ? QStringLiteral("yes") : QStringLiteral("no")};
}

// Not tied to the page that asked: leaving it halfway must not leave a port
// that connects by itself but is off, or the other way round.
void WiredPorts::run(const QList<Step> &steps, const std::function<void(bool, const QString &)> &finished)
{
    auto process = new QProcess(QCoreApplication::instance());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    process->setProcessEnvironment(env);
    const auto next = [process, steps, finished](bool ok) {
        process->deleteLater();
        const QString output = QString::fromUtf8(process->readAllStandardOutput());
        if (!ok) {
            qWarning() << "nmcli" << process->arguments() << QString::fromUtf8(process->readAllStandardError()).trimmed();
        }
        if ((ok || steps.constFirst().optional) && steps.size() > 1) {
            run(steps.mid(1), finished);
        } else {
            finished(ok || steps.constFirst().optional, output);
        }
    };
    connect(process, &QProcess::finished, process, [next](int code, QProcess::ExitStatus status) { next(status == QProcess::NormalExit && code == 0); });
    connect(process, &QProcess::errorOccurred, process, [next](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            next(false);
        }
    });
    process->start(QStringLiteral("nmcli"), steps.constFirst().args);
}

void WiredPorts::start(const QString &interface)
{
    m_busy = interface;
    Q_EMIT busyChanged();
}

void WiredPorts::finish()
{
    m_busy.clear();
    Q_EMIT busyChanged();
    refresh();
}

void WiredPorts::disconnectPort(const QString &interface)
{
    const Port *port = find(interface);
    if (!port || !m_busy.isEmpty()) {
        return;
    }
    const auto modify = [](const QString &uuid, const QStringList &change) {
        return Step{QStringList{QStringLiteral("connection"), QStringLiteral("modify"), uuid} + change};
    };
    const QStringList stayOff{QStringLiteral("connection.autoconnect"), QStringLiteral("no")};
    QList<Step> steps;
    if (m_mayEdit) {
        const QList<Profile> all = usable(*port);
        bool own = std::any_of(all.cbegin(), all.cend(), [](const Profile &p) { return p.bound(); });
        for (const Profile &p : all) {
            if (p.bound()) {
                if (p.autoconnect) {
                    steps.append(modify(p.uuid, stayOff));
                }
                continue;
            }
            // Any port may use this one. Another that has nothing else to
            // connect with keeps it.
            const bool needed = std::any_of(m_ports.cbegin(), m_ports.cend(), [&](const Port &other) {
                if (other.interface == interface || !fits(p, other)) {
                    return false;
                }
                const QList<Profile> theirs = usable(other);
                return std::none_of(theirs.cbegin(), theirs.cend(), [&p](const Profile &t) { return t.uuid != p.uuid && t.autoconnect; });
            });
            if ((own || needed) && !port->mac.isEmpty()) {
                if (p.autoconnect) {
                    steps.append(modify(p.uuid, {QStringLiteral("+802-3-ethernet.mac-address-blacklist"), port->mac}));
                }
            } else {
                steps.append(modify(p.uuid, QStringList{QStringLiteral("connection.interface-name"), interface} + stayOff));
                own = true;
            }
        }
        // NetworkManager would make one, and connect it, for a port with
        // nothing to use. In place before the others are kept away.
        if (!own) {
            steps.prepend(Step{newProfile(*port, false)});
        }
    }
    // Between two attempts there is nothing to disconnect, and it says so.
    steps.append(Step{{QStringLiteral("device"), QStringLiteral("disconnect"), interface}, port->state < preparing});
    const QString title = port->title;
    start(interface);
    QPointer<WiredPorts> self(this);
    run(steps, [self, title](bool ok, const QString &) {
        if (!self) {
            return;
        }
        self->finish();
        if (!ok) {
            Q_EMIT self->failed(tr("%1 was not changed").arg(title), tr("Wild OS could not change it. Try again."));
        }
    });
}

void WiredPorts::connectPort(const QString &interface)
{
    const Port *port = find(interface);
    if (!port || !m_busy.isEmpty()) {
        return;
    }
    QList<Profile> own = usable(*port);
    own.removeIf([this, &interface](const Profile &p) {
        const QString where = inUseOn(p.uuid);
        return !where.isEmpty() && where != interface;
    });
    std::sort(own.begin(), own.end(), [](const Profile &a, const Profile &b) {
        return a.bound() != b.bound() ? a.bound() : a.timestamp > b.timestamp;
    });

    const QString title = port->title;
    const bool cable = port->cable;
    QPointer<WiredPorts> self(this);
    const auto done = [self, title](bool ok, const QString &) {
        if (!self) {
            return;
        }
        self->finish();
        if (!ok) {
            Q_EMIT self->failed(tr("%1 did not connect").arg(title), tr("Check the cable, then try again."));
        }
    };
    // Not waited for: the port says how it goes, and a network that gives no
    // address has a notice of its own.
    const auto up = [interface](const QString &uuid) {
        return Step{{QStringLiteral("-w"), QStringLiteral("0"), QStringLiteral("connection"), QStringLiteral("up"), QStringLiteral("uuid"), uuid,
                     QStringLiteral("ifname"), interface}};
    };
    start(interface);
    if (own.isEmpty()) {
        run({Step{newProfile(*port, true)}}, [done, up, cable](bool ok, const QString &output) {
            static const QRegularExpression uuid(QStringLiteral("\\(([0-9a-fA-F-]{36})\\)"));
            const auto match = uuid.match(output);
            if (ok && match.hasMatch() && cable) {
                run({up(match.captured(1))}, done);
            } else {
                done(ok, output);
            }
        });
        return;
    }
    QList<Step> steps;
    if (m_mayEdit && isOff(*port)) {
        for (const Profile &p : std::as_const(own)) {
            if (p.bound() || p.uuid == own.constFirst().uuid) {
                steps.append(Step{{QStringLiteral("connection"), QStringLiteral("modify"), p.uuid, QStringLiteral("connection.autoconnect"), QStringLiteral("yes")}});
            }
        }
    }
    // With no cable in, it connects when one is.
    if (cable) {
        steps.append(up(own.constFirst().uuid));
    }
    if (steps.isEmpty()) {
        done(true, QString());
        return;
    }
    run(steps, done);
}

void WiredPorts::useFirst(const QString &interface)
{
    const Port *port = find(interface);
    if (!port || !m_busy.isEmpty() || port->active.isEmpty()) {
        return;
    }
    const auto metric = [](const QString &uuid, int value) {
        const QString text = QString::number(value);
        return Step{{QStringLiteral("connection"), QStringLiteral("modify"), uuid, QStringLiteral("ipv4.route-metric"), text,
                     QStringLiteral("ipv6.route-metric"), text}};
    };
    const auto reapply = [](const QString &name) { return Step{{QStringLiteral("device"), QStringLiteral("reapply"), name}}; };
    QList<Step> steps{metric(port->active, firstMetric), reapply(interface)};
    // Whichever was first before goes back to NetworkManager's own numbers.
    for (const Profile &p : std::as_const(m_profiles)) {
        const bool ahead = (p.metric4 >= 0 && p.metric4 <= firstMetric) || (p.metric6 >= 0 && p.metric6 <= firstMetric);
        if (p.uuid == port->active || !ahead) {
            continue;
        }
        steps.append(metric(p.uuid, -1));
        const QString where = inUseOn(p.uuid);
        if (!where.isEmpty()) {
            steps.append(reapply(where));
        }
    }
    const QString title = port->title;
    start(interface);
    QPointer<WiredPorts> self(this);
    run(steps, [self, title](bool ok, const QString &) {
        if (!self) {
            return;
        }
        self->finish();
        if (!ok) {
            Q_EMIT self->failed(tr("%1 was not changed").arg(title), tr("Wild OS could not change it. Try again."));
        }
    });
}
