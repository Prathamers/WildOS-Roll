#pragma once

#include "crypto.h"
#include "packet.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>

class QTcpSocket;

// What a finished pairing leaves behind, for the device store.
struct PairedPeer {
    QString id;
    QString name;
    QString type;
    QByteArray identityKey;
    QByteArray pairSecret;
    QString address;
};

// One pairing, Protocol v1, over a stream that carries packets one per line
// (the USB network link or the local network, before any trust; Bluetooth
// LE carries the same packets over the pairing GATT service):
//   1. each side sends wildos.pair.hello: deviceName, deviceType,
//      protocolVersion, identityKey and ephemeralKey (raw 32-byte Ed25519
//      and X25519 public keys, base64)
//   2. transcript = canonical JSON of [initiator's hello body, responder's
//      hello body]; the initiator is the side that opened the connection
//   3. each side sends wildos.pair.proof: signature, Ed25519 by its
//      identity key over the transcript; a bad one ends the pairing
//   4. both show the code: the first 20 bits of SHA-256(transcript) mod
//      1,000,000, as "123 456"; each sends wildos.pair.confirm with accept
//   5. pair secret = HKDF-SHA256(X25519 shared secret, salt
//      SHA-256(transcript), info "wildos-link pair v1"), 32 bytes
// It is done when both sides have accepted.
class Pairing : public QObject
{
    Q_OBJECT

public:
    Pairing(QTcpSocket *socket, bool initiator, EVP_PKEY *identity, const QString &deviceName, const QString &deviceType,
            QObject *parent = nullptr);
    ~Pairing() override;

    void start();
    // The local user's answer to the code.
    void confirm(bool accept);
    // This side has answered the other's hello, so the other may already
    // show the code.
    bool begun() const { return m_proofSent; }

    static QString codeFor(const QByteArray &transcript);
    static QByteArray pairSecretFor(const QByteArray &shared, const QByteArray &transcript);

Q_SIGNALS:
    void codeReady(const QString &code, const QString &peerName, const QString &peerType);
    void succeeded(const PairedPeer &peer);
    // "refused", "mismatch", "error" or "closed".
    void failed(const QString &reason);

private:
    void readLines();
    void handle(const Packet &packet);
    void send(const QString &type, const QJsonObject &body);
    void fail(const QString &reason);
    void finishIfAgreed();

    QPointer<QTcpSocket> m_socket;
    bool m_initiator;
    EVP_PKEY *m_identity;
    Crypto::Key m_ephemeral;
    QJsonObject m_ownHello;
    QJsonObject m_peerHello;
    QByteArray m_transcript;
    bool m_proofSent = false;
    bool m_peerProven = false;
    bool m_localAccepted = false;
    bool m_peerAccepted = false;
    bool m_done = false;
    QString m_deviceName;
    QString m_deviceType;
};
