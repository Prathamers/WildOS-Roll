#pragma once

#include "addresswatch.h"

#include <QDBusMessage>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTimer>

// Notices when Wi-Fi or a cable is connected but the network never gives
// this computer an address, which otherwise looks connected with nothing
// loading (#386). What it finds goes to /run/wildos/network-address.json,
// which WildOS.UI's NetworkAddress reads for the network icon, Settings and
// the notification. Nothing is changed here.
class NoAddress : public QObject
{
    Q_OBJECT

public:
    explicit NoAddress(QObject *parent = nullptr);

private Q_SLOTS:
    void deviceStateChanged(uint state, uint old, uint reason, const QDBusMessage &message);
    void look();

private:
    bool refused(const QString &interface, qint64 since) const;
    void write();

    AddressWatch m_watch;
    // Device path to interface name.
    QHash<QString, QString> m_names;
    // Interface name to whether its last attempt was NetworkManager's own.
    QHash<QString, bool> m_alone;
    QElapsedTimer m_clock;
    QTimer m_soon;
    QTimer m_timer;
    QByteArray m_written;
};
