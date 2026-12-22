#include "discovery.h"

#include "crypto.h"
#include "packet.h"
#include "store.h"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QNetworkInterface>
#include <QUdpSocket>

namespace
{
const QString Query = QStringLiteral("wildos.discover.query");
const QString Here = QStringLiteral("wildos.discover.here");
// One Ethernet frame; nothing here needs more.
constexpr int MaxDatagram = 1400;
constexpr int MaxTags = 32;
constexpr int NonceBytes = 16;
constexpr int TagBytes = 8;
}

Discovery::Discovery(Store *store, quint16 port, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_port(port)
{
}

bool Discovery::start()
{
    m_socket = new QUdpSocket(this);
    // Shared, so a second person signed in on the same PC still gets the
    // broadcasts; each daemon drops answers to queries it did not send.
    if (!m_socket->bind(QHostAddress::AnyIPv4, m_port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        qWarning("wildos-link: could not listen for nearby devices on UDP %u: %s", m_port, qPrintable(m_socket->errorString()));
        return false;
    }
    connect(m_socket, &QUdpSocket::readyRead, this, &Discovery::onReadyRead);
    return true;
}

QByteArray Discovery::tagFor(const QByteArray &pairSecret, const QByteArray &nonce)
{
    return Crypto::hmacSha256(pairSecret, QByteArrayLiteral("wildos-link seek v1") + nonce).left(TagBytes);
}

void Discovery::query(const QList<DeviceRecord> &lost, quint16 sessionPort, bool nearby)
{
    if (!m_socket || (lost.isEmpty() && !nearby)) {
        return;
    }
    const QByteArray nonce = Crypto::randomBytes(NonceBytes);
    QJsonArray tags;
    for (const DeviceRecord &record : lost) {
        if (tags.size() < MaxTags && record.pairSecret.size() == 32) {
            tags.append(QString::fromLatin1(tagFor(record.pairSecret, nonce).toBase64()));
        }
    }
    m_ownNonces.insert(nonce);
    m_nonceOrder.append(nonce);
    while (m_nonceOrder.size() > 64) {
        m_ownNonces.remove(m_nonceOrder.takeFirst());
    }
    const Packet packet = Packet::make(Query, {
        {QStringLiteral("nonce"), QString::fromLatin1(nonce.toBase64())},
        {QStringLiteral("port"), int(sessionPort)},
        {QStringLiteral("nearby"), nearby},
        {QStringLiteral("tags"), tags},
    });
    sendToAll(packet.serialise());
}

bool Discovery::staysInside(const QString &name, const QString &sysfs)
{
    // Windows mode's bridge, and what Docker, VirtualBox and VMware make.
    static const QStringList known{QStringLiteral("virbr"), QStringLiteral("wildos-win"), QStringLiteral("docker"), QStringLiteral("veth"),
                                   QStringLiteral("vboxnet"), QStringLiteral("vmnet")};
    for (const QString &prefix : known) {
        if (name.startsWith(prefix)) {
            return true;
        }
    }
    const QDir ports(QStringLiteral("%1/%2/brif").arg(sysfs, name));
    if (!ports.exists()) {
        return false;
    }
    // A bridge can also be how this PC is on its network, with the network
    // card, or a bond or VLAN on top of one (lower_*), plugged into it.
    for (const QString &port : ports.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot)) {
        const QDir dir(QStringLiteral("%1/%2").arg(sysfs, port));
        if (dir.exists(QStringLiteral("device")) || !dir.entryList({QStringLiteral("lower_*")}, QDir::AllEntries | QDir::System).isEmpty()) {
            return false;
        }
    }
    return true;
}

void Discovery::sendToAll(const QByteArray &datagram)
{
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &interface : interfaces) {
        const auto flags = interface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) || !(flags & QNetworkInterface::CanBroadcast)
            || (flags & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        if (staysInside(interface.name())) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.broadcast().isNull()) {
                m_socket->writeDatagram(datagram, entry.broadcast(), m_port);
            }
        }
    }
}

void Discovery::onReadyRead()
{
    while (m_socket->hasPendingDatagrams()) {
        const qint64 size = m_socket->pendingDatagramSize();
        QHostAddress from;
        quint16 fromPort = 0;
        QByteArray datagram(int(qBound(qint64(0), size, qint64(MaxDatagram + 1))), Qt::Uninitialized);
        const qint64 read = m_socket->readDatagram(datagram.data(), datagram.size(), &from, &fromPort);
        if (read <= 0 || size > MaxDatagram) {
            continue;
        }
        datagram.truncate(int(read));
        handle(datagram, from, fromPort);
    }
}

void Discovery::handle(const QByteArray &datagram, const QHostAddress &from, quint16 fromPort)
{
    const Packet packet = Packet::parse(datagram);
    const QByteArray nonce = QByteArray::fromBase64(packet.body.value(QStringLiteral("nonce")).toString().toLatin1());
    if (nonce.size() != NonceBytes) {
        return;
    }
    // A mapped IPv4 address and the plain one are the same sender.
    const QHostAddress sender = from.protocol() == QAbstractSocket::IPv6Protocol && from.toIPv4Address() ? QHostAddress(from.toIPv4Address()) : from;

    if (packet.type == Here) {
        // Only answers to our own nearby queries, and never from ourselves.
        if (m_ownNonces.contains(nonce) && packet.body.value(QStringLiteral("id")).toString() != m_store->deviceId()) {
            Q_EMIT found(packet.body, sender);
        }
        return;
    }
    if (packet.type != Query || m_ownNonces.contains(nonce)) {
        return;
    }
    const quint16 port = quint16(packet.body.value(QStringLiteral("port")).toInt());
    if (port == 0) {
        return;
    }

    const QJsonArray tags = packet.body.value(QStringLiteral("tags")).toArray();
    if (!tags.isEmpty() && tags.size() <= MaxTags) {
        QSet<QByteArray> wanted;
        for (const QJsonValue &tag : tags) {
            wanted.insert(QByteArray::fromBase64(tag.toString().toLatin1()));
        }
        for (const DeviceRecord &record : m_store->devices()) {
            if (record.pairSecret.size() == 32 && wanted.contains(tagFor(record.pairSecret, nonce))) {
                Q_EMIT pairedAsking(record.id, sender, port);
            }
        }
    }

    if (!packet.body.value(QStringLiteral("nearby")).toBool() || !m_answer) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString key = sender.toString();
    if (now - m_answered.value(key) < 1000) {
        return;
    }
    if (m_answered.size() > 256) {
        m_answered.clear();
    }
    m_answered.insert(key, now);
    QJsonObject body = m_answer();
    if (body.isEmpty()) {
        return;
    }
    body.insert(QStringLiteral("nonce"), packet.body.value(QStringLiteral("nonce")));
    m_socket->writeDatagram(Packet::make(Here, body).serialise(), sender, fromPort);
}
