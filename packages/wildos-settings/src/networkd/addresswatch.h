#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// Decides when a network this computer joined is not going to give it an
// address. It only decides: NoAddress reads NetworkManager for it, and the
// tests feed it by hand.
class AddressWatch
{
public:
    // One Wi-Fi or Ethernet device as NetworkManager has it now.
    struct Look {
        // NMDeviceState
        uint state = 0;
        // The connection in use, empty between two attempts.
        QString uuid;
        QString name;
        bool wifi = false;
        // It is meant to get an IPv4 address from the network, and nothing
        // else has the internet working meanwhile.
        bool expected = false;
        // It has one, or its IPv6 alone reaches the internet.
        bool served = false;
    };

    struct Problem {
        QString device;
        QString uuid;
        QString name;
        bool wifi = false;
        bool refused = false;
        // Different for each new problem, across restarts of this service
        // too, so whoever shows it says it once per connection.
        qint64 episode = 0;

        bool operator==(const Problem &) const = default;
    };

    // Long enough for slow routers; a switch can also hold a cable back for
    // half a minute after it is plugged in. NetworkManager gives up on a
    // cable after 45 seconds. A router that has said no answers a new
    // request within a second or two if it is going to.
    static constexpr qint64 wifiWait = 25000;
    static constexpr qint64 wiredWait = 40000;
    static constexpr qint64 refusedWait = 15000;
    // NetworkManager tries a failed connection again after 5 minutes; past
    // that the network is simply not in use.
    static constexpr qint64 idleLimit = 10 * 60 * 1000;

    explicit AddressWatch(qint64 firstEpisode = 0)
        : m_episode(firstEpisode)
    {
    }

    void see(const QString &device, const Look &look, qint64 now);
    // Switched off, unplugged, asleep or out of range: the end of it.
    void stopped(const QString &device);
    // Since when this device waits without having been said to have a
    // problem, or 0: the moment to look for a refusal in the log.
    qint64 waitingSince(const QString &device) const;
    // The connection a device last tried, or empty.
    QString connection(const QString &device) const { return m_entries.value(device).problem.uuid; }
    void setRefused(const QString &device, bool refused);
    // Anything to look at again soon.
    bool open() const { return !m_entries.isEmpty(); }
    QStringList devices() const { return m_entries.keys(); }
    QList<Problem> problems() const;

    // Whether NetworkManager's log, from the start of one attempt, says the
    // network refused this device an address and gave none since.
    static bool refusedInLog(const QString &log, const QString &interface);
    // Whether a device that left its connection for this
    // NMDeviceStateReason may still be on its way to an address.
    static bool stillTrying(uint reason);

private:
    struct Entry {
        Problem problem;
        qint64 since = 0;
        qint64 idle = 0;
        bool shown = false;
    };
    QHash<QString, Entry> m_entries;
    qint64 m_episode = 0;
};
