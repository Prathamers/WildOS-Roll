#pragma once

#include "reading.h"

#include <QHash>
#include <QStringList>

class NvidiaCard;
class QThread;

// The graphics card's load, temperature and video memory. An NVIDIA card
// on NVIDIA's driver is read through NVML (nvidia.h); AMD cards, and
// Intel's and nouveau's where the kernel has them, through sysfs
// (gpu_busy_percent, mem_info_vram_*, the card's hwmon).
//
// With two cards the one that does the heavy work is shown: NVIDIA's, else
// the one with the most video memory.
class Graphics : public SystemReading
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Whether this PC has a card that reports anything. Known without
    // reading, so the widget tray can leave Graphics out.
    Q_PROPERTY(bool available READ available CONSTANT)
    // Per cent busy and degrees Celsius; negative when unknown.
    Q_PROPERTY(double usage READ usage NOTIFY changed)
    Q_PROPERTY(double temperature READ temperature NOTIFY changed)
    // Bytes; 0 when unknown.
    Q_PROPERTY(qint64 memoryUsed READ memoryUsed NOTIFY changed)
    Q_PROPERTY(qint64 memoryTotal READ memoryTotal NOTIFY changed)
    // The load each second of the last minute, oldest first.
    Q_PROPERTY(QList<double> history READ history NOTIFY historyChanged)
    // A laptop's second card switched off while nothing needs it.
    Q_PROPERTY(bool asleep READ asleep NOTIFY changed)

public:
    static Graphics *instance();
    static Graphics *create(QQmlEngine *, QJSEngine *engine);

    bool available() const { return m_nvidia || m_fdinfo ||!m_busyFile.isEmpty() || !m_temperatureFile.isEmpty(); }
    double usage() const { return m_usage; }
    double temperature() const { return m_temperature; }
    qint64 memoryUsed() const { return m_memoryUsed; }
    qint64 memoryTotal() const { return m_memoryTotal; }
    bool asleep() const { return m_asleep; }
    QList<double> history() const { return m_history; }

Q_SIGNALS:
    void historyChanged();

protected:
    void start() override;
    void stop() override;
    void read() override;

private:
    explicit Graphics(QObject *parent = nullptr);
    void find();
    void remember();
    void fromNvidia(double usage, double temperature, qint64 used, qint64 total);

    // NVIDIA's driver: the card's PCI folder, for its power state.
    bool m_nvidia = false;
    QString m_nvidiaDevice;
    bool m_nvidiaSleeps = false;
    QThread *m_thread = nullptr;
    NvidiaCard *m_card = nullptr;
    bool m_asking = false;
    int m_wait = 0;

    // Built-in graphics with no load or sensor files of their own (Intel's
    // i915 and xe): load and memory are added up from the DRM fdinfo of
    // this user's own apps, which every user may read, unlike the
    // performance counters Kicksecure keeps closed (perf_event_paranoid
    // 3). The temperature is the processor package's, which the graphics
    // are part of.
    struct Client {
        QHash<QString, qint64> busy;
        QHash<QString, qint64> cycles;
        qint64 totalCycles = 0;
    };
    void readFdinfo();
    bool m_fdinfo = false;
    QString m_pciSlot;
    QStringList m_drmFiles;
    int m_rescan = 0;
    QHash<QString, Client> m_clients;
    qint64 m_clientsAt = 0;

    // Any other card, through sysfs.
    QString m_busyFile;
    QString m_temperatureFile;
    QString m_usedFile;
    QString m_totalFile;

    double m_usage = -1;
    double m_temperature = -1;
    qint64 m_memoryUsed = 0;
    qint64 m_memoryTotal = 0;
    bool m_asleep = false;
    static constexpr int historyLength = 60;
    QList<double> m_history;
    bool m_started = false;
};
