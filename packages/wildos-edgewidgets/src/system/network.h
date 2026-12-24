#pragma once

#include "reading.h"

#include <QElapsedTimer>
#include <QList>

// How fast this PC is downloading and uploading, over its real network
// connections (/proc/net/dev). Virtual ones (a VPN's tunnel, Windows mode's
// and containers' bridges) carry traffic the real ones also count, so they
// are left out.
class Network : public SystemReading
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Bytes a second.
    Q_PROPERTY(double down READ down NOTIFY changed)
    Q_PROPERTY(double up READ up NOTIFY changed)
    // The graph's samples in bytes a second, oldest first, always
    // historyLength long.
    Q_PROPERTY(QList<double> downHistory READ downHistory NOTIFY changed)
    Q_PROPERTY(QList<double> upHistory READ upHistory NOTIFY changed)

public:
    static constexpr int historyLength = 60;

    static Network *instance();
    static Network *create(QQmlEngine *, QJSEngine *engine);

    double down() const { return m_down; }
    double up() const { return m_up; }
    QList<double> downHistory() const { return m_downHistory; }
    QList<double> upHistory() const { return m_upHistory; }

protected:
    void start() override;
    void read() override;

private:
    explicit Network(QObject *parent = nullptr);
    bool sample(quint64 &received, quint64 &sent) const;

    QElapsedTimer m_clock;
    quint64 m_received = 0;
    quint64 m_sent = 0;
    double m_down = 0;
    double m_up = 0;
    QList<double> m_downHistory;
    QList<double> m_upHistory;
};
