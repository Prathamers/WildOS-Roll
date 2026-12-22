#pragma once

#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QSet>

#include <functional>

class QUdpSocket;
class Store;
struct DeviceRecord;

// Finding Wild OS PCs on the local network, over UDP 1718. Nothing is ever
// announced unasked: a device sends a query to the broadcast address of
// each network it is on, and answers queries that reach it. The firewall
// lets 1718 in only on networks marked Home (settings-firewall), so a PC
// on a cafe's Wi-Fi neither hears queries nor gets answers there. One
// packet per datagram, Protocol v1 framing:
//
//   wildos.discover.query {nonce, port, nearby, tags}
//     nonce   16 random bytes, base64
//     port    the TCP port the sender's sessions listen on
//     nearby  true while the sender is looking for PCs to link or to send
//             a file to (Link a device, Send to > Nearby)
//     tags    for each paired device the sender has lost: the first 8
//             bytes of HMAC-SHA256(pair secret, "wildos-link seek v1" +
//             nonce), base64. Only the device holding that pair secret
//             recognises its tag, and a fresh nonce each time means the
//             tags cannot be used to follow a device around; it then dials
//             the sender's session port, where TLS and the pinned keys
//             decide as always. This is what survives a DHCP change.
//
//   wildos.discover.here {nonce, id, name, type, port, pairing}
//     The answer to a nearby query, sent straight back to its sender, and
//     only by a desktop (a phone has no Home rule in front of it). pairing
//     says that PC has Link a device open, so its port 1717 is listening.
class Discovery : public QObject
{
    Q_OBJECT

public:
    static constexpr quint16 DefaultPort = 1718;

    Discovery(Store *store, quint16 port, QObject *parent = nullptr);

    bool start();
    // Who answers nearby queries, and with what (empty: stays quiet).
    void setAnswer(std::function<QJsonObject()> answer) { m_answer = std::move(answer); }
    // One query: tags for the lost devices, and nearby when looking.
    void query(const QList<DeviceRecord> &lost, quint16 sessionPort, bool nearby);

    static QByteArray tagFor(const QByteArray &pairSecret, const QByteArray &nonce);
    // A network interface that leads only to virtual machines or containers
    // on this PC, where there is no other PC to find.
    static bool staysInside(const QString &name, const QString &sysfs = QStringLiteral("/sys/class/net"));

Q_SIGNALS:
    // A lost paired device asked for this one from that address.
    void pairedAsking(const QString &id, const QHostAddress &address, quint16 port);
    // A PC answered a nearby query.
    void found(const QJsonObject &here, const QHostAddress &address);

private:
    void onReadyRead();
    void handle(const QByteArray &datagram, const QHostAddress &from, quint16 fromPort);
    void sendToAll(const QByteArray &datagram);

    Store *m_store;
    quint16 m_port;
    QUdpSocket *m_socket = nullptr;
    std::function<QJsonObject()> m_answer;
    // Our own recent nonces, so our own broadcasts are not answered, and
    // what nearby queries we sent, so only answers to them count.
    QSet<QByteArray> m_ownNonces;
    QList<QByteArray> m_nonceOrder;
    // When each address was last answered, to keep a flood of queries from
    // becoming a flood of answers.
    QHash<QString, qint64> m_answered;
};
