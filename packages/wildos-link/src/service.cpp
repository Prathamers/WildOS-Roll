#include "service.h"

#include "beacon.h"
#include "connection.h"
#include "crypto.h"
#include "discovery.h"
#include "offers.h"
#include "pairing.h"
#include "payload.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QHostInfo>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

#include <unistd.h>

namespace
{
constexpr quint16 PairingPort = 1717;
constexpr int PairingMs = 2 * 60 * 1000;
// A PC that stops answering nearby queries drops off the list after this.
constexpr int NearbyMs = 8 * 1000;
constexpr int PairingDialMs = 5 * 1000;
// How long a call from the other PC may still take when it turned this
// one's away for it.
constexpr int CrossedCallMs = 1500;
constexpr int MaxLookSeconds = 120;
constexpr int MaxApprovalSeconds = 60;
const QString ErrorPrefix = QStringLiteral("org.wildos.Link.Error.");

QString defaultName(const QString &type)
{
    const QString host = QHostInfo::localHostName();
    return host.isEmpty() ? (type == QLatin1String("phone") ? QStringLiteral("Phone") : QStringLiteral("Computer")) : host;
}

qint64 now()
{
    return QDateTime::currentMSecsSinceEpoch();
}

// Hands each incoming connection over as a QSslSocket that has not started
// its handshake, so Connection sets it up and checks the peer itself.
class SessionListener : public QTcpServer
{
public:
    using QTcpServer::QTcpServer;

protected:
    void incomingConnection(qintptr descriptor) override
    {
        auto *socket = new QSslSocket(this);
        if (socket->setSocketDescriptor(descriptor)) {
            addPendingConnection(socket);
        } else {
            delete socket;
        }
    }
};
}

Service::Service(Store *store, const QString &deviceType, quint16 port, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_deviceName(defaultName(deviceType))
    , m_deviceType(deviceType)
    , m_port(port)
{
    qDBusRegisterMetaType<DeviceList>();
}

bool Service::start(bool onBus)
{
    m_server = new SessionListener(this);
    connect(m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *raw = m_server->nextPendingConnection()) {
            auto *socket = qobject_cast<QSslSocket *>(raw);
            if (!socket) {
                raw->deleteLater();
                continue;
            }
            auto *connection = new Connection(socket, m_store, m_deviceName, m_deviceType, this);
            adopt(connection);
            if (m_offers) {
                connection->setAcceptStrangers(true);
                connect(connection, &Connection::strangerReady, this, [this, connection](const QByteArray &key) {
                    QSslSocket *stranger = connection->takeSocket();
                    m_unidentified.removeAll(connection);
                    connection->disconnect(this);
                    connection->deleteLater();
                    if (stranger && m_offers) {
                        m_offers->incoming(stranger, key);
                    }
                });
            }
            connection->startServer();
        }
    });
    if (!m_server->listen(QHostAddress::Any, m_port)) {
        qWarning("wildos-link: could not listen on port %u: %s", m_port, qPrintable(m_server->errorString()));
    }

    m_dialTimer = new QTimer(this);
    m_dialTimer->setInterval(30 * 1000);
    connect(m_dialTimer, &QTimer::timeout, this, &Service::dialAll);
    m_dialTimer->start();
    QTimer::singleShot(0, this, &Service::dialAll);

    m_pairingTimer = new QTimer(this);
    m_pairingTimer->setSingleShot(true);
    connect(m_pairingTimer, &QTimer::timeout, this, [this] {
        closePairing(QStringLiteral("timeout"));
    });

    if (m_discoveryPort != 0) {
        m_discovery = new Discovery(m_store, m_discoveryPort, this);
        if (m_deviceType == QLatin1String("desktop")) {
            m_discovery->setAnswer([this] {
                return QJsonObject{
                    {QStringLiteral("id"), m_store->deviceId()},
                    {QStringLiteral("name"), m_deviceName},
                    {QStringLiteral("type"), m_deviceType},
                    {QStringLiteral("port"), int(m_port)},
                    {QStringLiteral("pairing"), m_pairingServer != nullptr},
                };
            });
        }
        connect(m_discovery, &Discovery::found, this, &Service::onFound);
        connect(m_discovery, &Discovery::pairedAsking, this, &Service::onPairedAsking);
        m_discovery->start();
        m_nearbyTimer = new QTimer(this);
        m_nearbyTimer->setInterval(2000);
        connect(m_nearbyTimer, &QTimer::timeout, this, &Service::lookNearby);
    }

    if (!onBus) {
        return true;
    }
    // Only a desktop on a session takes file offers from PCs it is not
    // linked to: they need someone to ask.
    if (m_deviceType == QLatin1String("desktop")) {
        m_offers = new Offers(this);
        connect(m_offers, &Offers::finished, this, &Service::TransferFinished);
    }
    QDBusConnection bus = m_deviceType == QLatin1String("phone") ? QDBusConnection::systemBus() : QDBusConnection::sessionBus();
    if (!bus.registerObject(QStringLiteral("/org/wildos/Link"), this,
                            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals | QDBusConnection::ExportAllProperties)
        || !bus.registerService(QStringLiteral("org.wildos.Link"))) {
        qWarning("wildos-link: org.wildos.Link is taken or the bus is not there");
        return false;
    }
    return true;
}

QString Service::featureOf(const QString &type)
{
    static const QList<QPair<QString, QString>> prefixes = {
        {QStringLiteral("kdeconnect.notification"), QStringLiteral("notifications")},
        {QStringLiteral("kdeconnect.sms"), QStringLiteral("sms")},
        {QStringLiteral("kdeconnect.telephony"), QStringLiteral("telephony")},
        {QStringLiteral("wildos.call."), QStringLiteral("telephony")},
        {QStringLiteral("kdeconnect.clipboard"), QStringLiteral("clipboard")},
        {QStringLiteral("kdeconnect.share"), QStringLiteral("share")},
        {QStringLiteral("wildos.files."), QStringLiteral("share")},
        {QStringLiteral("wildos.hotspot."), QStringLiteral("hotspot")},
        {QStringLiteral("wildos.camera."), QStringLiteral("camera")},
        {QStringLiteral("kdeconnect.findmyphone"), QStringLiteral("findmyphone")},
        {QStringLiteral("kdeconnect.mpris"), QStringLiteral("mpris")},
        {QStringLiteral("kdeconnect.battery"), QStringLiteral("battery")},
        {QStringLiteral("kdeconnect.connectivity_report"), QStringLiteral("telephony")},
        {QStringLiteral("wildos.approve."), QStringLiteral("approve")},
        {QStringLiteral("wildos.lock."), QStringLiteral("lock")},
        {QStringLiteral("wildos.duress"), QStringLiteral("lock")},
        {QStringLiteral("wildos.live."), QStringLiteral("live")},
        {QStringLiteral("wildos.handoff."), QStringLiteral("handoff")},
        {QStringLiteral("wildos.appstream."), QStringLiteral("appstream")},
        {QStringLiteral("wildos.sync."), QStringLiteral("sync")},
        {QStringLiteral("wildos.backup."), QStringLiteral("backup")},
        {QStringLiteral("wildos.manage."), QStringLiteral("manage")},
        {QStringLiteral("wildos.automations."), QStringLiteral("automations")},
        // A small picture of the phone's screen for the Phone widget.
        {QStringLiteral("wildos.screen"), QStringLiteral("screen")},
    };
    for (const auto &[prefix, feature] : prefixes) {
        if (type.startsWith(prefix)) {
            return feature;
        }
    }
    return {};
}

void Service::error(const QString &name, const QString &message)
{
    if (calledFromDBus()) {
        sendErrorReply(ErrorPrefix + name, message);
    }
}

QVariantMap Service::describe(const DeviceRecord &record) const
{
    Connection *connection = connectionFor(record.id);
    const bool reachable = connection && connection->ready();
    QStringList usableNow;
    QVariantMap enabled;
    for (const QString &feature : Store::features()) {
        enabled.insert(feature, record.enabled.value(feature));
        if (reachable && usable(record.id, feature)) {
            usableNow.append(feature);
        }
    }
    return {
        {QStringLiteral("id"), record.id},
        {QStringLiteral("name"), record.name},
        {QStringLiteral("type"), record.type},
        {QStringLiteral("paired"), true},
        {QStringLiteral("reachable"), reachable},
        {QStringLiteral("presence"), reachable ? QStringLiteral("near") : QStringLiteral("unknown")},
        {QStringLiteral("protocolVersion"), uint(reachable ? connection->peerProtocolVersion() : 0)},
        {QStringLiteral("features"), usableNow},
        {QStringLiteral("enabled"), enabled},
        {QStringLiteral("battery"), m_battery.value(record.id, -1)},
        {QStringLiteral("charging"), m_charging.value(record.id)},
        // Bars 0 to 4 and the radio, -1 and empty while the phone reports no
        // mobile network.
        {QStringLiteral("signal"), reachable ? m_signal.value(record.id, -1) : -1},
        {QStringLiteral("network"), reachable ? m_network.value(record.id) : QString()},
        {QStringLiteral("lastSeen"), record.lastSeen},
        // Where it was last reached, empty before the first session.
        {QStringLiteral("address"), record.address},
        {QStringLiteral("formFactor"), record.formFactor},
        {QStringLiteral("identityKey"), QString::fromLatin1(record.identityKey.toBase64())},
    };
}

Connection *Service::connectionFor(const QString &id) const
{
    const auto it = m_connections.constFind(id);
    return it == m_connections.cend() ? nullptr : it->data();
}

bool Service::usable(const QString &id, const QString &feature) const
{
    if (feature.isEmpty()) {
        return true;
    }
    const DeviceRecord *record = m_store->device(id);
    Connection *connection = connectionFor(id);
    if (!record || !connection || !connection->ready()) {
        return false;
    }
    if (record->type == QLatin1String("desktop") && feature == QLatin1String("notifications")) {
        return accepts(id, feature, connection->peerFeatures());
    }
    return record->enabled.value(feature) && connection->peerFeatures().contains(feature);
}

bool Service::accepts(const QString &id, const QString &feature, const QStringList &peerFeatures) const
{
    const DeviceRecord *record = m_store->device(id);
    if (!record) {
        return false;
    }
    if (record->type == QLatin1String("desktop") && feature == QLatin1String("notifications")) {
        return record->enabled.value(feature) || peerFeatures.contains(feature);
    }
    return record->enabled.value(feature);
}

DeviceList Service::Devices()
{
    DeviceList list;
    for (const DeviceRecord &record : m_store->devices()) {
        list.append(describe(record));
    }
    return list;
}

QVariantMap Service::Device(const QString &id)
{
    const DeviceRecord *record = m_store->device(id);
    if (!record) {
        error(QStringLiteral("UnknownDevice"), id);
        return {};
    }
    return describe(*record);
}

void Service::adopt(Connection *connection)
{
    connection->setListenPort(m_port);
    connect(connection, &Connection::streamRequested, this, [this, connection](const Packet &first) {
        const QString id = connection->deviceId();
        QSslSocket *socket = connection->takeSocket();
        m_unidentified.removeAll(connection);
        connection->disconnect(this);
        connection->deleteLater();
        if (!socket) {
            return;
        }
        if (!m_streamHandler || !usable(id, featureOf(first.type))) {
            socket->abort();
            socket->deleteLater();
            return;
        }
        m_streamHandler(id, first, socket);
    });
    m_unidentified.append(connection);
    connect(connection, &Connection::established, this, [this, connection] {
        m_unidentified.removeAll(connection);
        const QString id = connection->deviceId();
        // Both sides may dial at once. Both then keep the same one: the
        // session the side with the lower device id dialled, or between
        // two the same way round, the newest.
        if (Connection *old = connectionFor(id); old && old != connection) {
            const bool lowerDials = m_store->deviceId() < id;
            if (old->ready() && old->outgoing() == lowerDials && connection->outgoing() != lowerDials) {
                connection->disconnect(this);
                connection->close();
                connection->deleteLater();
                return;
            }
            old->disconnect(this);
            old->close();
            old->deleteLater();
        }
        m_connections.insert(id, connection);
        m_store->setAddress(id, connection->peerAddress());
        if (!connection->peerFormFactor().isEmpty()) {
            m_store->setFormFactor(id, connection->peerFormFactor());
        }
        m_store->setLastSeen(id, now());
        announce(id);
        Q_EMIT PresenceChanged(id, QStringLiteral("near"));
    });
    connect(connection, &Connection::payloadRequested, this, [this, connection](qint64 packetId) {
        servePayload(connection, packetId);
    });
    connect(connection, &Connection::featuresChanged, this, [this, connection] {
        announce(connection->deviceId());
    });
    connect(connection, &Connection::packetReceived, this, [this, connection](const Packet &packet) {
        onPacket(connection, packet);
    });
    connect(connection, &Connection::closed, this, [this, connection] {
        m_unidentified.removeAll(connection);
        const QString id = connection->deviceId();
        if (!id.isEmpty() && connectionFor(id) == connection) {
            m_connections.remove(id);
            announce(id);
            Q_EMIT PresenceChanged(id, QStringLiteral("unknown"));
        }
        connection->deleteLater();
    });
}

void Service::dialAll()
{
    QList<DeviceRecord> lost;
    for (const DeviceRecord &record : m_store->devices()) {
        if (connectionFor(record.id)) {
            continue;
        }
        lost.append(record);
        if (!record.address.isEmpty()) {
            dial(record.address, m_peerPort);
        }
    }
    // The stored address may be someone else's by now; asking the network
    // finds the device wherever it is.
    if (m_discovery && !lost.isEmpty()) {
        m_discovery->query(lost, m_port, false);
    }
}

void Service::dial(const QString &address, quint16 port)
{
    auto *socket = new QSslSocket;
    auto *connection = new Connection(socket, m_store, m_deviceName, m_deviceType, this);
    adopt(connection);
    connection->startClient(address, port);
}

void Service::onPairedAsking(const QString &id, const QHostAddress &address, quint16 port)
{
    // Once per device every ten seconds, however often it asks; the TLS
    // session then checks the key as for any other dial.
    const qint64 last = m_seekDials.value(id);
    if (connectionFor(id) || now() - last < 10 * 1000) {
        return;
    }
    m_seekDials.insert(id, now());
    qInfo("wildos-link: %s asked for this device from %s", qPrintable(id), qPrintable(address.toString()));
    dial(address.toString(), port);
}

bool Service::looking() const
{
    return (m_pairingServer != nullptr) || now() < m_lookUntil;
}

void Service::lookNearby()
{
    bool changed = false;
    for (auto it = m_nearby.begin(); it != m_nearby.end();) {
        if (!looking() || now() - it->seen > NearbyMs) {
            it = m_nearby.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) {
        Q_EMIT NearbyChanged(Nearby());
    }
    if (!looking()) {
        m_nearbyTimer->stop();
        return;
    }
    m_discovery->query({}, m_port, true);
}

void Service::onFound(const QJsonObject &here, const QHostAddress &address)
{
    if (!looking()) {
        return;
    }
    NearbyDevice device;
    device.id = here.value(QStringLiteral("id")).toString();
    device.name = here.value(QStringLiteral("name")).toString().simplified().left(64);
    device.type = here.value(QStringLiteral("type")).toString();
    device.address = address.toString();
    device.port = quint16(here.value(QStringLiteral("port")).toInt());
    device.pairing = here.value(QStringLiteral("pairing")).toBool();
    device.seen = now();
    if (device.id.size() != 32 || device.name.isEmpty() || device.type != QLatin1String("desktop") || device.port == 0 || m_nearby.size() > 64) {
        return;
    }
    const auto old = m_nearby.constFind(device.id);
    const bool changed = old == m_nearby.cend() || old->name != device.name || old->address != device.address || old->pairing != device.pairing;
    m_nearby.insert(device.id, device);
    if (changed) {
        Q_EMIT NearbyChanged(Nearby());
    }
}

DeviceList Service::Nearby()
{
    DeviceList list;
    for (const NearbyDevice &device : std::as_const(m_nearby)) {
        list.append({
            {QStringLiteral("id"), device.id},
            {QStringLiteral("name"), device.name},
            {QStringLiteral("type"), device.type},
            {QStringLiteral("address"), device.address},
            {QStringLiteral("pairing"), device.pairing},
            {QStringLiteral("linked"), m_store->device(device.id) != nullptr},
        });
    }
    return list;
}

void Service::FindNearby(uint seconds)
{
    if (!m_discovery) {
        error(QStringLiteral("NotReachable"), QStringLiteral("Finding devices on the network is off"));
        return;
    }
    m_lookUntil = seconds == 0 ? 0 : now() + qint64(qMin(seconds, uint(MaxLookSeconds))) * 1000;
    if (looking() && !m_nearbyTimer->isActive()) {
        m_nearbyTimer->start();
        lookNearby();
    } else if (!looking()) {
        lookNearby();
    }
}

QString Service::PairWith(const QString &nearbyId)
{
    const auto it = m_nearby.constFind(nearbyId);
    if (it == m_nearby.cend() || !it->pairing) {
        error(QStringLiteral("NotReachable"), QStringLiteral("That PC is not in reach with Link a device open"));
        return {};
    }
    if (!m_pairingOpen) {
        error(QStringLiteral("NoPairing"), QStringLiteral("Open pairing first"));
        return {};
    }
    if (m_pairing) {
        error(QStringLiteral("Busy"), QStringLiteral("Already pairing"));
        return {};
    }
    m_pairingTimer->start(PairingMs);
    dialPairing(QHostAddress(it->address), PairingPort, it->id);
    return m_pairingId;
}

QString Service::OfferFile(const QString &nearbyId, const QDBusUnixFileDescriptor &payload, qint64 size, const QString &filename)
{
    const auto it = m_nearby.constFind(nearbyId);
    if (!m_offers || it == m_nearby.cend()) {
        error(QStringLiteral("NotReachable"), QStringLiteral("That PC is not in reach"));
        return {};
    }
    const QString name = QFileInfo(filename).fileName().left(200);
    if (size <= 0 || !payload.isValid() || name.isEmpty()) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("A file, its size and its name are needed"));
        return {};
    }
    auto *file = new QFile;
    if (!file->open(::dup(payload.fileDescriptor()), QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        delete file;
        error(QStringLiteral("InvalidArgument"), QStringLiteral("The file cannot be read"));
        return {};
    }
    return m_offers->offer(it->id, it->name, QHostAddress(it->address), it->port, file, size, name);
}

void Service::announce(const QString &id)
{
    if (const DeviceRecord *record = m_store->device(id)) {
        Q_EMIT DeviceChanged(id, describe(*record));
    }
}

void Service::onPacket(Connection *connection, const Packet &packet)
{
    const QString id = connection->deviceId();
    m_store->setLastSeen(id, now());
    if (packet.type == PacketType::Unpair) {
        forget(id, false);
        return;
    }
    const QString feature = featureOf(packet.type);
    // A packet for a feature this side has switched off is dropped.
    if (!feature.isEmpty() && !accepts(id, feature, connection->peerFeatures())) {
        return;
    }
    if (packet.type == PacketType::ApproveResponse) {
        onApprovalResponse(id, packet);
        return;
    }
    if (packet.type == PacketType::ApproveRequest) {
        onApprovalRequest(id, packet);
        return;
    }
    if (packet.type == PacketType::Battery) {
        m_battery.insert(id, packet.body.value(QStringLiteral("currentCharge")).toInt(-1));
        m_charging.insert(id, packet.body.value(QStringLiteral("isCharging")).toBool());
        announce(id);
    }
    if (packet.type == PacketType::Connectivity) {
        // One entry per SIM; the first is the one shown.
        const QJsonObject strengths = packet.body.value(QStringLiteral("signalStrengths")).toObject();
        const QJsonObject first = strengths.isEmpty() ? QJsonObject() : strengths.begin().value().toObject();
        m_signal.insert(id, first.isEmpty() ? -1 : first.value(QStringLiteral("signalStrength")).toInt(-1));
        m_network.insert(id, first.value(QStringLiteral("networkType")).toString());
        announce(id);
    }
    if (packet.payloadSize > 0) {
        const quint16 port = quint16(packet.payloadTransferInfo.value(QStringLiteral("port")).toInt(m_peerPort));
        m_incoming.insert(id + QLatin1Char(':') + QString::number(packet.id), {packet.payloadSize, port, now() + 60 * 1000});
        for (auto it = m_incoming.begin(); it != m_incoming.end();) {
            it = it->expiresAt < now() ? m_incoming.erase(it) : std::next(it);
        }
    }
    Q_EMIT PacketReceived(packet.type, id, QString::fromUtf8(QJsonDocument(packet.body).toJson(QJsonDocument::Compact)), packet.id,
                          packet.payloadSize != 0);
}

QString Service::Pair(const QString &transport)
{
    // Pairing mode is the same whichever is asked for: the computer listens
    // on 1717 and advertises over Bluetooth LE, and the phone dials it,
    // found by that advertisement or as the far end of the USB link.
    // "network" is the same again, and lets another PC on the network find
    // this one (PairWith on that PC).
    if (transport != QLatin1String("usb") && transport != QLatin1String("bluetooth") && transport != QLatin1String("network")) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("transport is \"bluetooth\", \"usb\" or \"network\""));
        return {};
    }
    if (m_pairingOpen) {
        m_pairingTimer->start(PairingMs);
        // Whoever asks again starts from an empty list, and one that has not
        // changed would never be sent.
        if (!m_nearby.isEmpty()) {
            Q_EMIT NearbyChanged(Nearby());
        }
        return m_pairingId;
    }
    const bool dials = m_deviceType == QLatin1String("phone");
    if (!dials) {
        m_pairingServer = new QTcpServer(this);
        if (!m_pairingServer->listen(QHostAddress::Any, PairingPort)) {
            error(QStringLiteral("Busy"), m_pairingServer->errorString());
            m_pairingServer->deleteLater();
            m_pairingServer = nullptr;
            return {};
        }
    }
    m_pairingId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_pairingOpen = true;
    m_pairingTimer->start(PairingMs);
    if (dials) {
        m_beaconScan = new BeaconScan(this);
        connect(m_beaconScan, &BeaconScan::found, this, [this](const QHostAddress &address, quint16 port) {
            dialPairing(address, port);
        });
        m_usbDialTimer = new QTimer(this);
        m_usbDialTimer->setInterval(3000);
        connect(m_usbDialTimer, &QTimer::timeout, this, &Service::dialUsbPeer);
        m_usbDialTimer->start();
        QTimer::singleShot(0, this, &Service::dialUsbPeer);
    } else {
        m_beaconAdvert = new BeaconAdvert(PairingPort, this);
        connect(m_pairingServer, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = m_pairingServer ? m_pairingServer->nextPendingConnection() : nullptr) {
                startPairing(socket, false);
            }
        });
        // Other PCs in Link a device show up to pick from, and this one
        // shows up on theirs. What the last look found is said again, as above.
        if (!m_nearby.isEmpty()) {
            Q_EMIT NearbyChanged(Nearby());
        }
        if (m_nearbyTimer && !m_nearbyTimer->isActive()) {
            m_nearbyTimer->start();
            QTimer::singleShot(0, this, &Service::lookNearby);
        }
    }
    Q_EMIT PairingChanged(true);
    return m_pairingId;
}

void Service::startPairing(QTcpSocket *socket, bool initiator, const QString &chosen)
{
    // Both people may press Link at the same moment, and each PC then has a
    // call out when the other's comes in. Each dropping one of the two would
    // end both, so the call from the PC with the lower device id is the one
    // that counts: that PC goes with its own, and the other holds on to the
    // call that came in, for when its own is refused.
    if (m_pairingOpen && m_pairing) {
        if (!initiator && !m_heldCaller && !m_pairingChosen.isEmpty() && m_pairingChosen < m_store->deviceId()) {
            socket->setParent(this);
            m_heldCaller = socket;
            return;
        }
        if (initiator && m_store->deviceId() < chosen && m_pairingChosen.isEmpty() && !m_pairing->begun()) {
            m_pairing->disconnect(this);
            // At once: until it is gone it would still answer, and the other
            // PC would show a code for a call about to end.
            delete m_pairing;
        }
    }
    // One pairing at a time; later callers are turned away.
    if (m_pairing || !m_pairingOpen) {
        socket->abort();
        socket->deleteLater();
        return;
    }
    const QString pairingId = m_pairingId;
    m_pairing = new Pairing(socket, initiator, m_store->identity(), m_deviceName, m_deviceType, this);
    m_pairingChosen = chosen;
    connect(m_pairing, &Pairing::codeReady, this, [this, pairingId](const QString &code, const QString &name, const QString &type) {
        m_pairingChosen.clear();
        dropHeldCaller();
        Q_EMIT PairingCode(pairingId, code, name, type);
    });
    connect(m_pairing, &Pairing::succeeded, this, [this, pairingId](const PairedPeer &peer) {
        DeviceRecord record;
        record.id = peer.id;
        record.name = peer.name;
        record.type = peer.type;
        record.identityKey = peer.identityKey;
        record.pairSecret = peer.pairSecret;
        record.address = peer.address;
        m_store->add(record);
        announce(peer.id);
        Q_EMIT PairingFinished(pairingId, peer.id, QString());
        closePairing(QString());
        QTimer::singleShot(500, this, &Service::dialAll);
    });
    connect(m_pairing, &Pairing::failed, this, [this, pairingId](const QString &reason) {
        const bool crossed = reason == QLatin1String("closed") && (!m_pairingChosen.isEmpty() || (m_pairing && !m_pairing->begun()));
        if (m_pairing) {
            m_pairing->deleteLater();
            m_pairing = nullptr;
        }
        m_pairingChosen.clear();
        if (!crossed) {
            dropHeldCaller();
            Q_EMIT PairingFinished(pairingId, QString(), reason);
            return;
        }
        if (m_heldCaller && m_heldCaller->state() == QAbstractSocket::ConnectedState) {
            QTcpSocket *held = m_heldCaller;
            m_heldCaller = nullptr;
            startPairing(held, false);
            return;
        }
        dropHeldCaller();
        QTimer::singleShot(CrossedCallMs, this, [this, pairingId, reason] {
            if (m_pairingOpen && m_pairingId == pairingId && !m_pairing) {
                Q_EMIT PairingFinished(pairingId, QString(), reason);
            }
        });
    });
    m_pairing->start();
}

void Service::dropHeldCaller()
{
    if (m_heldCaller) {
        m_heldCaller->abort();
        m_heldCaller->deleteLater();
        m_heldCaller = nullptr;
    }
}

// The phone opens the pairing connection to a computer in pairing mode. A
// computer that is not listening (yet) costs nothing: the next
// advertisement or USB retry dials again. A PC somebody chose is dialled
// once, so they are told when it does not answer.
void Service::dialPairing(const QHostAddress &address, quint16 port, const QString &chosen)
{
    const QString key = address.toString() + QLatin1Char(':') + QString::number(port);
    if (!m_pairingOpen || m_pairing || m_pairingDials.contains(key)) {
        return;
    }
    m_pairingDials.insert(key);
    qInfo("wildos-link: dialling %s for pairing", qPrintable(key));
    auto *socket = new QTcpSocket(this);
    auto *limit = new QTimer(socket);
    limit->setSingleShot(true);
    connect(socket, &QTcpSocket::connected, this, [this, socket, limit, key, chosen] {
        limit->stop();
        m_pairingDials.remove(key);
        socket->disconnect(this);
        startPairing(socket, true, chosen);
    });
    const auto giveUp = [this, socket, limit, key, chosen, pairingId = m_pairingId] {
        m_pairingDials.remove(key);
        limit->stop();
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
        if (!chosen.isEmpty() && m_pairingOpen && m_pairingId == pairingId && !m_pairing) {
            Q_EMIT PairingFinished(pairingId, QString(), QStringLiteral("unreachable"));
        }
    };
    connect(socket, &QTcpSocket::errorOccurred, this, giveUp);
    // A firewall that drops the call says nothing, and neither does abort():
    // the address has to be let go of here, or it is never dialled again.
    connect(limit, &QTimer::timeout, this, giveUp);
    limit->start(PairingDialMs);
    socket->connectToHost(address, port);
}

// Wild OS Mobile's USB network (wildos-link-usb) is a /30 with the phone at
// one end and the computer at the other, so the computer's address follows
// from the phone's.
void Service::dialUsbPeer()
{
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &interface : interfaces) {
        // Debian names USB network adapters after their MAC (enx...), not usb0.
        const QString device = QFileInfo(QStringLiteral("/sys/class/net/%1/device").arg(interface.name())).canonicalFilePath();
        if (!device.contains(QLatin1String("/usb")) || !(interface.flags() & QNetworkInterface::IsUp)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            const QHostAddress own = entry.ip();
            if (own.protocol() != QAbstractSocket::IPv4Protocol || entry.prefixLength() != 30) {
                continue;
            }
            const quint32 network = own.toIPv4Address() & ~quint32(3);
            const quint32 host = own.toIPv4Address() == network + 1 ? network + 2 : network + 1;
            dialPairing(QHostAddress(host), PairingPort);
        }
    }
}

void Service::ConfirmPairing(const QString &pairingId, bool accept)
{
    if (!m_pairingOpen || pairingId != m_pairingId || !m_pairing) {
        error(QStringLiteral("NoPairing"), pairingId);
        return;
    }
    m_pairing->confirm(accept);
}

void Service::CancelPairing()
{
    closePairing(QStringLiteral("cancelled"));
}

void Service::closePairing(const QString &reason)
{
    if (!m_pairingOpen) {
        return;
    }
    if (m_pairing && !reason.isEmpty()) {
        Q_EMIT PairingFinished(m_pairingId, QString(), reason);
    }
    if (m_pairing) {
        m_pairing->disconnect(this);
        m_pairing->deleteLater();
        m_pairing = nullptr;
    }
    m_pairingChosen.clear();
    dropHeldCaller();
    if (m_pairingServer) {
        m_pairingServer->close();
        m_pairingServer->deleteLater();
        m_pairingServer = nullptr;
    }
    delete m_beaconAdvert;
    delete m_beaconScan;
    if (m_usbDialTimer) {
        m_usbDialTimer->deleteLater();
        m_usbDialTimer = nullptr;
    }
    m_pairingTimer->stop();
    m_pairingOpen = false;
    Q_EMIT PairingChanged(false);
}

void Service::Unpair(const QString &id)
{
    if (!m_store->device(id)) {
        error(QStringLiteral("UnknownDevice"), id);
        return;
    }
    forget(id, true);
}

void Service::forget(const QString &id, bool tellPeer)
{
    if (Connection *connection = connectionFor(id)) {
        if (tellPeer) {
            connection->send(Packet::make(PacketType::Unpair));
        }
        m_connections.remove(id);
        connection->disconnect(this);
        connection->close();
        connection->deleteLater();
    }
    m_store->remove(id);
    // A phone that may approve admin prompts stops being able to the
    // moment it is unpaired, from either side (no password needed to take
    // that away), so pairing it again never brings the approval back.
    const QString approver = QStringLiteral("/etc/wildos/link-approvers/%1/%2.pub").arg(::getuid()).arg(id);
    if (m_deviceType == QLatin1String("desktop") && QFile::exists(approver)) {
        QProcess::startDetached(QStringLiteral("pkexec"), {QStringLiteral("/usr/libexec/wildos/wildos-link-approvers-remove"), id});
    }
    Q_EMIT DeviceRemoved(id);
}

void Service::SetFeature(const QString &id, const QString &feature, bool enabled)
{
    if (!m_store->device(id)) {
        error(QStringLiteral("UnknownDevice"), id);
        return;
    }
    if (!Store::features().contains(feature)) {
        error(QStringLiteral("InvalidArgument"), feature);
        return;
    }
    m_store->setEnabled(id, feature, enabled);
    // The peer learns the new set from a fresh identity packet.
    if (Connection *connection = connectionFor(id)) {
        connection->resendIdentity();
    }
    announce(id);
}

void Service::SetDeviceName(const QString &name)
{
    const QString tidy = name.simplified().left(64);
    if (tidy.isEmpty()) {
        error(QStringLiteral("InvalidArgument"), name);
        return;
    }
    m_deviceName = tidy;
}

qint64 Service::Send(const QString &id, const QString &type, const QString &body)
{
    if (!m_store->device(id)) {
        error(QStringLiteral("UnknownDevice"), id);
        return 0;
    }
    Connection *connection = connectionFor(id);
    if (!connection || !connection->ready()) {
        error(QStringLiteral("NotReachable"), id);
        return 0;
    }
    if (type == PacketType::Identity || type == PacketType::Unpair || type.startsWith(QLatin1String("wildos.pair.")) || type.startsWith(QLatin1String("wildos.approve."))) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("%1 is sent by the daemon itself").arg(type));
        return 0;
    }
    if (!usable(id, featureOf(type))) {
        error(QStringLiteral("FeatureOff"), type);
        return 0;
    }
    QJsonParseError parse;
    const QJsonDocument document = QJsonDocument::fromJson(body.toUtf8(), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("body is not a JSON object"));
        return 0;
    }
    const Packet packet = Packet::make(type, document.object());
    connection->send(packet);
    for (const SendObserver &observer : std::as_const(m_sendObservers)) {
        observer(id, packet);
    }
    return packet.id;
}

bool Service::sendPacket(const QString &id, const Packet &packet)
{
    Connection *connection = connectionFor(id);
    if (!connection || !connection->ready() || !usable(id, featureOf(packet.type))) {
        return false;
    }
    return connection->send(packet);
}

qint64 Service::sendWithPayload(const QString &id, Packet packet, QIODevice *source, qint64 size)
{
    Connection *connection = connectionFor(id);
    if (!connection || !connection->ready() || !usable(id, featureOf(packet.type)) || size <= 0) {
        delete source;
        return 0;
    }
    while (m_outgoing.contains(packet.id)) {
        ++packet.id;
    }
    packet.payloadSize = size;
    packet.payloadTransferInfo = {{QStringLiteral("port"), int(m_port)}};
    source->setParent(this);
    m_outgoing.insert(packet.id, {id, source, size});
    // Not fetched in ten minutes, it is dropped.
    const qint64 packetId = packet.id;
    QTimer::singleShot(10 * 60 * 1000, this, [this, packetId] {
        const auto it = m_outgoing.find(packetId);
        if (it != m_outgoing.end()) {
            delete it->source;
            m_outgoing.erase(it);
        }
    });
    connection->send(packet);
    return packet.id;
}

void Service::servePayload(Connection *connection, qint64 packetId)
{
    const auto it = m_outgoing.find(packetId);
    // Only the device it was sent to may fetch it, and only once.
    if (it == m_outgoing.end() || it->deviceId != connection->deviceId()) {
        connection->close();
        return;
    }
    const Outgoing out = it.value();
    m_outgoing.erase(it);
    connection->streamPayload(out.source, out.size);
}

void Service::fetchPayload(const QString &id, qint64 packetId, QIODevice *target, std::function<void(bool, const QString &)> done)
{
    const QString key = id + QLatin1Char(':') + QString::number(packetId);
    const auto it = m_incoming.constFind(key);
    const DeviceRecord *device = m_store->device(id);
    if (it == m_incoming.cend() || it->expiresAt < now() || !device) {
        done(false, QStringLiteral("That payload is gone"));
        return;
    }
    const Incoming incoming = it.value();
    m_incoming.remove(key);
    Connection *connection = connectionFor(id);
    const QString host = connection ? connection->peerAddress() : device->address;
    auto *fetch = new PayloadFetch(m_store, m_deviceName, device->identityKey, host, incoming.port, packetId, incoming.size, target, this);
    connect(fetch, &PayloadFetch::finished, this, [done](bool ok, const QString &message) {
        done(ok, message);
    });
    fetch->start();
}

void Service::openStream(const QString &id, const Packet &first, std::function<void(QSslSocket *)> done)
{
    Connection *connection = connectionFor(id);
    const DeviceRecord *device = m_store->device(id);
    if (!connection || !connection->ready() || !device || !usable(id, featureOf(first.type))) {
        done(nullptr);
        return;
    }
    const QByteArray key = device->identityKey;
    const quint16 port = connection->peerListenPort() ? connection->peerListenPort() : m_peerPort;
    auto *socket = new QSslSocket(this);
    socket->setSslConfiguration(Connection::tlsConfiguration(m_store, m_deviceName));
    auto finished = std::make_shared<bool>(false);
    auto finish = [socket, done, finished](bool ok) {
        if (*finished) {
            return;
        }
        *finished = true;
        socket->disconnect();
        if (!ok) {
            socket->abort();
            socket->deleteLater();
        }
        done(ok ? socket : nullptr);
    };
    connect(socket, &QSslSocket::sslErrors, socket, [socket] {
        socket->ignoreSslErrors();
    });
    connect(socket, &QSslSocket::encrypted, this, [socket, key, first, finish] {
        if (Crypto::certificatePublicRaw(socket->peerCertificate()) != key) {
            finish(false);
            return;
        }
        socket->write(first.serialise());
        finish(true);
    });
    connect(socket, &QSslSocket::errorOccurred, this, [finish] {
        finish(false);
    });
    QTimer::singleShot(10000, socket, [finish] {
        finish(false);
    });
    socket->connectToHostEncrypted(connection->peerAddress(), port, QStringLiteral("wildos-link"));
}

qint64 Service::SendPayload(const QString &id, const QString &type, const QString &body, const QDBusUnixFileDescriptor &payload, qint64 size)
{
    if (!m_store->device(id)) {
        error(QStringLiteral("UnknownDevice"), id);
        return 0;
    }
    if (size <= 0 || !payload.isValid()) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("A payload needs a file and its size; streams come with the camera"));
        return 0;
    }
    if (!usable(id, featureOf(type))) {
        error(connectionFor(id) ? QStringLiteral("FeatureOff") : QStringLiteral("NotReachable"), type);
        return 0;
    }
    const QJsonDocument document = QJsonDocument::fromJson(body.toUtf8());
    if (!document.isObject()) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("body is not a JSON object"));
        return 0;
    }
    auto *file = new QFile;
    if (!file->open(::dup(payload.fileDescriptor()), QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        delete file;
        error(QStringLiteral("InvalidArgument"), QStringLiteral("The file cannot be read"));
        return 0;
    }
    return sendWithPayload(id, Packet::make(type, document.object()), file, size);
}

void Service::FetchPayload(const QString &id, qint64 packetId, const QDBusUnixFileDescriptor &target)
{
    auto *file = new QFile(this);
    if (!target.isValid() || !file->open(::dup(target.fileDescriptor()), QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
        delete file;
        error(QStringLiteral("InvalidArgument"), QStringLiteral("The target cannot be written"));
        return;
    }
    // The reply waits until the payload is written.
    setDelayedReply(true);
    const QDBusMessage call = message();
    QDBusConnection bus = connection();
    fetchPayload(id, packetId, file, [call, file, bus](bool ok, const QString &message) mutable {
        file->close();
        file->deleteLater();
        bus.send(ok ? call.createReply() : call.createErrorReply(ErrorPrefix + QStringLiteral("NotReachable"), message));
    });
}

QString Service::RequestApproval(const QString &kind, const QString &title, const QString &changes, const QString &source, uint timeout)
{
    static const QStringList kinds = {QStringLiteral("admin"), QStringLiteral("signin"), QStringLiteral("unlock"), QStringLiteral("ssh")};
    if (!kinds.contains(kind) || title.isEmpty()) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("kind is admin, signin, unlock or ssh, and title is needed"));
        return {};
    }
    QString phone;
    for (const DeviceRecord &record : m_store->devices()) {
        if (record.type == QLatin1String("phone") && usable(record.id, QStringLiteral("approve"))) {
            phone = record.id;
            break;
        }
    }
    if (phone.isEmpty()) {
        error(QStringLiteral("NotReachable"), QStringLiteral("No paired phone with approval on is reachable"));
        return {};
    }
    const int seconds = int(qBound(5u, timeout, uint(MaxApprovalSeconds)));
    const QString reqId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject request{
        {QStringLiteral("reqId"), reqId},
        {QStringLiteral("nonce"), QString::fromLatin1(Crypto::randomBytes(32).toBase64())},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("title"), title.left(200)},
        {QStringLiteral("changes"), changes.left(500)},
        {QStringLiteral("source"), source.left(200)},
        {QStringLiteral("expiresAt"), now() + seconds * 1000},
    };
    PendingApproval pending;
    pending.deviceId = phone;
    pending.request = request;
    pending.timer = new QTimer(this);
    pending.timer->setSingleShot(true);
    connect(pending.timer, &QTimer::timeout, this, [this, reqId] {
        finishApproval(reqId, QStringLiteral("timeout"));
    });
    pending.timer->start(seconds * 1000);
    m_pendingApprovals.insert(reqId, pending);
    connectionFor(phone)->send(Packet::make(PacketType::ApproveRequest, request));
    return reqId;
}

QString Service::RelayApproval(const QString &deviceId, const QString &request)
{
    const QJsonObject body = QJsonDocument::fromJson(request.toUtf8()).object();
    const QString reqId = body.value(QStringLiteral("reqId")).toString();
    const qint64 expiresAt = body.value(QStringLiteral("expiresAt")).toInteger();
    static const QStringList kinds = {QStringLiteral("admin"), QStringLiteral("signin"), QStringLiteral("unlock"), QStringLiteral("ssh")};
    if (reqId.isEmpty() || reqId.size() > 64 || m_relayed.contains(reqId) || m_pendingApprovals.contains(reqId)
        || QByteArray::fromBase64(body.value(QStringLiteral("nonce")).toString().toLatin1()).size() != 32
        || !kinds.contains(body.value(QStringLiteral("kind")).toString()) || expiresAt <= now()
        || expiresAt > now() + MaxApprovalSeconds * 1000) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("Not a complete approval request"));
        return {};
    }
    const DeviceRecord *device = m_store->device(deviceId);
    if (!device || device->type != QLatin1String("phone")) {
        error(QStringLiteral("UnknownDevice"), deviceId);
        return {};
    }
    if (!usable(deviceId, QStringLiteral("approve"))) {
        error(QStringLiteral("NotReachable"), deviceId);
        return {};
    }
    setDelayedReply(true);
    RelayedApproval relayed;
    relayed.deviceId = deviceId;
    relayed.call = message();
    relayed.bus = connection();
    relayed.timer = new QTimer(this);
    relayed.timer->setSingleShot(true);
    connect(relayed.timer, &QTimer::timeout, this, [this, reqId] {
        const auto it = m_relayed.find(reqId);
        if (it == m_relayed.end()) {
            return;
        }
        it->bus.send(it->call.createErrorReply(ErrorPrefix + QStringLiteral("Denied"), QStringLiteral("The phone did not answer in time")));
        it->timer->deleteLater();
        m_relayed.erase(it);
    });
    relayed.timer->start(int(expiresAt - now()));
    m_relayed.insert(reqId, relayed);
    connectionFor(deviceId)->send(Packet::make(PacketType::ApproveRequest, body));
    return {};
}

void Service::CancelApproval(const QString &reqId)
{
    if (const auto it = m_relayed.find(reqId); it != m_relayed.end()) {
        it->bus.send(it->call.createErrorReply(ErrorPrefix + QStringLiteral("Denied"), QStringLiteral("Withdrawn")));
        it->timer->deleteLater();
        m_relayed.erase(it);
        return;
    }
    finishApproval(reqId, QStringLiteral("cancelled"));
}

void Service::finishApproval(const QString &reqId, const QString &decision)
{
    const auto it = m_pendingApprovals.find(reqId);
    if (it == m_pendingApprovals.end()) {
        return;
    }
    it->timer->deleteLater();
    m_pendingApprovals.erase(it);
    m_usedApprovals.insert(reqId);
    Q_EMIT ApprovalFinished(reqId, decision);
}

// The desktop accepts only a response with a matching reqId and nonce, from
// the phone the request went to, signed by that phone's identity key over
// the canonical request body followed by the decision, not expired and
// used once. Anything else counts as deny.
void Service::onApprovalResponse(const QString &deviceId, const Packet &packet)
{
    const QString reqId = packet.body.value(QStringLiteral("reqId")).toString();
    // A relayed request goes back to its root helper as it came, unchecked:
    // the helper checks the signature against the key it holds.
    if (const auto relay = m_relayed.find(reqId); relay != m_relayed.end() && relay->deviceId == deviceId) {
        RelayedApproval relayed = relay.value();
        m_relayed.erase(relay);
        relayed.timer->deleteLater();
        relayed.bus.send(relayed.call.createReply(QString::fromUtf8(QJsonDocument(packet.body).toJson(QJsonDocument::Compact))));
        return;
    }
    const auto it = m_pendingApprovals.constFind(reqId);
    if (it == m_pendingApprovals.cend() || m_usedApprovals.contains(reqId)) {
        return;
    }
    const QJsonObject request = it->request;
    const QString decision = packet.body.value(QStringLiteral("decision")).toString();
    const QByteArray signature = QByteArray::fromBase64(packet.body.value(QStringLiteral("sig")).toString().toLatin1());
    const DeviceRecord *phone = m_store->device(deviceId);
    const bool valid = phone && it->deviceId == deviceId
        && packet.body.value(QStringLiteral("nonce")).toString() == request.value(QStringLiteral("nonce")).toString()
        && now() <= request.value(QStringLiteral("expiresAt")).toInteger()
        && (decision == QLatin1String("approve") || decision == QLatin1String("deny"))
        && Crypto::verify(phone->identityKey, Crypto::canonicalJson(request) + decision.toUtf8(), signature);
    finishApproval(reqId, valid && decision == QLatin1String("approve") ? QStringLiteral("approve") : QStringLiteral("deny"));
}

void Service::onApprovalRequest(const QString &deviceId, const Packet &packet)
{
    const QJsonObject request = packet.body;
    const QString reqId = request.value(QStringLiteral("reqId")).toString();
    const qint64 expiresAt = request.value(QStringLiteral("expiresAt")).toInteger();
    // At most 60 seconds ahead, with a little room for clocks that differ.
    if (reqId.isEmpty() || expiresAt < now() || expiresAt > now() + (MaxApprovalSeconds + 5) * 1000
        || QByteArray::fromBase64(request.value(QStringLiteral("nonce")).toString().toLatin1()).size() != 32
        || m_incomingApprovals.contains(reqId)) {
        return;
    }
    m_incomingApprovals.insert(reqId, {deviceId, request});
    QTimer::singleShot(int(qMax<qint64>(0, expiresAt - now())), this, [this, reqId] {
        m_incomingApprovals.remove(reqId);
    });
    QVariantMap shown = request.toVariantMap();
    shown.remove(QStringLiteral("nonce"));
    shown.insert(QStringLiteral("from"), deviceId);
    Q_EMIT ApprovalRequested(reqId, shown);
}

void Service::RespondApproval(const QString &reqId, const QString &decision)
{
    const auto it = m_incomingApprovals.constFind(reqId);
    if (it == m_incomingApprovals.cend()) {
        error(QStringLiteral("InvalidArgument"), QStringLiteral("No open request %1").arg(reqId));
        return;
    }
    if (decision != QLatin1String("approve") && decision != QLatin1String("deny")) {
        error(QStringLiteral("InvalidArgument"), decision);
        return;
    }
    const IncomingApproval incoming = it.value();
    m_incomingApprovals.remove(reqId);
    Connection *connection = connectionFor(incoming.deviceId);
    if (!connection || !connection->ready()) {
        error(QStringLiteral("NotReachable"), incoming.deviceId);
        return;
    }
    const QByteArray signature = Crypto::sign(m_store->identity(), Crypto::canonicalJson(incoming.request) + decision.toUtf8());
    connection->send(Packet::make(PacketType::ApproveResponse, {
        {QStringLiteral("reqId"), reqId},
        {QStringLiteral("nonce"), incoming.request.value(QStringLiteral("nonce"))},
        {QStringLiteral("decision"), decision},
        {QStringLiteral("decidedAt"), now()},
        {QStringLiteral("sig"), QString::fromLatin1(signature.toBase64())},
    }));
}
