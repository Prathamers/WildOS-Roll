#pragma once

#include "reading.h"

#include <QList>

// The processor's load from /proc/stat, overall and per core, the last
// minute of it for the graph, and its temperature.
class Processor : public SystemReading
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Per cent busy since the last reading.
    Q_PROPERTY(double usage READ usage NOTIFY changed)
    // Per cent busy for the bars under the graph: one per core, or, past
    // sixteen cores, sixteen bars each averaging its share of them.
    Q_PROPERTY(QList<double> cores READ cores NOTIFY changed)
    // The graph's samples, oldest first, always historyLength long.
    Q_PROPERTY(QList<double> history READ history NOTIFY changed)
    // Degrees Celsius; negative without a sensor.
    Q_PROPERTY(double temperature READ temperature NOTIFY changed)

public:
    static constexpr int historyLength = 60;

    static Processor *instance();
    static Processor *create(QQmlEngine *, QJSEngine *engine);

    double usage() const { return m_usage; }
    QList<double> cores() const { return m_cores; }
    QList<double> history() const { return m_history; }
    double temperature() const { return m_temperature; }

protected:
    void start() override;
    void read() override;

private:
    struct Ticks {
        quint64 busy = 0;
        quint64 total = 0;
    };

    explicit Processor(QObject *parent = nullptr);
    bool sample(Ticks &all, QList<Ticks> &cores) const;

    Ticks m_lastAll;
    QList<Ticks> m_lastCores;
    double m_usage = 0;
    QList<double> m_cores;
    QList<double> m_history;
    double m_temperature = -1;
};
