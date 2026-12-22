#pragma once

#include "packet.h"
#include "store.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantMap>

#include <functional>

class BeaconAdvert;
class BeaconScan;
class Connection;
class Discovery;
class Offers;
class Pairing;
class QHostAddress;
class QTcpSocket;
class QTcpServer;
class QIODevice;
class QSslSocket;
class QTimer;

using DeviceList = QList<QVariantMap>;

// wildos-link's daemon and its D-Bus API, org.wildos.Link at
// /org/wildos/Link (data/org.wildos.Link.xml). Sessions listen on TCP 1716
// and are also dialled to each paired device's last known address every
// 30 seconds while it is not connected; at the same time a query on UDP
// 1718 asks lost devices to dial back, so a new address after a DHCP
// change is found (discovery.h). While pairing mode is open the computer
// listens on TCP 1717 and advertises that over Bluetooth LE (beacon.h);
// the phone dials it, found by the advertisement or as the far end of the
// USB link. Another PC finds it with a nearby query and dials it the same
// way (PairWith). A PC that is not linked can only offer a file (offers.h).
class Service : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.Link")
    Q_PROPERTY(uint ProtocolVersion READ protocolVersion)
    Q_PROPERTY(QString DeviceId READ deviceIdProperty)
    Q_PROPERTY(QString DeviceName READ deviceName)
    Q_PROPERTY(QString DeviceType READ deviceType)
    Q_PROPERTY(QStringList Features READ features)
    Q_PROPERTY(bool Pairing READ pairing)

public:
    Service(Store *store, const QString &deviceType, quint16 port, QObject *parent = nullptr);

    // onBus false runs without D-Bus, for wildos-link-peer.
    bool start(bool onBus = true);
    // The port paired devices are dialled on (the same 1716 on both OSes;
    // wildos-link-peer listens elsewhere when it shares a machine).
    void setPeerPort(quint16 port) { m_peerPort = port; }
    // The UDP port for finding devices on the network (0: none).
    void setDiscoveryPort(quint16 port) { m_discoveryPort = port; }
    Store *store() const { return m_store; }
    // Whether a feature works with that device now: it is connected and has
    // the feature on, and so do we.
    bool usable(const QString &id, const QString &feature) const;
    // For the daemon's own feature modules: sends when the device is
    // connected and the packet's feature is on at both ends.
    bool sendPacket(const QString &id, const Packet &packet);
    // The same with a payload of size bytes read from source, which the
    // service takes. Returns the packet id, 0 if it was not sent.
    qint64 sendWithPayload(const QString &id, Packet packet, QIODevice *source, qint64 size);
    // Writes a received packet's payload to target (not taken) and calls
    // done once it is all there or has failed.
    void fetchPayload(const QString &id, qint64 packetId, QIODevice *target, std::function<void(bool, const QString &)> done);
    // Live streams (call audio): a second TLS connection whose first line
    // says what it carries. openStream dials the device and hands over the
    // checked socket after sending first, or nullptr; the handler gets the
    // ones a device opens here, and owns the socket.
    using StreamHandler = std::function<void(const QString &deviceId, const Packet &first, QSslSocket *socket)>;
    void setStreamHandler(StreamHandler handler) { m_streamHandler = std::move(handler); }
    // Called for each packet another program sends through Send, so the
    // daemon's own modules can follow requests they then answer.
    using SendObserver = std::function<void(const QString &deviceId, const Packet &packet)>;
    void addSendObserver(SendObserver observer) { m_sendObservers.append(std::move(observer)); }
    void openStream(const QString &id, const Packet &first, std::function<void(QSslSocket *)> done);

    uint protocolVersion() const { return 1; }
    QString deviceIdProperty() const { return m_store->deviceId(); }
    QString deviceName() const { return m_deviceName; }
    QString deviceType() const { return m_deviceType; }
    QStringList features() const { return Store::features(); }
    bool pairing() const { return m_pairingOpen; }

    // The feature a packet type belongs to; empty for core types.
    static QString featureOf(const QString &type);

public Q_SLOTS:
    DeviceList Devices();
    QVariantMap Device(const QString &id);
    QString Pair(const QString &transport);
    QString PairWith(const QString &nearbyId);
    DeviceList Nearby();
    void FindNearby(uint seconds);
    QString OfferFile(const QString &nearbyId, const QDBusUnixFileDescriptor &file, qint64 size, const QString &filename);
    void ConfirmPairing(const QString &pairingId, bool accept);
    void CancelPairing();
    void Unpair(const QString &id);
    void SetFeature(const QString &id, const QString &feature, bool enabled);
    void SetDeviceName(const QString &name);
    qint64 Send(const QString &id, const QString &type, const QString &body);
    qint64 SendPayload(const QString &id, const QString &type, const QString &body, const QDBusUnixFileDescriptor &payload, qint64 size);
    void FetchPayload(const QString &id, qint64 packetId, const QDBusUnixFileDescriptor &target);
    QString RequestApproval(const QString &kind, const QString &title, const QString &changes, const QString &source, uint timeout);
    void CancelApproval(const QString &reqId);
    void RespondApproval(const QString &reqId, const QString &decision);
    QString RelayApproval(const QString &deviceId, const QString &request);

Q_SIGNALS:
    void DeviceChanged(const QString &id, const QVariantMap &device);
    void DeviceRemoved(const QString &id);
    void PacketReceived(const QString &type, const QString &id, const QString &body, qint64 packetId, bool hasPayload);
    void PresenceChanged(const QString &id, const QString &presence);
    void PairingChanged(bool open);
    void PairingCode(const QString &pairingId, const QString &code, const QString &peerName, const QString &peerType);
    void PairingFinished(const QString &pairingId, const QString &id, const QString &reason);
    void ApprovalRequested(const QString &reqId, const QVariantMap &request);
    void ApprovalFinished(const QString &reqId, const QString &decision);
    void NearbyChanged(const DeviceList &nearby);
    void TransferFinished(const QString &transferId, const QString &result);

private:
    struct PendingApproval {
        QString deviceId;
        QJsonObject request;
        QTimer *timer = nullptr;
    };
    struct RelayedApproval {
        QString deviceId;
        QDBusMessage call;
        QDBusConnection bus = QDBusConnection(QString());
        QTimer *timer = nullptr;
    };
    QHash<QString, RelayedApproval> m_relayed;
    struct IncomingApproval {
        QString deviceId;
        QJsonObject request;
    };

    void error(const QString &name, const QString &message);
    QVariantMap describe(const DeviceRecord &record) const;
    Connection *connectionFor(const QString &id) const;
    // Whether packets of a feature may flow with that device: this side's
    // switch, except for notifications between two PCs, where each side's
    // switch only says whether its own go to the other.
    bool accepts(const QString &id, const QString &feature, const QStringList &peerFeatures) const;
    bool looking() const;
    void lookNearby();
    void onFound(const QJsonObject &here, const QHostAddress &address);
    void onPairedAsking(const QString &id, const QHostAddress &address, quint16 port);
    void dial(const QString &address, quint16 port);
    void adopt(Connection *connection);
    void dialAll();
    void onPacket(Connection *connection, const Packet &packet);
    void onApprovalResponse(const QString &deviceId, const Packet &packet);
    void onApprovalRequest(const QString &deviceId, const Packet &packet);
    void finishApproval(const QString &reqId, const QString &decision);
    void closePairing(const QString &reason);
    // chosen: the id of the PC picked from the nearby list, when that is
    // who was dialled.
    void startPairing(QTcpSocket *socket, bool initiator, const QString &chosen = {});
    void dialPairing(const QHostAddress &address, quint16 port, const QString &chosen = {});
    void dropHeldCaller();
    void dialUsbPeer();
    void forget(const QString &id, bool tellPeer);
    void announce(const QString &id);

    Store *m_store;
    QString m_deviceName;
    QString m_deviceType;
    quint16 m_port;
    quint16 m_peerPort = 1716;
    QTcpServer *m_server = nullptr;
    QHash<QString, int> m_battery;
    QHash<QString, bool> m_charging;
    QHash<QString, int> m_signal;
    QHash<QString, QString> m_network;
    QHash<QString, QPointer<Connection>> m_connections;
    QList<QPointer<Connection>> m_unidentified;
    QTimer *m_dialTimer = nullptr;
    quint16 m_discoveryPort = 0;
    Discovery *m_discovery = nullptr;
    Offers *m_offers = nullptr;
    struct NearbyDevice {
        QString id;
        QString name;
        QString type;
        QString address;
        quint16 port = 0;
        bool pairing = false;
        qint64 seen = 0;
    };
    QHash<QString, NearbyDevice> m_nearby;
    qint64 m_lookUntil = 0;
    QTimer *m_nearbyTimer = nullptr;
    QHash<QString, qint64> m_seekDials;

    bool m_pairingOpen = false;
    QString m_pairingId;
    QTcpServer *m_pairingServer = nullptr;
    QPointer<Pairing> m_pairing;
    // The PC m_pairing dialled, until there is a code to compare, and the
    // call that came in meanwhile (startPairing).
    QString m_pairingChosen;
    QPointer<QTcpSocket> m_heldCaller;
    QTimer *m_pairingTimer = nullptr;
    QPointer<BeaconAdvert> m_beaconAdvert;
    QPointer<BeaconScan> m_beaconScan;
    QTimer *m_usbDialTimer = nullptr;
    QSet<QString> m_pairingDials;

    struct Outgoing {
        QString deviceId;
        QIODevice *source = nullptr;
        qint64 size = 0;
    };
    struct Incoming {
        qint64 size = 0;
        quint16 port = 0;
        qint64 expiresAt = 0;
    };
    void servePayload(Connection *connection, qint64 packetId);
    QHash<qint64, Outgoing> m_outgoing;
    StreamHandler m_streamHandler;
    QList<SendObserver> m_sendObservers;
    QHash<QString, Incoming> m_incoming;

    QHash<QString, PendingApproval> m_pendingApprovals;
    QHash<QString, IncomingApproval> m_incomingApprovals;
    QSet<QString> m_usedApprovals;
};

Q_DECLARE_METATYPE(DeviceList)
