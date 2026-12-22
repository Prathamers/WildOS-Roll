#include "noaddress.h"
#include "netshared.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QDir>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>

namespace
{
const QString stateFile = QStringLiteral("/run/wildos/network-address.json");
const QString managerPath = QStringLiteral("/org/freedesktop/NetworkManager");
const QString managerInterface = QStringLiteral("org.freedesktop.NetworkManager");
const QString deviceInterface = QStringLiteral("org.freedesktop.NetworkManager.Device");

// NMDeviceType
constexpr uint ethernet = 1;
constexpr uint wifi = 2;
// NMConnectivityState
constexpr uint unknown = 0;
constexpr uint portal = 2;
constexpr uint full = 4;

QVariantMap properties(const QString &path, const QString &interface)
{
    if (path.isEmpty() || path == QLatin1String("/")) {
        return {};
    }
    QDBusMessage call = QDBusMessage::createMethodCall(NetShared::nmService, path, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                       QStringLiteral("GetAll"));
    call << interface;
    const QDBusReply<QVariantMap> reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    return reply.isValid() ? reply.value() : QVariantMap();
}

QString pathOf(const QVariantMap &map, const QString &key)
{
    return map.value(key).value<QDBusObjectPath>().path();
}

QList<QHostAddress> addresses(const QVariantMap &config)
{
    QList<QHostAddress> list;
    for (const QVariantMap &entry : qdbus_cast<QList<QVariantMap>>(config.value(QStringLiteral("AddressData")))) {
        list.append(QHostAddress(entry.value(QStringLiteral("address")).toString()));
    }
    return list;
}

bool watchedType(uint type)
{
#ifdef WILDOS_WATCH_VETH
    // The network namespaces of a test rig have no other kind of cable.
    constexpr uint veth = 20;
    if (type == veth) {
        return true;
    }
#endif
    return type == ethernet || type == wifi;
}

// A phone or mobile hotspot on a USB cable: the link comes up as soon as it
// is plugged in, whether or not it is sharing anything.
bool tethered(const QString &driver)
{
    static const QStringList drivers{QStringLiteral("rndis_host"), QStringLiteral("cdc_ether"), QStringLiteral("cdc_ncm"),
                                     QStringLiteral("huawei_cdc_ncm"), QStringLiteral("cdc_eem"), QStringLiteral("cdc_mbim"),
                                     QStringLiteral("qmi_wwan"), QStringLiteral("ipheth")};
    return drivers.contains(driver);
}

// Set up to be given an IPv4 address: not by hand, not link-local on
// purpose, not this computer's own hotspot or a part of a bridge.
bool asksForAddress(const QString &profilePath)
{
    const NetShared::Profile p = NetShared::profile(profilePath);
    const QVariantMap ipv4 = p.value(QStringLiteral("ipv4"));
    const QString mode = p.value(QStringLiteral("802-11-wireless")).value(QStringLiteral("mode")).toString();
    // NM_SETTING_IP4_LINK_LOCAL_ENABLED and _FALLBACK
    const int linkLocal = ipv4.value(QStringLiteral("link-local")).toInt();
    return ipv4.value(QStringLiteral("method")).toString() == QLatin1String("auto") && linkLocal != 3 && linkLocal != 4
        && (mode.isEmpty() || mode == QLatin1String("infrastructure"));
}

// Whether NetworkManager would connect with this saved connection by itself.
bool connectsAlone(const QString &uuid)
{
    QDBusMessage call = QDBusMessage::createMethodCall(NetShared::nmService, managerPath + QStringLiteral("/Settings"),
                                                       QStringLiteral("org.freedesktop.NetworkManager.Settings"), QStringLiteral("GetConnectionByUuid"));
    call << uuid;
    const QDBusReply<QDBusObjectPath> reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    return !reply.isValid()
        || NetShared::profile(reply.value().path()).value(QStringLiteral("connection")).value(QStringLiteral("autoconnect"), true).toBool();
}
}

NoAddress::NoAddress(QObject *parent)
    : QObject(parent)
    , m_watch(QDateTime::currentSecsSinceEpoch())
{
    m_clock.start();
    m_soon.setSingleShot(true);
    m_soon.setInterval(200);
    connect(&m_soon, &QTimer::timeout, this, &NoAddress::look);
    // Also the only way to see an address run out on a network that is up.
    m_timer.setInterval(15000);
    connect(&m_timer, &QTimer::timeout, this, &NoAddress::look);
    m_timer.start();
    QDBusConnection::systemBus().connect(NetShared::nmService, QString(), deviceInterface, QStringLiteral("StateChanged"), this,
                                         SLOT(deviceStateChanged(uint, uint, uint, QDBusMessage)));
    look();
}

void NoAddress::deviceStateChanged(uint state, uint old, uint reason, const QDBusMessage &message)
{
    // Leaving a connection says why; what follows, on the way down, only
    // says "none".
    const bool leaving = state >= 110 || state <= 30;
    const bool gone = state <= 20 || !AddressWatch::stillTrying(reason);
    if (leaving && old != state && gone) {
        m_watch.stopped(m_names.value(message.path()));
    }
    m_soon.start();
}

void NoAddress::look()
{
    // One more than 0, which means "not waiting".
    const qint64 now = m_clock.elapsed() + 1;
    const QVariantMap manager = properties(managerPath, managerInterface);
    const QString primary = pathOf(manager, QStringLiteral("PrimaryConnection"));
    const bool online = manager.value(QStringLiteral("Connectivity")).toUInt() == full;
    QStringList present;
    for (const QDBusObjectPath &path : qdbus_cast<QList<QDBusObjectPath>>(manager.value(QStringLiteral("Devices")))) {
        const QVariantMap device = properties(path.path(), deviceInterface);
        const uint type = device.value(QStringLiteral("DeviceType")).toUInt();
        if (!watchedType(type) || !device.value(QStringLiteral("Managed")).toBool()
            || tethered(device.value(QStringLiteral("Driver")).toString())) {
            continue;
        }
        const QString name = device.value(QStringLiteral("Interface")).toString();
        present.append(name);
        m_names.insert(path.path(), name);

        AddressWatch::Look seen;
        seen.state = device.value(QStringLiteral("State")).toUInt();
        seen.wifi = type == wifi;
        const QString activePath = pathOf(device, QStringLiteral("ActiveConnection"));
        const QVariantMap active = properties(activePath, QStringLiteral("org.freedesktop.NetworkManager.Connection.Active"));
        seen.uuid = active.value(QStringLiteral("Uuid")).toString();
        seen.name = active.value(QStringLiteral("Id")).toString();
        for (const QHostAddress &a : addresses(properties(pathOf(device, QStringLiteral("Ip4Config")), QStringLiteral("org.freedesktop.NetworkManager.IP4Config")))) {
            seen.served = seen.served || !a.isLinkLocal();
        }
        if (!seen.served) {
            // Without a connectivity check NetworkManager calls any default
            // route online, even one with no address to use it from.
            const uint reach = device.value(QStringLiteral("Ip6Connectivity")).toUInt();
            const QVariantMap ip6 = properties(pathOf(device, QStringLiteral("Ip6Config")), QStringLiteral("org.freedesktop.NetworkManager.IP6Config"));
            bool global = false;
            for (const QHostAddress &a : addresses(ip6)) {
                global = global || a.isInSubnet(QHostAddress(QStringLiteral("2000::")), 3);
            }
            seen.served = global && !ip6.value(QStringLiteral("Gateway")).toString().isEmpty() && (reach == full || reach == portal || reach == unknown);
            // The profile is read only while it matters.
            seen.expected = !seen.uuid.isEmpty() && !(online && primary != activePath && primary != QLatin1String("/"))
                && asksForAddress(pathOf(active, QStringLiteral("Connection")));
            if (seen.expected) {
                m_alone[name] = connectsAlone(seen.uuid);
            }
        }
        const qint64 since = m_watch.waitingSince(name);
        if (since > 0 && now - since >= AddressWatch::refusedWait) {
            m_watch.setRefused(name, refused(name, now - since));
        }
        m_watch.see(name, seen, now);
        // Turned off between two attempts, which NetworkManager has nothing
        // to say about: no further attempt is coming. One the person starts
        // by hand each time still has its problem said for a while.
        if (seen.state <= 30 && m_alone.value(name) && m_watch.devices().contains(name) && !connectsAlone(m_watch.connection(name))) {
            m_watch.stopped(name);
        }
    }
    for (const QString &name : m_watch.devices()) {
        if (!present.contains(name)) {
            m_watch.stopped(name);
        }
    }
    const int next = m_watch.open() ? 2000 : 15000;
    if (m_timer.interval() != next) {
        m_timer.setInterval(next);
    }
    write();
}

bool NoAddress::refused(const QString &interface, qint64 since) const
{
    QProcess journal;
    journal.start(QStringLiteral("journalctl"),
                  {QStringLiteral("-q"), QStringLiteral("--no-pager"), QStringLiteral("-o"), QStringLiteral("cat"), QStringLiteral("-u"),
                   QStringLiteral("NetworkManager.service"), QStringLiteral("--since"),
                   QStringLiteral("@%1").arg(QDateTime::currentSecsSinceEpoch() - since / 1000 - 5)});
    if (!journal.waitForFinished(5000)) {
        journal.kill();
        journal.waitForFinished(1000);
        return false;
    }
    return AddressWatch::refusedInLog(QString::fromUtf8(journal.readAllStandardOutput()), interface);
}

void NoAddress::write()
{
    QJsonArray networks;
    for (const AddressWatch::Problem &p : m_watch.problems()) {
        networks.append(QJsonObject{{QStringLiteral("uuid"), p.uuid},
                                    {QStringLiteral("name"), p.name},
                                    {QStringLiteral("device"), p.device},
                                    {QStringLiteral("wifi"), p.wifi},
                                    {QStringLiteral("refused"), p.refused},
                                    {QStringLiteral("episode"), p.episode}});
    }
    const QByteArray text = QJsonDocument(QJsonObject{{QStringLiteral("networks"), networks}}).toJson(QJsonDocument::Compact) + '\n';
    if (text == m_written) {
        return;
    }
    QDir().mkpath(QStringLiteral("/run/wildos"));
    QSaveFile file(stateFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(text);
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
        if (file.commit()) {
            m_written = text;
        }
    }
}
