#pragma once

#include <QDBusMessage>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QQmlEngine>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

// The network cable ports of this PC, for Settings and quick settings: which
// is which, how each is doing, and turning one off, on or putting it first.
//
// Off has to last through a restart, a cable pulled out and a dock plugged
// back in. NetworkManager's own Disconnect only holds until one of those, so
// a port that is turned off also has "connect automatically" switched off in
// the saved connections that belong to it. NetworkManager makes a new
// connection for a port that has none it could use, so a port is never left
// without one, and a connection any port could use is kept away from this one
// instead of being switched off for all of them.
//
// Everything is read from NetworkManager without waiting for it, because the
// taskbar uses this too, and changed with nmcli, which leaves the rest of a
// connection, saved passwords included, as it was.
class WiredPorts : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    // [{interface, title, model, text, state ("connected", "connecting",
    // "ready", "nocable", "off"), canConnect, canDisconnect, first (its
    // internet is the one in use), canPrefer (another port's is)}], in an
    // order that does not change with their state.
    Q_PROPERTY(QVariantList ports READ ports NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    // The interface being changed, or empty.
    Q_PROPERTY(QString busy READ busy NOTIFY busyChanged)

public:
    explicit WiredPorts(QObject *parent = nullptr);

    QVariantList ports() const { return m_shown; }
    int count() const { return m_shown.size(); }
    QString busy() const { return m_busy; }

    Q_INVOKABLE void disconnectPort(const QString &interface);
    Q_INVOKABLE void connectPort(const QString &interface);
    // Its route to the internet goes ahead of the other ports', which stay
    // connected and take over when this one is unplugged.
    Q_INVOKABLE void useFirst(const QString &interface);

Q_SIGNALS:
    void changed();
    void busyChanged();
    void failed(const QString &title, const QString &reason);

private Q_SLOTS:
    void schedule();
    void profileChanged(const QDBusMessage &message);
    void readPermissions();

private:
    using Interfaces = QMap<QString, QVariantMap>;
    using Settings = QMap<QString, QVariantMap>;

    struct Port {
        QString interface;
        QString title;
        QString model;
        QString place;
        QString mac;
        QString active;
        uint state = 0;
        bool cable = false;
        // Of its route to the internet, or -1 without one.
        qint64 metric = -1;
    };
    struct Profile {
        QString uuid;
        QString interface;
        QString mac;
        QStringList denied;
        bool autoconnect = true;
        qint64 timestamp = 0;
        qint64 metric4 = -1;
        qint64 metric6 = -1;
        // Belongs to one port rather than to whichever is free.
        bool bound() const { return !interface.isEmpty() || !mac.isEmpty(); }
    };
    struct Step {
        QStringList args;
        // Carries on when it does not work.
        bool optional = false;
    };

    static void run(const QList<Step> &steps, const std::function<void(bool ok, const QString &output)> &finished);
    static QString placeOf(const QString &sysfs);
    static QString modelOf(const QString &sysfs);
    static bool fits(const Profile &profile, const Port &port);

    void refresh();
    void gotObjects(const QMap<QString, Interfaces> &objects);
    void build();
    void start(const QString &interface);
    void finish();
    const Port *find(const QString &interface) const;
    QList<Profile> usable(const Port &port) const;
    // Turned off: it has connections, and none would connect by itself.
    bool isOff(const Port &port) const;
    // The port a connection is in use on, or empty.
    QString inUseOn(const QString &uuid) const;
    QStringList newProfile(const Port &port, bool autoconnect) const;

    QTimer m_soon;
    QMap<QString, Interfaces> m_objects;
    // By D-Bus path; read again when one says it changed.
    QHash<QString, Settings> m_settings;
    QList<Port> m_ports;
    QList<Profile> m_profiles;
    QVariantList m_shown;
    QString m_busy;
    int m_waiting = 0;
    bool m_again = false;
    // Whether this account may change saved connections without a password.
    bool m_mayEdit = false;
};
